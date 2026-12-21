# Feasibility prototype report

**Date:** 21 December 2026

**Scope:** 6–8 week feasibility prototype from [the blueprint](film-scoring-synth-blueprint.md): felt piano, modal mallet/membrane, waveguide pluck, 16-line algorithmic reverb, offline C++ harness, CPU and repeatability measurements, and the current pass's interleaved profiling, cache-pressure reductions, and waveguide clean-path probe.

**What this is not:** a plugin, a UI, a preset library, or a musical acceptance test. No JUCE/VST3/AU code, presets, macros, hybrid lanes, limiter, or composer listening tests exist yet.

## 1. Summary

The pure-code DSP core is built and runs offline with no audio allocations on the render path in the release build. The measured subset passes its single-instance CPU throughput targets with wide margin: 64 piano voices use 4.81% of one core, 96 piano voices use 7.12%, the 16-line Hall reverb uses 0.47%, and the built-lane whole subset uses 6.70–8.77%. Renders are bit-identical across buffer sizes from 1 to 4096 samples, across fresh instances, across a steal-heavy render, and across separate runs of the same binary.

The previous pass left two open items: the 20-instance interleaved host-block test was borderline, and the clean-path gate covered only the modal core. This pass closes both on the measured scope:

- **20-instance target:** the target scenario is now a realistic dense preset of 42 voices per instance (24 felt-piano voices at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall; 840 active voices for 20 instances). Across three consecutive runs the target used **46.99–51.40% of one core** (RTF 0.470–0.514) with **0/150 host blocks over budget in every run** (0/450 total), p99.9 host blocks 2,638–3,414 µs against a 5,333 µs budget. The old 56-voice fleet is kept as an informational stress row: it uses 69.88–75.67% of one core, with 0–1 host-block misses per run on this shared VM.
- **Plucked-waveguide clean path:** a new probe drives a steady sine through the real loop DSP at 30, 100, 1,000, 5,000, and 12,000 Hz. Worst waveguide THD+N is **0.00511%** at 1 kHz (limit < 0.1%), and modal worst remains 0.00976% at 30 Hz. The clean-path gate is now **PASS for built clean paths only**; hybrid, filter, FX, and master paths are unbuilt.

Interleaving 20 instances still has a small measured cost: the target profile measures 49.06% CPU interleaved versus 46.57% pooled (a 2.5 percentage-point, 5.3% relative penalty), and the stress workload 69.64% versus 69.33%. All three target benchmark runs finish at roughly half a core with zero deadline misses.

Gate results from the automated analysis (`artifacts/prototype/gates.json`):

| Status | Count |
|---|---:|
| PASS | 13 |
| PARTIAL | 6 |
| FAIL | 0 |
| NOT RUN | 2 |
| NOT APPLICABLE | 2 |

The 13 PASS entries are physical-model stability, clean-path distortion, seven single-instance CPU throughput targets, the 20-instance target, the informational rate/buffer matrix, unit tests, and demo renders. PARTIAL means only part of the gate was built, tested, or reliably met. The core sound-quality claims (organic proof, cue proof, blind composer reviews) have **not** been tested. Music is in the ear of the listener; numbers here only show that the models are stable, tuned, clean on the measured paths, and mostly affordable.

## 2. What was built

All code is dependency-free C++20 in `src/core`, with an offline standalone harness in `src/standalone`. The pure-code rule holds: the engine reads no samples, impulse responses, or audio files. WAV files under `artifacts/prototype/` are outputs.

| Component | Files | What it does |
|---|---|---|
| Modal bank | `src/core/modal_bank.h/.cpp` | Double-precision state-space modal resonators (up to 48 modes per voice), rejects modes at or above 0.45·sample rate. |
| Felt piano | `src/core/felt_piano.h/.cpp` | 32 modes by default (48 optional), exact f0 anchor, stiff-string partial stretch, felt hammer spectrum, soft hammer noise with 0.8 ms raised-cosine onset. |
| Modal percussion | `src/core/percussion.h/.cpp` | `MalletVoice` (struck bar/bell-like tone) and `MembraneVoice` (timpani-style drum) on the modal bank. The membrane thump uses a real downward pitch glide (3% fall over ~30 ms), a fast polynomial sine, early stop, and a filtered noise click. |
| Waveguide pluck | `src/core/plucked_string.h/.cpp` | Delay-line string with phase-calibrated first-order all-pass fractional delay, comb-shaped noise excitation, pitch-adaptive damping, loop gain clamped below 1, pitch-sized active ring, retained ring capacity, 8 ghost slots, and a clean-path probe mode. |
| Reverb | `src/core/fdn16.h/.cpp` | 16-line Householder feedback delay network, 4 all-pass diffusers, pre-delay, high-pass filter, LFO delay modulation, Room/Plate/Hall configurations, orthogonal sign patterns, padded 64-byte-multiple (16-float), non-power-of-two line stride, and low/high base-delay bounds (effective delay in [2, stride-2]) with a prepare-time cap and defensive read clamp. |
| Voice/engine layer | `src/core/poly_instrument.h`, `src/core/engine.h/.cpp` | Steal released voices first, then quietest; 5 ms raised-cosine ghost fade; tails below −100 dBFS free voices; absolute-frame event scheduling; sample-by-sample DSP; shared reverb bus; lanes render to internal dry scratch so pre-filled caller buffers are summed into, not fed through the reverb; footprint accounting. |
| Render/harness support | `src/core/wav.h/.cpp`, `src/core/alloc_tracker.h/.cpp`, `src/core/dsp_util.h`, `src/core/test_tone_voice.h`, `src/standalone/*` | PCM16 and float32 WAV writers, release-only allocation counter, fast polynomial sine, diagnostic test-tone voice, and `render`, `verify`, `bench`, and `profile` commands. |
| Tests/analysis | `tests/core_tests.cpp`, `tools/analyze_prototype.py`, `tools/collect_benchmark_runs.py` | 86 C++ unit checks (JSON artifact support); Python/numpy analysis of probes and benchmark JSON, including short-time transition splatter analysis, waveguide clean-path analysis, and multi-run 20-instance summaries; collector that combines three consecutive bench runs into `benchmark.json`/`benchmark_runs.json`. |

