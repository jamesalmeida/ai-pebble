#!/usr/bin/env bash
# Restore Waveshare stock firmware on the ESP32-S3-Touch-AMOLED-1.75C.
set -euo pipefail

PORT="${1:-/dev/ttyACM0}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMG="$ROOT/factory-firmware/official/ESP32-S3-Touch-AMOLED-1.75C-FactoryOnly-260114.bin"
ESPTOOL="${ESPTOOL:-esptool}"

if [[ ! -f "$IMG" ]]; then
  echo "factory image missing, fetching..." >&2
  "$ROOT/scripts/fetch-official-firmware.sh"
fi
if [[ ! -e "$PORT" ]]; then
  echo "serial port not found: $PORT" >&2
  exit 1
fi

exec "$ESPTOOL" --chip esp32s3 --port "$PORT" --baud 460800 --no-stub \
  --before default-reset --after hard-reset \
  write-flash --flash-mode dio --flash-size 32MB --flash-freq 80m \
  0x0 "$IMG"
