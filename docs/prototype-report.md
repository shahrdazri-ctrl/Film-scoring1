# Feasibility prototype report

**Date:** 24 December 2026

**Scope:** 6–8 week feasibility prototype from [the blueprint](film-scoring-synth-blueprint.md): felt piano, modal mallet/membrane, waveguide pluck, 16-line algorithmic reverb, offline C++20 harness, CPU and repeatability measurements, the optimization and clean-path work of earlier passes, the gate-closing pass (fixed built-in microtuning tables, live polyphonic retuning, per-note pitch-bend events, a 3-preset/7-macro layer, stress/memory/load and TSan evidence), the transitions/FDN pass, the short-preview and full-length cue proof-demo passes, the instrument realism audit upgrade, the callback-latency follow-up, and this pass: preset-realism Stages A–D from [preset-realism-audit.md](preset-realism-audit.md) — preset-level probes and corrected metrics, base-relative macro/velocity-curve/lane-options preset redesign, P1 model/space upgrades, and full evidence regeneration across release, ASan/UBSan and TSan builds, profile, benchmarks, gates, realism audits and the blind pack.

**Pass scope note:** section 13 is the current Stage D record. Sections 2, 3 and the §4 gate table are updated for Stage C/D; §4.1–§4.6 and §§5–12 are marked historical snapshots whose older numbers remain for history only and are superseded by §4 and §13.

**What this is not:** a plugin, a UI, a factory preset library, or a musical acceptance test. No JUCE/VST3/AU code, factory preset library or serialization format, MIDI/MPE input parser, keyswitch articulation system, hybrid lanes, or limiter exist yet. The built preset/macro layer is a minimal prototype (3 presets, 7 macros), and tuning uses three fixed built-in tables (`.scl`/`.kbm` import is not built). Three full 60–90 s engine-only cue proof demos and a blind review pack are built, but no composer listening results exist yet (the pack is unreviewed). The action demo uses the four built prototype lanes because the Harmonic, Digital and Utility hybrid lanes are not built, so the hybrid proof gate remains open.

## 1. Summary

The pure-code DSP core is built and runs offline with no audio allocations on the render path in the release build. The measured single-instance CPU targets pass with wide margin (run 3: 64 piano voices 4.98% of one core, 96 piano voices 7.42%, Hall reverb 0.54%, built-lane whole subset 7.14–9.57%). Renders are bit-identical across buffer sizes from 1 to 4096 samples, across fresh instances, across a steal-heavy render, across preset and macro recall from different histories, and across separate runs of the same binary. Stage C changed all voiced outputs, so the current release canonical hash is `0xedb706c479baf410` (sanitizer/TSan `0xc525904d349491a5`); hashes, IR statistics, demos, cues, probes, benchmarks, profile, realism audits and the blind pack were regenerated in Stage D. The three full cue proof demos measure 80.45 / 74.30 / 72.45 s with a 0.94 dB RMS spread and 0 clipped samples. `film_core_tests` passes **258/258** checks in release, ASan/UBSan and TSan builds.

The gate counts remain **18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**:

- **Tuning (PASS):** 12-TET piano/pluck tracking is worst **0.0034 / 0.0036 cent**, A4 = 440.0000 Hz; the two fixed microtuning tables (quarter-comma meantone, five-limit just) are within **0.00013 cent**. Live polyphonic retuning of a held four-note piano chord has worst shift error **0.0002253 cent**, and tuned piano/pluck notes are within **7.089e-05 cent**. Engine-level per-note ±48-semitone bend events track within **7.819e-05 cent** on the single-mode piano C4 check. Mallet and membrane accept tuned notes and stay finite; their pitch under retuning is not separately measured. The ungated full-preset A4 diagnostic reads −0.501 / −0.077 / −0.139 cent (preset 0 beating just outside ±0.5).
- **Transitions (PASS):** 1,000 randomized events on a phase-continuous 1 kHz diagnostic tone through the real engine preset path (`PrototypeEngine::applyPreset`), rendered twice — dry (reverb-disabled preset copies, 0 config swaps) and wet (unmodified built presets, 250 real reverb config swaps behind 5 ms wet fade-out/fade-in). Each stream has 250 steals, 250 mutes, 250 articulation switches and 250 preset loads (167 gain-changing loads) with 5/8/8/10 ms raised-cosine fades and 0 ghost overwrites. Strongest STFT bin at or above 2 kHz **after the 10 ms lead-in** (limit −70 dBFS): **dry −86.12 dBFS** (t = 2.317 s, overall −84.49 dBFS at t = 0.005 s) and **wet −85.55 dBFS** (t = 13.873 s, overall −84.49 dBFS). ≥ 4 kHz bins are −105.84 / −107.50 dBFS. The FDN LFO linearly interpolates its 2048-entry sine table and config swaps fade the FDN input in after the state clear.
- **Determinism (PASS):** canonical render hash `0xedb706c479baf410`; extremes `0xfcab1e3255f85abb`; steal sweep `0x55eda773758aa898`; preset recall from different prior histories is sample-identical (`0x474b05f06a6b9603`) and macro recall (`0x0d88d3a60d23f0be`); a second separate release process reproduces all hashes. Sanitizer/TSan hashes differ (no `-march=native`) and match each other. The built preset layer has 3 presets and 7 macros; there is no factory preset library, UI, or serialization format.
- **Memory and load (PASS):** idle process RSS is 8.73 MB, engine delta 4.82 MB, RSS growth is 0.129 MB over the 10,000-note/52 s soak, and the release render path allocates nothing. Three hundred preset loads average **0.01668 ms** (max **0.0746 ms**) of control-thread apply time against the 100 ms limit; reverb config switch average 0.01006 ms (informational). Profile footprint is 1,773,860 B per target engine (33.83 MiB for 20 instances).
- **Stress (PASS, prototype scope):** 200 notes/s burst peak 1.741 (1,548 steals); 1,600 notes, 1,600 bend events and 499 preset/macro control changes run in 10 s with peak 1.807, 0 non-finite samples, 0 allocations and 1,540 steals. `film_core_tests` passes **258/258** checks in release, ASan/UBSan and TSan builds, and all core checks pass in ASan/UBSan and TSan (soak 52 s in 4.26 s release / 128.9 s ASan / 171.6 s TSan wall, RSS growth +0.129 / +0.102 / +0.023 MB).
- **20-instance target (PASS on average CPU):** across three consecutive runs the 42-voice/instance target used **66.07%, 63.41% and 62.92%** of one core, under the ≤100% average target; host-block misses were 6/150, 0/150 and 0/150. The recorded run 3 RTF is 0.629 with median 3,335 µs, p99.9 3,690 µs against a 5,333 µs budget, and 0/150 misses. The 56-voice stress row used 86.97% / 85.18% / 91.57% with 2/1/20 misses.
- **Remaining PARTIAL — callback deadlines:** recorded run 3 has **2 CPU-time and 2 wall-clock misses** across the 10 gated scenarios (`piano64_32m_96k_b128` 1/1,125 and `piano64_32m_192k_b128` 1/2,250, each CPU and wall; all other gated rows zero; worst p99.9/budget 0.69× at 20 instances), and the 30-minute real-time xrun soak was not run. Outside the gated rows, the 56-voice stress row had 20/150 misses in run 3.

**Repository status:** pull request #1 was merged into `main` at commit `55afa9a` (fast-forward). All earlier passes are ancestors of `5d54d68`, including the realism upgrade (`6e2f736`), the callback-latency follow-up (`5a2099f`) and the full cue proof demos (`a8d91df`). Preset-realism Stages A–C are on `main` through `5d54d68` (pushed 24 December 2026). Stage D artifacts and these docs are committed on branch `freebuff/7ac996a6e1268898d3cd7ffb` and not pushed at the time of writing.

Gate results from the automated analysis (`artifacts/prototype/gates.json`):

| Status | Count |
|---|---:|
| PASS | 18 |
| PARTIAL | 1 |
| FAIL | 0 |
| NOT RUN | 2 |
| NOT APPLICABLE | 2 |

The 18 PASS entries are clean-path distortion, tuning, physical-model stability, stress, transitions, determinism, seven single-instance CPU throughput targets, the 20-instance target, the informational rate/buffer matrix, memory and load, unit tests, and demo renders. The single PARTIAL is callback deadlines. PARTIAL means only part of the gate was built, tested, or reliably met. The core sound-quality claims (organic proof, cue proof, blind composer reviews) have **not** been tested. Music is in the ear of the listener; numbers here only show that the models are stable, tuned, clean on the measured paths, deterministic on the built feature set, and mostly affordable. The full-length cue proof demos and blind listening pack are built and self-checked, but no composer has scored them, and the action demo is not a hybrid-lane demo; the sound-quality claims remain open.

## 2. What was built

All code is dependency-free C++20 in `src/core`, with an offline standalone harness in `src/standalone`. The pure-code rule holds: the engine reads no samples, impulse responses, or audio files. WAV files under `artifacts/prototype/` are outputs.

| Component | Files | What it does |
|---|---|---|
| Modal bank | `src/core/modal_bank.h/.cpp` | Double-precision state-space modal resonators (up to 48 modes per voice), rejects modes at or above 0.45·sample rate. State-preserving live retune keeps per-mode decay/amplitude arrays (`decayR_`, `amplitude_`) and applies a clamped pitch ratio (`maxPitchRatio`). |
| Tuning | `src/core/tuning.h/.cpp` | Three fixed built-in tables (12-TET, quarter-comma meantone, five-limit just), A4 = 440 Hz, cent offsets, frequency ratios and ratios-per-note. `.scl`/`.kbm` import is not built. |
| Presets and macros | `src/core/preset.h/.cpp` | `EnginePreset` snapshot with `VelocityCurve`, base-relative seven macros (`Dynamics`, `Timbre`, `Air`, `Motion`, `Space`, `Width`, `Weight`; 0.5 neutral bit-exact), `LaneOptions` (`enabled`, `trimGain`, `reverbSend`), neutral-default P1 voicing fields and read-only `PresetInfo` metadata; three designed presets (`Felt Hall`, `Intimate Felt`, `Bright Meantone`), pure deterministic macro mapping, single-owner base preset and clamped reverb-config comparison. No factory library, UI, or serialization format. |
| Felt piano | `src/core/felt_piano.h/.cpp` | 32 modes by default (48 optional), exact f0 anchor, stiff-string partial stretch, felt hammer spectrum, soft hammer noise with 0.8 ms raised-cosine onset, optional octave stretch (default 0 cent), twin-bank body routing (`twinBody_` on the twin bank with the same body mix); start/live absolute pitch ratio for retuning and per-note bends, and `decayScale` support for presets. |
| Modal percussion | `src/core/percussion.h/.cpp` | `MalletVoice` (struck bar/bell-like tone) and `MembraneVoice` (timpani-style drum) on the modal bank with split side outputs (`processSampleSplit`, `setSideGains`). Mallet: signed strike comb, partner-mode doublets and symmetric mono-neutral side gains (`±2.40 * spread`). Membrane: 16 verified Bessel-zero ratios (8 non-radial doublets, radial modes unsplit; partner weight `weight * 0.85`; side gains `±3.40 * spread`), real downward thump glide (3% over ~30 ms), fast sine, early stop, filtered click. Both accept start/live pitch ratios (membrane thump scales with pitch). |
| Waveguide pluck | `src/core/plucked_string.h/.cpp` | Delay-line string with phase-calibrated first-order all-pass fractional delay, comb-shaped noise excitation, pitch-adaptive damping, loop gain clamped below 1, pitch-sized active ring, retained ring capacity, 8 ghost slots, and a clean-path probe mode. Live pitch changes grow the logical ring within retained capacity and shift old history behind `writePos_` so loop wrap stays continuous; bends clamp to the retained ring. |
| Reverb | `src/core/fdn16.h/.cpp` | 16-line Householder feedback delay network, 4 all-pass diffusers, pre-delay (side ring clamped to 40 ms), high-pass filter, interpolated LFO delay modulation, Room/Plate/Hall configurations with distinct prime delay tables, procedural early reflections (`earlyLevel`, `earlyPattern`; legacy path bit-exact at level 0), stereo mid/side input (`stereoInput`), orthogonal signs, padded non-power-of-two line stride, bounded delays with defensive read clamp, and optional post-clear input restart fade in `setConfig(config, restartFadeSeconds)`. |
| Voice/engine layer | `src/core/poly_instrument.h`, `src/core/engine.h/.cpp`, `src/core/test_tone_voice.h` | Steal released voices first, then quietest; 5 ms raised-cosine ghost fade; tails below −100 dBFS free voices; absolute-frame event scheduling; shared reverb bus; lanes render to internal dry scratch; per-lane options (`enabled`, `trimGain`, `reverbSend`); footprint accounting. Base/active `EnginePreset` snapshots with clamped reverb comparison; `applyPreset`/`setMacro` with raised-cosine ramps and wet-fade-then-swap reverb changes; live tuning-table retune; per-note pitch-bend events (type 2) clamped to ±48 semitones; `reset()`; optional diagnostic tone lane (`DiagnosticToneConfig`, disabled by default) with steal/ghost/config-swap counters and `rightGain`. |
| Render/harness support | `src/core/wav.h/.cpp`, `src/core/alloc_tracker.h/.cpp`, `src/core/dsp_util.h`, `src/standalone/*` | PCM16 and float32 WAV writers, release-only allocation counter, fast polynomial sine, and `render`, `verify`, `bench`, and `profile` commands. Probes include 12-TET tuning, two-table microtuning, modal T60, modal and waveguide clean path, transitions dry/wet, preset-level realism (`film_preset_probe`: dry/wet float32 WAVs, IRs, JSON summary) and isolated-note realism (`film_realism_probe`); `verify` includes polyphonic retune, bend tracking, stress and preset/macro recall checks. |
| Tests/analysis | `tests/core_tests.cpp`, `tools/analyze_prototype.py`, `tools/audit_preset_realism.py`, `tools/audit_realism.py`, `tools/build_blind_pack.py`, `tools/collect_benchmark_runs.py` | **258** C++ unit checks including Stage A–C preset-realism, dry stereo, mono-neutral doublets, early reflections, stereo direction, Bessel ratio/radial, twin-body colour, pre-delay clamp and octave-stretch coverage; analyzers for gates, preset realism and isolated-note realism; blind-pack builder/checker; three-run benchmark collector. |

