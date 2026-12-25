#!/usr/bin/env python3
"""Build a blind MUSHRA-style listening pack for the five cinematic presets.

The pack has two parts:
  reviewer/  - the only folder to send to listeners. It holds anonymous
               level-matched 24-bit 48 kHz stereo clips, a playlist, two
               equivalent forms (Markdown and CSV), instructions and checksums.
  answer_key.json and README.md - private facilitator files; do not send them.

Inputs are the five "performance" clips rendered by film_cinematic_probe and
their loudness/headroom measurements in the cinematic audit:

  ./build/film_cinematic_probe --outdir artifacts/prototype/cinematic \\
      --meta artifacts/prototype/cinematic_probe.json
  python3 tools/audit_cinematic.py --meta artifacts/prototype/cinematic_probe.json \\
      --out artifacts/prototype/cinematic_audit.json
  python3 tools/build_listening_pack.py
  python3 tools/build_listening_pack.py --check

Two of the five source clips are repeated under fresh anonymous clip IDs as
hidden consistency checks. Their placement never sits directly beside the
original. The assignment and repeat selection use the seeded RNG, so the pack
is reproducible and --check can rebuild the expected layout without writing.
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
import tempfile
import wave
from pathlib import Path

import numpy as np

try:
    from scipy.io import wavfile
except ImportError as exc:  # pragma: no cover - environment guard
    raise SystemExit("scipy is required to read the probe float WAV files") from exc

DEFAULT_PROBE_META = Path("artifacts/prototype/cinematic_probe.json")
DEFAULT_AUDIO_DIR = Path("artifacts/prototype/cinematic")
DEFAULT_AUDIT = Path("artifacts/prototype/cinematic_audit.json")
DEFAULT_OUT = Path("artifacts/prototype/listening_cinematic")
DEFAULT_SEED = 0x11C7E4E
DEFAULT_DUPLICATES = 2
PRESET_INDICES = (7, 8, 9, 10, 11)
SAMPLE_RATE = 48000
PCM_BITS = 24
PCM_SCALE = float(2 ** (PCM_BITS - 1) - 1)
MIN_CLIP_SECONDS = 8.0
MAX_CLIP_SECONDS = 20.0
MAX_SOURCE_PEAK_DBFS = -3.0
MAX_REVIEWER_PEAK_DBFS = -1.0
MAX_LOUDNESS_SPREAD_LU = 1.5
MAX_BOUNDARY_SAMPLE_ABS = 1.0e-4

RATING_DIMENSIONS = (
    ("overall_impression_0to100", "Overall impression", "Overall quality as a finished sound, separate from the other scales."),
    ("cinematic_effectiveness_0to100", "Cinematic effectiveness", "How strongly it works for picture: mood, tension, motion or weight."),
    ("sound_design_quality_0to100", "Sound design quality", "Richness, originality, detail and freedom from obvious artificiality."),
    ("mix_balance_space_0to100", "Mix balance and space", "Tonal balance, stereo image, depth, reverb and absence of harshness or mud."),
    ("usable_professionally_0to100", "Usable in a paid cue", "Readiness to use in professional work with little or no repair."),
)
NOTE_COLUMNS = (
    ("strongest_element", "Strongest musical or sonic element"),
    ("weakest_or_most_artificial", "Weakest element or most artificial moment"),
    ("other_comments", "Other comments"),
)
CSV_PART1_HEADER = (
    ["reviewer_code", "clip_id"]
    + [column for column, _, _ in RATING_DIMENSIONS]
    + [column for column, _ in NOTE_COLUMNS]
)
CSV_PART2_HEADER = ["question_id", "question", "answer"]
FORM_QUESTIONS = (
    ("single_best_clip_paid_cue", "Which clip would you choose first for a paid cue? (clip id, or NONE)"),
    ("library_preference", "Would you choose this pack over your current sample library for similar work? (No / Maybe / Yes)"),
    ("one_change_to_raise_score", "What one change would raise your rating most?"),
    ("reviewer_role", "Role (composer, sound designer, mixer, other):"),
    ("years_experience", "Years of professional experience:"),
    ("monitoring", "Monitoring used (headphones model / monitors / room):"),
    ("listening_level", "Listening level or SPL if known:"),
    ("time_spent_minutes", "Approximate time spent listening and rating (minutes):"),
)
REVIEWER_FILES = ("START_HERE.md", "review_form.md", "review_form.csv", "playlist.m3u")
FORBIDDEN_REVIEWER_TERMS = (
    "black tide",
    "suspended floor",
    "ascent engine",
    "passing front",
    "monolith fall",
    "black_tide",
    "suspended_floor",
    "ascent_engine",
    "passing_front",
    "monolith_fall",
    "drone",
    "riser",
    "whoosh",
    "braam",
    "preset",
    "perf_7",
    "perf_8",
    "perf_9",
    "perf_10",
    "perf_11",
)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_float_wav(path: Path) -> np.ndarray:
    rate, data = wavfile.read(str(path))
    if rate != SAMPLE_RATE:
        raise ValueError(f"{path}: expected {SAMPLE_RATE} Hz, got {rate} Hz")
    if data.ndim != 2 or data.shape[1] != 2:
        raise ValueError(f"{path}: expected stereo audio, got shape {data.shape}")
    if data.dtype.kind == "f":
        samples = data.astype(np.float64)
    elif data.dtype == np.int16:
        samples = data.astype(np.float64) / 32768.0
    elif data.dtype == np.int32:
        samples = data.astype(np.float64) / 2147483648.0
    else:
        raise ValueError(f"{path}: unsupported WAV sample type {data.dtype}")
    if not np.all(np.isfinite(samples)):
        raise ValueError(f"{path}: audio contains non-finite samples")
    return samples


def dither_quantize_pcm24(samples: np.ndarray, seed: int, clip_id: str) -> np.ndarray:
    """Return int32 samples in [-2^23, 2^23-1] with seeded TPDF dither."""
    flat = np.asarray(samples, dtype=np.float64).reshape(-1)
    seed_bytes = hashlib.sha256(f"{seed}:{clip_id}".encode("utf-8")).digest()[:16]
    rng = np.random.Generator(np.random.PCG64(int.from_bytes(seed_bytes, "little")))
    noise = rng.random(flat.size) - rng.random(flat.size)  # triangular, +/-1 LSB
    q = np.rint(flat * PCM_SCALE + noise)
    q = np.clip(q, -(1 << 23), (1 << 23) - 1)
    return q.astype(np.int32)


def encode_pcm24(q: np.ndarray) -> bytes:
    unsigned = (q.astype(np.int32) & 0xFFFFFF).astype(np.uint32)
    out = np.empty((unsigned.size, 3), dtype=np.uint8)
    out[:, 0] = (unsigned & 0xFF).astype(np.uint8)
    out[:, 1] = ((unsigned >> 8) & 0xFF).astype(np.uint8)
    out[:, 2] = ((unsigned >> 16) & 0xFF).astype(np.uint8)
    return out.tobytes()


def decode_pcm24(raw: bytes) -> np.ndarray:
    if len(raw) % 3 != 0:
        raise ValueError("24-bit PCM byte count is not divisible by three")
    data = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 3).astype(np.int32)
    values = data[:, 0] | (data[:, 1] << 8) | (data[:, 2] << 16)
    values = np.where(values >= (1 << 23), values - (1 << 24), values)
    return values.astype(np.int32)


def pcm24_stats(q: np.ndarray, frames: int) -> dict:
    if frames <= 0 or q.size != frames * 2:
        raise ValueError("PCM sample count does not match the frame count")
    floats = q.astype(np.float64) / PCM_SCALE
    peak = float(np.max(np.abs(floats)))
    rms = math.sqrt(float(np.mean(floats * floats)))
    clipped = int(np.sum(np.abs(q.astype(np.int64)) >= (1 << 23) - 1))
    return {
        "sampleRate": SAMPLE_RATE,
        "channels": 2,
        "bitDepth": PCM_BITS,
        "frames": frames,
        "durationSeconds": frames / SAMPLE_RATE,
        "peakLinear": peak,
        "peakDbfs": 20.0 * math.log10(max(1e-12, peak)),
        "rmsLinear": rms,
        "rmsDbfs": 20.0 * math.log10(max(1e-12, rms)),
        "clippedSamples": clipped,
        "firstSampleAbs": float(max(abs(floats[0]), abs(floats[1]))),
        "lastSampleAbs": float(max(abs(floats[-2]), abs(floats[-1]))),
    }


def read_pcm24_wav(path: Path) -> tuple[np.ndarray, dict]:
    with wave.open(str(path), "rb") as handle:
        channels = handle.getnchannels()
        sample_width = handle.getsampwidth()
        rate = handle.getframerate()
        frames = handle.getnframes()
        raw = handle.readframes(frames)
    if channels != 2 or sample_width != 3 or rate != SAMPLE_RATE:
        raise ValueError(
            f"{path}: expected stereo 24-bit {SAMPLE_RATE} Hz PCM, got "
            f"{channels}ch {sample_width * 8}-bit {rate} Hz"
        )
    q = decode_pcm24(raw)
    return q, pcm24_stats(q, frames)


def write_pcm24_wav(path: Path, pcm_bytes: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as handle:
        handle.setnchannels(2)
        handle.setsampwidth(3)
        handle.setframerate(SAMPLE_RATE)
        handle.writeframes(pcm_bytes)


def load_sources(probe_meta_path: Path, audio_dir: Path, audit_path: Path) -> dict:
    try:
        meta = json.loads(probe_meta_path.read_text(encoding="utf-8"))
    except OSError as exc:
        raise ValueError(f"cannot read probe metadata {probe_meta_path}: {exc}") from exc
    if meta.get("generatedBy") != "film_cinematic_probe":
        raise ValueError(f"{probe_meta_path}: not a film_cinematic_probe metadata file")
    if meta.get("sampleRate") != SAMPLE_RATE:
        raise ValueError(f"{probe_meta_path}: probe sample rate must be {SAMPLE_RATE}")
    presets = {int(p["index"]): p for p in meta.get("presets", [])}
    missing = [index for index in PRESET_INDICES if index not in presets]
    if missing:
        raise ValueError(f"{probe_meta_path}: missing cinematic preset metadata for {missing}")

    try:
        audit = json.loads(audit_path.read_text(encoding="utf-8"))
    except OSError as exc:
        raise ValueError(f"cannot read cinematic audit {audit_path}: {exc}") from exc
    if audit.get("generatedBy") != "tools/audit_cinematic.py":
        raise ValueError(f"{audit_path}: not a cinematic audit report")
    if not audit.get("passed"):
        raise ValueError(f"{audit_path}: cinematic audit did not pass; fix the audit before building a listening pack")
    probe_meta_sha = sha256_file(probe_meta_path)
    if audit.get("probeMetaSha256") != probe_meta_sha:
        raise ValueError(
            f"{audit_path}: probe metadata hash does not match {probe_meta_path}; "
            "rerun tools/audit_cinematic.py on the current probe"
        )

    sources: dict[int, dict] = {}
    lufs_by_index: dict[int, float] = {}
    for clip in meta.get("clips", []):
        if clip.get("kind") != "performance":
            continue
        index = int(clip.get("presetIndex", -1))
        if index not in PRESET_INDICES:
            continue
        if index in sources:
            raise ValueError(f"duplicate performance clip for preset {index}")
        file_name = clip.get("file", "")
        audio_path = audio_dir / file_name
        if not audio_path.is_file():
            raise ValueError(f"missing probe audio {audio_path}; run film_cinematic_probe first")
        samples = read_float_wav(audio_path)
        frames = samples.shape[0]
        duration = frames / SAMPLE_RATE
        if not (MIN_CLIP_SECONDS <= duration <= MAX_CLIP_SECONDS):
            raise ValueError(
                f"{audio_path}: performance clip is {duration:.2f} s; listening clips must be "
                f"{MIN_CLIP_SECONDS:.0f}-{MAX_CLIP_SECONDS:.0f} s"
            )
        source_peak = float(np.max(np.abs(samples)))
        source_peak_db = 20.0 * math.log10(max(1e-12, source_peak))
        if source_peak_db > MAX_SOURCE_PEAK_DBFS + 1e-6:
            raise ValueError(
                f"{audio_path}: source peak {source_peak_db:.2f} dBFS exceeds "
                f"{MAX_SOURCE_PEAK_DBFS:.1f} dBFS headroom limit"
            )
        audit_preset = audit.get("presets", {}).get(str(index))
        if not audit_preset or "performance" not in audit_preset:
            raise ValueError(f"{audit_path}: missing performance audit entry for preset {index}")
        audit_perf = audit_preset["performance"]
        lufs = audit_perf.get("lufsIntegrated")
        if not isinstance(lufs, (int, float)) or not math.isfinite(lufs):
            raise ValueError(f"{audit_path}: missing finite integrated loudness for preset {index}")
        source_sha = sha256_file(audio_path)
        if audit_perf.get("file") != file_name:
            raise ValueError(
                f"{audit_path}: performance entry file for preset {index} is {audit_perf.get('file')!r}, "
                f"expected {file_name!r}; rerun tools/audit_cinematic.py"
            )
        if audit_perf.get("frames") != frames:
            raise ValueError(
                f"{audit_path}: performance entry frames for preset {index} is {audit_perf.get('frames')!r}, "
                f"expected {frames}; rerun tools/audit_cinematic.py"
            )
        if audit_perf.get("sha256") != source_sha:
            raise ValueError(
                f"{audit_path}: performance clip hash for preset {index} does not match {audio_path}; "
                "rerun film_cinematic_probe and tools/audit_cinematic.py"
            )
        lufs_by_index[index] = float(lufs)
        preset = presets[index]
        sources[index] = {
            "presetIndex": index,
            "presetName": preset["name"],
            "slug": preset["slug"],
            "mode": preset["cinematic"]["mode"],
            "role": preset["role"],
            "sourceFile": file_name,
            "sourcePath": str(audio_path),
            "sourceSha256": source_sha,
            "frames": frames,
            "durationSeconds": duration,
            "sourcePeakDbfs": source_peak_db,
            "lufsIntegrated": float(lufs),
            "samples": samples,
        }

    if sorted(sources) != list(PRESET_INDICES):
        raise ValueError(f"expected performance clips for presets {list(PRESET_INDICES)}, got {sorted(sources)}")
    lufs_values = np.array([lufs_by_index[index] for index in PRESET_INDICES], dtype=np.float64)
    median = float(np.median(lufs_values))
    max_dev = float(np.max(np.abs(lufs_values - median)))
    if max_dev > MAX_LOUDNESS_SPREAD_LU + 1e-6:
        raise ValueError(
            f"performance clips span {max_dev:.2f} LU from the median, above the "
            f"{MAX_LOUDNESS_SPREAD_LU:.1f} LU listening-pack match limit"
        )
    return {
        "sources": sources,
        "auditPath": str(audit_path),
        "probeMetaPath": str(probe_meta_path),
        "audioDir": str(audio_dir),
        "medianLufs": median,
        "maxLufsDeviationLu": max_dev,
    }


def make_layout(sources: dict[int, dict], seed: int, duplicates: int) -> list[dict]:
    if not isinstance(duplicates, int) or duplicates < 1 or duplicates > len(PRESET_INDICES):
        raise ValueError(f"duplicates must be an integer from 1 to {len(PRESET_INDICES)} (at least one hidden repeat is required)")
    rng = random.Random(seed)
    by_slug = {sources[index]["slug"]: index for index in PRESET_INDICES}
    duplicate_keys = rng.sample(sorted(by_slug), duplicates)
    entries = [{"slug": slug, "duplicate": False} for slug in sorted(by_slug)]
    entries += [{"slug": slug, "duplicate": True} for slug in duplicate_keys]
    order = list(range(len(entries)))
    for _ in range(1000):
        rng.shuffle(order)
        arranged = [entries[i] for i in order]
        positions: dict[str, list[int]] = {}
        for position, entry in enumerate(arranged):
            positions.setdefault(entry["slug"], []).append(position)
        spaced = True
        for slug, spots in positions.items():
            if len(spots) > 1 and any(abs(a - b) < 2 for a in spots for b in spots if a != b):
                spaced = False
        if spaced:
            break
    else:  # pragma: no cover - spacing is easy to satisfy for 5-10 clips
        raise ValueError("could not arrange hidden repeats apart from their originals")

    clip_ids = [f"clip_{i + 1:02d}" for i in range(len(arranged))]
    first_id_by_slug: dict[str, str] = {}
    layout: list[dict] = []
    for clip_id, entry in zip(clip_ids, arranged):
        slug = entry["slug"]
        index = by_slug[slug]
        if not entry["duplicate"]:
            first_id_by_slug[slug] = clip_id
    for clip_id, entry in zip(clip_ids, arranged):
        layout.append(
            {
                "clipId": clip_id,
                "slug": entry["slug"],
                "presetIndex": by_slug[entry["slug"]],
                "duplicate": bool(entry["duplicate"]),
                "duplicateOf": first_id_by_slug[entry["slug"]] if entry["duplicate"] else None,
            }
        )
    return layout


def render_reviewer_texts(clip_stats: list[dict], clip_ids: list[str], max_lufs_dev: float) -> dict[str, str]:
    durations = {item["clipId"]: item["durationSeconds"] for item in clip_stats}
    min_seconds = min(durations.values())
    max_seconds = max(durations.values())
    total_seconds = sum(durations.values())
    count = len(clip_ids)
    rows = "\n".join(
        f"| {clip_id} | `clips/{clip_id}.wav` | {durations[clip_id]:.1f} s |" for clip_id in clip_ids
    )
    scale_lines = "\n".join(
        f"| {title} | {description} |" for _, title, description in RATING_DIMENSIONS
    )
    start_here = f"""# Blind listening pack: cinematic sound design

