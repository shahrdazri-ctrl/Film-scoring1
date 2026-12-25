# Preset realism audit — code-only improvements

**22 December 2026**

**Scope.** This audit asks how to make the three built-in presets — **Felt Hall**, **Intimate Felt**, and **Bright Meantone** — sound more like real instruments using code only. The pure-code rule stays intact: no samples, recorded impulse responses, sample-derived wavetables, or external audio. All proposed sounds come from equations, parameters, deterministic variation, and procedural buffers.

**Status.** This is a read-only audit and design plan. No source code, presets, or artifacts were changed by this audit. Every numeric target below is an initial design direction to measure, not a listening-tested result.

**Follow-up status (24 December 2026).** The presets 0–2 redesign, model/space Stages A–D, presets 3–6 (Solo Felt, Solo Mallet, Solo Drum, Solo Pluck), deterministic per-note voicing variation (`noteVariation = 0.30`), the repeat-audibility/mallet-T60 pass, the piano-realism/96 kHz/high-register repeat-probe/mallet-margin pass, and the latest **sustain-pedal and shared sympathetic string bus** pass are implemented. The piano now has two 8-band (6 active) soundboard bodies (`bodyScale`), 8 unison twins at full modes and 6 in reduced modes (ModalBank 6-mode fast path for twins), felt/velocity-shaped hammer contact and noise, a piano-only engine sustain pedal, and one shared 24-string sympathetic bus tuned to the active tuning table at fixed MIDI 60–83 (C4–B5; `sympatheticLevel` gain 0–2, bypass at 0); the earlier 3 per-note sympathetic string modes and 11-partner-bank scheme are removed. The historical gap bullets in §3.7 are superseded for those items, including sustain pedal and shared bus. Repeat probes now cover 21 conditions: base 48 kHz, 96 kHz at the same MIDI, and a higher MIDI register (+12) for every preset, all under the same strict thresholds; all 7 base and 14 extended rows pass. The analyzer also requires each parsed WAV header rate (`fileSampleRate`) to equal the declared `sampleRate`. Solo Mallet base pair RMS difference is 0.203 dB (96 kHz 0.209 dB, high 0.336 dB) with tail spread 4.13 / 4.13 / 4.11 dB; pluck variation fixes `pickWidth` to avoid a 96 kHz integer pulse-width jump. The Felt Hall mallet rendered T60 early-fit minimum is R² 0.8842. Full-preset A4 tuning diagnostic is −0.520 / −0.077 / −0.130 cent (Felt Hall 0.020 cent outside ±0.5, ungated; calibration probes exact). New `sustainBusChecks` pass (existing thresholds unchanged): sustain bonus **44.16 / 72.32 / 68.68 dB** (limit ≥ 20 dB) and bus differential **−30.89 / −31.73 / −32.95 dB** relative RMS = 0.02856 / 0.02591 / 0.02251 (limit ≥ −40 dB). Piano dry level deltas are −0.364 / +0.116 / +0.425 dB; rendered piano T60 minimum early R² 0.9077 and late R² 0.9626. Unit checks are **297/297** in release, ASan/UBSan and TSan; gate totals remain **18 PASS, 1 PARTIAL (`cpu_callback_deadlines`), 0 FAIL, 2 NOT RUN, 2 NOT APPLICABLE**; 20-instance target CPU is 79.77 / 74.91 / 75.41% with 23/14/14 CPU-time misses; cue RMS is −25.00 / −25.00 / −25.00 dBFS (spread 0.005 dB); footprint is 1,783,908 B per target engine (34.03 MiB / 20 instances); the latest profile run was noisy under host contention (interleaved target 104.4%). Limits: the bus covers fixed C4–B5 only, does not follow per-note pitch bends, and is a driven resonator bank; the sustain pedal is a piano-only engine event (no MIDI parser, half-pedal, sostenuto or UI); no listening test exists. Current measurements and limits are in `preset_realism_audit.json`, work log §15 and `docs/prototype-report.md` §17; this document remains the historical audit and design plan.

**Cinematic pass scope note (25 December 2026).** The factory now has 12 presets: the seven legacy presets above (0–6) plus five cinematic presets (7–11: Black Tide, Suspended Floor, Ascent Engine, Passing Front, Monolith Fall). The preset-realism probe continues to cover legacy presets 0–6 only (`kLegacyPresetCount`), so all measurements in this audit remain scoped to those seven; the cinematic presets are measured separately by `film_cinematic_probe` / `tools/audit_cinematic.py` and covered by the listening pack in `docs/listening-protocol.md`. See `docs/work-log.md` §16.

**Method.** Twenty read-only subagents worked in four waves of five:

- Wave 1: preset architecture, felt piano, mallet, membrane, plucked string.
- Wave 2: reverb/space, tuning, dynamics/humanization, stereo image, preset identity and macros.
- Wave 3: objective metrics, CPU/memory budget, test coverage, parameter schema, risk and pure-code compliance.
- Wave 4: concrete redesigns for Felt Hall, Intimate Felt, Bright Meantone, preset playability, and the final roadmap.

The parent agent checked the key numbers and claims against the code and artifacts.

---

## 1. Verdict

The physical models already contain most of the raw material for realistic presets. The weak point is the preset layer:

