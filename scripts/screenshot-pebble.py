#!/usr/bin/env python3
"""Capture or decode a pebble USB screenshot (#149).

Usage:
  python3 scripts/screenshot-pebble.py --port /dev/cu.usbmodem21101 --out /tmp/pebble.png
  python3 scripts/screenshot-pebble.py --from-file /tmp/capture.log --out /tmp/pebble.png

No third-party image libraries required (pure-stdlib PNG encoder).
"""
from __future__ import annotations

import argparse
import binascii
import struct
import sys
import time
import zlib
from pathlib import Path
from typing import Iterable


def encode_png_rgb(width: int, height: int, rgb: bytes) -> bytes:
    """Encode packed 24-bit RGB bytes as a valid PNG image."""
    if len(rgb) != width * height * 3:
        raise ValueError(f"expected {width * height * 3} RGB bytes, got {len(rgb)}")
    stride = width * 3
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0 (None)
        raw.extend(rgb[y * stride : (y + 1) * stride])

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = binascii.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), level=6))
        + chunk(b"IEND", b"")
    )


def rgb565_le_to_rgb888(data: bytes) -> bytes:
    """Convert little-endian RGB565 pixels (Arduino_Canvas order) to RGB888."""
    if len(data) % 2 != 0:
        raise ValueError("RGB565 payload must have an even byte length")
    out = bytearray((len(data) // 2) * 3)
    j = 0
    for i in range(0, len(data), 2):
        px = data[i] | (data[i + 1] << 8)
        r5 = (px >> 11) & 0x1F
        g6 = (px >> 5) & 0x3F
        b5 = px & 0x1F
        out[j] = (r5 << 3) | (r5 >> 2)
        out[j + 1] = (g6 << 2) | (g6 >> 4)
        out[j + 2] = (b5 << 3) | (b5 >> 2)
        j += 3
    return bytes(out)


def decode_lines(lines: Iterable[str]) -> tuple[int, int, int, bytes]:
    """Parse PEBBLE_RGB565 / PEBBLE_DATA / PEBBLE_END lines into (w, h, rot, rgb565)."""
    width = height = rot = 0
    started = False
    finished = False
    buf = bytearray()
    for raw in lines:
        line = raw.strip()
        if line.startswith("PEBBLE_RGB565 "):
            parts = line.split()
            if len(parts) < 3:
                raise ValueError(f"bad header: {line}")
            width = int(parts[1])
            height = int(parts[2])
            rot = int(parts[3]) if len(parts) >= 4 else 0
            buf.clear()
            started = True
        elif started and line.startswith("PEBBLE_DATA "):
            buf.extend(bytes.fromhex(line[len("PEBBLE_DATA ") :]))
        elif started and line == "PEBBLE_END":
            finished = True
            break
        elif line.startswith("ERR screenshot"):
            raise RuntimeError(line)
    if not started or not finished:
        raise ValueError("incomplete screenshot capture (missing PEBBLE_RGB565/PEBBLE_END)")
    expected = width * height * 2
    if len(buf) != expected:
        raise ValueError(f"expected {expected} bytes for {width}x{height}, got {len(buf)}")
    return width, height, rot, bytes(buf)


def capture_from_serial(port: str, baud: int, timeout: float) -> list[str]:
    import serial  # type: ignore

    lines: list[str] = []
    with serial.Serial(port, baud, timeout=0.25) as ser:
        ser.reset_input_buffer()
        ser.write(b"SCREENSHOT\n")
        ser.flush()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            raw = ser.readline()
            if not raw:
                continue
            line = raw.decode("utf-8", "replace").strip()
            if not line:
                continue
            lines.append(line)
            if line == "PEBBLE_END" or line.startswith("ERR screenshot"):
                break
    return lines


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--port", help="USB serial port (e.g. /dev/cu.usbmodem21101)")
    src.add_argument("--from-file", type=Path, help="Decode from a captured serial log")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--timeout", type=float, default=20.0)
    ap.add_argument("--out", type=Path, required=True, help="Output PNG path")
    args = ap.parse_args()

    if args.from_file:
        lines = args.from_file.read_text(encoding="utf-8", errors="replace").splitlines()
    else:
        lines = capture_from_serial(args.port, args.baud, args.timeout)

    w, h, rot, rgb565 = decode_lines(lines)
    png = encode_png_rgb(w, h, rgb565_le_to_rgb888(rgb565))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(png)
    print(f"saved {w}x{h} (rot {rot}) -> {args.out} ({len(png)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
