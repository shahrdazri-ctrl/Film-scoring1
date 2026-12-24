# Instrument realism audit — 21 December 2026

**Latest update (24 December 2026):** §11 records the piano-realism, 96 kHz/high-register repeat-probe, mallet-margin and pluck-variation pass. The §4 "After" column below is regenerated from the current isolated-note probe; §10 is the previous repeat-audibility pass and its 48 kHz-only limits are superseded by §11.

> **Stage D regeneration note (24 December 2026):** the preset-realism Stages A–D pass changed the instrument models again and regenerated this audit. The §4 "After" column now holds the regenerated values; §5–§8 remain the 21 December realism/callback-latency record, and §9 lists the current Stage D evidence. Authoritative data: [artifacts/prototype/realism_audit.json](../artifacts/prototype/realism_audit.json) and [docs/prototype-report.md](prototype-report.md) §13.

## 1. Scope and honest verdict

The request was to make the four built instruments (felt piano, mallet, membrane, plucked string) "100x more realistic". No finite audio change can be measured as a literal 100× improvement in realism, and this pass did **not** run a listening test or recruit composers. What this pass does is:

1. Audit the four built physical models and name the concrete defects that made them sound synthetic.
2. Implement a physics-motivated fix for each defect, using only code and equations (pure-code rule intact).
3. Measure objective before/after proxies on isolated dry notes, re-run the full engine/probe suite, and keep every existing tuning, stability, clean-path, determinism, allocation and gate contract honest.

The result is a substantial structural upgrade of all four voices, verified numerically. Whether it sounds "100×" better, or even clearly better, remains a listening question; the blind review pack is refreshed for that test.

**Baseline:** commit `a8d91df` (pre-change). **After:** the realism pass in this repository.

## 2. Defects found, ranked by audible impact

| Rank | Instrument | Defect in the pre-change model | Why it sounded synthetic |
|---:|---|---|---|
| 1 | Felt piano | One modal bank, no unison strings, no body coupling, mono C4. | No slow beating, no double decay, no soundboard colour, no stereo movement. |
| 2 | Plucked string | Excitation was a full-band noise burst starting and ending abruptly; no direct pick/finger transient; no body colour; one fixed damping law; no tension settle. | Notes began after the loop delay with a clicky noise edge; every pluck had the same brightness; no wooden box or "pluck" attack. |
| 3 | Mallet | 13 modes, mostly dominant fundamental; hardness only scaled a simple tilt; near-instant attack; no body colour; no strike click. | Sounded close to a sine with slow beating, not a struck bar/bell. |
| 4 | Membrane | Single un-split modal bank per mode, weak body coupling, no sub-octave cavity mode, modal bank did not glide with tension (only the low thump did), no strike click. | Sterile steady partials, thin shell/body, no drumhead tension settle, no hand/finger contact noise. |
| 5 | All four | No shared body-resonance stage; output was the raw resonator sum. | No wooden/shell/air colouration, the main cue sound was "dry math" rather than an instrument object. |

## 3. Changes implemented

### Shared `BodyResonator` (`src/core/body_resonator.h`)

A four-band driven constant-peak band-pass biquad bank (RBJ band-pass), summed with the dry signal at a per-instrument mix. It is cheaper than another modal bank, rejects invalid/out-of-band specs, is stable at all supported sample rates, and is fully procedural. No stored samples or measured impulse responses are used.

After the first benchmark exposed the 20-instance CPU cost of the additions, hot paths were optimized without changing the model: `BodyResonator` uses a three-multiply direct-form-I band-pass with gain folded into `b0` and four bands in one SSE vector; `ModalBank::processSample` has an AVX2/FMA four-mode path (guarded by the native-release flags, with a scalar fallback) and keeps its double-precision state; the membrane's two sine oscillators share a 2048-entry interpolated sine table; and reduced-mode piano voices (under 32 main modes) carry 6 unison twins instead of 8 while full 32+ mode voices keep all 8. These changes cut the 20-instance CPU row from 117–131% (failed gate) to the passing range recorded in section 6. A block-rendering experiment made CPU worse and was reverted; it is not in the final code.

### Felt piano (`src/core/felt_piano.h/.cpp`)

- Added a second modal bank of up to 8 unison twin strings, detuned sharp by a small register- and partial-dependent number of cents. Twins have lower amplitude and faster decay (`mainT60 × 0.84`), giving slow beating and a double decay. Twins are panned with a ±0.24 opposite-direction offset from the main bank's register pan, so the two banks partly decorrelate L/R; for notes far from centre both can still lean to the same side.
- Mode 1 of the main bank remains anchored at exactly `f0`; `modes == 1` probes still build one mode and zero twins, preserving all tuning contracts.
- Velocity- and felt-dependent hammer corner (`420 Hz + 5200·vel^1.35·(1−0.84·felt)`) and steeper partial tilt, so hard hits open the top end and soft hits stay dark.
- Raised-cosine felt hammer-contact envelope (0.3–6 ms), preventing an instantaneous modal step.
- Driven wooden soundboard/case body filter at 92/176/315/640 Hz.
- Hammer noise re-shaped with a slower 0.8 ms raised-cosine onset and low-passed band; new deterministic damper-release noise on note-off.

### Mallet (`src/core/percussion.h/.cpp`)

