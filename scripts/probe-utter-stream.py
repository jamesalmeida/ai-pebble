#!/usr/bin/env python3
"""Measure /v1/utter delivery without changing firmware. One real History turn.

Input: 16 kHz mono PCM16 or IMA ADPCM WAV. Credentials come from local secrets.h, never argv.
Output: timing/byte counts, with optional private response WAV for listening.
The fluid playback model excludes ESP scheduling, DMA, and receiver backpressure.
"""
from __future__ import annotations

import argparse
import io
import json
from pathlib import Path
import re
import struct
import time
import urllib.error
import urllib.parse
import urllib.request
import wave

ROOT = Path(__file__).resolve().parent.parent
BYTES_PER_MS = 32
CONTENT_TYPE = "application/x-pebble-utter-v1"


def analyze(events: list[dict], prebuffer: int = 3200) -> dict:
    """Ideal player; a frame becomes usable only when its full payload arrives.

    Count empty time only before a subsequent AUDIO, never the wait for END.
    Required extra startup is hindsight for this trace, not a recommended delay.
    """
    audio = [e for e in events if e["type"] == 4 and e["bytes"]]
    terminal = next((e for e in events if e["type"] in (5, 6)), None)
    result = {"audio_frames": len(audio), "pcm_bytes": sum(e["bytes"] for e in audio),
              "complete": terminal is not None and terminal["type"] == 5}
    if not audio:
        return result
    queued = 0
    start = None
    start_index = None
    for i, event in enumerate(audio):
        queued += event["bytes"]
        if queued >= prebuffer:
            start, start_index = event["ms"], i
            break
    if start is None:
        if not result["complete"]:
            return result | {"first_audio_frame_ms": audio[0]["ms"]}
        start, start_index = terminal["ms"], len(audio) - 1
    finish = start + queued / BYTES_PER_MS
    uninterrupted_finish = finish
    gaps = []
    extra_start = 0.0
    for event in audio[start_index + 1:]:
        gap = max(0.0, event["ms"] - finish)
        if gap > 0:
            gaps.append(gap)
        extra_start = max(extra_start, event["ms"] - uninterrupted_finish)
        duration = event["bytes"] / BYTES_PER_MS
        finish = max(finish, event["ms"]) + duration
        uninterrupted_finish += duration
    return result | {
        "audio_duration_ms": result["pcm_bytes"] / BYTES_PER_MS,
        "first_audio_frame_ms": audio[0]["ms"],
        "model_start_ms": start,
        "model_starvations": len(gaps),
        "model_empty_total_ms": round(sum(gaps), 2),
        "model_empty_max_ms": round(max(gaps, default=0), 2),
        "hindsight_extra_start_ms": round(extra_start, 2),
        "frame_gap_max_ms": round(max((b["ms"] - a["ms"]
            for a, b in zip(audio, audio[1:])), default=0), 2),
    }


def read_exact(response, size: int) -> bytes:
    data = bytearray()
    while len(data) < size:
        chunk = response.read(size - len(data))
        if not chunk:
            raise ValueError("truncated framed response")
        data.extend(chunk)
    return bytes(data)


def read_frames(response, clock, keep_audio: bool = False):
    events, pcm = [], bytearray()
    while True:
        kind, size = struct.unpack(">BI", read_exact(response, 5))
        if kind not in range(1, 7) or size > 65536:
            raise ValueError("invalid frame type or size")
        if kind == 4 and (size > 4096 or size % 2):
            raise ValueError("invalid PCM frame")
        payload = read_exact(response, size)
        events.append({"type": kind, "bytes": size, "ms": round(clock(), 3)})
        if kind == 4 and keep_audio:
            pcm.extend(payload)
        if kind in (5, 6):
            return events, pcm


def config(path: Path):
    text = path.read_text()
    values = {}
    for name in ("CONVEX_SITE_URL", "DEVICE_TOKEN"):
        match = re.search(r'^\s*#define\s+' + name + r'\s+("[^"\n]*")', text, re.M)
        if not match:
            raise ValueError("missing local configuration: " + name)
        values[name] = json.loads(match[1])
    url = urllib.parse.urlsplit(values["CONVEX_SITE_URL"])
    if url.scheme != "https" or not url.hostname or url.username or url.query or url.fragment:
        raise ValueError("expected HTTPS site origin in local configuration")
    return values


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        raise ValueError("refusing to redirect authenticated probe")