1. **The three presets are mostly the same four-lane engine at different brightness, gain, and reverb.** Every lane moves in the same direction and sits near the same level. Nothing makes a preset piano-led, and no lane can be trimmed or sent to the room separately.
2. **The macro layer erases preset identity instead of extending it.** Absolute anchors send every preset to the same values at macro 0 and 1. Dynamics also clips high velocities, and Air, Weight, and Motion do not match their labels.
3. **The presets can express very little.** Between them, the four voice parameter structs expose only 6 / 3 / 5 / 4 controls. Strike position, unison, body, excitation, damping release, stereo spread, and room early reflections are hardcoded.
4. **The largest realism gains are cheap per-note features plus three targeted DSP upgrades:** procedural early reflections and stereo-preserving reverb input, true stereo radiation for the modal percussion, and a physical pluck pulse. Extra piano modes and a second reverb are expensive and should not lead the pass.
5. **The current evidence does not measure the presets.** The realism probe renders fixed lane parameters directly and bypasses `makePreset()`. Several metrics also mislead decisions, especially stereo width and pitch glide.

The first fixes should therefore be: **measure the real presets, make preset state single-owner and deterministic, replace velocity scaling with a real curve, and make macros base-relative.** Then widen the preset surface and upgrade the models.

---

## 2. What the three presets do today

All values come from `makePreset()` (`src/core/preset.cpp:66-138`).

| Control | Felt Hall | Intimate Felt | Bright Meantone |
|---|---|---|---|
| Space | Hall | Room | Plate |
| Tuning | 12-TET | 12-TET | Quarter-comma meantone |
| Master gain / width / reverb wet | 1.00 / 1.0 / 0.26 | 0.85 / 0.90 / 0.16 | 1.10 / 1.10 / 0.22 |
| Velocity scale | 1.00 | 0.95 | 1.05 |
| Piano modes / felt / hammer noise / level / decay scale | 32 / 0.72 / 0.35 / 0.55 / 1.00 | 24 / 0.88 / 0.25 / 0.55 / 1.10 | 32 / 0.30 / 0.45 / 0.60 / 0.90 |
| Mallet hardness / decay / level | 0.62 / 1.15 / 0.55 | 0.30 / 1.00 / 0.50 | 0.85 / 1.15 / 0.60 |
| Membrane decay / damping / pitch drop / noise / level | 0.90 / 0.60 / 0.03 / 0.45 / 0.60 | 0.90 / 0.65 / 0.03 / 0.35 / 0.55 | 0.85 / 0.55 / 0.03 / 0.50 / 0.62 |
| Pluck damping / position / decay / level | 0.55 / 0.21 / 1.00 / 0.55 | 0.75 / 0.25 / 1.00 / 0.50 | 0.30 / 0.14 / 0.85 / 0.60 |

Consequences that matter for realism:

- **Intimate Felt does not have shorter piano decays.** Its piano `decayScale` is 1.10, giving a C4 fundamental design T60 of about 5.35 s versus 4.86 s for Felt Hall. Pluck decay is identical to Hall. Only mallet (1.00 vs 1.15 s) and membrane (about −3.4%) shorten. The README claim at `README.md:216` is false for the two leading lanes.
- **Bright Meantone is not a larger space than Hall.** Effective send is `reverbWet × reverb.inputGain`: Hall `0.26 × 0.25 = 0.065`; Bright `0.22 × 0.24 = 0.0528`. Its mallet decay is identical to Hall, and its membrane base T60 is only about 2.4% shorter.
- **No preset is piano-led.** After `outputGain × lane.outputLevel`, every lane sits within about 1.1 dB of the piano before note velocity. All four lanes always render (`src/core/engine.cpp` dry bus), and there is no lane trim or enable.
- **The presets are level-confounded.** Master gains 0.85 / 1.00 / 1.10 make Intimate quieter and Bright louder before any timbre judgement; Bright’s extra gain is not a realism feature.

---

## 3. Ranked findings

### 3.1 Macro anchors erase preset identity — critical

`presetWithMacros()` uses fixed absolute anchors around the base value (`src/core/preset.cpp:23-31, 140-177`). At any macro value of 0 or 1, all three presets land on the same anchored values:

- Timbre 1: every preset gets piano felt 0.15, mallet hardness 0.98, pluck damping 0.15.
- Timbre 0: every preset gets 0.95 / 0.20 / 0.85.
- Air, Space, Width, and Weight collapse in the same way.

Movement is also uneven and can reverse when a base value sits near or beyond an anchor. Bright’s master gain starts at 1.10 and the Weight high anchor is 1.15, so its Weight 0.5→1 range adds only 4.5%. Coverage is inconsistent: Timbre ignores the membrane; Air moves `pluckPosition` instead of excitation brightness; Weight changes only membrane level among the instruments; Motion is one global 4.5 Hz tremolo (`src/core/engine.cpp:11`) with base depth 0 in all presets.

**Fix:** use base-relative spans around each preset’s own value (multiplicative for gains/wet/width/noise, additive or multiplicative around base for normalized timbre controls), keep 0.5 bit-exact neutral, and use one explicit route table. Preserve ordering between presets at every macro position.

### 3.2 Dynamics clips and setter ownership is unsafe — critical

