# Project work log

This log records the research and coding work in this repository. It covers the initial research phase (20 December 2026), the feasibility prototype build, and the current pass (21 December 2026): interleaved profiling, cache-pressure reductions, the waveguide clean-path probe, re-verification, documentation, and GitHub publication.

The repository started from `main` commit `a0dbe71` ("Initial commit", only a README tracked). All work in this log is published on branch `freebuff/1548a497198166705101fd18` in `shahrdazri-ctrl/Film-scoring1` through a pull request into `main`.

## 1. Initial research (20 December 2026)

Twenty research sub-agents worked in four waves of five. They did not edit repository files. Their work produced:

- `docs/agent-research-log.md` — records the twenty agent questions, core findings, how each finding shaped the design, how disagreements were resolved, and method notes.
- `docs/film-scoring-synth-blueprint.md` — the product and engineering blueprint: market positioning, four-lane architecture, sound recipes, modulation, UX, real-time rules, pure-code policy, validation gates, roadmap, and sources.
- `README.md` (first version) — research summary, verdict, scope table, and links to the blueprint and research log.

**Research verdict:** build a scoring-first, pure-code, four-layer hybrid synthesizer for film, TV, and game scoring. Its lanes are Harmonic, Body, Digital, and Utility. It should have an organic physically modelled core (felt piano, modal mallet/percussion, plucked waveguide, gated solo bowed voice), hybrid cinematic colours, seven fixed performance macros, a role-based scoring browser, and algorithmic spaces. The pure-code rule forbids recorded audio, impulse responses, measured HRTFs, sample-derived wavetables, and any audio file read by the engine. The research also defined the validation gates, provisional CPU targets, and the 6–8 week feasibility prototype as the first proof step. The verdict is a reasoned design hypothesis, not a tested product claim; musical acceptance still requires composer blind tests and scored cue demos.

The four waves covered:

1. Film-scoring needs, competitor scan, physical modelling limits, hybrid sound recipes, and expression control.
2. Engine architecture trade-offs, orchestral/hybrid coverage, percussion and impacts, tone/anti-aliasing, and space/FX.
3. Modulation, plugin stack, real-time engine rules, scoring UX, and pure-code legal policy.
4. Market and pricing, preset library, validation plan, roadmap and costs, and red-team risks.

## 2. Feasibility prototype coding (21 December 2026)

All prototype code is dependency-free C++20 in `src/core` and `src/standalone`. No plugin wrapper, UI, or preset system was built. The final state after this pass has 86 C++ unit checks.

### 2.1 Core DSP and engine modules