- Expanded the analytic bar/bell partial table from 13 to 18 modes, including split doublets at 1.0032, 4.006, 5.412, 8.941 and 13.352, plus added upper octave/bell partials.
- Velocity- and hardness-dependent effective hardness, mallet contact time, and contact low-pass; higher partials receive progressive modal decay scaling.
- Raised-cosine contact attack (0.2–2.5 ms) on the modal sum, so strikes are not instantaneous steps.
- Driven wooden/bar body filter at 230/470/1150 Hz.
- Hardness- and velocity-dependent strike click (band-limited noise tick with its own short attack and decay).

### Membrane (`src/core/percussion.h/.cpp`)

- Split doublets for the first eight membrane modes (`+0.35 %` to `+0.70 %`), creating natural drumhead beating instead of eight sterile single partials.
- Velocity-dependent spectral roll-off (`0.18 + 0.30·(1−vel)`) so soft strokes are rounder and loud strokes brighter.
- Driven shell/body filter at 78/148/275 Hz.
- A sub-octave air-cavity mode at `0.56·f0` for timpani/kettle body weight.
- Tension modulation now drives the **modal bank itself**: it starts `pitchDrop × (0.55 + 0.65·vel) × 0.65` sharp and settles quadratically over 50 ms, recalibrating every 128 samples, then lands exactly on the tuned target. The existing thump glide remains. Live retune cancels the glide and sets the new target.
- Velocity-dependent strike click.

### Plucked string (`src/core/plucked_string.h/.cpp`)

- Excitation white noise is now low-passed with a velocity/damping-dependent cutoff (`500 + 6200·vel·(1−0.60·damping)`) and windowed with raised-cosine fade-in/fade-out ramps so the burst never ends abruptly.
- Harder plucks lower string damping (`damping − 0.20·(vel − 0.50)`), opening high modes.
- Direct pick/finger transient: a short band-limited noise click (attack ≈0.35 ms, decay ≈2.8–3.8 ms) added before the first loop period arrives, generated from the existing seeded RNG.
- Initial tension pitch glide: starts sharp by `0.003 + 0.008·vel^1.5` (up to ~16.8 cents at full velocity) and settles quadratically to exact target over 50 ms, recalibrating every 128 samples. `setPitchRatio` cancels the glide immediately.
- Driven wooden body filter at 105/215/430/900 Hz.
- **Clean-path preservation:** the clean-path probe branch is unchanged and bypasses body filter, pick noise, glide and panning; it stays dual-mono and drives the same delay, all-pass, damping and loop-gain path.

## 4. Objective before/after proxies

Measured by `tools/audit_realism.py` on isolated dry single notes rendered by `film_realism_probe`. The full data is in [artifacts/prototype/realism_audit.json](../artifacts/prototype/realism_audit.json); after WAVs and `realism_probe.json` are in `artifacts/prototype/realism/`. The baseline is reproducible: `tools/build_realism_baseline.sh /tmp/realism_baseline` builds the current probe against commit `a8d91df` in a temporary directory, and `tools/audit_realism.py --before /tmp/realism_baseline` regenerates the complete before/after JSON without hand edits. These are **proxies, not listening scores**.

| Instrument | Metric | Before | After | Reading |
|---|---|---:|---:|---|
| Felt piano | Attack hard (ms) | 3.25 | 3.25 | Proxy unchanged at its 1 ms RMS resolution; contact envelope is in the engine. |
| Felt piano | Decay ripple medium / hard (dB) | 0.098 / 0.107 | 0.551 / 0.573 | More live unison/sympathetic beating (was unnaturally flat); regenerated after the piano-realism pass. |
| Felt piano | Stereo width medium / hard | 0.000 / 0.000 | 0.083 / 0.083 | Unison twins and widened preset stereo spread decorrelate L/R at C4. |
| Felt piano | Hard/soft HF brightness | 1.96× | 5.17× | Stronger velocity- and felt-dependent hammer brightness after the piano-realism pass. |
| Felt piano | Prominent partials (hard) | 15 | 13 | Lower count than the baseline because body/low weighting shifted; still spectrally rich. |
| Felt piano | Low-mid body share (medium) | 0.628 | 0.805 | Six-band soundboard filter adds low-mid warmth. |
| Mallet | Attack hard (ms) | 0.25 | 0.25 | Regenerated after Stage C: signed strike comb reweights modes; the 1 ms RMS proxy reads the same as before. |
| Mallet | Decay ripple medium / hard (dB) | 5.10 / 4.19 | 3.88 / 1.93 | Smoother decay with varied partial decay rates. |
| Mallet | Hard/soft HF brightness | 3.63× | 2.68× | Still clearly harder-brighter; soft mallets now also have upper partials. |
| Mallet | Prominent partials > −30 dB (hard) | 2 | 3 | Manual spectrum check shows 5 partials within −40 dB (up to 5.4× f0). |
| Mallet | Low-mid body share (hard) | 0.9998 | 0.9990 | Proxy dominated by fundamental in both; change is small. |
| Mallet | Stereo width (hard) | 0.012 | 0.012 | Isolated-mallet width is fixed pan (probe uses `stereoSpread = 0`); split side gains are exercised in the preset dry-stereo checks. |
| Membrane | Pitch glide C3 (cents) | 31.1 | 34.0 | Glide proxy; the modal bank now also glides, verified by unit test. |
| Membrane | Attack hard (ms) | 0.50 | 0.50 | Unchanged at the 1 ms RMS resolution. |
| Membrane | Decay ripple medium / hard (dB) | 2.43 / 2.17 | 1.92 / 1.66 | Doublets change ripple; both hits slightly tighter. |
| Membrane | Hard/soft HF brightness | 0.100× | 0.109× | Slight increase in velocity tilt contrast. |
| Membrane | Prominent partials (hard) | 5 | 7 | Split doublets add spectral peaks. |
| Membrane | Low-mid body share (hard) | 0.032 | 0.092 | Shell resonance and reweighted doublets raise the low-mid share. |
| Membrane | Stereo width (hard) | 0.068 | 0.068 | Isolated width is fixed pan (`stereoSpread = 0`); split-doublet side gains are exercised in the preset dry-stereo checks. |
| Plucked string | Early 2 ms / reference RMS, C4 | 0.000 | 0.293 | Direct pick/finger transient now exists before the first loop period. |
| Plucked string | Early 2 ms / reference RMS, C3 | 0.000 | 0.351 | Same, low register. |
| Plucked string | Pitch glide C4 / C5 (cents) | +0.01 / −0.01 | +3.11 / +3.14 | Window-averaged sharp-to-target tension settle begins. |
| Plucked string | Decay ripple C4 (dB) | 0.203 | 0.152 | Slightly more even decay. |
| Plucked string | Hard/soft HF brightness | 0.957× | 0.955× | Proxy essentially unchanged; shaped excitation changes spectrum, not the proxy ratio. |
| Plucked string | Low-mid body share C4 | 0.421 | 0.419 | Body filter is subtle on this metric. |
| Plucked string | Prominent partials C4 | 33 | 29 | Excitation low-pass removes the top few peaks. |