Thank you for taking part in this private listening evaluation.

This pack contains {count} anonymous stereo clips, each {min_seconds:.1f}-{max_seconds:.1f} seconds long,
rendered offline by a pure-code sound-design synthesizer prototype. No samples
or recordings are used. Some clips are deliberately repeated so we can measure
how consistently each listener rates the same sound; rate every clip as you
hear it, even if two clips sound alike.

## Before you listen

- Use headphones or studio monitors in a quiet room. Note what you used.
- Set one comfortable listening level and do not change the volume between clips.
- Listen to each clip once from start to finish, then repeat any clip as needed.
- Rate each clip independently. Do not discuss the clips with other listeners
  before you return your form.
- The listening order is randomized. Do not try to guess how the sounds were made.

## Clips

| Clip | File | Length |
|---|---|---:|
{rows}

All files are {SAMPLE_RATE // 1000} kHz, 24-bit PCM stereo WAV. `playlist.m3u` plays them
in order in most audio players. The clips are matched in loudness to within
about {MAX_LOUDNESS_SPREAD_LU:.1f} LU (the largest measured offset in this pack is {max_lufs_dev:.2f} LU).

## How to rate

For each clip, give a whole number from 0 to 100 for each scale. Use the same
mental anchors for every clip:

- 0-19: unusable or badly flawed
- 20-39: weak; major problems
- 40-59: usable only after significant work
- 60-79: good; usable with minor reservations
- 80-100: excellent; ready for high-end work

| Scale | What it asks |
|---|---|
{scale_lines}

After the scores, note the strongest element, the weakest element or most
artificial moment, and any other comments. At the end, choose the single clip
you would reach for first in a paid cue, say whether you would choose this pack
over your current sample library (No / Maybe / Yes), and give the one change
that would raise your rating most. Background questions are optional.

Fill in `review_form.md` (print or edit the text) or `review_form.csv` (open
in a spreadsheet). Both contain the same questions. Keep clip IDs exact.

Required answers: the single best clip (or NONE), sample-library preference,
the one change that would raise your rating, your monitoring setup and your
listening level. The other background questions (role, years of experience,
time spent) are optional.

The {count} clips total about {total_seconds / 60.0:.1f} minutes. Plan for about
25-35 minutes: listening plus notes. A short break between clips is fine, but
keep the same monitoring level.

## Returning your review

Return your completed form to the person who sent you the pack. Please do not
share or publish the audio files or the form.
"""

    form_rows = "\n".join(f"| {clip_id} |  |  |  |  |  |" for clip_id in clip_ids)
    notes_sections = "\n\n".join(
        f"### {clip_id} notes\n\n"
        "- Strongest musical or sonic element:\n"
        "- Weakest element or most artificial moment:\n"
        "- Other comments:"
        for clip_id in clip_ids
    )
    question_lines = "\n".join(
        f"{index}. {prompt}\n\n   Answer:" for index, (_, prompt) in enumerate(FORM_QUESTIONS[:3], start=1)
    )
    background_lines = "\n".join(f"- {prompt}" for _, prompt in FORM_QUESTIONS[3:])
    review_form_md = f"""# Blind listening review form

Reviewer code or name: ______________________________________________

Date: ____________________

## Part 1: Rate each clip

Use a whole number from 0 to 100 for every scale. See `START_HERE.md` for the
scale descriptions and anchors.

| Clip | Overall impression | Cinematic effectiveness | Sound design quality | Mix balance and space | Usable in a paid cue |
|---|---:|---:|---:|---:|---:|
{form_rows}

Score definitions:

| Scale | What it asks |
|---|---|
{scale_lines}

{notes_sections}

## Part 2: Compare and recommend

{question_lines}

## Part 3: About you and your monitoring (optional except monitoring and level)

{background_lines}

Thank you. Please return this form to the person who sent you the pack.
"""

    buffer = io.StringIO()
    writer = csv.writer(buffer, lineterminator="\n")
    writer.writerow(CSV_PART1_HEADER)
    for clip_id in clip_ids:
        writer.writerow(["", clip_id] + [""] * (len(CSV_PART1_HEADER) - 2))
    writer.writerow([])
    writer.writerow(CSV_PART2_HEADER)
    for question_id, prompt in FORM_QUESTIONS:
        writer.writerow([question_id, prompt, ""])
    return {
        "START_HERE.md": start_here,
        "review_form.md": review_form_md,
        "review_form.csv": buffer.getvalue(),
    }


def make_playlist(clip_stats: list[dict]) -> str:
    lines = ["#EXTM3U"]
    for item in clip_stats:
        seconds = int(round(item["durationSeconds"]))
        lines.append(f"#EXTINF:{seconds},{item['clipId']}")
        lines.append(f"clips/{item['clipId']}.wav")
    return "\n".join(lines) + "\n"


def make_facilitator_readme(key: dict) -> str:
    clip_count = len(key["clips"])
    unique_count = len(PRESET_INDICES)
    return f"""# Listening pack (facilitator files)

This folder contains a ready-to-send blind listening pack for the five
cinematic sounds rendered by the current engine.

## What to send

Send **only the contents of `reviewer/`**. Do not send `answer_key.json` or
this README. The answer key maps neutral clip IDs to preset names, modes,
source renders and the hidden repeat pairs.

## What is in the reviewer folder

- `START_HERE.md` - instructions, scale anchors and listening advice.
- `clips/clip_01.wav` ... `clips/clip_{clip_count:02d}.wav` - {clip_count} anonymous,
  loudness-matched, {SAMPLE_RATE // 1000} kHz 24-bit PCM stereo WAVs. {unique_count} are unique
  performances and {clip_count - unique_count} are hidden repeats with fresh TPDF dither.
- `playlist.m3u` - plays the clips in their randomized order.
- `review_form.md` - printable or editable form.
- `review_form.csv` - the same form in spreadsheet-readable form. A blank
  template is returned as-is until a listener fills in a reviewer code and
  scores.
- `checksums.sha256` - SHA-256 hashes for every other file in `reviewer/`.

## Suggested review process

1. Recruit at least 5 working composers or sound designers who score for
   picture. More is better; confidence intervals are reported only when they
   are meaningful.
2. Send each listener a fresh copy of `reviewer/` only. Do not reveal the
   preset names, the repeat count, or how the sounds were made. The instructions
   already disclose that repeats may occur so listeners rate consistently.
3. Ask listeners to return only the completed CSV form (or transcribe the
   Markdown form into the CSV template). Keep the monitoring and level notes.
4. Do not open `answer_key.json` while recruiting or before forms are returned.
5. Score the returned forms with:

   ```bash
   python3 tools/score_listening_pack.py --key artifacts/prototype/listening_cinematic/answer_key.json \\
       --forms path/to/reviewer_forms --out artifacts/prototype/listening_cinematic/scores.json
   ```

6. Read `docs/listening-protocol.md` before running the study. It defines the
   scales, the pre-declared decision criteria, duplicate-consistency checks and
   the difference between a pilot and enough evidence to make a release claim.

## Regenerating and checking

```bash
./build/film_cinematic_probe --outdir artifacts/prototype/cinematic \\
    --meta artifacts/prototype/cinematic_probe.json
python3 tools/audit_cinematic.py --meta artifacts/prototype/cinematic_probe.json \\
    --out artifacts/prototype/cinematic_audit.json
python3 tools/build_listening_pack.py
python3 tools/build_listening_pack.py --check
```

The builder uses seed `0x{DEFAULT_SEED:X}` by default. Pass `--seed N` to
choose another assignment and `--duplicates N` to change the hidden repeat
count (1-5; at least one hidden repeat is required so repeat consistency can
be measured). `--check` rebuilds the
expected mapping in memory, verifies every reviewer file's checksum, verifies
each WAV is exactly reproducible from the source clip and seed, checks that no
private file leaked into `reviewer/`, and confirms the two forms carry the
same required questions and columns.

## Honest status

This pack can be built and verified today, but no external listener forms have
been collected for this repository snapshot. The audio checks and the scoring
tool are verified; perceptual claims wait on real returns.
"""


def validate_output_dir(out_dir: Path) -> None:
    resolved = out_dir.resolve()
    protected = {
        Path("/").resolve(),
        Path.cwd().resolve(),
        Path.cwd().resolve() / "artifacts",
        Path.cwd().resolve() / "artifacts" / "prototype",
        Path.cwd().resolve() / "src",
        Path.cwd().resolve() / "tools",
        Path.cwd().resolve() / "tests",
        Path.cwd().resolve() / "docs",
    }
    if resolved in protected:
        raise ValueError(f"refusing to replace protected output directory {resolved}")
    answer_key = out_dir / "answer_key.json"
    if out_dir.exists() and any(out_dir.iterdir()):
        if not answer_key.is_file():
            raise ValueError(f"refusing to replace non-empty folder that is not a listening pack: {out_dir}")
        try:
            key = json.loads(answer_key.read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            raise ValueError(f"refusing to replace folder with an unreadable answer key: {out_dir}") from exc
        if key.get("generatedBy") != "tools/build_listening_pack.py":
            raise ValueError(f"refusing to replace folder with a foreign answer key: {out_dir}")


def build_expected_key(
    sources: dict[int, dict],
    layout: list[dict],
    seed: int,
    duplicates: int,
    audit_path: Path,
    probe_meta_path: Path,
    audio_dir: Path,
) -> dict:
    clip_records = []
    for entry in layout:
        source = sources[entry["presetIndex"]]
        clip_records.append(
            {
                "clipId": entry["clipId"],
                "presetIndex": source["presetIndex"],
                "presetName": source["presetName"],
                "slug": source["slug"],
                "mode": source["mode"],
                "role": source["role"],
                "duplicate": entry["duplicate"],
                "duplicateOf": entry["duplicateOf"],
                "sourceFile": source["sourceFile"],
                "sourceSha256": source["sourceSha256"],
                "sourceFrames": source["frames"],
                "sourceDurationSeconds": source["durationSeconds"],
                "lufsIntegrated": source["lufsIntegrated"],
            }
        )
    unique_indices = [index for index in PRESET_INDICES]
    lufs_values = [sources[index]["lufsIntegrated"] for index in unique_indices]
    median = float(np.median(np.array(lufs_values)))
    return {
        "schema": "cinematic-listening-pack/1",
        "generatedBy": "tools/build_listening_pack.py",
        "seed": seed,
        "duplicates": duplicates,
        "sampleRate": SAMPLE_RATE,
        "bitDepth": PCM_BITS,
        "dither": "seeded TPDF, +/-1 LSB peak, independent stream per clip ID",
        "sourceProbeMeta": str(probe_meta_path),
        "sourceAudit": str(audit_path),
        "sourceAudioDir": str(audio_dir),
        "presetIndices": list(PRESET_INDICES),
        "medianLufs": median,
        "maxLufsDeviationLu": float(max(abs(value - median) for value in lufs_values)),
        "clips": clip_records,
        "hiddenRepeats": [
            {"clipId": record["clipId"], "duplicateOf": record["duplicateOf"], "presetIndex": record["presetIndex"]}
            for record in clip_records
            if record["duplicate"]
        ],
        "scaleDefinitions": [
            {"column": column, "label": label, "definition": definition}
            for column, label, definition in RATING_DIMENSIONS
        ],
    }


def render_expected_clips(sources: dict[int, dict], layout: list[dict], seed: int) -> list[dict]:
    rendered = []
    for entry in layout:
        source = sources[entry["presetIndex"]]
        q = dither_quantize_pcm24(source["samples"], seed, entry["clipId"])
        pcm = encode_pcm24(q)
        stats = pcm24_stats(q, source["frames"])
        rendered.append(
            {
                "clipId": entry["clipId"],
                "pcm": pcm,
                "q": q,
                "sha256": sha256_bytes(pcm),
                "stats": stats,
            }
        )
    return rendered


def write_checksums(reviewer_dir: Path) -> dict[str, str]:
    entries: dict[str, str] = {}
    for path in sorted(p for p in reviewer_dir.rglob("*") if p.is_file()):
        relative = path.relative_to(reviewer_dir).as_posix()
        if relative == "checksums.sha256":
            continue
        entries[relative] = sha256_file(path)
    lines = [f"{digest}  {relative}" for relative, digest in sorted(entries.items())]
    (reviewer_dir / "checksums.sha256").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return entries


def parse_checksums(text: str) -> dict[str, str]:
    entries: dict[str, str] = {}
    for line_number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        parts = line.split(None, 1)
        if len(parts) != 2 or len(parts[0]) != 64:
            raise ValueError(f"checksums.sha256 line {line_number} is not '<sha256>  <path>'")
        entries[parts[1].strip()] = parts[0]
    return entries


def validate_reviewer_texts(texts: dict[str, str]) -> None:
    for name, text in texts.items():
        lowered = text.lower()
        for term in FORBIDDEN_REVIEWER_TERMS:
            if term in lowered:
                raise ValueError(f"reviewer text {name} leaks a private term: {term!r}")
    required_columns = [header for header in CSV_PART1_HEADER]
    rows = list(csv.reader(io.StringIO(texts["review_form.csv"])))
    if not rows or rows[0] != required_columns:
        raise ValueError("review_form.csv does not start with the expected score header")
    md_lower = texts["review_form.md"].lower()
    for column, label, _ in RATING_DIMENSIONS:
        if column not in texts["review_form.csv"]:
            raise ValueError(f"review_form.csv is missing score column {column}")
        if label.lower() not in md_lower:
            raise ValueError(f"review_form.md is missing score label {label!r}")
    for question_id, prompt in FORM_QUESTIONS:
        if question_id not in texts["review_form.csv"]:
            raise ValueError(f"review_form.csv is missing question {question_id}")
        for word in prompt.lower().replace("(no / maybe / yes)", "").split():
            cleaned = word.strip(".,:;()")
            if len(cleaned) >= 4 and cleaned not in md_lower:
                raise ValueError(f"review_form.md does not match question text for {question_id}")


def validate_pack_artifacts(
    pack_dir: Path,
    sources: dict[int, dict],
    layout: list[dict],
    rendered: list[dict],
    expected_key: dict,
    strict_key: bool = True,
) -> dict:
    reviewer = pack_dir / "reviewer"
    if not reviewer.is_dir():
        raise ValueError(f"{pack_dir}: missing reviewer/ folder")
    key_path = pack_dir / "answer_key.json"
    if not key_path.is_file():
        raise ValueError(f"{pack_dir}: missing answer_key.json")
    key = json.loads(key_path.read_text(encoding="utf-8"))
    if strict_key and key != expected_key:
        raise ValueError("answer_key.json does not match the expected seeded layout or measurements")
    for name in ("README.md",):
        if not (pack_dir / name).is_file():
            raise ValueError(f"{pack_dir}: missing facilitator {name}")

    clip_ids = [entry["clipId"] for entry in layout]
    expected_reviewer = sorted(
        list(REVIEWER_FILES) + ["checksums.sha256"] + [f"clips/{clip_id}.wav" for clip_id in clip_ids]
    )
    actual_reviewer = sorted(
        path.relative_to(reviewer).as_posix() for path in reviewer.rglob("*") if path.is_file()
    )
    if actual_reviewer != expected_reviewer:
        extra = sorted(set(actual_reviewer) - set(expected_reviewer))
        missing = sorted(set(expected_reviewer) - set(actual_reviewer))
        raise ValueError(f"reviewer file set mismatch; extra={extra}, missing={missing}")
    if any("answer" in name.lower() or "key" in name.lower() for name in actual_reviewer):
        raise ValueError("a private answer file leaked into reviewer/")

    checksum_path = reviewer / "checksums.sha256"
    checksums = parse_checksums(checksum_path.read_text(encoding="utf-8"))
    covered = sorted(expected_reviewer)
    covered.remove("checksums.sha256")
    if sorted(checksums) != covered:
        raise ValueError("checksums.sha256 does not cover exactly every other reviewer file")
    for relative, digest in checksums.items():
        actual = sha256_file(reviewer / relative)
        if actual != digest:
            raise ValueError(f"checksum mismatch for reviewer/{relative}")

    texts = {name: (reviewer / name).read_text(encoding="utf-8") for name in ("START_HERE.md", "review_form.md", "review_form.csv")}
    validate_reviewer_texts(texts)

    stats_by_id = {}
    for expected in rendered:
        clip_id = expected["clipId"]
        path = reviewer / "clips" / f"{clip_id}.wav"
        q, stats = read_pcm24_wav(path)
        with wave.open(str(path), "rb") as handle:
            raw_pcm = handle.readframes(handle.getnframes())
        if sha256_bytes(raw_pcm) != expected["sha256"]:
            raise ValueError(f"{clip_id}.wav is not bit-identical to the expected rendered PCM")
        if not np.array_equal(q, expected["q"]):
            raise ValueError(f"{clip_id}.wav decodes differently from the expected samples")
        if stats["clippedSamples"] != 0:
            raise ValueError(f"{clip_id}.wav contains clipped samples")
        if stats["peakDbfs"] > MAX_REVIEWER_PEAK_DBFS + 1e-6:
            raise ValueError(f"{clip_id}.wav peak {stats['peakDbfs']:.2f} dBFS exceeds {MAX_REVIEWER_PEAK_DBFS:.1f} dBFS")
        if stats["firstSampleAbs"] > MAX_BOUNDARY_SAMPLE_ABS or stats["lastSampleAbs"] > MAX_BOUNDARY_SAMPLE_ABS:
            raise ValueError(f"{clip_id}.wav does not start and end at the silence floor")
        if abs(stats["durationSeconds"] - expected["stats"]["durationSeconds"]) > 1e-9:
            raise ValueError(f"{clip_id}.wav duration does not match the source performance clip")
        stats_by_id[clip_id] = stats

    key_clips = {record["clipId"]: record for record in key["clips"]}
    if len(key_clips) != len(clip_ids):
        raise ValueError("answer_key.json clip count mismatch")
    for expected in rendered:
        clip_id = expected["clipId"]
        if clip_id not in key_clips:
            raise ValueError(f"answer_key.json is missing {clip_id}")
        stats = stats_by_id[clip_id]
        record = key_clips[clip_id]
        if record.get("pcmSha256") != expected["sha256"]:
            raise ValueError(f"answer_key.json pcmSha256 mismatch for {clip_id}")
        for field in ("durationSeconds", "peakDbfs", "rmsDbfs"):
            if field not in record or abs(float(record[field]) - float(stats[field])) > 1e-6:
                raise ValueError(f"answer_key.json {field} mismatch for {clip_id}")

    playlist = (reviewer / "playlist.m3u").read_text(encoding="utf-8").splitlines()
    playlist_files = [line for line in playlist if line and not line.startswith("#")]
    if playlist_files != [f"clips/{clip_id}.wav" for clip_id in clip_ids]:
        raise ValueError("playlist.m3u does not list the clips in randomized order")
    for index, clip_id in enumerate(clip_ids, start=1):
        seconds = int(round(stats_by_id[clip_id]["durationSeconds"]))
        if f"#EXTINF:{seconds},{clip_id}" not in playlist:
            raise ValueError(f"playlist.m3u duration or title mismatch for {clip_id}")

    duration_total = sum(stats_by_id[clip_id]["durationSeconds"] for clip_id in clip_ids)
    hidden = [record for record in key["clips"] if record["duplicate"]]
    return {
        "clipCount": len(clip_ids),
        "uniqueClipCount": len(PRESET_INDICES),
        "hiddenRepeatCount": len(hidden),
        "totalDurationSeconds": duration_total,
        "reviewerFiles": len(actual_reviewer),
        "checksumsVerified": len(checksums),
        "peakDbfsMin": min(item["peakDbfs"] for item in stats_by_id.values()),
        "peakDbfsMax": max(item["peakDbfs"] for item in stats_by_id.values()),
        "maxLufsDeviationLu": key["maxLufsDeviationLu"],
    }


def build_pack(
    probe_meta: Path = DEFAULT_PROBE_META,
    audio_dir: Path = DEFAULT_AUDIO_DIR,
    audit_path: Path = DEFAULT_AUDIT,
    out_dir: Path = DEFAULT_OUT,
    seed: int = DEFAULT_SEED,
    duplicates: int = DEFAULT_DUPLICATES,
) -> dict:
    loaded = load_sources(probe_meta, audio_dir, audit_path)
    sources = loaded["sources"]
    layout = make_layout(sources, seed, duplicates)
    expected_key = build_expected_key(sources, layout, seed, duplicates, audit_path, probe_meta, audio_dir)
    rendered = render_expected_clips(sources, layout, seed)
    clip_ids = [entry["clipId"] for entry in layout]
    stats_by_id = {item["clipId"]: item["stats"] for item in rendered}
    for item in rendered:
        if item["stats"]["clippedSamples"] != 0:
            raise ValueError(f"{item['clipId']}: quantized clip has clipped samples")
        if item["stats"]["peakDbfs"] > MAX_REVIEWER_PEAK_DBFS + 1e-6:
            raise ValueError(f"{item['clipId']}: quantized peak exceeds {MAX_REVIEWER_PEAK_DBFS:.1f} dBFS")
    clip_stats = [{"clipId": clip_id, **stats_by_id[clip_id]} for clip_id in clip_ids]
    texts = render_reviewer_texts(clip_stats, clip_ids, loaded["maxLufsDeviationLu"])
    validate_reviewer_texts(texts)

    validate_output_dir(out_dir)
    out_dir.parent.mkdir(parents=True, exist_ok=True)
    temp_dir = Path(tempfile.mkdtemp(prefix="listening_pack_tmp_", dir=out_dir.parent))
    try:
        reviewer = temp_dir / "reviewer"
        (reviewer / "clips").mkdir(parents=True)
        for name, text in texts.items():
            (reviewer / name).write_text(text, encoding="utf-8")
        (reviewer / "playlist.m3u").write_text(make_playlist(clip_stats), encoding="utf-8")
        for item in rendered:
            write_pcm24_wav(reviewer / "clips" / f"{item['clipId']}.wav", item["pcm"])
        checksums = write_checksums(reviewer)
        for record, item in zip(expected_key["clips"], rendered):
            record["pcmSha256"] = item["sha256"]
            record["durationSeconds"] = item["stats"]["durationSeconds"]
            record["peakDbfs"] = item["stats"]["peakDbfs"]
            record["rmsDbfs"] = item["stats"]["rmsDbfs"]
            record["clippedSamples"] = item["stats"]["clippedSamples"]
        expected_key["reviewerChecksums"] = checksums
        (temp_dir / "answer_key.json").write_text(json.dumps(expected_key, indent=2) + "\n", encoding="utf-8")
        (temp_dir / "README.md").write_text(make_facilitator_readme(expected_key), encoding="utf-8")
        summary = validate_pack_artifacts(temp_dir, sources, layout, rendered, expected_key)
        if out_dir.exists():
            shutil.rmtree(out_dir)
        temp_dir.rename(out_dir)
    except Exception:
        shutil.rmtree(temp_dir, ignore_errors=True)
        raise
    return {"outDir": str(out_dir), "seed": seed, "duplicates": duplicates, **summary}


def check_pack(
    probe_meta: Path = DEFAULT_PROBE_META,
    audio_dir: Path = DEFAULT_AUDIO_DIR,
    audit_path: Path = DEFAULT_AUDIT,
    out_dir: Path = DEFAULT_OUT,
    seed: int = DEFAULT_SEED,
    duplicates: int = DEFAULT_DUPLICATES,
) -> dict:
    loaded = load_sources(probe_meta, audio_dir, audit_path)
    sources = loaded["sources"]
    layout = make_layout(sources, seed, duplicates)
    expected_key = build_expected_key(sources, layout, seed, duplicates, audit_path, probe_meta, audio_dir)
    rendered = render_expected_clips(sources, layout, seed)
    key_path = out_dir / "answer_key.json"
    if not key_path.is_file():
        raise ValueError(f"{out_dir}: missing answer_key.json")
    key = json.loads(key_path.read_text(encoding="utf-8"))
    if key.get("seed") != seed or key.get("duplicates") != duplicates:
        raise ValueError(
            f"{out_dir}: answer key seed/duplicates ({key.get('seed')}/{key.get('duplicates')}) do not match "
            f"requested {seed}/{duplicates}"
        )
    # Fill the measured/private fields before strict comparison; the answer key
    # on disk must carry these exact values.
    for record, item in zip(expected_key["clips"], rendered):
        record["pcmSha256"] = item["sha256"]
        record["durationSeconds"] = item["stats"]["durationSeconds"]
        record["peakDbfs"] = item["stats"]["peakDbfs"]
        record["rmsDbfs"] = item["stats"]["rmsDbfs"]
        record["clippedSamples"] = item["stats"]["clippedSamples"]
    checksums_path = out_dir / "reviewer" / "checksums.sha256"
    if not checksums_path.is_file():
        raise ValueError(f"{out_dir}: missing reviewer/checksums.sha256")
    expected_key["reviewerChecksums"] = parse_checksums(checksums_path.read_text(encoding="utf-8"))
    summary = validate_pack_artifacts(out_dir, sources, layout, rendered, expected_key, strict_key=False)
    if key != expected_key:
        raise ValueError("answer_key.json content does not match the expected seeded pack")
    return {"outDir": str(out_dir), "seed": seed, "duplicates": duplicates, **summary}


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--probe-meta", type=Path, default=DEFAULT_PROBE_META)
    parser.add_argument("--audio-dir", type=Path, default=DEFAULT_AUDIO_DIR)
    parser.add_argument("--audit", type=Path, default=DEFAULT_AUDIT)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--seed", type=lambda value: int(value, 0), default=DEFAULT_SEED)
    parser.add_argument("--duplicates", type=int, default=DEFAULT_DUPLICATES)
    parser.add_argument("--check", action="store_true", help="verify an existing pack without writing")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_arg_parser().parse_args(argv)
    try:
        if args.check:
            summary = check_pack(args.probe_meta, args.audio_dir, args.audit, args.out, args.seed, args.duplicates)
            print(
                f"listening pack OK: {summary['clipCount']} clips "
                f"({summary['uniqueClipCount']} unique + {summary['hiddenRepeatCount']} hidden repeats), "
                f"{summary['totalDurationSeconds']:.1f} s, {summary['reviewerFiles']} reviewer files, "
                f"{summary['checksumsVerified']} checksums verified"
            )
        else:
            summary = build_pack(args.probe_meta, args.audio_dir, args.audit, args.out, args.seed, args.duplicates)
            print(
                f"wrote {summary['outDir']}: {summary['clipCount']} clips "
                f"({summary['uniqueClipCount']} unique + {summary['hiddenRepeatCount']} hidden repeats), "
                f"{summary['totalDurationSeconds']:.1f} s, peak range "
                f"{summary['peakDbfsMin']:.2f} to {summary['peakDbfsMax']:.2f} dBFS"
            )
    except ValueError as exc:
        print(f"build_listening_pack: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
