import importlib.util
import pathlib
import struct
import unittest
import zlib

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "screenshot-pebble.py"
spec = importlib.util.spec_from_file_location("screenshot_pebble", SCRIPT)
assert spec and spec.loader
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)


class ScreenshotPebbleTests(unittest.TestCase):
    def test_decode_and_png_roundtrip(self):
        # 2x2 RGB565 LE: pure red (0xF800), pure green (0x07E0), pure blue (0x001F), white (0xFFFF)
        pixels = struct.pack("<HHHH", 0xF800, 0x07E0, 0x001F, 0xFFFF)
        lines = [
            "noise before capture",
            "PEBBLE_RGB565 2 2 1",
            f"PEBBLE_DATA {pixels[:4].hex()}",
            f"PEBBLE_DATA {pixels[4:].hex()}",
            "PEBBLE_END",
        ]
        w, h, rot, raw = mod.decode_lines(lines)
        self.assertEqual((w, h, rot), (2, 2, 1))
        self.assertEqual(raw, pixels)

        rgb = mod.rgb565_le_to_rgb888(raw)
        self.assertEqual(
            list(rgb),
            [255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255],
        )

        png = mod.encode_png_rgb(w, h, rgb)
        self.assertTrue(png.startswith(b"\x89PNG\r\n\x1a\n"))
        # Verify IHDR dimensions and decompressed IDAT scanlines.
        ihdr_len = struct.unpack(">I", png[8:12])[0]
        self.assertEqual(png[12:16], b"IHDR")
        pw, ph = struct.unpack(">II", png[16:24])
        self.assertEqual((pw, ph), (2, 2))
        idat_off = 16 + ihdr_len + 4
        idat_len = struct.unpack(">I", png[idat_off : idat_off + 4])[0]
        self.assertEqual(png[idat_off + 4 : idat_off + 8], b"IDAT")
        inflated = zlib.decompress(png[idat_off + 8 : idat_off + 8 + idat_len])
        self.assertEqual(
            inflated,
            b"\x00\xff\x00\x00\x00\xff\x00" + b"\x00\x00\x00\xff\xff\xff\xff",
        )

    def test_rejects_busy_or_truncated(self):
        with self.assertRaises(RuntimeError):
            mod.decode_lines(["ERR screenshot busy"])
        with self.assertRaises(ValueError):
            mod.decode_lines(["PEBBLE_RGB565 2 2 0", "PEBBLE_DATA 0000", "PEBBLE_END"])


if __name__ == "__main__":
    unittest.main()
