/*
 * Arduino Uno + Shield Ethernet W5100 + MAX7219 8x32 + DHT11 + BMP180
 * Modo misto (Opcao C):
 *   - Temp (29.4C), Umidade (54%) e Pressao (927hP): fixas e centralizadas por 2,5s
 *   - IP completo (192.168.2.106): deslizando da direita para a esquerda
 * Envia POST /dados em JSON para o servidor Go + Gin a cada 1 minuto.
 *
 * Pinagem MAX7219 (SPI compartilhado):
 *   VCC -> 5V | GND -> GND | DIN -> D11 | CLK -> D13 | CS -> D7
 *
 * Pinagem DHT11:
 *   VCC -> A3 (HIGH/5V) | DATA -> D2 | GND -> GND
 *
 * Pinagem BMP180 (I2C):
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

#define HARDWARE_TYPE MD_MAX72XX::FC16_HW
#define MAX_DEVICES   4

#define DHTPIN  2
#define DHTTYPE DHT11

const uint8_t SD_CS_PIN       = 4;
const uint8_t MAX_CS_PIN      = 7;
const uint8_t ETHERNET_CS_PIN = 10;

MD_MAX72XX mx = MD_MAX72XX(HARDWARE_TYPE, MAX_CS_PIN, MAX_DEVICES);
DHT dht(DHTPIN, DHTTYPE);
Adafruit_BMP085 bmp;

byte mac[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED };

const IPAddress SERVER_IP(192, 168, 0, 245);
const uint16_t SERVER_PORT = 8080;

float ultimaTempC = 0.0f;
int ultimaUmidPct = 0;
int ultimaPressHpa = 0;

char msgIP[20];
char msgTemp[12];
char msgUmid[12];
char msgPress[12];

bool conectado = false;
bool bmpOk = false;
uint8_t indiceTela = 0; // 0=Temp, 1=Umid, 2=Press, 3=IP (scroll)

// Estado da rolagem do IP
const unsigned long SCROLL_DELAY_MS = 45;
unsigned long ultimoScroll = 0;
uint8_t scrollCharIndex = 0;
uint8_t scrollColIndex  = 0;
uint8_t scrollCharWidth = 0;
uint8_t scrollCharBuf[8];
uint8_t scrollEspacoFinal = 0;
bool scrollAtivo = false;

// Intervalos de tempo (ms)
const unsigned long TELA_INTERVAL_MS     = 2500;
const unsigned long SENSOR_INTERVAL_MS   = 5000;
const unsigned long POST_INTERVAL_MS     = 60000;
const unsigned long RETRY_INTERVAL_MS    = 8000;
const unsigned long MAINTAIN_INTERVAL_MS = 30000;

unsigned long ultimaTela      = 0;
unsigned long ultimaLeitura   = 0;
unsigned long ultimoPost      = 0;
unsigned long ultimaTentativa = 0;
unsigned long ultimoMaintain  = 0;

void mostrarTextoCentralizado(const char *texto) {
  uint8_t buf[8];
  uint16_t larguraTotal = 0;

  for (uint8_t i = 0; texto[i] != '\0'; i++) {
    larguraTotal += mx.getChar(texto[i], sizeof(buf), buf);
    if (texto[i + 1] != '\0') {
      larguraTotal += 1;
    }
  }

  const uint8_t maxCols = MAX_DEVICES * 8;
  int16_t colInicio = maxCols - 1;
  if (larguraTotal < maxCols) {
    colInicio = (maxCols - 1) - ((maxCols - larguraTotal) / 2);
  }

  mx.clear();
  int16_t col = colInicio;
  for (uint8_t i = 0; texto[i] != '\0'; i++) {
    uint8_t w = mx.getChar(texto[i], sizeof(buf), buf);
    for (uint8_t c = 0; c < w && col >= 0; c++) {
      mx.setColumn(col--, buf[c]);
    }
    col--;
    if (col < 0) {
      break;
    }
  }
}

void iniciarScrollIP() {
  mx.clear();
  scrollCharIndex = 0;
  scrollColIndex = 0;
  scrollCharWidth = 0;
  scrollEspacoFinal = 0;
  scrollAtivo = true;
  ultimoScroll = millis();
}

// Retorna true quando o IP terminou de passar pela tela
bool atualizarScrollIP() {
  unsigned long agora = millis();
  if (agora - ultimoScroll < SCROLL_DELAY_MS) {
    return false;
  }
  ultimoScroll = agora;

  mx.transform(MD_MAX72XX::TSL);

  uint8_t colData = 0x00;
  if (msgIP[scrollCharIndex] != '\0') {
    if (scrollColIndex == 0) {
      scrollCharWidth = mx.getChar(msgIP[scrollCharIndex], sizeof(scrollCharBuf), scrollCharBuf);
    }
    if (scrollColIndex < scrollCharWidth) {
      colData = scrollCharBuf[scrollColIndex++];
    } else {
      colData = 0x00;
      scrollColIndex = 0;
      scrollCharIndex++;
    }
  } else {
    if (scrollEspacoFinal < (MAX_DEVICES * 8)) {
      scrollEspacoFinal++;
    } else {
      scrollAtivo = false;
      return true;
    }
  }

  mx.setColumn(0, colData);
  return false;
}

void formatarIP(IPAddress ip) {
  snprintf(msgIP, sizeof(msgIP), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

void lerSensores() {
  float h = dht.readHumidity();
  float tDht = dht.readTemperature();

  if (isnan(h)) {
    strncpy(msgUmid, "--%", sizeof(msgUmid));
    ultimaUmidPct = 0;
  } else {
    ultimaUmidPct = (int)(h + 0.5f);
    snprintf(msgUmid, sizeof(msgUmid), "%d%%", ultimaUmidPct);
  }

  if (bmpOk) {
    float tBmp = bmp.readTemperature();
    int32_t pressaoPa = bmp.readPressure();
    ultimaTempC = tBmp;
    int tempDec = (int)(tBmp * 10.0f);
    int tempInt = tempDec / 10;
    int tempFrac = abs(tempDec % 10);
    ultimaPressHpa = (int)(pressaoPa / 100L);

    if (tempDec < 0 && tempInt == 0) {
      snprintf(msgTemp, sizeof(msgTemp), "-0.%dC", tempFrac);
    } else {
      snprintf(msgTemp, sizeof(msgTemp), "%d.%dC", tempInt, tempFrac);
    }
    snprintf(msgPress, sizeof(msgPress), "%dhP", ultimaPressHpa);
  } else {
    strncpy(msgPress, "--hP", sizeof(msgPress));
    ultimaPressHpa = 0;
    if (isnan(tDht)) {
      strncpy(msgTemp, "--C", sizeof(msgTemp));
      ultimaTempC = 0.0f;
    } else {
      ultimaTempC = tDht;
      snprintf(msgTemp, sizeof(msgTemp), "%dC", (int)(tDht + 0.5f));
    }
  }

  Serial.print(F("T:"));
  Serial.print(msgTemp);
  Serial.print(F(" U:"));
  Serial.print(msgUmid);
  Serial.print(F(" P:"));
  Serial.println(msgPress);
}

void enviarPostHTTP() {
  if (!conectado) {
    return;
  }

  int tempDec = (int)(ultimaTempC * 10.0f);
  int tempInt = tempDec / 10;
  int tempFrac = abs(tempDec % 10);

  char body[80];
  if (tempDec < 0 && tempInt == 0) {
    snprintf(body, sizeof(body),
      "{\"temp\":-0.%d,\"umid\":%d,\"press\":%d,\"ip\":\"%s\"}",
      tempFrac, ultimaUmidPct, ultimaPressHpa, msgIP);
  } else {
    snprintf(body, sizeof(body),
      "{\"temp\":%d.%d,\"umid\":%d,\"press\":%d,\"ip\":\"%s\"}",
      tempInt, tempFrac, ultimaUmidPct, ultimaPressHpa, msgIP);
  }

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

  unsigned long inicio = millis();
  while (!client.available() && (millis() - inicio < 2000)) {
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

bool tentarConectarEthernet() {
  mostrarTextoCentralizado("DHCP");

  Ethernet.init(ETHERNET_CS_PIN);
  if (Ethernet.begin(mac) == 0 ||
      Ethernet.hardwareStatus() == EthernetNoHardware ||
      Ethernet.linkStatus() == LinkOFF) {
    Serial.println(F("ETH ERR"));
    return false;
  }

  formatarIP(Ethernet.localIP());
  Serial.print(F("IP:"));
  Serial.println(msgIP);
  return true;
}

void mostrarProximaTela() {
  scrollAtivo = false;
  switch (indiceTela) {
    case 0:
      mostrarTextoCentralizado(msgTemp);
      break;
    case 1:
      mostrarTextoCentralizado(msgUmid);
      break;
    case 2:
      mostrarTextoCentralizado(msgPress);
      break;
    case 3:
      if (conectado) {
        iniciarScrollIP();
      } else {
        mostrarTextoCentralizado("NO IP");
      }
      break;
  }
  indiceTela = (indiceTela + 1) % 4;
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
  mostrarTextoCentralizado("INIT");

  dht.begin();
  bmpOk = bmp.begin();
  Serial.println(bmpOk ? F("BMP OK") : F("BMP ERR"));

  delay(1500);
  lerSensores();

  conectado = tentarConectarEthernet();
  if (conectado) {
    enviarPostHTTP();
  }

  indiceTela = 0;
  mostrarProximaTela();

  unsigned long agora = millis();
  ultimaTela = agora;
  ultimaLeitura = agora;
  ultimoPost = agora;
  ultimaTentativa = agora;
  ultimoMaintain = agora;
}

void loop() {
  unsigned long agora = millis();

  if (scrollAtivo) {
    if (atualizarScrollIP()) {
      mostrarProximaTela();
      ultimaTela = agora;
    }
  } else if (agora - ultimaTela >= TELA_INTERVAL_MS) {
    ultimaTela = agora;
    mostrarProximaTela();
  }

  if (agora - ultimaLeitura >= SENSOR_INTERVAL_MS) {
    ultimaLeitura = agora;
    lerSensores();
  }

  if (conectado) {
    if (agora - ultimoPost >= POST_INTERVAL_MS) {
      ultimoPost = agora;
      enviarPostHTTP();
    }

    if (agora - ultimoMaintain >= MAINTAIN_INTERVAL_MS) {
      ultimoMaintain = agora;

      if (Ethernet.linkStatus() == LinkOFF) {
        conectado = false;
        return;
      }

      byte statusMaintain = Ethernet.maintain();
      if (statusMaintain == 1 || statusMaintain == 3) {
        conectado = false;
      } else if (statusMaintain == 2 || statusMaintain == 4) {
        formatarIP(Ethernet.localIP());
      }
    }
  } else {
    if (agora - ultimaTentativa >= RETRY_INTERVAL_MS) {
      ultimaTentativa = agora;
      conectado = tentarConectarEthernet();
      ultimoMaintain = millis();
    }
  }
}
