# Feasibility prototype report

**Date:** 21 December 2026

**Scope:** 6–8 week feasibility prototype from [the blueprint](film-scoring-synth-blueprint.md): felt piano, modal mallet/membrane, waveguide pluck, 16-line algorithmic reverb, offline C++20 harness, CPU and repeatability measurements, the optimization and clean-path work of the previous pass, and the current gate-closing pass: fixed built-in microtuning tables, live polyphonic retuning, engine-level per-note pitch-bend events, a minimal 3-preset/7-macro layer with smoothed transitions, and extended transitions, stress, memory/load and TSan evidence.

**What this is not:** a plugin, a UI, a factory preset library, or a musical acceptance test. No JUCE/VST3/AU code, factory preset library or serialization format, MIDI/MPE input parser, keyswitch articulation system, hybrid lanes, limiter, or composer listening tests exist yet. The built preset/macro layer is a minimal prototype (3 presets, 7 macros), and tuning uses three fixed built-in tables (`.scl`/`.kbm` import is not built).

## 1. Summary

The pure-code DSP core is built and runs offline with no audio allocations on the render path in the release build. The measured single-instance CPU targets pass with wide margin (run 3: 64 piano voices 4.35% of one core, 96 piano voices 6.53%, Hall reverb 0.43%, built-lane whole subset 6.42–8.59%). Renders are bit-identical across buffer sizes from 1 to 4096 samples, across fresh instances, across a steal-heavy render, across preset and macro recall from different histories, and across separate runs of the same binary. The default path is unchanged: the canonical hash remains `0x18ab42a1eedcf3b4`.

The previous pass closed the 20-instance host-block CPU target and the waveguide clean-path probe, leaving 13 PASS and 6 PARTIAL gates. This pass closes five of those PARTIAL gates on their measured prototype scope; the gate counts are now **18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**:

- **Tuning (PASS):** the two fixed microtuning tables (quarter-comma meantone, five-limit just, A4 = 440 Hz) are measured on the rendered felt-piano fundamental; worst error is **0.00015 cent**. Live polyphonic retuning of a held four-note piano chord has worst shift error **0.0002225 cent**, and tuned piano/pluck notes are within **8.233e-05 cent**. Engine-level per-note ±48-semitone bend events track within **8.097e-05 cent** on the single-mode piano C4 tracking check. Mallet and membrane accept tuned notes and stay finite; their pitch under retuning is not separately measured.
- **Transitions (PASS):** 1,000 randomized events on a phase-continuous 1 kHz dry diagnostic tone — 250 steals, 250 mutes, 250 articulation switches and 250 preset master-gain loads, using 5/8/8/10 ms raised-cosine fades — produce a strongest STFT bin at or above 2 kHz of **−84.48 dBFS overall** (initial 5 ms attack; limit −70 dBFS) and **−85.50 dBFS after the 10 ms lead-in** (worst transition frame t = 19.42 s, 2,000 Hz), with 0 ghost overwrites. Preset-load coverage is limited to the built presets' master-gain ramp on the dry tone; the engine's reverb/config/timbre swap path is not in the splatter probe.
- **Determinism (PASS):** preset recall from different prior histories is sample-identical (`0x3ae1eb1505dc9ab3`), macro recall applies the same macro values in different orders after different histories identically (`0xbba17e395882313c`), and a second separate release process reproduces both hashes. The built preset layer has 3 presets and 7 macros; there is no factory preset library, UI, or serialization format.
- **Memory and load (PASS):** idle process RSS is 7.94 MB, engine delta 3.88 MB, RSS growth is 0.129 MB over the 10,000-note/52 s soak, and the release render path allocates nothing. Three hundred preset loads average **0.0191 ms** (max **0.0423 ms**) of control-thread apply time against the 100 ms limit, followed by an approximately 10 ms audio crossfade.
- **Stress (PASS, prototype scope):** 1,600 notes, 1,600 bend events and 499 preset/macro control changes run in 10 s with 0 non-finite samples and 0 allocations. `film_core_tests` passes **150/150** checks in release, ASan/UBSan and TSan builds, and all core checks pass in ASan/UBSan and TSan.
- **20-instance target (already PASS):** across three consecutive runs the 42-voice/instance target used **56.49%, 50.02% and 46.70%** of one core (RTF 0.565/0.500/0.467) with **0/450 host blocks over budget**; p99.9 host blocks were 3,448/2,776/2,641 µs against a 5,333 µs budget. The 56-voice fleet is kept as an informational stress row (75.65%/69.49%/75.26%, with 0/0/8 host-block misses).
- **Remaining PARTIAL — callback deadlines:** the recorded run has 0 CPU-time and 0 wall-clock misses across the 10 gated scenarios (worst p99.9/budget 0.50×), but the 30-minute real-time xrun soak was not run, the informational 56-voice stress row had 8/150 misses in run 3, and the 192 kHz row had 10/2,250 misses in run 1 on this shared 2-vCPU VM.

**Repository status:** pull request #1 is merged into `main` at commit `55afa9a` (fast-forward), so `main` holds all work through that commit. This pass's work is on branch `freebuff/1548a497198166705101fd18` and is submitted as a follow-up pull request into `main`; it is not merged when this report was written.

Gate results from the automated analysis (`artifacts/prototype/gates.json`):

| Status | Count |
|---|---:|
| PASS | 18 |
| PARTIAL | 1 |
| FAIL | 0 |
| NOT RUN | 2 |
| NOT APPLICABLE | 2 |

The 18 PASS entries are clean-path distortion, tuning, physical-model stability, stress, transitions, determinism, seven single-instance CPU throughput targets, the 20-instance target, the informational rate/buffer matrix, memory and load, unit tests, and demo renders. The single PARTIAL is callback deadlines. PARTIAL means only part of the gate was built, tested, or reliably met. The core sound-quality claims (organic proof, cue proof, blind composer reviews) have **not** been tested. Music is in the ear of the listener; numbers here only show that the models are stable, tuned, clean on the measured paths, deterministic on the built feature set, and mostly affordable.

## 2. What was built

All code is dependency-free C++20 in `src/core`, with an offline standalone harness in `src/standalone`. The pure-code rule holds: the engine reads no samples, impulse responses, or audio files. WAV files under `artifacts/prototype/` are outputs.