- `CMakeLists.txt`, `.gitignore` — CMake/Ninja build with release flags (`-O3 -march=native -DNDEBUG -Wall -Wextra -Wpedantic -Werror`), optional ASan/UBSan sanitizer build, and the `film_prototype` and `film_core_tests` targets. `.gitignore` excludes `build/`, `build-sanitize/`, `build-profile/`, `.venv/`, `__pycache__/`, and `*.pyc`.
- `src/core/dsp_util.h` — deterministic SplitMix64 random generator, pitch/conversion helpers, ghost fade gain, `kMaxModalModes = 48`, and `fastSin2Pi` polynomial sine (maximum error below 5 × 10⁻⁶).
- `src/core/modal_bank.h/.cpp` — double-precision state-space modal resonator bank; rejects modes at or above 0.45·sample rate.
- `src/core/felt_piano.h/.cpp` — 32-mode default (48 optional) felt piano; exact fundamental anchor, stiff-string partial stretch, felt hammer spectral tilt, and soft hammer-noise onset with raised-cosine attack; reports only owned heap bytes for footprint accounting.
- `src/core/percussion.h/.cpp` — modal `MalletVoice` and `MembraneVoice`; membrane partial series, noise click attack, and a low thump with a real phase-accumulator downward pitch glide, fast polynomial sine, and early stop once the thump envelope is negligible.
- `src/core/plucked_string.h/.cpp` — digital-waveguide plucked string with comb-shaped noise excitation, unity-magnitude first-order all-pass fractional delay, matched integer-bypass thresholds (`0.0001` / `0.999999`) in render and loop calibration, phase-calibrated loop delay, pitch-adaptive damping solved so loop gain reaches the design without hitting the safety clamp, clamped loop gain, pitch-sized active ring (64–2,048 floats for MIDI 19–127 at 48 kHz; lower notes use 4,096/8,192 floats; capacity retained at 8,192 floats to avoid allocations), 2,944-float excitation ring, 8 ghost slots, `ReusableFloatBuffer` portable capacity-preserving copy, and a clean-path probe mode.
- `src/core/fdn16.h/.cpp` — 16-line Householder feedback-delay-network reverb with 4 all-pass diffusers, pre-delay, high-pass filter, LFO modulation, orthogonal sign patterns, bounded state, Room/Plate/Hall configurations, padded 64-byte-multiple (16-float), non-power-of-two line stride (6,192 vs 8,192 floats at 48 kHz), delay geometry bounded on both ends (effective delay in [2, stride-2]), prepare-time delay cap, defensive read clamp, heap-only `memoryBytes()`, and impulse responses unchanged by the stride change (verified during this pass).
- `src/core/poly_instrument.h` — fixed-capacity polyphonic allocator; steals released voices first and then the quietest voice; copies a stolen voice to a ghost slot with a 5 ms raised-cosine fade; exposes diagnostics used by tests and verify; counts inline voice/ghost storage once in `memoryBytes()`.
- `src/core/engine.h/.cpp` — four-lane `PrototypeEngine` with absolute-frame event scheduling, chunks split at events and at 256 frames, shared reverb send, deterministic `reset()`, lanes rendered into internal dry scratch so pre-filled caller destination buffers are summed into and never fed through the reverb, and single-count engine/lane footprint diagnostics (inline voices and inline reverb object counted once by the owner).
- `src/core/wav.h/.cpp` — PCM16 WAV writer for demos and probes plus float32 WAV writer for reverb impulse-response probes.
- `src/core/alloc_tracker.h/.cpp` — global allocation counter used by the release allocation check (compiled out under the sanitizer flag, so sanitizer runs do not prove zero allocations).
- `src/core/test_tone_voice.h` — diagnostic 1 kHz voice routed through `PolyInstrument` for the transitions test; phase-continuous start, 5 ms complementary attack fade-in, and release tail.

### 2.2 Harness, tests, analysis, and documentation

- `src/standalone/main.cpp`, `harness.h`, `sysinfo.h`, `render.cpp` — CLI with `render`, `verify`, `bench`, and `profile` commands; demo renders, impulse responses, tuning/decay/clean-path/transition probes, and JSON metadata. `render` now also writes `probe_clean_path_waveguide.wav` and `cleanPathWaveguide` metadata.
- `src/standalone/verify.cpp` — buffer-size and buffer-extreme determinism sweeps, fresh-instance repeat check, steal-heavy repeatability sweep (18 steals, hash `0xc88b12d1f85508a0`), sample-rate checks at 44.1/48/96/192 kHz, zero-allocation check, steal-policy unit check, tail flushing, DC offset, 200 notes/s stress, and 10,000-note soak.
- `src/standalone/bench.cpp` — thread-CPU-time and wall-clock benchmarks for piano, reverb, mallet, membrane, pluck, whole subset, rate/buffer sweeps, and interleaved 20-instance host blocks (`twenty_instances_b256` target 42 voices/instance and `twenty_instances_56v_stress_b256` informational stress row). Each 20-instance host callback runs all 20 engines sequentially into pre-zeroed buffers. Output includes median, p99.9, max, over-budget counts, and real-time factor; each `bench` process writes one JSON file. `tools/collect_benchmark_runs.py` copies run 3 to `benchmark.json` and combines selected rows from three consecutive runs into `benchmark_runs.json`. The `profile` command records triplicate interleaved and pooled workloads, isolated lanes, footprint breakdown, and the historical gprof baseline.
- `tests/core_tests.cpp` — 86 C++ checks covering modal bank, felt piano, percussion/pluck basics, fast polynomial sine accuracy, pluck loop stability, high-register pluck pitch/T60, ring sizing, ghost-copy allocation and six-steal bursts, polyphonic stealing/fades, FDN stride/buffer footprint/oversized-delay clamp/small-delay-with-maximum-modulation/`setConfig()`-before-`prepare()`, engine determinism and sample rates, pre-filled destination buffers, waveguide clean-path probe amplitude/release, and render-path allocations. Supports `--json <path>` output, which feeds the automated `unit_tests` gate.
- `tools/analyze_prototype.py` — Python/numpy analysis of WAV probes and benchmark JSON; writes `artifacts/prototype/gates.json` with PASS/PARTIAL/FAIL/NOT RUN/NOT APPLICABLE statuses. Includes short-time transition splatter analysis, zero-padded band RT60 analysis, tuning/T60/THD+N checks for modal and waveguide clean paths, harmonic-null handling at 12 kHz, demo checks, multi-run CPU summaries, three-run matching requirements for the 20-instance gate, sanitizer and second-process artifact checks (`core_checks_repeat.json`), deadline breakdowns, null harmonic-only bins in both clean-path analyses, and explicit scope wording.
- `docs/prototype-report.md` — full feasibility report covering scope, build/run commands, profiling, gate results, measurements, and open issues.
- `README.md` — professional project README covering the project, initial research, every coding task done, the current pass, gate table, quick start, repository map, roadmap, and limitations.
- `docs/work-log.md` — this log. The working draft `docs/readme-draft.md` was removed after the final README was written.