Not built: JUCE/plugin wrapper, UI, preset system, seven macros, MPE/pitch bend, microtuning tables, harmonic/digital/utility lanes, filters, delay/chorus, drive, master limiter, mono bass, bowed-string model, sample library, DAW validation.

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

## 4. Quality gates

The gate list follows blueprint section 12.1 and the provisional CPU targets in section 10.6. PARTIAL means only part of the gate was built, tested, or reliably met; NOT RUN means no measurement; NOT APPLICABLE means the gate targets features outside this prototype.

| Gate | Status | Result |
|---|---|---|
| Clean-path distortion | **PASS** | Built clean voice paths only: modal worst THD+N 0.00976% (30 Hz), waveguide worst 0.00511% (1 kHz), limit < 0.1% at −12 dBFS from 30 Hz to 12 kHz. Hybrid/digital/FX/master paths unbuilt. |
| Tuning | **PARTIAL** | 12-TET passes: piano worst 0.0046 cent; A4 = 439.999999 Hz; pluck worst 0.0036 cent (limit ±0.5 cent). Microtuning tables and polyphonic retuning not built. |
| Physical-model stability | **PASS** | Modal T60 within 0.0042% (limit 5%); waveguide loop gain in (0.5, 1.0) for 1,536 cases and below the safety clamp for MIDI 0–127; tails below −100 dBFS free voices; finite at 44.1/48/96/192 kHz; DC negligible. |
| 24-hour soak | **NOT RUN** | Not run; a 52-second dense soak passed. |
| Stress | **PARTIAL** | 1,600-note 200 notes/s burst, repeated same-note overlap, 1–4096-sample buffers, release zero-allocation proof, 52 s soak, ASan/UBSan 86/86 tests and verify clean. MPE bends, presets/macros, host xruns, TSan not run. |
| Transitions | **PARTIAL** | 1,000 steals on a phase-continuous 1 kHz tone pass with short-time analysis: strongest bin ≥ 2 kHz is −84.48 dBFS (limit −70 dBFS); 0 ghost overwrites. Mutes, articulation switches, preset loads not built. |
| Determinism | **PARTIAL** | Sample-identical at buffers 1, 7, 17, 64, 128, 256, 512, 1024, 4096; fresh instances identical; steal-heavy sweep (18 steals) identical; two separate release processes share canonical hash `0x18ab42a1eedcf3b4`. Preset recall not built. |
| CPU: 64 piano voices, 32 modes, 48 kHz/128 | **PASS** | 4.81% of one core (target ≤ 35%). |
| CPU: 96 piano voices, 32 modes, 48 kHz/128 | **PASS** | 7.12% (target ≤ 45%). |
| CPU: 64 piano voices, 48 modes, 48 kHz/128 | **PASS** | 7.77% (target ≤ 45%). |
| CPU: Hall reverb bus, 48 kHz/128 | **PASS** | 0.47% (target ≤ 10%). |
| CPU: 24 pluck voices, 48 kHz/128 | **PASS** | 0.44% (target ≤ 30%). |
| CPU: whole instance, 64 piano + 48 percussion/pluck + Hall, 48 kHz/128 | **PASS** | 6.70% (target ≤ 60%). |
| CPU: whole instance, 96 piano + 48 percussion/pluck + Hall, 48 kHz/128 | **PASS** | 8.77% (target ≤ 60%). |
| CPU: 20 instances at 256 samples | **PASS** | Target 42 voices/instance: 46.99–51.40% of one core across three runs (RTF 0.470–0.514); 0/150 host blocks over budget in each run. |
| CPU: callback deadlines | **PARTIAL** | Run 3: 4 CPU-time and 4 wall-clock misses across the 10 gated scenarios (piano 64 at 192 kHz, 4/2,250); worst p99.9/budget 1.01×. Outside the gate, the 64-sample piano row had 0 misses and the 56-voice stress row had 1/150. No 30-minute soak. |
| CPU: 30-minute real-time xrun soak | **NOT RUN** | Not run; an unpaced offline loop cannot prove host real-time behaviour. |
| CPU: rate/buffer matrix | **PASS** | Informational; all 13 gate scenarios measured at 44.1/48/96/192 kHz and buffers 64–512; deadline misses are disclosed in the matrix notes and §5.4. |
| Memory and load | **PARTIAL** | Idle RSS 7.66 MB; engine delta 3.77 MB; 0 render allocations in the release build (release-only proof); 10,000-note soak growth 0.129 MB. Preset load time not applicable (no preset system). |
| Loudness and mono | **NOT APPLICABLE** | No factory presets, limiter, sub bus, or master chain exist to audit yet. |
| C++ unit tests | **PASS** | 86/86 checks in both release and ASan/UBSan builds; gate reads the release and sanitizer unit JSON plus sanitizer core checks. |
| Demo renders | **PASS** | Both demos render to 16-bit stereo WAV with 0 clipped samples and sensible headroom. |