- `applyEvent()` computes `clamp(event.velocity * velocityScale, 0.001, 1.0)` (`src/core/engine.cpp:493-495`). Bright Meantone’s base scale 1.05 clips every raw velocity above 0.952; Dynamics 1 uses 1.25 and clips everything above 0.80. Above those points, level **and timbre** stop responding because voices also clamp and use the clipped velocity. Existing Dynamics tests only check raw velocity 0.5 (`tests/core_tests.cpp:1938-1963`).
- `setTimbres`, `setReverb`, and `setReverbWet` write raw values into both base and active preset fields without re-deriving macros (`src/core/engine.cpp:174-228`). With a macro off neutral, these calls leave `currentPreset().macros` reporting a value that the timbre no longer matches; the next macro move jumps.
- `applyResolvedPreset()` stores the raw preset reverb but compares it with the clamped `reverb_.config()` (`src/core/engine.cpp:343-383`; `src/core/fdn16.cpp:115-137`). An out-of-range reverb never compares equal, so every later macro move triggers another config swap.
- `currentPreset()` returns the derived state, including macros. Feeding it back into `applyPreset()` makes derived values the new base, so the original preset voicing is lost when macros move later. `EngineConfig` also duplicates every preset field and `prepare()` copies them by hand.

**Fix:** one `basePreset_` owner plus pure `normalizePreset()` and one `derive → apply` path. Store normalized reverb; compare the full sanitized state. Add `basePreset()` for callers that need to reapply an edited preset.

### 3.3 The preset surface is too thin — high

`EnginePreset` (`src/core/preset.h:34-49`) exposes tuning enum, reverb, four master scalars, lane parameter structs, and macros. `FeltPianoParams` exposes 6 fields, `MalletParams` 3, `MembraneParams` 5, and `PluckedStringParams` 4. Missing capabilities include:

- **Lane control:** enable/disable, dry trim, reverb send, lane focus.
- **Voicing:** strike position, unison detune/level/phase, stiffness/stretch, body mix/scale, stereo spread, hammer/damper noise split, pluck pick tone/noise/width, mallet family, release time/damping.
- **Expression:** normalized velocity curve, per-lane curves, release velocity, articulation selection, sustain pedal, continuous expression.
- **Human variation:** deterministic velocity, timing, pitch, decay, and phase variation; round-robin is not needed separately from per-note variation.
- **Space:** early-reflection level, stereo input, per-space delay topology, decay shape, reverb width, per-lane sends.
- **Metadata:** role, space subtitle, tuning caveat, key guidance; strings should live in a read-only info view, not in the audio-state struct.

Because these are compile-time constants today, changing preset numbers alone cannot make the presets into three different instruments.

### 3.4 Preset identity and claims are not honest — high

- **Intimate Felt** reads as “quieter, slightly darker Felt Hall in a room,” not a close/shorter instrument. Its false “shorter decays” claim must be fixed in values or docs.
- **Bright Meantone** bundles brightness, plate space, and temperament into one name, yet its send is smaller than Hall’s and two supporting lanes barely differ from Hall. The temperament is valid but key-dependent (see 3.8).
- **Names foreground piano while all four lanes remain near equal.** A mallet note under “Intimate Felt” uses Intimate’s mallet trim, not a piano-only instrument.
- **Also small:** `src/core/preset.cpp:114-116` has broken indentation; README recall hashes are stale relative to the authoritative audit (the top README note marks later prose historical).

### 3.5 Dry instruments are mostly mono; width is largely reverb and pan — high

- Mallet, membrane, and pluck each build one mono modal/waveguide voice and apply one register pan at the end. Their split doublets beat only in mono. Recorded dry width values match the static pan law to four decimals: mallet C4 `0.0118`, membrane C2 `0.0682`, membrane C3 `0.0`, pluck C3/C4/C5 `0.0314 / 0.0224 / 0.0764`.
- Felt piano is the only dry voice with true L/R decorrelation, from panned unison twins. It is narrow (dry C4 width ≈ 0.077, correlation ≈ 0.988), twins start phase-aligned, and the body filter colours only the main bank, not twins or noise.
- The FDN sums input to mono (`0.5 * (inL + inR)`, `src/core/fdn16.cpp:343`), so source direction is discarded. The rooms are wide only because the return is decorrelated by output signs.
- Master M/S width runs after dry + wet mix, so one knob widens both and has no separate reverb width or low-frequency side control. Width macro 0 collapses the reverb to mono too.

**Fix:** split existing mallet/membrane doublets into L/R-weighted routing rather than adding modes; add pluck radiation/body taps before a second waveguide; give piano twins a deterministic start phase and body colour; add stereo-preserving reverb input; separate reverb width from master width.

### 3.6 Spaces lack early reflections and distinct character — high

- The FDN has no early-reflection path: pre-delay → high-pass → diffusers → 16 lines. From the checked-in IR WAVs, the first sample within 60 dB of peak arrives at about **26.8 ms (Room), 29.3 ms (Plate), and 54.3 ms (Hall)**. Room and Plate therefore have a late wet onset for close instruments.
- Room, Plate, and Hall share the same 16-line delay table and differ mostly by scalar size/RT60/damping/pre-delay. One damping corner (`9000 × 0.35^damping`) shapes all high-frequency loss; there is no independent LF/HF decay control.
- `Space` moves only wet level and uses fixed anchors. Moving RT60 or delay length through the macro would trigger the current wet-fade config swap and clear the tail, so parameter smoothing or a second FDN would be needed and is expensive.

**Fix first:** procedural early-reflection taps (short for Room, sparse for Hall, minimal/dense for Plate), per-space prime delay table, stereo injection, and a Space macro that scales send and early/late balance without swapping the reverb config.

### 3.7 Voice-model gaps remain — high

**Felt piano** (`src/core/felt_piano.cpp`):

