#!/usr/bin/env bash
# Download Waveshare's published factory image if it is not already local.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="$ROOT/factory-firmware/official/ESP32-S3-Touch-AMOLED-1.75C-FactoryOnly-260114.bin"
URL="https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C/raw/main/Firmware/ESP32-S3-Touch-AMOLED-1.75C-FactoryOnly-260114.bin"
EXPECT_SHA256="46e65fb708f325f6830d6f14ecbba3d357dbdab6a939e13fdf2206e147c063d2"

mkdir -p "$(dirname "$DEST")"
if [[ -f "$DEST" ]]; then
  GOT="$(sha256sum "$DEST" | awk '{print $1}')"
  if [[ "$GOT" == "$EXPECT_SHA256" ]]; then
    echo "already present: $DEST"
    exit 0
  fi
  echo "checksum mismatch, re-downloading" >&2
fi

curl -L --fail --retry 3 --retry-delay 2 -o "$DEST" "$URL"
GOT="$(sha256sum "$DEST" | awk '{print $1}')"
if [[ "$GOT" != "$EXPECT_SHA256" ]]; then
  echo "download checksum mismatch: $GOT" >&2
  exit 1
fi
echo "wrote $DEST"