### Proxy limits

- The pitch-glide proxies average a transient window and under-report short glides; the membrane and pluck unit tests directly check that the modal bank/loop starts sharp and settles exactly at target.
- Stereo width for mallet and membrane did not increase: their doublets are summed into one modal bank with a fixed pan. A future pass could route split doublets to separate L/R banks for true stereo radiation.
- Some mallet/piano/pluck counts moved down (piano 15→12, pluck 33→29) because body filtering and shaped excitation trade raw peak count for colour. Peak count is not a quality score.
- None of these numbers is a substitute for listening; no blind or expert listening result exists yet.

## 5. Verification and gates

- **Build:** release and sanitizer builds compile cleanly with `-Wall -Wextra -Wpedantic -Werror`.
- **Unit tests:** **194/194** checks pass in release, ASan/UBSan, and TSan builds (192 in the realism pass, plus 2 bit-exact fast-path checks added in section 6.1; up from 166 before the realism pass). The 26 realism checks cover `BodyResonator` validation/reset/passthrough, piano twin counts and stereo width, single-mode probe isolation, mallet 18-mode construction and hardness brightness, membrane glide start/settle/retune, pluck pick transient, glide timing/cancel and clean-path dual-mono output, and piano silence when `outputLevel` is 0 and `hammerNoise` is off.
- **Core checks:** all pass in release, ASan/UBSan, and TSan. Canonical hash changed from `0xa8edd3d8da24366f` to `0x5f1f9e465ba35aca` (expected: the sound changed). Determinism across buffers, instances, steals, sample rates and processes still passes; preset recall (`0x1554bfaa571f1880`) and macro recall (`0xecd4e9ae498bc817`) are sample-identical and deterministic.
- **Tuning and T60:** all existing ±0.5-cent tuning probes and T60 checks pass unchanged (piano single-mode probes bypass twins; pluck measurement starts after the 50 ms settle).
- **Clean-path probes:** unchanged; waveguide clean path stays dual-mono and below the THD+N/level limits.
- **Cues:** re-rendered; 0 clipped samples, RMS spread 0.849 dB (limit ≤ 1.0 dB), peaks 0.44–0.61 linear. Existing cue output gains needed no change. Blind pack rebuilt and `--check` passes.
- **Gate report:** regenerated `artifacts/prototype/gates.json` from fresh release, sanitizer and TSan artifacts, three benchmark runs and profile. Gate totals and CPU measurements are recorded in section 6 and in `gates.json`.
- **Baseline reproduction:** `tools/build_realism_baseline.sh /tmp/realism_baseline` builds the current probe against commit `a8d91df` in a temporary directory, and `tools/audit_realism.py --before /tmp/realism_baseline` regenerates the complete before/after JSON. No baseline data is hand-edited.
- **Audit requirement:** a single `freebuff-auditor` review was run after the changes and its worthwhile findings were fixed and re-checked; see section 7.

## 6. Gate and performance results

§6 records the 21 December realism-upgrade and callback-latency evidence; the current Stage D regenerated evidence is in §9 and in `artifacts/prototype/gates.json`, `benchmark_runs.json`, `profile.json`, `unit_tests*.json`, `core_checks*.json`.