Not built: JUCE/plugin wrapper, UI, factory preset library or preset serialization format, MIDI/MPE input parser, keyswitch articulation system, `.scl`/`.kbm` import, harmonic/digital/utility lanes, filters, delay/chorus, drive, master limiter, mono bass, bowed-string model, sample library, DAW validation.

## 3. Environment and reproduction

Measured on a shared 2-vCPU cloud VM: AMD Ryzen 7 3800X (2 hardware threads visible), 3.9 GB RAM; GCC 13.3.0, CMake 4.5.1, Ninja 1.13.2, Python 3.12.3, numpy 2.5.5. Release flags: `-O3 -march=native -DNDEBUG -Wall -Wextra -Wpedantic -Werror`. The blueprint's reference desktop is a dedicated performance machine; absolute CPU and scheduling numbers here are indicative, not final host figures.

```bash
export PATH="$PWD/.venv/bin:$PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFILM_PROTOTYPE_NATIVE=ON
cmake --build build
./build/film_core_tests --json artifacts/prototype/unit_tests.json
./build/film_prototype render                                  # demos and probes
./build/film_prototype verify --out artifacts/prototype/core_checks.json
./build/film_prototype verify --out artifacts/prototype/core_checks_repeat.json
./build/film_prototype profile artifacts/prototype/profile.json
./build/film_preset_probe                                     # -> artifacts/prototype/preset_realism/ (ignored WAVs)
.venv/bin/python tools/audit_preset_realism.py                # -> artifacts/prototype/preset_realism_audit.json
./build/film_realism_probe --outdir artifacts/prototype/realism
.venv/bin/python tools/audit_realism.py --before /tmp/realism_baseline --after artifacts/prototype/realism
./build/film_prototype bench /tmp/bench_r1.json
./build/film_prototype bench /tmp/bench_r2.json
./build/film_prototype bench /tmp/bench_r3.json
.venv/bin/python tools/collect_benchmark_runs.py /tmp/bench_r1.json /tmp/bench_r2.json /tmp/bench_r3.json
.venv/bin/python tools/analyze_prototype.py                    # -> gates.json
```

`film_prototype bench` writes one file per process. `collect_benchmark_runs.py` copies run 3 to `artifacts/prototype/benchmark.json` and writes selected rows from all three runs to `artifacts/prototype/benchmark_runs.json`. The analyzer requires at least three consecutive runs, all at or below 100% CPU with 840 active voices, and run 3 matching `benchmark.json`, before it accepts the 20-instance average-CPU pass. Callback deadline misses are tracked separately under `cpu_callback_deadlines`.

Sanitizer build used for the ASan/UBSan run (the allocation-tracking hook is compiled out in this build):

```bash
cmake -S . -B build-sanitize -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DFILM_PROTOTYPE_SANITIZE=ON -DFILM_PROTOTYPE_NATIVE=OFF
cmake --build build-sanitize
./build-sanitize/film_core_tests --json artifacts/prototype/unit_tests_sanitize.json
./build-sanitize/film_prototype verify --out artifacts/prototype/core_checks_sanitize.json
```

TSan build (on this VM, run the binaries with `setarch x86_64 -R`; without it ThreadSanitizer exits with `FATAL: ThreadSanitizer: unexpected memory mapping`):

```bash
cmake -S . -B build-tsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DFILM_PROTOTYPE_TSAN=ON -DFILM_PROTOTYPE_NATIVE=OFF
cmake --build build-tsan
setarch x86_64 -R ./build-tsan/film_core_tests --json artifacts/prototype/unit_tests_tsan.json
setarch x86_64 -R ./build-tsan/film_prototype verify --out artifacts/prototype/core_checks_tsan.json
```

## 4. Quality gates

The gate list follows blueprint section 12.1 and the provisional CPU targets in section 10.6. PARTIAL means only part of the gate was built, tested, or reliably met; NOT RUN means no measurement; NOT APPLICABLE means the gate targets features outside this prototype. The table below is current for Stage D; §4.1–§4.6 and §§5–8 detail tables remain historical snapshots from earlier passes.

| Gate | Status | Result |
|---|---|---|
| Aliasing | **NOT APPLICABLE** | Targets Harmonic/Digital oscillator modes and nonlinear FX, none built. The modal bank rejects partials at or above 0.45·sample rate by construction. |
| Clean-path distortion | **PASS** | Built clean voice paths only: modal worst THD+N 0.00976% (30 Hz), waveguide worst 0.00511% (1 kHz), limit < 0.1% at −12 dBFS from 30 Hz to 12 kHz. Hybrid/digital/FX/master paths unbuilt. |
| Tuning | **PASS** | 12-TET: piano worst 0.0034 cent, A4 = 439.99998 Hz, pluck worst 0.0036 cent (limit ±0.5 cent). Microtuning probe (two fixed tables) worst 0.00013 cent. Live polyphonic retune of a held four-note piano chord worst 0.0002253 cent; tuned piano/pluck notes worst 7.089e-05 cent; bend tracking worst 7.819e-05 cent (pre-bend 0.00416 cent); mallet/membrane tuned-note acceptance finite-only. Full-preset A4 diagnostic (ungated) −0.501 / −0.077 / −0.139 cent. `.scl`/`.kbm` import unbuilt. |
| Physical-model stability | **PASS** | Modal T60 within 0.00424% (limit 5%); waveguide loop gain in (0.5, 1.0) for 1,536 cases and below the safety clamp for MIDI 0–127; tails below −100 dBFS free voices; finite at 44.1/48/96/192 kHz; DC negligible. |
| 24-hour soak | **NOT RUN** | Not run; a 52-second dense soak passed in release, ASan/UBSan and TSan builds. |
| Stress | **PASS** (prototype scope) | 1,600-note 200 notes/s burst (peak 1.741, 1,548 steals), repeated same-note overlap, 1–4096-sample buffers, ±48-semitone per-note bend events (tracking worst 7.819e-05 cent on a single-mode piano C4; pluck finite-only), rapid preset/macro stress (1,600 notes + 1,600 bends + 499 control changes in 10 s, peak 1.807, 0 non-finite, 0 allocations, 1,540 steals), release zero-allocation proof, **258/258** unit checks and all core checks clean under ASan/UBSan and TSan. Controls are serialized on one thread (TSan clean does not prove cross-thread safety); host xruns remain unverified; zero-allocation proof is release-only. |
| Transitions | **PASS** | Dual real-engine renders through `PrototypeEngine::applyPreset` on a 1 kHz diagnostic tone lane: 1,000 randomized events each (250 steals, 250 mutes, 250 articulation switches, 250 preset loads cycling presets 1→2→0). Dry stream: reverb-disabled copies, 167 gain changes, 0 config swaps, peak 0.512, RMS −17.55 dBFS; strongest bin ≥ 2 kHz after 10 ms lead-in **−86.12 dBFS** at t = 2.317 s (overall −84.49 dBFS), ≥ 4 kHz −105.84 dBFS. Wet stream: unmodified built presets, 167 gain changes, **250 real reverb config swaps**, peak 0.586, RMS −17.83 dBFS; after lead-in **−85.55 dBFS** at t = 13.873 s (overall −84.49 dBFS), ≥ 4 kHz −107.50 dBFS. Limit −70 dBFS; 0 ghost overwrites. |
| Determinism | **PASS** | Sample-identical at buffers 1, 7, 17, 64, 128, 256, 512, 1024, 4096; fresh instances identical; steal-heavy sweep (18 steals) identical; canonical hash `0xedb706c479baf410` reproduced by two separate release processes. Preset recall (`0x474b05f06a6b9603`) and macro recall (`0x0d88d3a60d23f0be`) are sample-identical and reproduced by the second process. Sanitizer/TSan builds share hash `0xc525904d349491a5` (no `-march=native`). Built preset layer: 3 presets, 7 macros; no factory library/UI/serialization. |
| CPU: 64 piano voices, 32 modes, 48 kHz/128 | **PASS** | 4.98% of one core (target ≤ 35%). |
| CPU: 96 piano voices, 32 modes, 48 kHz/128 | **PASS** | 7.42% (target ≤ 45%). |
| CPU: 64 piano voices, 48 modes, 48 kHz/128 | **PASS** | 5.28% (target ≤ 45%). |
| CPU: Hall reverb bus, 48 kHz/128 | **PASS** | 0.54% (target ≤ 10%). |
| CPU: 24 pluck voices, 48 kHz/128 | **PASS** | 0.58% (target ≤ 30%). |
| CPU: whole instance, 64 piano + 48 percussion/pluck + Hall, 48 kHz/128 | **PASS** | 7.14% (target ≤ 60%). |
| CPU: whole instance, 96 piano + 48 percussion/pluck + Hall, 48 kHz/128 | **PASS** | 9.57% (target ≤ 60%). |
| CPU: 20 instances at 256 samples | **PASS** | Target 42 voices/instance (840 active voices): **66.07% / 63.41% / 62.92%** of one core across three consecutive runs (run-3 RTF 0.629, median 3,335 µs, p99.9 3,690 µs vs 5,333 µs budget), under the ≤ 100% average target; host-block misses 6/150, 0/150, 0/150. The 56-voice stress row used 86.97% / 85.18% / 91.57% with 2/1/20 misses. |
| CPU: callback deadlines | **PARTIAL** | Recorded run 3: **2 CPU-time and 2 wall-clock misses** across the 10 gated scenarios (`piano64_32m_96k_b128` 1/1,125 and `piano64_32m_192k_b128` 1/2,250, each CPU and wall); worst p99.9/budget **0.69×** (`twenty_instances_b256`, 3,690 µs vs 5,333 µs). Outside the gated rows, the 56-voice stress row missed 20/150 (CPU and wall); buffer sweeps had 0 misses. No 30-minute real-time soak; host xruns unverified. |
| CPU: 30-minute real-time xrun soak | **NOT RUN** | Not run; an unpaced offline loop cannot prove host real-time behaviour. |
| CPU: rate/buffer matrix | **PASS** | Informational; sweep rows at 44.1/48/96/192 kHz and buffers 64–512; deadline misses are disclosed in the matrix notes and §5.4. |
| Memory and load | **PASS** | Idle RSS 8.73 MB (< 250 MB); engine delta 4.82 MB; 0 render allocations in the release build (release-only proof); 10,000-note soak growth 0.129 MB (limit +5 MB). Preset load: 300 loads mean 0.01668 ms, max 0.0746 ms control-thread apply time (< 100 ms); reverb config switch mean 0.01006 ms (informational). Profile footprint 1,773,860 B target (33.83 MiB / 20 instances); stress engine 1,947,076 B. No factory preset library or serialization file-load path. |
| Loudness and mono | **NOT APPLICABLE** | No factory preset library, limiter, sub bus, or master chain exist to audit yet; the three built prototype presets and the reverb IR mono/fold-down and demo level statistics are informational only. |
| C++ unit tests | **PASS** | **258/258** checks in release, ASan/UBSan and TSan builds; sanitizer and TSan core checks pass. Gate reads the release/sanitizer/TSan unit JSON and the sanitizer/TSan core checks. |
| Demo renders | **PASS** | Five stereo WAVs (2 instrument demos + 3 full 60–90 s cue proof demos) render to 16-bit stereo WAV with 0 clipped samples and sensible headroom; the analyzer's `cueProofContract` requires three cue entries, each 60–90 s and unclipped, with RMS spread ≤ 1.0 dB (measured −24.82 / −25.43 / −25.76 dBFS, spread 0.94 dB). |

### 4.1 Tuning detail

> **Historical detail (§4.1–§4.6):** These subsections keep the 21 December transitions/FDN pass measurements for history. They are superseded by the §4 gate table above and §13; several numbers differ after Stages B/C. Authoritative current artifacts: `gates.json`, `render_meta.json`, `preset_realism_audit.json`, `benchmark.json` and `profile.json`.

Probes are 48 kHz, 16-bit WAV files. Piano fundamental tuning is measured from zero crossings; pluck tuning uses FFT interpolation around the expected frequency. Tuning results are unchanged in this pass.

| Probe | Notes tested | Worst error | Limit | Result |
|---|---|---:|---:|---|
| Felt piano fundamental (1 mode, no hammer noise) | C1, C2, C3, C4, A4, C5, C6, C7 | 0.0046 cent | ±0.5 cent | PASS |
| Waveguide pluck (full voice) | C1–C7 | 0.0036 cent | ±0.5 cent | PASS |
| Microtuning probe: quarter-comma meantone and five-limit just | C4, E4, G4, A4, C5 per table | 0.00015 cent (A4 worst 7.5e-5) | ±0.5 cent; intervals ±1.0 cent | PASS |
| Live polyphonic retune: held four-note piano chord (C4, E4, G4, C5) retuned mid-render | 4 notes | 0.0002225 cent | ±0.5 cent | PASS |
| Tuned single notes under quarter-comma meantone | piano C4, pluck C4 | 8.233e-05 cent (piano 1.75e-7, pluck −8.23e-5) | ±0.5 cent | PASS |
| Per-note bend tracking, single-mode piano C4 | +48 st, −48 st | 8.097e-05 cent (pre-bend 3.5e-7) | ±1.0 cent | PASS |

A4 measured 440.0000 Hz. The piano probe isolates the fundamental so tuning is measured directly; the full voice adds stiff-string partial stretch for the upper partials. Unit tests also check pluck pitch at C7, E7, C8, and G9 (MIDI 96, 100, 108, 127): all within 0.5 cent of target, and C7/E7 fundamental T60 within 5% of the loop design.

**Built tuning scope and limits:** the three tuning tables (12-TET, `QuarterCommaMeantone`, `FiveLimitJust`) are fixed built-in definitions anchored at A4 = 440 Hz; `.scl`/`.kbm` import is not built. `setTuningTable` retunes held voices in place in all four lanes without restarting them; pitch is separately measured for piano and pluck, while mallet and membrane are checked for tuned-note acceptance and finite output only. Pitch-bend events are engine-level per-note events clamped to ±48 semitones, not a MIDI/MPE input parser. Tracking is measured on a single-mode piano C4, and pluck ±48 bends are finite-output only. Full multi-mode voices clamp upward bends when their highest partial would pass 0.45·sample rate, and pluck bends clamp to the retained ring. Bend state is stored per lane+MIDI, so overlapping voices of the same note share a bend; released tails keep the pitch they were released at.

### 4.2 Modal decay and clean-path distortion

