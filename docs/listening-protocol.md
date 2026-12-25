# Listening-test protocol: cinematic sound pack

This protocol defines how the five cinematic factory presets (indices 7-11:
Black Tide, Suspended Floor, Ascent Engine, Passing Front, Monolith Fall)
are evaluated by human listeners. It separates measured audio evidence from
perceptual claims. Objective checks live in `tools/audit_cinematic.py`; this
document covers the blind listening study, its scoring rules and its honest
limits.

**Current status: no human listener forms exist yet.** The pack builds,
verifies and scores correctly, and the scorer is covered by synthetic
regression tests, but no perceptual claim in this repository is based on real
listeners. Run the study below before treating preference or quality ratings
as evidence.

## 1. What is measured and why

The five sounds are short, procedural, cinematic performance clips rendered
through the full engine path: cinematic voice, procedural reverb, lane mix
and the shared master chain. The listening study asks whether working
composers and sound designers find them effective, well made and usable for
picture. It does not measure musical composition, since each clip is a
preset demonstration rather than a finished cue.

The objective audit answers different questions: integrated loudness
matching, headroom and true peak, master-chain activity, mono compatibility,
mode-specific behaviour, preset distinctness and macro response. Use both
sets of evidence. A passing audio audit never proves that a sound is
pleasing or useful.

## 2. Pack construction

`tools/build_listening_pack.py` builds a pack from the five `performance`
clips in `artifacts/prototype/cinematic_probe.json` and the passing report in
`artifacts/prototype/cinematic_audit.json`.

- **Blind IDs.** The five unique clips are shuffled with a seeded RNG and
  renamed `clip_01` ... `clip_05` (or higher with repeats). IDs carry no
  preset, mode, role or source-name information.
- **Hidden repeats.** Two of the five clips are repeated as extra clips under
  new IDs (default `--duplicates 2`). Repeats are placed at least two
  positions away from their original and never beside it. Each repeat uses
  the same source performance with fresh seeded TPDF dither, so its bytes
  differ at the least significant bit while its audible content is identical.
- **Format.** 48 kHz, 24-bit PCM stereo WAV, peak below -1 dBFS, zero clipped
  samples, first and last sample at the silence floor.
- **Loudness matching.** The source clips must already be within 1.5 LU of
  their median integrated loudness in the cinematic audit. In the current
  pack the largest offset is 1.07 LU. No extra gain is applied in the pack,
  so listeners hear the product's calibrated output levels.
- **Reviewer folder.** `reviewer/` holds the clips, `playlist.m3u`,
  `START_HERE.md`, `review_form.md`, `review_form.csv` and
  `checksums.sha256`. Send only this folder. Never send `answer_key.json` or
  the pack `README.md`.
- **Integrity.** `python3 tools/build_listening_pack.py --check` rebuilds the
  expected assignment in memory, verifies every checksum, verifies each WAV
  decodes to the exact expected seeded PCM, checks the reviewer file set, and
  rejects private terms or files in `reviewer/`. The builder also refuses to
  overwrite a non-empty folder that is not an existing listening pack.

`reviewer/START_HERE.md` tells listeners that repeats may occur, so they rate
every clip independently as heard. It does not reveal how many repeats exist,
which clips are repeats, the preset names, the modes or the synthesis method.
The private `answer_key.json` stores the full mapping, repeat pairs, source
file hashes, measured loudness and PCM hashes.

## 3. Recruitment and listening procedure

1. Recruit working composers, orchestrators, sound designers or re-recording
   mixers who score for picture. The minimum useful panel is **5 independent
   listeners**; **8 or more** is strongly preferred for stable group
   estimates. A single listener is a pilot, not a panel.
2. Send each listener a fresh copy of `reviewer/` and the returned-form
   address. Do not describe the sounds, the number of presets or the repeat
   count before they return their form. Ask them not to read the checksums or
   try to identify the source.
3. Listeners use headphones or studio monitors in a quiet room, at one
   comfortable level, without changing volume between clips. They note the
   monitoring used and the level if known.
4. Listen once through all clips in the listed order, then repeat clips as
   needed. Rate each clip independently. A short break is fine; return only
   after all clips are rated.