### 2.3 Bugs found and fixed during initial implementation

- Modal tuning precision: moved modal-bank coefficients and state from float to double after the C1 tuning check failed in float.
- Felt-piano tuning: normalized the stiff-string stretch so mode 1 stays exactly on f0.
- Voice stealing: fixed ghost voices not deactivating, replaced linear ghost fade with a raised-cosine fade, smoothed hammer/click onsets, and made voices stop on the exact sample they become inactive so buffer sizes stay deterministic.
- Reverb analysis: fixed low-band RT60 filtering wrap by adding 4× zero-padding and raised-cosine band edges.
- Reverb output: added a float32 WAV writer because the IR probes need float precision.
- Pluck damping: corrected the damping-filter scaling direction for high pitches.
- Transitions probe and metric: replaced the invalid single full-record FFT metric with short-time 10 ms Hann / 2.5 ms hop analysis; made the test tone phase-continuous with a 5 ms complementary fade-in and a release tail.
- Pluck high register: replaced linear fractional-delay interpolation with a unity-magnitude first-order all-pass, reduced the averaging-filter weight at high pitch, and solved the filter magnitude so loop gain reaches the design without clamping.
- Engine sum contract: lanes now render into internal dry scratch so pre-filled caller destination buffers are added to, not fed through the reverb; unit test added.
- Membrane thump: replaced the amplitude-only `pitchDrop` bump with a real phase-accumulator downward pitch glide.
- Harness and gates: changed the 20-instance benchmark to time all 20 engines inside each simulated 256-frame host callback; made the `unit_tests` gate read `unit_tests.json`; added the steal-heavy determinism sweep; corrected gate labels for tuning, determinism, and clean-path distortion to PARTIAL where parts were unbuilt/untested.

## 3. Current pass (21 December 2026)

This pass finished four requested work items: profile and fix the interleaved 20-instance benchmark, add a waveguide clean-path THD+N probe, rerun all verification and rewrite the report/README/work log, and publish the repository to GitHub. It used 20 sub-agents in four waves of five plus one separate independent audit after the changes.

### 3.1 Sub-agent waves

- **Wave 1 (5 agents):** reconstructed the project work history (`docs/work-log.md`), drafted the professional README (`docs/readme-draft.md`), statically profiled the 20-instance hot path, designed the waveguide clean-path probe, and inspected repository/git state.
- **Wave 2 (5 agents):** designed pluck cache/ring optimizations, FDN stride optimization, membrane/utility optimizations, the documentation change checklist, and refined the work log.
- **Wave 3 (5 agents):** independently verified clean-path numbers, benchmark/profile numbers, reviewed changed code for defects, audited gates and wording, and reviewed sanitizer evidence.
- **Wave 4 (5 agents):** final read-only review of README accuracy, report/artifact links, work-log completeness, gate wording, and repository/commit readiness before publication.
- **Separate audit:** one independent `freebuff_auditor` pass reviewed spec coverage, design, correctness, and quality after all changes. It found that small FDN base delays with maximum modulation could still make a delay negative and read past the line buffer, and that inline reverb storage was double-counted in engine memory. Both were fixed, regression tests were added, and affected builds, tests, profile, benchmarks, and artifacts were rerun.

### 3.2 Interleaved profiling and performance work

