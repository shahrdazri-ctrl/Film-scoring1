#!/usr/bin/env python3
"""Build a blind composer-review pack from the rendered cue WAV files.

These are the three full 60-90 s blueprint cue proof demos. The pack has two parts:
  reviewer/  - the only folder to send to a reviewer; neutral clip IDs and
               forms with no cue names, moods, instruments, or source files.
  answer_key.json and README.md - private facilitator files; do not send them.

Run after `film_prototype render`. Use --check to verify an existing pack
against render_meta.json and the source cue WAVs without changing any file.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import io
import json
import math
import random
import shutil
import sys
import wave
from pathlib import Path

import numpy as np

DEFAULT_ARTIFACTS = Path("artifacts/prototype")
DEFAULT_META = DEFAULT_ARTIFACTS / "render_meta.json"
DEFAULT_OUT = DEFAULT_ARTIFACTS / "blind_pack"
DEFAULT_SEED = 0x5EEDC0DE
CLIP_IDS = ("clip_A", "clip_B", "clip_C")
RMS_TOLERANCE_DB = 1.0
MAX_PEAK_LINEAR = 0.90  # about -0.92 dBFS
BLUEPRINT_MIN_SECONDS = 60.0
BLUEPRINT_MAX_SECONDS = 90.0

RATING_COLUMNS = [
    ("overall_quality_1to5", "Overall quality"),
    ("instrument_realism_1to5", "Instrument naturalness"),
    ("mix_balance_space_1to5", "Mix balance and space"),
    ("paid_cue_use_1to5", "Use in a paid cue"),
]
NOTE_COLUMNS = [
    ("strongest_element", "Strongest musical or sonic element"),
    ("weakest_or_most_artificial", "Weakest element or most artificial sound"),
    ("what_would_block_use", "What would stop you using this in a real cue?"),
    ("other_comments", "Other comments"),
]
EXTRA_QUESTIONS = [
    ("part2_q1_best_clip_paid_cue", "Which clip is the best fit for a paid cue, if any? Why?"),
    ("part2_q2_vs_sample_libraries",
     "Would you choose this sound set over your current sample-based libraries for a similar cue? (No / Maybe / Yes) Why?"),
    ("part2_q3_usable_today_and_one_change",
     "Overall, is this sound set usable in paid work today? (No / Maybe / Yes) What one change would raise your rating most?"),
    ("part2_q4_how_sounds_were_made",
     "Could you tell how the sounds were made? (Optional) What gave it away?"),
    ("part3_role", "Role (composer, orchestrator, sound designer, other):"),
    ("part3_years_experience", "Years of professional experience:"),
    ("part3_genres_daw", "Main genres and DAW:"),
]
CSV_PART1_HEADER = (
    ["reviewer_code", "clip_id"]
    + [column for column, _ in RATING_COLUMNS]
    + ["preference_rank_1to3"]
    + [column for column, _ in NOTE_COLUMNS]
)
CSV_PART2_HEADER = ["question_id", "question", "answer"]


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_pcm16_stats(path: Path) -> dict:
    with wave.open(str(path), "rb") as handle:
        channels = handle.getnchannels()
        sample_width = handle.getsampwidth()
        sample_rate = handle.getframerate()
        frame_count = handle.getnframes()
        raw = handle.readframes(frame_count)
    if channels != 2 or sample_width != 2 or sample_rate != 48000:
        raise ValueError(
            f"{path}: expected stereo 16-bit 48 kHz PCM, got {channels}ch "
            f"{sample_width * 8}-bit {sample_rate} Hz"
        )
    samples = np.frombuffer(raw, dtype="<i2").astype(np.float64) / 32767.0
    left = samples[0::2]
    right = samples[1::2]
    peak = float(max(np.max(np.abs(left)), np.max(np.abs(right))))
    rms = math.sqrt(float(np.mean((left * left + right * right) / 2.0)))
    clipped = int(np.sum(np.abs(samples) >= 0.9999))
    return {
        "sampleRate": sample_rate,
        "channels": channels,
        "bitDepth": 16,
        "frames": frame_count,
        "durationSeconds": frame_count / sample_rate,
        "peakLinear": peak,
        "peakDbfs": 20.0 * math.log10(max(1e-12, peak)),
        "rmsLinear": rms,
        "rmsDbfs": 20.0 * math.log10(max(1e-12, rms)),
        "clippedSamples": clipped,
        "firstSampleAbs": float(max(abs(left[0]), abs(right[0]))),
        "lastSampleAbs": float(max(abs(left[-1]), abs(right[-1]))),
    }


def validate_cue_duration(seconds: float, label: str) -> None:
    if not (BLUEPRINT_MIN_SECONDS <= seconds <= BLUEPRINT_MAX_SECONDS):
        raise ValueError(
            f"{label} is {seconds:.2f} s; blueprint cue proof demos must be "
            f"{BLUEPRINT_MIN_SECONDS:.0f}-{BLUEPRINT_MAX_SECONDS:.0f} s"
        )


def load_cues(meta_path: Path) -> list[dict]:
    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    cues = meta.get("cues", [])
    if len(cues) != len(CLIP_IDS):
        raise ValueError(f"Expected {len(CLIP_IDS)} cues in {meta_path}, found {len(cues)}")
    titles = [cue.get("title", "") for cue in cues]
    keys = [cue.get("key", "") for cue in cues]
    if any(not title for title in titles) or len(set(titles)) != len(titles):
        raise ValueError("Cue titles must be present and unique")
    if any(not key for key in keys) or len(set(keys)) != len(keys):
        raise ValueError("Cue keys must be present and unique")
    return cues


def shuffled_assignment(cues: list[dict], seed: int) -> list[int]:
    order = list(range(len(cues)))
    rng = random.Random(seed)
    rng.shuffle(order)
    if order == list(range(len(cues))):
        order = order[1:] + order[:1]
    return order


def expected_reviewer_files() -> list[str]:
    return sorted(
        ["START_HERE.md", "review_form.md", "review_form.csv", "playlist.m3u", "checksums.sha256"]
        + [f"clips/{cid}.wav" for cid in CLIP_IDS]
    )


def reviewer_texts(clip_meta: dict[str, dict]) -> dict[str, str]:
    """Return reviewer-facing documents. These must not name or describe cues."""
    durations = {cid: clip_meta[cid]["durationSeconds"] for cid in CLIP_IDS}
    min_seconds = min(durations.values())
    max_seconds = max(durations.values())
    total_seconds = sum(durations.values())
    mean_rms = sum(clip_meta[cid]["rmsDbfs"] for cid in CLIP_IDS) / len(CLIP_IDS)

    start_here = f"""# Blind listening review: three cue demos

