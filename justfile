# List available recipes
default:
    @just --list

# Pull latest changes and rebuild/restart the stack
deploy:
    git pull
    docker compose up -d --build

# Compile a station profile from firmware/weather-station/configs/<station>.h
compile station="default":
    #!/usr/bin/env bash
    set -euo pipefail
    trap 'rm -f firmware/weather-station/config.h' EXIT
    cp "firmware/weather-station/configs/{{station}}.h" firmware/weather-station/config.h
    arduino-cli compile --fqbn arduino:avr:uno firmware/weather-station

# Flash a station profile (auto-detects serial port when omitted)
flash station="default" port="":
    #!/usr/bin/env bash
    set -euo pipefail
    PORT=$(./firmware/scripts/resolve-serial-port.sh "{{port}}")
    echo "Using serial port: ${PORT}"
    trap 'rm -f firmware/weather-station/config.h' EXIT
    cp "firmware/weather-station/configs/{{station}}.h" firmware/weather-station/config.h
    arduino-cli compile --fqbn arduino:avr:uno firmware/weather-station
    arduino-cli upload -p "${PORT}" --fqbn arduino:avr:uno firmware/weather-station

# Open serial monitor at 9600 baud (auto-detects serial port when omitted)
monitor port="":
    #!/usr/bin/env bash
    set -euo pipefail
    PORT=$(./firmware/scripts/resolve-serial-port.sh "{{port}}")
    echo "Monitoring serial port: ${PORT}"
    arduino-cli monitor -p "${PORT}" -c baudrate=9600

# Run VictoriaMetrics backup (snapshot + vmbackup) to ./backups/<YYYY-MM-DD_HH-MM-SS>
backup-vm:
    #!/usr/bin/env bash
    set -euo pipefail
    mkdir -p backups
    BACKUP_DIR=$(date +%Y-%m-%d_%H-%M-%S)
    echo "Starting VictoriaMetrics backup to ./backups/${BACKUP_DIR}..."
    HOST_UID=$(id -u) HOST_GID=$(id -g) BACKUP_DIR="${BACKUP_DIR}" docker compose --profile backup run --rm vmbackup
    echo "Backup completed at ./backups/${BACKUP_DIR}"
