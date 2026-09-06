#!/usr/bin/env python3
"""Ask the running pebble to OTA over USB serial (app must be alive).

Does not flash via ROM. For bricks use flash-pebble.py.
"""
from __future__ import annotations

import argparse
import os
import sys
import time

PORT_DEFAULT = "/dev/ttyACM0"


def open_serial(port: str, baud: int = 115200):
    try:
        import serial  # type: ignore
    except ImportError:
        serial = None
    if serial is None:
        print("need pyserial (use /tmp/espvenv/bin/python)", file=sys.stderr)
        raise SystemExit(1)
    ser = serial.Serial(port, baud, timeout=1, dsrdtr=False, rtscts=False)
    ser.dtr = False
    ser.rts = False
    return ser


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", default=os.environ.get("PEBBLE_PORT", PORT_DEFAULT))
    p.add_argument(
        "--force",
        action="store_true",
        help="download even if Convex version == running fw",
    )
    p.add_argument("--seconds", type=int, default=180)
    args = p.parse_args()
    if not os.path.exists(args.port):
        print(f"pebble not on {args.port}", file=sys.stderr)
        return 1

    cmd = "OTA FORCE\n" if args.force else "OTA\n"
    ser = open_serial(args.port)
    try:
        ser.reset_input_buffer()
        ser.write(cmd.encode("utf-8"))
        ser.flush()
        print(f"sent {cmd.strip()} — watching serial {args.seconds}s")
        end = time.time() + args.seconds
        while time.time() < end:
            line = ser.readline()
            if not line:
                if not os.path.exists(args.port):
                    print("port dropped (reboot is success)")
                    return 0
                continue
            text = line.decode("utf-8", "replace").rstrip()
            if text:
                print(text)
            if text.startswith("OK ota current") or text.startswith("OK ota none"):
                return 0
            if text.startswith("ERR ota"):
                return 2
            if text.startswith("OK ota reboot"):
                return 0
    except OSError as exc:
        print(f"serial closed ({exc}) — likely reboot")
        return 0
    finally:
        try:
            ser.close()
        except Exception:
            pass
    print("timeout waiting for OTA", file=sys.stderr)
    return 3


if __name__ == "__main__":
    raise SystemExit(main())
