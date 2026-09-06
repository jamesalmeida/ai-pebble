#!/usr/bin/env python3
"""Flash pebble firmware over flaky ESP32-S3 USB-Serial/JTAG.

Keeps one ROM-loader session and writes 4KiB sectors with 64-byte USB-JTAG
packets. Reconnects only on errors. Default is app @ 0x10000 plus otadata @
0xe000 (so USB recovery boots ota_0 after a previous OTA). The Arduino app is
dead during this write — no on-screen %. Prefer OTA (publish-firmware.py +
ota-pebble.py) when the pebble is alive on Wi-Fi. --full also rewrites
bootloader/partitions.
"""
from __future__ import annotations

import argparse
import os
import sys
import time

BLOCK = 0x40
CHUNK = 0x1000
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def _patch_esptool() -> None:
    from esptool.loader import ESPLoader
    from esptool.targets.esp32s3 import ESP32S3ROM, ESP32S3StubLoader

    for cls in (ESPLoader, ESP32S3ROM, ESP32S3StubLoader):
        cls.FLASH_WRITE_SIZE = BLOCK
        cls.ESP_RAM_BLOCK = BLOCK


def _close(esp) -> None:
    port = getattr(esp, "_port", None) if esp is not None else None
    if port is None:
        return
    for fn in ("cancel_read", "cancel_write", "reset_input_buffer", "close"):
        try:
            getattr(port, fn)()
        except Exception:
            pass


def _connect(port: str, baud: int, mode: str):
    from esptool.cmds import attach_flash, detect_chip

    esp = None
    try:
        esp = detect_chip(port, baud, connect_mode=mode)
        try:
            esp.disable_watchdogs()
        except Exception:
            pass
        attach_flash(esp)
        return esp
    except Exception:
        _close(esp)
        raise


def _write(esp, addr: int, data: bytes) -> None:
    from esptool.cmds import write_flash

    write_flash(
        esp,
        [(addr, data)],
        flash_mode="keep",
        flash_size="keep",
        flash_freq="keep",
        no_compress=True,
        force=True,
        no_progress=True,
    )


def _chunks(path: str, offset: int) -> list[tuple[int, bytes]]:
    data = open(path, "rb").read()
    if len(data) % CHUNK:
        data += b"\xff" * (CHUNK - (len(data) % CHUNK))
    return [(offset + i, data[i : i + CHUNK]) for i in range(0, len(data), CHUNK)]


def main() -> int:
    sys.stdout.reconfigure(line_buffering=True)
    cfg = os.path.join(os.path.dirname(__file__), "esptool.cfg")
    if os.path.isfile(cfg):
        os.environ.setdefault("ESPTOOL_CFGFILE", cfg)
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", default=os.environ.get("PEBBLE_PORT", "/dev/ttyACM0"))
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument(
        "--build",
        default=os.path.join(ROOT, "pebble", ".pio", "build", "esp32s3_175c"),
    )
    p.add_argument(
        "--full",
        action="store_true",
        help="also rewrite bootloader/partitions (recovery). Default is app only.",
    )
    p.add_argument(
        "--from-addr",
        type=lambda s: int(s, 0),
        default=0,
        help="skip sectors below this address (resume).",
    )
    args = p.parse_args()

    build = os.path.abspath(args.build)
    firmware = os.path.join(build, "firmware.bin")
    bootloader = os.path.join(build, "bootloader.bin")
    partitions = os.path.join(build, "partitions.bin")
    boot_app0 = os.path.join(build, "boot_app0.bin")
    if not os.path.isfile(boot_app0):
        boot_app0 = os.path.join(
            os.path.expanduser("~"),
            ".platformio",
            "packages",
            "framework-arduinoespressif32",
            "tools",
            "partitions",
            "boot_app0.bin",
        )
    if not os.path.isfile(firmware):
        print(f"missing {firmware}", file=sys.stderr)
        return 1

    _patch_esptool()

    jobs: list[tuple[str, list[tuple[int, bytes]]]] = [
        ("app", _chunks(firmware, 0x10000)),
    ]
    if args.full:
        jobs.append(("partitions", _chunks(partitions, 0x8000)))
        jobs.append(("boot_app0", _chunks(boot_app0, 0xE000)))
        jobs.append(("bootloader", _chunks(bootloader, 0x0)))
    elif os.path.isfile(boot_app0):
        # After an OTA the chip may boot ota_1. USB writes ota_0 @ 0x10000;
        # reset otadata so ROM recovery actually runs that image.
        jobs.insert(0, ("otadata", _chunks(boot_app0, 0xE000)))
    if args.from_addr:
        jobs = [
            (name, [p for p in parts if p[0] >= args.from_addr])
            for name, parts in jobs
        ]
        jobs = [(n, p) for n, p in jobs if p]

    total = sum(len(parts) for _, parts in jobs)
    print(f"{total} sectors, 64-byte USB-JTAG, in-process, timeout 2s")

    esp = None
    mode = "default-reset"
    done = 0
    t0 = time.time()
    for name, parts in jobs:
        print(f"== {name} ==")
        i = 0
        retries = 0
        while i < len(parts):
            addr, data = parts[i]
            try:
                if esp is None:
                    if not os.path.exists(args.port) or not os.access(args.port, os.W_OK):
                        time.sleep(0.2)
                        continue
                    esp = _connect(args.port, args.baud, mode)
                    mode = "no-reset"
                _write(esp, addr, data)
                done += 1
                i += 1
                retries = 0
                dt = time.time() - t0
                print(f"  {done}/{total}  {name} @0x{addr:06x}  {dt:5.1f}s")
            except Exception as exc:
                msg = str(exc)
                print(f"  fail @0x{addr:06x}: {msg}")
                _close(esp)
                esp = None
                mode = "default-reset"
                busy = "Resource temporarily unavailable" in msg or "port is busy" in msg
                time.sleep(1.0 if busy else 0.3)
                retries += 1
                if retries > 20:
                    print("too many retries", file=sys.stderr)
                    return 2

    if esp is not None:
        try:
            print("watchdog reset")
            esp.watchdog_reset()
        except Exception:
            pass
        _close(esp)
    print(f"done in {time.time() - t0:.1f}s")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