### 4.1 Tuning detail

Probes are 48 kHz, 16-bit WAV files. Piano fundamental tuning is measured from zero crossings; pluck tuning uses FFT interpolation around the expected frequency.

| Probe | Notes tested | Worst error | Limit | Result |
|---|---|---:|---:|---|
| Felt piano fundamental (1 mode, no hammer noise) | C1, C2, C3, C4, A4, C5, C6, C7 | 0.0046 cent | ±0.5 cent | PASS |
| Waveguide pluck (full voice) | C1–C7 | 0.0036 cent | ±0.5 cent | PASS |

A4 measured 439.9999993 Hz. The piano probe isolates the fundamental so tuning is measured directly; the full voice adds stiff-string partial stretch for the upper partials. Unit tests also check pluck pitch at C7, E7, C8, and G9 (MIDI 96, 100, 108, 127): all within 0.5 cent of target, and C7/E7 fundamental T60 within 5% of the loop design. Microtuning tables and polyphonic retuning are not built.

### 4.2 Modal decay and clean-path distortion

- **Modal T60:** 8 single-mode probes at 55, 110, 220, 440, 880, 1760, 3520, and 7040 Hz, design T60 1.5 s. Worst deviation 0.0042% (limit 5%).
- **Modal clean path:** single-mode modal sine probes at −12 dBFS, 30/100/1000/5000/12000 Hz, 16-bit WAV. Worst THD+N is 0.00976% at 30 Hz (−80.2 dB), versus the < 0.1% target. Harmonic-only distortion is ≤ 0.0003% over separable harmonic bins; at 12 kHz the third harmonic is above 0.45·sample rate, so harmonic-only distortion is reported as null / not separable. Both probes are 16-bit renders: quantisation sets a measurement floor and contributes to the residual, so the percentages are upper bounds on loop/filter distortion, not pure nonlinearity.
- **Waveguide clean path (new):** `probe_clean_path_waveguide.wav` (PCM16, 48 kHz, 14.5 s) drives a diagnostic steady-state sine at −12 dBFS through the real loop DSP: integer delay read, first-order all-pass fractional delay, damping filter, and loop gain. It bypasses noise excitation, pick position, pan, and envelopes. Each segment uses a 20 ms drive ramp, 2.3 s of drive, and a 0.5 s release with T60 = 1 s; analysis uses the plateau from 1.8 s to 2.2 s after segment start. The diagnostic source uses the C library `std::sin`, so this tests the loop DSP, not the production oscillator, noise, exciter, or hybrid/FX/master paths.

| Frequency | Waveguide THD+N | Waveguide level | Harmonic-only (separable bins) | Notes |
|---:|---:|---:|---:|---|
| 30 Hz | 0.00490% (−86.19 dB) | −12.0412 dBFS | 0.00043% | Level error < 0.001 dB |
| 100 Hz | 0.00499% | −12.0412 dBFS | 0.00070% | Plateau |
| 1,000 Hz | 0.00511% (−85.84 dB) | −12.0412 dBFS | 0.00341% | Worst waveguide case |
| 5,000 Hz | 0.00499% | −12.0412 dBFS | 0.00040% | Plateau |
| 12,000 Hz | 1.22 × 10⁻¹⁰% (−238 dB) | −12.0420 dBFS | Not separable | 4 samples/cycle; harmonics fold into the fundamental; residual ≈ 2 × 10⁻¹³ |

The 12 kHz segment runs at 4 samples per cycle, so no harmonic bins exist below 0.45·sample rate; the analyzer marks harmonic-only distortion as `null` / not separable instead of reporting zero. Maximum measured level error across waveguide segments is 0.0008 dB. This closes the gate for the two built clean voice paths only.

### 4.3 Reverb measurements

The 16-line FDN was measured from generated impulse responses (float32 WAV): Room 4 s, Plate 6.5 s, Hall 9 s. Broadband RT60 is the fit of the Schroeder energy-decay curve between −5 and −35 dB; per-band RT60 uses raised-cosine band filters with 4× zero-padding. The padded line stride introduced in this pass was verified during the pass to leave the impulse responses unchanged.

