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

# Physical snapshot backup via vmbackup (disaster recovery / full storage)
vm-snapshot:
    #!/usr/bin/env bash
    set -euo pipefail
    mkdir -p backups
    BACKUP_DIR=$(date +%Y-%m-%d_%H-%M-%S)
    echo "Starting VictoriaMetrics snapshot backup to ./backups/${BACKUP_DIR}..."
    HOST_UID=$(id -u) HOST_GID=$(id -g) BACKUP_DIR="${BACKUP_DIR}" docker compose --profile backup run --rm vmbackup
    echo "Snapshot backup completed at ./backups/${BACKUP_DIR}"

# Export sensor_* metrics as JSONL (migration or merge into another instance)
vm-export out="backups/export.jsonl" url="http://127.0.0.1:8428":
    #!/usr/bin/env bash
    set -euo pipefail
    mkdir -p "$(dirname "{{out}}")"
    curl -sfG "{{url}}/api/v1/export" \
        --data-urlencode 'match[]={__name__=~"sensor_.*"}' \
        -o "{{out}}"
    echo "Exported $(wc -c < "{{out}}") bytes to {{out}}"

# Merge a JSONL export into a running VictoriaMetrics without overwriting existing data
vm-import file url="http://127.0.0.1:8428":
    #!/usr/bin/env bash
    set -euo pipefail
    test -f "{{file}}"
    STATUS=$(curl -s -o /dev/null -w "%{http_code}" --data-binary @"{{file}}" "{{url}}/api/v1/import")
    if [[ "${STATUS}" != "204" && "${STATUS}" != "200" ]]; then
        echo "Error: import failed with HTTP ${STATUS}" >&2
        exit 1
    fi
    echo "Imported {{file}} into {{url}} (HTTP ${STATUS})"