5. Return the completed `review_form.csv` (preferred) or transcribe the
   Markdown form into that CSV template. Every score is a whole number from
   0 to 100. Keep clip IDs exact. A form missing a score, a clip, a required
   question or the reviewer code is invalid and is not scored. Required
   questions are: `single_best_clip_paid_cue` (a clip ID or `NONE`),
   `library_preference` (`No`, `Maybe` or `Yes`),
   `one_change_to_raise_score`, `monitoring` and `listening_level`.
   `reviewer_role`, `years_experience` and `time_spent_minutes` are optional.
6. Keep each listener blind to the answer key until all forms are returned.
   Do not edit a returned form after seeing the key. If a listener must
   correct a transcription error, record the change and the reason.

## 4. Rating instrument

Each clip is rated on five 0-100 scales with equal weight:

| Column | Scale | Definition |
|---|---|---|
| `overall_impression_0to100` | Overall impression | Overall quality as a finished sound, separate from the other scales. |
| `cinematic_effectiveness_0to100` | Cinematic effectiveness | How strongly it works for picture: mood, tension, motion or weight. |
| `sound_design_quality_0to100` | Sound design quality | Richness, originality, detail and freedom from obvious artificiality. |
| `mix_balance_space_0to100` | Mix balance and space | Tonal balance, stereo image, depth, reverb and absence of harshness or mud. |
| `usable_professionally_0to100` | Usable in a paid cue | Readiness to use in professional work with little or no repair. |

Shared anchors printed in the reviewer form:

- 0-19: unusable or badly flawed
- 20-39: weak; major problems
- 40-59: usable only after significant work
- 60-79: good; usable with minor reservations
- 80-100: excellent; ready for high-end work

The **composite score** is the unweighted mean of the five dimension scores.
Listeners also write strongest element, weakest element or most artificial
moment, and other comments for each clip. They choose the single clip they
would reach for first in a paid cue (or `NONE`), answer whether they would
choose this pack over their current sample library (No / Maybe / Yes), and
give the one change that would raise their rating most. Role, experience,
monitoring, level and time spent are recorded; only monitoring and level are
requested as context, and the remaining background fields are optional.

There are no reference anchors or hidden MUSHRA reference excerpts. This is a
MUSHRA-style absolute-category rating instrument with a shared rubric, not a
standard MUSHRA test, because no external "excellent" reference sound is
defined for these original cinematic textures.

## 5. Scoring and analysis

Run the scorer after collecting forms:

```bash
python3 tools/score_listening_pack.py \
    --key artifacts/prototype/listening_cinematic/answer_key.json \
    --forms path/to/returned_csvs \
    --out artifacts/prototype/listening_cinematic/scores.json
```

`--forms` accepts one or more CSV files or folders of CSV files. An untouched
template is skipped with a warning. A partially filled, out-of-range,
non-integer, unknown-clip, duplicate-code or duplicate-content form stops the
run with an error; no score is imputed and no form is silently dropped.

The scorer applies the following rules:

1. **Reviewer-within-preset average first.** A reviewer's original clip and
   its hidden repeat are averaged per dimension before averaging across
   reviewers. A repeated clip therefore does not get double weight, and a
   reviewer who gave inconsistent repeat ratings contributes their average
   once.
2. **Descriptive statistics.** For each preset, dimension and composite:
   number of reviewers, mean, sample standard deviation, 95% t confidence
   interval (undefined for one reviewer), median, minimum and maximum.
   Presets are ranked descending per dimension and on the composite, with
   tied means sharing the better competition rank (1, 1, 3, ...).
3. **Clip-level table.** Means for every anonymous clip, including repeats,
   are reported separately so repeat behaviour stays visible.
4. **Hidden-repeat consistency.** For every repeat pair and reviewer, signed
   and absolute dimension differences and composite difference are computed.
   Pre-declared thresholds on the composite mean absolute difference across
   repeat pairs and reviewers:
   - `good`: <= 8 points
   - `weak`: > 8 and <= 15 points
   - `poor`: > 15 points
   - any single repeat-pair composite absolute difference > 20 points is
     listed as `inconsistentRatings`.
5. **Inter-rater reliability.** ICC(2,1), two-way random effects, absolute
   agreement, single rater, is computed on the preset x reviewer composite
   matrix when at least two reviewers are present: < 0.5 poor, 0.5-< 0.75
   moderate, 0.75-< 0.9 good, >= 0.9 excellent. Mean pairwise Spearman rank
   correlation across reviewers' composite profiles is reported alongside.
   Both are unstable with few reviewers and five targets.