Thank you for taking part in this private pre-release review.

This pack has three anonymous stereo clips. Each clip is
{min_seconds:.0f}-{max_seconds:.0f} seconds long. These are full-length cue proof demos
rendered offline by a pure-code synthesizer prototype. No recordings or samples
are used.

## Before you listen

- Use headphones or studio monitors in a quiet room.
- Set one comfortable listening level. Do not change the volume between clips.
- Listen in the order below once from start to finish. Repeat any clip if needed.
- Do not try to identify the source or discuss the clips with other reviewers
  before you send your form back.

## Clips

| Clip | File | Length |
|---|---|---:|
| A | `clips/clip_A.wav` | {durations["clip_A"]:.1f} s |
| B | `clips/clip_B.wav` | {durations["clip_B"]:.1f} s |
| C | `clips/clip_C.wav` | {durations["clip_C"]:.1f} s |

All files are 48 kHz, 16-bit stereo WAV. `playlist.m3u` plays them in order in
most audio players. The clips are level-matched at about {mean_rms:.0f} dBFS RMS.

## How to answer

Fill in `review_form.md` (print it or edit the text) or `review_form.csv`
(open in a spreadsheet). Both cover the same questions: per-clip ratings and
notes, a preference ranking, comparison questions, and optional background.
In `review_form.csv`, the clip table comes first and a second block below it
holds the comparison questions and background.

For each clip, rate four statements from 1 to 5:

1. Overall quality (1 = poor, 3 = usable, 5 = excellent).
2. Naturalness of the instrument sounds (1 = artificial, 3 = acceptable,
   5 = convincing).
3. Mix balance and sense of space (1 = poor, 3 = acceptable, 5 = excellent).
4. Would you use these sounds in a paid cue? (1 = no, 2 = unlikely, 3 = maybe,
   4 = likely, 5 = yes).

Then rank the three clips from 1 (best) to 3 (least preferred), and answer the
short questions at the end of the form. Write concrete comments where you can.

The three clips total about {total_seconds / 60.0:.1f} minutes. Plan for about
15-20 minutes: about {total_seconds / 60.0:.0f} minutes of listening plus your notes.