- *(Historical; partly superseded by the 24 December pass — see the follow-up status above, work log §14 and prototype report §16.)*
- **Audit-time gap (superseded):** no sustain-pedal state, no shared sympathetic-string bus, and one fixed 35 ms release for every register. Later passes added preset release and damper controls, a six-band body, felt/velocity hammer dynamics, a piano sustain pedal and the shared 24-string sympathetic bus; the earlier per-note sympathetic string modes were removed in the sustain/shared-bus pass.
- No piano octave stretch; mode 1 is always exact table pitch. Inharmonicity only stretches upper partials.
- Strike position (0.118), stiffness law, unison detune/level, attack law, pan spread, release, noise cutoffs, and body bands are hardcoded.
- Twins start at zero phase, use only the first 8 partials, and bypass the body filter. Body colour is four broad low-mid bands.

**Mallet** (`src/core/percussion.cpp`):

- One fixed 18-mode hybrid table mixes free-bar and bell/harmonic ratios; it cannot be a marimba, glockenspiel, vibraphone, or bell.
- Strike weighting is `0.42 + 0.58·|sin((k+1)·0.23π)|`; it is not a signed strike-position comb, so real mode nulls and phase inversions are absent. At C4 the fundamental dominates; probe hard C4 has `hfRatio1k = 0.0007`.
- No stereo radiation, fixed 3-band body at 230/470/1150 Hz, fixed 45 ms release. Presets expose no click/noise or release control, and the cue notes are short enough that note-off often overrides `decaySeconds`.

**Membrane** (`src/core/percussion.cpp`):

- The `kMembraneRatios` table is approximate and includes a non-physical `4.480`; replace it with verified Bessel-zero ratios. The current loop also splits modes 0 and 3, which are radial and should not be degenerate doublets.
- No finite contact-attack envelope on the modal/thump/cavity sum; only the click has an attack. Doublets share one mono bank and pan. Shell bands are fixed at 78/148/275 Hz.
- The cavity is a pitch-tracking `0.56·f0` sine and the thump is an additive `f0` sine, giving every drum a synthetic sub layer. Note-off is a fixed 40 ms fade.

**Plucked string** (`src/core/plucked_string.cpp`):

- Excitation is windowed noise only; there is no physical displacement/pluck pulse. Damping simultaneously sets string high-frequency loss and excitation cutoff, so a bright pick on a mellow string cannot be expressed.
- Hard/soft HF brightness proxy reads `0.955×` even though centroid rises at C3. **Audit-time gaps:** one fixed body bank (105/215/430/900 Hz, mix 0.17), one generic T60 curve, one string polarization, static pan, fixed 35 ms release, no sympathetic coupling. Later passes added `bodyScale`, preset release/damper, and the shared sympathetic bus.
- Live retune and clean-path behavior are carefully preserved and must stay untouched.

### 3.8 Tuning is a fixed enum, not a preset control — medium

- Only three tables, all at A4 = 440 Hz and pure octaves (`src/core/tuning.h/.cpp`). No A4 reference, custom table, per-note offset, or stretch.
- Quarter-comma meantone is correct: C–E = 386.314 cents, C–G = 696.578 cents, A4 = 440 Hz. But it is key-dependent: the wolf fifth G♯–E♭ is about 737.64 cents, and C♯–F, F♯–B♭, G♯–C, and B–E♭ are wide thirds near 427.37 cents. MIDI events carry no note spelling, so this cannot be resolved inside the table.
- Existing tests measure only central intervals; no preset-level chord or wolf probe exists. Preset tuning changes retune held voices immediately, outside the smoothed transition, and the splatter of that step is unmeasured.
- Piano octave stretch belongs in the piano voicing, not global tuning; it must default to zero so tuning calibration probes stay exact. Clean-path checks are separate THD+N/level checks.

### 3.9 Performance features are missing — medium

At audit time there was no sustain pedal, release velocity, articulation/keyswitch, timing/velocity/pitch/decay humanization, or continuous expression. `Motion` is not performance drift. Timing jitter is the trickiest: the engine splits rendering at every event frame (cost grows with distinct jittered onsets), and note-offs are paired through a per-lane/per-MIDI FIFO stack. Apply one shared offset to paired note-on/off events, or attach explicit tags before enabling timing variation. Deterministic velocity variation, the piano sustain pedal and the shared sympathetic bus are now implemented; timing/pitch humanization, release velocity, articulation/keyswitch and continuous expression remain deferred.

### 3.10 The evidence does not test presets — high

- `film_realism_probe` renders fixed lane parameter sets (`src/standalone/realism.cpp:129-209`); it never calls `makePreset()` or `applyPreset()`. Cues also bypass presets. Preset recall, macro recall, transition splatter, and load timing are checked, but no objective timbre or realism evidence covers the three presets.
- `stereoWidth = side RMS / mid RMS` (`tools/audit_realism.py`) measures pan **plus** decorrelation. A panned mono source has correlation 1.0 and positive width. It cannot prove stereo radiation.
- `attackMs` uses a 1 ms RMS window and 0.25 ms hop, so sub-millisecond attacks snap to 0.25 ms and the piano’s contact envelope did not register (3.25 → 3.25 ms). `pitchGlideCents` reads 1.4–1.9 cents on piano, which has no glide, and misreads membrane/pluck glides by several times. `decayRippleDb`, `hfRatio1k`, and `bodyLowMid` are register- and level-sensitive and have no consistent “better” direction.
- `summary()` hard-codes note names, so adding preset probes breaks lookup silently. The JSON writer emits bare `NaN` values (confirmed present in `realism_audit.json`), which strict parsers reject. The analyzer has no pass/fail requirements.