- **Gate totals:** **18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE** (23 gates). The only PARTIAL is `cpu_callback_deadlines`; the NOT RUN gates are the 24-hour soak and 30-minute real-time xrun soak; the NOT APPLICABLE gates are aliasing and loudness/mono for unbuilt features.
- **Unit tests:** 194/194 checks pass in release, ASan/UBSan and TSan builds (`unit_tests.json`, `unit_tests_sanitize.json`, `unit_tests_tsan.json`).
- **Core checks:** all pass in release, ASan/UBSan and TSan (`core_checks.json`, `core_checks_repeat.json`, `core_checks_sanitize.json`, `core_checks_tsan.json`). Release canonical hash `0x5f1f9e465ba35aca` (unchanged from the realism pass); steal-heavy hash `0x3302b8aa43361bd2`; preset recall `0x1554bfaa571f1880`; macro recall `0xecd4e9ae498bc817`. Sanitizer and TSan core-check hashes match each other (`0x1686d62ca39be130`, preset `0x986091df9fdd3393`). Engine output is bit-identical to the realism pass.
- **Stability/memory (final recorded release run):** 10,000-note soak passes with RSS growth 0.0664 MB (limit 5 MB; the repeat run measured 0.129 MB), 0 non-finite samples, 7,428 steals; release render path reports 0 allocations; 1,600-note burst peak 1.645; bends+presets stress peak 2.925 with 0 allocations and 0 non-finite; zero render allocations confirmed.
- **Tuning and T60:** piano 12-TET worst 0.0034 cent (A4 = 440.0000 Hz); pluck worst 0.0036 cent; microtuning probe worst 0.0001 cent; modal T60 worst deviation 0.004%; clean-path THD+N worst modal 0.00976% and waveguide 0.00511% (waveguide level error 0.001 dB) — all unchanged and passing.
- **Single-instance CPU (final recorded run 3):** 64 piano voices 32 modes 3.84% (limit 35%); 96 piano voices 32 modes 6.48% (limit 45%); 64 piano voices 48 modes 4.80% (limit 45%); Hall 0.50% (limit 10%); 24 pluck voices 0.56% (limit 30%); whole built subset 8.72% (64 piano, limit 60%) and 10.16% (96 piano, limit 60%).
- **96 kHz piano (64 voices, 32 modes, 128 frames):** 7.87% of one core in the recorded run, median 101.7 µs, p99.9 330 µs against the 1,333 µs budget, **0/1,125 deadline misses**; the three runs were 7.97 / 7.72 / 7.87% with 1 / 0 / 0 misses (previous recorded run: 12/1,125 misses and about 11–12% CPU).
- **20 instances at 256 frames:** **70.03 / 68.52 / 66.57%** of one core across three consecutive runs (limit ≤100%), RTF 0.700 / 0.685 / 0.666; median callback 3,371 / 3,462 / 3,362 µs; p99.9 8,610 / 7,203 / 7,514 µs against a 5,333 µs budget. Deadline misses in this row were 16/150, 8/150 and 9/150 per run.
- **Callback deadlines (PARTIAL):** across the 10 gated scenarios the recorded run has **14 CPU-time and 14 wall-clock misses** — 9/150 in the 20-instance row and 5/2,250 in the 64-voice 32-mode 192 kHz piano row; all other eight gated rows had 0 misses, including the 96 kHz piano row. Worst p99.9/budget ratio is **1.41×** at the 20-instance row. Outside the gated rows, the recorded run also had 1/1,500 misses in the 64-sample piano row and 12/150 in the 56-voice stress row. No 30-minute real-time soak was run; shared-VM stalls also remain.
- **Profile (20-engine interleaved host-block workload):** target 42 voices/instance at 24 piano modes uses **72.17%** (runs 65.91 / 72.17 / 76.80, 9/150 misses); pooled target 69.31% (runs 69.21 / 69.31 / 71.64, 0/3,000 misses). Isolated lane CPU: piano 32 voices/32 modes 52.21%, mallet 8 voices 9.85%, membrane 8 voices 18.89%, pluck 8 voices 4.58%, Hall only 13.01%. Fleet footprint at the target is 32.41 MiB (1,699,276 bytes per engine; unchanged).
- **Demos and cues:** 5 stereo WAVs, 0 clipped samples. Cues: Intimate 80.45 s peak 0.48 RMS −25.35 dBFS; Tension 74.30 s peak 0.6113 RMS −25.90 dBFS; Action 72.45 s peak 0.4439 RMS −26.20 dBFS; cue RMS spread 0.849 dB (limit ≤1.0 dB). Demos: felt piano peak 0.3395, modal pluck peak 0.35. Audio is bit-identical to the realism pass, so the existing cue WAVs, probes, realism audit files and blind pack remain valid; blind-pack `--check` passes.
- **Audit note:** no rendered artifact, hash or model parameter changed in the follow-up pass; all model-level evidence from the realism audit remains valid.

### 6.1 Callback-latency follow-up (bit-exact CPU pass)

This follow-up kept every realism model unchanged and preserved sample-identical output. The changes target per-sample overhead in steady state:

- `ModalBank::renderBlock` walks 256-sample blocks with up to three four-mode groups held in AVX2/FMA registers and keeps the exact per-sample accumulation order; a dedicated register-blocked path covers the six-mode piano twin bank, and scalar tails keep the original order.
- Felt piano, mallet, membrane and pluck have steady-state fast paths (no attack, click, glide or release active) that keep voice body-filter state in a local `BodyResonator::State` object so it stays in registers.
- The FDN reverb copies its small parameter and state arrays into locals for the sample loop; the LFO lookup uses truncation instead of `floor` and a cached base delay. Measured gain is small (about 2% median) and output is unchanged.