## Returning your review

Send the completed form and any extra notes back to the person who sent you the
pack. Please do not share or publish the audio files.
"""

    part2_lines = "\n\n".join(
        f"{index}. {prompt}"
        for index, (_, prompt) in enumerate(EXTRA_QUESTIONS[:4], start=2)
    )
    part3_lines = "\n".join(f"- {prompt}" for _, prompt in EXTRA_QUESTIONS[4:])
    review_form_md = f"""# Blind listening review form

Reviewer code or name: ______________________________________________

Date: ____________________

## Part 1: Rate each clip

Use a whole number from 1 to 5 for each column. Use the same scale as
`START_HERE.md`.

| Clip | Overall quality (1-5) | Instrument naturalness (1-5) | Mix balance and space (1-5) | Use in a paid cue (1-5) |
|---|---:|---:|---:|---:|
| A |  |  |  |  |
| B |  |  |  |  |
| C |  |  |  |  |

### Clip A notes

- Strongest musical or sonic element:
- Weakest element or most artificial sound:
- What would stop you using this in a real cue?:
- Other comments:

### Clip B notes

- Strongest musical or sonic element:
- Weakest element or most artificial sound:
- What would stop you using this in a real cue?:
- Other comments:

### Clip C notes

- Strongest musical or sonic element:
- Weakest element or most artificial sound:
- What would stop you using this in a real cue?:
- Other comments:

## Part 2: Compare the clips

1. Rank the clips from most to least preferred. Give 1 to the best, 2 to the
   middle, and 3 to the least preferred. Use each number once.

| Rank (1 = best) | Clip |
|---|---|
|  | A |
|  | B |
|  | C |

{part2_lines}

## Part 3: About you (optional)

{part3_lines}

Thank you. Please return this form to the person who sent you the pack.
"""

    buffer = io.StringIO()
    writer = csv.writer(buffer, lineterminator="\n")
    writer.writerow(CSV_PART1_HEADER)
    for clip_id in CLIP_IDS:
        writer.writerow(["", clip_id] + [""] * (len(CSV_PART1_HEADER) - 2))
    writer.writerow([])
    writer.writerow(CSV_PART2_HEADER)
    for question_id, prompt in EXTRA_QUESTIONS:
        writer.writerow([question_id, prompt, ""])

    return {
        "START_HERE.md": start_here,
        "review_form.md": review_form_md,
        "review_form.csv": buffer.getvalue(),
    }


def make_playlist(clip_meta: dict[str, dict]) -> str:
    lines = ["#EXTM3U"]
    for cid in CLIP_IDS:
        seconds = int(round(clip_meta[cid]["durationSeconds"]))
        lines.append(f"#EXTINF:{seconds},{cid}")
        lines.append(f"clips/{cid}.wav")
    return "\n".join(lines) + "\n"


def make_facilitator_readme(clip_meta: dict[str, dict]) -> str:
    min_seconds = min(clip_meta[cid]["durationSeconds"] for cid in CLIP_IDS)
    max_seconds = max(clip_meta[cid]["durationSeconds"] for cid in CLIP_IDS)
    return f"""# Blind listening pack (facilitator files)

This folder contains a ready-to-send reviewer pack for the three full 60-90 s
blueprint cue proof demos rendered by the current engine.

## What to send

Send **only the contents of `reviewer/`**. Do not send `answer_key.json` or
this README. The answer key maps each neutral clip ID to its cue title, mood,
instruments, tempo, and source render.

Suggested transfer: compress the `reviewer/` folder, or copy it to a shared
folder, and send only that. Check that no file named `answer_key.json` is in the
transfer.

## What is in the reviewer folder

- `START_HERE.md` - instructions and the 1-5 rating scale.
- `clips/clip_A.wav`, `clips/clip_B.wav`, `clips/clip_C.wav` - three
  anonymous, level-matched 48 kHz 16-bit stereo WAVs. Their assignment to the
  three cues is shuffled by seed.
- `playlist.m3u` - plays the clips in order in most audio players.
- `review_form.md` - printable or editable form with per-clip ratings, notes,
  a ranking, comparison questions, and optional reviewer background.
- `review_form.csv` - the same ratings, notes, ranking, comparison questions
  and background in spreadsheet form (two blocks in one file).
- `checksums.sha256` - SHA-256 hashes for every other file in the folder
  (7 files).

