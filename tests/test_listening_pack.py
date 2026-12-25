#!/usr/bin/env python3
"""Regression and contract tests for the cinematic listening pack and scorer."""

from __future__ import annotations

import contextlib
import csv
import hashlib
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from scipy.io import wavfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import build_listening_pack as pack  # noqa: E402
import score_listening_pack as scorer  # noqa: E402

PRESET_META = [
    (7, "Black Tide", "black_tide", "Drone"),
    (8, "Suspended Floor", "suspended_floor", "Tension"),
    (9, "Ascent Engine", "ascent_engine", "Riser"),
    (10, "Passing Front", "passing_front", "Whoosh"),
    (11, "Monolith Fall", "monolith_fall", "Impact"),
]
LUFS = {7: -20.0, 8: -19.5, 9: -20.4, 10: -19.8, 11: -20.2}
DIMENSIONS = [column for column, _, _ in pack.RATING_DIMENSIONS]
CLIP_SECONDS = 8.0


def write_synthetic_inputs(root: Path) -> tuple[Path, Path, Path]:
    audio_dir = root / "cinematic"
    audio_dir.mkdir(parents=True, exist_ok=True)
    sr = 48000
    frames = int(CLIP_SECONDS * sr)
    t = np.arange(frames, dtype=np.float64) / sr
    clips = []
    presets = []
    audit = {"generatedBy": "tools/audit_cinematic.py", "passed": True, "presets": {}}
    per_clip_audit = {}
    for number, (index, name, slug, mode) in enumerate(PRESET_META):
        hz = 110.0 + 55.0 * number
        tone = 0.35 * np.sin(2.0 * np.pi * hz * t) + 0.05 * np.sin(2.0 * np.pi * (hz * 1.5) * t)
        envelope = np.ones(frames, dtype=np.float64)
        ramp = 2400
        envelope[:ramp] = np.linspace(0.0, 1.0, ramp)
        envelope[-ramp:] = np.linspace(1.0, 0.0, ramp)
        tone *= envelope
        stereo = np.stack([tone, 0.8 * tone], axis=1).astype(np.float32)
        file_name = f"perf_{index}_{slug}.wav"
        audio_path = audio_dir / file_name
        wavfile.write(str(audio_path), sr, stereo)
        clips.append({"kind": "performance", "presetIndex": index, "file": file_name, "seconds": CLIP_SECONDS, "frames": frames})
        clips.append({"kind": "pushed", "presetIndex": index, "file": "ignored.wav", "seconds": CLIP_SECONDS})
        presets.append(
            {
                "index": index,
                "name": name,
                "slug": slug,
                "role": f"Role {index}",
                "cinematic": {"mode": mode},
            }
        )
        per_clip_audit[str(index)] = {
            "file": file_name,
            "frames": frames,
            "sha256": hashlib.sha256(audio_path.read_bytes()).hexdigest(),
            "lufsIntegrated": LUFS[index],
        }
    meta_path = root / "cinematic_probe.json"
    meta_path.write_text(
        json.dumps({"generatedBy": "film_cinematic_probe", "sampleRate": sr, "presets": presets, "clips": clips}),
        encoding="utf-8",
    )
    audit["probeMetaSha256"] = hashlib.sha256(meta_path.read_bytes()).hexdigest()
    audit["sampleRate"] = sr
    for index, entry in per_clip_audit.items():
        audit["presets"][index] = {"performance": entry}
    audit_path = root / "cinematic_audit.json"
    audit_path.write_text(json.dumps(audit), encoding="utf-8")
    return meta_path, audio_dir, audit_path


