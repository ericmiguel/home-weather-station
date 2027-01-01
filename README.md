# Arduino Home Weather Station

A local weather station that measures temperature, humidity, and barometric pressure, displays live readings on a physical LED matrix, and records historical data for viewing through a web dashboard.

Designed to run on a local network with support for multiple stations, configurable time ranges, and data aggregation.

This is a personal project, but I plan to keep everything well documented to help other enthusiasts building something similar.

## Contents

- [Architecture](#architecture)
- [Hardware & Pinout](#hardware--pinout)
- [Firmware](#firmware)
- [Server](#server)
- [Local Development](#local-development)

---

## Architecture

```mermaid
flowchart LR
    sensors["DHT11 + BMP180"] --> arduino["Arduino Uno + W5100"]
    arduino -->|"SPI"| display["MAX7219 8x32"]
    arduino -->|"HTTP POST :8080/dados (60s)"| api["Go + Gin API (:8080)"]

    caddy["Caddy + Svelte (:3000)"] -->|"Proxy /api/*"| api

    api -->|"Metrics"| vm["VictoriaMetrics (:8428)"]
    api -->|"Logs (async JSON)"| vl["VictoriaLogs (:9428)"]
    api -->|"Traces (OTLP/HTTP)"| vt["VictoriaTraces (:10428)"]
```

---

## Hardware & Pinout

### Components

- **Board**: Arduino Uno (32 KB Flash, 2 KB SRAM)
- **Shield**: W5100 Ethernet Shield (SPI, plain HTTP only)
- **Display**: MAX7219 8×32 LED matrix module (`FC16_HW`, 4 chained 8×8 matrices)
- **Humidity & temperature sensor**: DHT11 (3-pin module with built-in pull-up resistor, or bare 4-pin sensor with a `10 kΩ` resistor)
- **Barometric pressure & temperature sensor**: BMP180 (I2C, `3.3V`)

> [!WARNING]
> This is the first version of the hardware. The **BME280** sensor will soon be adopted for temperature, pressure, and humidity, along with additional sensors: **BH1750** (light/luminosity), **GUVA-S12SD** (UV radiation), an anemometer, and a rain gauge. The project will also most likely migrate to an **ESP32** to enable built-in Wi-Fi connectivity more easily.

Important: pin `D10` is reserved as `CS` for the W5100 Ethernet Shield. Therefore, the MAX7219 display `CS` must use `D7`. Pins `D11` (`MOSI`) and `D13` (`SCK`) are shared on the SPI bus.

### W5100 Ethernet Shield (mounted on the board)

| Signal | Arduino Pin |
| --- | --- |
| `CS` (Ethernet) | `D10` |
| `CS` (SD Card) | `D4` (pulled `HIGH` / disabled in code) |
| `MOSI` | `D11` |
| `MISO` | `D12` |
| `SCK` | `D13` |

### 8×32 LED Matrix Display (MAX7219, `FC16_HW`, 4 modules)

| MAX7219 | Arduino / Shield Pin |
| --- | --- |
| `VCC` | `5V` |
| `GND` | `GND` |
| `DIN` | `D11` (`MOSI`, shared) |
| `CLK` | `D13` (`SCK`, shared) |
| `CS` | `D7` |

### DHT11 Sensor (humidity and temperature)

| DHT11 | Arduino / Shield Pin |
| --- | --- |
| `VCC` / `+` | `A3` (configured as `OUTPUT` / `HIGH` 5V in code) or `5V` |
| `DATA` / `OUT` / `S` | `D2` |
| `GND` / `-` | `GND` |

On the blue 3-pin PCB module, the pull-up resistor is built in. For the bare 4-pin sensor, add a `10 kΩ` resistor between `VCC` and `DATA`.

### BMP180 Sensor (barometric pressure and temperature, I2C)

| BMP180 | Arduino / Shield Pin |
| --- | --- |
| `VIN` | `3.3V` |
| `GND` | `GND` |
| `SDA` | `A4` |
| `SCL` | `A5` |

---

## Firmware

### CLI Tools

Required for the build, flash, and monitor recipes in [`justfile`](justfile):
- [`arduino-cli`](https://arduino.github.io/arduino-cli/) (compiling, uploading, and monitoring)
- [`just`](https://github.com/casey/just) (task runner)
- [`jq`](https://jqlang.github.io/jq/) (used by [`firmware/scripts/resolve-serial-port.sh`](firmware/scripts/resolve-serial-port.sh) for serial port auto-detection)

### Libraries

Installed via `arduino-cli`:
- `Ethernet@2.0.2`
- `MD_MAX72XX@3.5.1` (used directly instead of `MD_Parola` to fit within 32 KB Flash)
- `DHT sensor library@1.4.7`
- `Adafruit BMP085 Library@1.2.4` (compatible with BMP180)
- `Adafruit Unified Sensor@1.2.0` and `Adafruit BusIO@1.17.4` (dependencies)

```bash
arduino-cli lib install Ethernet MD_MAX72XX "DHT sensor library" "Adafruit BMP085 Library"
```

### Display Behavior

Runs in mixed mode (`FC16_HW`, `MAX_DEVICES = 4`, brightness configured via `DISPLAY_INTENSITY`, default `3/15`):
1. Temperature (e.g. `29.4C`): static, centered for `2.5 s` (read from BMP180 for higher precision; falls back to DHT11)
2. Humidity (e.g. `54%`): static, centered for `2.5 s` (DHT11)
3. Pressure (e.g. `927hP`): static, centered for `2.5 s` (BMP180)
4. Full IP address (e.g. `192.168.2.106`): scrolling from right to left

### Station Configuration

Create one profile per device under `firmware/weather-station/configs/` by copying [`firmware/weather-station/configs/config.example.h`](firmware/weather-station/configs/config.example.h) (all other `configs/*.h` files are gitignored). Each station on the same LAN must use a unique MAC address:

```bash
cp firmware/weather-station/configs/config.example.h firmware/weather-station/configs/living-room.h
```

Do not keep a standalone `config.h` in the sketch folder — `just compile` and `just flash` generate it temporarily from `configs/<station>.h` and delete it automatically when finished.

Other timing and hardware constants stay grouped at the top of [`firmware/weather-station/weather-station.ino`](firmware/weather-station/weather-station.ino). The W5100 uses plain HTTP (no HTTPS/TLS).

### Compile, upload, and monitor

Serial ports vary by board and session (e.g. `/dev/ttyUSB*`, `/dev/ttyACM*`). Both `just flash` and `just monitor` auto-detect the port when exactly one board is connected; otherwise, run `arduino-cli board list` and pass `<port>` explicitly:

```bash
just compile living-room          # compile only
just flash living-room            # auto-detect port, compile, and upload
just flash living-room <port>     # explicit serial port (e.g. /dev/ttyACM0)
just monitor                      # auto-detect port at 9600 baud
just monitor <port>               # explicit serial port
arduino-cli board list            # list connected boards and ports
```

On Linux, if you have multiple boards, you can also pass a stable path from `/dev/serial/by-id/` or `/dev/serial/by-path/`.

### Current memory usage

- Flash: `30720 / 32256` bytes (95%)
- RAM: `1045 / 2048` bytes (51%)

---

## Server

```bash
docker compose up -d --build
```

Or pull the latest changes and rebuild/restart in one step:

```bash
just deploy
```

Exposed services:
- Dashboard (Svelte + Caddy): `http://localhost:3000` (proxies `/api/*` to the internal backend)
- Go API (station `POST /dados`): `http://localhost:8080`
- VictoriaMetrics (metrics / VMUI, localhost only): `http://127.0.0.1:8428/vmui/` (retention: `1y`)
- VictoriaLogs (API logs / VMUI, localhost only): `http://127.0.0.1:9428/select/vmui/` (retention: `30d`)
- VictoriaTraces (OTel traces / VMUI, localhost only): `http://127.0.0.1:10428/select/vmui/` (retention: `14d`)

Optional backend environment variables (with defaults):
- `LISTEN_ADDR` (`:8080`)
- `VICTORIA_METRICS_URL` (`http://localhost:8428`)
- `VICTORIA_LOGS_URL` (`http://localhost:9428`)
- `VICTORIA_TRACES_URL` (`http://localhost:10428/insert/opentelemetry/v1/traces`)

### Backup & Merge (VictoriaMetrics)

Two complementary mechanisms are available:

| Recipe | Format | When to use |
| --- | --- | --- |
| `just vm-snapshot` | Full storage snapshot (`vmbackup`) | Disaster recovery / full backup of the entire VictoriaMetrics volume (replaces target volume on restore via `vmrestore`) |
| `just vm-export` / `just vm-import` | JSONL (`sensor_*` series) | Migrating or merging historical data into another **running** instance without overwriting existing samples |

**Full snapshot backup** (saved to `./backups/<YYYY-MM-DD_HH-MM-SS>` without stopping the server):

```bash
just vm-snapshot
```

**Export & merge into another instance**:

```bash
just vm-export backups/export.jsonl          # export local sensor_* series
scp backups/export.jsonl <host>:~/backups/   # copy to remote host
ssh <host> 'cd <repo> && just vm-import ~/backups/export.jsonl'
```

### API Routes

| Method | Route | Description |
| --- | --- | --- |
| `GET` | `/health` | Health check (`{"status":"ok"}`) |
| `GET` | `/stations` | Lists unique values of the `station` label in VictoriaMetrics |
| `GET` | `/dados?range=1h&step=raw&station=sala&limit=0` | Returns readings from VictoriaMetrics in JSON (supports `range`, `step`: `raw`/`5m`/`10m`/`15m`/`30m`/`1h`, optional `station` and `limit`) |
| `POST` | `/dados` | Accepts a JSON reading (`station` optional; defaults to `"default"`), writes to VictoriaMetrics, and emits log/trace |

### Example `POST /dados` payload

```json
{
  "station": "sala",
  "temp": 29.4,
  "umid": 54,
  "press": 927,
  "ip": "192.168.2.106"
}
```

Response (`201 Created`):

```json
{
  "status": "saved",
  "station": "sala",
  "timestamp": "2026-12-30T23:32:20-03:00"
}
```

### Metrics stored in VictoriaMetrics

- `sensor_temp_c{station="...",ip="..."}`
- `sensor_umid_pct{station="...",ip="..."}`
- `sensor_press_hpa{station="...",ip="..."}`

---

## Local Development

If you want to run the backend or frontend locally while the databases stay in Compose:

### Backend (Go + Gin API)

```bash
cd server
go run .
```

The API listens on `http://localhost:8080` with CORS enabled.

### Frontend (Svelte + Vite)

```bash
cd frontend
npm install
npm run dev
```

Open `http://localhost:3000`. By default, the frontend points to `http://<current-host>:8080` (or set `VITE_API_URL` in `frontend/.env.local`).

To build for production:

```bash
cd frontend
npm run build
```