## Suggested review process

1. Recruit 3-5 working composers or sound designers who score for picture.
   Do not tell them how the sounds were made or which instruments are used.
2. Send each reviewer a fresh copy of `reviewer/` and ask them to listen alone,
   at one fixed level, and return the form before discussing the clips.
3. Wait until all forms are returned before opening `answer_key.json`.
4. Tally the four 1-5 scores per clip and the preference ranks. Keep the written
   comments; they are more useful than averages alone.
5. Flag any clip that scores below 3 on "use in a paid cue" or
   "instrument naturalness", and note which instruments or moments reviewers
   called artificial or weak.
6. Reveal the cue titles and goals after all forms are in, then decide whether
   the organic and cue proof gates have enough evidence.

The reviewer clips are the three full-length blueprint cue proof demos
({min_seconds:.1f}-{max_seconds:.1f} s), level-matched for blind comparison. They use
only the built prototype lanes: felt piano, mallet, membrane, plucked waveguide
and 16-line FDN reverb. The blueprint names the third demo "hybrid action", but
the Harmonic, Digital and Utility lanes are not built; the action demo uses the
four built prototype lanes, so the hybrid proof gate stays open. Use this pack
for blind composer review and record that composer ratings and the separate
12-cue scored proof remain open. The blind pack is only a review aid; it does
not replace the full blueprint proof gates.

## Regenerating and checking

```bash
./build/film_prototype render
.venv/bin/python tools/build_blind_pack.py
.venv/bin/python tools/build_blind_pack.py --check
```

The builder uses seed `0x{DEFAULT_SEED:X}` by default. Pass `--seed N` to
shuffle the clip assignment differently, then rerun `--check`. The builder
checks that the reviewer clips are byte-identical to the source cue renders,
have no clipping, have peaks below {MAX_PEAK_LINEAR:.2f} full scale, and have
RMS levels within {RMS_TOLERANCE_DB:.1f} dB of each other. It also checks that
the reviewer text files contain no cue titles or cue keys.

