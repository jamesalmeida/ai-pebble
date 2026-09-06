#!/usr/bin/env python3
"""Send Wi-Fi + device token to the pebble over USB serial.

Paste happens in this laptop terminal, not on the round screen.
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
    if serial is not None:
        ser = serial.Serial(port, baud, timeout=2, dsrdtr=False, rtscts=False)
        ser.dtr = False
        ser.rts = False
        return ser

    import termios

    fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
    attrs = termios.tcgetattr(fd)
    if hasattr(termios, "cfmakeraw"):
        termios.cfmakeraw(attrs)
    termios.cfsetispeed(attrs, termios.B115200)
    termios.cfsetospeed(attrs, termios.B115200)
    attrs[termios.CFLAG] |= termios.CREAD | termios.CLOCAL
    termios.tcsetattr(fd, termios.TCSANOW, attrs)

    class Port:
        def write(self, data: bytes) -> None:
            os.write(fd, data)

        def readline(self) -> bytes:
            buf = b""
            end = time.time() + 3
            while time.time() < end:
                try:
                    buf += os.read(fd, 1)
                except OSError:
                    break
                if buf.endswith(b"\n"):
                    break
            return buf

        def close(self) -> None:
            os.close(fd)

    return Port()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default=PORT_DEFAULT)
    parser.add_argument("--ssid")
    parser.add_argument("--password")
    parser.add_argument("--token")
    parser.add_argument(
        "--wifi-only",
        action="store_true",
        help="add/update a network; keep the token already on the pebble",
    )
    parser.add_argument(
        "--site",
        default="https://industrious-peacock-158.convex.site",
    )
    args = parser.parse_args()

    if not os.path.exists(args.port):
        print(f"pebble not on {args.port} — plug in USB", file=sys.stderr)
        return 1

    ssid = args.ssid or input("Wi-Fi name: ").strip()
    password = args.password if args.password is not None else input("Wi-Fi password: ")
    password = password.strip() if password is not None else ""
    wifi_only = args.wifi_only
    token = args.token
    if not wifi_only and token is None:
        raw = input("Device token (blank if already on the pebble): ").strip()
        if raw:
            token = raw
        else:
            wifi_only = True
    if not ssid:
        print("ssid is required", file=sys.stderr)
        return 1
    if not wifi_only and not token:
        print("token required unless already provisioned (blank token = wifi-only)", file=sys.stderr)
        return 1
    for value in (ssid, password, token or ""):
        if "\t" in value:
            print("values cannot contain tabs", file=sys.stderr)
            return 1

    if wifi_only:
        line = f"W\t{ssid}\t{password}\n"
        print("adding Wi-Fi only (keeps other networks + token)")
    else:
        line = f"P\t{ssid}\t{password}\t{token}\t{args.site}\n"
        print("saving identity + adding this Wi-Fi (keeps other networks)")
    ser = open_serial(args.port)
    try:
        ser.write(line.encode("utf-8"))
        time.sleep(0.3)
        try:
            reply = ser.readline().decode("utf-8", "replace").strip()
        except Exception:
            reply = ""
    finally:
        ser.close()
    print(reply or "sent. pebble should reboot and join Wi-Fi.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
