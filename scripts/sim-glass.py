#!/usr/bin/env python3
"""Build and run the CO5300 liquid-glass partial-update simulator.

Compiles pebble/tests/glass_sim.cpp (which runs the exact C++17 firmware
headers ui_dirty.h + ui_glass.h), verifies bit-exact CO5300 partial-update
correctness across rotations 0..3, and exports a contact sheet PNG + 60 FPS MP4
showing both the clean AMOLED output and live dirty-tile heatmap.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs/ui-preview"


def main():
    fps = 60
    rot = 1
    skip_video = "--no-video" in sys.argv
    OUT.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="pebble-glass-sim-") as tmp:
        tmp_path = Path(tmp)
        binary = tmp_path / "glass_sim"
        cmd = [
            "c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
            f"-I{ROOT / 'pebble/include'}",
            str(ROOT / "pebble/tests/glass_sim.cpp"),
            "-o", str(binary),
        ]
        subprocess.run(cmd, check=True)

        print("Running bit-exact CO5300 partial-update verification (rot 0..3)...")
        subprocess.run([str(binary), "--test"], check=True)

        contact_ppm = tmp_path / "glass-contact.ppm"
        subprocess.run([str(binary), "--contact", str(contact_ppm)], check=True)
        contact_png = OUT / "glass-contact.png"
        Image.open(contact_ppm).save(contact_png)
        print(f"Saved contact sheet: {contact_png}")

        if not skip_video:
            mp4_path = OUT / "glass-sim-60fps.mp4"
            sim_proc = subprocess.Popen(
                [str(binary), "--stream-rgb", str(fps), str(rot)],
                stdout=subprocess.PIPE,
            )
            ff_cmd = [
                "ffmpeg", "-y", "-loglevel", "error",
                "-f", "rawvideo", "-pix_fmt", "rgb24",
                "-s", "960x480", "-r", str(fps),
                "-i", "pipe:0",
                "-c:v", "libx264", "-pix_fmt", "yuv420p",
                "-crf", "16", "-preset", "fast",
                "-movflags", "+faststart",
                str(mp4_path),
            ]
            ff_proc = subprocess.Popen(ff_cmd, stdin=sim_proc.stdout)
            sim_proc.stdout.close()
            ff_rc = ff_proc.wait()
            sim_rc = sim_proc.wait()
            if sim_rc != 0 or ff_rc != 0:
                raise RuntimeError(f"Video export failed (sim={sim_rc}, ffmpeg={ff_rc})")
            print(f"Saved 60 FPS preview video: {mp4_path}")


if __name__ == "__main__":
    main()