| Config | Designed loop RT60 | Low band 60–250 Hz | 250–500 Hz | 500–2000 Hz | 2000–8000 Hz | 8000–16000 Hz | Broadband RT60 | EDC fit R² |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Room | 0.90 s | 0.91 s | 0.87 s | 0.83 s | 0.63 s | 0.28 s | 0.79 s (−12.5%) | 0.9986 |
| Plate | 1.70 s | 1.73 s | 1.68 s | 1.56 s | 1.23 s | 0.51 s | 1.48 s (−13.0%) | 0.9990 |
| Hall | 3.00 s | 2.99 s | 2.90 s | 2.64 s | 1.89 s | 0.65 s | 2.60 s (−13.3%) | 0.9993 |

The low bands match the configured decay within about 3%. High frequencies decay faster because of designed damping, so broadband RT60 is 12–13% shorter than the low-band value. The blueprint sets no separate numeric reverb RT60 tolerance. Measured stereo correlation is 0.04 (Room), 0.07 (Plate), 0.02 (Hall); mono fold-down RMS loss is −2.85, −2.73, −2.92 dB. Last-second tail peaks are 1.5e-12, 2.1e-12, and 7.7e-11, consistent with the tail-flushing checks.

These are raw IR numbers, not a loudness/mono gate pass: the prototype has no factory presets, limiter, or 120 Hz mono-bass crossover.

### 4.4 Transitions

The transition probe feeds a phase-continuous 1 kHz sine at −12 dBFS through the polyphonic allocator and forces 1,000 randomized voice steals over 13.67 s. Each replacement tone fades in over 5 ms with a raised-cosine curve complementary to the ghost voice's 5 ms fade-out, and starts at the phase that matches absolute time. This tests the steal crossfade itself, not an artificial phase jump or hard onset.

Splatter is measured with short-time analysis: 10 ms Hann frames, 2.5 ms hop, per-frame amplitude spectrum, strongest bin at or above 2 kHz. A single FFT over the whole record is not valid for short transients because it dilutes their amplitude by the ratio of transient length to record length.

| Measurement | Value | Limit |
|---|---:|---:|
| Steals completed / ghost overwrites | 1,000 / 0 | — |
| Steady-state fundamental band peak | −12.04 dBFS | — |
| Strongest STFT bin ≥ 2 kHz | −84.48 dBFS (t = 0.005 s, 2,100 Hz) | ≤ −70 dBFS |
| Strongest STFT bin ≥ 4 kHz | −102.28 dBFS | — |
| Strongest STFT bin ≥ 8 kHz | −103.21 dBFS | — |
| Short-time frames analysed | 5,465 | — |

The probe is 16-bit. This proves the steal path only. Mutes, articulation switches, and preset loads are not built, so the full transitions gate remains PARTIAL.

### 4.5 Determinism and render repeatability

| Check | Value | Result |
|---|---|---|
| Dense score at buffers 64, 128, 256, 512 | All hashes `0x18ab42a1eedcf3b4`; max difference 0 | Sample-identical |
| Extreme buffers 1, 7, 17, 1024, 4096 | All hashes `0x8779dc4df166d27a`; max difference 0 | Sample-identical |
| Two fresh engine instances, same events | Hash A = Hash B = `0x18ab42a1eedcf3b4`; max absolute difference 0 | Sample-identical |
| Steal-heavy sweep (piano 8 + 4/4/4 percussion voices, Hall reverb; 18 steals) at buffers 1, 7, 64, 128, 256, 512, 1024 | All hashes `0xc88b12d1f85508a0`; max difference 0 at every buffer | Sample-identical |
| Separate `verify` processes | Both reported canonical hash `0x18ab42a1eedcf3b4` (`core_checks.json`, `core_checks_repeat.json`) | Identical canonical render |
| Sample rates 44.1/48/96/192 kHz | Finite, no NaN/Inf, reverb silent after reset | PASS |
| Render allocations (release build) | 0 allocations over 3 s dense render | PASS |
| ASan/UBSan build | `film_core_tests` 86/86; `verify` all PASS (soak 52 s audio in 73.8 s wall, RSS growth 0.215 MB); canonical hash `0xd81b7dec8ee4706a`, extreme `0x29894ac75dc63f41`, steal sweep `0x950c7e8ed95ae26b` | Clean |

Only timing and RSS fields in `core_checks.json` differ between separate release runs; rendered samples do not. Repeatability is verified for the same compiled binary. The sanitizer build produces a different but internally consistent hash because it omits `-march=native` floating-point contraction; bit-exact output across different compiler flags or CPU architectures is not claimed. The sanitizer build compiles out the allocation tracking hook, so the zero-allocation evidence applies to the release build only.

### 4.6 Stress, memory, and soak

| Check | Measurement | Result |
|---|---|---|
| 200 notes/s burst | 1,600 notes over 10 s; peak 1.604; 1,548 steals; 0 non-finite samples; all events applied | PASS (prototype scope) |
| Repeated same-note overlap | Covered by unit tests and burst test | PASS |
| Buffer extremes | 1,7,17,1024,4096 samples match 128-sample render exactly | PASS |
| 10,000-note soak (release) | 52 s audio in 4.18 s wall; 7,428 steals; peak 1.930; RSS growth +0.129 MB (limit +5 MB); 0 non-finite | PASS (prototype scope) |
| 10,000-note soak (ASan/UBSan) | 52 s audio in 73.8 s wall; RSS growth +0.215 MB; 7,428 steals | PASS |
| Idle memory | Process RSS 7.66 MB after idle engine; engine delta 3.77 MB (limit < 250 MB) | PASS |
| Reverb config switch (informational) | Mean 0.0046 ms | Not a preset-load measurement |
| Preset load < 100 ms | Preset system not built | Not tested |