6. **Forced choice and library preference.** Tallies by clip ID and by true
   preset, plus `NONE`/blank counts, and No / Maybe / Yes library preference
   counts.

## 6. Pre-declared decision flags

The scorer reports evidence level and flags without choosing a narrative:

- **Evidence level:** `none` (no forms), `pilot` (< 5 reviewers),
  `minimum_panel` (5-7), `strong_panel` (>= 8).
- **Preset flags:** composite mean < 50 `composite_below_50_not_ready`;
  50-< 60 `composite_below_60_needs_work`; 60-< 75
  `composite_acceptable`; >= 75 `composite_strong`. A usability mean below
  60 adds `professional_usability_below_60`. Any dimension mean below 50 adds
  `dimension_below_50:<columns>`.
- **`releaseClaimPossible` is true only when all of these hold:** at least 5
  independent reviewers; every preset composite mean is at least 60; every
  preset usability mean is at least 60; hidden-repeat composite mean
  absolute difference was actually measured and is at most 15; and, with two
  or more reviewers, ICC(2,1) is at least 0.5. A key with no hidden repeats
  always adds a blocker, and the pack builder now rejects `--duplicates 0`
  (valid range 1-5) so every delivered pack contains repeat evidence. Other
  blockers are listed in `criteria.releaseClaimBlockers`.
- **`topPresetsByComposite`** lists every preset tied for the highest
  composite mean.

Passing these flags is a minimum bar for saying a panel did not reject the
presets. It is not proof of excellence. A release claim must also quote the
reviewer count, evidence level, confidence intervals, repeat agreement and
qualitative comments. For a pilot (fewer than five reviewers), report the
results only as formative feedback.

## 7. Current honest status and limits

- **No real listeners have taken part.** The pack and scoring pipeline are
  verified by automated tests (`tests/test_listening_pack.py`) using
  synthetic forms; these tests validate arithmetic, error handling and
  consistency logic only. They say nothing about how the sounds are perceived.
- **Objective evidence is separate.** The current cinematic audit passes
  15/15 gates on 90 probe clips. Measurable limits remain, including
  Monolith Fall's integrated loudness sitting 1.07 LU below the median of the
  five performance clips (inside the 1.5 LU match limit but not exact), and
  the dark spectral balance of the two beds. See
  `artifacts/prototype/cinematic_audit.json`, `docs/prototype-report.md` and
  `docs/work-log.md`.
- **The pack is small and fixed.** Seven clips, 91 seconds total, with two
  hidden repeats required by the builder (1-5 allowed); order and repeat
  selection come from one seed. Order
  effects, fatigue and clip length are not counterbalanced beyond the seeded
  shuffle and hidden repeats. A listener who remembers a repeat can still
  rate it differently for reasons unrelated to consistency.
- **No formal reference or anchors.** The 0-100 scales rely on a shared
  written rubric. Different listeners may anchor the scale differently; ICC
  and CIs reflect that spread, and the absolute numbers are not comparable to
  calibrated MUSHRA scores.
- **Loudness is matched, not identical.** The delivered performance clips
  span 1.07 LU around the median, and true peaks differ. Listeners are told
  not to change volume. Residual level differences can bias loudness or
  impact judgments in either direction.
- **Sample-library comparison is not controlled.** Listeners answer the
  library preference question from memory of their own tools, not against
  matched excerpts. Treat it as a subjective signal only.
- **Monitoring is uncontrolled.** Headphones, monitors, rooms and levels are
  self-reported and vary. No binaural rendering, room correction or SPL
  calibration is provided.
- **Selection and access bias.** Recruited listeners are not a random sample;
  composers who accept the invitation may differ from the wider pool. Blind
  IDs reduce brand/preset bias but cannot remove it if a listener recognizes
  a texture.
- **Scope.** Each clip demonstrates a preset with a short fixed phrase.
  Ratings describe these performances and this master chain setting, not
  every possible note, register, macro position or mix context.

## 8. Reproducible commands

```bash
./build/film_cinematic_probe \
    --outdir artifacts/prototype/cinematic \
    --meta artifacts/prototype/cinematic_probe.json
python3 tools/audit_cinematic.py \
    --meta artifacts/prototype/cinematic_probe.json \
    --out artifacts/prototype/cinematic_audit.json
python3 tools/build_listening_pack.py
python3 tools/build_listening_pack.py --check
python3 -m unittest tests/test_listening_pack.py -v
```
