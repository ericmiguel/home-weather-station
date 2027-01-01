/*
 * Arduino Uno + W5100 Ethernet Shield + MAX7219 8x32 + DHT11 + BMP180
 * Mixed mode (Option C):
 *   - Temp (29.4C), Humidity (54%), and Pressure (927hP): static and centered for 2.5s
 *   - Full IP (192.168.2.106): scrolling from right to left
 * Sends a JSON POST /dados request to the Go + Gin server every 1 minute.
 *
 * MAX7219 pinout (shared SPI):
 *   VCC -> 5V | GND -> GND | DIN -> D11 | CLK -> D13 | CS -> D7
 *
 * DHT11 pinout:
 *   VCC -> A3 (HIGH/5V) | DATA -> D2 | GND -> GND
 *
 * BMP180 pinout (I2C):
 *   VIN -> 3.3V | GND -> GND | SDA -> A4 | SCL -> A5
 *
 * Serial Monitor: 9600 baud
 */

#include <SPI.h>
#include <Wire.h>
#include <Ethernet.h>
#include <MD_MAX72xx.h>
#include <DHT.h>
#include <Adafruit_BMP085.h>

// Display hardware configuration (MAX7219 8x32 LED matrix)
#define HARDWARE_TYPE MD_MAX72XX::FC16_HW // Module wiring layout for 4-in-1 FC16 matrices
#define MAX_DEVICES   4                   // Number of chained 8x8 LED matrix modules

// DHT sensor configuration
#define DHTPIN  2     // Digital pin connected to the DHT11 DATA line
#define DHTTYPE DHT11 // Sensor model used by the DHT library

// SPI chip-select (CS) pins
const uint8_t SD_CS_PIN       = 4;  // W5100 onboard SD card CS (kept HIGH/disabled)
const uint8_t MAX_CS_PIN      = 7;  // MAX7219 LED matrix CS
const uint8_t ETHERNET_CS_PIN = 10; // W5100 Ethernet controller CS (reserved by shield)

// Backend HTTP server configuration
const IPAddress SERVER_IP(192, 168, 0, 245); // IP address of the host running the Go API
const uint16_t SERVER_PORT = 8080;           // TCP port of the Go API

// Timing and animation intervals (ms)
const unsigned long SCROLL_DELAY_MS      = 45;    // Delay between horizontal scroll steps for the IP address
const unsigned long SCREEN_INTERVAL_MS   = 2500;  // Duration each static reading stays on the display
const unsigned long SENSOR_INTERVAL_MS   = 5000;  // Interval between DHT11 and BMP180 sensor reads
const unsigned long POST_INTERVAL_MS     = 60000; // Interval between HTTP POST /dados submissions
const unsigned long RETRY_INTERVAL_MS    = 8000;  // Delay before retrying DHCP after Ethernet loss/failure
const unsigned long MAINTAIN_INTERVAL_MS = 30000; // Interval between Ethernet.maintain() lease renewals

MD_MAX72XX mx = MD_MAX72XX(HARDWARE_TYPE, MAX_CS_PIN, MAX_DEVICES);
DHT dht(DHTPIN, DHTTYPE);
Adafruit_BMP085 bmp;

byte mac[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED };

float lastTempC = 0.0f;
int lastHumidityPct = 0;
int lastPressureHpa = 0;

char msgIP[20];
char msgTemp[12];
char msgHumidity[12];
char msgPressure[12];

bool connected = false;
bool bmpOk = false;
uint8_t screenIndex = 0; // 0=Temp, 1=Humidity, 2=Pressure, 3=IP (scroll)

// IP scrolling state
unsigned long lastScrollTime = 0;
uint8_t scrollCharIndex = 0;
uint8_t scrollColIndex  = 0;
uint8_t scrollCharWidth = 0;
uint8_t scrollCharBuf[8];
uint8_t scrollTrailingCols = 0;
bool scrollActive = false;

unsigned long lastScreenTime     = 0;
unsigned long lastSensorReadTime = 0;
unsigned long lastPostTime       = 0;
unsigned long lastRetryTime      = 0;
unsigned long lastMaintainTime   = 0;

static bool isDue(unsigned long now, unsigned long &lastRun, unsigned long intervalMs) {
  if (now - lastRun < intervalMs) {
    return false;
  }
  lastRun = now;
  return true;
}

static void formatTempValue(char *out, size_t size, float tempC, const char *suffix) {
  int tempDec = (int)(tempC * 10.0f);
  int tempInt = tempDec / 10;
  int tempFrac = abs(tempDec % 10);

  if (tempDec < 0 && tempInt == 0) {
    snprintf(out, size, "-0.%d%s", tempFrac, suffix);
    return;
  }
  snprintf(out, size, "%d.%d%s", tempInt, tempFrac, suffix);
}