- **Modal T60:** 8 single-mode probes at 55, 110, 220, 440, 880, 1760, 3520, and 7040 Hz, design T60 1.5 s. Worst deviation 0.0042% (limit 5%).
- **Modal clean path:** single-mode modal sine probes at −12 dBFS, 30/100/1000/5000/12000 Hz, 16-bit WAV. Worst THD+N is 0.00976% at 30 Hz (−80.2 dB), versus the < 0.1% target. Harmonic-only distortion is ≤ 0.0003% over separable harmonic bins; at 12 kHz the third harmonic is above 0.45·sample rate, so harmonic-only distortion is reported as null / not separable. Both probes are 16-bit renders: quantisation sets a measurement floor and contributes to the residual, so the percentages are upper bounds on loop/filter distortion, not pure nonlinearity.
- **Waveguide clean path:** `probe_clean_path_waveguide.wav` (PCM16, 48 kHz, 14.5 s) drives a diagnostic steady-state sine at −12 dBFS through the real loop DSP: integer delay read, first-order all-pass fractional delay, damping filter, and loop gain. It bypasses noise excitation, pick position, pan, and envelopes. Each segment uses a 20 ms drive ramp, 2.3 s of drive, and a 0.5 s release with T60 = 1 s; analysis uses the plateau from 1.8 s to 2.2 s after segment start. The diagnostic source uses the C library `std::sin`, so this tests the loop DSP, not the production oscillator, noise, exciter, or hybrid/FX/master paths.

| Frequency | Waveguide THD+N | Waveguide level | Harmonic-only (separable bins) | Notes |
|---:|---:|---:|---:|---|
| 30 Hz | 0.00490% (−86.19 dB) | −12.0412 dBFS | 0.00043% | Level error < 0.001 dB |
| 100 Hz | 0.00499% | −12.0412 dBFS | 0.00070% | Plateau |
| 1,000 Hz | 0.00511% (−85.84 dB) | −12.0412 dBFS | 0.00341% | Worst waveguide case |
| 5,000 Hz | 0.00499% | −12.0412 dBFS | 0.00040% | Plateau |
| 12,000 Hz | 1.22 × 10⁻¹⁰% (−238 dB) | −12.0420 dBFS | Not separable | 4 samples/cycle; harmonics fold into the fundamental; residual ≈ 2 × 10⁻¹³ |

The 12 kHz segment runs at 4 samples per cycle, so no harmonic bins exist below 0.45·sample rate; the analyzer marks harmonic-only distortion as `null` / not separable instead of reporting zero. Maximum measured level error across waveguide segments is 0.0008 dB. This closes the gate for the two built clean voice paths only.

### 4.3 Reverb measurements

The 16-line FDN was measured from generated impulse responses (float32 WAV): Room 4 s, Plate 6.5 s, Hall 9 s. Broadband RT60 is the fit of the Schroeder energy-decay curve between −5 and −35 dB; per-band RT60 uses raised-cosine band filters with 4× zero-padding. The impulse responses were regenerated in this pass after the FDN LFO interpolation and config-swap restart fade; broadband RT60 and EDC-fit figures are unchanged at displayed precision, while peaks, stereo correlation, mono fold-down and samples shift slightly.

| Config | Designed loop RT60 | Low band 60–250 Hz | 250–500 Hz | 500–2000 Hz | 2000–8000 Hz | 8000–16000 Hz | Broadband RT60 | EDC fit R² |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Room | 0.90 s | 0.91 s | 0.87 s | 0.83 s | 0.63 s | 0.28 s | 0.79 s (−12.5%) | 0.9986 |
| Plate | 1.70 s | 1.73 s | 1.68 s | 1.56 s | 1.23 s | 0.51 s | 1.48 s (−13.0%) | 0.9990 |
| Hall | 3.00 s | 2.99 s | 2.90 s | 2.64 s | 1.89 s | 0.65 s | 2.60 s (−13.3%) | 0.9993 |

The low bands match the configured decay within about 3%. High frequencies decay faster because of designed damping, so broadband RT60 is 12–13% shorter than the low-band value. The blueprint sets no separate numeric reverb RT60 tolerance. Measured stereo correlation is 0.04 (Room, 0.037), 0.07 (Plate, 0.067) and 0.02 (Hall, 0.020); mono fold-down RMS loss is −2.85, −2.73 and −2.93 dB. Impulse peaks are 0.06653, 0.04756 and 0.06848. Last-second tail peaks are 1.5e-12, 2.1e-12, and 7.7e-11, consistent with the tail-flushing checks.

These are raw IR numbers, not a loudness/mono gate pass: the prototype has no factory preset library, limiter, or 120 Hz mono-bass crossover.

**FDN modulation sidebands and config swaps (fixed this pass):** the previous pass documented a known limitation: the FDN modulation used a 2048-entry sine-table lookup without interpolation, so a steady Hall reverb of a 1 kHz tone had content at or above 2 kHz up to −76.7 dBFS, and transition sidebands routed through the reverb measured −60.5 dBFS in a diagnostic experiment. This pass linearly interpolates between neighbouring sine-table samples. The new unit regression test drives a steady 1 kHz sine through the Hall FDN and bounds the strongest 100 Hz bin from 2 to 8 kHz (10 ms Hann frames) below −85 dBFS; the equivalent STFT check measures **−91.30 dBFS** at 2,000 Hz (previously −76.7 dBFS).

Enabling the wet real-engine transitions probe exposed a second source of ≥ 2 kHz splatter: with interpolation alone, the wet stream still measured **−60.27 dBFS** at t = 7.63 s (2,100 Hz). `FdnReverb16::setConfig()` clears state in `configureDerived()`; when the pre-delay then emits the live tone about 22 ms after the swap, the 5 ms wet fade-in has already reached full level, so the restart injects a broadband transient into the FDN output. `setConfig(config, restartFadeSeconds)` now keeps the raw clear behavior for `restartFadeSeconds == 0` and otherwise fades the FDN input in from zero with a raised-cosine ramp after the clear. The engine passes the swap fade duration on preset config swaps (5 ms for the pending fade-to-zero swap of a 10 ms preset fade; the fade duration for an immediate silent-wet swap). With that fix, the wet transitions stream measures −84.68 dBFS after the 10 ms lead-in, and steady engine renders measured about −100 dBFS at ≥ 2 kHz (hard-left or centred tone, no swaps) and −93 dBFS with non-swapping preset ramps. These are measured bounds for the tested configs and tone; the reverb path is not claimed to be sideband-free in general.

### 4.4 Transitions

The transitions probe now runs the real engine preset-load path instead of a dry master-gain re-ramp. Two 48 kHz PCM16 WAVs (`probe_transitions_dry.wav`, `probe_transitions_wet.wav`, **27.61 s** each) render the same phase-continuous 1 kHz diagnostic tone at **−12.04 dBFS** (mono sum; hard-left amplitude 0.5 with `rightGain` 0 so width ramps act on it) through `PrototypeEngine`'s diagnostic tone lane and the same randomized 1,000-event schedule. The lane is disabled by default and is rendered into the engine dry bus, so it passes through the engine's preset ramps and FDN reverb; default engine renders are unaffected by the lane itself.

- **Steals:** 250 note-ons through `diagnosticToneNoteOn` with absolute-time phase, using the PolyInstrument allocator, the 5 ms complementary ghost fade and the 5 ms raised-cosine replacement attack.
- **Mutes:** 250 mute cycles — an 8 ms raised-cosine articulation fade to zero, a 2 ms hold, and an 8 ms fade back to the current level.
- **Articulation switches:** 250 8 ms raised-cosine tone-level ramps between 1.0 and 0.6. This is a diagnostic level ramp, not a keyswitch articulation system.
- **Preset loads:** 250 `PrototypeEngine::applyPreset` calls cycling built presets 1 → 2 → 0 (Intimate Felt Room wet 0.16 / gain 0.85 / width 0.9 → Bright Meantone Plate wet 0.22 / gain 1.10 / width 1.1 → Felt Hall Hall wet 0.26 / gain 1.00 / width 1.0) with 10 ms raised-cosine gain/width/wet ramps. All 250 loads change gain in both streams. Event gaps are 20–34 ms so transitions never overlap.
- **Dry stream:** preset copies modified to reverb disabled, Hall config, wet 0; 0 config swaps.
- **Wet stream:** unmodified built presets. Each load arms a real reverb config swap behind a 5 ms wet fade-out, swaps the config at wet zero with an input restart fade, and fades wet back in over 5 ms: **250 config swaps**, counted by the engine's `reverbConfigSwaps()`.
- **Tail:** 100 ms after the last event the tone articulation fades to zero over 20 ms, the reverb rings for 200 ms, then a silent preset (copy of the current preset, same reverb config, `outputGain = 0`) fades the master gain over 50 ms, followed by 100 ms of silence.

Splatter is measured on the mono sum with short-time analysis: 10 ms Hann frames, 2.5 ms hop, per-frame amplitude spectrum, strongest bin at or above 2 kHz. A single FFT over the whole record is not valid for short transients because it dilutes their amplitude by the ratio of transient length to record length. The **first 10 ms (lead-in)** is excluded from the gate metric; overall peaks are also reported.

| Measurement | Dry stream | Wet stream | Limit |
|---|---:|---:|---:|
| Reverb / config swaps | disabled copies / 0 swaps | unmodified built presets / 250 swaps | — |
| Events (steals / mutes / articulation / preset loads) | 250 / 250 / 250 / 250; 250 gain changes | 250 / 250 / 250 / 250; 250 gain changes | — |
| Ghost overwrites | 0 | 0 | — |
| Fades (steal / mute / articulation / preset) | 5 / 8 / 8 / 10 ms | 5 / 8 / 8 / 10 ms | 5–10 ms |
| Peak sample / RMS | 0.578 / −17.39 dBFS | 0.702 / −16.86 dBFS | — |
| Fundamental-band peak | −11.21 dBFS | −7.74 dBFS | — |
| Strongest STFT bin ≥ 2 kHz (overall) | −84.49 dBFS (t = 0.005 s, 2,100 Hz; initial attack) | −84.49 dBFS (t = 0.005 s, 2,100 Hz; initial attack) | — |
| **Strongest STFT bin ≥ 2 kHz after the 10 ms lead-in** | **−85.25 dBFS** (t = 2.3175 s, 2,000 Hz) | **−84.68 dBFS** (t = 12.6475 s, 2,000 Hz) | **≤ −70 dBFS** |
| Strongest STFT bin ≥ 4 kHz | −105.25 dBFS | −105.25 dBFS | — |
| Strongest STFT bin ≥ 8 kHz | −105.25 dBFS | −105.25 dBFS | — |

Both streams pass. The analyzer also requires engine-path metadata (`PrototypeEngine::applyPreset`), matching event counts, 5–10 ms fades, 250 gain changes in both streams, 0 dry swaps, 250 wet swaps, a sane fundamental level in both streams (the wet stream may be boosted by coherent wet 1 kHz energy) and that the wet render differs measurably from the dry render. **Scope notes:** the probe exercises a diagnostic tone lane, not a full keyswitch articulation system; it covers the built Room/Plate/Hall presets and one hard-left 1 kHz tone; `applyPreset` control-thread timing still excludes deferred in-render `setConfig` work; both WAVs are PCM16. The old single dry `probe_transitions_1khz.wav` was removed.

### 4.5 Determinism and render repeatability

| Check | Value | Result |
|---|---|---|
| Dense score at buffers 64, 128, 256, 512 | All hashes `0xa8edd3d8da24366f`; max difference 0 | Sample-identical |
| Extreme buffers 1, 7, 17, 1024, 4096 | All hashes `0xbfbf08ddad8399e1`; max difference 0 | Sample-identical |
| Two fresh engine instances, same events | Hash A = Hash B = `0xa8edd3d8da24366f`; max absolute difference 0 | Sample-identical |
| Steal-heavy sweep (piano 8 + 4/4/4 percussion voices, Hall reverb; 18 steals) at buffers 1, 7, 64, 128, 256, 512, 1024 | All hashes `0x49229e1aa1d89c46`; max difference 0 at every buffer | Sample-identical |
| Separate `verify` processes | Both reported canonical hash `0xa8edd3d8da24366f` (`core_checks.json`, `core_checks_repeat.json`) | Identical canonical render |
| Preset recall (`Bright Meantone`, loaded from different prior histories) | Both loads hash `0xb50c6e9f0c1fe670`; max difference 0; differs from default preset | Sample-identical |
| Macro recall (same macro values in different orders after different histories) | Both hashes `0x5aab10e36e8cfee3`; max difference 0 | Sample-identical |
| Second release process: preset and macro recall | Preset `0xb50c6e9f0c1fe670`, macro `0x5aab10e36e8cfee3` in `core_checks_repeat.json` | Reproduced |
| Preset load with Hall→Plate reverb swap + macro changes (unit test) | Buffers 37, 64, 128, 256, 512 bit-identical to 128; swap completes and reaches gain/wet/width targets | PASS |
| Sample rates 44.1/48/96/192 kHz | Finite, no NaN/Inf, reverb silent after reset | PASS |
| Render allocations (release build) | 0 allocations over 3 s dense render | PASS |
| ASan/UBSan build | `film_core_tests` **166/166**; `verify` all PASS (soak 52 s audio in 75.24 s wall, RSS growth +0.172 MB); canonical hash `0x17daf31a409ecac8`, preset recall `0xfa2eb7e99c69dd62` | Clean |
| TSan build (`setarch x86_64 -R`) | `film_core_tests` **166/166**; `verify` all PASS (soak 52 s audio in 117.56 s wall, RSS growth +0.031 MB); canonical hash `0x17daf31a409ecac8`, preset recall `0xfa2eb7e99c69dd62` | Clean |

Only timing and RSS fields in `core_checks.json` differ between separate release runs; rendered samples do not. Repeatability is verified for the same compiled binary. The canonical/recall hashes changed in this pass because FDN LFO interpolation and the config-swap restart fade change reverb output; earlier hashes (`0x18ab42a1eedcf3b4`, `0x3ae1eb1505dc9ab3`, `0xbba17e395882313c`, `0xd81b7dec8ee4706a`, `0xfa05ab42041c2464`) are superseded. The sanitizer and TSan builds produce a different but internally consistent hash because they omit `-march=native` floating-point contraction; bit-exact output across different compiler flags or CPU architectures is not claimed. Sanitizer and TSan builds compile out the allocation tracking hook, so the zero-allocation evidence applies to the release build only. TSan runs require `setarch x86_64 -R` on this VM. Control calls (`applyPreset`, `setMacro`, bends, diagnostic tone controls) are serialized between render blocks on one thread, so a TSan-clean run does not prove cross-thread safety. The built preset layer stores 3 presets and 7 macros; there is no factory preset library, UI, or serialization file format.