| Component | Files | What it does |
|---|---|---|
| Modal bank | `src/core/modal_bank.h/.cpp` | Double-precision state-space modal resonators (up to 48 modes per voice), rejects modes at or above 0.45·sample rate. State-preserving live retune keeps per-mode decay/amplitude arrays (`decayR_`, `amplitude_`) and applies a clamped pitch ratio (`maxPitchRatio`). |
| Tuning | `src/core/tuning.h/.cpp` | Three fixed built-in tables (12-TET, quarter-comma meantone, five-limit just), A4 = 440 Hz, cent offsets, frequency ratios and ratios-per-note. `.scl`/`.kbm` import is not built. |
| Presets and macros | `src/core/preset.h/.cpp` | `EnginePreset` snapshot, three built presets (`Felt Hall`, `Intimate Felt`, `Bright Meantone`), seven macros (`Dynamics`, `Timbre`, `Air`, `Motion`, `Space`, `Width`, `Weight`; 0.5 neutral), pure deterministic macro mapping and reverb-config comparison. No factory library, UI, or serialization format. |
| Felt piano | `src/core/felt_piano.h/.cpp` | 32 modes by default (48 optional), exact f0 anchor, stiff-string partial stretch, felt hammer spectrum, soft hammer noise with 0.8 ms raised-cosine onset; start/live absolute pitch ratio for retuning and per-note bends, and `decayScale` support for presets. |
| Modal percussion | `src/core/percussion.h/.cpp` | `MalletVoice` (struck bar/bell-like tone) and `MembraneVoice` (timpani-style drum) on the modal bank. The membrane thump uses a real downward pitch glide (3% fall over ~30 ms), a fast polynomial sine, early stop, and a filtered noise click; both voices accept start/live pitch ratios (membrane thump scales with pitch). |
| Waveguide pluck | `src/core/plucked_string.h/.cpp` | Delay-line string with phase-calibrated first-order all-pass fractional delay, comb-shaped noise excitation, pitch-adaptive damping, loop gain clamped below 1, pitch-sized active ring, retained ring capacity, 8 ghost slots, and a clean-path probe mode. Live pitch changes grow the logical ring within retained capacity and shift old history behind `writePos_` so loop wrap stays continuous; bends clamp to the retained ring. |
| Reverb | `src/core/fdn16.h/.cpp` | 16-line Householder feedback delay network, 4 all-pass diffusers, pre-delay, high-pass filter, LFO delay modulation, Room/Plate/Hall configurations, orthogonal sign patterns, padded 64-byte-multiple (16-float), non-power-of-two line stride, and low/high base-delay bounds (effective delay in [2, stride-2]) with a prepare-time cap and defensive read clamp. |
| Voice/engine layer | `src/core/poly_instrument.h`, `src/core/engine.h/.cpp` | Steal released voices first, then quietest; 5 ms raised-cosine ghost fade; tails below −100 dBFS free voices; absolute-frame event scheduling; sample-by-sample DSP; shared reverb bus; lanes render to internal dry scratch so pre-filled caller buffers are summed into, not fed through the reverb; footprint accounting. Base/active `EnginePreset` snapshots; `applyPreset`/`setMacro` with 10 ms raised-cosine gain/wet/width/motion ramps and wet-fade-then-swap reverb config changes; live tuning-table retune of held voices; per-note pitch-bend events (type 2) per lane+MIDI clamped to ±48 semitones; released tails keep their pitch; `reset()` applies a pending reverb swap and snaps ramps. |
| Render/harness support | `src/core/wav.h/.cpp`, `src/core/alloc_tracker.h/.cpp`, `src/core/dsp_util.h`, `src/core/test_tone_voice.h`, `src/standalone/*` | PCM16 and float32 WAV writers, release-only allocation counter, fast polynomial sine, diagnostic test-tone voice, and `render`, `verify`, `bench`, and `profile` commands. Probes include 12-TET tuning, two-table microtuning, modal T60, modal and waveguide clean path, and the 1,000-event transitions mix; `verify` adds polyphonic retune, bend tracking, rapid stress and preset/macro recall checks; `bench` reports preset-load timing. |
| Tests/analysis | `tests/core_tests.cpp`, `tools/analyze_prototype.py`, `tools/collect_benchmark_runs.py` | 150 C++ unit checks (JSON artifact support); Python/numpy analysis of probes and benchmark JSON, including microtuning, transition-mix splatter analysis, waveguide clean-path analysis, preset-recall and stress checks, TSan artifacts, and multi-run 20-instance summaries; collector that combines three consecutive bench runs into `benchmark.json`/`benchmark_runs.json`. |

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
./build/film_prototype bench /tmp/bench_r1.json
./build/film_prototype bench /tmp/bench_r2.json
./build/film_prototype bench /tmp/bench_r3.json
.venv/bin/python tools/collect_benchmark_runs.py /tmp/bench_r1.json /tmp/bench_r2.json /tmp/bench_r3.json
.venv/bin/python tools/analyze_prototype.py                    # -> gates.json
```

`film_prototype bench` writes one file per process. `collect_benchmark_runs.py` copies run 3 to `artifacts/prototype/benchmark.json` and writes selected rows from all three runs to `artifacts/prototype/benchmark_runs.json`. The analyzer requires at least three consecutive runs, all at or below 100% CPU with 840 active voices, and run 3 matching `benchmark.json`, before it accepts the 20-instance average-CPU pass.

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

The gate list follows blueprint section 12.1 and the provisional CPU targets in section 10.6. PARTIAL means only part of the gate was built, tested, or reliably met; NOT RUN means no measurement; NOT APPLICABLE means the gate targets features outside this prototype.

| Gate | Status | Result |
|---|---|---|
| Aliasing | **NOT APPLICABLE** | Targets Harmonic/Digital oscillator modes and nonlinear FX, none built. The modal bank rejects partials at or above 0.45·sample rate by construction. |
| Clean-path distortion | **PASS** | Built clean voice paths only: modal worst THD+N 0.00976% (30 Hz), waveguide worst 0.00511% (1 kHz), limit < 0.1% at −12 dBFS from 30 Hz to 12 kHz. Hybrid/digital/FX/master paths unbuilt. |
| Tuning | **PASS** | 12-TET: piano worst 0.0046 cent, A4 = 440.0000 Hz, pluck worst 0.0036 cent (limit ±0.5 cent). Microtuning probe (two fixed tables) worst 0.00015 cent. Live polyphonic retune of a held four-note piano chord worst 0.0002225 cent; tuned piano/pluck notes worst 8.233e-05 cent; mallet/membrane tuned-note acceptance finite-only. `.scl`/`.kbm` import unbuilt. |
| Physical-model stability | **PASS** | Modal T60 within 0.0042% (limit 5%); waveguide loop gain in (0.5, 1.0) for 1,536 cases and below the safety clamp for MIDI 0–127; tails below −100 dBFS free voices; finite at 44.1/48/96/192 kHz; DC negligible. |
| 24-hour soak | **NOT RUN** | Not run; a 52-second dense soak passed in release, ASan/UBSan and TSan builds. |
| Stress | **PASS** (prototype scope) | 1,600-note 200 notes/s burst, repeated same-note overlap, 1–4096-sample buffers, ±48-semitone per-note bend events (tracking worst 8.097e-05 cent on a single-mode piano C4; pluck finite-only), rapid preset/macro stress (1,600 notes + 1,600 bends + 499 control changes in 10 s, peak 2.196, 0 non-finite, 0 allocations, 1,540 steals), release zero-allocation proof, 150/150 unit checks and all core checks clean under ASan/UBSan and TSan. Controls are serialized on one thread (TSan clean does not prove cross-thread safety); host xruns remain unverified; zero-allocation proof is release-only. |
| Transitions | **PASS** (dry probe scope) | 1,000 randomized events on a dry 1 kHz tone: 250 steals (5 ms ghost fade), 250 mutes (8 ms fade out, 2 ms hold, 8 ms in), 250 articulation switches (8 ms ramp 1.0↔0.6), 250 preset master-gain loads (real outputGain 1.0/0.85/1.10 cycled, 10 ms raised-cosine; all 250 change gain); 0 ghost overwrites; strongest bin ≥ 2 kHz −84.48 dBFS overall (initial attack) and −85.50 dBFS after the 10 ms lead-in (limit −70 dBFS). Preset-load splatter coverage is the master-gain ramp only; reverb/config/timbre swaps are not splatter-measured; articulation switches are diagnostic tone ramps, not a keyswitch system. |
| Determinism | **PASS** | Sample-identical at buffers 1, 7, 17, 64, 128, 256, 512, 1024, 4096; fresh instances identical; steal-heavy sweep (18 steals) identical; canonical hash `0x18ab42a1eedcf3b4` reproduced by two separate release processes. Preset recall from different histories (`0x3ae1eb1505dc9ab3`) and macro recall (`0xbba17e395882313c`) are sample-identical and reproduced by the second process. Built preset layer: 3 presets, 7 macros; no factory library/UI/serialization. |
| CPU: 64 piano voices, 32 modes, 48 kHz/128 | **PASS** | 4.35% of one core (target ≤ 35%). |
| CPU: 96 piano voices, 32 modes, 48 kHz/128 | **PASS** | 6.53% (target ≤ 45%). |
| CPU: 64 piano voices, 48 modes, 48 kHz/128 | **PASS** | 7.06% (target ≤ 45%). |
| CPU: Hall reverb bus, 48 kHz/128 | **PASS** | 0.43% (target ≤ 10%). |
| CPU: 24 pluck voices, 48 kHz/128 | **PASS** | 0.41% (target ≤ 30%). |
| CPU: whole instance, 64 piano + 48 percussion/pluck + Hall, 48 kHz/128 | **PASS** | 6.42% (target ≤ 60%). |
| CPU: whole instance, 96 piano + 48 percussion/pluck + Hall, 48 kHz/128 | **PASS** | 8.59% (target ≤ 60%). |
| CPU: 20 instances at 256 samples | **PASS** | Target 42 voices/instance (840 active voices): 56.49% / 50.02% / 46.70% of one core across three consecutive runs (RTF 0.565/0.500/0.467); 0/450 host blocks over budget; p99.9 3,448/2,776/2,641 µs against the 5,333 µs budget. |
| CPU: callback deadlines | **PARTIAL** | Recorded run: 0 CPU-time and 0 wall-clock misses across the 10 gated scenarios (seven single-instance rows, 96 kHz and 192 kHz piano at 128, and the 20-instance host-block row); worst p99.9/budget 0.50× (`twenty_instances_b256`, 2,641 µs vs 5,533 µs). Outside the 10 gated rows, the 56-voice stress row missed 8/150 in run 3; the 192 kHz piano row missed 10/2,250 in run 1 (0 in run 3), and the 112-voice whole-subset row missed 2/563 in run 1. No 30-minute real-time soak; host xruns unverified. |
| CPU: 30-minute real-time xrun soak | **NOT RUN** | Not run; an unpaced offline loop cannot prove host real-time behaviour. |
| CPU: rate/buffer matrix | **PASS** | Informational; sweep rows at 44.1/48/96/192 kHz and buffers 64–512; deadline misses are disclosed in the matrix notes and §5.4. |
| Memory and load | **PASS** | Idle RSS 7.94 MB (< 250 MB); engine delta 3.88 MB; 0 render allocations in the release build (release-only proof); 10,000-note soak growth 0.129 MB (limit +5 MB). Preset load: 300 loads mean 0.0191 ms, max 0.0423 ms control-thread apply time (< 100 ms), plus ~10 ms audio crossfade; reverb config switch mean 0.0046 ms (informational). No factory preset library or serialization file-load path. |
| Loudness and mono | **NOT APPLICABLE** | No factory preset library, limiter, sub bus, or master chain exist to audit yet; the three built prototype presets and the reverb IR mono/fold-down and demo level statistics are informational only. |
| C++ unit tests | **PASS** | 150/150 checks in release, ASan/UBSan and TSan builds; sanitizer and TSan core checks pass. Gate reads the release/sanitizer/TSan unit JSON and the sanitizer/TSan core checks. |
| Demo renders | **PASS** | Both demos render to 16-bit stereo WAV with 0 clipped samples and sensible headroom. |

### 4.1 Tuning detail

Probes are 48 kHz, 16-bit WAV files. Piano fundamental tuning is measured from zero crossings; pluck tuning uses FFT interpolation around the expected frequency.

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
- **Waveguide clean path (built in the previous pass):** `probe_clean_path_waveguide.wav` (PCM16, 48 kHz, 14.5 s) drives a diagnostic steady-state sine at −12 dBFS through the real loop DSP: integer delay read, first-order all-pass fractional delay, damping filter, and loop gain. It bypasses noise excitation, pick position, pan, and envelopes. Each segment uses a 20 ms drive ramp, 2.3 s of drive, and a 0.5 s release with T60 = 1 s; analysis uses the plateau from 1.8 s to 2.2 s after segment start. The diagnostic source uses the C library `std::sin`, so this tests the loop DSP, not the production oscillator, noise, exciter, or hybrid/FX/master paths.

| Frequency | Waveguide THD+N | Waveguide level | Harmonic-only (separable bins) | Notes |
|---:|---:|---:|---:|---|
| 30 Hz | 0.00490% (−86.19 dB) | −12.0412 dBFS | 0.00043% | Level error < 0.001 dB |
| 100 Hz | 0.00499% | −12.0412 dBFS | 0.00070% | Plateau |
| 1,000 Hz | 0.00511% (−85.84 dB) | −12.0412 dBFS | 0.00341% | Worst waveguide case |
| 5,000 Hz | 0.00499% | −12.0412 dBFS | 0.00040% | Plateau |
| 12,000 Hz | 1.22 × 10⁻¹⁰% (−238 dB) | −12.0420 dBFS | Not separable | 4 samples/cycle; harmonics fold into the fundamental; residual ≈ 2 × 10⁻¹³ |

The 12 kHz segment runs at 4 samples per cycle, so no harmonic bins exist below 0.45·sample rate; the analyzer marks harmonic-only distortion as `null` / not separable instead of reporting zero. Maximum measured level error across waveguide segments is 0.0008 dB. This closes the gate for the two built clean voice paths only.

### 4.3 Reverb measurements

The 16-line FDN was measured from generated impulse responses (float32 WAV): Room 4 s, Plate 6.5 s, Hall 9 s. Broadband RT60 is the fit of the Schroeder energy-decay curve between −5 and −35 dB; per-band RT60 uses raised-cosine band filters with 4× zero-padding. The padded line stride introduced in the optimization pass was verified to leave the impulse responses unchanged; reverb IR numbers are unchanged in this pass.

| Config | Designed loop RT60 | Low band 60–250 Hz | 250–500 Hz | 500–2000 Hz | 2000–8000 Hz | 8000–16000 Hz | Broadband RT60 | EDC fit R² |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Room | 0.90 s | 0.91 s | 0.87 s | 0.83 s | 0.63 s | 0.28 s | 0.79 s (−12.5%) | 0.9986 |
| Plate | 1.70 s | 1.73 s | 1.68 s | 1.56 s | 1.23 s | 0.51 s | 1.48 s (−13.0%) | 0.9990 |
| Hall | 3.00 s | 2.99 s | 2.90 s | 2.64 s | 1.89 s | 0.65 s | 2.60 s (−13.3%) | 0.9993 |

The low bands match the configured decay within about 3%. High frequencies decay faster because of designed damping, so broadband RT60 is 12–13% shorter than the low-band value. The blueprint sets no separate numeric reverb RT60 tolerance. Measured stereo correlation is 0.04 (Room), 0.07 (Plate), 0.02 (Hall); mono fold-down RMS loss is −2.85, −2.73, −2.92 dB. Last-second tail peaks are 1.5e-12, 2.1e-12, and 7.7e-11, consistent with the tail-flushing checks.

These are raw IR numbers, not a loudness/mono gate pass: the prototype has no factory preset library, limiter, or 120 Hz mono-bass crossover.

**Known limitation (unchanged this pass):** the FDN modulation uses a 2048-entry sine-table lookup without interpolation. A steady Hall reverb of a 1 kHz tone has content at or above 2 kHz up to −76.7 dBFS, and transition sidebands routed through the reverb measured −60.5 dBFS in a diagnostic experiment. This is why the transitions probe stays dry. Clean-path probes bypass the reverb, so the clean-path gate is unaffected; the reverb path is not claimed to be sideband-free. Interpolating the LFO is a possible future improvement and would change FDN output and hashes.

### 4.4 Transitions

The transition probe renders a phase-continuous 1 kHz dry diagnostic tone at −12 dBFS and applies 1,000 randomized events over 27.32 s through `TestToneInstrument` plus a harness master-gain ramp: **250 steals**, **250 mutes**, **250 articulation switches**, and **250 preset master-gain loads**.

- **Steals:** the replacement tone fades in over 5 ms with a raised-cosine curve complementary to the ghost voice's 5 ms fade-out and starts at the phase that matches absolute time.
- **Mutes:** an 8 ms raised-cosine fade to zero, a 2 ms hold, and an 8 ms raised-cosine fade back to the current articulation level.
- **Articulation switches:** an 8 ms raised-cosine tone-level ramp between 1.0 and 0.6. This is a diagnostic level ramp, not a keyswitch articulation system.
- **Preset loads:** the real built presets' master `outputGain` values (1.0, 0.85 and 1.10, cycled) are applied as 10 ms raised-cosine ramps; all 250 preset loads change the gain.

Splatter is measured with short-time analysis: 10 ms Hann frames, 2.5 ms hop, per-frame amplitude spectrum, strongest bin at or above 2 kHz. A single FFT over the whole record is not valid for short transients because it dilutes their amplitude by the ratio of transient length to record length.

| Measurement | Value | Limit |
|---|---:|---:|
| Events (steals / mutes / articulation / preset loads) | 250 / 250 / 250 / 250 (1,000 total; 250 preset gain changes) | — |
| Ghost overwrites | 0 | — |
| Fades | 5 / 8 / 8 / 10 ms | 5–10 ms |
| Fundamental band peak | −11.21 dBFS | — |
| Strongest STFT bin ≥ 2 kHz (overall) | −84.48 dBFS (t = 0.005 s, 2,100 Hz; initial attack) | ≤ −70 dBFS |
| Strongest STFT bin ≥ 2 kHz after the 10 ms lead-in | −85.50 dBFS (t = 19.42 s, 2,000 Hz; worst transition frame) | ≤ −70 dBFS |
| Strongest STFT bin ≥ 4 kHz | −102.80 dBFS | — |
| Strongest STFT bin ≥ 8 kHz | −102.80 dBFS | — |
| Short-time frames analysed | 10,924 | — |

**Scope caveat:** the probe is dry and preset-load splatter coverage is limited to the built presets' master-gain ramp. The engine's preset reverb/config/timbre swap path is not in the splatter probe: the FDN's modulated wet path adds its own content at or above 2 kHz (measured up to −76.7 dBFS steady for Hall, and transition sidebands through the reverb measured at −60.5 dBFS in a diagnostic experiment). Preset recall, rapid preset/macro robustness and zero allocations on that path are checked under determinism and stress; the wet-fade-before-config-swap design itself is not splatter-measured. The transitions gate closes on the measured dry-tone scope shown here. The probe is PCM16.

### 4.5 Determinism and render repeatability

| Check | Value | Result |
|---|---|---|
| Dense score at buffers 64, 128, 256, 512 | All hashes `0x18ab42a1eedcf3b4`; max difference 0 | Sample-identical |
| Extreme buffers 1, 7, 17, 1024, 4096 | All hashes `0x8779dc4df166d27a`; max difference 0 | Sample-identical |
| Two fresh engine instances, same events | Hash A = Hash B = `0x18ab42a1eedcf3b4`; max absolute difference 0 | Sample-identical |
| Steal-heavy sweep (piano 8 + 4/4/4 percussion voices, Hall reverb; 18 steals) at buffers 1, 7, 64, 128, 256, 512, 1024 | All hashes `0xc88b12d1f85508a0`; max difference 0 at every buffer | Sample-identical |
| Separate `verify` processes | Both reported canonical hash `0x18ab42a1eedcf3b4` (`core_checks.json`, `core_checks_repeat.json`) | Identical canonical render |
| Preset recall (`Bright Meantone`, loaded from different prior histories) | Both loads hash `0x3ae1eb1505dc9ab3`; max difference 0; differs from default preset | Sample-identical |
| Macro recall (same macro values in different orders after different histories) | Both hashes `0xbba17e395882313c`; max difference 0 | Sample-identical |
| Second release process: preset and macro recall | Preset `0x3ae1eb1505dc9ab3`, macro `0xbba17e395882313c` in `core_checks_repeat.json` | Reproduced |
| Preset load with Hall→Plate reverb swap + macro changes (unit test) | Buffers 37, 64, 128, 256, 512 bit-identical to 128; swap completes and reaches gain/wet/width targets | PASS |
| Sample rates 44.1/48/96/192 kHz | Finite, no NaN/Inf, reverb silent after reset | PASS |
| Render allocations (release build) | 0 allocations over 3 s dense render | PASS |
| ASan/UBSan build | `film_core_tests` 150/150; `verify` all PASS (soak 52 s audio in 74.3 s wall, RSS growth +0.047 MB); canonical hash `0xd81b7dec8ee4706a`, preset recall `0xfa05ab42041c2464` | Clean |
| TSan build (`setarch x86_64 -R`) | `film_core_tests` 150/150; `verify` all PASS (soak 52 s audio in 103.8 s wall, RSS growth +0.027 MB); canonical hash `0xd81b7dec8ee4706a`, preset recall `0xfa05ab42041c2464` | Clean |

Only timing and RSS fields in `core_checks.json` differ between separate release runs; rendered samples do not. Repeatability is verified for the same compiled binary. The sanitizer and TSan builds produce a different but internally consistent hash because they omit `-march=native` floating-point contraction; bit-exact output across different compiler flags or CPU architectures is not claimed. Sanitizer and TSan builds compile out the allocation tracking hook, so the zero-allocation evidence applies to the release build only. TSan runs require `setarch x86_64 -R` on this VM. Control calls (`applyPreset`, `setMacro`, bends) are serialized between render blocks on one thread, so a TSan-clean run does not prove cross-thread safety. The built preset layer stores 3 presets and 7 macros; there is no factory preset library, UI, or serialization file format.

### 4.6 Stress, memory, load, and soak

| Check | Measurement | Result |
|---|---|---|
| 200 notes/s burst | 1,600 notes over 10 s; peak 1.604; 1,548 steals; 0 non-finite samples; all events applied | PASS (prototype scope) |
| Repeated same-note overlap | Covered by unit tests and burst test | PASS |
| Buffer extremes | 1, 7, 17, 1024, 4096 samples match 128-sample render exactly (`0x8779dc4df166d27a`) | PASS |
| Per-note ±48-semitone bend events (MPE-style) | +48 st error 8.10e-5 cent, −48 st error 8.10e-8 cent, pre-bend error 3.5e-7 cent on single-mode piano C4; pluck ±48 finite-only | PASS |
| Rapid bend + preset/macro stress | 1,600 notes + 1,600 bend events + 499 control changes (250 presets, 249 macros) in 10 s; peak 2.196; 1,540 steals; 0 non-finite; 0 allocations; all events applied | PASS |
| 10,000-note soak (release) | 52 s audio in 3.76 s wall; 7,428 steals; peak 1.930; RSS growth +0.129 MB (limit +5 MB); 0 non-finite | PASS (prototype scope) |
| 10,000-note soak (ASan/UBSan) | 52 s audio in 74.27 s wall; RSS growth +0.047 MB; 7,428 steals; 0 non-finite | PASS |
| 10,000-note soak (TSan) | 52 s audio in 103.82 s wall; RSS growth +0.027 MB; 7,428 steals; 0 non-finite | PASS |
| Idle memory | Process RSS 7.94 MB after idle engine; engine delta 3.88 MB (limit < 250 MB) | PASS |
| Preset load | 300 loads of the 3 built presets: mean 0.0191 ms, max 0.0423 ms control-thread apply time (limit 100 ms); audible gain/wet/width/motion/reverb crossfade completes in ~10 ms of audio | PASS |
| Reverb config switch (informational) | Mean 0.0046 ms | Informational |
| Release render allocations | 0 allocations over 3 s dense render (proof release-only) | PASS |
| Unit checks | 150/150 in release, ASan/UBSan and TSan builds | PASS |

**Footprint (regenerated by `film_prototype profile`):** the 42-voice/24-mode target engine uses **1,573,332 bytes** (30.01 MiB for 20 instances); the 56-voice/32-mode stress engine uses **1,707,156 bytes**. Target components: piano 117,880 B, mallet 51,176 B, membrane 52,080 B, pluck 627,760 B, reverb 441,868 B (heap buffers only; the inline reverb object is counted in note stacks and scratch), note stacks and scratch 282,568 B. The target engine is 52,456 bytes larger than in the previous pass: `ModalBank` now keeps per-mode `decayR_` and `amplitude_` arrays for state-preserving retune (~784 B per bank across voices and ghost slots), and `PrototypeEngine` keeps base and active `EnginePreset` snapshots plus bend/ramp state. Pluck grows only by small bookkeeping. Inline voice storage is counted once by `PolyInstrument::memoryBytes`, the inline reverb object once by `PrototypeEngine::memoryBytes`, and voices and the reverb report only heap buffers they own.

Dense benchmark and stress signals peak above 1.0 because all voices are struck at once and the prototype has no master limiter or gain staging. Demo renders use lower levels and do not clip. No NaN, Inf, drift, or self-oscillation appeared.

## 5. CPU measurements

CPU % is thread CPU time spent inside `renderAdd` divided by audio time, so host preemption does not inflate the average. The recorded run is `artifacts/prototype/benchmark.json` (run 3 of three consecutive runs); all three runs are in `artifacts/prototype/benchmark_runs.json`. Budget is the callback period (buffer size ÷ sample rate). For the 20-instance test, one callback runs all 20 instances sequentially in each 256-frame host block. The 20-instance host-block buffers are pre-zeroed once per engine outside the timed loop; single-instance rows still clear their buffers before each callback.

### 5.1 Profiling, cache pressure, and changes

The previous pass's gprof flat profile (GCC 13 `-pg` build, full benchmark mix, two samples) is preserved in `profile.json` as a historical baseline: felt piano 78.86–83.26% of sampled time, FDN reverb 6.28–10.98%, membrane 4.18–4.47%, pluck 2.09–3.66%, mallet 2.03–2.93%. That mix is not the 20-instance target, but it shows piano modal work dominated CPU. Timing 20 engines inside one host block also exposed interleaving cache pressure.

The `film_prototype profile` command records three runs per workload using thread CPU time. Interleaved runs render one 256-frame block from each of 20 engines inside a shared 0.8 s host session; pooled runs render each engine's 0.8 s window back-to-back and divide by the same window. Lane runs isolate one lane per engine (dry) or Hall with silent lanes. Values below are from this pass's regenerated `profile.json`; host load on the shared VM moves them by several percentage points.

| Profile workload | CPU % one core (median of 3) | Runs | Median / p99.9 host block | CPU misses | Notes |
|---|---:|---|---:|---:|---|
| Interleaved target (42 voices × 20 + Hall) | 52.32% | 51.83 / 52.32 / 55.59 | 2,772 / 3,756 µs | 0/150 | 840 active voices; mixed host-block workload |
| Pooled target (42 voices × 20 + Hall) | 53.46% | 53.41 / 53.46 / 54.45 | 126.6 / 2,061 µs | 0 | Same engines, back-to-back |
| Interleaved stress (56 voices × 20 + Hall) | 78.80% | 77.88 / 78.80 / 79.48 | 4,066 / 8,108 µs | 7/150 | 1,120 active voices |
| Pooled stress (56 voices × 20 + Hall) | 71.47% | 70.86 / 71.47 / 75.62 | 185 / 324.8 µs | 0 | Same engines, back-to-back |
| Lane: piano (32 voices, 32 modes, dry × 20) | 49.74% | 48.11 / 49.74 / 54.23 | 2,454 / 6,056 µs | 3/150 | Isolated lane |
| Lane: mallet (8 voices, dry × 20) | 7.85% | 6.93 / 7.85 / 8.47 | 299.9 / 2,408 µs | 0/150 | Isolated lane |
| Lane: membrane (8 voices, dry × 20) | 12.30% | 11.09 / 12.30 / 13.75 | 493 / 2,686 µs | 0/150 | Isolated lane |
| Lane: pluck (8 voices, dry × 20) | 3.04% | 3.03 / 3.04 / 3.04 | 156.6 / 219.6 µs | 0/150 | Isolated lane |
| Lane: Hall reverb only (20 buses, silent lanes) | 9.91% | 9.75 / 9.91 / 10.03 | 519.8 / 651.1 µs | 0/150 | Isolated bus |

The profile runs include shared-VM stalls: the interleaved stress row has 7/150 deadline misses and the isolated piano lane 3/150. In this pass's profile sample the interleaved target (52.32%) was not higher than the pooled target (53.46%); the difference is within run-to-run spread and reversed relative to the previous pass (49.06% vs 46.57%). The profile command therefore does not give a stable interleaving-penalty estimate on this VM; the formal 20-instance gate is the three-run benchmark in §5.3 (46.70–56.49% CPU, 0 misses). The isolated lanes show piano at 49.74% and Hall at 9.91%; mallet, membrane and pluck are 7.85%, 12.30% and 3.04% in that run.

**Footprint** (also in §4.6): target engine 1,573,332 bytes (30.01 MiB for 20); stress engine 1,707,156 bytes. Target components: piano 117,880 B, mallet 51,176 B, membrane 52,080 B, pluck 627,760 B, reverb 441,868 B, note stacks and scratch 282,568 B. Growth over the previous pass is retune-state arrays in `ModalBank` (~784 B per bank) plus base/active `EnginePreset` and bend/ramp state in the engine.

**Changes in the current gate-closing pass:**

- **Fixed tuning tables and live retune:** `tuning.cpp` adds 12-TET, quarter-comma meantone and five-limit just; `ModalBank::retune` keeps per-mode decay/amplitude arrays so held voices can be retuned without restart; voice classes accept a start/live absolute pitch ratio.
- **Per-note bends:** engine event type 2 schedules ±48-semitone per-note bends per lane+MIDI; released tails keep their pitch; `PolyInstrument::setPitchRatioForMidi` updates only held voices.
- **Presets and macros:** `preset.cpp` defines 3 presets and 7 macros; `applyPreset`/`setMacro` update timbres and tuning directly and move output gain, wet, width and motion with per-sample raised-cosine ramps; a reverb config change fades wet to zero, swaps the config and fades back in; `reset()` applies a pending swap and snaps ramps. Default-constructed `EnginePreset` macros are neutral 0.5.
- **Pluck ring continuity and swap safety:** growing the logical ring on a downward retune or bend shifts existing history up behind `writePos_` before changing the mask, keeping loop wrap continuous. `setReverbWet` resolves a pending preset reverb swap instead of stranding it.
- **Probes and checks:** new `probe_microtuning.wav`; the 1,000-event transitions probe is dry and applies real preset master-gain ramps (1.0/0.85/1.10, all 250 change gain); `verify` adds `polyphonicRetune`, `mpePitchBend`, `stressMpeBendsAndMacros`, `presetRecall` (preset + macro); `bench` reports preset-load timing; `CMakeLists.txt` adds `FILM_PROTOTYPE_TSAN`; unit tests grow from 86 to 150 checks.
- **Analyzer:** gate logic for the five closed gates, exact microtuning-table checks, transition fade/count/fundamental/gain-change checks, preset-recall and TSan artifact requirements, and scope wording.

**Earlier optimization pass (preserved in the code):**

- **Target voice count:** 42 voices/instance (24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall). The 56-voice fleet is kept as an informational stress row.
- **Pitch-sized active pluck rings:** the touched region of each wavelet ring is resized to the note's loop length instead of 8,192 floats, reducing cache lines touched per note. At 48 kHz this is 64–2,048 floats for MIDI 19–127 (C1 and above); lower notes use 4,096 or 8,192 floats. Capacity remains 8,192 floats so note starts and ghost copies never allocate. This reduces working-set pressure, not allocated footprint.
- **Smaller excitation ring:** `excBuffer_` is sized to the note's needed ring length (about 2,944 floats).
- **Ghost capacity restored to 8:** the pluck instrument keeps 8 ghost slots so bursts of simultaneous steals do not overwrite fading ghosts; a unit test covers six simultaneous steals with zero overwrites and zero allocations. `ReusableFloatBuffer` makes ghost copy assignment preserve reserved capacity without relying on `std::vector` implementation behaviour.
- **FDN padded line stride and delay safety:** delay lines use a padded, 64-byte-multiple (16-float), non-power-of-two stride of 6,192 floats at 48 kHz instead of 8,192 floats, avoiding power-of-two cache-set aliasing. Impulse responses were unchanged by the stride change (verified in that pass). Base delays are clamped so the effective delay (base plus full LFO swing) stays in [2, stride-2], custom delays set before `prepare()` are capped during stride sizing, and the read path has a defensive clamp. Regression tests cover oversized delays, small delays with maximum modulation, and `setConfig()` before `prepare()`.
- **Fast membrane thump:** polynomial sine approximation (error < 5 × 10⁻⁶) with early stop once the thump envelope is negligible.
- **Fractional-delay threshold alignment:** integer bypass thresholds (`frac <= 0.0001`, `frac >= 0.999999`) now match in the render path, loop calibration, and probe boundary.
- **Pre-zeroed 20-instance host-block buffers:** the benchmark's 20-instance host-block buffers are zeroed once per engine outside the timed loop; single-instance bench rows still clear their buffers before each callback. The engine adds the same contribution regardless of prior destination contents, and pre-filled caller data is preserved.
- **Footprint accounting fix:** inline voice objects are counted once by `PolyInstrument::memoryBytes` and the inline `FdnReverb16` object once by `PrototypeEngine::memoryBytes`; voices and the reverb return only owned heap bytes.

### 5.2 Recorded benchmark (run 3)

| Scenario | Rate / buffer | Voices (instances) | CPU % one core | Target | Median callback | p99.9 callback | Budget | Over-budget callbacks | RTF |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Piano 64 × 32 modes | 48 kHz / 128 | 64 | 4.35 | ≤ 35% | 115 µs | 141 µs | 2,667 µs | 0/750 | 0.044 |
| Piano 96 × 32 modes | 48 kHz / 128 | 96 | 6.53 | ≤ 45% | 172 µs | 184 µs | 2,667 µs | 0/750 | 0.065 |
| Piano 64 × 48 modes | 48 kHz / 128 | 64 | 7.06 | ≤ 45% | 187 µs | 207 µs | 2,667 µs | 0/750 | 0.071 |
| Hall reverb | 48 kHz / 128 | bus | 0.43 | ≤ 10% | 11 µs | 18 µs | 2,667 µs | 0/2,250 | 0.004 |
| Pluck | 48 kHz / 128 | 24 | 0.41 | ≤ 30% | 11 µs | 16 µs | 2,667 µs | 0/750 | 0.004 |
| Whole subset | 48 kHz / 128 | 112 + Hall | 6.42 | ≤ 60% | 171 µs | 199 µs | 2,667 µs | 0/563 | 0.064 |
| Whole subset | 48 kHz / 128 | 144 + Hall | 8.59 | ≤ 60% | 228 µs | 243 µs | 2,667 µs | 0/563 | 0.086 |
| 20 instances, target 42 voices | 48 kHz / 256 | 20 × 42 + Hall | 46.70 | ≤ 100% | 2,487 µs | 2,641 µs | 5,333 µs | 0/150 host blocks | 0.467 |
| 20 instances, stress 56 voices | 48 kHz / 256 | 20 × 56 + Hall | 75.26 | informational | 3,714 µs | 7,998 µs | 5,333 µs | 8/150 host blocks | 0.753 |

Whole subset = 64 or 96 felt-piano voices plus 16 mallet, 16 membrane, and 16 pluck voices and the Hall reverb. Each target instance runs 24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall (42 voices; 840 active total; 3,000 engine renders inside 150 host blocks). Each stress instance runs 32 piano at 32 modes + 8 mallet + 8 membrane + 8 pluck + Hall (56 voices; 1,120 active total).

### 5.3 20-instance three-run results

| Run | Scenario | CPU % one core | RTF | Median host block | p99.9 host block | Blocks over 5,333 µs budget | Active voices |
|---|---|---:|---:|---:|---:|---:|---:|
| 1 | Target 42 voices × 20 | 56.49 | 0.565 | 3,113 µs | 3,448 µs | 0/150 | 840 |
| 2 | Target 42 voices × 20 | 50.02 | 0.500 | 2,686 µs | 2,776 µs | 0/150 | 840 |
| 3 (recorded) | Target 42 voices × 20 | 46.70 | 0.467 | 2,487 µs | 2,641 µs | 0/150 | 840 |
| 1 | Stress 56 voices × 20 | 75.65 | 0.757 | 4,008 µs | 4,411 µs | 0/150 | 1,120 |
| 2 | Stress 56 voices × 20 | 69.49 | 0.695 | 3,695 µs | 3,900 µs | 0/150 | 1,120 |
| 3 (recorded) | Stress 56 voices × 20 | 75.26 | 0.753 | 3,714 µs | 7,998 µs | 8/150 | 1,120 |

The target scenario **reliably fits under one core** on this VM: average CPU 46.70–56.49%, RTF 0.467–0.565, and zero host blocks over the 5.333 ms budget in all three runs (0/450). The profile sample's interleaved/pooled difference (§5.1) is not a stable interleaving-penalty estimate on this shared VM. The stress row fits on average (69.49–75.65%) but has 0–8 host-block misses per run; it is informational.

**Deadline caveat:** Average CPU and target-run deadlines pass, but callback stability on this shared 2-vCPU VM is not perfect outside the target row. In the recorded run, 0 thread-CPU and 0 wall-clock callbacks missed budget in the 10 gated scenarios (seven single-instance rows, the 96 kHz and 192 kHz piano rows at 128 samples, and the 256-sample 20-instance host-block row), with a worst p99.9/budget ratio of 0.50× (`twenty_instances_b256`, 2,641 µs vs 5,333 µs). Outside the 10 gated scenarios, the 56-voice stress row had 8/150 CPU and 8/150 wall-clock misses (p99.9 7,998 µs); the 192 kHz piano row had 10/2,250 misses in run 1 and 0 in run 3; the 112-voice whole-subset row had 2/563 misses in run 1 and 0 in run 3. Repeated runs show clustered multi-millisecond stalls in both wall and thread-CPU clocks. The 30-minute real-time soak and real-host xrun testing on a dedicated machine remain open, so the callback-deadline gate stays PARTIAL.

### 5.4 Informational sweeps (run 3)

| Sweep | Result |
|---|---|
| Piano 64 buffer 64 / 128 / 256 / 512 at 48 kHz | 4.41% / 4.35% / 4.34% / 4.34% (0 misses in all four rows) |
| Piano 64 at 44.1 / 48 / 96 / 192 kHz, buffer 128 | 4.02% / 4.35% / 8.75% / 17.56% (run 3: 0 misses in all four rows; the 192 kHz row had 10/2,250 misses in run 1) |
| Room / Plate / Hall reverb at 48 kHz/128 | 0.43% / 0.43% / 0.43% |
| Hall reverb at 96 kHz/128 | 0.86% |
| 32 mallet / 32 membrane / 32 pluck voices | 1.07% / 1.75% / 0.54% |

## 6. Demo and probe files

All outputs are in `artifacts/prototype/`:

| File | Content |
|---|---|
| [felt_piano_demo.wav](../artifacts/prototype/felt_piano_demo.wav) | 18.33 s, 33 notes, felt piano + Hall (wet 0.24); peak −9.02 dBFS, RMS −29.31 dBFS, 0 clipped samples. |
| [modal_pluck_demo.wav](../artifacts/prototype/modal_pluck_demo.wav) | 13.8 s, 72 notes, mallets, membrane, plucked waveguide + Plate (wet 0.22); peak −9.27 dBFS, RMS −29.98 dBFS, 0 clipped samples. |
| [reverb_room_ir.wav](../artifacts/prototype/reverb_room_ir.wav), [reverb_plate_ir.wav](../artifacts/prototype/reverb_plate_ir.wav), [reverb_hall_ir.wav](../artifacts/prototype/reverb_hall_ir.wav) | Float32 stereo impulse responses (4.0 s, 6.5 s, 9.0 s). |
| [probe_piano_tuning.wav](../artifacts/prototype/probe_piano_tuning.wav), [probe_pluck_tuning.wav](../artifacts/prototype/probe_pluck_tuning.wav) | Tuning probes (PCM16, 48 kHz). |
| [probe_microtuning.wav](../artifacts/prototype/probe_microtuning.wav) | Microtuning probe (13.65 s, PCM16, 48 kHz): felt-piano fundamental for C4/E4/G4/A4/C5 in `QuarterCommaMeantone` and `FiveLimitJust`. |
| [probe_modal_t60.wav](../artifacts/prototype/probe_modal_t60.wav), [probe_clean_path.wav](../artifacts/prototype/probe_clean_path.wav) | Modal decay and modal THD+N probes. |
| [probe_clean_path_waveguide.wav](../artifacts/prototype/probe_clean_path_waveguide.wav) | Waveguide clean-path THD+N probe (14.5 s, PCM16, 48 kHz; 30/100/1000/5000/12000 Hz). |
| [probe_transitions_1khz.wav](../artifacts/prototype/probe_transitions_1khz.wav) | 1,000-event dry transition probe (27.32 s, PCM16, 48 kHz): 250 steals, 250 mutes, 250 articulation switches, 250 preset master-gain loads. |
| [render_meta.json](../artifacts/prototype/render_meta.json), [core_checks.json](../artifacts/prototype/core_checks.json), [core_checks_repeat.json](../artifacts/prototype/core_checks_repeat.json), [core_checks_sanitize.json](../artifacts/prototype/core_checks_sanitize.json), [core_checks_tsan.json](../artifacts/prototype/core_checks_tsan.json), [profile.json](../artifacts/prototype/profile.json), [benchmark.json](../artifacts/prototype/benchmark.json), [benchmark_runs.json](../artifacts/prototype/benchmark_runs.json), [gates.json](../artifacts/prototype/gates.json) | Raw analysis inputs and results, including second-process repeatability, sanitizer/TSan verification, the three-run benchmark comparison, and profile. |
| [unit_tests.json](../artifacts/prototype/unit_tests.json), [unit_tests_sanitize.json](../artifacts/prototype/unit_tests_sanitize.json), [unit_tests_tsan.json](../artifacts/prototype/unit_tests_tsan.json) | Machine-readable unit-test counts for release, ASan/UBSan and TSan builds (150/150 each). |

Demos are synthetic outputs of the engine, not recordings. They show that the built voices render cleanly; they are not a substitute for composer listening tests.

## 7. What the prototype proves and what remains open

**Supported by measurements**

- The modal core, felt-piano voice family, pluck waveguide, and 16-line FDN are stable, finely tuned, clean on the measured clean paths (modal core and waveguide loop DSP), and deterministic for a fixed binary; the default path's canonical hash `0x18ab42a1eedcf3b4` is unchanged.
- Tuning: 12-TET probes pass within 0.005 cent; the two fixed microtuning tables are within 0.00015 cent on the rendered fundamental; live polyphonic retuning of a held four-note piano chord is within 0.0002225 cent; ±48-semitone per-note bend tracking is within 8.097e-05 cent on the single-mode piano C4 check.
- The dry 1,000-event transitions mix (steals, mutes, articulation switches and preset master-gain loads) suppresses short-time splatter at or above 2 kHz to −84.48 dBFS overall (initial attack) and −85.50 dBFS after the 10 ms lead-in, more than 14 dB below the −70 dBFS limit, with 0 ghost overwrites. This is a dry-tone scope; reverb/config swaps are not part of the splatter measurement.
- Preset recall from different histories (`0x3ae1eb1505dc9ab3`) and macro recall (`0xbba17e395882313c`) are sample-identical and reproduced by a second release process. 150/150 unit checks pass in release, ASan/UBSan and TSan builds, and the verify core checks are clean in all three builds. The rapid stress run (1,600 notes, 1,600 bends, 499 control changes in 10 s) has 0 non-finite samples and 0 allocations.
- Memory and load: preset apply averages 0.0191 ms (max 0.0423 ms) over 300 loads against the 100 ms limit; idle RSS is 7.94 MB; RSS growth is 0.129 MB over the 10,000-note soak (limit +5 MB); the release render path allocates nothing. Footprint is 1,573,332 bytes per target engine (30.01 MiB for 20 instances).
- Single-instance CPU headroom on this VM is large: all seven single-instance CPU targets pass (run 3: 64 piano voices 4.35% of one core, 96 piano voices 6.53%, Hall reverb 0.43%, built-lane whole subset 6.42–8.59%).
- The 20-instance 42-voice target runs at 46.70–56.49% of one core across three runs with 0/450 host-block deadline misses.

**Not yet proven**

- **Organic/musical proof:** no blind or expert composer review, no 12 scored cues, no 3-cue demo package, no probability that these timbres are rated usable in paid work.
- **Hybrid/release proof:** the full hybrid lane stack, filters, modulation, master limiter, mono-bass path, factory preset library, preset serialization, UI, MIDI/MPE input parser and keyswitch articulation system are not built. The CPU numbers cover only the prototype subset in an offline harness; the built preset layer is 3 presets and 7 macros.
- **Real-time deadline compliance:** the 20-instance target row met every deadline in three runs and the recorded run's 10 gated scenarios had 0 CPU/wall misses (worst p99.9/budget 0.50×), but the informational 56-voice stress row had 8/150 misses in run 3, the 192 kHz piano row had 10/2,250 misses in run 1, 1/2,250 in run 2 and 0 in run 3, the 96 kHz piano row had 14/1,125 in run 2, and the 112-voice whole-subset row had 2/563 misses in run 1. All three-run rows are kept in `benchmark_runs.json`. The 30-minute real-time xrun soak and 24-hour soak were not run, and real-host xruns are unverified.
- **Remaining gate limits:** aliasing and loudness/mono are NOT APPLICABLE (features unbuilt); clean-path coverage stops at the modal core and waveguide loop DSP; transitions splatter coverage is dry-tone/master-gain only and does not measure the engine's reverb/config/timbre swap path; articulation switches are diagnostic ramps, not a keyswitch system; mallet/membrane pitch under retuning and pluck bend pitch are not separately measured; the FDN LFO's 2048-entry sine-table lookup has no interpolation and adds content at or above 2 kHz (up to −76.7 dBFS steady Hall; −60.5 dBFS transition sidebands through the reverb).
- **Tuning/feature limits:** three fixed built-in tables only (no `.scl`/`.kbm` import); bend state is per lane+MIDI (overlapping same-note voices share a bend); full multi-mode voices clamp upward bends when the top partial would pass 0.45·sample rate; pluck bends clamp to the retained ring; controls are serialized on one thread (TSan clean does not prove cross-thread safety). Hand-built `EnginePreset` values with non-finite lane parameters are not sanitized (the three built presets are finite). Preset-load timing measures the control-thread `applyPreset` call; deferred in-render reverb `setConfig` work is not included in that mean.
- **Solo bowed-string spike:** not attempted; only the plucked waveguide exists.
- **Plugin delivery:** VST3/AU/AAX/CLAP validation, installer, UI, and accessibility are outside this prototype.

**Recommended next steps**

1. Port the core into a JUCE/VST3/AU development shell and measure host CPU and xruns at 48 kHz/128 on a dedicated reference desktop; run the 30-minute real-time xrun soak and the 24-hour soak there to close `cpu_callback_deadlines`, `cpu_global_xrun_soak` and `soak_24h`.
2. Address reverb-path sidebands (for example, interpolate the FDN LFO sine table) and extend the transitions probe through the engine's real preset reverb/config/timbre swap path before claiming click-free preset swaps with reverb.
3. Build the remaining hybrid lanes, filters, master limiter, mono-bass, factory preset library, preset serialization/UI, a MIDI/MPE input parser and keyswitch articulation; then re-run the aliasing, loudness/mono and full-chain clean-path checks.
4. Run composer blind tests and render three 60–90 s cue demos (intimate, tension, hybrid action) before treating the sound concept as validated.
5. Decide the bowed-string solo spike by week 14 as planned in blueprint section 14.3; use the measured CPU and footprint data to set per-preset voice limits.

## 8. Current pass record

This pass (21 December 2026) closed five of the six PARTIAL gates left by the previous pass (tuning, transitions, determinism, memory and load, stress) and regenerated all evidence. `cpu_callback_deadlines` remains PARTIAL because the 30-minute real-time xrun soak was not run.

- **Repository starting point:** pull request #1 is merged into `main` at commit `55afa9a` (fast-forward); `main` holds all work through that commit. This pass's work is on branch `freebuff/1548a497198166705101fd18` and is submitted as a follow-up pull request into `main`; it is not merged when this report was written.
- **Sub-agent waves:** 20 sub-agents in five waves (4 + 4 + 5 + 4 + 3). Wave 1 built the tuning tables, `ModalBank` state-preserving retune, TSan feasibility probe and PR #1 merge notes; Wave 2 added voice pitch-ratio/bend support, the preset/macro module, analyzer gate logic and TSan build integration; Wave 3 integrated engine presets/bends, added the microtuning and 1,000-event transitions probes, bench preset-load timing, the four new verify checks and the new unit checks; Wave 4 ran four read-only reviews (engine correctness, gate honesty, test coverage, adversarial risk); Wave 5 updated `README.md`, `docs/prototype-report.md` and `docs/work-log.md`. A separate independent read-only audit ran after the documentation wave and found no release blocker; its concrete findings were fixed and re-verified: direct +100/−100-semitone bend-clamp assertions, counted bend events in the stress check, a transition-only splatter metric excluding the 10 ms lead-in (−85.50 dBFS), keeping the 96 kHz and 192 kHz bench rows in `benchmark_runs.json`, and a tighter pluck-ring comment. Suggested architecture clean-ups (one preset-state owner, shared master-processing helper) were left as future work.
- **Code changes:** `src/core/tuning.h/.cpp` (12-TET, `QuarterCommaMeantone`, `FiveLimitJust`); `src/core/preset.h/.cpp` (3 presets, 7 macros, neutral 0.5 macros in a default-constructed `EnginePreset`); `ModalBank::retune` with `decayR_`/`amplitude_` state and `maxPitchRatio`; pitch-ratio start/live updates in felt piano, mallet, membrane and pluck (pluck ring growth shifts the newest contiguous history behind `writePos_`; older wrapped history is not recovered); `PolyInstrument::setPitchRatioForMidi` updates only held voices; `TestToneVoice` articulation/fade helpers; engine `applyPreset`/`setMacro`/`setTuningTable`/`schedulePitchBend`, per-sample gain/wet/width/motion ramps, wet-fade-then-swap reverb config, `setReverbWet` resolving a pending swap, and `reset()` applying a pending swap; microtuning and transitions probes in `render.cpp`; `polyphonicRetune`, `mpePitchBend`, `stressMpeBendsAndMacros` and `presetRecall` in `verify.cpp`; preset-load timing in `bench.cpp`; `FILM_PROTOTYPE_TSAN` in `CMakeLists.txt`; analyzer gate closures and stricter checks (exact microtuning tables/notes, transition fade/count/fundamental/gain-change validation, second-process all-pass requirement, TSan artifacts).
- **Bugs found and fixed during the pass:** `applyResolvedPreset` overwrote `basePreset_` through `setTimbres`, so macro edits re-anchored from already-applied values (fixed by pushing derived timbres directly to instruments); pluck ring growth left old samples in the wrong place after a downward retune (fixed by shifting history behind `writePos_`); `setReverbWet` could strand a pending preset reverb swap (fixed by applying the pending config); released bent notes were retuned to bend 0 on a tuning change (fixed by updating only held voices); default-constructed `EnginePreset` macros were 0.0 rather than neutral 0.5; transition preset loads now use distinct audible gains (1.0/0.85/1.10) and all 250 change gain.
- **Tests:** 150/150 checks pass in release, ASan/UBSan and TSan builds (`unit_tests.json`, `unit_tests_sanitize.json`, `unit_tests_tsan.json`). New checks cover tuning tables, `ModalBank` retune, voice pitch ratios, test-tone transitions including an intermediate articulation-ramp sample, 3 presets and 7 macros, preset and macro recall from dirty histories/orders, live retune and ±48 bends (including direct +100/−100 clamp assertions), pluck bend/finite behavior, preset transitions with reverb swap and macro changes at buffers 37/64/128/256/512, reset with a pending swap, Width mono/stereo behavior, Dynamics loudness and Motion modulation.
- **Artifacts regenerated:** `probe_microtuning.wav`, `probe_transitions_1khz.wav`, `render_meta.json`, all demo/probe WAVs, `unit_tests.json`, `unit_tests_sanitize.json`, `unit_tests_tsan.json`, `core_checks.json`, `core_checks_repeat.json` (second separate release process), `core_checks_sanitize.json`, `core_checks_tsan.json`, `profile.json`, `benchmark.json` (run 3), `benchmark_runs.json` (assembled by `collect_benchmark_runs.py`, now including the 96 kHz and 192 kHz piano rows so cited run-1/run-2 misses are reproducible), and `gates.json`.
- **Hashes:** release canonical `0x18ab42a1eedcf3b4` (unchanged), extremes `0x8779dc4df166d27a`, steal sweep `0xc88b12d1f85508a0`; release preset recall `0x3ae1eb1505dc9ab3`, macro recall `0xbba17e395882313c`; sanitizer/TSan canonical `0xd81b7dec8ee4706a`, preset recall `0xfa05ab42041c2464`.
- **Gate summary:** 18 PASS, 1 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE.
- **Open items:** `cpu_callback_deadlines` (no 30-minute real-time soak; informational rows had misses on the shared VM), `cpu_global_xrun_soak` and `soak_24h` (NOT RUN), `aliasing` and `loudness_and_mono` (NOT APPLICABLE), and the prototype-scope limits listed in §7.
- **Previous pass publication (for history):** the previous pass pushed branch `freebuff/1548a497198166705101fd18` to `shahrdazri-ctrl/Film-scoring1` and its pull request #1 was merged into `main` at commit `55afa9a` (fast-forward).