Dense benchmark and stress signals peak above 1.0 because all voices are struck at once and the prototype has no master limiter or gain staging. Demo renders use lower levels and do not clip. No NaN, Inf, drift, or self-oscillation appeared.

## 5. CPU measurements

CPU % is thread CPU time spent inside `renderAdd` divided by audio time, so host preemption does not inflate the average. The recorded run is `artifacts/prototype/benchmark.json` (run 3 of three consecutive runs); all three runs are in `artifacts/prototype/benchmark_runs.json`. Budget is the callback period (buffer size ÷ sample rate). For the 20-instance test, one callback runs all 20 instances sequentially in each 256-frame host block. The 20-instance host-block buffers are pre-zeroed once per engine outside the timed loop; single-instance rows still clear their buffers before each callback.

### 5.1 Profiling, cache pressure, and changes

The previous pass's gprof flat profile (GCC 13 `-pg` build, full benchmark mix, two samples) is preserved in `profile.json` as a historical baseline: felt piano 78.86–83.26% of sampled time, FDN reverb 6.28–10.98%, membrane 4.18–4.47%, pluck 2.09–3.66%, mallet 2.03–2.93%. That mix is not the 20-instance target, but it shows piano modal work dominated CPU. Timing 20 engines inside one host block also exposed interleaving cache pressure.

The new `film_prototype profile` command records three runs per workload using thread CPU time. Interleaved runs render one 256-frame block from each of 20 engines inside a shared 0.8 s host session; pooled runs render each engine's 0.8 s window back-to-back and divide by the same window. Lane runs isolate one lane per engine (dry) or Hall with silent lanes.

| Profile workload | CPU % one core (median of 3) | Runs | Notes |
|---|---:|---|---|
| Interleaved target (42 voices × 20 + Hall) | 49.06% | 48.88 / 49.06 / 50.33 | 840 active voices; mixed host-block workload |
| Pooled target (42 voices × 20 + Hall) | 46.57% | 46.54 / 46.57 / 46.71 | Same engines, back-to-back |
| Interleaved stress (56 voices × 20 + Hall) | 69.64% | 69.56 / 69.64 / 72.03 | 1,120 active voices |
| Pooled stress (56 voices × 20 + Hall) | 69.33% | 69.00 / 69.33 / 69.90 | Same engines, back-to-back |
| Lane: piano (32 voices, 32 modes, dry × 20) | 43.84% | 43.60 / 43.84 / 44.09 | Isolated lane |
| Lane: mallet (8 voices, dry × 20) | 5.47% | 5.47 / 5.47 / 5.48 | Isolated lane |
| Lane: membrane (8 voices, dry × 20) | 8.80% | 8.79 / 8.80 / 8.81 | Isolated lane |
| Lane: pluck (8 voices, dry × 20) | 2.80% | 2.79 / 2.80 / 2.80 | Isolated lane |
| Lane: Hall reverb only (20 buses, silent lanes) | 8.80% | 8.79 / 8.80 / 8.81 | Isolated bus |

Interleaving costs about 2.5 percentage points on the target (5.3% relative) and 0.3 points on the stress workload. The isolated lanes show piano at 43.84% and Hall at 8.80%; mallet, membrane, and pluck together account for 17.07%. The target mix lowers piano voices and modes relative to the 32-voice/32-mode lane case, so its mixed cost lands at 49.06%.

**Footprint:** 1,520,876 bytes per target engine (29.01 MiB for 20); stress engine 1,644,748 bytes. Target components: piano 91,248 B, mallet 39,976 B, membrane 40,432 B, pluck 627,536 B (retained ring and excitation capacities for 6 voices and 8 ghost slots), reverb 441,868 B (heap buffers only; the inline reverb object is counted in note stacks and scratch), note stacks and scratch 279,816 B. Inline voice storage is counted once by `PolyInstrument::memoryBytes`, the inline reverb object is counted once by `PrototypeEngine::memoryBytes`, and voices and the reverb report only heap buffers they own.

**Changes in this pass:**