def private_write(path: Path, data: bytes):
    # Never overwrite an existing capture or accidentally commit private audio.
    if path.resolve().is_relative_to(ROOT):
        raise ValueError("save private captures outside the repository (e.g. /tmp)")
    import os
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as out:
        out.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wav", nargs="?", type=Path)
    parser.add_argument("--secrets", type=Path, default=ROOT / "pebble/secrets.h")
    parser.add_argument("--trace-out", type=Path)
    parser.add_argument("--audio-out", type=Path)
    parser.add_argument("--analyze", type=Path, help="analyze saved trace; no network")
    args = parser.parse_args()
    if args.analyze:
        print(json.dumps(analyze(json.loads(args.analyze.read_text())["events"]), indent=2))
        return
    if not args.wav:
        parser.error("supply a WAV or --analyze TRACE")
    for path in (args.trace_out, args.audio_out):
        if path and (path.exists() or path.resolve().is_relative_to(ROOT)):
            parser.error("output must be a new path outside the repository")
    wav = args.wav.read_bytes()
    # fw 56 uploads IMA ADPCM (fmt 0x11, mono); `wave` cannot open it, so
    # accept it by header (Convex decodes it back to PCM16).
    ima = len(wav) > 64 and wav[:4] == b"RIFF" and wav[12:16] == b"fmt " and wav[20:24] == bytes((0x11, 0, 1, 0))
    if not ima:
        with wave.open(io.BytesIO(wav)) as source:
            if (source.getnchannels(), source.getsampwidth(), source.getframerate(), source.getcomptype()) != (1, 2, 16000, "NONE"):
                parser.error("input must be 16 kHz mono PCM16 WAV (or IMA ADPCM)")
            if not 0 < source.getnframes() <= 16000 * 15:
                parser.error("input must be 0–15 seconds")
    settings = config(args.secrets)
    request = urllib.request.Request(settings["CONVEX_SITE_URL"].rstrip("/") + "/v1/utter",
        data=wav, headers={"Authorization": "Bearer " + settings["DEVICE_TOKEN"],
                          "Content-Type": "audio/wav", "X-Pebble-Stream": "1", "X-Thread": "new"})
    print("Sending one diagnostic utterance (creates a new History thread).", flush=True)
    start = time.monotonic()
    clock = lambda: (time.monotonic() - start) * 1000
    with urllib.request.build_opener(NoRedirect).open(request, timeout=150) as response:
        headers_ms = clock()
        if response.headers.get_content_type() != CONTENT_TYPE:
            raise ValueError("server did not return a framed utter stream")
        events, pcm = read_frames(response, clock, bool(args.audio_out))
    trace = {"headers_ms": round(headers_ms, 3), "events": events,
             "scope": "laptop HTTP arrival; excludes ESP Wi-Fi, scheduling and DMA"}
    if args.trace_out:
        private_write(args.trace_out, json.dumps(trace, indent=2).encode())
    if args.audio_out and pcm:
        output = io.BytesIO()
        with wave.open(output, "wb") as destination:
            destination.setnchannels(1)
            destination.setsampwidth(2)
            destination.setframerate(16000)
            destination.writeframes(pcm)
        private_write(args.audio_out, output.getvalue())
    print(json.dumps({"headers_ms": trace["headers_ms"], **analyze(events)}, indent=2))
    if events[-1]["type"] == 6:
        raise ValueError("server sent ERROR; any saved audio is incomplete")


if __name__ == "__main__":
    try:
        main()
    except urllib.error.HTTPError as error:
        raise SystemExit(f"probe HTTP {error.code}; response body withheld") from None
    except urllib.error.URLError:
        raise SystemExit("probe network/TLS failure; details withheld to protect configuration") from None
    except (ValueError, OSError) as error:
        raise SystemExit(str(error)) from None