### 4.6 Stress, memory, load, and soak

| Check | Measurement | Result |
|---|---|---|
| 200 notes/s burst | 1,600 notes over 10 s; peak 1.605; 1,548 steals; 0 non-finite samples; all events applied | PASS (prototype scope) |
| Repeated same-note overlap | Covered by unit tests and burst test | PASS |
| Buffer extremes | 1, 7, 17, 1024, 4096 samples match 128-sample render exactly (`0xbfbf08ddad8399e1`) | PASS |
| Per-note ±48-semitone bend events (MPE-style) | +48 st error 8.10e-5 cent, −48 st error 8.10e-8 cent, pre-bend error 3.5e-7 cent on single-mode piano C4; pluck ±48 finite-only | PASS |
| Rapid bend + preset/macro stress | 1,600 notes + 1,600 bend events + 499 control changes (250 presets, 249 macros) in 10 s; peak 2.194; 1,540 steals; 0 non-finite; 0 allocations; all events applied | PASS |
| 10,000-note soak (release) | 52 s audio in 4.25 s wall; 7,428 steals; peak 1.929; RSS growth +0.129 MB (limit +5 MB); 0 non-finite | PASS (prototype scope) |
| 10,000-note soak (ASan/UBSan) | 52 s audio in 75.24 s wall; RSS growth +0.172 MB; 7,428 steals; 0 non-finite | PASS |
| 10,000-note soak (TSan) | 52 s audio in 117.56 s wall; RSS growth +0.031 MB; 7,428 steals; 0 non-finite | PASS |
| Idle memory | Process RSS 7.89 MB after idle engine; engine delta 3.98 MB (limit < 250 MB) | PASS |
| Preset load | 300 loads of the 3 built presets: mean 0.0259 ms, max 0.1739 ms control-thread apply time (limit 100 ms); audible gain/wet/width/motion/reverb crossfade completes in ~10 ms of audio; deferred in-render reverb `setConfig` work is not included | PASS |
| Reverb config switch (informational) | Mean 0.0068 ms | Informational |
| Release render allocations | 0 allocations over 3 s dense render (proof release-only) | PASS |
| Unit checks | 166/166 in release, ASan/UBSan and TSan builds | PASS |

**Footprint (regenerated by `film_prototype profile`):** the 42-voice/24-mode target engine uses **1,573,388 bytes** (30.01 MiB for 20 instances); the 56-voice/32-mode stress engine uses **1,707,212 bytes**. Target components: piano 117,880 B, mallet 51,176 B, membrane 52,080 B, pluck 627,760 B, reverb 441,868 B (heap buffers only; the inline reverb object is counted in note stacks and scratch), note stacks and scratch 282,624 B. The target engine is 56 bytes larger than in the previous pass: `PrototypeEngine` now holds the optional diagnostic tone lane pointer and probe counters (`toneNoteId_`, `reverbConfigSwaps_`). The tone instrument itself is allocated only when `EngineConfig::diagnosticTone.enabled`, and `PrototypeEngine::memoryBytes()` includes it only when present, so the default engine footprint excludes it. Inline voice storage is counted once by `PolyInstrument::memoryBytes`, the inline reverb object once by `PrototypeEngine::memoryBytes`, and voices and the reverb report only heap buffers they own.

Dense benchmark and stress signals peak above 1.0 because all voices are struck at once and the prototype has no master limiter or gain staging. Demo renders use lower levels and do not clip. No NaN, Inf, drift, or self-oscillation appeared.

## 5. CPU measurements

> **Historical snapshot:** the tables and prose in §5 and §6 record the 21 December transitions/FDN pass. Current Stage D values are in §4 and §13.

CPU % is thread CPU time spent inside `renderAdd` divided by audio time, so host preemption does not inflate the average. The recorded run is `artifacts/prototype/benchmark.json` (run 3 of three consecutive runs); all three runs are in `artifacts/prototype/benchmark_runs.json`. Budget is the callback period (buffer size ÷ sample rate). For the 20-instance test, one callback runs all 20 instances sequentially in each 256-frame host block. The 20-instance host-block buffers are pre-zeroed once per engine outside the timed loop; single-instance rows still clear their buffers before each callback.

### 5.1 Profiling, cache pressure, and changes

The previous pass's gprof flat profile (GCC 13 `-pg` build, full benchmark mix, two samples) is preserved in `profile.json` as a historical baseline: felt piano 78.86–83.26% of sampled time, FDN reverb 6.28–10.98%, membrane 4.18–4.47%, pluck 2.09–3.66%, mallet 2.03–2.93%. That mix is not the 20-instance target, but it shows piano modal work dominated CPU. Timing 20 engines inside one host block also exposed interleaving cache pressure.

The `film_prototype profile` command records three runs per workload using thread CPU time. Interleaved runs render one 256-frame block from each of 20 engines inside a shared 0.8 s host session; pooled runs render each engine's 0.8 s window back-to-back and divide by the same window. Lane runs isolate one lane per engine (dry) or Hall with silent lanes. Values below are from this pass's regenerated `profile.json`; host load on the shared VM moves them by several percentage points.

| Profile workload | CPU % one core (median of 3) | Runs | Median / p99.9 host block | CPU misses | Notes |
|---|---:|---|---:|---:|---|
| Interleaved target (42 voices × 20 + Hall) | 56.93% | 53.4 / 56.93 / 65.14 | 2,847 / 5,441 µs | 2/150 | 840 active voices; mixed host-block workload |
| Pooled target (42 voices × 20 + Hall) | 51.68% | 50.82 / 51.68 / 54.07 | 126.8 / 2,200 µs | 0/3000 | Same engines, back-to-back |
| Interleaved stress (56 voices × 20 + Hall) | 76.36% | 74.45 / 76.36 / 77.52 | 3,973 / 5,589 µs | 2/150 | 1,120 active voices |
| Pooled stress (56 voices × 20 + Hall) | 94.36% | 92.82 / 94.36 / 115.4 | 211.7 / 1,996 µs | 3/3000 | Same engines, back-to-back; one run above one core |
| Lane: piano (32 voices, 32 modes, dry × 20) | 63.82% | 56.93 / 63.82 / 71.16 | 3,077 / 7,655 µs | 10/150 | Isolated lane |
| Lane: mallet (8 voices, dry × 20) | 8.93% | 6.45 / 8.93 / 10.81 | 374.7 / 2,360 µs | 0/150 | Isolated lane |
| Lane: membrane (8 voices, dry × 20) | 10.40% | 9.976 / 10.4 / 11.34 | 488.9 / 1,499 µs | 0/150 | Isolated lane |
| Lane: pluck (8 voices, dry × 20) | 3.347% | 3.294 / 3.347 / 3.348 | 158.1 / 329.3 µs | 0/150 | Isolated lane |
| Lane: Hall reverb only (20 buses, silent lanes) | 12.43% | 12.36 / 12.43 / 13.0 | 660.2 / 875.1 µs | 0/150 | Isolated bus |

This profile sample was recorded while the shared VM was noisy: one pooled stress run exceeded one core (115.4%), the pooled stress median (94.36%) is far above the previous pass's 71.47%, the interleaved target shows 2/150 misses, and the isolated piano lane shows 10/150 misses and 63.82% CPU. In this pass's sample the interleaved target (56.93%) was higher than pooled (51.68%); as in the previous pass this difference is within run-to-run spread and is not a stable interleaving-penalty estimate on this VM. Use the formal 20-instance gate in §5.3 for gate decisions. The isolated lanes show piano at 63.82% and Hall at 12.43%; mallet, membrane and pluck are 8.93%, 10.40% and 3.347% in this sample.

**Footprint** (also in §4.6): target engine 1,573,388 bytes (30.01 MiB for 20); stress engine 1,707,212 bytes. Target components: piano 117,880 B, mallet 51,176 B, membrane 52,080 B, pluck 627,760 B, reverb 441,868 B, note stacks and scratch 282,624 B. The +56 B growth over the previous pass is the optional diagnostic tone lane pointer and counters in `PrototypeEngine`; the tone instrument is allocated only when enabled and included in `memoryBytes()` only then.

**Changes in the current pass:**

- **FDN LFO interpolation and restart fade:** the FDN LFO lookup linearly interpolates between adjacent 2048-entry sine-table samples. `setConfig(config, restartFadeSeconds)` adds an optional post-clear raised-cosine input fade-in used by the engine's preset config swaps, which removes the broadband restart transient that the new wet transitions probe exposed.
- **Diagnostic tone lane:** `EngineConfig::diagnosticTone` (disabled by default) creates an engine-owned `TestToneInstrument` rendered into the dry bus, so probe tone audio passes through the real preset master ramps, width, wet and reverb config swap path. The engine exposes immediate probe controls (`diagnosticToneNoteOn`, `diagnosticToneSetArticulation`), steal/ghost counters and `reverbConfigSwaps()`. `TestToneParams`/`TestToneVoice` gained `rightGain` (clamped 0..1) for hard-left probes.
- **Transitions probe rebuilt:** `renderTransitionsProbe` now writes `probe_transitions_dry.wav` and `probe_transitions_wet.wav` via `PrototypeEngine`; the old `probe_transitions_1khz.wav` and dry master-gain-only harness were removed. `render_meta.json` records the engine path, both streams' gain-change and swap counts, peaks and lengths.
- **Analyzer and tests:** dual-stream transitions analysis (per-stream splatter, fundamental sanity, gain changes, config swaps, engine path and wet-distinct checks) and 16 new unit checks (166 total) covering test-tone `rightGain`, the FDN LFO sideband bound, FDN restart-fade raw/fade-onset/completion/reset/default-`setConfig` behavior, the disabled/configured diagnostic tone lane, dry gains, wet config swaps/finiteness and wet swap splatter.

**Earlier pass changes (preserved in code):**

- **Fixed tuning tables and live retune:** `tuning.cpp` adds 12-TET, quarter-comma meantone and five-limit just; `ModalBank::retune` keeps per-mode decay/amplitude arrays so held voices can be retuned without restart; voice classes accept a start/live absolute pitch ratio.
- **Per-note bends:** engine event type 2 schedules ±48-semitone per-note bends per lane+MIDI; released tails keep their pitch; `PolyInstrument::setPitchRatioForMidi` updates only held voices.
- **Presets and macros:** `preset.cpp` defines 3 presets and 7 macros; `applyPreset`/`setMacro` update timbres and tuning directly and move output gain, wet, width and motion with per-sample raised-cosine ramps; a reverb config change fades wet to zero, swaps the config and fades back in; `reset()` applies a pending swap and snaps ramps. Default-constructed `EnginePreset` macros are neutral 0.5. `setReverbWet` resolves a pending preset reverb swap.
- **Pluck ring continuity:** growing the logical ring on a downward retune or bend shifts existing history up behind `writePos_` before changing the mask, keeping loop wrap continuous. `setReverbWet` resolves a pending preset reverb swap instead of stranding it.
- **Earlier probes/checks:** `probe_microtuning.wav`; `verify` adds `polyphonicRetune`, `mpePitchBend`, `stressMpeBendsAndMacros`, `presetRecall` (preset + macro); `bench` reports preset-load timing; `CMakeLists.txt` adds `FILM_PROTOTYPE_TSAN`.

**Earlier optimization pass (preserved in the code):**

- **Target voice count:** 42 voices/instance (24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall). The 56-voice fleet is kept as an informational stress row.
- **Pitch-sized active pluck rings:** the touched region of each wavelet ring is resized to the note's loop length instead of 8,192 floats, reducing cache lines touched per note. At 48 kHz this is 64–2,048 floats for MIDI 19–127 (C1 and above); lower notes use 4,096 or 8,192 floats. Capacity remains 8,192 floats so note starts and ghost copies never allocate. This reduces working-set pressure, not allocated footprint.
- **Smaller excitation ring:** `excBuffer_` is sized to the note's needed ring length (about 2,944 floats).
- **Ghost capacity restored to 8:** the pluck instrument keeps 8 ghost slots so bursts of simultaneous steals do not overwrite fading ghosts; a unit test covers six simultaneous steals with zero overwrites and zero allocations. `ReusableFloatBuffer` makes ghost copy assignment preserve reserved capacity without relying on `std::vector` implementation behaviour.
- **FDN padded line stride and delay safety:** delay lines use a padded, 64-byte-multiple (16-float), non-power-of-two stride of 6,192 floats at 48 kHz instead of 8,192 floats, avoiding power-of-two cache-set aliasing. Base delays are clamped so the effective delay (base plus full LFO swing) stays in [2, stride-2], custom delays set before `prepare()` are capped during stride sizing, and the read path has a defensive clamp. Regression tests cover oversized delays, small delays with maximum modulation, and `setConfig()` before `prepare()`.
- **Fast membrane thump:** polynomial sine approximation (error < 5 × 10⁻⁶) with early stop once the thump envelope is negligible.
- **Fractional-delay threshold alignment:** integer bypass thresholds (`frac <= 0.0001`, `frac >= 0.999999`) now match in the render path, loop calibration, and probe boundary.
- **Pre-zeroed 20-instance host-block buffers:** the benchmark's 20-instance host-block buffers are zeroed once per engine outside the timed loop; single-instance bench rows still clear their buffers before each callback. The engine adds the same contribution regardless of prior destination contents, and pre-filled caller data is preserved.
- **Footprint accounting fix:** inline voice objects are counted once by `PolyInstrument::memoryBytes` and the inline `FdnReverb16` object once by `PrototypeEngine::memoryBytes`; voices and the reverb return only owned heap bytes.

### 5.2 Recorded benchmark (run 3)