### 3.11 Cost and regression constraints bound the fix — operational

- Recorded 20-instance target: **66.6–70.0% CPU** in the three gated runs, profile median 72.2% (runs 65.9–76.8%), with **8–16 deadline misses per 150 callbacks**; `cpu_callback_deadlines` is the only PARTIAL gate. Average headroom is about 28–33 points, but deadline margin is thin.
- Lane shares at the target are roughly: piano 51%, membrane 18%, Hall reverb 17%, mallet 10%, pluck 5%. Fleet footprint is 32.41 MiB (1,699,276 bytes per engine).
- Raising factory piano modes 32→48 costs about +25% of the piano lane; at target that is a large risk. Prefer no extra modes.
- A second full pluck waveguide would add an estimated 8.8–12.2 MiB to the fleet because ghost slots keep full buffers. Use stereo radiation/body taps first. A second full FDN would add an estimated 8.4 MiB and roughly +12 points total CPU; do not use it for Space morphing.
- Splitting existing mallet/membrane doublets is far cheaper than duplicating modes. Shared sympathetic banks are estimated at ~0.6–1.2 points CPU but add architectural risk.
- Cue RMS spread is **0.849 dB against a 1.0 dB limit**; re-level and rebuild cues/blind pack deliberately after sound changes. Do not hand-edit evidence.

---

## 4. Code-level roadmap

| Priority | Change | Main code areas | Realism gain | Cost / risk |
|---|---|---|---|---|
| **P0** | Preset-level probe and corrected metrics | `src/standalone/realism.cpp`, new preset suite, `tools/audit_realism.py` | Makes every later claim testable; removes pan/width confusion | No runtime CPU; artifact churn. Low risk |
| **P0** | Single preset owner, normalizer, clamped reverb storage | `engine.h/.cpp`, `preset.h/.cpp`, `fdn16.*` | Fixes history bugs and repeated swaps before adding fields | CPU-neutral; low–medium risk |
| **P0** | `VelocityCurve` replacing `velocityScale` + base-relative macros | `preset.h/.cpp`, `engine.cpp`, `poly_instrument.h` | Restores top dynamics and keeps preset identity under macros | One `pow`/note-on; medium test churn |
| **P1** | `LaneOptions`: enabled, trimGain, reverbSend; smoothed | `lane.h` (move `Lane`), `preset.h`, `engine.cpp` | Makes presets piano-led and lets each lane have its own space | Low CPU; low–medium risk; +small ramps/scratch |
| **P1** | Voicing sub-structs with neutral defaults + preset redesign | voice Params structs, note-start code, `preset.cpp` | Turns three presets into three different instruments | Per-note setup only; medium hash/test churn |
| **P1** | Pluck pulse excitation + decoupled pick tone/noise + body controls + radiation | `plucked_string.*` (clean path untouched) | Largest pluck realism gain; real pick difference | Note-on cost, low CPU; high regression risk on probes |
| **P1** | Mallet/membrane physical fixes within existing mode budget | `percussion.*`, `modal_bank.*` | Correct modes, real strike/contact, stereo doublets | Avoid extra modes; medium–high risk |
| **P1** | Reverb early reflections, stereo input, per-space prime delays | `fdn16.*`, `preset.cpp`, per-lane sends | Fixes late wet onset and shared resonant colour | Low single-digit CPU estimate; medium risk |
| **P1** | Piano twin phase/body, release/strike controls, optional stretch | `felt_piano.*`, `modal_bank.*`, tuning helper | Warmer, less synchronized flagship piano | Per-note cheap; medium tuning-probe risk |
| **P2 (optional, after P1)** | Sustain pedal (deferred releases) and velocity-only humanization | `engine.h/.cpp`, `poly_instrument.h`, voices | Makes piano/preset playability musical | Low CPU; medium state/pairing risk |
| **P2** | Release velocity, timing/pitch humanization, articulations, CC1/CC11, MPE | event/control layers, all voices | High long-term | High scope; defer |
| **P2** | Mallet families, pluck twin loop, dual FDN, 48-mode version (shared sympathetic bus and sustain pedal now implemented) | piano/reverb/percussion models | Real increments but costly | Only after Stages A–C measure clean. The shared 24-string sympathetic bus and piano sustain pedal were added on 24 December; the per-note sympathetic modes were removed. The remaining P2 items stay deferred. |

**Do first:** P0, then lane options + low-cost voicing fields + honest preset redesign.

**Defer beyond the first pass (P2 candidates that need separate evidence):** velocity humanization; then release velocity, timing/pitch humanization, articulations, CC1/CC11, MPE, mallet family tables, pluck twin loop, second FDN, 48-mode factory presets, `.scl/.kbm`, serialization. The piano sustain pedal and shared sympathetic bus are now implemented as engine-level prototype features; a MIDI CC64 parser, per-note pitch-bend-aware bus, and listening evaluation remain open.

**Do not do:** add modes to fake brightness; raise master width above ~1.1 to fake stereo; raise wet to fake room size; use absolute macro anchors; alter the clean-path pluck probe; load any audio/IR/sample-derived table; or weaken tests to hide hash/CPU/cue changes.

---

## 5. Starting design for the three presets

These are **initial measurement targets**, not final values. They assume `LaneOptions`, `VelocityCurve`, and the P1 voicing fields in section 4 exist. Apply existing-field changes first; they work even before the new fields land, but the result remains four-lane parameter trims until lane options exist.

