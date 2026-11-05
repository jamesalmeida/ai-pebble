#!/usr/bin/env python3
"""Render actual firmware UI helpers on the host. Requires C++17 and Pillow."""
from pathlib import Path
import subprocess
import sys
import tempfile
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs/ui-preview"


def main():
    OUT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="pebble-ui-") as temp:
        temp = Path(temp)
        binary = temp / "render"
        subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        f"-I{ROOT / 'pebble/include'}", str(ROOT / "pebble/tests/render_ui.cpp"),
                        "-o", str(binary)], check=True)
        if "--wifi-only" in sys.argv:
            subprocess.run([str(binary), str(temp), "--wifi-only"], check=True)
            for state in ("connected", "disconnected", "searching", "trying", "add-waiting", "add-linked", "add-pairing", "add-paired", "add-connected"):
                Image.open(temp / f"wifi-{state}.ppm").save(OUT / f"wifi-{state}.png")
            print(f"Wi-Fi preview: {OUT / 'index.html'}#device-wifi")
            return
        subprocess.run([str(binary), str(temp)], check=True)
        panels = [("IDLE · FW 46", "idle-14"), ("LISTENING · FW 46", "listening-14"), ("THINKING · FW 46", "thinking-14"),
                  ("SETTINGS HOME", "settings-0"), ("SOUND", "settings-1"), ("REPLY · CONCEPT", "reply"),
                  ("DISPLAY", "settings-2"), ("SLEEP", "settings-3"), ("DEVICE", "settings-4")]
        sheet = Image.new("RGB", (1518, 1630), (18, 22, 26))
        draw = ImageDraw.Draw(sheet)
        font = ImageFont.truetype(str(ROOT / "pebble/assets/fonts/AtkinsonHyperlegible-Regular.ttf"), 26)
        for i, (name, filename) in enumerate(panels):
            image = Image.open(temp / f"{filename}.ppm")
            x, y = 20 + i % 3 * 502, 50 + i // 3 * 540
            sheet.paste(image, (x, y))
            draw.text((x+233, y-38), name, fill=(157, 177, 185), font=font, anchor="mt")
            image.save(OUT / f"{filename}.png")
        sheet.save(OUT / "overview.png")
        for name in ("settings-links-wifi", "settings-links-none"):
            Image.open(temp / f"{name}.ppm").save(OUT / f"{name}.png")
        update_panels = ("0", "42", "100", "checking", "restarting", "failed")
        for stage in update_panels:
            Image.open(temp / f"update-{stage}.ppm").save(OUT / f"update-{stage}.png")
        Image.open(temp / "talking-14.ppm").save(OUT / "talking-14.png")
        startup_sheet = Image.new("RGB", (1518, 550), (18, 22, 26))
        startup_draw = ImageDraw.Draw(startup_sheet)
        for i, concept in enumerate(("ignition", "halo", "constellation")):
            for frame in (10, 24):
                image = Image.open(temp / f"startup-{concept}-{frame}.ppm")
                image.save(OUT / f"startup-{concept}-{frame}.png")
                if frame == 24:
                    x = 20 + i*502
                    startup_sheet.paste(image, (x, 50))
                    startup_draw.text((x+233, 12), f"{chr(65+i)} · {concept.upper()}", fill=(157,177,185), font=font, anchor="mt")
        startup_sheet.save(OUT / "startup-overview.png")
        for state in ("idle", "listening", "thinking", "talking", "startup-ignition", "startup-halo", "startup-constellation"):
            frames = [Image.open(temp / f"{state}-{i}.ppm").resize((360, 360), Image.Resampling.LANCZOS) for i in range(60)]
            frames[0].save(OUT / f"{state}.gif", save_all=True, append_images=frames[1:], duration=125 if state=="talking" else 80, loop=0)
        frames = [Image.open(temp / f"motion-{i}.ppm").resize((360, 360), Image.Resampling.LANCZOS) for i in range(160)]
        frames[0].save(OUT / "motion-firmware.gif", save_all=True, append_images=frames[1:], duration=80, loop=0)
        Image.open(temp / "motion-120.ppm").save(OUT / "motion-firmware.png")
    print(f"Preview: {OUT / 'index.html'}")


if __name__ == "__main__":
    main()