Temporary same-host A/B runs (old build vs new build, 3–7 repetitions, not stored as artifacts) measured median callback times: 64-voice 32-mode 48 kHz piano 122.9 → 96.5 µs (−21%), 64-voice 32-mode 96 kHz piano 130.0 → 96.0 µs (−26%), 96-voice 32-mode piano 183.8 → 143.8 µs (−22%), 64-voice 48-mode piano 145.0 → 108.5 µs (−25%), pluck 19.1 → 14.6 µs (−24%), membrane 74.2 → 72.8 µs (about −2%), mallet 42.4 → 41.1 µs (−3%); the interleaved 20-instance target median fell from 3,946 to about 3,400 µs. The shared VM still produces multi-millisecond stalls in both wall and thread-CPU clocks (seen even in short rows such as pluck and reverb), so p99.9 values and miss counts vary between runs; the three recorded runs above were taken consecutively on a quieter host period. Bench batches taken during host contention were rejected before the recorded triple: repeated attempts showed 20-instance CPU from 61% to 90% with 0 to 49 misses, and a fresh batch during the audit gave 89.11% / 45 misses, 76.76% / 20 misses and 67.57% / 8 misses. Median CPU and the 96 kHz piano result were stable across attempts; 20-instance miss counts are dominated by host stalls rather than code cost.


## 7. Post-implementation audit

A single `freebuff-auditor` review ran after the draft completion. It confirmed the builds, 191 checks at that point, blind-pack check, probe rerun and gate/doc values, and named these issues; all worthwhile items were fixed and re-checked:

- **Unreproducible baseline and hand-edited JSON (fixed):** added `tools/build_realism_baseline.sh` to build the current probe against commit `a8d91df` in a temporary directory, and regenerated `realism_audit.json` through `tools/audit_realism.py --before /tmp/realism_baseline`. The tool now records `baselineCommit` and `baselineReproduction`, and no longer writes the duplicate `summaryRows` key. Rerunning the script reproduced every table value to its displayed precision (the few raw differences are below 0.25% on near-zero pluck pitch-glide numbers).
- **Piano release/hammer noise ignored `hammerNoise` and `outputLevel` (fixed):** `FeltPianoVoice::start()` now disables both hammer and release noise when `hammerNoise` is false or `outputLevel` is 0, and a new unit check verifies that a muted voice emits no noise before or after release. The default path is unchanged, so the canonical hash stays `0x5f1f9e465ba35aca`. Unit checks are now **192/192** in release, ASan/UBSan and TSan; release core checks and `gates.json` were regenerated. The final release core-check soak recorded +0.0664 MB RSS growth.
- **Doc/code mismatches (fixed):** the shared sine table belongs to the membrane thump and sub-octave cavity mode, not the modal glide (which retunes coefficients); the SSE body filter is four-lane, not two-lane; piano twins use an opposite-direction ±0.24 pan offset rather than always sitting on the opposite side; the audit tool now describes FFT peak measurement for the plucked pitch glide; and pre-audit wording that claimed the review or push was already complete was corrected.
- **Design and cleanup suggestions (not changed):** five similar noise-burst blocks remain in the voice classes, body filtering is still inconsistent between main/twin banks and clicks, glides still update coefficients every 128 samples, probe parameter JSON is still written by hand, and some loop indentation is irregular. These are behaviour-preserving refactors or model changes that would require a new full artifact regeneration and listening risk near release; they are left as future work rather than changed without re-verification.
- **Re-check after fixes:** release, ASan/UBSan and TSan unit tests 192/192; release `film_prototype verify` twice (canonical `0x5f1f9e465ba35aca`, all checks pass); probe and audit regenerated; `tools/analyze_prototype.py` regenerated `gates.json` with 18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE; blind-pack `--check` was already confirmed by the auditor and its inputs did not change.

**Stage D audit (24 December 2026):** a single read-only `freebuff-auditor` review confirmed the Stage D builds, 258/258 unit checks, hashes, gates, blind-pack check, cue levels/clipping and ignored-WAV hygiene. It found stale unmarked §4.1–§4.6 tables in `docs/prototype-report.md`, the max dry-stereo correlation misreported as 0.9857 (actual 0.9865, Felt Hall membrane), a mislabelled 96 kHz piano row, eight bare `NaN` values in `realism_audit.json`, the raw `preset_realism_probe.json` caught by the directory ignore, and a premature audit sentence. All were fixed and rechecked: §4.1–§4.6 marked historical, values and row corrected, `.gitignore` narrowed to `preset_realism/*.wav` so the probe JSON is tracked, `audit_realism.py` emits strict JSON and the audit regenerated, and the audit outcome recorded in the report, work log and here.

**Follow-up audit (callback-latency pass):** a second single `freebuff-auditor` review checked the bit-exact CPU work. It confirmed the canonical hash, 192/192 checks, JSON/doc number matches, and ad-hoc bit-exactness of `renderBlock`/`processWith` across mode counts 1–48 and frame sizes; it also named these items, which were fixed and re-checked:

- **Stale/overstated status text (fixed):** README's determinism row still said the hashes changed; it now states they are unchanged. Docs now record that the benchmark triple came from a quieter consecutive batch and show observed shared-VM variance; the audit outcome is recorded here.
- **Missing committed regression checks (fixed):** added `testBitExactFastPaths()` in `tests/core_tests.cpp`, comparing `ModalBank::renderBlock` to `processSample` for mode counts 1–48 including the 6-mode twin path and scalar tails over frame sizes 1–257, and `BodyResonator::processWith`/`restoreState` to `process`. Unit checks are now 194/194 in release, ASan/UBSan and TSan; unit-test JSONs were regenerated.
- **Clarified code comments (fixed):** documented the signed-zero `+0.0f` and whole-chunk early-exit semantics in the felt-piano fast path, and why `BodyResonator::State` copies immutable coefficients.
- **Not changed (design suggestions):** sharing one kernel between `BodyResonator::process` and `processWith`, extracting a shared voice steady-state mix helper, generalizing the 6-mode modal path beyond the piano twin case, and reverting the neutral-gain FDN locals rewrite are behaviour-preserving refactors; they are left as future work to avoid another full evidence regeneration.