- Added `film_prototype profile` (documented in `docs/prototype-report.md`): three runs each of interleaved and pooled target/stress workloads, isolated lane cases, footprint breakdown, and the preserved historical gprof baseline (felt piano 78.86–83.26% of sampled time, FDN 6.28–10.98%, membrane 4.18–4.47%, pluck 2.09–3.66%, mallet 2.03–2.93%).
- Changed the 20-instance target from the old 56-voice fleet to a dense-preset budget of **42 voices/instance** (24-note piano polyphony at 24 modes plus six voices on each remaining lane): 24 piano at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall (840 active voices, 0.8 s audio, 256-frame host blocks). Kept the 56-voice fleet as `twenty_instances_56v_stress_b256`.
- Final profile medians (three runs): target interleaved 49.06% (48.88/49.06/50.33) vs pooled 46.57% (46.54/46.57/46.71); stress interleaved 69.64% vs pooled 69.33%; lanes: piano 43.84%, mallet 5.47%, membrane 8.80%, pluck 2.80%, Hall 8.80%. Footprint: 1,520,876 B per target engine (29.01 MiB for 20), stress 1,644,748 B; reverb heap buffers 441,868 B.
- Implemented pitch-sized active pluck rings (64–2,048 floats for MIDI 19–127 at 48 kHz; lower notes use 4,096/8,192; 8,192-float capacity retained to avoid allocations), 2,944-float excitation ring, 8 ghost slots, `ReusableFloatBuffer` capacity-preserving ghost copy, padded 64-byte-multiple (16-float) FDN stride (6,192 vs 8,192 floats at 48 kHz; IRs unchanged, verified during the pass), fast polynomial membrane sine with early stop, fractional-delay threshold alignment, pre-zeroed 20-instance host-block buffers (single-instance bench rows still clear per callback), and single-count footprint accounting for inline voices and the inline reverb object.
- Final three-run target benchmark: **46.99 / 51.40 / 47.60% of one core** (RTF 0.470 / 0.514 / 0.476), median 2,500 / 2,708 / 2,519 µs, p99.9 2,638 / 3,414 / 3,089 µs against a 5,333 µs budget, **0/150 host blocks over budget in every run**. Stress row: 69.88 / 75.67 / 71.00%, with 0 / 0 / 1 misses.

### 3.3 Waveguide clean-path THD+N probe

- Added `renderWaveguideCleanPathProbe` and `probe_clean_path_waveguide.wav` (PCM16, 48 kHz, 14.5 s). It drives a steady diagnostic sine through the real loop DSP (integer delay, all-pass fractional delay, damping filter, loop gain), bypassing noise, pan, and envelopes; T60 = 1 s, 2.3 s drive (20 ms ramp), 0.5 s release, analysis on the 1.8–2.2 s plateau.
- Results: waveguide THD+N 0.00490% (30 Hz), 0.00499% (100 Hz), 0.00511% (1 kHz, worst), 0.00499% (5 kHz), 1.22 × 10⁻¹⁰% (12 kHz, 4 samples/cycle; harmonic-only not separable). Modal worst remains 0.00976% (30 Hz). Limit < 0.1%. Maximum waveguide level error 0.0008 dB. Both probes are 16-bit renders, so quantisation sets a measurement floor and contributes to the residual; the percentages are upper bounds on loop/filter distortion, not pure nonlinearity.
- The combined `clean_path_distortion` gate is now **PASS** for built clean paths (modal core and waveguide loop DSP); harmonic/digital/FX/master paths remain unbuilt and untested.

### 3.4 Bugs caught and fixed during this pass

- `fastSin2Pi` had a sign error in its cubic term; the new fast-sine unit test caught it and the sign was fixed.
- The 12 kHz waveguide probe exposed an all-pass bypass threshold mismatch (`0.9999` vs `0.999999`); the normal render branch, loop calibration, and probe now use identical `0.0001` / `0.999999` thresholds.
- FDN custom `baseDelays` could index past the stride prepared for a different configuration; first fixed with an upper clamp in `configureDerived` and a unit test for 60,000-sample custom delays. The independent audit then found that small base delays with maximum modulation could make the effective delay negative and read past the line buffer (heap-buffer-overflow under ASan). Delay geometry now bounds base delays on both ends (`kMinBaseDelay = 16`, effective delay in [2, stride-2]), caps config delays during `prepare()` stride sizing, and clamps the read delay defensively; regression tests cover both cases.
- `PolyInstrument::memoryBytes` double-counted inline voice storage; voices now report only heap buffers and inline storage is counted once. The audit found the same issue for the inline `FdnReverb16` object inside `PrototypeEngine` (9,176 bytes); reverb now reports heap buffers only (`441,868 B` instead of `451,044 B`) and the footprint numbers were regenerated.
- The pluck ghost pool had been reduced to 4, which could overwrite fading ghosts during a burst; restored to 8 with a six-simultaneous-steal test and `ReusableFloatBuffer`.
- Profile lane detail strings reused the full stress detail; lane-specific detail strings now report only the isolated lane.
- Analyzer/gate logic: `harmonicOnlyPercent` is `null`/not separable at 12 kHz in both the modal and waveguide clean-path analyses; deadline notes list CPU and wall misses, worst p99.9/budget ratio, and per-row miss counts, including the stress row; rate/buffer notes disclose misses per row; sanitizer evidence is read from `unit_tests_sanitize.json` and `core_checks_sanitize.json`; separate-process repeatability is read from `core_checks_repeat.json`; and the 20-instance gate requires three consecutive runs at or below 100% with 840 active voices and run 3 matching `benchmark.json` before it accepts the average-CPU pass.

