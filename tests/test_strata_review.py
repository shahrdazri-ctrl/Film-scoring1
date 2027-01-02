"""Checks for exporting Strata's blind listening pairs."""

import csv
import shutil
import sys
import tempfile
import unittest
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from match_scoring import reel
from strata_review import read_pairs


class ListeningRoomTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.rows = [[f"{n:02}-A-B", version, f"{n:02}-{side}.wav"]
                     for n in range(1, 55)
                     for side, version in zip("BA", ["Before", "After"])]

    def pairs(self):
        with (self.root / "Measurements.csv").open("w", newline="", encoding="utf-8") as f:
            writer = csv.writer(f)
            writer.writerow(["Excerpt", "Version", "Blind file"])
            writer.writerows(reversed(self.rows))
        return read_pairs(self.root)

    def test_order_and_assignment(self):
        self.assertEqual(self.pairs()[0], ("01", {"name": "A-B", "A": "After", "B": "Before"}))

    def test_ambiguous_assignment(self):
        self.rows[0][2] = "01-A.wav"
        with self.assertRaises(ValueError):
            self.pairs()

    def test_missing_print(self):
        self.rows.pop()
        with self.assertRaises(ValueError):
            self.pairs()

    def test_duplicates(self):
        self.rows[0][1] = "After"
        with self.assertRaises(ValueError):
            self.pairs()

    @unittest.skipUnless(shutil.which("ffmpeg"), "MP3 export requires FFmpeg with libmp3lame")
    def test_reel_uses_literal_filenames(self):
        files = [self.root / name for name in ["Glass Meridian.wav", "Player's second take.wav"]]
        for file in files:
            with wave.open(str(file), "wb") as f:
                f.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
                f.writeframes(bytes(4 * 4800))
        output = self.root / "Blind comparison.mp3"
        reel(files, output)
        self.assertGreater(output.stat().st_size, 0)