### 5.1 Existing fields

| Field | Felt Hall | Intimate Felt | Bright Meantone |
|---|---:|---:|---:|
| Master gain | 1.00 | 0.92 | 1.00 |
| Reverb wet | 0.25 | 0.105 | 0.24 |
| Master width | 1.00 | 0.88 | 1.05 |
| Velocity curve exponent (new) | 1.05 | 1.12 | 0.85 |
| Piano modes | 32 | 24 | 32 |
| Piano felt | 0.76 | 0.90 | 0.24 |
| Piano hammer noise level | 0.30 | 0.16 | 0.38 |
| Piano output level | 0.58 | 0.60 | 0.60 |
| Piano decay scale | 1.00 | 0.85 | 0.86 |
| Mallet hardness | 0.40 | 0.24 | 0.90 |
| Mallet decay seconds | 1.30 | 0.65 | 0.95 |
| Mallet output level | 0.55 | 0.50 | 0.48 |
| Membrane decay seconds | 1.05 | 0.55 | 0.72 |
| Membrane damping | 0.68 | 0.82 | 0.72 |
| Membrane pitch drop | 0.022 | 0.018 | 0.045 |
| Membrane noise level | 0.30 | 0.22 | 0.58 |
| Membrane output level | 0.60 | 0.55 | 0.44 |
| Pluck damping | 0.68 | 0.84 | 0.20 |
| Pluck position | 0.24 | 0.28 | 0.12 |
| Pluck decay scale | 1.05 | 0.60 | 0.80 |
| Pluck output level | 0.55 | 0.50 | 0.48 |
| Lane trims: piano / mallet / membrane / pluck (new) | 1.00 / 0.50 / 0.60 / 0.36 | 1.00 / 0.56 / 0.67 / 0.60 | 1.00 / 0.80 / 0.65 / 0.80 |

Resulting dry lane balance after `outputLevel × trimGain × outputGain`: Hall piano 0.580, mallet 0.275 (−6.5 dB), membrane 0.360 (−4.1 dB), pluck 0.198 (−9.3 dB); Intimate piano 0.552, mallet 0.258 (−6.6 dB), membrane 0.339 (−4.2 dB), pluck 0.276 (−6.0 dB); Bright piano 0.600, mallet 0.384 (−3.9 dB), membrane 0.286 (−6.4 dB), pluck 0.384 (−3.9 dB). Tune by RMS probe, not by ear only.

Key decay effects (fundamental base T60 at C4):

- Piano: Hall 4.86 s, Intimate 4.13 s (−15% vs Hall, fixes “shorter decays”), Bright 4.18 s.
- Mallet: Hall 1.30 s, Intimate 0.65 s (−50%), Bright 0.95 s (−27%).
- Membrane before velocity: Hall 0.815 s, Intimate 0.384 s (−53%), Bright 0.543 s (−33%).
- Pluck: Hall 3.06 s, Intimate 1.75 s (−43%), Bright 2.33 s (−24%).
- Piano octave stretch stays 0.0 in all initial targets so 12-TET and meantone claims stay exact; enable it only after a separate stretch calibration.

### 5.2 Space settings (preset-specific overrides; regenerate shared IR probes deliberately)

| Field | Hall | Room (Intimate) | Plate (Bright) |
|---|---:|---:|---:|
| RT60 (s) | 2.70 | 0.62 | 1.55 |
| Size | 1.00 | 0.46 | 0.68 |
| Damping | 0.46 | 0.58 | 0.20 |
| Pre-delay (ms) | 24 | 2.5 | 2.0 |
| Diffusion | 0.68 | 0.66 | 0.86 |
| Low cut (Hz) | 125 | 150 | 180 |
| Input gain | 0.23 | 0.28 | 0.28 |
| Output gain | 1.00 | 1.00 | 0.96 |
| Early-reflection level (new) | 0.32 | 0.55 | 0.18 |
| Early pattern (new, procedural) | sparse 12–50 ms | short 2.5–14 ms | dense, first ~10 ms |

All spaces keep stereo input enabled; Level 0 must reproduce the legacy path for A/B tests. Plate’s earlier onset and raised input gain remove the current “quieter send than Hall” problem.

### 5.3 New voicing fields (initial values)

