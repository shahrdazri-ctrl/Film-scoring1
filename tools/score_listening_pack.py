#!/usr/bin/env python3
"""Score returned blind listening forms for the cinematic listening pack.

Input forms are CSV files produced from reviewer/review_form.csv. Multiple
files or a folder of files are accepted. Blank templates are skipped with a
warning; a partially filled or invalid form is an error, not silently dropped.

The primary analysis averages a reviewer's original and hidden-repeat ratings
for each true preset before averaging across reviewers, so a repeated clip
does not receive double weight. See docs/listening-protocol.md for the
pre-declared scales, criteria and honest limits on what a small panel means.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import io
import json
import math
import sys
from pathlib import Path

import numpy as np

try:
    from scipy import stats as scipy_stats
except ImportError as exc:  # pragma: no cover - environment guard
    raise SystemExit("scipy is required for confidence intervals and ICC") from exc

DEFAULT_KEY = Path("artifacts/prototype/listening_cinematic/answer_key.json")
DEFAULT_FORMS = Path("artifacts/prototype/listening_cinematic/reviewer_forms")
DEFAULT_OUT = Path("artifacts/prototype/listening_cinematic/scores.json")
FORM_QUESTIONS = (
    "single_best_clip_paid_cue",
    "library_preference",
    "one_change_to_raise_score",
    "reviewer_role",
    "years_experience",
    "monitoring",
    "listening_level",
    "time_spent_minutes",
)
REQUIRED_FORM_ANSWERS = (
    "single_best_clip_paid_cue",
    "library_preference",
    "one_change_to_raise_score",
    "monitoring",
    "listening_level",
)
NOTE_COLUMNS = ("strongest_element", "weakest_or_most_artificial", "other_comments")
DUPLICATE_GOOD_MEAN_ABS = 8.0
DUPLICATE_WEAK_MEAN_ABS = 15.0
DUPLICATE_INCONSISTENT_ABS = 20.0
ICC_MODERATE_MIN = 0.5
MIN_PANEL_FOR_RELEASE_CLAIM = 5
ACCEPTABLE_COMPOSITE = 60.0
STRONG_COMPOSITE = 75.0
NOT_READY_COMPOSITE = 50.0
ACCEPTABLE_USABLE = 60.0


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def load_key(path: Path) -> dict:
    try:
        key = json.loads(path.read_text(encoding="utf-8"))
    except OSError as exc:
        raise ValueError(f"cannot read answer key {path}: {exc}") from exc
    except ValueError as exc:
        raise ValueError(f"answer key {path} is not valid JSON: {exc}") from exc
    if key.get("generatedBy") != "tools/build_listening_pack.py":
        raise ValueError(f"{path}: not a listening-pack answer key")
    if not key.get("clips") or not key.get("scaleDefinitions"):
        raise ValueError(f"{path}: answer key has no clips or scale definitions")
    return key


def expand_form_paths(inputs: list[str | Path]) -> list[Path]:
    paths: list[Path] = []
    for item in inputs:
        path = Path(item)
        if path.is_dir():
            found = sorted(p for p in path.iterdir() if p.is_file() and p.suffix.lower() == ".csv")
            paths.extend(found)
        elif path.is_file():
            paths.append(path)
        else:
            raise ValueError(f"form path does not exist: {path}")
    unique: list[Path] = []
    seen: set[Path] = set()
    for path in paths:
        resolved = path.resolve()
        if resolved not in seen:
            seen.add(resolved)
            unique.append(path)
    return unique


def parse_int_score(raw: str, column: str, clip_id: str, errors: list[str]) -> int | None:
    text = raw.strip()
    if not text:
        errors.append(f"{clip_id}: missing score for {column}")
        return None
    try:
        value = int(text, 10)
    except ValueError:
        errors.append(f"{clip_id}: {column} must be a whole number from 0 to 100, got {raw!r}")
        return None
    if value < 0 or value > 100:
        errors.append(f"{clip_id}: {column}={value} is outside 0-100")
        return None
    return value


def parse_form(path: Path, key: dict) -> dict:
    """Parse one returned CSV form. Returns {'blank': True} for an untouched template."""
    try:
        text = path.read_text(encoding="utf-8-sig")
    except OSError as exc:
        raise ValueError(f"{path}: cannot read form: {exc}") from exc
    rows = list(csv.reader(io.StringIO(text)))
    header_index = None
    for index, row in enumerate(rows):
        if any(cell.strip() for cell in row):
            header_index = index
            break
    if header_index is None:
        return {"blank": True, "path": str(path)}
    header = [cell.strip() for cell in rows[header_index]]
    if "reviewer_code" not in header or "clip_id" not in header:
        raise ValueError(f"{path}: first row must contain reviewer_code and clip_id columns")
    clip_col = header.index("clip_id")
    code_col = header.index("reviewer_code")
    score_columns = [item["column"] for item in key["scaleDefinitions"]]
    missing_cols = [column for column in score_columns if column not in header]
    if missing_cols:
        raise ValueError(f"{path}: missing score columns {missing_cols}")
    score_idx = {column: header.index(column) for column in score_columns}
    note_idx = {column: header.index(column) for column in NOTE_COLUMNS if column in header}
    known_clips = {record["clipId"] for record in key["clips"]}

    errors: list[str] = []
    ratings: dict[str, dict[str, int]] = {}
    notes: dict[str, dict[str, str]] = {}
    codes_seen: set[str] = set()
    reviewer_code = ""
    all_rows_blank = True
    question_answers: dict[str, str] = {}
    question_row_found = False
    index = header_index + 1
    while index < len(rows):
        row = rows[index]
        stripped = [cell.strip() for cell in row]
        if not any(stripped):
            index += 1
            if question_row_found:
                break
            continue
        if stripped[0].lower() == "question_id":
            question_row_found = True
            index += 1
            continue
        if question_row_found:
            if len(row) >= 3 and stripped[0]:
                question_answers[stripped[0]] = row[2].strip() if len(row) > 2 else ""
            index += 1
            continue
        if len(row) <= max([clip_col, code_col, *score_idx.values()]):
            errors.append(f"row {index + 1}: too few columns")
            index += 1
            continue
        if stripped[clip_col] == "clip_id":
            index += 1
            continue
        code = stripped[code_col]
        clip_id = stripped[clip_col]
        if code:
            codes_seen.add(code)
            all_rows_blank = all_rows_blank and False
        if any(stripped[i] for i in score_idx.values()):
            all_rows_blank = False
        if not clip_id:
            if any(stripped[i] for i in score_idx.values()) or code:
                errors.append(f"row {index + 1}: missing clip_id")
            index += 1
            continue
        if clip_id not in known_clips:
            errors.append(f"row {index + 1}: unknown clip_id {clip_id!r}")
            index += 1
            continue
        if clip_id in ratings:
            errors.append(f"row {index + 1}: duplicate ratings for {clip_id}")
            index += 1
            continue
        scores: dict[str, int] = {}
        for column in score_columns:
            value = parse_int_score(row[score_idx[column]], column, clip_id, errors)
            if value is not None:
                scores[column] = value
        if len(scores) == len(score_columns):
            ratings[clip_id] = scores
        notes[clip_id] = {column: stripped[i] if i < len(stripped) else "" for column, i in note_idx.items()}
        index += 1

    if question_row_found:
        for qid, answer in question_answers.items():
            if answer:
                all_rows_blank = False
    if all_rows_blank and not codes_seen and not ratings:
        return {"blank": True, "path": str(path)}

    if len(codes_seen) == 0:
        errors.append("reviewer_code is blank")
    elif len(codes_seen) > 1:
        errors.append(f"more than one reviewer_code in one form: {sorted(codes_seen)}")
    else:
        reviewer_code = next(iter(codes_seen))
    missing_clips = sorted(known_clips - set(ratings))
    if missing_clips:
        errors.append(f"missing ratings for clips: {missing_clips}")
    if not question_row_found:
        errors.append("missing second block header starting with question_id")
    for qid in FORM_QUESTIONS:
        if qid not in question_answers:
            errors.append(f"missing question row: {qid}")
    for qid in REQUIRED_FORM_ANSWERS:
        if not question_answers.get(qid, "").strip():
            errors.append(f"missing required answer: {qid}")

    single_best = question_answers.get("single_best_clip_paid_cue", "").strip()
    if single_best:
        normalized_best = single_best.lower().replace(" ", "")
        if normalized_best == "none":
            single_best = "NONE"
        elif normalized_best in known_clips:
            single_best = normalized_best
        else:
            errors.append(f"single_best_clip_paid_cue must be a clip id or NONE, got {single_best!r}")
    library = question_answers.get("library_preference", "").strip().lower()
    if library:
        if library not in {"no", "maybe", "yes"}:
            errors.append(f"library_preference must be No, Maybe or Yes, got {question_answers.get('library_preference')!r}")
        else:
            library = library.capitalize()

    if errors:
        raise ValueError(f"{path}: " + "; ".join(errors))
    return {
        "blank": False,
        "path": str(path),
        "sha256": sha256_file(path),
        "reviewerCode": reviewer_code,
        "ratings": ratings,
        "notes": notes,
        "answers": {qid: question_answers.get(qid, "").strip() for qid in FORM_QUESTIONS},
        "singleBestClip": single_best or None,
        "libraryPreference": library or None,
    }


def mean_sd_ci(values: list[float]) -> dict:
    n = len(values)
    arr = np.array(values, dtype=np.float64)
    mean = float(np.mean(arr)) if n else None
    if n >= 2:
        sd = float(np.std(arr, ddof=1))
        sem = sd / math.sqrt(n)
        tcrit = float(scipy_stats.t.ppf(0.975, n - 1))
        ci_low = mean - tcrit * sem
        ci_high = mean + tcrit * sem
    else:
        sd = 0.0 if n == 1 else None
        sem = 0.0 if n == 1 else None
        ci_low = None
        ci_high = None
    return {
        "n": n,
        "mean": mean,
        "sd": sd,
        "sem": sem,
        "ci95Low": ci_low,
        "ci95High": ci_high,
        "median": float(np.median(arr)) if n else None,
        "min": float(np.min(arr)) if n else None,
        "max": float(np.max(arr)) if n else None,
    }


def competition_ranks(scores: dict[str, float], decimals: int = 6) -> dict[str, int]:
    """Rank descending with ties sharing the best rank (1, 1, 3, ...)."""
    items = sorted(scores.items(), key=lambda pair: (-round(pair[1], decimals), pair[0]))
    ranks: dict[str, int] = {}
    previous_value = None
    previous_rank = 0
    for position, (name, value) in enumerate(items, start=1):
        rounded = round(value, decimals)
        if previous_value is not None and rounded == previous_value:
            ranks[name] = previous_rank
        else:
            ranks[name] = position
            previous_rank = position
        previous_value = rounded
    return ranks


def icc_2_1(matrix: np.ndarray) -> float | None:
    """ICC(2,1), two-way random effects, absolute agreement, single rater.

    Rows are targets (presets), columns are raters. Returns None when the
    design is too small or has zero variance.
    """
    n, k = matrix.shape
    if n < 2 or k < 2:
        return None
    grand = float(np.mean(matrix))
    row_means = np.mean(matrix, axis=1)
    col_means = np.mean(matrix, axis=0)
    ss_total = float(np.sum((matrix - grand) ** 2))
    ss_rows = float(k * np.sum((row_means - grand) ** 2))
    ss_cols = float(n * np.sum((col_means - grand) ** 2))
    ss_error = ss_total - ss_rows - ss_cols
    df_rows = n - 1
    df_cols = k - 1
    df_error = (n - 1) * (k - 1)
    if df_error <= 0:
        return None
    ms_rows = ss_rows / df_rows
    ms_cols = ss_cols / df_cols
    ms_error = ss_error / df_error
    denom = ms_rows + (k - 1) * ms_error + k * (ms_cols - ms_error) / n
    if abs(denom) < 1e-12:
        return None
    value = (ms_rows - ms_error) / denom
    return float(max(-1.0, min(1.0, value)))


def mean_pairwise_spearman(matrix: np.ndarray) -> float | None:
    """Mean pairwise Spearman correlation between rater composite profiles.

    matrix shape: targets x raters. Returns None with fewer than two raters.
    """
    n, k = matrix.shape
    if k < 2 or n < 2:
        return None
    values = []
    for a in range(k):
        for b in range(a + 1, k):
            x = matrix[:, a]
            y = matrix[:, b]
            if np.std(x) < 1e-12 or np.std(y) < 1e-12:
                continue
            rho = float(scipy_stats.spearmanr(x, y).statistic)
            if math.isfinite(rho):
                values.append(rho)
    return float(np.mean(values)) if values else None


def score_forms(key: dict, forms: list[dict], warnings: list[str]) -> dict:
    presets = [int(index) for index in key["presetIndices"]]
    clip_to_preset = {record["clipId"]: int(record["presetIndex"]) for record in key["clips"]}
    duplicates = {
        record["clipId"]: record["duplicateOf"] for record in key["clips"] if record.get("duplicate")
    }
    dimensions = [item["column"] for item in key["scaleDefinitions"]]
    reviewers = sorted(forms, key=lambda form: form["reviewerCode"].lower())
    reviewer_count = len(reviewers)

    # Per-reviewer preset averages: average the reviewer's clips that map to
    # the same preset (original plus hidden repeat) before comparing reviewers.
    per_reviewer_preset: dict[str, dict[str, dict[str, float]]] = {}
    per_reviewer_composite: dict[str, dict[str, float]] = {}
    for form in reviewers:
        code = form["reviewerCode"]
        per_reviewer_preset[code] = {}
        per_reviewer_composite[code] = {}
        for preset in presets:
            clip_ids = [cid for cid, target in clip_to_preset.items() if target == preset and cid in form["ratings"]]
            if not clip_ids:
                raise ValueError(f"form {code} has no ratings for preset {preset}")
            dim_means = {}
            for column in dimensions:
                dim_means[column] = float(
                    np.mean([form["ratings"][cid][column] for cid in clip_ids])
                )
            per_reviewer_preset[code][str(preset)] = dim_means
            per_reviewer_composite[code][str(preset)] = float(np.mean(list(dim_means.values())))

    # Preset-level statistics and rankings.
    preset_results: dict[str, dict] = {}
    composite_scores: dict[str, float] = {}
    for preset in presets:
        key_str = str(preset)
        record = {
            "presetIndex": preset,
            "presetName": next(c["presetName"] for c in key["clips"] if int(c["presetIndex"]) == preset),
            "mode": next(c["mode"] for c in key["clips"] if int(c["presetIndex"]) == preset),
            "dimensions": {},
        }
        for column in dimensions:
            values = [per_reviewer_preset[form["reviewerCode"]][key_str][column] for form in reviewers]
            record["dimensions"][column] = mean_sd_ci(values)
        composite_values = [per_reviewer_composite[form["reviewerCode"]][key_str] for form in reviewers]
        record["composite"] = mean_sd_ci(composite_values)
        composite_scores[key_str] = record["composite"]["mean"]
        preset_results[key_str] = record
    overall_ranks = competition_ranks(composite_scores)
    for dimension in dimensions:
        dim_scores = {str(p): preset_results[str(p)]["dimensions"][dimension]["mean"] for p in presets}
        dim_ranks = competition_ranks(dim_scores)
        for preset in presets:
            preset_results[str(preset)]["dimensions"][dimension]["rank"] = dim_ranks[str(preset)]
    for preset in presets:
        preset_results[str(preset)]["composite"]["rank"] = overall_ranks[str(preset)]

    # Clip-level means (visible hidden repeats reported separately).
    clip_means = {}
    for record in key["clips"]:
        clip_id = record["clipId"]
        clip_means[clip_id] = {
            "presetIndex": int(record["presetIndex"]),
            "duplicate": bool(record.get("duplicate")),
            "duplicateOf": record.get("duplicateOf"),
            "dimensions": {},
        }
        for column in dimensions:
            values = [float(form["ratings"][clip_id][column]) for form in reviewers if clip_id in form["ratings"]]
            clip_means[clip_id]["dimensions"][column] = mean_sd_ci(values)
        clip_means[clip_id]["composite"] = mean_sd_ci(
            [float(np.mean(list(form["ratings"][clip_id].values()))) for form in reviewers if clip_id in form["ratings"]]
        )

    # Hidden-repeat consistency.
    pair_results = []
    all_dim_abs: list[float] = []
    all_composite_abs: list[float] = []
    inconsistent = []
    for duplicate_id, original_id in sorted(duplicates.items()):
        pair_dims: dict[str, list[float]] = {column: [] for column in dimensions}
        pair_composites: list[float] = []
        for form in reviewers:
            if duplicate_id not in form["ratings"] or original_id not in form["ratings"]:
                continue
            code = form["reviewerCode"]
            for column in dimensions:
                diff = float(form["ratings"][duplicate_id][column] - form["ratings"][original_id][column])
                pair_dims[column].append(diff)
                all_dim_abs.append(abs(diff))
            comp_dup = float(np.mean(list(form["ratings"][duplicate_id].values())))
            comp_orig = float(np.mean(list(form["ratings"][original_id].values())))
            diff_comp = comp_dup - comp_orig
            pair_composites.append(diff_comp)
            all_composite_abs.append(abs(diff_comp))
            if abs(diff_comp) > DUPLICATE_INCONSISTENT_ABS:
                inconsistent.append(
                    {"reviewerCode": code, "clipId": duplicate_id, "duplicateOf": original_id, "compositeAbsDiff": abs(diff_comp)}
                )
        pair_results.append(
            {
                "clipId": duplicate_id,
                "duplicateOf": original_id,
                "presetIndex": clip_to_preset[duplicate_id],
                "nReviewers": len(pair_composites),
                "dimensionMeanDiff": {column: (float(np.mean(vals)) if vals else None) for column, vals in pair_dims.items()},
                "compositeMeanDiff": float(np.mean(pair_composites)) if pair_composites else None,
                "compositeMeanAbsDiff": float(np.mean(np.abs(pair_composites))) if pair_composites else None,
                "compositeMaxAbsDiff": float(np.max(np.abs(pair_composites))) if pair_composites else None,
            }
        )
    dup_mean_abs = float(np.mean(all_composite_abs)) if all_composite_abs else None
    dup_max_abs = float(np.max(all_composite_abs)) if all_composite_abs else None
    if dup_mean_abs is None:
        duplicate_agreement = "not_measured_no_hidden_repeats"
    elif dup_mean_abs <= DUPLICATE_GOOD_MEAN_ABS:
        duplicate_agreement = "good"
    elif dup_mean_abs <= DUPLICATE_WEAK_MEAN_ABS:
        duplicate_agreement = "weak"
    else:
        duplicate_agreement = "poor"

    # Inter-rater reliability on composite scores (presets x reviewers).
    matrix = np.array(
        [[per_reviewer_composite[form["reviewerCode"]][str(p)] for form in reviewers] for p in presets],
        dtype=np.float64,
    )
    icc = icc_2_1(matrix) if reviewer_count >= 2 else None
    spearman = mean_pairwise_spearman(matrix) if reviewer_count >= 2 else None
    if icc is None:
        icc_interpretation = "not_available"
    elif icc < 0.5:
        icc_interpretation = "poor"
    elif icc < 0.75:
        icc_interpretation = "moderate"
    elif icc < 0.9:
        icc_interpretation = "good"
    else:
        icc_interpretation = "excellent"

    reliability = {
        "hiddenRepeats": pair_results,
        "duplicateCompositeMeanAbsDiff": dup_mean_abs,
        "duplicateCompositeMaxAbsDiff": dup_max_abs,
        "duplicateCompositeMeanAbsDiffAllDimensions": float(np.mean(all_dim_abs)) if all_dim_abs else None,
        "duplicateAgreement": duplicate_agreement,
        "inconsistentRatings": inconsistent,
        "icc21Composite": icc,
        "icc21Interpretation": icc_interpretation,
        "meanPairwiseSpearmanComposite": spearman,
        "thresholds": {
            "duplicateGoodMeanAbs": DUPLICATE_GOOD_MEAN_ABS,
            "duplicateWeakMeanAbs": DUPLICATE_WEAK_MEAN_ABS,
            "duplicateInconsistentAbs": DUPLICATE_INCONSISTENT_ABS,
            "iccModerateMin": ICC_MODERATE_MIN,
        },
    }

    # Forced choice and library preference.
    best_clip_tally: dict[str, int] = {}
    best_preset_tally: dict[str, int] = {}
    library_tally = {"No": 0, "Maybe": 0, "Yes": 0}
    none_count = 0
    for form in reviewers:
        choice = form.get("singleBestClip")
        if choice is None:
            none_count += 1
        elif choice == "NONE":
            none_count += 1
        else:
            best_clip_tally[choice] = best_clip_tally.get(choice, 0) + 1
            preset_key = str(clip_to_preset[choice])
            best_preset_tally[preset_key] = best_preset_tally.get(preset_key, 0) + 1
        pref = form.get("libraryPreference")
        if pref in library_tally:
            library_tally[pref] += 1

    # Evidence level and pre-declared decision flags.
    if reviewer_count == 0:
        evidence_level = "none"
    elif reviewer_count < MIN_PANEL_FOR_RELEASE_CLAIM:
        evidence_level = "pilot"
    elif reviewer_count < 8:
        evidence_level = "minimum_panel"
    else:
        evidence_level = "strong_panel"
    preset_flags: dict[str, list[str]] = {}
    for preset in presets:
        result = preset_results[str(preset)]
        flags: list[str] = []
        composite_mean = result["composite"]["mean"]
        if composite_mean < NOT_READY_COMPOSITE:
            flags.append("composite_below_50_not_ready")
        elif composite_mean < ACCEPTABLE_COMPOSITE:
            flags.append("composite_below_60_needs_work")
        elif composite_mean < STRONG_COMPOSITE:
            flags.append("composite_acceptable")
        else:
            flags.append("composite_strong")
        usable = result["dimensions"].get("usable_professionally_0to100")
        if usable and usable["mean"] < ACCEPTABLE_USABLE:
            flags.append("professional_usability_below_60")
        low_dims = [
            column for column in dimensions if result["dimensions"][column]["mean"] < NOT_READY_COMPOSITE
        ]
        if low_dims:
            flags.append("dimension_below_50:" + ",".join(low_dims))
        preset_flags[str(preset)] = flags

    min_composite = min(item["composite"]["mean"] for item in preset_results.values())
    min_usable = min(
        item["dimensions"].get("usable_professionally_0to100", {"mean": min_composite})["mean"]
        for item in preset_results.values()
    )
    block_reasons = []
    if reviewer_count < MIN_PANEL_FOR_RELEASE_CLAIM:
        block_reasons.append(f"fewer than {MIN_PANEL_FOR_RELEASE_CLAIM} independent reviewers")
    if min_composite < ACCEPTABLE_COMPOSITE:
        block_reasons.append(f"lowest preset composite mean {min_composite:.1f} is below {ACCEPTABLE_COMPOSITE:.0f}")
    if min_usable < ACCEPTABLE_USABLE:
        block_reasons.append(f"lowest preset usability mean {min_usable:.1f} is below {ACCEPTABLE_USABLE:.0f}")
    if dup_mean_abs is None:
        block_reasons.append("hidden-repeat consistency was not measured (no hidden repeats in the answer key)")
    elif dup_mean_abs > DUPLICATE_WEAK_MEAN_ABS:
        block_reasons.append(
            f"hidden-repeat composite mean absolute difference {dup_mean_abs:.1f} is above {DUPLICATE_WEAK_MEAN_ABS:.0f}"
        )
    if reviewer_count >= 2 and (icc is None or icc < ICC_MODERATE_MIN):
        block_reasons.append(
            f"ICC(2,1) {('unavailable' if icc is None else f'{icc:.2f}')} is below {ICC_MODERATE_MIN:.2f}"
        )
    best_mean = max(item["composite"]["mean"] for item in preset_results.values())
    top_presets = [p for p in presets if abs(preset_results[str(p)]["composite"]["mean"] - best_mean) <= 1e-6]
    criteria = {
        "evidenceLevel": evidence_level,
        "minimumPanelForReleaseClaim": MIN_PANEL_FOR_RELEASE_CLAIM,
        "acceptableCompositeMean": ACCEPTABLE_COMPOSITE,
        "strongCompositeMean": STRONG_COMPOSITE,
        "notReadyCompositeMean": NOT_READY_COMPOSITE,
        "acceptableProfessionalUsability": ACCEPTABLE_USABLE,
        "releaseClaimPossible": len(block_reasons) == 0,
        "releaseClaimBlockers": block_reasons,
        "topPresetsByComposite": top_presets,
        "presetFlags": preset_flags,
    }

    return {
        "schema": "cinematic-listening-scores/1",
        "generatedBy": "tools/score_listening_pack.py",
        "reviewerCount": reviewer_count,
        "reviewers": [
            {
                "reviewerCode": form["reviewerCode"],
                "formFile": form["path"],
                "formSha256": form["sha256"],
                "answers": form["answers"],
                "notes": form["notes"],
            }
            for form in reviewers
        ],
        "presets": preset_results,
        "clipMeans": clip_means,
        "reliability": reliability,
        "forcedChoice": {
            "singleBestClipTally": best_clip_tally,
            "singleBestPresetTally": best_preset_tally,
            "noneOrBlank": none_count,
        },
        "libraryPreferenceTally": library_tally,
        "criteria": criteria,
        "warnings": warnings,
        "limitations": [
            "Results describe only the listeners who returned forms; they are not a random or representative sample.",
            "Confidence intervals are t intervals over reviewers and are unstable with fewer than 5-8 reviewers.",
            "No reference anchors or formal MUSHRA hidden reference were used; 0-100 ratings are absolute-category judgments from a shared rubric.",
            "Hidden repeats check consistency, not truth; a consistent listener can still share a bias with other listeners.",
            "All sounds are synthesized without recordings; preference over commercial sample libraries depends on the recruited panel and task.",
            "Scores are only meaningful for this playback monitoring and level; loudness was matched within 1.5 LU in the delivered files.",
        ],
    }


def score_listening(
    key_path: Path = DEFAULT_KEY, forms_inputs: list[str | Path] | None = None, out_path: Path | None = None
) -> dict:
    key = load_key(key_path)
    inputs = forms_inputs if forms_inputs else [DEFAULT_FORMS]
    paths = expand_form_paths(inputs)
    if not paths:
        raise ValueError(f"no CSV forms found in {[str(p) for p in inputs]}")
    warnings: list[str] = []
    forms: list[dict] = []
    seen_codes: dict[str, str] = {}
    seen_hashes: dict[str, Path] = {}
    for path in paths:
        form = parse_form(path, key)
        if form.get("blank"):
            warnings.append(f"skipped blank template form: {path}")
            continue
        digest = form["sha256"]
        if digest in seen_hashes:
            raise ValueError(f"duplicate form content: {path} matches {seen_hashes[digest]}")
        seen_hashes[digest] = path
        code_key = form["reviewerCode"].lower()
        if code_key in seen_codes:
            raise ValueError(
                f"duplicate reviewer_code {form['reviewerCode']!r} in {path} and {seen_codes[code_key]}"
            )
        seen_codes[code_key] = str(path)
        forms.append(form)
    if not forms:
        raise ValueError(f"no completed forms found (only blank templates) in {[str(p) for p in inputs]}")
    result = score_forms(key, forms, warnings)
    result["answerKey"] = str(key_path)
    result["answerKeySha256"] = sha256_file(key_path)
    if out_path is not None:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def format_summary(result: dict) -> str:
    lines = [
        f"reviewers: {result['reviewerCount']}  evidence: {result['criteria']['evidenceLevel']}",
        "preset                     composite  95% CI            rank  usable",
    ]
    for item in sorted(result["presets"].values(), key=lambda entry: entry["composite"]["rank"]):
        comp = item["composite"]
        ci = (
            f"[{comp['ci95Low']:.1f}, {comp['ci95High']:.1f}]"
            if comp["ci95Low"] is not None
            else "n/a (n=1)"
        )
        usable = item["dimensions"].get("usable_professionally_0to100", {}).get("mean")
        lines.append(
            f"{item['presetName']:<26} {comp['mean']:8.1f}  {ci:<17} {comp['rank']:>4}  "
            f"{(f'{usable:.1f}' if usable is not None else 'n/a'):>6}"
        )
    rel = result["reliability"]
    dup = rel["duplicateCompositeMeanAbsDiff"]
    icc = rel["icc21Composite"]
    lines.append(
        "reliability: "
        + f"repeat agreement={rel['duplicateAgreement']} "
        + f"(mean abs diff {('n/a' if dup is None else f'{dup:.1f}')}), "
        + f"ICC(2,1)={('n/a' if icc is None else f'{icc:.2f}')} ({rel['icc21Interpretation']})"
    )
    criteria = result["criteria"]
    lines.append(
        f"release claim possible: {'YES' if criteria['releaseClaimPossible'] else 'NO'}"
        + (
            ""
            if criteria["releaseClaimPossible"]
            else " (" + "; ".join(criteria["releaseClaimBlockers"]) + ")"
        )
    )
    if result["warnings"]:
        lines.extend(f"warning: {warning}" for warning in result["warnings"])
    return "\n".join(lines)


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--key", type=Path, default=DEFAULT_KEY, help="private answer_key.json from the pack")
    parser.add_argument(
        "--forms",
        nargs="+",
        default=None,
        help="completed CSV form files or folders (default: reviewer_forms beside the pack)",
    )
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON report path (default: %(default)s)")
    parser.add_argument("--no-out", action="store_true", help="print summary only; write no JSON file")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_arg_parser().parse_args(argv)
    try:
        result = score_listening(args.key, args.forms, None if args.no_out else args.out)
    except ValueError as exc:
        print(f"score_listening_pack: error: {exc}", file=sys.stderr)
        return 1
    print(format_summary(result))
    if not args.no_out:
        print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
