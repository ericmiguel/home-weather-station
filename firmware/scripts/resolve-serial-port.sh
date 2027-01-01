#!/usr/bin/env bash
# Resolve an explicit serial port or auto-detect a single connected board.
set -euo pipefail

if [[ $# -ge 1 && -n "$1" ]]; then
    printf '%s\n' "$1"
    exit 0
fi

mapfile -t ports < <(
    arduino-cli board list --format json \
    | jq -r '
        .detected_ports[]?
        | .port
        | select(.protocol == "serial" and (.address | startswith("/dev/ttyS") | not))
        | .address
    '
)

case "${#ports[@]}" in
    1)
        printf '%s\n' "${ports[0]}"
        ;;
    0)
        echo "Error: no serial board detected. Connect a board or pass a port explicitly (e.g. just flash default /dev/ttyUSB0)." >&2
        exit 1
        ;;
    *)
        echo "Error: multiple serial ports detected. Pass one explicitly: ${ports[*]}" >&2
        exit 1
        ;;
esac