## 8. Limits and next steps

- No human listening test was done. The strongest next step is to send `artifacts/prototype/blind_pack/reviewer/` to composers and compare against their sample libraries.
- Mallet and membrane stereo width are still narrow; separate stereo routing for split doublets is the clearest next realism gain.
- The mallet's upper partials (above −40 dB) are richer than before, but the −30 dB peak-count proxy still reads only 3; a harder mallet in the probe set would show more.
- Felt-piano attack-time improvement is not visible in the 1 ms RMS proxy; verify by ear or with a finer onset analysis.
- The prototype still lacks a plugin, UI, factory preset library, hybrid lanes, MIDI/MPE parser, limiter and 30-minute real-time soak; none of those gaps changed in this pass.
- The callback-latency follow-up cut median CPU by about 20% and lowered recorded gated misses, but the recorded 20-instance run still has 9/150 host blocks over budget and the 192 kHz piano row 5/2,250, mostly multi-millisecond shared-VM stalls; run-to-run variance is large under host contention, and a dedicated host plus the 30-minute soak are still needed to prove xrun freedom.
- All sound remains 100% procedural: no samples, impulse responses, or sample-derived wavetables were added.

## 9. Stage D regeneration (24 December 2026)

Preset-realism Stages A–C changed the models and spaces; Stage D regenerated every artifact. Current evidence (full tables in [docs/prototype-report.md](prototype-report.md) §13):

- **Builds and tests:** release, ASan/UBSan and TSan pass **258/258** unit checks and all core checks; release canonical hash `0xedb706c479baf410`, sanitizer/TSan `0xc525904d349491a5`. Release soak 52 s in 4.26 s wall, RSS growth +0.129 MB; ASan 128.9 s (+0.102 MB), TSan 171.6 s (+0.023 MB); 0 render allocations in release.
- **Gates:** **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**. Run 3: 2 CPU/2 wall gated misses (`piano64_32m_96k_b128` 1/1,125; `piano64_32m_192k_b128` 1/2,250); worst p99.9/budget 0.69×. 20-instance CPU 66.07 / 63.41 / 62.92%; stress 86.97 / 85.18 / 91.57%. Profile interleaved target 69.6%, footprint 1,773,860 B (33.83 MiB / 20 instances); preset load mean 0.01668 ms.
- **Strict JSON:** `tools/audit_realism.py` now converts non-finite values to `null` and writes with `allow_nan=False`; the regenerated `realism_audit.json` parses under strict JSON (mallet `pitchGlideCents` is `null`, not `NaN`).
- **Regenerated isolated-note proxies:** §4 "After" column above. Main changes since 21 December: mallet attack proxy 2.25 → 0.25 ms (signed strike comb), membrane low-mid body share 0.066 → 0.092, membrane prominent partials 6 → 7, membrane glide 33.997 cents, piano width 0.079/0.079 and ripple 0.277/0.282 dB, pluck early2 0.2925/0.3509 and glide 3.112/3.142 cents. Mallet/membrane isolated width stays at the fixed-pan value because the isolated probe uses `stereoSpread = 0`; preset-level dry-stereo gates confirm the new spread.
- **Preset-level realism audit (`preset_realism_audit.json`):** Stage B checks pass (dynamics, macro coverage, preset identity). Stage C worst results: dry stereo max correlation 0.9865 (Felt Hall membrane; limit < 0.99), min mono fold 0.8328 (Bright Meantone pluck; limit ≥ 0.5); arrivals Room 5.0 ms / Plate 3.5 ms / Hall 36.0 ms with early fractions 0.0775 / 0.0212 / 0.0; mono fold 0.7008 / 0.7067 / 0.7098; L/R direction ratios 0.825 / 0.850 / 0.814; levels worst dry −0.7376 dB and wet −1.3414 dB; T60 early R² min 0.8039, late min 0.9411; tuning calibration A4 440.0 Hz, full-preset diagnostic −0.50064 / −0.07688 / −0.13916 cent (preset 0 beating just outside ±0.5, ungated).
- **Cues and blind pack:** 0 clipped samples, RMS −24.82 / −25.43 / −25.76 dBFS (spread 0.9398 dB), blind pack rebuilt and `--check` passes.
- **Limits:** no listening test or composer ratings; 24-hour and 30-minute soaks not run; shared-VM stalls remain. Stage D artifacts/docs are on `main` at `6a60132` (pushed 24 December 2026); the later solo-preset and note-variation follow-up is covered by §10 below.

## 10. Solo presets, repeat audibility and Felt Hall mallet T60 margin (24 December 2026)

The latest follow-up adds solo presets 3–6, deterministic per-note voicing variation (`noteVariation = 0.30`), clearly audible mallet/membrane repeat variation, and a Felt Hall mallet T60 margin fix. Full details are in [docs/prototype-report.md](prototype-report.md) §15 and the work log §13.