static void showCenteredText(const char *text) {
  uint8_t buf[8];
  uint16_t totalWidth = 0;

  for (uint8_t i = 0; text[i] != '\0'; i++) {
    totalWidth += mx.getChar(text[i], sizeof(buf), buf);
    if (text[i + 1] != '\0') {
      totalWidth += 1;
    }
  }

  const uint8_t maxCols = MAX_DEVICES * 8;
  int16_t startCol = maxCols - 1;
  if (totalWidth < maxCols) {
    startCol = (maxCols - 1) - ((maxCols - totalWidth) / 2);
  }

  mx.clear();
  int16_t col = startCol;
  for (uint8_t i = 0; text[i] != '\0'; i++) {
    uint8_t w = mx.getChar(text[i], sizeof(buf), buf);
    for (uint8_t c = 0; c < w && col >= 0; c++) {
      mx.setColumn(col--, buf[c]);
    }
    col--;
    if (col < 0) {
      break;
    }
  }
}

static void startIPScroll() {
  mx.clear();
  scrollCharIndex = 0;
  scrollColIndex = 0;
  scrollCharWidth = 0;
  scrollTrailingCols = 0;
  scrollActive = true;
  lastScrollTime = millis();
}

static uint8_t nextScrollColumn(bool &finished) {
  finished = false;

  if (msgIP[scrollCharIndex] == '\0') {
    if (scrollTrailingCols >= (MAX_DEVICES * 8)) {
      finished = true;
      return 0x00;
    }
    scrollTrailingCols++;
    return 0x00;
  }

  if (scrollColIndex == 0) {
    scrollCharWidth = mx.getChar(msgIP[scrollCharIndex], sizeof(scrollCharBuf), scrollCharBuf);
  }

  if (scrollColIndex < scrollCharWidth) {
    return scrollCharBuf[scrollColIndex++];
  }

  scrollColIndex = 0;
  scrollCharIndex++;
  return 0x00;
}

// Returns true once the IP has finished scrolling across the display
static bool updateIPScroll(unsigned long now) {
  if (!isDue(now, lastScrollTime, SCROLL_DELAY_MS)) {
    return false;
  }

  mx.transform(MD_MAX72XX::TSL);

  bool finished = false;
  uint8_t colData = nextScrollColumn(finished);
  if (finished) {
    scrollActive = false;
    return true;
  }

  mx.setColumn(0, colData);
  return false;
}