| Scenario | Rate / buffer | Voices (instances) | CPU % one core | Target | Median callback | p99.9 callback | Budget | Over-budget callbacks | RTF |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Piano 64 × 32 modes | 48 kHz / 128 | 64 | 5.97 | ≤ 35% | 144 µs | 1,042 µs | 2,667 µs | 0/750 | 0.060 |
| Piano 96 × 32 modes | 48 kHz / 128 | 96 | 8.65 | ≤ 45% | 222 µs | 634 µs | 2,667 µs | 0/750 | 0.086 |
| Piano 64 × 48 modes | 48 kHz / 128 | 64 | 9.40 | ≤ 45% | 211 µs | 2,591 µs | 2,667 µs | 1/750 | 0.094 |
| Hall reverb | 48 kHz / 128 | bus | 0.52 | ≤ 10% | 13 µs | 27 µs | 2,667 µs | 0/2,250 | 0.005 |
| Pluck | 48 kHz / 128 | 24 | 0.43 | ≤ 30% | 11 µs | 27 µs | 2,667 µs | 0/750 | 0.004 |
| Whole subset | 48 kHz / 128 | 112 + Hall | 6.64 | ≤ 60% | 175 µs | 239 µs | 2,667 µs | 0/563 | 0.066 |
| Whole subset | 48 kHz / 128 | 144 + Hall | 8.86 | ≤ 60% | 233 µs | 288 µs | 2,667 µs | 0/563 | 0.089 |
| 20 instances, target 42 voices | 48 kHz / 256 | 20 × 42 + Hall | 54.61 | ≤ 100% | 2,702 µs | 5,228 µs | 5,333 µs | 1/150 host blocks | 0.546 |
| 20 instances, stress 56 voices | 48 kHz / 256 | 20 × 56 + Hall | 80.58 | informational | 4,041 µs | 8,379 µs | 5,333 µs | 5/150 host blocks | 0.806 |

Whole subset = 64 or 96 felt-piano voices plus 16 mallet, 16 membrane, and 16 pluck voices and the Hall reverb. Each target instance runs 24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall (42 voices; 840 active total; 3,000 engine renders inside 150 host blocks). Each stress instance runs 32 piano at 32 modes + 8 mallet + 8 membrane + 8 pluck + Hall (56 voices; 1,120 active total). The single over-budget callback in each of `piano64_48m_48k_b128` and the 20-instance target row is both a CPU-time and a wall-clock miss.

### 5.3 20-instance three-run results

| Run | Scenario | CPU % one core | RTF | Median host block | p99.9 host block | Blocks over 5,333 µs budget | Active voices |
|---|---|---:|---:|---:|---:|---:|---:|
| 1 | Target 42 voices × 20 | 73.25 | 0.733 | 3,537 µs | 6,813 µs | 23/150 | 840 |
| 2 | Target 42 voices × 20 | 55.47 | 0.555 | 2,682 µs | 5,693 µs | 2/150 | 840 |
| 3 (recorded) | Target 42 voices × 20 | 54.61 | 0.546 | 2,702 µs | 5,228 µs | 1/150 | 840 |
| 1 | Stress 56 voices × 20 | 82.47 | 0.825 | 4,256 µs | 7,449 µs | 6/150 | 1,120 |
| 2 | Stress 56 voices × 20 | 97.39 | 0.974 | 4,995 µs | 9,500 µs | 48/150 | 1,120 |
| 3 (recorded) | Stress 56 voices × 20 | 80.58 | 0.806 | 4,041 µs | 8,379 µs | 5/150 | 1,120 |

The target scenario **fits under one core on average** on this VM: 54.61–73.25% CPU, RTF 0.546–0.733 across three runs, so the average-CPU 20-instance gate passes. However, this pass's runs were recorded on a noisy shared VM: **26 of 450 target host blocks exceeded the 5,333 µs budget** (23, 2 and 1 per run), and p99.9/budget reached 1.28× in run 1. The target row therefore did not meet every deadline in these runs; the profile sample's interleaved/pooled difference (§5.1) is not a stable interleaving-penalty estimate. The stress row fits on average (80.58–97.39%) but has 6–48 host-block misses per run; it is informational.

**Deadline caveat:** Average CPU and the average-CPU 20-instance gate pass, but callback stability on this shared 2-vCPU VM did not hold in this pass's runs. In recorded run 3, **2 thread-CPU and 2 wall-clock callbacks missed budget in the 10 gated scenarios** (seven single-instance rows, the 96 kHz and 192 kHz piano rows at 128 samples, and the 256-sample 20-instance host-block row): `piano64_48m_48k_b128` missed 1/750 in both clocks (p99.9 2,591 µs vs 2,667 µs), and `twenty_instances_b256` missed 1/150 in both clocks (p99.9 5,228 µs vs 5,333 µs); worst p99.9/budget ratio **0.98×**. Outside the 10 gated scenarios in run 3, the 56-voice stress row had 5/150 CPU and 5/150 wall-clock misses (p99.9 8,379 µs) and the 64-sample piano sweep row had 1/1,500 (p99.9 0.50× budget). Earlier runs of the same pass had more misses: the 20-instance target missed 23/150 in run 1 and 2/150 in run 2; the 56-voice stress row missed 6/150 and 48/150; the 192 kHz piano row missed 12/2,250 in run 1 and 9/2,250 in run 2 (0 in run 3); the 96 kHz piano row missed 2/1,125 in run 2; `piano64_32m_48k_b128` and `piano96_32m_48k_b128` each missed 1/750 in run 2. All three-run rows are in `benchmark_runs.json`. Repeated runs show clustered multi-millisecond stalls in both wall and thread-CPU clocks. The 30-minute real-time soak and real-host xrun testing on a dedicated machine remain open, so the callback-deadline gate stays PARTIAL.

### 5.4 Informational sweeps (run 3)

| Sweep | Result |
|---|---|
| Piano 64 buffer 64 / 128 / 256 / 512 at 48 kHz | 4.67% / 5.97% / 4.43% / 4.56% (64-sample row had 1/1,500 CPU and wall misses; others 0 in run 3) |
| Piano 64 at 44.1 / 48 / 96 / 192 kHz, buffer 128 | 4.19% / 5.97% / 8.97% / 17.83% (run 3: 0 misses in all four rows; the 192 kHz row had 12/2,250 misses in run 1 and 9/2,250 in run 2; the 96 kHz row had 2/1,125 in run 2) |
| Room / Plate / Hall reverb at 48 kHz/128 | 0.52% / 0.51% / 0.52% |
| Hall reverb at 96 kHz/128 | 1.03% |
| 32 mallet / 32 membrane / 32 pluck voices | 1.11% / 1.80% / 0.56% |

## 6. Demo and probe files

All outputs are in `artifacts/prototype/`:

| File | Content |
|---|---|
| [felt_piano_demo.wav](../artifacts/prototype/felt_piano_demo.wav) | 18.33 s, 33 notes, felt piano + Hall (wet 0.24); peak −9.02 dBFS, RMS −29.31 dBFS, 0 clipped samples. |
| [modal_pluck_demo.wav](../artifacts/prototype/modal_pluck_demo.wav) | 13.8 s, 72 notes, mallets, membrane, plucked waveguide + Plate (wet 0.22); peak −9.27 dBFS, RMS −29.98 dBFS, 0 clipped samples. |
| [cue_intimate.wav](../artifacts/prototype/cue_intimate.wav) | 80.45 s, 291 notes, 72 BPM, 24 bars in D-flat major, felt piano (32 modes, felt 0.84) + Room (wet 0.18); peak −7.05 dBFS, RMS −26.00 dBFS, 0 clipped samples. |
| [cue_tension.wav](../artifacts/prototype/cue_tension.wav) | 74.30 s, 895 notes, 104 BPM, 32 bars in D minor with E-flat colour, plucked waveguide, membrane, mallet, felt piano + Room (wet 0.15); peak −3.33 dBFS, RMS −26.00 dBFS, 0 clipped samples. |
| [cue_action.wav](../artifacts/prototype/cue_action.wav) | 72.45 s, 1,591 notes, 120 BPM, 36 bars in D minor → B-flat → F → C → G minor → A7 → D minor, all four built lanes + Plate (wet 0.16); peak −6.15 dBFS, RMS −26.00 dBFS, 0 clipped samples. |
| [blind_pack/](../artifacts/prototype/blind_pack/README.md) | Blind composer-review pack: private `README.md` and `answer_key.json`; send-only `reviewer/` folder with `START_HERE.md`, `review_form.md`, `review_form.csv`, `playlist.m3u`, `checksums.sha256`, and anonymous `clips/clip_A.wav`–`clip_C.wav` (full 72.5–80.5 s cue demos, byte-identical copies of the cue renders, shuffled with seed `0x5EEDC0DE`). |
| [reverb_room_ir.wav](../artifacts/prototype/reverb_room_ir.wav), [reverb_plate_ir.wav](../artifacts/prototype/reverb_plate_ir.wav), [reverb_hall_ir.wav](../artifacts/prototype/reverb_hall_ir.wav) | Float32 stereo impulse responses (4.0 s, 6.5 s, 9.0 s), regenerated after FDN interpolation/restart fade. |
| [probe_piano_tuning.wav](../artifacts/prototype/probe_piano_tuning.wav), [probe_pluck_tuning.wav](../artifacts/prototype/probe_pluck_tuning.wav) | Tuning probes (PCM16, 48 kHz). |
| [probe_microtuning.wav](../artifacts/prototype/probe_microtuning.wav) | Microtuning probe (13.65 s, PCM16, 48 kHz): felt-piano fundamental for C4/E4/G4/A4/C5 in `QuarterCommaMeantone` and `FiveLimitJust`. |
| [probe_modal_t60.wav](../artifacts/prototype/probe_modal_t60.wav), [probe_clean_path.wav](../artifacts/prototype/probe_clean_path.wav) | Modal decay and modal THD+N probes. |
| [probe_clean_path_waveguide.wav](../artifacts/prototype/probe_clean_path_waveguide.wav) | Waveguide clean-path THD+N probe (14.5 s, PCM16, 48 kHz; 30/100/1000/5000/12000 Hz). |
| [probe_transitions_dry.wav](../artifacts/prototype/probe_transitions_dry.wav) | 27.61 s, PCM16, 48 kHz real-engine transitions render, dry stream (reverb-disabled preset copies, 0 config swaps): 1,000 events, 250 gain-changing `applyPreset` loads; ≥ 2 kHz after lead-in −85.25 dBFS. |
| [probe_transitions_wet.wav](../artifacts/prototype/probe_transitions_wet.wav) | 27.61 s, PCM16, 48 kHz real-engine transitions render, wet stream (unmodified built presets, 250 reverb config swaps): 1,000 events, 250 gain-changing `applyPreset` loads; ≥ 2 kHz after lead-in −84.68 dBFS. |
| [render_meta.json](../artifacts/prototype/render_meta.json), [core_checks.json](../artifacts/prototype/core_checks.json), [core_checks_repeat.json](../artifacts/prototype/core_checks_repeat.json), [core_checks_sanitize.json](../artifacts/prototype/core_checks_sanitize.json), [core_checks_tsan.json](../artifacts/prototype/core_checks_tsan.json), [profile.json](../artifacts/prototype/profile.json), [benchmark.json](../artifacts/prototype/benchmark.json), [benchmark_runs.json](../artifacts/prototype/benchmark_runs.json), [gates.json](../artifacts/prototype/gates.json) | Raw analysis inputs and results, including second-process repeatability, sanitizer/TSan verification, the three-run benchmark comparison, and profile. |
| [unit_tests.json](../artifacts/prototype/unit_tests.json), [unit_tests_sanitize.json](../artifacts/prototype/unit_tests_sanitize.json), [unit_tests_tsan.json](../artifacts/prototype/unit_tests_tsan.json) | Machine-readable unit-test counts for release, ASan/UBSan and TSan builds (166/166 each). |

Demos are synthetic outputs of the engine, not recordings. They show that the built voices render cleanly; they are not a substitute for composer listening tests. The three cue proof demos are full-length 48 kHz 16-bit stereo WAVs (80.45 / 74.30 / 72.45 s), each with 50 ms lead-in, a 0.8 s master-gain fade to zero through `applyPreset` that starts 0.6 s before the last bar ends (about −24 / −39 / −36 dBFS RMS in its first 50 ms, so the fade shapes an audible tail), and 200 ms of trailing silence. Last non-zero samples fall at 80.228 / 73.912 / 72.146 s. Their RMS levels are matched at −26.0 dBFS (spread 0.003 dB) for blind comparison. The blind pack holds the reviewer materials and the private mapping; it has not been reviewed by composers yet. The action demo uses all four built lanes, not the unbuilt hybrid lanes.

## 7. What the prototype proves and what remains open

> **Historical snapshot:** this section reflects the transitions/FDN pass; Stage D open items and limits are in §4 and §13.

**Supported by measurements**

- The modal core, felt-piano voice family, pluck waveguide, and 16-line FDN are stable, finely tuned, clean on the measured clean paths (modal core and waveguide loop DSP), and deterministic for a fixed binary; the default path's canonical hash is `0xa8edd3d8da24366f` (superseding the previous pass's `0x18ab42a1eedcf3b4`, because FDN LFO interpolation and the config-swap restart fade change reverb output).
- Tuning: 12-TET probes pass within 0.005 cent; the two fixed microtuning tables are within 0.00015 cent on the rendered fundamental; live polyphonic retuning of a held four-note piano chord is within 0.0002225 cent; ±48-semitone per-note bend tracking is within 8.097e-05 cent on the single-mode piano C4 check.
- The transitions gate now tests the real engine preset-load path in both dry and wet renders: 1,000 randomized events each, 0 ghost overwrites, 250 dry and 250 wet gain-changing `applyPreset` loads, 0 dry and 250 wet real reverb config swaps. Strongest STFT bin at or above 2 kHz after the 10 ms lead-in is **−85.25 dBFS dry** and **−84.68 dBFS wet** (limit −70 dBFS; ≥ 4 kHz −105.25 dBFS in both), with the FDN LFO linearly interpolated and config swaps using a restart input fade. This is a diagnostic-tone scope, not a full keyswitch articulation system or an exhaustive reverb-signal guarantee.
- Preset recall from different histories (`0xb50c6e9f0c1fe670`), macro recall (`0x5aab10e36e8cfee3`) and the canonical hash (`0xa8edd3d8da24366f`) are sample-identical and reproduced by a second release process. 166/166 unit checks pass in release, ASan/UBSan and TSan builds, and the verify core checks are clean in all three builds. The rapid stress run (1,600 notes, 1,600 bends, 499 control changes in 10 s) has 0 non-finite samples and 0 allocations.
- Memory and load: preset apply averages 0.0259 ms (max 0.1739 ms) over 300 loads against the 100 ms limit; idle RSS is 7.89 MB; engine delta is 3.98 MB; RSS growth is 0.129 MB over the 10,000-note soak (limit +5 MB); the release render path allocates nothing. Footprint is 1,573,388 bytes per target engine (30.01 MiB for 20 instances).
- Single-instance CPU headroom on this VM is large: all seven single-instance CPU targets pass (run 3: 64 piano voices 5.97% of one core, 96 piano voices 8.65%, 64 piano/48 modes 9.40%, Hall reverb 0.52%, pluck 0.43%, built-lane whole subset 6.64–8.86%).
- The 20-instance 42-voice target runs at 54.61–73.25% of one core across three runs (RTF 0.546–0.733), passing the average-CPU gate; this pass's runs had 26/450 host blocks over budget (23/2/1), and recorded run 3 had 2 CPU-time and 2 wall-clock misses in the 10 gated scenarios.