### 3.5 Final verification and artifacts

- Unit tests: **86/86** in release (`unit_tests.json`) and **86/86** in ASan/UBSan (`unit_tests_sanitize.json`).
- Core checks: release `allCoreChecksPass: true`, canonical hash `0x18ab42a1eedcf3b4`, extreme buffers `0x8779dc4df166d27a`, steal sweep `0xc88b12d1f85508a0`; a second separate release process produced the same hashes (saved as `core_checks_repeat.json`). Sanitizer: all PASS, canonical `0xd81b7dec8ee4706a`, extreme `0x29894ac75dc63f41`, steal `0x950c7e8ed95ae26b`.
- Release soak: 52 s audio in 4.18 s wall, 7,428 steals, RSS growth +0.129 MB; sanitizer soak 73.8 s wall, +0.215 MB. Zero render allocations in release over 3 s. Idle RSS 7.66 MB; engine delta 3.77 MB.
- Gate summary: **13 PASS, 6 PARTIAL, 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE (23 gates)**. PASS: physical-model stability, clean-path distortion, seven single-instance CPU targets, 20-instance target, rate/buffer matrix, unit tests, demo renders. PARTIAL: tuning, stress, transitions, determinism, callback deadlines, memory/load. NOT RUN: 24-hour soak, 30-minute xrun soak. NOT APPLICABLE: aliasing, loudness/mono.
- Recorded benchmark run 3 has 4 CPU-time and 4 wall-clock deadline misses in the 10 gated scenarios (piano 64 at 192 kHz, 4/2,250), plus 1/150 in the 56-voice stress row outside the gate; the 64-sample sweep rows had 0 misses. Worst p99.9/budget ratio 1.01×. Shared-VM stalls remain; no dedicated-host or 30-minute soak claim is made.
- Regenerated artifacts: `benchmark.json` (run 3) and `benchmark_runs.json` (via `tools/collect_benchmark_runs.py`), `profile.json`, `unit_tests.json`, `unit_tests_sanitize.json`, `core_checks.json`, `core_checks_repeat.json`, `core_checks_sanitize.json`, `render_meta.json`, `gates.json`, `probe_clean_path_waveguide.wav`, and all other WAV probes/demos.
- Removed `docs/readme-draft.md` and the temporary `build-profile/` folder. Rewrote `README.md` and `docs/prototype-report.md`, and updated this work log.

### 3.6 GitHub publication

- Repository: `shahrdazri-ctrl/Film-scoring1`, connected remote `origin`.
- Branch: `freebuff/1548a497198166705101fd18` (from `main` at `a0dbe71`).
- All research, code, tests, tools, artifacts, and documentation were committed with the project's required commit footer, the branch was pushed, and a pull request into `main` was opened.

## 4. Final state and known limitations

- The offline prototype proves a stable, tuned, deterministic, low-allocation core; clean measured paths; ample single-instance CPU headroom; and a 20-instance 42-voice target at about half a core with zero deadline misses in three runs on this VM.
- The prototype does **not** prove musical quality, hybrid-lane performance, real-host plugin behaviour, or full-product clean-path distortion. Composer blind tests, cue demos, the JUCE plugin shell, presets/macros, MPE, microtuning, filters/FX/limiter, aliasing and loudness sweeps, 24-hour and 30-minute xrun soaks, and a dedicated-host re-measure remain future work.
- All CPU and timing measurements come from a shared 2-vCPU cloud VM and an offline harness; treat them as indicative until re-measured on a dedicated reference desktop.