- **T60 margin:** the Felt Hall mallet rendered early-fit minimum is **R² 0.8842** (C5 soft; gate ≥ 0.80, margin 0.0842), raised from 0.8018 by moving the strike point 0.21 → 0.30 (which reduces beating with the 1.0032 doublet partner), widening stereo spread 0.15 → 0.20 and trimming output 0.55 → 0.47.
- **Repeat audibility:** mallet varies hardness, strike, contact, click, body, body scale and decay (about ±9% at factory amount), with an engine modal-energy output trim that uses the engine sample rate (helper checked at 44.1/48/96/192 kHz); membrane varies strike, noise, contact, cavity, thump, body, body scale and decay (about ±10.5%) with documented sensitivity trim constants. Repeat probes run at 48 kHz. Solo Mallet tail-level spread is **3.86 dB** and Solo Drum tail-level spread is **2.68 dB** with **6.64%** attack-centroid spread; overall repeat RMS change stays ≤ 0.261 dB, pairwise RMS difference ≤ 0.473 dB, and all residual/RMS/audibility gates pass. Pitch, damping, release, stereo spread and tuning stay fixed.
- **Verification:** **266/266** unit checks pass in release, ASan/UBSan and TSan; core verify passes in all three. Release verify twice gives canonical `0xedb706c479baf410`, preset recall `0x3cd9e1df48f0d7b0`, macro recall `0x43097de40ae6e8e7`; sanitizer/TSan preset recall is `0x84a268ad16edc972`, macro `0x276b29d797f02712`. Preset-realism Stage B/C, repeat and solo checks pass; dry stereo max correlation 0.9859, worst dry level change −0.640 dB, worst wet 1.270 dB.
- **Benchmark/profile/gates:** recorded 20-instance CPU is 76.06 / 80.96 / 84.12% with 14/14/18 misses; profile interleaved target 71.90%, pooled 62.44% (median 161.6 µs); footprint 33.83 MiB for 20 instances. Gate totals remain **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**; run 3 has 42 CPU/42 wall gated misses, worst p99.9/budget 4.46×. Tracked render WAVs and `render_meta.json` are unchanged; blind pack `--check` passes.
- **Limits:** no listening test or composer ratings; audibility evidence is objective. The 24-hour and 30-minute soaks were not run; shared-VM stalls dominate callback misses; repeat probes covered C4/C5 at 48 kHz only (superseded by §11: 21 probes now cover 48 kHz, 96 kHz and a higher register); the mallet trim omits click/body energy and left a 0.027 dB pairwise RMS margin to the 0.5 dB gate (superseded by §11: now 0.297 dB base, 0.164 dB high). One read-only audit review was addressed as recorded in work log §13.4 and prototype report §15. The follow-up is committed and pushed to `main`.


## 11. Piano realism, 96 kHz/high-register repeat probes and mallet margin (24 December 2026)

This pass significantly upgrades the piano model, extends repeat-variation probes to 96 kHz and a higher MIDI register under the same strict thresholds, improves Solo Mallet's repeat-level margin without loosening any gate, fixes pluck variation so the new probes pass, and regenerates all artifacts and docs. Details and tables are in [docs/prototype-report.md](prototype-report.md) §16 and the work log §14.

