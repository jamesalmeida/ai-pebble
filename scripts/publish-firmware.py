#!/usr/bin/env python3
"""Upload pebble/.pio/.../firmware.bin to Convex for OTA.

Needs FIRMWARE_PUBLISH_SECRET in the environment or web/.env.local.
Does not print the secret.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import ssl
import sys
import urllib.error
import urllib.request

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
DEFAULT_BIN = os.path.join(
    ROOT, "pebble", ".pio", "build", "esp32s3_175c", "firmware.bin"
)
DEFAULT_SITE = "https://industrious-peacock-158.convex.site"
INI = os.path.join(ROOT, "pebble", "platformio.ini")
ENV_LOCAL = os.path.join(ROOT, "web", ".env.local")


def _load_env_local() -> None:
    if not os.path.isfile(ENV_LOCAL):
        return
    with open(ENV_LOCAL, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, _, val = line.partition("=")
            key = key.strip()
            val = val.strip().strip('"').strip("'")
            if " #" in val:
                val = val.split(" #", 1)[0].strip()
            os.environ.setdefault(key, val)


def _fw_version() -> int:
    with open(INI, encoding="utf-8") as f:
        text = f.read()
    m = re.search(r"-DFW_VERSION=(\d+)", text)
    if not m:
        raise SystemExit("no -DFW_VERSION in pebble/platformio.ini")
    return int(m.group(1))


def main() -> int:
    _load_env_local()
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bin", default=DEFAULT_BIN)
    p.add_argument("--site", default=os.environ.get("CONVEX_SITE_URL", DEFAULT_SITE))
    p.add_argument("--version", type=int, default=0)
    p.add_argument("--secret", default=os.environ.get("FIRMWARE_PUBLISH_SECRET", ""))
    args = p.parse_args()

    version = args.version or _fw_version()
    secret = args.secret.strip()
    if len(secret) < 16:
        print(
            "set FIRMWARE_PUBLISH_SECRET (env, web/.env.local, or --secret)",
            file=sys.stderr,
        )
        return 1
    if not os.path.isfile(args.bin):
        print(f"missing {args.bin} — build first", file=sys.stderr)
        return 1

    data = open(args.bin, "rb").read()
    sha = hashlib.sha256(data).hexdigest()
    url = args.site.rstrip("/") + "/v1/firmware"
    req = urllib.request.Request(url, data=data, method="PUT")
    req.add_header("Authorization", f"Bearer {secret}")
    req.add_header("Content-Type", "application/octet-stream")
    req.add_header("X-Firmware-Version", str(version))
    ctx = ssl.create_default_context()
    try:
        with urllib.request.urlopen(req, context=ctx, timeout=120) as resp:
            body = resp.read().decode("utf-8", "replace")
            print(f"published fw {version} {len(data)} bytes sha256 {sha}")
            print(body)
    except urllib.error.HTTPError as exc:
        err = exc.read().decode("utf-8", "replace")
        print(f"HTTP {exc.code} {err}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