static void formatIP(IPAddress ip) {
  snprintf(msgIP, sizeof(msgIP), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

static void updateHumidity(float humidity) {
  if (isnan(humidity)) {
    strncpy(msgHumidity, "--%", sizeof(msgHumidity));
    lastHumidityPct = 0;
    return;
  }
  lastHumidityPct = (int)(humidity + 0.5f);
  snprintf(msgHumidity, sizeof(msgHumidity), "%d%%", lastHumidityPct);
}

static void updateFromBmp() {
  lastTempC = bmp.readTemperature();
  lastPressureHpa = (int)(bmp.readPressure() / 100L);
  formatTempValue(msgTemp, sizeof(msgTemp), lastTempC, "C");
  snprintf(msgPressure, sizeof(msgPressure), "%dhP", lastPressureHpa);
}

static void updateFromDhtFallback(float dhtTemp) {
  strncpy(msgPressure, "--hP", sizeof(msgPressure));
  lastPressureHpa = 0;

  if (isnan(dhtTemp)) {
    strncpy(msgTemp, "--C", sizeof(msgTemp));
    lastTempC = 0.0f;
    return;
  }
  lastTempC = dhtTemp;
  snprintf(msgTemp, sizeof(msgTemp), "%dC", (int)(dhtTemp + 0.5f));
}

static void readSensors() {
  updateHumidity(dht.readHumidity());
  if (bmpOk) {
    updateFromBmp();
  } else {
    updateFromDhtFallback(dht.readTemperature());
  }

  Serial.print(F("T:"));
  Serial.print(msgTemp);
  Serial.print(F(" U:"));
  Serial.print(msgHumidity);
  Serial.print(F(" P:"));
  Serial.println(msgPressure);
}

static void sendHttpPost() {
  if (!connected) {
    return;
  }

  char tempStr[12];
  formatTempValue(tempStr, sizeof(tempStr), lastTempC, "");

  // Keep JSON field names ("temp", "umid", "press", "ip") aligned with the Go API
  char body[80];
  snprintf(body, sizeof(body),
    "{\"temp\":%s,\"umid\":%d,\"press\":%d,\"ip\":\"%s\"}",
    tempStr, lastHumidityPct, lastPressureHpa, msgIP);

  EthernetClient client;
  Serial.print(F("POST -> "));
  if (!client.connect(SERVER_IP, SERVER_PORT)) {
    Serial.println(F("ERR"));
    client.stop();
    return;
  }

  client.println(F("POST /dados HTTP/1.1"));
  client.print(F("Host: "));
  client.print(SERVER_IP);
  client.print(F(":"));
  client.println(SERVER_PORT);
  client.println(F("Content-Type: application/json"));
  client.print(F("Content-Length: "));
  client.println(strlen(body));
  client.println(F("Connection: close"));
  client.println();
  client.print(body);

  unsigned long startTime = millis();
  while (!client.available() && (millis() - startTime < 2000)) {
    delay(5);
  }

  if (client.available()) {
    char statusLine[32];
    size_t n = client.readBytesUntil('\n', statusLine, sizeof(statusLine) - 1);
    statusLine[n] = '\0';
    Serial.println(statusLine);
  } else {
    Serial.println(F("TIMEOUT"));
  }
  client.stop();
}

static bool connectEthernet() {
  showCenteredText("DHCP");

  Ethernet.init(ETHERNET_CS_PIN);
  if (Ethernet.begin(mac) == 0 ||
      Ethernet.hardwareStatus() == EthernetNoHardware ||
      Ethernet.linkStatus() == LinkOFF) {
    Serial.println(F("ETH ERR"));
    return false;
  }

  formatIP(Ethernet.localIP());
  Serial.print(F("IP:"));
  Serial.println(msgIP);
  return true;
}

static void showNextScreen() {
  scrollActive = false;
  switch (screenIndex) {
    case 0:
      showCenteredText(msgTemp);
      break;
    case 1:
      showCenteredText(msgHumidity);
      break;
    case 2:
      showCenteredText(msgPressure);
      break;
    case 3:
      if (connected) {
        startIPScroll();
      } else {
        showCenteredText("NO IP");
      }
      break;
  }
  screenIndex = (screenIndex + 1) % 4;
}

static void updateDisplay(unsigned long now) {
  if (scrollActive) {
    if (updateIPScroll(now)) {
      showNextScreen();
      lastScreenTime = now;
    }
    return;
  }

  if (isDue(now, lastScreenTime, SCREEN_INTERVAL_MS)) {
    showNextScreen();
  }
}

static void maintainEthernet() {
  if (Ethernet.linkStatus() == LinkOFF) {
    connected = false;
    return;
  }

  byte maintainStatus = Ethernet.maintain();
  if (maintainStatus == 1 || maintainStatus == 3) {
    connected = false;
  } else if (maintainStatus == 2 || maintainStatus == 4) {
    formatIP(Ethernet.localIP());
  }
}

static void updateNetwork(unsigned long now) {
  if (!connected) {
    if (isDue(now, lastRetryTime, RETRY_INTERVAL_MS)) {
      connected = connectEthernet();
      lastMaintainTime = millis();
    }
    return;
  }

  if (isDue(now, lastPostTime, POST_INTERVAL_MS)) {
    sendHttpPost();
  }
  if (isDue(now, lastMaintainTime, MAINTAIN_INTERVAL_MS)) {
    maintainEthernet();
  }
}

void setup() {
  pinMode(SD_CS_PIN, OUTPUT);
  digitalWrite(SD_CS_PIN, HIGH);
  pinMode(ETHERNET_CS_PIN, OUTPUT);
  digitalWrite(ETHERNET_CS_PIN, HIGH);
  pinMode(MAX_CS_PIN, OUTPUT);
  digitalWrite(MAX_CS_PIN, HIGH);

  pinMode(A3, OUTPUT);
  digitalWrite(A3, HIGH);

  Serial.begin(9600);
  while (!Serial && millis() < 2000) {}

  mx.begin();
  mx.control(MD_MAX72XX::INTENSITY, 3);
  showCenteredText("INIT");

  dht.begin();
  bmpOk = bmp.begin();
  Serial.println(bmpOk ? F("BMP OK") : F("BMP ERR"));

  delay(1500);
  readSensors();

  connected = connectEthernet();
  if (connected) {
    sendHttpPost();
  }

  screenIndex = 0;
  showNextScreen();

  unsigned long now = millis();
  lastScreenTime = now;
  lastSensorReadTime = now;
  lastPostTime = now;
  lastRetryTime = now;
  lastMaintainTime = now;
}

void loop() {
  unsigned long now = millis();
  updateDisplay(now);
  if (isDue(now, lastSensorReadTime, SENSOR_INTERVAL_MS)) {
    readSensors();
  }
  updateNetwork(now);
}
