"""Package the matched Strata WAV pairs for an offline, level-matched listening session."""

import argparse
import base64
import csv
import json
import math
import tempfile
import wave
from pathlib import Path

from match_scoring import ffmpeg, measure


GROUPS = ("Keys", "Strings", "Brass", "Voices", "Textures", "Pulses", "Bass", "Effects", "Scoring")


def read_pairs(root):
    """Take the random assignment from the WAV pack so the same notes work for both."""
    pairs = {}
    with (root / "Measurements.csv").open(newline="", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            index, name = row["Excerpt"].split("-", 1)
            if index not in {f"{n:02}" for n in range(1, 55)} or not name:
                raise ValueError(f"Unexpected program {index}")
            version = row["Version"]
            if version not in ("Before", "After"):
                raise ValueError(f"Unexpected version {version}")
            filename = row["Blind file"]
            if filename not in (f"{index}-A.wav", f"{index}-B.wav"):
                raise ValueError(f"Unexpected assignment {filename}")
            pair = pairs.setdefault(index, {"name": name})
            side = filename[3]
            if name != pair["name"] or side in pair:
                raise ValueError(f"Inconsistent pair {index}")
            pair[side] = version
    if len(pairs) != 54 or any({p.get("A"), p.get("B")} != {"Before", "After"} for p in pairs.values()):
        raise ValueError("Expected all 54 pairs with two different versions in each")
    return sorted(pairs.items())


def build(root, output):
    items = []
    measurements = []
    with tempfile.TemporaryDirectory() as scratch:
        for index, pair in read_pairs(root):
            item = dict(id=index, name=pair["name"], group=GROUPS[(int(index) - 1) // 6],
                        after="A" if pair["A"] == "After" else "B")
            levels = []
            for side in ("A", "B"):
                source = root / "Blind" / f"{index}-{side}.wav"
                with wave.open(str(source)) as wav:
                    if wav.getparams()[:4] != (2, 3, 48000, 480000):
                        raise ValueError(f"Expected ten seconds of stereo 48 kHz 24-bit PCM in {source}")
                # One extra dB of headroom for MP3 reconstruction, identical for both versions.
                mp3 = Path(scratch) / "preview.mp3"
                ffmpeg("-v", "error", "-i", source, "-map_metadata", "-1", "-af", "volume=-1dB",
                       "-c:a", "libmp3lame", "-b:a", "256k", mp3)
                level, peak = measure(mp3)
                if not (math.isfinite(level) and math.isfinite(peak) and peak <= -1.):
                    raise ValueError(f"Invalid preview or excessive true peak in {source}")
                levels.append(level)
                measurements.append([index, side, level, peak])
                item[side] = base64.b64encode(mp3.read_bytes()).decode("ascii")
            if abs(levels[0] - levels[1]) > .35:
                raise ValueError(f"Preview levels differ by more than 0.35 LU in {index}")
            items.append(item)
            print(index, pair["name"], levels, flush=True)
    text = json.dumps(items, separators=(",", ":")).replace("<", r"\u003c")
    template = Path(__file__).with_name("strata_review.html").read_text(encoding="utf-8")
    output.mkdir(parents=True, exist_ok=True)
    (output / "Listening-room.html").write_text(template.replace("/*PRINTS*/[]", text), encoding="utf-8")
    with (output / "Preview-levels.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["Program", "Side", "LUFS", "dBTP"])
        writer.writerows(measurements)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("matched", type=Path, help="Output directory of match_scoring.py")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build(args.matched, args.output)