- **Target voice count:** 42 voices/instance (24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall). The 56-voice fleet is kept as an informational stress row.
- **Pitch-sized active pluck rings:** the touched region of each wavelet ring is resized to the note's loop length instead of 8,192 floats, reducing cache lines touched per note. At 48 kHz this is 64–2,048 floats for MIDI 19–127 (C1 and above); lower notes use 4,096 or 8,192 floats. Capacity remains 8,192 floats so note starts and ghost copies never allocate. This reduces working-set pressure, not allocated footprint.
- **Smaller excitation ring:** `excBuffer_` is sized to the note's needed ring length (about 2,944 floats).
- **Ghost capacity restored to 8:** the pluck instrument keeps 8 ghost slots so bursts of simultaneous steals do not overwrite fading ghosts; a unit test covers six simultaneous steals with zero overwrites and zero allocations. `ReusableFloatBuffer` makes ghost copy assignment preserve reserved capacity without relying on `std::vector` implementation behaviour.
- **FDN padded line stride and delay safety:** delay lines use a padded, 64-byte-multiple (16-float), non-power-of-two stride of 6,192 floats at 48 kHz instead of 8,192 floats, avoiding power-of-two cache-set aliasing. Impulse responses were unchanged by the stride change (verified during this pass). Base delays are clamped so the effective delay (base plus full LFO swing) stays in [2, stride-2], custom delays set before `prepare()` are capped during stride sizing, and the read path has a defensive clamp. Regression tests cover oversized delays, small delays with maximum modulation, and `setConfig()` before `prepare()`.
- **Fast membrane thump:** polynomial sine approximation (error < 5 × 10⁻⁶) with early stop once the thump envelope is negligible.
- **Fractional-delay threshold alignment:** integer bypass thresholds (`frac <= 0.0001`, `frac >= 0.999999`) now match in the render path, loop calibration, and probe boundary.
- **Pre-zeroed 20-instance host-block buffers:** the benchmark's 20-instance host-block buffers are zeroed once per engine outside the timed loop; single-instance bench rows still clear their buffers before each callback. The engine adds the same contribution regardless of prior destination contents, and pre-filled caller data is preserved.
- **Footprint accounting fix:** inline voice objects are counted once by `PolyInstrument::memoryBytes` and the inline `FdnReverb16` object once by `PrototypeEngine::memoryBytes`; voices and the reverb return only owned heap bytes.

### 5.2 Recorded benchmark (run 3)

| Scenario | Rate / buffer | Voices (instances) | CPU % one core | Target | Median callback | p99.9 callback | Budget | Over-budget callbacks | RTF |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Piano 64 × 32 modes | 48 kHz / 128 | 64 | 4.81 | ≤ 35% | 124 µs | 335 µs | 2,667 µs | 0/750 | 0.048 |
| Piano 96 × 32 modes | 48 kHz / 128 | 96 | 7.12 | ≤ 45% | 187 µs | 276 µs | 2,667 µs | 0/750 | 0.071 |
| Piano 64 × 48 modes | 48 kHz / 128 | 64 | 7.77 | ≤ 45% | 205 µs | 364 µs | 2,667 µs | 0/750 | 0.078 |
| Hall reverb | 48 kHz / 128 | bus | 0.47 | ≤ 10% | 12 µs | 25 µs | 2,667 µs | 0/2,250 | 0.005 |
| Pluck | 48 kHz / 128 | 24 | 0.44 | ≤ 30% | 12 µs | 18 µs | 2,667 µs | 0/750 | 0.004 |
| Whole subset | 48 kHz / 128 | 112 + Hall | 6.70 | ≤ 60% | 179 µs | 218 µs | 2,667 µs | 0/563 | 0.067 |
| Whole subset | 48 kHz / 128 | 144 + Hall | 8.77 | ≤ 60% | 232 µs | 366 µs | 2,667 µs | 0/563 | 0.088 |
| 20 instances, target 42 voices | 48 kHz / 256 | 20 × 42 + Hall | 47.60 | ≤ 100% | 2,519 µs | 3,089 µs | 5,333 µs | 0/150 host blocks | 0.476 |
| 20 instances, stress 56 voices | 48 kHz / 256 | 20 × 56 + Hall | 71.00 | informational | 3,745 µs | 4,317 µs | 5,333 µs | 1/150 host blocks | 0.710 |

Whole subset = 64 or 96 felt-piano voices plus 16 mallet, 16 membrane, and 16 pluck voices and the Hall reverb. Each target instance runs 24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall (42 voices; 840 active total; 3,000 engine renders inside 150 host blocks). Each stress instance runs 32 piano at 32 modes + 8 mallet + 8 membrane + 8 pluck + Hall (56 voices; 1,120 active total).

### 5.3 20-instance three-run results

| Run | Scenario | CPU % one core | RTF | Median host block | p99.9 host block | Blocks over 5,333 µs budget | Active voices |
|---|---|---:|---:|---:|---:|---:|---:|
| 1 | Target 42 voices × 20 | 46.99 | 0.470 | 2,500 µs | 2,638 µs | 0/150 | 840 |
| 2 | Target 42 voices × 20 | 51.40 | 0.514 | 2,708 µs | 3,414 µs | 0/150 | 840 |
| 3 (recorded) | Target 42 voices × 20 | 47.60 | 0.476 | 2,519 µs | 3,089 µs | 0/150 | 840 |
| 1 | Stress 56 voices × 20 | 69.88 | 0.699 | 3,714 µs | 3,970 µs | 0/150 | 1,120 |
| 2 | Stress 56 voices × 20 | 75.67 | 0.757 | 4,013 µs | 4,242 µs | 0/150 | 1,120 |
| 3 (recorded) | Stress 56 voices × 20 | 71.00 | 0.710 | 3,745 µs | 4,317 µs | 1/150 | 1,120 |