| Lane | Stage | Field | Felt Hall | Intimate Felt | Bright Meantone |
|---|---|---|---:|---:|---:|
| Piano | P1 | `bodyMix` | 0.16 | 0.16 | 0.10 |
| Piano | P1 | `unisonLevelScale` | 1.15 | 0.85 | 0.95 |
| Piano | P1 | `unisonDetuneScale` | 1.00 | 0.80 | 0.82 |
| Piano | P1 | `twinPhaseRandom` | 0.35 | 0.25 | 0.35 |
| Piano | P1 | `attackScale` | 1.00 | 1.00 | 0.80 |
| Piano | P1 | `releaseSeconds` | 0.045 | 0.022 | 0.030 |
| Piano | P1 | `damperNoiseScale` | 1.10 | 0.75 | 0.80 |
| Piano | P1 | `stereoSpread` | 1.05 | 0.75 | 1.10 |
| Piano | P1 | `octaveStretchCents` | 0.0 | 0.0 | 0.0 |
| Mallet | P2 | `family` | Hybrid | Marimba* | Glockenspiel* |
| Mallet | P1 | `strikePosition` | 0.21 | 0.20 | 0.16 |
| Mallet | P1 | `contactSecondsScale` | 1.10 | 1.15 | 0.80 |
| Mallet | P1 | `clickLevelScale` | 0.55 | 0.50 | 1.25 |
| Mallet | P1 | `bodyMix` / `bodyScale` | 0.14 / 0.92 | 0.12 / 0.90 | 0.05 / 1.30 |
| Mallet | P1 | `releaseSeconds` / `stereoSpread` | 0.10 / 0.15 | 0.09 / 0.40 | 0.02 / 0.35 |
| Membrane | P1 | `strikePosition` | 0.35 | 0.30 | 0.68 |
| Membrane | P1 | `contactSeconds` | 0.0020 | 0.0010 | 0.0008 |
| Membrane | P1 | `cavityLevelScale` / `thumpLevelScale` | 0.85 / 0.90 | 0.55 / 0.65 | 0.50 / 0.60 |
| Membrane | P1 | `bodyMix` / `bodyScale` | 0.14 / 0.92 | 0.09 / 0.90 | 0.08 / 1.30 |
| Membrane | P1 | `releaseSeconds` / `stereoSpread` | 0.060 / 0.12 | 0.025 / 0.30 | 0.025 / 0.35 |
| Pluck | P1 | `pickNoiseMix` / `pickToneScale` / `pickWidth` | 0.35 / 0.65 / 0.015 | 0.40 / 0.40 / 0.10 | 0.30 / 1.30 / 0.02 |
| Pluck | P1 | `bodyMix` / `bodyScale` | 0.21 / 0.95 | 0.21 / 0.86 | 0.12 / 1.30 |
| Pluck | P2 | `twinLevel` / `twinDetuneCents` | 0.25 / 1.0 | 0.18 / 1.5 | 0.22 / 1.6 |
| Pluck | P1 | `stereoSpread` / `releaseSeconds` | 0.15 / 0.045 | 0.30 / 0.020 | 0.30 / 0.020 |

\* P2 fields are not part of the first preset redesign. Keep mallet `family = Hybrid` until family tables exist. For P1 stereo use pluck radiation/body taps and skip the twin fields; add twin values only if a compact twin implementation passes the memory budget.

### 5.4 Macro semantics

Map every macro from base, not from absolute anchors:

- **Dynamics:** velocity-curve exponent and, if desired, curve floor/ceiling; never a scalar above 1.0. Raw velocity 1.0 stays 1.0.
- **Timbre:** felt/hardness/damping/contact hardness and membrane brightness around each base; keep preset ordering.
- **Air:** multiply piano hammer/damper noise, mallet click, membrane click, and pluck pick noise/tone by 0.25×–2×; never move physical `pluckPosition`.
- **Motion:** base 0 for now; leave the global tremolo documented honestly until a spatial/tone motion is designed.
- **Space:** scale base wet and early level (e.g. 0–2.1×, clamped); no RT60/delay-length change, so zero config swaps.
- **Width:** 0 at macro 0, base at 0.5, roughly 1.4× base at 1.0; mid untouched.
- **Weight:** master gain around base (e.g. 0.80–1.15×) and body/cavity/bodyMix in all lanes, not just membrane level.

### 5.5 Honest preset descriptions

- **Felt Hall:** “Piano-led warm felt piano in a procedural medium-large hall with early reflections; 12-TET at A4 = 440 Hz; soft supporting mallet, drum, and pluck colours.”
- **Intimate Felt:** “Close, soft, shorter-decay felt piano in a tight early-reflection room, with damped supporting lanes; 12-TET at A4 = 440 Hz.” (`decayScale 0.85`, piano T60 below Hall.)
- **Bright Meantone:** keep the existing ID 2. Display as **Bright Meantone** with subtitle **“Bright Plate · Quarter-comma meantone, A4 = 440 Hz”** if names must stay stable, or rename to **Bright Plate Meantone**. State that major thirds are pure near the central keys and that the G♯–E♭ wolf fifth (737.64 cents) makes A♭/D♭-type keys unsuitable.

---

## 6. Measurement and acceptance plan

Add **Suite B (preset-level probes)** alongside the existing Suite A (unchanged so old baseline comparisons still work):

- Render presets 0–2 through `PrototypeEngine::applyPreset()` + `reset()`, with solo-lane notes at soft/medium/hard velocity and at least two registers, dry and wet, with a note-off tail.
- Add preset chords (C major, A major, A♭ major) to test meantone intervals and the wolf; velocity sweeps (`0.2, 0.4, 0.6, 0.8, 1.0`) at Dynamics 0/0.5/1; macro sweeps at 0/0.5/1; repeated notes for deterministic variation.
- Add IR checks: first arrival, early energy fraction (0–30 ms), echo density, band-dependent T60, L-only vs R-only wet fields.
- Use float32 probes for low-level spectra; emit valid JSON with `null` for unavailable values (`allow_nan=False`).

Replace or supplement misleading metrics:

