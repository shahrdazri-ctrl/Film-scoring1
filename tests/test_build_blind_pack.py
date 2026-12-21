#!/usr/bin/env python3
"""Regression checks for the full-length blind-pack duration contract."""

from __future__ import annotations

import argparse
import json
import sys
import tempfile
import unittest
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import build_blind_pack as pack  # noqa: E402


def write_silent_stereo_wav(path: Path, seconds: float) -> None:
    frames = int(round(seconds * 48000))
    with wave.open(str(path), "wb") as handle:
        handle.setnchannels(2)
        handle.setsampwidth(2)
        handle.setframerate(48000)
        handle.writeframes(b"\x00\x00\x00\x00" * frames)


class BlindPackDurationTests(unittest.TestCase):
    def test_duration_bounds(self) -> None:
        pack.validate_cue_duration(60.0, "clip")
        pack.validate_cue_duration(90.0, "clip")
        with self.assertRaisesRegex(ValueError, "must be 60-90 s"):
            pack.validate_cue_duration(59.99, "clip")
        with self.assertRaisesRegex(ValueError, "must be 60-90 s"):
            pack.validate_cue_duration(90.01, "clip")

    def test_builder_rejects_short_cue(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            artifacts = root / "artifacts"
            artifacts.mkdir()
            cues = []
            for key, title, filename in (
                ("intimate", "Intimate", "cue_intimate.wav"),
                ("tension", "Tension", "cue_tension.wav"),
                ("action", "Action", "cue_action.wav"),
            ):
                write_silent_stereo_wav(artifacts / filename, 2.0)
                cues.append({"key": key, "title": title, "file": filename})
            meta = artifacts / "render_meta.json"
            meta.write_text(json.dumps({"cues": cues}), encoding="utf-8")
            args = argparse.Namespace(
                artifacts=str(artifacts),
                meta=str(meta),
                out=str(root / "pack"),
                seed=hex(pack.DEFAULT_SEED),
            )
            with self.assertRaisesRegex(ValueError, "must be 60-90 s"):
                pack.build(args)
            self.assertFalse((root / "pack").exists())


if __name__ == "__main__":
    unittest.main()