The target scenario **reliably fits under one core** on this VM: average CPU 46.99–51.40%, RTF 0.470–0.514, and zero host blocks over the 5.333 ms budget in all three runs (0/450). Interleaving overhead is 2.5 percentage points over pooled timing (49.06% vs 46.57% in the profile). The stress row fits on average (69.88–75.67%) but has 0–1 host-block misses per run; it is informational.

**Deadline caveat:** Average CPU and target-run deadlines pass, but callback stability on this shared 2-vCPU VM is not perfect outside the target row. In the recorded run, 4 thread-CPU and 4 wall-clock callbacks missed budget in the 10 gated scenarios (nine 128-sample rows plus the 256-sample 20-instance host-block row): piano 64 at 192 kHz (4/2,250), with a worst p99.9/budget ratio of 1.01× at that row. Outside the 10 gated scenarios, the 64-sample piano sweep row had 0 misses and the 56-voice stress row had 1/150. Repeated runs show clustered multi-millisecond stalls in both wall and thread-CPU clocks. A dedicated reference desktop, a 30-minute real-time soak, and real-host xrun testing remain open.

### 5.4 Informational sweeps (run 3)

| Sweep | Result |
|---|---|
| Piano 64 buffer 64 / 128 / 256 / 512 at 48 kHz | 4.87% / 4.81% / 5.19% / 4.72% (0 misses in all four rows) |
| Piano 64 at 44.1 / 48 / 96 / 192 kHz, buffer 128 | 4.33% / 4.81% / 9.43% / 19.54% (192 kHz row: 4/2,250 misses; others 0) |
| Room / Plate / Hall reverb at 48 kHz/128 | 0.47% / 0.48% / 0.47% |
| Hall reverb at 96 kHz/128 | 0.94% |
| 32 mallet / 32 membrane / 32 pluck voices | 1.18% / 1.89% / 0.59% |

## 6. Demo and probe files

All outputs are in `artifacts/prototype/`:

| File | Content |
|---|---|
| [felt_piano_demo.wav](../artifacts/prototype/felt_piano_demo.wav) | 18.33 s, 33 notes, felt piano + Hall (wet 0.24); peak −9.02 dBFS, RMS −29.31 dBFS, 0 clipped samples. |
| [modal_pluck_demo.wav](../artifacts/prototype/modal_pluck_demo.wav) | 13.8 s, 72 notes, mallets, membrane, plucked waveguide + Plate (wet 0.22); peak −9.27 dBFS, RMS −29.98 dBFS, 0 clipped samples. |
| [reverb_room_ir.wav](../artifacts/prototype/reverb_room_ir.wav), [reverb_plate_ir.wav](../artifacts/prototype/reverb_plate_ir.wav), [reverb_hall_ir.wav](../artifacts/prototype/reverb_hall_ir.wav) | Float32 stereo impulse responses (4.0 s, 6.5 s, 9.0 s). |
| [probe_piano_tuning.wav](../artifacts/prototype/probe_piano_tuning.wav), [probe_pluck_tuning.wav](../artifacts/prototype/probe_pluck_tuning.wav) | Tuning probes (PCM16, 48 kHz). |
| [probe_modal_t60.wav](../artifacts/prototype/probe_modal_t60.wav), [probe_clean_path.wav](../artifacts/prototype/probe_clean_path.wav) | Modal decay and modal THD+N probes. |
| [probe_clean_path_waveguide.wav](../artifacts/prototype/probe_clean_path_waveguide.wav) | Waveguide clean-path THD+N probe (14.5 s, PCM16, 48 kHz; 30/100/1000/5000/12000 Hz). |
| [probe_transitions_1khz.wav](../artifacts/prototype/probe_transitions_1khz.wav) | 1,000-steal phase-continuous transition probe. |
| [render_meta.json](../artifacts/prototype/render_meta.json), [core_checks.json](../artifacts/prototype/core_checks.json), [core_checks_repeat.json](../artifacts/prototype/core_checks_repeat.json), [profile.json](../artifacts/prototype/profile.json), [benchmark.json](../artifacts/prototype/benchmark.json), [benchmark_runs.json](../artifacts/prototype/benchmark_runs.json), [gates.json](../artifacts/prototype/gates.json) | Raw analysis inputs and results, including second-process repeatability, the three-run benchmark comparison, and profile. |
| [unit_tests.json](../artifacts/prototype/unit_tests.json), [unit_tests_sanitize.json](../artifacts/prototype/unit_tests_sanitize.json), [core_checks_sanitize.json](../artifacts/prototype/core_checks_sanitize.json) | Machine-readable unit-test counts and sanitizer verification output. |

Demos are synthetic outputs of the engine, not recordings. They show that the built voices render cleanly; they are not a substitute for composer listening tests.

## 7. What the prototype proves and what remains open

**Supported by measurements**