def fill_form(
    template: Path,
    out_path: Path,
    code: str,
    scores: dict[str, dict[str, int]],
    *,
    notes: dict[str, dict[str, str]] | None = None,
    single_best: str = "NONE",
    library: str = "No",
    answers: dict[str, str] | None = None,
) -> Path:
    rows = list(csv.reader(io.StringIO(template.read_text(encoding="utf-8"))))
    header = rows[0]
    out_rows = [header]
    question_header_seen = False
    for row in rows[1:]:
        if not row:
            out_rows.append([])
            continue
        if row[0] == "question_id":
            question_header_seen = True
            out_rows.append(row)
            continue
        if question_header_seen:
            qid = row[0]
            defaults = {
                "single_best_clip_paid_cue": single_best,
                "library_preference": library,
                "one_change_to_raise_score": "Tighten the low-mid balance",
                "monitoring": "Closed-back studio headphones",
                "listening_level": "Moderate, about 75 dBA",
            }
            answer = defaults.get(qid, "")
            if answers and qid in answers:
                answer = answers[qid]
            out_rows.append([row[0], row[1], answer])
            continue
        clip_id = row[1].strip()
        if clip_id not in scores:
            out_rows.append(row)
            continue
        row = list(row)
        row[0] = code
        for column, value in scores[clip_id].items():
            row[header.index(column)] = str(value)
        if notes and clip_id in notes:
            for column, value in notes[clip_id].items():
                if column in header:
                    row[header.index(column)] = value
        out_rows.append(row)
    buffer = io.StringIO()
    writer = csv.writer(buffer, lineterminator="\n")
    writer.writerows(out_rows)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(buffer.getvalue(), encoding="utf-8")
    return out_path


def make_ratings(key: dict, by_preset: dict[int, int], dim_offset: int = 0) -> dict[str, dict[str, int]]:
    ratings = {}
    for record in key["clips"]:
        preset = int(record["presetIndex"])
        base = by_preset[preset]
        ratings[record["clipId"]] = {
            column: max(0, min(100, base + dim_offset * position))
            for position, column in enumerate(DIMENSIONS)
        }
    return ratings


class ListeningPackTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory()
        cls.root = Path(cls._tmp.name)
        cls.meta, cls.audio_dir, cls.audit = write_synthetic_inputs(cls.root / "inputs")
        cls.pack_dir = cls.root / "pack"
        cls.summary = pack.build_pack(cls.meta, cls.audio_dir, cls.audit, cls.pack_dir)
        cls.key = json.loads((cls.pack_dir / "answer_key.json").read_text(encoding="utf-8"))

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp.cleanup()

    def copy_pack(self) -> Path:
        destination = Path(tempfile.mkdtemp(dir=self.root)) / "pack"
        shutil.copytree(self.pack_dir, destination)
        return destination

    def test_build_summary_and_layout(self) -> None:
        self.assertEqual(self.summary["clipCount"], 7)
        self.assertEqual(self.summary["uniqueClipCount"], 5)
        self.assertEqual(self.summary["hiddenRepeatCount"], 2)
        self.assertAlmostEqual(self.summary["totalDurationSeconds"], 56.0, places=6)
        self.assertEqual(self.summary["reviewerFiles"], 12)
        self.assertEqual(self.summary["checksumsVerified"], 11)
        self.assertEqual(self.key["seed"], pack.DEFAULT_SEED)
        self.assertEqual(len(self.key["clips"]), 7)
        by_id = {record["clipId"]: record for record in self.key["clips"]}
        self.assertEqual([record["clipId"] for record in self.key["clips"]], [f"clip_{i:02d}" for i in range(1, 8)])
        self.assertEqual({int(record["presetIndex"]) for record in self.key["clips"]}, {7, 8, 9, 10, 11})
        for clip_id, record in by_id.items():
            self.assertEqual(record["duplicate"], record["duplicateOf"] is not None)
        duplicates = [record for record in self.key["clips"] if record["duplicate"]]
        self.assertEqual(len(duplicates), 2)
        self.assertEqual(len({record["presetIndex"] for record in duplicates}), 2)
        positions = {record["clipId"]: index for index, record in enumerate(self.key["clips"])}
        for record in duplicates:
            original = by_id[record["duplicateOf"]]
            self.assertFalse(original["duplicate"])
            self.assertEqual(original["presetIndex"], record["presetIndex"])
            self.assertGreaterEqual(abs(positions[record["clipId"]] - positions[record["duplicateOf"]]), 2)
        self.assertTrue(self.pack_dir.joinpath("README.md").is_file())
        self.assertFalse((self.pack_dir / "reviewer" / "answer_key.json").exists())
        self.assertEqual(
            pack.make_layout({entry[0]: {"slug": entry[2]} for entry in PRESET_META}, pack.DEFAULT_SEED, 2),
            pack.make_layout({entry[0]: {"slug": entry[2]} for entry in PRESET_META}, pack.DEFAULT_SEED, 2),
        )
        with self.assertRaisesRegex(ValueError, "duplicates"):
            pack.make_layout({entry[0]: {"slug": entry[2]} for entry in PRESET_META}, 1, 6)
        with self.assertRaisesRegex(ValueError, "at least one hidden repeat"):
            pack.make_layout({entry[0]: {"slug": entry[2]} for entry in PRESET_META}, 1, 0)

    def test_reviewer_documents_and_checksums(self) -> None:
        reviewer = self.pack_dir / "reviewer"
        files = sorted(path.relative_to(reviewer).as_posix() for path in reviewer.rglob("*") if path.is_file())
        self.assertEqual(len(files), 12)
        self.assertIn("checksums.sha256", files)
        checksums = pack.parse_checksums((reviewer / "checksums.sha256").read_text(encoding="utf-8"))
        self.assertEqual(len(checksums), 11)
        for relative, digest in checksums.items():
            self.assertEqual(hashlib.sha256((reviewer / relative).read_bytes()).hexdigest(), digest)
        for name in ("START_HERE.md", "review_form.md", "review_form.csv", "playlist.m3u"):
            text = (reviewer / name).read_text(encoding="utf-8").lower()
            for term in pack.FORBIDDEN_REVIEWER_TERMS:
                self.assertNotIn(term, text, f"{name} leaked {term!r}")
        start = (reviewer / "START_HERE.md").read_text(encoding="utf-8")
        self.assertIn("24-bit PCM stereo WAV", start)
        self.assertIn("repeated", start.lower())
        self.assertIn("required answers", start.lower())
        self.assertIn("monitoring", start.lower())
        rows = list(csv.reader(io.StringIO((reviewer / "review_form.csv").read_text(encoding="utf-8"))))
        self.assertEqual(rows[0], list(pack.CSV_PART1_HEADER))
        clip_rows = [row for row in rows[1:8]]
        self.assertEqual([row[1] for row in clip_rows], [f"clip_{i:02d}" for i in range(1, 8)])
        self.assertTrue(all(all(cell == "" for cell in row[2:]) for row in clip_rows))
        md = (reviewer / "review_form.md").read_text(encoding="utf-8")
        for _, label, _ in pack.RATING_DIMENSIONS:
            self.assertIn(label, md)
        q, stats = pack.read_pcm24_wav(reviewer / "clips" / "clip_01.wav")
        self.assertEqual(stats["bitDepth"], 24)
        self.assertEqual(stats["channels"], 2)
        self.assertEqual(stats["clippedSamples"], 0)
        self.assertLessEqual(stats["peakDbfs"], pack.MAX_REVIEWER_PEAK_DBFS + 1e-6)
        self.assertAlmostEqual(stats["durationSeconds"], CLIP_SECONDS, places=6)
        self.assertEqual(q.size, int(CLIP_SECONDS * 48000) * 2)

    def test_playlist(self) -> None:
        lines = (self.pack_dir / "reviewer" / "playlist.m3u").read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], "#EXTM3U")
        clip_files = [line for line in lines if not line.startswith("#")]
        self.assertEqual(clip_files, [f"clips/clip_{i:02d}.wav" for i in range(1, 8)])

    def test_check_pack_passes_and_seed_mismatch_fails(self) -> None:
        result = pack.check_pack(self.meta, self.audio_dir, self.audit, self.pack_dir)
        self.assertEqual(result["clipCount"], 7)
        with self.assertRaisesRegex(ValueError, "seed/duplicates"):
            pack.check_pack(self.meta, self.audio_dir, self.audit, self.pack_dir, seed=pack.DEFAULT_SEED + 1)

    def test_check_detects_tampered_clip(self) -> None:
        copy = self.copy_pack()
        clip = copy / "reviewer" / "clips" / "clip_03.wav"
        data = bytearray(clip.read_bytes())
        data[-1] ^= 0x01
        clip.write_bytes(bytes(data))
        with self.assertRaisesRegex(ValueError, "checksum mismatch|not bit-identical"):
            pack.check_pack(self.meta, self.audio_dir, self.audit, copy)

    def test_check_detects_private_file_in_reviewer(self) -> None:
        copy = self.copy_pack()
        shutil.copy2(copy / "answer_key.json", copy / "reviewer" / "answer_key.json")
        with self.assertRaisesRegex(ValueError, "file set mismatch|leaked"):
            pack.check_pack(self.meta, self.audio_dir, self.audit, copy)

    def test_check_detects_text_leak_even_with_updated_checksums(self) -> None:
        copy = self.copy_pack()
        start = copy / "reviewer" / "START_HERE.md"
        start.write_text(start.read_text(encoding="utf-8") + "\nThis one is Black Tide.\n", encoding="utf-8")
        pack.write_checksums(copy / "reviewer")
        with self.assertRaisesRegex(ValueError, "leaks a private term"):
            pack.check_pack(self.meta, self.audio_dir, self.audit, copy)

    def test_check_detects_form_column_tamper(self) -> None:
        copy = self.copy_pack()
        form = copy / "reviewer" / "review_form.csv"
        form.write_text(form.read_text(encoding="utf-8").replace("overall_impression_0to100", "overall"), encoding="utf-8")
        pack.write_checksums(copy / "reviewer")
        with self.assertRaisesRegex(ValueError, "score header|missing"):
            pack.check_pack(self.meta, self.audio_dir, self.audit, copy)

    def test_check_detects_key_tamper(self) -> None:
        copy = self.copy_pack()
        key_path = copy / "answer_key.json"
        key = json.loads(key_path.read_text(encoding="utf-8"))
        key["clips"][0]["presetName"] = "Wrong"
        key_path.write_text(json.dumps(key, indent=2), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "answer_key"):
            pack.check_pack(self.meta, self.audio_dir, self.audit, copy)

    def test_refuses_unsafe_output_and_bad_sources(self) -> None:
        foreign = self.root / "foreign"
        foreign.mkdir()
        (foreign / "keep.txt").write_text("do not delete", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "refusing to replace non-empty"):
            pack.build_pack(self.meta, self.audio_dir, self.audit, foreign)
        self.assertTrue((foreign / "keep.txt").is_file())
        with self.assertRaisesRegex(ValueError, "protected"):
            pack.validate_output_dir(Path("artifacts"))
        bad_audit = self.root / "bad_audit.json"
        audit = json.loads(self.audit.read_text(encoding="utf-8"))
        audit["passed"] = False
        bad_audit.write_text(json.dumps(audit), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "did not pass"):
            pack.load_sources(self.meta, self.audio_dir, bad_audit)
        spread_audit = self.root / "spread_audit.json"
        audit = json.loads(self.audit.read_text(encoding="utf-8"))
        audit["presets"]["11"]["performance"]["lufsIntegrated"] = -15.0
        spread_audit.write_text(json.dumps(audit), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "LU"):
            pack.load_sources(self.meta, self.audio_dir, spread_audit)

    def test_pack_requires_current_audit_hashes_and_frames(self) -> None:
        stale_meta_audit = self.root / "stale_meta_audit.json"
        audit = json.loads(self.audit.read_text(encoding="utf-8"))
        audit["probeMetaSha256"] = "0" * 64
        stale_meta_audit.write_text(json.dumps(audit), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "probe metadata hash does not match"):
            pack.load_sources(self.meta, self.audio_dir, stale_meta_audit)
        stale_clip_audit = self.root / "stale_clip_audit.json"
        audit = json.loads(self.audit.read_text(encoding="utf-8"))
        audit["presets"]["8"]["performance"]["sha256"] = "1" * 64
        stale_clip_audit.write_text(json.dumps(audit), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "performance clip hash"):
            pack.load_sources(self.meta, self.audio_dir, stale_clip_audit)
        stale_frames_audit = self.root / "stale_frames_audit.json"
        audit = json.loads(self.audit.read_text(encoding="utf-8"))
        audit["presets"]["9"]["performance"]["frames"] = 1
        stale_frames_audit.write_text(json.dumps(audit), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "performance entry frames"):
            pack.load_sources(self.meta, self.audio_dir, stale_frames_audit)
        # Changing a source WAV without regenerating the audit must fail the build.
        changed_audio = self.root / "changed_audio"
        shutil.copytree(self.audio_dir, changed_audio)
        clip_path = changed_audio / "perf_7_black_tide.wav"
        _, data = wavfile.read(str(clip_path))
        data = data.copy()
        data[100, 0] = np.float32(0.0)
        wavfile.write(str(clip_path), 48000, data)
        with self.assertRaisesRegex(ValueError, "performance clip hash"):
            pack.load_sources(self.meta, changed_audio, self.audit)

    def form_dir(self, name: str) -> Path:
        directory = Path(tempfile.mkdtemp(dir=self.root)) / name
        directory.mkdir(parents=True)
        return directory

    def template(self) -> Path:
        return self.pack_dir / "reviewer" / "review_form.csv"

    def test_scorer_two_reviewers(self) -> None:
        forms = self.form_dir("forms_two")
        r1_scores = make_ratings(self.key, {7: 82, 8: 61, 9: 73, 10: 54, 11: 66}, dim_offset=-1)
        r2_scores = make_ratings(self.key, {7: 71, 8: 79, 9: 67, 10: 58, 11: 75}, dim_offset=1)
        # Make one hidden repeat slightly inconsistent for R2 to exercise reliability.
        dup_record = next(record for record in self.key["clips"] if record["duplicate"])
        for column in DIMENSIONS:
            r2_scores[dup_record["clipId"]][column] = min(100, r2_scores[dup_record["clipId"]][column] + 4)
        fill_form(
            self.template(), forms / "r1.csv", "R1", r1_scores,
            single_best="clip_01", library="Maybe", notes={"clip_01": {"strongest_element": "weight"}},
        )
        fill_form(self.template(), forms / "r2.csv", "R2", r2_scores, single_best="NONE", library="No")
        # A blank template in the folder is skipped with a warning, not scored.
        shutil.copy2(self.template(), forms / "blank_template.csv")
        result = scorer.score_listening(
            self.pack_dir / "answer_key.json", [forms], None
        )
        self.assertEqual(result["reviewerCount"], 2)
        self.assertEqual(len(result["warnings"]), 1)
        self.assertIn("blank template", result["warnings"][0])
        self.assertEqual(result["criteria"]["evidenceLevel"], "pilot")
        self.assertFalse(result["criteria"]["releaseClaimPossible"])
        self.assertTrue(any("fewer than 5" in reason for reason in result["criteria"]["releaseClaimBlockers"]))
        by_id = {record["clipId"]: record for record in self.key["clips"]}
        # Primary means average each reviewer's original + hidden repeat first.
        expected_r1 = {}
        expected_r2 = {}
        for reviewer_scores, target in ((r1_scores, expected_r1), (r2_scores, expected_r2)):
            for preset in (7, 8, 9, 10, 11):
                ids = [cid for cid, rec in by_id.items() if rec["presetIndex"] == preset]
                dim_means = [
                    float(np.mean([reviewer_scores[cid][column] for cid in ids])) for column in DIMENSIONS
                ]
                target[preset] = float(np.mean(dim_means))
        for preset in (7, 8, 9, 10, 11):
            expected = float(np.mean([expected_r1[preset], expected_r2[preset]]))
            actual = result["presets"][str(preset)]["composite"]["mean"]
            self.assertAlmostEqual(actual, expected, places=9)
            self.assertIsNotNone(result["presets"][str(preset)]["composite"]["ci95Low"])
            self.assertLess(result["presets"][str(preset)]["composite"]["ci95Low"], actual)
            self.assertGreater(result["presets"][str(preset)]["composite"]["ci95High"], actual)
        self.assertEqual(result["presets"]["7"]["composite"]["rank"], 1)
        self.assertEqual(result["presets"]["10"]["composite"]["rank"], 5)
        self.assertGreater(result["reliability"]["duplicateCompositeMeanAbsDiff"], 0.0)
        self.assertEqual(result["reliability"]["icc21Interpretation"] in {"poor", "moderate", "good", "excellent"}, True)
        self.assertEqual(result["forcedChoice"]["singleBestPresetTally"], {str(by_id["clip_01"]["presetIndex"]): 1})
        self.assertEqual(result["forcedChoice"]["noneOrBlank"], 1)
        self.assertEqual(result["libraryPreferenceTally"], {"No": 1, "Maybe": 1, "Yes": 0})
        self.assertEqual(result["reviewers"][0]["notes"]["clip_01"]["strongest_element"], "weight")
        # Reviewer form content is hashed and file paths are recorded.
        self.assertEqual(len(result["reviewers"]), 2)
        self.assertTrue(all(len(item["formSha256"]) == 64 for item in result["reviewers"]))

    def test_scorer_five_reviewer_panel_can_pass_release_flags(self) -> None:
        forms = self.form_dir("forms_five")
        base = {7: 86, 8: 78, 9: 80, 10: 70, 11: 75}
        for number in range(5):
            scores = make_ratings(
                self.key,
                {preset: value + (number % 2) for preset, value in base.items()},
                dim_offset=0,
            )
            fill_form(
                self.template(),
                forms / f"r{number}.csv",
                f"P{number}",
                scores,
                single_best="clip_01",
                library="Yes",
            )
        result = scorer.score_listening(self.pack_dir / "answer_key.json", [forms], None)
        self.assertEqual(result["reviewerCount"], 5)
        self.assertEqual(result["criteria"]["evidenceLevel"], "minimum_panel")
        self.assertEqual(result["reliability"]["duplicateCompositeMeanAbsDiff"], 0.0)
        self.assertEqual(result["reliability"]["duplicateAgreement"], "good")
        self.assertIsNotNone(result["reliability"]["icc21Composite"])
        self.assertTrue(result["criteria"]["releaseClaimPossible"], result["criteria"]["releaseClaimBlockers"])
        self.assertEqual(result["criteria"]["releaseClaimBlockers"], [])
        self.assertEqual(result["criteria"]["topPresetsByComposite"], [7])
        clip_one_preset = next(
            str(int(record["presetIndex"])) for record in self.key["clips"] if record["clipId"] == "clip_01"
        )
        self.assertEqual(result["forcedChoice"]["singleBestPresetTally"], {clip_one_preset: 5})
        self.assertEqual(result["libraryPreferenceTally"], {"No": 0, "Maybe": 0, "Yes": 5})

    def test_scorer_rejects_invalid_forms(self) -> None:
        scores = make_ratings(self.key, {7: 80, 8: 70, 9: 75, 10: 60, 11: 65})
        bad_dir = self.form_dir("bad")
        bad = fill_form(self.template(), bad_dir / "missing.csv", "A1", scores)
        text = bad.read_text(encoding="utf-8").replace(",80,", ",,", 1)
        bad.write_text(text, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "missing score"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [bad_dir], None)
        bad = fill_form(self.template(), bad_dir / "range.csv", "A2", scores)
        first_clip = next(iter(scores))
        scores_bad = {k: dict(v) for k, v in scores.items()}
        scores_bad[first_clip][DIMENSIONS[0]] = 101
        fill_form(self.template(), bad, "A2", scores_bad)
        with self.assertRaisesRegex(ValueError, "outside 0-100"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [bad], None)
        scores_bad = {k: dict(v) for k, v in scores.items()}
        scores_bad[first_clip][DIMENSIONS[0]] = 55.5
        fill_form(self.template(), bad, "A3", scores_bad)
        with self.assertRaisesRegex(ValueError, "whole number"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [bad], None)
        fill_form(self.template(), bad, "A4", scores, single_best="clip_99")
        with self.assertRaisesRegex(ValueError, "single_best_clip_paid_cue"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [bad], None)
        fill_form(self.template(), bad, "A5", scores, library="Sometimes")
        with self.assertRaisesRegex(ValueError, "library_preference"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [bad], None)
        fill_form(self.template(), bad, "A6", scores)
        text = bad.read_text(encoding="utf-8").replace("reviewer_role,", "reviewer_job,", 1)
        bad.write_text(text, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "missing question row: reviewer_role"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [bad], None)
        for required_qid in scorer.REQUIRED_FORM_ANSWERS:
            missing_dir = self.form_dir(f"missing_{required_qid}")
            fill_form(
                self.template(), missing_dir / "blank_answer.csv", "A7", scores,
                answers={required_qid: ""},
            )
            with self.assertRaisesRegex(ValueError, f"missing required answer: {required_qid}"):
                scorer.score_listening(self.pack_dir / "answer_key.json", [missing_dir], None)
        # Blank template only, and duplicate reviewer codes across files.
        blank_dir = self.form_dir("blank_only")
        shutil.copy2(self.template(), blank_dir / "template.csv")
        with self.assertRaisesRegex(ValueError, "no completed forms"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [blank_dir], None)
        dup_dir = self.form_dir("dup_codes")
        fill_form(self.template(), dup_dir / "one.csv", "SAME", scores)
        fill_form(self.template(), dup_dir / "two.csv", "same", scores, single_best="NONE")
        with self.assertRaisesRegex(ValueError, "duplicate reviewer_code"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [dup_dir], None)
        same_dir = self.form_dir("same_content")
        fill_form(self.template(), same_dir / "one.csv", "SAME", scores)
        shutil.copy2(same_dir / "one.csv", same_dir / "copy.csv")
        with self.assertRaisesRegex(ValueError, "duplicate form content"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [same_dir], None)
        with self.assertRaisesRegex(ValueError, "does not exist"):
            scorer.score_listening(self.pack_dir / "answer_key.json", [self.root / "no_such_dir"], None)

    def test_scorer_zero_repeats_cannot_claim_release(self) -> None:
        key = json.loads((self.pack_dir / "answer_key.json").read_text(encoding="utf-8"))
        for record in key["clips"]:
            record["duplicate"] = False
            record["duplicateOf"] = None
        key["duplicates"] = 0
        zero_key_path = self.root / "zero_repeat_key.json"
        zero_key_path.write_text(json.dumps(key), encoding="utf-8")
        forms = self.form_dir("zero_repeat_forms")
        base = {7: 86, 8: 78, 9: 80, 10: 70, 11: 75}
        for number in range(5):
            scores = make_ratings(key, {preset: value + (number % 2) for preset, value in base.items()})
            fill_form(self.template(), forms / f"r{number}.csv", f"Z{number}", scores, single_best="clip_01", library="Yes")
        result = scorer.score_listening(zero_key_path, [forms], None)
        self.assertEqual(result["reliability"]["duplicateAgreement"], "not_measured_no_hidden_repeats")
        self.assertFalse(result["criteria"]["releaseClaimPossible"])
        self.assertTrue(
            any("hidden-repeat consistency was not measured" in reason for reason in result["criteria"]["releaseClaimBlockers"])
        )

    def test_scorer_cli_exit_codes(self) -> None:
        forms = self.form_dir("cli")
        scores = make_ratings(self.key, {7: 80, 8: 70, 9: 75, 10: 60, 11: 65})
        fill_form(self.template(), forms / "form.csv", "CLI1", scores)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = scorer.main(["--key", str(self.pack_dir / "answer_key.json"), "--forms", str(forms), "--no-out"])
        self.assertEqual(code, 0)
        self.assertIn("reviewers: 1", out.getvalue())
        self.assertIn("release claim possible: NO", out.getvalue())
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = scorer.main(["--key", str(self.pack_dir / "answer_key.json"), "--forms", str(self.root / "missing"), "--no-out"])
        self.assertEqual(code, 1)
        self.assertIn("error:", err.getvalue())

    def test_builder_cli_check(self) -> None:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = pack.main(
                [
                    "--probe-meta", str(self.meta), "--audio-dir", str(self.audio_dir),
                    "--audit", str(self.audit), "--out", str(self.pack_dir), "--check",
                ]
            )
        self.assertEqual(code, 0)
        self.assertIn("listening pack OK", out.getvalue())
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = pack.main(
                [
                    "--probe-meta", str(self.meta), "--audio-dir", str(self.audio_dir),
                    "--audit", str(self.audit), "--out", str(self.pack_dir), "--duplicates", "9", "--check",
                ]
            )
        self.assertEqual(code, 1)
        self.assertIn("duplicates", err.getvalue())


if __name__ == "__main__":
    unittest.main()