**Not yet proven**

- **Organic/musical proof:** three full 60–90 s engine-only cue proof demos and a blind listening pack now exist, but there are no composer review results and no 12 scored cues, so there is no evidence yet that these timbres are rated usable in paid work. The action demo uses the four built lanes; the blueprint's hybrid-lane action demo is not built.
- **Hybrid/release proof:** the full hybrid lane stack, filters, modulation, master limiter, mono-bass path, factory preset library, preset serialization, UI, MIDI/MPE input parser and keyswitch articulation system are not built. The CPU numbers cover only the prototype subset in an offline harness; the built preset layer is 3 presets and 7 macros.
- **Real-time deadline compliance:** the 20-instance target row passes the average-CPU gate but missed 23/150, 2/150 and 1/150 host blocks across the three runs of this noisy pass, and recorded run 3 had 2 CPU-time and 2 wall-clock misses in the 10 gated scenarios (worst p99.9/budget 0.98×). Run 1/2 also showed misses outside the gate: 192 kHz piano 12/2,250 and 9/2,250 (0 in run 3), 96 kHz piano 2/1,125 in run 2, 56-voice stress 6/150, 48/150 and 5/150, and 20-instance target 23/150 and 2/150. All three-run rows are kept in `benchmark_runs.json`. The 30-minute real-time xrun soak and 24-hour soak were not run, and real-host xruns are unverified.
- **Remaining gate limits:** aliasing and loudness/mono are NOT APPLICABLE (features unbuilt); clean-path coverage stops at the modal core and waveguide loop DSP; transitions splatter now covers the real engine preset path dry and wet including 250 config swaps, but only for the built Room/Plate/Hall presets, a hard-left 1 kHz diagnostic tone and the instrumented event types — articulation switches are diagnostic ramps, not a keyswitch system, and other signals/configs are not exhaustively measured; mallet/membrane pitch under retuning and pluck bend pitch are not separately measured; the FDN restart fade is opt-in via `setConfig(config, restartFadeSeconds)`, while plain `setConfig`, `setReverb()` and instant (`fadeSeconds <= 1`) preset swaps still clear state without a fade.
- **Tuning/feature limits:** three fixed built-in tables only (no `.scl`/`.kbm` import); bend state is per lane+MIDI (overlapping same-note voices share a bend); full multi-mode voices clamp upward bends when the top partial would pass 0.45·sample rate; pluck bends clamp to the retained ring; controls are serialized on one thread (TSan clean does not prove cross-thread safety). Hand-built `EnginePreset` values with non-finite lane parameters are not sanitized (the three built presets are finite). Preset-load timing measures the control-thread `applyPreset` call; deferred in-render reverb `setConfig` work (including the restart fade setup) is not included in that mean.
- **Solo bowed-string spike:** not attempted; only the plucked waveguide exists.
- **Plugin delivery:** VST3/AU/AAX/CLAP validation, installer, UI, and accessibility are outside this prototype.

**Recommended next steps**

1. Port the core into a JUCE/VST3/AU development shell and measure host CPU and xruns at 48 kHz/128 on a dedicated reference desktop; run the 30-minute real-time xrun soak and the 24-hour soak there to close `cpu_callback_deadlines`, `cpu_global_xrun_soak` and `soak_24h`.
2. Build the remaining hybrid lanes, filters, master limiter, mono-bass, factory preset library, preset serialization/UI, a MIDI/MPE input parser and keyswitch articulation; then re-run the aliasing, loudness/mono and full-chain clean-path checks.
3. Send the updated blind listening pack (`artifacts/prototype/blind_pack/reviewer/` only) to working composers and record their ratings; add hybrid-lane action materials if the hybrid lanes are built, and complete the 12-cue scored proof before treating the sound concept as validated.
4. Decide the bowed-string solo spike by week 14 as planned in blueprint section 14.3; use the measured CPU and footprint data to set per-preset voice limits.

## 8. Pass 5 record: transitions and FDN (21 December 2026)

This pass rebuilt the transitions gate on the real engine preset-load path, added the FDN LFO interpolation and config-swap restart fade, regenerated all evidence, and merged the branch work into `main`. Gate counts are unchanged at **18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**; `cpu_callback_deadlines` remains PARTIAL because the 30-minute real-time xrun soak was not run and this pass's noisy shared-VM benchmark runs contained deadline misses.

