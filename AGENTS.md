# AGENTS.md

Guidelines for AI coding agents working in this repository.

## Project Overview

Local weather station and observability stack:
- **Firmware (`firmware/weather-station/weather-station.ino`)**: Arduino Uno + Ethernet Shield W5100 + MAX7219 8×32 LED matrix + DHT11 + BMP180. Posts JSON readings over plain HTTP every 60s to `:8080/dados`.
- **Backend (`server/`)**: Go + Gin REST API (`main.go`, `metrics.go`, `telemetry.go`). Writes/queries metrics in **VictoriaMetrics**, emits async structured JSON logs to **VictoriaLogs**, and exports OpenTelemetry traces to **VictoriaTraces**.
- **Frontend (`frontend/`)**: Svelte 5 + Vite + Tailwind CSS v4 + Chart.js, served by **Caddy** (proxies `/api/*` → `backend:8080`, stripping the `/api` prefix).
- **Orchestration (`compose.yml`)**: Single Compose file running all 5 services plus an on-demand `vmbackup` job (`profiles: ["backup"]`).

## Repository Map

- `firmware/weather-station/weather-station.ino` — Arduino sketch (kept in a matching folder name as required by `arduino-cli`).
- `firmware/weather-station/configs/config.example.h` — Template for per-station gitignored profiles (`configs/<station>.h`).
- `compose.yml` — Full stack (`victoria-metrics`, `victoria-logs`, `victoria-traces`, `backend`, `frontend`, `vmbackup`).
- `server/main.go` — Gin routes (`/health`, `/stations`, `/dados`), CORS, tracing/logging middleware.
- `server/metrics.go` — VictoriaMetrics HTTP client (Prometheus import, `/api/v1/export`, label values).
- `server/telemetry.go` — OTel OTLP/HTTP tracer (`VictoriaTraces`) and non-blocking JSON logger (`VictoriaLogs`).
- `server/Dockerfile` — Multi-stage build (`golang:alpine` → `alpine:3.21`).
- `frontend/src/App.svelte` — Dashboard layout, 10s polling, station filter.
- `frontend/src/lib/api.js` — REST client (`VITE_API_URL` or `http://<hostname>:8080`).
- `frontend/src/lib/MetricCard.svelte` — Summary metric card component.
- `frontend/src/lib/LineChart.svelte` — Chart.js wrapper component.
- `frontend/Caddyfile` & `frontend/Dockerfile` — Static SPA serving + `/api/*` reverse proxy.
- `justfile` — Task runner recipes (`deploy`, `compile`, `flash`, `monitor`, `vm-snapshot`, `vm-export`, `vm-import`).

## Key Constraints & Conventions

- **Arduino Uno hardware limits**: Flash usage is ~95% (`30720 / 32256` bytes). Avoid heavy libraries (e.g., `MD_Parola`). Pin `D10` is reserved for W5100 CS; MAX7219 CS must stay on `D7`; SD CS (`D4`) is pulled `HIGH`. W5100 only supports plain HTTP (no TLS).
- **Per-station firmware config**: Keep station profiles under `firmware/weather-station/configs/<station>.h` (gitignored; template at `configs/config.example.h`). Do not leave a standalone `config.h` in `firmware/weather-station/` — `just compile` and `just flash` generate it temporarily and remove it on exit. Every station on the same LAN needs a unique MAC address.
- **Backward compatibility**: The current sketch does not send a `station` field. Keep `POST /dados` defaulting missing `station` to `"default"`, and keep port `8080` exposed on `backend` so the Arduino does not need reflashing.
- **Pure JSON API**: Do not serve HTML or HTMX fragments from `server/`. Keep CORS enabled for local dev outside Caddy.
- **Non-blocking telemetry**: Logs sent to VictoriaLogs must remain asynchronous/non-blocking so observability outages do not break API requests. Attach `trace_id` and `span_id` whenever a valid span context exists.
- **Svelte 5 runes**: Use `$state`, `$derived`, and `$effect` consistently in `frontend/src/`.
- **Compose naming**: Keep the file named `compose.yml` (not `docker-compose.yml`). Use `docker compose` (v2 syntax).
- **Backups**: `./backups/` is gitignored; `vmbackup` runs only under `--profile backup`.

## Common Commands

```bash
# Start/rebuild full stack
docker compose up -d --build

# Validate Compose (including backup profile)
docker compose --profile backup config --quiet

# Check backend Go code
cd server && go vet ./... && go build -o arduino-sensor-server .

# Build frontend (matches Docker/Caddy config)
VITE_API_URL=/api npm --prefix frontend run build

# Pull latest changes and rebuild/restart stack
just deploy

# Run incremental VictoriaMetrics snapshot backup
just vm-snapshot

# Export / merge sensor_* metrics as JSONL
just vm-export backups/export.jsonl
just vm-import backups/export.jsonl

# Arduino compile / upload / monitor (ephemeral config.h; serial port auto-detected)
just compile default
just flash default
just flash default <port>
just monitor
arduino-cli board list
```

## Service Ports & Endpoints

- `3000` — Frontend (Caddy + Svelte); `/api/*` proxies to `backend:8080`
- `8080` — Go API (`GET /health`, `GET /stations`, `GET /dados`, `POST /dados`)
- `8428` — VictoriaMetrics (`1y` retention, VMUI at `/vmui/`)
- `9428` — VictoriaLogs (`30d` retention, VMUI at `/select/vmui/`)
- `10428` — VictoriaTraces (`14d` retention, VMUI at `/select/vmui/`)
