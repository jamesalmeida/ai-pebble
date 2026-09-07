import importlib.util
import io
from pathlib import Path
import struct
import unittest

spec = importlib.util.spec_from_file_location(
    "probe", Path(__file__).resolve().parents[1] / "probe-utter-stream.py")
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)


def audio(ms, size=3200):
    return {"type": 4, "bytes": size, "ms": ms}


def end(ms):
    return {"type": 5, "bytes": 0, "ms": ms}


class ProbeTest(unittest.TestCase):
    def test_continuous_and_late_end(self):
        result = probe.analyze([audio(100), audio(200), audio(300), end(9000)])
        self.assertEqual(result["model_starvations"], 0)
        self.assertEqual(result["model_empty_total_ms"], 0)
        self.assertEqual(result["audio_duration_ms"], 300)

    def test_variable_delivery_deficit(self):
        result = probe.analyze([audio(100), audio(250), audio(450), end(500)])
        self.assertEqual(result["model_starvations"], 2)
        self.assertEqual(result["model_empty_total_ms"], 150)
        self.assertEqual(result["model_empty_max_ms"], 100)
        self.assertEqual(result["hindsight_extra_start_ms"], 150)

    def test_early_burst_absorbs_later_gap(self):
        result = probe.analyze([audio(100, 9600), audio(400), end(600)])
        self.assertEqual(result["frame_gap_max_ms"], 300)
        self.assertEqual(result["model_starvations"], 0)

    def test_watermark_and_short_end(self):
        result = probe.analyze([audio(100, 1024), audio(130, 3072), end(500)])
        self.assertEqual(result["model_start_ms"], 130)
        short = probe.analyze([audio(100, 512), end(300)])
        self.assertEqual(short["model_start_ms"], 300)
        self.assertEqual(short["audio_duration_ms"], 16)
        self.assertEqual(short["model_starvations"], 0)
        self.assertNotIn("model_start_ms", probe.analyze([audio(100, 512)]))

    def test_error_and_empty(self):
        self.assertFalse(probe.analyze([{"type": 6, "bytes": 2, "ms": 5}])["complete"])
        self.assertEqual(probe.analyze([end(5)])["audio_frames"], 0)

    def test_fragmentation_byte_integrity_and_privacy(self):
        class Fragmented(io.BytesIO):
            def read(self, n):
                return super().read(min(3, n))
        pcm = bytes(range(256)) * 16
        wire = struct.pack(">BI", 3, 7) + b"private" + struct.pack(">BI", 4, len(pcm)) + pcm + struct.pack(">BI", 5, 0)
        events, saved = probe.read_frames(Fragmented(wire), lambda: 12, True)
        self.assertEqual(saved, pcm)
        self.assertEqual([e["type"] for e in events], [3, 4, 5])
        self.assertNotIn("private", str(events))
        self.assertEqual(probe.read_frames(Fragmented(wire), lambda: 12)[1], b"")

    def test_reject_bad_or_truncated_frame(self):
        for wire in [b"\x04", struct.pack(">BI", 4, 3), struct.pack(">BI", 4, 4098), struct.pack(">BI", 7, 0), struct.pack(">BI", 4, 4) + b"ab"]:
            with self.assertRaises(ValueError):
                probe.read_frames(io.BytesIO(wire), lambda: 0)


if __name__ == "__main__":
    unittest.main()