The builder writes into a temporary folder, validates the complete pack, and
only then replaces the old pack. It refuses to replace a non-empty `--out`
folder that is not an existing pack. `--check` verifies the checksum manifest
covers every reviewer file except itself, the playlist and duration table match
the clips, and the Markdown and CSV forms contain the same required questions.
"""


def is_existing_pack(path: Path) -> bool:
    key_path = path / "answer_key.json"
    if not key_path.is_file():
        return False
    try:
        key = json.loads(key_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return False
    return key.get("generatedBy") == "tools/build_blind_pack.py"


def validate_output_dir(out_dir: Path, artifacts: Path) -> None:
    resolved = out_dir.resolve()
    protected = {
        Path("/").resolve(),
        Path.cwd().resolve(),
        Path.home().resolve(),
        artifacts.resolve(),
    }
    if resolved in protected:
        raise ValueError(f"Refusing to use {out_dir} as the blind pack output directory")
    if out_dir.exists():
        if not out_dir.is_dir():
            raise ValueError(f"--out {out_dir} exists and is not a directory")
        if any(out_dir.iterdir()) and not is_existing_pack(out_dir):
            raise ValueError(
                f"--out {out_dir} is a non-empty directory that is not an existing blind pack; "
                "refusing to replace it"
            )


def validate_pack(out_dir: Path, artifacts: Path, meta_path: Path) -> tuple[dict, list[float]]:
    cues = load_cues(meta_path)
    cues_by_key = {cue["key"]: cue for cue in cues}
    key_path = out_dir / "answer_key.json"
    reviewer_dir = out_dir / "reviewer"
    if not key_path.is_file():
        raise FileNotFoundError(f"Missing {key_path}")
    key = json.loads(key_path.read_text(encoding="utf-8"))
    if key.get("generatedBy") != "tools/build_blind_pack.py":
        raise ValueError("answer_key.json was not written by tools/build_blind_pack.py")
    seed = key.get("seed")
    if not isinstance(seed, int) or isinstance(seed, bool):
        raise ValueError("Answer key does not record an integer shuffle seed")
    if not reviewer_dir.is_dir():
        raise FileNotFoundError(f"Missing reviewer folder: {reviewer_dir}")
    if not (out_dir / "README.md").is_file():
        raise FileNotFoundError(f"Missing private facilitator README in {out_dir}")
    clips = key.get("clips", {})
    if tuple(clips.keys()) != CLIP_IDS:
        raise ValueError(f"Unexpected clip IDs in answer key: {list(clips.keys())}")

    expected_files = expected_reviewer_files()
    actual_files = sorted(
        p.relative_to(reviewer_dir).as_posix() for p in reviewer_dir.rglob("*") if p.is_file()
    )
    if actual_files != expected_files:
        raise ValueError(f"Reviewer folder files differ from the expected set: {actual_files}")
    expected_key_files = sorted(f"reviewer/{name}" for name in expected_files)
    if sorted(key.get("reviewerFiles", [])) != expected_key_files:
        raise ValueError("Reviewer file list in the answer key is missing or out of date")
    if key.get("sendOnly") != "reviewer/" or key.get("seedHex") != hex(seed):
        raise ValueError("Answer key sendOnly or seedHex field is inconsistent")

    seen_cues: list[str] = []
    spread: list[float] = []
    for cid in CLIP_IDS:
        entry = clips[cid]
        clip = reviewer_dir / "clips" / f"{cid}.wav"
        cue = cues_by_key.get(entry.get("cueKey"))
        if cue is None:
            raise ValueError(f"{cid} maps to an unknown cue key")
        expected_fields = {
            "cueTitle": cue["title"],
            "cueDescription": cue["description"],
            "cueInstruments": cue["instruments"],
            "sourceFile": cue["file"],
            "notes": cue.get("notes"),
            "tempoBpm": cue.get("tempoBpm"),
            "reverb": cue.get("reverb"),
        }
        for field, expected in expected_fields.items():
            if entry.get(field) != expected:
                raise ValueError(f"{cid} answer-key field {field} does not match render_meta.json")
        if abs(float(entry.get("reverbWet", -1.0)) - float(cue["reverbWet"])) > 1.0e-5:
            raise ValueError(f"{cid} reverbWet does not match render_meta.json")
        source = artifacts / entry["sourceFile"]
        if not source.is_file() or not clip.is_file():
            raise FileNotFoundError(f"Missing clip or source: {clip} / {source}")
        if sha256_file(clip) != entry["sha256"] or sha256_file(source) != entry["sourceSha256"]:
            raise ValueError(f"Checksum mismatch for {cid}")
        if clip.read_bytes() != source.read_bytes():
            raise ValueError(f"Reviewer clip {cid} is not byte-identical to its source")
        item = read_pcm16_stats(clip)
        validate_cue_duration(item["durationSeconds"], cid)
        if item["clippedSamples"] != 0 or item["peakLinear"] >= MAX_PEAK_LINEAR:
            raise ValueError(f"{cid} fails peak/clipping bounds")
        if item["firstSampleAbs"] > 1.0e-4 or item["lastSampleAbs"] > 1.0e-4:
            raise ValueError(f"{cid} does not start and end at silence")
        for field in ("durationSeconds", "peakLinear", "rmsLinear"):
            if abs(item[field] - float(entry[field])) > 1.0e-6:
                raise ValueError(f"{cid} {field} differs from the answer key")
        if item["clippedSamples"] != entry.get("clippedSamples"):
            raise ValueError(f"{cid} clipped-sample count differs from the answer key")
        if abs(item["durationSeconds"] - float(cue["durationSeconds"])) > 1.0e-3:
            raise ValueError(f"{cid} duration differs from render_meta.json")
        if abs(item["peakDbfs"] - 20.0 * math.log10(max(1e-12, float(cue["peak"])))) > 0.02:
            raise ValueError(f"{cid} peak differs from render_meta.json")
        if abs(item["rmsDbfs"] - 20.0 * math.log10(max(1e-12, float(cue["rms"])))) > 0.02:
            raise ValueError(f"{cid} RMS differs from render_meta.json")
        spread.append(item["rmsDbfs"])
        seen_cues.append(entry["cueKey"])

    if max(spread) - min(spread) > RMS_TOLERANCE_DB:
        raise ValueError("Reviewer clips exceed the RMS level-match tolerance")
    if key.get("checks", {}).get("clipsShuffledRelativeToCueOrder") is not True:
        raise ValueError("Answer key does not record a shuffled assignment")
    if key.get("checks", {}).get("allCuesWithinBlueprintDuration") is not True:
        raise ValueError("Answer key does not record full-length blueprint cue durations")
    if key.get("checks", {}).get("blueprintDurationRangeSeconds") != [BLUEPRINT_MIN_SECONDS, BLUEPRINT_MAX_SECONDS]:
        raise ValueError("Answer key blueprint duration range is missing or inconsistent")
    if abs(float(key.get("checks", {}).get("rmsSpreadDb", -1.0)) - (max(spread) - min(spread))) > 0.01:
        raise ValueError("Answer key rmsSpreadDb does not match the clips")
    if sorted(seen_cues) != sorted(cue["key"] for cue in cues):
        raise ValueError("Answer key does not map one clip to each cue")
    if seen_cues == [cue["key"] for cue in cues]:
        raise ValueError("Clip assignment is not shuffled relative to cue order")
    expected_keys = [cues[i]["key"] for i in shuffled_assignment(cues, seed)]
    if seen_cues != expected_keys:
        raise ValueError("Clip assignment does not match the recorded shuffle seed")

    start_here = (reviewer_dir / "START_HERE.md").read_text(encoding="utf-8")
    for letter, cid in zip(("A", "B", "C"), CLIP_IDS):
        expected_row = f"| {letter} | `clips/{cid}.wav` | {clips[cid]['durationSeconds']:.1f} s |"
        if expected_row not in start_here:
            raise ValueError(f"START_HERE.md duration table is missing or stale: {expected_row}")

    review_md = (reviewer_dir / "review_form.md").read_text(encoding="utf-8")
    required_md_text = (
        [label for _, label in RATING_COLUMNS]
        + [label for _, label in NOTE_COLUMNS]
        + [prompt for _, prompt in EXTRA_QUESTIONS]
    )
    for text in required_md_text:
        if text not in review_md:
            raise ValueError(f"review_form.md is missing required question text: {text}")

    csv_rows = list(csv.reader((reviewer_dir / "review_form.csv").read_text(encoding="utf-8").splitlines()))
    expected_row_count = 1 + len(CLIP_IDS) + 1 + 1 + len(EXTRA_QUESTIONS)
    if len(csv_rows) != expected_row_count:
        raise ValueError("review_form.csv does not have the expected two blocks")
    if csv_rows[0] != CSV_PART1_HEADER:
        raise ValueError("review_form.csv Part 1 header does not match the form schema")
    for index, cid in enumerate(CLIP_IDS, start=1):
        row = csv_rows[index]
        if len(row) != len(CSV_PART1_HEADER) or row[1] != cid:
            raise ValueError(f"review_form.csv Part 1 row for {cid} is malformed")
        if any(cell for cell in row[:1] + row[2:]):
            raise ValueError(f"review_form.csv Part 1 row for {cid} is not blank")
    if csv_rows[4] != [] or csv_rows[5] != CSV_PART2_HEADER:
        raise ValueError("review_form.csv Part 2 header is malformed")
    for index, (question_id, prompt) in enumerate(EXTRA_QUESTIONS, start=6):
        if csv_rows[index] != [question_id, prompt, ""]:
            raise ValueError(f"review_form.csv Part 2 row {question_id} is missing or stale")

    expected_playlist = ["#EXTM3U"]
    for cid in CLIP_IDS:
        seconds = int(round(clips[cid]["durationSeconds"]))
        expected_playlist.extend([f"#EXTINF:{seconds},{cid}", f"clips/{cid}.wav"])
    if (reviewer_dir / "playlist.m3u").read_text(encoding="utf-8").splitlines() != expected_playlist:
        raise ValueError("playlist.m3u does not match the clip order or durations")

    checksum_lines = (reviewer_dir / "checksums.sha256").read_text(encoding="utf-8").splitlines()
    manifest: dict[str, str] = {}
    for line in checksum_lines:
        if "  " not in line:
            raise ValueError("Malformed checksum line")
        expected, relative = line.split("  ", 1)
        if relative in manifest or relative.startswith("/") or ".." in Path(relative).parts:
            raise ValueError(f"Invalid or duplicate checksum entry: {relative}")
        manifest[relative] = expected
    required_checksummed = set(expected_files) - {"checksums.sha256"}
    if set(manifest) != required_checksummed:
        raise ValueError("checksums.sha256 must cover every reviewer file except itself")
    for relative, expected in manifest.items():
        if sha256_file(reviewer_dir / relative) != expected:
            raise ValueError(f"Checksum mismatch for {relative}")

    private_tokens = set()
    for cue in cues:
        private_tokens.add(cue["title"].lower())
        private_tokens.add(cue["key"].lower())
        private_tokens.add(cue["file"].lower())
    for path in reviewer_dir.rglob("*"):
        if not path.is_file():
            continue
        if path.suffix in {".md", ".csv", ".m3u", ".sha256"}:
            lower = path.read_text(encoding="utf-8").lower()
            for token in private_tokens:
                if token and token in lower:
                    raise ValueError(f"{path} leaks private cue text: {token}")
        elif path.suffix == ".wav":
            blob = path.read_bytes().lower()
            for token in private_tokens:
                if token and token.encode("utf-8") in blob:
                    raise ValueError(f"{path} contains a private cue label: {token}")

    return key, spread


def build(args: argparse.Namespace) -> int:
    artifacts = Path(args.artifacts)
    meta_path = Path(args.meta)
    out_dir = Path(args.out)
    seed = int(args.seed, 0)

    cues = load_cues(meta_path)
    order = shuffled_assignment(cues, seed)

    stats: dict[str, dict] = {}
    for cue in cues:
        source = artifacts / cue["file"]
        if not source.is_file():
            raise FileNotFoundError(f"Missing cue render: {source}. Run film_prototype render first.")
        item = read_pcm16_stats(source)
        validate_cue_duration(item["durationSeconds"], str(source))
        if item["clippedSamples"] != 0:
            raise ValueError(f"{source} has {item['clippedSamples']} clipped samples")
        if item["peakLinear"] >= MAX_PEAK_LINEAR:
            raise ValueError(f"{source} peak {item['peakLinear']:.4f} is too high for the review pack")
        if item["firstSampleAbs"] > 1.0e-4 or item["lastSampleAbs"] > 1.0e-4:
            raise ValueError(f"{source} does not start and end at silence")
        stats[cue["file"]] = item
    rms_values_db = [item["rmsDbfs"] for item in stats.values()]
    rms_spread_db = max(rms_values_db) - min(rms_values_db)
    if rms_spread_db > RMS_TOLERANCE_DB:
        raise ValueError(f"Cue RMS spread {rms_spread_db:.2f} dB exceeds {RMS_TOLERANCE_DB:.1f} dB")

    validate_output_dir(out_dir, artifacts)
    out_dir.parent.mkdir(parents=True, exist_ok=True)
    temp_dir = out_dir.with_name(out_dir.name + ".tmp")
    if temp_dir.exists():
        if temp_dir.is_dir() and (is_existing_pack(temp_dir) or not any(temp_dir.iterdir())):
            shutil.rmtree(temp_dir)
        else:
            raise ValueError(f"Temporary path {temp_dir} exists and is not a stale blind pack")
    temp_dir.mkdir()

    try:
        reviewer_dir = temp_dir / "reviewer"
        clips_dir = reviewer_dir / "clips"
        clips_dir.mkdir(parents=True)

        clip_meta: dict[str, dict] = {}
        for clip_id, cue_index in zip(CLIP_IDS, order):
            cue = cues[cue_index]
            source = artifacts / cue["file"]
            destination = clips_dir / f"{clip_id}.wav"
            shutil.copyfile(source, destination)
            item = stats[cue["file"]]
            clip_meta[clip_id] = {
                "cueKey": cue["key"],
                "cueTitle": cue["title"],
                "cueDescription": cue["description"],
                "cueInstruments": cue["instruments"],
                "sourceFile": cue["file"],
                "sourceSha256": sha256_file(source),
                "sha256": sha256_file(destination),
                "durationSeconds": item["durationSeconds"],
                "peakLinear": item["peakLinear"],
                "peakDbfs": item["peakDbfs"],
                "rmsLinear": item["rmsLinear"],
                "rmsDbfs": item["rmsDbfs"],
                "clippedSamples": item["clippedSamples"],
                "notes": cue.get("notes"),
                "tempoBpm": cue.get("tempoBpm"),
                "reverb": cue.get("reverb"),
                "reverbWet": cue.get("reverbWet"),
            }

        docs = reviewer_texts(clip_meta)
        for name, text in docs.items():
            (reviewer_dir / name).write_text(text, encoding="utf-8")
        (reviewer_dir / "playlist.m3u").write_text(make_playlist(clip_meta), encoding="utf-8")

        checksum_lines = []
        for relative in [f"clips/{cid}.wav" for cid in CLIP_IDS] + list(docs) + ["playlist.m3u"]:
            checksum_lines.append(f"{sha256_file(reviewer_dir / relative)}  {relative}")
        (reviewer_dir / "checksums.sha256").write_text("\n".join(checksum_lines) + "\n", encoding="utf-8")

        key = {
            "generatedBy": "tools/build_blind_pack.py",
            "packFormat": 2,
            "seed": seed,
            "seedHex": hex(seed),
            "shuffle": "Python random.Random(seed).shuffle over cue order; clip IDs assigned A, B, C",
            "cueEngine": "PrototypeEngine: felt piano, mallet, membrane, plucked waveguide, 16-line FDN reverb; no samples",
            "sourceMeta": str(meta_path),
            "sendOnly": "reviewer/",
            "doNotSend": ["answer_key.json", "README.md"],
            "reviewerFiles": sorted(
                p.relative_to(temp_dir).as_posix() for p in reviewer_dir.rglob("*") if p.is_file()
            ),
            "clips": {cid: clip_meta[cid] for cid in CLIP_IDS},
            "checks": {
                "cueCount": len(cues),
                "clipsByteIdenticalToSource": True,
                "clipsShuffledRelativeToCueOrder": order != list(range(len(cues))),
                "reviewerTextHasNoPrivateCueLabels": True,
                "reviewerWavHasNoPrivateCueLabels": True,
                "checksumsCoverEveryReviewerFileExceptManifest": True,
                "markdownAndCsvFormsMatch": True,
                "rmsSpreadDb": rms_spread_db,
                "rmsToleranceDb": RMS_TOLERANCE_DB,
                "maxPeakLinear": MAX_PEAK_LINEAR,
                "allCuesUnclipped": True,
                "allCuesWithinBlueprintDuration": True,
                "blueprintDurationRangeSeconds": [BLUEPRINT_MIN_SECONDS, BLUEPRINT_MAX_SECONDS],
                "sourceRmsDbfs": sorted(rms_values_db),
            },
        }
        (temp_dir / "answer_key.json").write_text(json.dumps(key, indent=2) + "\n", encoding="utf-8")
        (temp_dir / "README.md").write_text(make_facilitator_readme(clip_meta), encoding="utf-8")

        validate_pack(temp_dir, artifacts, meta_path)
        if out_dir.exists():
            shutil.rmtree(out_dir)
        temp_dir.rename(out_dir)
    except Exception:
        if temp_dir.exists():
            shutil.rmtree(temp_dir, ignore_errors=True)
        raise

    print(f"Wrote blind pack: {out_dir}")
    print(f"  reviewer folder: {out_dir / 'reviewer'}")
    print("  mapping: " + ", ".join(f"{cid} -> {clip_meta[cid]['cueTitle']}" for cid in CLIP_IDS))
    print(f"  RMS spread: {rms_spread_db:.3f} dB; peaks: "
          + ", ".join(f"{cid} {clip_meta[cid]['peakDbfs']:.2f} dBFS" for cid in CLIP_IDS))
    print("Send only reviewer/; do not send answer_key.json or README.md.")
    return 0


def check(args: argparse.Namespace) -> int:
    out_dir = Path(args.out)
    key, spread = validate_pack(out_dir, Path(args.artifacts), Path(args.meta))
    clips = key["clips"]
    print(f"Blind pack OK: {out_dir}")
    print("  mapping: " + ", ".join(f"{cid} -> {clips[cid]['cueTitle']}" for cid in CLIP_IDS))
    print(f"  RMS spread: {max(spread) - min(spread):.3f} dB; checksums, forms, playlist, "
          "metadata and blindness checks passed")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", default=str(DEFAULT_ARTIFACTS),
                        help="Directory containing cue WAVs and render_meta.json")
    parser.add_argument("--meta", default=None,
                        help="render_meta.json path (default: <artifacts>/render_meta.json)")
    parser.add_argument("--out", default=str(DEFAULT_OUT),
                        help="Blind pack output directory")
    parser.add_argument("--seed", default=hex(DEFAULT_SEED),
                        help="Integer shuffle seed (default: 0x5EEDC0DE)")
    parser.add_argument("--check", action="store_true",
                        help="Verify an existing pack without writing files")
    args = parser.parse_args()
    if args.meta is None:
        args.meta = str(Path(args.artifacts) / "render_meta.json")
    try:
        return check(args) if args.check else build(args)
    except (OSError, ValueError, KeyError) as exc:
        print(f"blind pack error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
