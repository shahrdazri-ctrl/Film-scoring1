"""Prepare whole-excerpt A/B and coded WAV sets from two scoring_comparison renders."""

import argparse
import csv
import json
from pathlib import Path
import random
import shutil
import subprocess


def ffmpeg(*args):
    return subprocess.run(
        ["ffmpeg", "-hide_banner", "-nostdin", "-y", *args],
        check=True, capture_output=True, text=True,
    ).stderr


def measure(path):
    # First pass only. Discard the filtered audio and read input statistics.
    result = ffmpeg("-i", path, "-af", "loudnorm=print_format=json", "-f", "null", "-")
    stats = json.loads(result[result.rindex("{"):result.rindex("}")+1])
    return float(stats["input_i"]), float(stats["input_tp"])


def reel(clips, output):
    # Pass literal paths to FFmpeg. The concat demuxer leaves URI escapes
    # such as %20 in filenames, so it could not find Glass Meridian.wav.
    inputs = [arg for clip in clips for arg in ("-i", clip)]
    streams = "".join(f"[{i}:a]" for i in range(len(clips)))
    ffmpeg("-v", "error", *inputs, "-filter_complex",
           f"{streams}concat=n={len(clips)}:v=0:a=1", "-c:a", "libmp3lame",
           "-b:a", "256k", output)


def match(before, after, output, seed):
    sources = sorted(before.glob("*.wav"))
    if not sources or [x.name for x in sources] != sorted(x.name for x in after.glob("*.wav")):
        raise ValueError("Expected identical sets of WAV filenames")
    rng = random.Random(seed)
    hidden = output / "Blind"
    for folder in ("Before", "After", "Blind"):
        (output / folder).mkdir(parents=True, exist_ok=True)
    rows = []
    pairs = []
    for index, original in enumerate(sources, 1):
        takes = [original, after / original.name]
        measurements = [measure(x) for x in takes]
        target = min(-23., *(i - peak - 2.1 for i, peak in measurements))
        matched = []
        codes = rng.sample(["A", "B"], 2)
        for source, (level, tp), label, code in zip(takes, measurements, ["Before", "After"], codes):
            dest = output / label / original.name
            gain = target - level
            ffmpeg("-v", "error", "-i", source, "-map_metadata", "-1", "-af",
                   f"volume={gain:.5f}dB:precision=double", "-ar", "48000", "-c:a", "pcm_s24le", dest)
            printed, peak = measure(dest)
            if peak > -1.9:
                raise ValueError(f"Peak too high in {dest}")
            matched.append(printed)
            blind = f"{index:02}-{code}.wav"
            shutil.copyfile(dest, hidden / blind)
            rows.append([original.stem, label, level, tp, round(gain, 2), printed, peak, blind])
            if index <= 5:
                pairs.append(dest)
        if abs(matched[0] - matched[1]) > .3:
            raise ValueError(f"Loudness mismatch for {original.name}")
    with (output / "Measurements.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Excerpt", "Version", "Input LUFS", "Input dBTP", "Gain dB", "LUFS", "dBTP", "Blind file"])
        w.writerows(rows)
    reel(pairs, output / "Listening-reel.mp3")
    (hidden / "Listen.txt").write_text(
        "Play each number as a pair at a fixed monitor level. Try headphones and mono.\n"
        "Log your preference (A, B or tie), a timestamp and what you heard.\n"
        "Would you keep it for a paid cue? Which edits would it need under dialogue?\n"
        "Keep each judgment separate until all comparisons are complete.\n"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("before", "after", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--seed", type=int, help="Choose a different permutation for each reviewer")
    args = parser.parse_args()
    match(args.before, args.after, args.output, args.seed)