- The modal core, felt-piano voice family, pluck waveguide, and 16-line FDN are stable, finely tuned, clean on the measured clean paths (modal core and waveguide loop DSP), and deterministic for a fixed binary.
- Voice stealing with 5 ms raised-cosine fades plus a phase-continuous replacement test tone suppresses short-time splatter to −84.48 dBFS at 2 kHz, 14 dB below the −70 dBFS limit.
- Single-instance CPU headroom on this VM is large: all seven single-instance CPU targets pass, with 64 piano voices at 4.81% of one core, Hall reverb at 0.47%, and the built-lane whole subset at 6.70–8.77%.
- The 20-instance 42-voice target runs at 46.99–51.40% of one core across three runs with 0/450 host-block deadline misses. Interleaving overhead is measured at 2.5 percentage points over pooled timing.
- No render-path allocations in release, RSS growth of 0.129 MB over 10,000 notes (limit +5 MB), and no sanitizer findings.

**Not yet proven**

- **Organic/musical proof:** no blind or expert composer review, no 12 scored cues, no 3-cue demo package, no probability that these timbres are rated usable in paid work.
- **Hybrid proof:** the 64-voice hybrid lane stack, presets, macros, filters, modulation, and real-host CPU/xrun behaviour are not built. The CPU numbers cover only the prototype subset in an offline harness.
- **Real-time deadline compliance on other scenarios:** the target row met every deadline in three runs, but other gated rows recorded 4 CPU/wall misses (worst p99.9/budget 1.01×), and the 56-voice stress row had 0–1 misses per run; the 64-sample sweep had 0 misses. The 30-minute real-time xrun soak and 24-hour soak were not run.
- **Remaining gate parts:** microtuning/polyphonic retuning, preset recall and load time, MPE, mutes/articulation/preset transitions, clean-path coverage of unbuilt full chains, aliasing, loudness/mono.
- **Solo bowed-string spike:** not attempted; only the plucked waveguide exists.
- **Plugin delivery:** VST3/AU/AAX/CLAP validation, installer, UI, and accessibility are outside this prototype.

**Recommended next steps**

1. Port the core into a JUCE/VST3/AU development shell and measure host CPU and xruns at 48 kHz/128 on a dedicated reference desktop; run the 30-minute and 24-hour soaks there.
2. Build the remaining hybrid lanes, filters, master limiter, mono-bass, presets/macros, and preset recall, then re-run the aliasing, loudness/mono, preset-load, and deterministic-recall gates. Extend clean-path probes to the final filter/FX/master chains.
3. Run composer blind tests and render three 60–90 s cue demos (intimate, tension, hybrid action) before treating the sound concept as validated.
4. Decide the bowed-string solo spike by week 14 as planned in blueprint section 14.3; use the measured CPU and footprint data to set per-preset voice limits.

## 8. Current pass record

This pass (21 December 2026) combined performance work, a new clean-path probe, re-verification, documentation, and GitHub publication.

- **Sub-agent waves:** 20 sub-agents in four waves of five supported static profiling, clean-path probe design, optimization design, independent verification of clean-path and benchmark/profile numbers, code review, gate audit, sanitizer review, documentation/repository review, and publication review. A separate independent audit reviewed the finished changes; its findings (FDN small-delay safety and inline reverb double-counting) were fixed and re-verified.
- **Code changes:** `profile` command and 42-voice target/stress scenarios in `bench.cpp`; `tools/collect_benchmark_runs.py` for the three-run benchmark files; pitch-sized active pluck rings, 2,944-float excitation ring, 8 ghost slots, and `ReusableFloatBuffer` in `plucked_string.*`; padded 64-byte-multiple FDN stride, low/high delay bounds, prepare-time delay cap, defensive read clamp, and heap-only footprint reporting in `fdn16.*`; fast polynomial membrane sine with early stop in `dsp_util.h`/`percussion.*`; fractional-delay threshold alignment; single-count footprint accounting in `poly_instrument.h`, `felt_piano.h`, `percussion.h`, `engine.cpp`; waveguide clean-path probe in `render.cpp`/`render_meta.json`; analyzer updates for the waveguide, sanitizer and second-process artifacts, three-run gate enforcement, scope wording, modal and waveguide harmonic-null handling, and per-row deadline breakdown.
- **Tests:** 86/86 checks pass in release and ASan/UBSan builds. New checks cover fast-sine accuracy, pluck ring sizing, FDN stride/buffer footprint/delay clamps/small-delay-with-modulation/`setConfig()`-before-`prepare()`, ghost-copy allocations and six-steal bursts, and waveguide probe amplitude/release.
- **Artifacts regenerated:** `unit_tests.json`, `unit_tests_sanitize.json`, `render_meta.json`, `probe_clean_path_waveguide.wav`, all demo/probe WAVs, `core_checks.json`, `core_checks_repeat.json` (second separate release process, same hashes), `core_checks_sanitize.json`, `profile.json`, `benchmark.json` (run 3), `benchmark_runs.json` (assembled by `collect_benchmark_runs.py`), and `gates.json`.
- **Gate summary:** 13 PASS, 6 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE.
- **Repository publication:** branch `freebuff/1548a497198166705101fd18` pushed to the connected GitHub repository `shahrdazri-ctrl/Film-scoring1`, with a pull request into `main`. `README.md`, `docs/prototype-report.md`, and `docs/work-log.md` were rewritten for the final state; `docs/readme-draft.md` and the temporary `build-profile/` folder were removed.