- **Repository status:** pull request #1 was merged into `main` at commit `55afa9a` (fast-forward). All work in this pass is committed, pushed, and merged into `main`; pull request #2 covers branch `freebuff/1548a497198166705101fd18`, and this pass's commits are included on `main`.
- **Code changes:** `src/core/fdn16.h/.cpp`: linear interpolation of the 2048-entry LFO sine-table lookup; optional post-clear input restart fade in `setConfig(config, restartFadeSeconds)` (default 0 preserves raw behavior). `src/core/engine.h/.cpp`: `DiagnosticToneConfig` and an engine-owned `TestToneInstrument` created only when enabled, rendered into the dry bus; `diagnosticToneNoteOn`/`diagnosticToneSetArticulation`, steal/ghost counters, `reverbConfigSwaps()`; config swaps pass a restart fade to the FDN (pending swap: `swapInSamples_ / sampleRate`; immediate silent-wet swap: `fadeSamples / sampleRate`); memory accounting includes the tone only when present. `src/core/test_tone_voice.h`: `rightGain` in `TestToneParams`/voice output and `memoryBytes()`. `src/standalone/render.cpp`: dual real-engine `probe_transitions_dry.wav` / `probe_transitions_wet.wav` replacing `probe_transitions_1khz.wav`, new metadata and summary. `tools/analyze_prototype.py`: dual-stream transitions analysis and gate wording. `tests/core_tests.cpp`: 16 new unit checks (150 → **166**), including `testFdnRestartFade`.
- **Bugs found and fixed during the pass:** the previous pass documented the FDN's uninterpolated LFO lookup as a known limitation (−76.7 dBFS steady Hall ≥ 2 kHz, −60.5 dBFS transition sidebands through reverb in a diagnostic test). Linear interpolation moved the steady Hall check to −91.30 dBFS (unit bound −85 dBFS). With interpolation alone, the new wet transitions render still measured −60.27 dBFS at t = 7.63 s (2,100 Hz): `setConfig()` clears FDN state and the pre-delay restarts on the live tone after the 5 ms wet fade-in has reached full level. Adding the optional input restart fade to the engine's config-swap path moved the wet stream to −84.68 dBFS after the 10 ms lead-in. Reverb-dependent hashes, IR statistics, demos and benchmark numbers were regenerated as a result.
- **Tests:** 166/166 checks pass in release, ASan/UBSan and TSan builds (`unit_tests.json`, `unit_tests_sanitize.json`, `unit_tests_tsan.json`). New checks cover test-tone `rightGain` hard-left routing, the FDN LFO ≥ 2 kHz bound, FDN restart-fade zero-fade raw equivalence, fade onset suppression, fade completion without altering later input, reset/default-`setConfig` cancellation, diagnostic tone lane disabled-by-default no-ops and enablement, dry gain following `applyPreset` (1.0 → 0.85), dry preset copies causing no config swap, tone note-on stealing, wet preset loads swapping once each and ending on Hall, wet tone stability with no steals, and wet engine tone + real config swaps staying at or below −70 dBFS at ≥ 2 kHz after the 10 ms lead-in. An independent read-only audit ran after the documentation update; `gates.json` was rerun afterwards so its sanitizer fields record the final 166-check runs and hash `0x17daf31a409ecac8`, and the direct restart-fade checks were added in response to its coverage finding.
- **Artifacts regenerated:** `probe_transitions_dry.wav`, `probe_transitions_wet.wav` (new), removed `probe_transitions_1khz.wav`; `render_meta.json`, demos, reverb IR WAVs, `unit_tests.json`, `unit_tests_sanitize.json`, `unit_tests_tsan.json`, `core_checks.json`, `core_checks_repeat.json` (second separate release process), `core_checks_sanitize.json`, `core_checks_tsan.json`, `profile.json`, `benchmark.json` (run 3), `benchmark_runs.json`, and `gates.json`.
- **Hashes:** release canonical `0xa8edd3d8da24366f`, extremes `0xbfbf08ddad8399e1`, steal sweep `0x49229e1aa1d89c46`; release preset recall `0xb50c6e9f0c1fe670` in both release processes, macro recall `0x5aab10e36e8cfee3`; sanitizer/TSan canonical `0x17daf31a409ecac8`, extremes `0xa6be9b1e42b00a7b`, steal sweep `0x7f3c4291a363ccac`, preset recall `0xfa2eb7e99c69dd62`, macro recall `0x85612487453da458`. All differ from the previous pass as expected from the FDN changes (except that sanitizer and TSan match each other).
- **Memory and footprint:** idle RSS 7.89 MB; engine delta 3.98 MB; release soak 52 s in 4.25 s wall with 7,428 steals, peak 1.929, RSS growth +0.129 MB; ASan soak 75.24 s wall (+0.172 MB); TSan soak 117.56 s wall (+0.031 MB); preset load mean 0.0259 ms / max 0.1739 ms (300 loads); reverb config switch mean 0.0068 ms; footprint 1,573,388 B target (+56 B for the optional tone pointer/counters), 282,624 B note stacks and scratch, 1,707,212 B stress engine, 30.01 MiB for 20 instances.
- **Benchmarks and profile (noisy shared VM, reported as measured):** three-run 20-instance target 73.25% / 55.47% / 54.61% CPU (RTF 0.733/0.555/0.546), p99.9 6,813/5,693/5,228 µs vs 5,333 µs, with 23/2/1 host-block misses (26/450 total); stress row 82.47% / 97.39% / 80.58% with 6/48/5 misses. Recorded run 3 has 2 CPU-time and 2 wall-clock misses in the 10 gated scenarios (`piano64_48m_48k_b128` 1/750, `twenty_instances_b256` 1/150; worst p99.9/budget 0.98×) plus 5/150 in the 56-voice stress row and 1/1,500 in the 64-sample sweep row outside the gate. Profile medians: interleaved target 56.93% (53.4/56.93/65.14), pooled target 51.68%, interleaved stress 76.36%, pooled stress 94.36% (one run 115.4%), piano lane 63.82%, mallet 8.93%, membrane 10.40%, pluck 3.347%, Hall 12.43%.
- **Gate summary:** 18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE.
- **Open items:** `cpu_callback_deadlines` (no 30-minute real-time soak; noisy shared-VM deadline misses in this pass's benchmark runs), `cpu_global_xrun_soak` and `soak_24h` (NOT RUN), `aliasing` and `loudness_and_mono` (NOT APPLICABLE), and the prototype-scope limits listed in §7.
- **Previous pass record (historical, superseded by the numbers above):** the earlier pass closed five PARTIAL gates (tuning, determinism, transitions, memory/load, stress) with fixed tuning tables, live retuning, per-note bend events, the 3-preset/7-macro layer and the dry master-gain transitions probe (`probe_transitions_1khz.wav`). Its then-recorded values included canonical hash `0x18ab42a1eedcf3b4`, preset/macro recall `0x3ae1eb1505dc9ab3` / `0xbba17e395882313c`, sanitizer/TSan canonical `0xd81b7dec8ee4706a` and preset recall `0xfa05ab42041c2464`, 150/150 unit checks, dry-only transitions −85.50 dBFS after lead-in, 20-instance runs 56.49/50.02/46.70% with 0/450 host-block misses, preset load 0.0191 ms mean / 0.0423 ms max, idle RSS 7.94 MB, engine delta 3.88 MB and footprint 1,573,332 B. Those figures were valid for that pass and are kept here for history only; they have been replaced in every current-state section by the regenerated evidence above. Pull request #1 was merged into `main` at `55afa9a` during that earlier phase.

## 9. Pass 6 record: short cue previews and blind listening pack (21 December 2026; historical)

This pass added three short engine-only cue previews (24–28 s) and a blind listening pack for working-composer review; section 10 supersedes it with full 60–90 s proof demos and an updated pack. It changed no DSP core code, so the unit-check count (166/166 in release, ASan/UBSan and TSan), core-check hashes, benchmarks, and gate totals (**18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**) are unchanged.

- **Request:** render three short cue demos with the current engine and build a blind listening test pack for composer review.
- **Cue renderers (`src/standalone/render.cpp`):** `renderIntimateCue` (72 BPM, 8 bars in D-flat major, broken felt-piano chords and melody, Room wet 0.18, 70 notes), `renderTensionCue` (104 BPM, 12 bars in D minor with E-flat colour, plucked ostinato, membrane heartbeat, mallet ticks and sparse felt piano, Room wet 0.15, 297 notes), and `renderActionCue` (120 BPM, 12 bars D minor → B-flat → F → C → D minor, all four built lanes, Plate wet 0.16, 487 notes). All use only the built engine lanes and FDN reverb; no samples or recordings are read.
- **End fade and levels:** `renderCueWithEndFade` renders to the fade point, starts a 0.8 s master-gain ramp to zero via `applyPreset` with `outputGain = 0`, then adds 200 ms of silence; each cue has 50 ms of lead-in. The fade starts 0.6 s before the last bar ends, while the tail is still audible (about −34 / −32 / −35 dBFS RMS in its first 50 ms), rather than after the signal had already reached zero. Output gains 1.428 / 1.293 / 0.769 bring all three to −26.0 dBFS RMS (spread 0.006 dB; peaks −7.84 / −2.38 / −4.72 dBFS; 0 clipped samples; start and end samples zero). Last non-zero samples are at 26.84 / 27.89 / 24.20 s, followed by 200 ms of silence.
- **Metadata and gate:** `render_meta.json` now lists the three cue WAVs in `"demos"` (so the existing `demo_renders` gate checks five demos) plus a `"cues"` array (key, title, file, description, instruments, tempo, reverb/wet, duration, peak, RMS, notes). `tools/analyze_prototype.py` records optional `kind: "cue"` and `cueKey` fields. `gates.json` was regenerated; gate counts did not change.
- **Blind pack (`tools/build_blind_pack.py` → `artifacts/prototype/blind_pack/`):** validates WAV format, clipping, peaks (< 0.90 linear), RMS spread (≤ 1.0 dB) and zero start/end samples; copies the cues byte-for-byte to neutral IDs using `random.Random(seed).shuffle` (default seed `0x5EEDC0DE`, non-identity checked); writes reviewer `START_HERE.md`, `review_form.md`, matching two-block `review_form.csv`, `playlist.m3u`, complete `checksums.sha256`, and clips; writes private `answer_key.json` (mapping, hashes, cue metadata, checks) and facilitator `README.md`. The pack is built in a temporary folder and validated before replacing an old pack; the builder refuses to replace a non-empty `--out` directory that is not an existing pack. Reviewer text and WAV bytes are checked for cue titles, keys, and source filenames. `--check` re-verifies checksum coverage of every reviewer file except the manifest, the seed-derived mapping, answer-key metadata against `render_meta.json` and the source cues, the playlist, the duration table, the Markdown/CSV question schema, and blindness, without writing.
- **Reviewer asks:** per clip, four 1–5 ratings (overall quality, instrument naturalness, mix balance and space, use in a paid cue), per-clip notes, a 1–3 preference ranking, four comparison questions against the reviewer's sample libraries, and optional background. The Markdown and CSV forms cover the same questions; the CSV form holds the clip table and a second question/answer block. Only `reviewer/` should be sent; `answer_key.json` and the facilitator `README.md` are private.
- **Limits:** the cues are 24–28 s previews, not the blueprint's 60–90 s cue proof package or 12 scored cues. Balance and composition were checked by measured level, duration, clipping, DC offset, stereo correlation, spectral band share and 1 s RMS profile, not by ear. No composer has listened to them yet, and no review results exist. There is no LUFS or true-peak meter in the harness.
- **Artifacts added/updated:** `cue_intimate.wav`, `cue_tension.wav`, `cue_action.wav`, `blind_pack/` (15 MB including the three reviewer clips, no zip duplicate), `render_meta.json`, and `gates.json`.
- **Post-implementation audit fixes:** the audit found that the original fade start (+2.8 to +3.1 s after the last bar) landed after the tail had already decayed to zero, leaving about 3 s of dead air. The fade start moved 0.6 s before the last bar ends, all three cues were re-rendered and re-levelled, the blind pack was rebuilt, and the docs were updated to the new durations and levels. The audit also found that the CSV form omitted the comparison/background questions and that `--out` replacement and `--check` coverage were weak; the CSV form now carries both blocks, the builder guards non-pack output folders and builds atomically, and `--check` requires complete checksum coverage and metadata consistency.
- **Checks run:** release build of `film_prototype` and `film_core_tests`; `film_prototype render`; `tools/build_blind_pack.py` and `--check`; negative tests (non-pack `--out` folder refused and preserved, `.` refused, partial checksum manifest rejected, alternate-seed pack built and checked in `/tmp`); `tools/analyze_prototype.py`; 166/166 existing unit checks remain unchanged. Not verified: human listening, composer ratings, perceptual quality, LUFS/true-peak loudness, and real-host playback.

## 10. Pass 7 record: full-length cue proof demos and blind pack (21 December 2026)

This pass replaced the three short previews with full 60–90 s engine-only blueprint cue proof demos, updated the blind pack builder and pack, and updated the docs. It changed no DSP core code, so the unit-check count (166/166 in release, ASan/UBSan and TSan), core-check hashes, benchmarks, and gate totals (**18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**) are unchanged.

- **Request:** render the three full 60–90 s blueprint cue proof demos with the current engine and update the blind pack and docs to match, then push all work to `main`.
- **Cue renderers (`src/standalone/render.cpp`):**
  - `renderIntimateCue`: 24 bars at 72 BPM in D-flat major, 291 notes, 80.45 s, gain 1.159. Bars 1–8 are the sparse opening; bars 9–16 develop through G-flat major 9, F minor 9, E-flat minor 9 and A-flat with a flowing left hand; bars 17–24 return to D-flat with bass octaves, higher melody and soft lower harmony. Felt piano (32 modes, felt 0.84) + Room wet 0.18.
  - `renderTensionCue`: 32 bars at 104 BPM in D minor with E-flat colour, 895 notes, 74.30 s, gain 1.042. Plucked ostinato, mallet ticks and membrane heartbeat build through three eight-bar sections (bars 17–24 add a denser 12-step pluck figure and eight-hit membrane pattern), then recede to a quiet open fifth. All four built lanes + Room wet 0.15.
  - `renderActionCue`: 36 bars at 120 BPM, 1,591 notes, 72.45 s, gain 0.684. The opening 12 bars lead through D minor, B-flat, F, C and D minor; bars 13–35 extend the theme through B-flat, C, D minor, F, C, D minor, B-flat, G minor, A7, D minor, B-flat and C; bar 36 is the final D minor chord and echo. All four built lanes + Plate wet 0.16.
  - All three keep the 50 ms lead-in, the 0.8 s `applyPreset` master-gain fade starting 0.6 s before the last bar ends, and 200 ms of trailing silence. No samples or recordings are read.
- **Levels and fade:** output gains 1.159 / 1.042 / 0.684 put all three at −26.0 dBFS RMS (spread 0.003 dB); peaks are −7.05 / −3.33 / −6.15 dBFS; 0 clipped samples; start and end samples are zero. Fade-start RMS over the first 50 ms is about −24.3 / −38.6 / −35.5 dBFS. Last non-zero samples are at 80.228 / 73.912 / 72.146 s, followed by 200 ms of silence.
- **Measured shape (not by ear):** 1 s RMS profiles show Intimate opening near −30 to −32 dBFS, moving to about −26 to −29 dBFS, reaching about −22 dBFS in the return climax and ending near −24 to −26 dBFS before the fade; Tension opens near −30 to −34 dBFS, builds to about −22 dBFS around the section-three peak, and recedes to −30 to −33 dBFS; Action opens near −30 to −35 dBFS, holds about −25 to −27 dBFS through the middle, and reaches about −24 to −25 dBFS in the coda. FFT band shares (20–120 / 120–500 / 500–2,000 / 2–6k / 6–16k Hz): Intimate 2.7 / 51.8 / 44.5 / 0.9 / 0.1%; Tension 29.5 / 34.3 / 20.7 / 6.2 / 6.3%; Action 19.9 / 26.2 / 44.0 / 5.1 / 3.2%. DC offsets are at most 0.00104 linear; stereo correlation is 0.941–0.961.
- **Blind pack (`tools/build_blind_pack.py` → `artifacts/prototype/blind_pack/`):** the builder now rejects cues shorter than 60 s or longer than 90 s through a shared `validate_cue_duration` helper, and records `allCuesWithinBlueprintDuration` and `blueprintDurationRangeSeconds: [60.0, 90.0]` in `answer_key.json`. Reviewer `START_HERE.md` is titled "three cue demos", gives 72–80 s clip lengths and a 3.8-minute total audio time with a 15–20 minute review plan; the private facilitator README states that the clips are the three full blueprint cue proof demos and that the action demo uses the four built lanes rather than the unbuilt hybrid lane. The seed `0x5EEDC0DE` mapping is unchanged: Tension → `clip_A`, Action → `clip_B`, Intimate → `clip_C`. The pack is 42 MB (three source cues plus three byte-identical reviewer clips; no zip duplicate).
- **Analyzer and regression test:** `tools/analyze_prototype.py` now enforces the cue proof contract inside `demo_renders`: exactly three `kind: "cue"` entries, each 60–90 s and unclipped, with RMS spread ≤ 1.0 dB. `gates.json` records `cueProofContract` (pass, 3 cues, spread 0.003 dB) and keeps `demo_renders` PASS with 5 demos (0 clipped) and unchanged gate totals. Added `tests/test_build_blind_pack.py` (2 unittest checks) covering the 60/90 s bounds and builder rejection of a short cue; both pass.
- **Docs and metadata:** `render_meta.json`, `gates.json`, `README.md`, this report, and `docs/work-log.md` were regenerated or updated.
- **Checks run:** release build of `film_prototype` and `film_core_tests`; `film_prototype render`; `tools/build_blind_pack.py` and `--check`; `python -m unittest discover -s tests -p 'test_*.py'` (2/2); `tools/analyze_prototype.py`; metadata, hash, playlist, form-schema, blindness and duration checks inside the pack validator. 166/166 existing C++ unit checks remain unchanged (no core code touched).
- **Limits:** no composer has listened to or scored the cues; no review results exist. The action demo is not a hybrid-lane demo because the Harmonic, Digital and Utility lanes are not built. The separate 12-cue scored proof remains open. The cues are matched by RMS, not LUFS or true-peak loudness (no loudness meter or limiter is built). Human listening and perceptual quality remain unverified.

## 11. Pass 8 record: instrument realism audit and upgrade (21 December 2026)

This pass audited the four built instrument models, implemented a physics-motivated realism upgrade using only code, added an isolated-note before/after probe suite, and regenerated every artifact. Full details, ranked defects, proxy limits and gate evidence are in [the realism audit](realism-audit.md).

- **Changes:** shared driven four-band body resonator (`src/core/body_resonator.h`); felt piano with up to 8 detuned stereo unison twins, velocity/felt hammer spectrum, raised-cosine contact envelope, soundboard body filter, soft hammer noise and damper-release noise; mallet with 18 modes including split doublets, velocity/hardness contact low-pass and attack, body filter and strike click; membrane with 8 split doublets, 16 ratios, velocity rolloff, shell body filter, sub-octave air-cavity mode, gliding modal bank, thump and click; plucked string with low-passed windowed excitation, velocity-dependent damping, pick/finger transient, tension glide, wooden body filter, and preserved clean-path bypass. The membrane thump and sub-octave cavity mode share a 2048-entry code-generated interpolated sine table (`src/core/sine_table.h`); the modal-bank glide retunes coefficients instead of using that table.
- **CPU work:** after the first 20-instance benchmark failed at 117–131%, hot paths were optimized without changing the model: SSE direct-form-I body bands, an AVX2/FMA four-mode `ModalBank::processSample` path with scalar fallback, shared sine table, and 6 piano twins for under-32-mode voices (8 for full voices). The final 20-instance average CPU is 79.06 / 79.87 / 88.31% of one core, passing the average-CPU gate; deadline misses remain, so `cpu_callback_deadlines` stays PARTIAL.
- **Tests and artifacts:** `testRealismFeatures()` raises C++ unit checks from 166 to **192/192** in release, ASan/UBSan and TSan. New standalone target `film_realism_probe` and `tools/audit_realism.py` produce `artifacts/prototype/realism_audit.json` and four dry before/after WAVs. All core checks, benchmarks, profile, renders, cues, blind pack and analyzer outputs were regenerated from final source.
- **Final results:** gate totals **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**. Callback deadline gate: 35 CPU-time and 35 wall-clock misses across the 10 gated scenarios; worst p99.9/budget 1.75× at 20 instances. Release canonical hash `0x5f1f9e465ba35aca`; cue RMS spread 0.849 dB; 0 clipped samples; blind pack `--check` passes.
- **Checks run:** release, ASan/UBSan and TSan builds (`-Werror`), 192/192 unit checks in all three, `film_prototype verify` in all three, three final `film_prototype bench` runs, `tools/collect_benchmark_runs.py`, `film_prototype profile`, `film_prototype render`, `film_realism_probe`, `tools/audit_realism.py`, `tools/analyze_prototype.py`, blind-pack build and `--check`, and the required single `freebuff-auditor` review.
- **Limits:** no listening test or composer ratings exist. The before/after numbers are objective proxies, not a measured 100× realism gain. The 24-hour and 30-minute real-time soaks were not run. Mallet/membrane stereo width was not widened. The action cue still uses only the four built prototype lanes.

## 12. Pass 9 record: callback-latency follow-up (21 December 2026)

This pass reduced remaining callback deadline misses in the 96 kHz piano and 20-instance runs without changing any realism model. Output is bit-identical to Pass 8: release canonical hash `0x5f1f9e465ba35aca`, steal-heavy `0x3302b8aa43361bd2`, preset recall `0x1554bfaa571f1880`, macro recall `0xecd4e9ae498bc817`; sanitizer/TSan hashes `0x1686d62ca39be130` and preset `0x986091df9fdd3393` as before. Existing WAVs, cues, probes, realism audit files and blind pack therefore remain valid, and blind-pack `--check` passes.

- **Changes:** `ModalBank::renderBlock` renders 256-sample blocks with up to three four-mode groups in AVX2/FMA registers (one pass per batch, scratch lane buffer, scalar tail), plus a dedicated register-blocked path for the six-mode twin bank; steady-state fast paths in felt piano, mallet, membrane and pluck keep voice/body state in locals (`BodyResonator::State`) with no attack/click/glide/release branches; the FDN reverb keeps its parameter/state arrays in locals for the sample loop with negligible (about 2%) gain.
- **Controlled A/B:** old vs new build on the same host measured median callback reductions of about 21–26% for 48 kHz and 96 kHz piano rows, 22% for 96-voice piano, 24% for pluck, and small gains for membrane/mallet; the 20-instance target median fell from 3,946 to about 3,400 µs. The temporary A/B harness is not committed; the shared VM remains noisy, so official evidence is the recorded benchmark/profile.
- **Recorded results (run 3 = `benchmark.json`):** 64-voice 32-mode 48 kHz piano 3.84%, 96-voice piano 6.48%, 64-voice 48-mode piano 4.80%, Hall 0.50%, 24 pluck 0.56%, whole subsets 8.72% / 10.16%. 96 kHz piano 7.87% with median 101.7 µs, p99.9 330 µs vs 1,333 µs budget, **0/1,125 misses** (three runs 7.97 / 7.72 / 7.87% and 1 / 0 / 0 misses; was 12/1,125). 20 instances: **70.03 / 68.52 / 66.57%** of one core (RTF 0.700 / 0.685 / 0.666), median 3,371 / 3,462 / 3,362 µs, misses 16/150, 8/150 and 9/150 (was 79.06 / 79.87 / 88.31% and 5 / 11 / 20 misses). Gated callback misses in the recorded run: **14 CPU-time and 14 wall-clock** (9/150 20-instance; 5/2,250 192 kHz piano; all other gated rows zero); worst p99.9/budget 1.41× at 20 instances (was 35/35 and 1.75×). Profile: interleaved target 72.17% (65.91 / 72.17 / 76.80, 9/150 misses), pooled 69.31% (0/3,000), lanes piano 52.21%, mallet 9.85%, membrane 18.89%, pluck 4.58%, Hall 13.01%, footprint 32.41 MiB.
- **Checks run:** release, ASan/UBSan and TSan builds (`-Werror`); 194/194 unit checks in all three, including the new `testBitExactFastPaths()` checks for `ModalBank::renderBlock` vs `processSample` (counts 1–48, frames 1–257) and `BodyResonator::processWith`/`restoreState` vs `process`; `film_prototype verify` in all three (release twice); three consecutive bench runs and `collect_benchmark_runs.py`; `film_prototype profile`; `tools/analyze_prototype.py`; blind-pack `--check`; single `freebuff-auditor` review, whose worthwhile findings (stale README hash wording, missing regression checks, variance disclosure, audit record) were fixed and re-checked.
- **Limits:** gate totals stay **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**, because the 30-minute real-time soak is still not run and shared-VM stalls remain (p99.9 spikes even in short reverb/pluck rows; repeated runs varied widely with host contention). The recorded triple is a quieter consecutive batch: rejected noisy batches showed 20-instance CPU from 61% to 90% with 0–49 misses, and a fresh audit-time batch gave 89.11% / 45 misses, 76.76% / 20 misses and 67.57% / 8 misses. Median CPU (about 20% lower) and the 96 kHz result are stable; 20-instance miss counts are dominated by host stalls. No listening test, no dedicated reference host. The 192 kHz row still has 5/2,250 misses and the stress row remains above one core on some runs.

## 13. Pass 10 record: preset realism Stages A–D and final evidence (22–24 December 2026)

This pass implemented [the preset-realism audit plan](preset-realism-audit.md) in four stages. Stage A added the preset-level probe (`film_preset_probe`, `tools/audit_preset_realism.py`) and corrected metrics, plus single-owner preset state (`f2d6d5e`). Stage B added `VelocityCurve`, base-relative macros, `LaneOptions`, neutral-default P1 voicing fields and `PresetInfo` metadata, and redesigned the three presets (`af97dd8`). Stage C committed the P1 model/space changes in seven steps (`7c6a13d`, `bc5bda2`, `1561c38`, `d1452dc`, `c497fba`, `7dd2720`, `5d54d68`) and was pushed to `main` (`af97dd8..5d54d68`). Stage D regenerated all evidence on branch `freebuff/7ac996a6e1268898d3cd7ffb`; those changes and this document are committed on the branch and not pushed.

**Stage A–C code changes:**
- **Presets/API:** `VelocityCurve` replaces velocity scaling with strict monotonicity through raw 1.0; seven macros are base-relative with neutral 0.5 bit-exact; `LaneOptions` (`enabled`, `trimGain`, `reverbSend`); neutral-default voicing fields with read-only `PresetInfo`; redesigned Felt Hall / Intimate Felt / Bright Meantone (piano-led trims, shorter Intimate decay, Bright Plate with raised input/early level); single-owner `basePreset_` and clamped reverb comparison.
- **Pluck:** high-passed (280 Hz) dry stereo radiation from the post-body signal with opposite L/R signs (`1.60 * spread` final gain).
- **Mallet/membrane:** `ModalBank` split side outputs (`processSampleSplit`, `setSideGains`); mallet signed strike comb, partner-mode doublets and symmetric mono-neutral side gains (`±2.40 * spread`); membrane 16 verified Bessel-zero ratios (8 non-radial doublets, radial modes unsplit; partner weight `weight * 0.85`; side gains `±3.40 * spread`); calibrated mallet (`1.085`) and membrane (`1.15`) gains.
- **Reverb:** `earlyLevel`, `earlyPattern`, `stereoInput` fields (legacy path bit-exact at `earlyLevel = 0`); procedural early-reflection taps (Room pattern 1, Hall pattern 2, Plate pattern 3); stereo mid/side input with side pre-delay clamped to 40 ms; distinct prime delay tables; Room/Hall/Plate early levels 0.55/0.32/0.18, all stereo input, Plate output gain 0.96.
- **Piano:** second `twinBody_` resonator routed on the twin bank; optional octave stretch defaulting to 0 cent (tested at 0 and 12 cent).
- **Tests:** `film_core_tests` grew from 194 to **258** checks, covering preset dynamics/macros/identity, dry stereo, mono-neutral doublets, early reflections, stereo direction, Bessel ratio/radial checks, pre-delay clamp, optional stretch and legacy exactness.

**Stage D checks and determinism:** release, ASan/UBSan and TSan builds compile clean with `-Werror`. `film_core_tests` passes **258/258** in all three; blind-pack unittests pass 2/2; `film_prototype verify` passes all core checks in all three builds (release twice).

| Hash | Release | ASan/UBSan and TSan |
|---|---|---|
| Canonical | `0xedb706c479baf410` (both release processes) | `0xc525904d349491a5` |
| Extreme buffers 1/7/17/1024/4096 | `0xfcab1e3255f85abb` | `0x4340565a6576d6a9` |
| Steal sweep (18 steals) | `0x55eda773758aa898` | `0xcbd6937cb78da7ef` |
| Preset recall | `0x474b05f06a6b9603` | `0x8f16a0291813719c` |
| Macro recall | `0x0d88d3a60d23f0be` | `0x6fbd0e9f41400122` |

Sanitizer/TSan hashes differ from release because those builds omit `-march=native`; the allocation hook is compiled out there. In release: 0 render allocations over 3 s; sample rates 44.1/48/96/192 kHz finite and reverb silent after reset; 200 notes/s burst peak 1.741 with 1,548 steals; 10,000-note soak renders 52 s in 4.258 s wall (128.88 s ASan, 171.58 s TSan) with 7,428 steals, peak 1.864, RSS growth +0.129 MB (+0.102 ASan, +0.023 TSan), 0 non-finite; bends+presets stress peak 1.807 with 0 allocations, 0 non-finite, 1,540 steals; polyphonic retune live worst 0.0002253 cent, tuned worst 7.089e-05 cent, bend worst 7.819e-05 cent (pre-bend 0.00416 cent).

**Probes, IRs, transitions:** clean-path THD+N modal 0.00976% (30 Hz) and waveguide 0.00511% (1 kHz); modal T60 worst deviation 0.00424%; microtuning 0.00013 cent. Reverb IRs: Room/Plate/Hall config RT60 0.62/1.55/2.70 s, measured 0.5375/1.3566/2.3377 s (−13.3/−12.47/−13.42%), EDC R² 0.99885/0.99900/0.99929, stereo correlation 0.0112/0.0104/0.0246, mono fold-down −2.96/−2.97/−2.90 dB; IR peaks 0.1017/0.06027/0.05752; last-second tail peak 4.2e-17/2.7e-13/9.2e-12. Transitions: dry peak 0.5125, RMS −17.55 dBFS, strongest ≥ 2 kHz bin after lead-in −86.12 dBFS at t = 2.317 s, ≥ 4 kHz −105.84; wet peak 0.5861, RMS −17.83 dBFS, −85.55 dBFS at t = 13.873 s, ≥ 4 kHz −107.50; overall −84.49 dBFS in both; 167 gain changes and 0/250 dry vs 250/250 wet config swaps.

**Profile and load (`profile.json`, `core_checks*.json`):** interleaved CPU target 69.6% (68.5 / 69.6 / 71.87, 3/150 misses), pooled target 62.52% (0/3,000), interleaved stress 101% (97.2 / 101 / 108.8, 42/150), pooled stress 92.39% (0/3,000); lanes piano 60.24%, mallet 5.788%, membrane 11.63%, pluck 4.764%, Hall 14.84%. Footprint target 1,773,860 B (33.83 MiB for 20 instances; piano 264,360, mallet 58,840, membrane 60,640, pluck 631,160, reverb 470,740, note stacks 288,120), stress engine 1,947,076 B. Idle RSS 8.72656 MB, engine delta 4.82031 MB; 300 preset loads mean 0.01668 ms (max 0.0746 ms); config switch mean 0.01006 ms.

**Benchmarks (three consecutive runs; run 3 = `benchmark.json`):**

| Run | 20-instance target CPU | Target misses | 56-voice stress CPU | Stress misses |
|---|---:|---:|---:|---:|
| 1 | 66.07% | 6/150 | 86.97% | 2/150 |
| 2 | 63.41% | 0/150 | 85.18% | 1/150 |
| 3 | 62.92% | 0/150 | 91.57% | 20/150 |

Run 3: 20-instance median 3,335 µs, p99.9 3,690 µs, budget 5,333 µs, RTF 0.629. Gated callback misses in run 3 are 2 CPU-time and 2 wall-clock across the 10 gated scenarios (`piano64_32m_96k_b128` 1/1,125 and `piano64_32m_192k_b128` 1/2,250, each CPU and wall); worst p99.9/budget 0.69× at 20 instances. Recorded single rows (run 3): 64 piano 32-mode 48 kHz/128 4.98% / 124.6 µs median / 567.9 µs p99.9 / 0 misses; 96 piano 32-mode 48 kHz 7.42% / 187.2 µs / 948.9 µs / 0 misses; 64 piano 48-mode 0/750; Hall 0.54%; 24 pluck 0.58%; whole 64-voice 7.14%; whole 96-voice 9.57%; 44.1 kHz 4.55%; 64 piano 96 kHz 9.84% / 124.5 µs / 219.2 µs / 1 miss; 64 piano 192 kHz 19.66% / 124.4 µs / 269.6 µs / 1 miss; mallet 1.04%; membrane 1.91%; pluck 0.79%. Buffer sweep 64/128/256/512 on 64 piano: 4.99 / 4.98 / 5.50 / 4.90%, 0 misses. No 30-minute real-time soak; shared-VM stalls remain the main miss source.

**Preset-realism audit (`preset_realism_audit.json`):** self-checks pass; Stage B checks pass (strict dynamics growth to raw 1.0 including 0.8→1.0; all seven macros over all presets; all 3 preset pairs differ in 4 dimensions). Stage C checks:

| Check | Result |
|---|---|
| Dry stereo | max correlation 0.9865 (Felt Hall membrane; limit < 0.99), min mono fold 0.8328 (Bright Meantone pluck; limit ≥ 0.5) |
| Spaces (Room / Plate / Hall) | first arrival 5.0 / 3.5 / 36.0 ms; early fraction 0.0775 / 0.0212 / 0.0; mono fold 0.7008 / 0.7067 / 0.7098; L/R direction ratio 0.825 / 0.850 / 0.814; delay tables distinct |
| Tuning | calibration A4 440.0 Hz (~0 cent, error ≤ 2e-7 cent); full-preset diagnostic −0.50064 / −0.07688 / −0.13916 cent (preset 0 beating just outside ±0.5, ungated) |
| Levels | worst dry −0.7376 dB (Intimate mallet; tolerance 1.0 dB); worst wet −1.3414 dB (Bright piano; tolerance 1.5 dB) |
| T60 fits | min early R² 0.8039 (Hall mallet), min late R² 0.9411; Intimate shorter than Hall (piano C4 hard: 4.015 s vs 6.675 s late) |

**Gates (`gates.json`):** **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN (`soak_24h`, `cpu_global_xrun_soak`), 2 NOT APPLICABLE (aliasing, loudness_and_mono)**. Gates and statuses were not loosened.

**Regenerated isolated-note realism audit (`realism_audit.json`):** mallet attack proxy 0.25 ms (previously 2.25 ms; signed strike comb reweights modes at the 1 ms RMS resolution) and mallet isolated stereo width 0.0118 (the isolated probe uses default `stereoSpread = 0`); membrane low-mid body share 0.0924 (was 0.066), partial count 7 (was 6), membrane glide 33.997 cents; piano width 0.0787 / 0.0790 and ripple 0.277 / 0.282; pluck early2 0.2925 / 0.3509 and glide 3.112 / 3.142. These remain objective proxies, not a listening test.

**Cues and blind pack:** cue durations 80.45 / 74.30 / 72.45 s with 291 / 895 / 1,591 notes; peaks −6.06 / −3.35 / −6.72 dBFS; RMS −24.82 / −25.43 / −25.76 dBFS (spread 0.9398 dB, limit ≤ 1.0 dB); 0 clipped samples. Instrument demos: felt peak −9.88 / RMS −28.65 dBFS, modal peak −8.24 / RMS −30.34 dBFS. The blind pack was rebuilt and `--check` passes; seed `0x5EEDC0DE` mapping is unchanged (Tension → `clip_A`, Action → `clip_B`, Intimate → `clip_C`). The 174 MB of float32 preset-probe WAVs in `artifacts/prototype/preset_realism/` are git-ignored; `preset_realism_probe.json` and `preset_realism_audit.json` are tracked.

**Limits:** no listening test or composer ratings exist. The 24-hour and 30-minute real-time soaks were not run; shared-VM stalls still dominate deadline misses. Preset 0's full-preset A4 diagnostic reads −0.50064 cent (just outside ±0.5) because of beating; only the isolated calibration probe is gated. The non-radial isolated mallet/membrane width is only exercised in presets because the isolated probe uses `stereoSpread = 0`. No P2 playability work was started; the hybrid lanes, plug-in shell, factory library and serialization remain unbuilt. **Audit:** one read-only `freebuff-auditor` review checked Stage D. Its worthwhile findings — stale unmarked §4.1–§4.6 tables, the max dry-stereo correlation misreported as 0.9857/Hall mallet (actual 0.9865/Felt Hall membrane), a mislabelled 96 kHz piano row, eight `NaN` values in `realism_audit.json`, the ignored raw preset-probe JSON, and a premature audit claim — were fixed and rechecked as recorded in the work log.