| Area | Metric | Acceptance direction |
|---|---|---|
| Stereo | Inter-channel correlation, decorrelation, side/mid, mono-fold loss, low-frequency side | Dry mallet/membrane/pluck correlation drops below 0.99 where stereo radiation is claimed; mono fold correlation ≥ 0.5; Width 0 gives correlation 1.0; Width leaves mid unchanged |
| Attack | Envelope onset and 10–90% time from a Hann/analytic envelope, stated resolution ≤ 0.25 ms | Validated with synthetic impulse/step; report resolution; no single target for all instruments |
| Envelope | T60 early/late, modulation rate/depth, fit quality | Intimate piano T60 < Hall; macro/velocity changes behave monotonically; T60 within design tolerance |
| Brightness | Spectral slope dB/octave, band shares, centroid | Bright piano/pluck above Hall and Intimate after RMS matching; hard > soft per lane |
| Pitch/tuning | Long-window fundamental error, interval cents, band-limited glide | A4 = 440.0 ± 0.1 Hz; C–E 386.314 ± 0.5 cents; C–G 696.578 ± 0.5; G♯–E♭ 737.638 ± 0.5; piano reads ~0 glide; tuning calibration probes stay within ±0.5 cents; clean-path THD+N/level checks stay unchanged |
| Dynamics | RMS and centroid along raw velocity sweep at Dynamics 0/0.5/1 | Strict increase including 0.8→1.0; at least ~0.5 dB RMS growth and ~2% centroid growth at top step under Dynamics 1 |
| Space | First arrival, early-energy fraction, band T60, stereo input direction | Room/Plate first arrival moves into single-digit ms (or calibrated target); early fraction differs by space; L-only/R-only wet fields differ; mono correlation ≥ 0.5 |
| Preset identity | RMS-matched pairwise distances in spectrum, T60, stereo, space | Every preset pair differs in at least two dimensions; ordering survives every macro at 0/0.25/0.5/0.75/1; 0.5 returns every base field bit-exactly |

Unit and engine invariants to add:

1. `testVelocityCurveNoSaturation`: strict monotonic effective velocity and rendered dynamics through raw 1.0; no clipping above 0.8 or 0.952.
2. `testMacroBaseRelativeIdentity`: monotonic, base-relative movement; preset ordering survives macro extremes; Timbre reaches membrane; Air reaches mallet/pluck noise; Weight reaches body weight beyond membrane gain; Space keeps wet ordering and triggers zero extra swaps.
3. `testPresetSetterMacroOwnership`: direct setters plus later macros stay consistent; out-of-range reverb causes zero extra swaps.
4. `testDryStereoDoubletsAndCleanPaths`: dry correlation/beat checks for mallet/membrane/pluck; pluck clean path remains dual-mono.
5. `testTuningSpecAndMeantoneWolf`: A4 parameter, full-spec retune, wolf fifth, piano-only stretch default zero.
6. `testSustainReleaseHumanizeDeterminism`: sustain defers and releases correctly; variation at zero is bit-exact; nonzero is bit-exact across buffers 37/128/512, reset, replay, and dirty preset history; overlapping same-pitch note-offs stay paired.
7. `testReverbEarlyReflectionsStereoInput`: first arrival, early fraction, L/R injection, mono fold-down, reverb config equality covering new fields.

---

## 7. Staged implementation and checks

| Stage | Work | Checks / rollback point |
|---|---|---|
| **A — Evidence and correctness** | Add preset probe/metrics; add normalizer and single state owner; fix setters and clamped reverb comparison. No intended sound change. | Canonical hash and legacy probe unchanged; zero render allocations; repeated macro calls produce zero extra swaps; preset suite runs dry/wet and emits valid JSON. Revert if recall changes. |
| **B — Preset/API realism** | Add `VelocityCurve`, base-relative macros, `LaneOptions`, neutral-default P1 voicing fields, metadata; redesign presets; update claims. P2-only fields stay unused. | Macro identity/monotonicity; Dynamics top-end test; preset pairwise differences; dirty-history and buffer-size determinism bit-identical; 0.5 neutral; 20-instance median of three runs adds ≤1 point; no extra piano modes. |
| **C — Model/space upgrades, one commit at a time** | P1 model work only: pluck pulse/radiation → mallet/membrane mode and doublet fixes → reverb early reflections/stereo input/distinct topologies → piano phase/body and optional stretch field (default 0). P2 playability work starts only after Stage C evidence is clean and needs its own plan. | Each step: tuning ±0.5 cent, T60 within 5%, clean-path probes, zero allocations, tuning/level probes, stereo correlation/mono fold-down, then three bench runs. Revert any feature that fails tuning, allocation, mono, or CPU rather than loosening a gate. |
| **D — Final evidence regeneration** | Render presets through real engine probes, regenerate WAV/JSON/IR/cues/render metadata/gates/profile/blind pack, update docs from artifacts only. | Release, ASan/UBSan, TSan checks; three consecutive bench runs; unit/core checks; `analyze_prototype.py`; blind-pack `--check`; cue RMS spread ≤ 1.0 dB; no clipped samples. |

**Budgets:** 20-instance median CPU ≤ baseline +3 points (target ≤75%, stretch ≤77%); fleet footprint ≤ +20% (about 39 MiB); keep 96 kHz piano at 0/1,125 missed deadlines and 192 kHz no worse than 5/2,250; zero render allocations; no RSS growth in soak. Because shared-VM stalls dominate misses, compare candidates with alternating A/B runs and pooled medians, not a single run.

---

## 8. Limits

- No listening test or composer review was done. Every perceptual statement is a hypothesis; the blind pack remains the final judge.
- No production code changed. The parameter values in section 5 are starting points derived from the current equations and should be tuned against Suite B before claims are updated.
- The report assumes the existing pure-code policy: procedural tables, analytic ratios, deterministic hash variation, and runtime buffers only. No audio files, measured IRs, or sample-derived tables.
- The first three waves of findings are mostly structural and certain; exact ER patterns, mallet family ratios, and post-change CPU costs still need measurement in implementation.