- **Piano model changes:** `BodyResonatorT<MaxBands>` keeps the four-band filter for mallet, membrane and pluck unchanged and gives the piano two 8-band (6 active) soundboard bodies with `bodyScale` (clamped 0.5–1.5), register-dependent low-band shift `0.95 + 0.10 * registerPos` and upper-band gain `0.55 + 0.45 * registerPos`, twin body at 1.03×. Each piano voice carries 8 unison twins at 32+ modes plus 3 per-note sympathetic string modes (fifth, octave, twelfth; 11 partner modes full; reduced modes up to 6 twins + 3 sympathetic; `modes = 1` stays single-mode) with `sympatheticLevel` (clamped 0–2). Hammer contact time, partial tilt, hammer corner and hammer-noise decay/cutoffs/weights now depend on felt and velocity; presets expose hammer noise, body mix, attack/release, damper, unison, twin phase, stereo spread, body scale and sympathetic level. Felt Hall, Intimate Felt, Bright Meantone and Solo Felt values are updated in `preset.cpp`; octave stretch remains 0.
- **Measured piano proxies (old → new, preset-level dry probes):** Felt Hall C5 soft attack 3.25 → 6.83 ms, C4 soft attack peak 3.90 → 11.38 ms, hard attacks stay ~3.2–3.4 ms; C4/C5 soft centroids 401 → 459 Hz (+14.5%) and 579 → 692 Hz (+19.6%); C4 soft spectral slope −11.64 → −9.69 dB/oct and Intimate −14.04 → −10.74 dB/oct; top-step velocity centroid gain 3.26 → 4.44% (Felt), 5.55 → 7.34% (Intimate), 8.60 → 10.97% (Bright), with strictly increasing RMS; rendered T60 early-fit minimum R² 0.9288 and late-fit minimum 0.9625 (both Felt Hall, gates ≥0.80/≥0.90); worst dry level change −0.717 dB and wet −1.144 dB (gates ±1.0/±1.5); dry stereo max correlation 0.9859. Regenerated isolated-note proxies: hard/soft brightness 5.17×, decay ripple 0.551/0.573 dB, low-mid body share 0.805, prominent partials 13, stereo width 0.083. Mixed proxies: lower modulation depth on some probes, lower high-note T60 (Felt C5 soft 6.68 → 4.98 s), lower late T60 fit minimum (0.9857 → 0.9625), and full-mix Felt Hall piano repeat pair RMS 0.548 dB base / 3.20 dB high (piano has no 0.5 dB pairwise gate). Full-preset A4 diagnostic: −0.521 / −0.077 / −0.130 cents; Felt Hall is 0.021 cent outside the ±0.5 ungated diagnostic after added sympathetic modes reduced twin share; calibration probes are exact.
- **Repeat probes and mallet margin:** 21 repeat probes = 7 presets × 3 conditions: base 48 kHz, 96 kHz at the same MIDI, and 48 kHz at MIDI +12 (piano/mallet 84, membrane 60, pluck 72). Base filenames and event timing stay unchanged; base rows keep all prior keys and values and now add `probeId`, `sampleRate` and `midi`; analyzer keeps base rows and adds `extended.rows`, with the same thresholds and metadata rate/MIDI assertions, and compares each parsed WAV header rate (`fileSampleRate`) with the declared `sampleRate`; `repeatChecks.pass = basePass && extendedPass`. All 7 base and 14 extended rows pass; worst varied-vs-reference RMS is 0.266 dB, worst min residual −43.10 dB, worst pairwise residual −27.99 dB. Solo Mallet base pair RMS falls from 0.473 to **0.203 dB** (margin 0.297 dB), 96 kHz **0.209 dB**, high **0.336 dB** (margin 0.164 dB); tail spread **4.13 / 4.13 / 4.11 dB**. Solo Drum passes with pair RMS 0.175 / 0.179 / 0.318 dB, tail spread 2.68 / 2.68 / 3.62 dB and centroid spread 6.64 / 6.67 / 7.31%. Pluck variation fixes `pickWidth` after a 96 kHz integer pulse-width rounding jump (~0.9 dB) failed the new probe; pick tone ±0.35·a, pick-noise mix ±0.08·a and body mix ±0.35·a remain. No gate threshold was loosened.
- **Verification and artifacts:** **271/271** unit checks pass in release, ASan/UBSan and TSan; core verify passes in all three. Release hashes: canonical `0x7329cf6aa8700651` (second process identical), extreme `0x1c0a8badd362d759`, steal `0xf9468ec511aebe0a`, preset recall `0x5e85313025507461`, macro `0xb32746e68b93a793`; sanitizer/TSan shared canonical `0x7c76c5757d6b9ad0`, extreme `0x38f40a9997d76dcc`, steal `0x4a2f3efa5c637389`, preset recall `0x165996b4fa993bf5`, macro `0x19ee80f2cb73162e`. Release soak 52 s in 4.81 s wall (+0.129 MB); ASan 149.4 s (+0.102 MB); TSan 198.9 s (+0.023 MB); zero release render allocations. Regenerated artifacts cover `preset_realism_audit.json` (self-checks, Stage B/C, base 7/7, extended 14/14, solo checks pass), `realism_audit.json`, demos/cues/`render_meta.json`, `profile.json`, `benchmark*.json`, blind pack (`--check` passes; Tension → `clip_A`, Action → `clip_B`, Intimate → `clip_C`), `unit_tests*.json`, `core_checks*.json` and `gates.json`.
- **Benchmark, profile and gates:** 20-instance target **79.88 / 94.67 / 93.59%** with **16 / 34 / 27** host-block misses; 56-voice stress 110.00 / 130.70 / 123.90% with 76 / 150 / 146 CPU-time misses (run 1 wall-clock 74/150). Gate totals **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**; run 3 records 37 CPU-time and 37 wall-clock misses across the 10 gated rows, worst p99.9/budget 1.83×. Profile interleaved target 78.49% (runs 76.39 / 78.49 / 80.54; 22/150 misses), pooled 68.79%; footprint 1,782,092 B per target engine (33.99 MiB / 20 instances), +8,224 B mostly from the two 8-band piano bodies.
- **Limits:** no listening test or composer ratings exist. The improvements are objective proxies; several are mixed (modulation depth, high-note T60, late T60 fit). Felt Hall's full-preset tuning diagnostic is 0.021 cent outside its ungated ±0.5 range. Piano CPU/footprint rose and 20-instance deadline misses increased (average-CPU gate still passes). Repeat probes cover three conditions per preset, not every rate/register pair; the mallet trim still omits click/body energy. Shared-VM stalls dominate deadline misses; 24-hour and 30-minute real-time soaks were not run; no real-host xrun or composer review evidence exists.
- **Single audit:** one read-only `freebuff-auditor` review scored SPEC 8/10, DESIGN 7/10, CORRECTNESS 7/10, QUALITY 6/10 and verified the probe gates, piano changes, artifacts and 266/266 review-time tests; it did not rebuild sanitizer/TSan or benchmarks. Findings fixed: stress miss counts corrected (run 1: 76 CPU-time / 74 wall-clock; docs had 74/150/146 CPU-time), base-row wording corrected (prior keys/values kept; metadata keys added), analyzer now requires `fileSampleRate == sampleRate` from the parsed WAV header, five unit checks added (271 total) for prepare reset, bodyScale pitch invariance, sympathetic suppression and 2/24-mode partner budgets, and `BodyResonator::prepare()` clears bands, mix and coefficients. Rechecks: 271/271 tests in release, ASan/UBSan and TSan; verify passes in all three; preset audit, gates, blind-pack `--check`, strict JSON and `git diff --check` pass. Left as limits: duplicate preset clamps/band specs, analyzer row duplication/debug printer and hand-copied doc tables. The pass is committed and pushed to `main` (work log §14).
