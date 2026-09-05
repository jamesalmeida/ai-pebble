#!/usr/bin/env bash
# Read the entire 32 MiB flash from a connected 1.75C board.
set -euo pipefail

PORT="${1:-/dev/ttyACM0}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${2:-$ROOT/factory-firmware/device-dump/flash-32MB.bin}"
ESPTOOL="${ESPTOOL:-esptool}"

mkdir -p "$(dirname "$OUT")"
exec "$ESPTOOL" --chip esp32s3 --port "$PORT" --no-stub \
  --before default-reset --after hard-reset \
  read-flash 0 0x2000000 "$OUT"
