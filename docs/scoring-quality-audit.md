# Can this instrument earn a place in a scoring template?

**Engineering and sound-design audit of Film-scoring1 · bd4b952 · offline C++20 prototype**

This is a historical snapshot. See [Strata 0.3.0](strata-scoring.md) for the subsequent fixes, the matching audio examples and current measurements.

Build the first composer trial around **a close felt piano that can carry a scene alone, with an optional mallet or pluck pulse**. A composer should be able to keep a delicate repeated note under dialogue, bring it forward on a cut, then revise the surrounding arrangement without changing its accents. The current engine can change those accents by over 10 dB on its own. That is the first problem I would tackle.

The repository has a strong base for that product. The double-precision modal core, tuned waveguide, algorithmic rooms, separate sends, deterministic rendering and diagnostic harness are worth keeping. All four existing families start with a strike or pluck and decay. The biggest missing musical capability is an **independently sustained, continuously playable layer**. Develop one from the existing resonators after the reliability work. Defer the planned 200 presets and attempted solo orchestral realism until a smaller set wins a listening trial.

[Listen to the 28-second comparison](../artifacts/scoring-audit/repeats.wav) · [Raw measurements](../artifacts/scoring-audit/measurements.txt) · [Reproducible probe](../tools/scoring_audit.cpp) · [Core checks](../artifacts/scoring-audit/verify.json) · [CPU run](../artifacts/scoring-audit/bench.json)

## Listen first

Twelve dry strikes per section at velocity 0.70, 250 ms held, 500 ms apart. Each seven-second section has one fixed gain to match stereo RMS at −34 dBFS. No per-note leveling. The file measures −4.0 dBTP. Listen at a comfortable level throughout, especially at the transition to the sharper pluck.

| Start | Sound | Listen for |
|---|---|---|
| 0:00 | Solo Felt, MIDI 72, stock | The fourth attack falls nearly 10 dB below the strongest. Does the pattern sound intentionally accented? |
| 0:07 | Same piano, base twin phase spread 0.40 → 0.06 | Is the line steadier? Is there still enough movement in the decay? |
| 0:14 | Solo Pluck, MIDI 67, stock | Separate the pick sound from the pitched ring. |
| 0:21 | Same pluck, base noise mix 0.35 → 0.10 | Does the pulse hold its level? Has it lost the texture that made it useful? |

These are parameter experiments using the project's synthesis code. Both retain the usual note variation. The matched sections make a tradeoff audible. They do not establish a preference, and neither experiment changes a shipping default. The statistics below use 32 isolated strikes per condition, so their ranges differ from the 12-strike demo.

## What to fix first

| Order | Finding | Risk in a cue | First deliverable |
|---|---|---|---|
| 1 | Phase and excitation randomness dominate some accents | A repeated piano note can disappear under dialogue | Control attack energy and retain movement in the tail |
| 2 | Stock patches exceed unity in normal chords | Distortion on PCM print, overload on insert effects | Calibrate gains on actual performances and meter the final output |
| 3 | One high partial limits the entire pitch bend | A melodic line or retuned chord goes out of tune | Separate fundamental tracking from per-mode band limiting |
| 4 | Unrelated notes change seeds, automation stalls, bypass freezes tails | Revisions and stem bounces become unreliable | Stabilize note identity, transitions and transport behavior |
| 5 | The expressive controls mainly shape the next strike | Limited ability to follow a scene after an attack | Separate dynamics, expression and articulation, then add a driven resonant layer |
| 6 | Existing tests certify a narrower workload than real scoring | A passing report can hide playback failures | Test in a host and run blinded musical comparisons before expanding the library |

The first four findings were reproduced. The creative direction and proposed acceptance limits below are engineering and product recommendations. There is no evidence yet of professional composer preference.

## 1 · Restore control over accents

**Measured.** At 48 kHz the following are max–min stereo RMS levels over the first 250 ms for fresh, equal-velocity notes with IDs 1–32. The engine was reset between strikes. No accumulated reverb, overlapping voices or performance timing can explain these differences.

| Solo and MIDI key | Stock | Note variation off | Reduced base phase or noise | Base phase or noise set to zero |
|---|---:|---:|---:|---:|
| Felt 60 | 5.66 dB | 5.81 dB | 0.34 dB | 0.20 dB |
| Felt 72 | 10.68 dB | 10.52 dB | 0.61 dB | 0.24 dB |
| Pluck 55 | 2.49 dB | 2.51 dB | 0.78 dB | 0.24 dB |
| Pluck 67 | 4.38 dB | 4.25 dB | 1.31 dB | 0.37 dB |

The stock mallet and drum stayed within 0.59 dB at the two keys tested per instrument. Keep those as internal controls. Turning off the general variation knob barely moves the piano or pluck result. Their internal randomness is independent. In the final two columns general variation remains enabled, so even a zero base can receive a small positive offset.

**Cause.** In [felt_piano.cpp L199–214 and L257–263](../src/core/felt_piano.cpp#L199) the first eight partials can have a strong partner. [ModalBank L160–175](../src/core/modal_bank.cpp#L160) gives each partner a phase in a one-sided interval. A spread of 0.40 allows up to 144° before variation. Two strong, almost equal-frequency components can cancel at onset. The pluck mixes a random burst with an integer-width deterministic pulse and shares the noise mix with the direct transient ([plucked_string.cpp L309–337, L703–738](../src/core/plucked_string.cpp#L309)). The broad variation control makes additional small changes in [voicing_variation.h L40–49, L119–128](../src/core/voicing_variation.h#L40).

**Build next.** Start with the comparison settings as audition variants. Give the piano a repeatable per-key unison geometry and constrain the first two partials' phase differences. Let detuning and separately damped partners generate motion over time. Retain more freedom in quiet upper partials and mechanical noise. For pluck, give the initial loop and the direct pick separate controls. Normalize the energy of the shaped excitation over one period with bounded compensation, and interpolate pulse width and comb position at fractional samples. Preserve velocity and intentional accents.

**Regression.** The existing repeat check uses three strikes, the first enabled lane and velocity 0.65. Its 0.5 dB pairwise limit applies only to mallet and membrane. The same-ID variation-on/off comparison answers a different question ([preset_realism.cpp L653–705](../src/standalone/preset_realism.cpp#L653), [audit_preset_realism.py L1582–1664](../tools/audit_preset_realism.py#L1582)). Start with a proposed 95th–5th percentile spread ≤1.5 dB and full range ≤3 dB for steady patches, measuring 0–30 ms and 30–250 ms separately, across 32 IDs, five velocities and C1–C7. Also test fast overlapping repetitions. Check perceived variety blind before adopting the limits. An explicit humanization setting may exceed them.

## 2 · Give the player headroom

**Measured.** Middle C, E and G (MIDI 60, 64, 67) triggered together. The solo cases use one lane. The three blends route each note to every enabled lane, a proposed layering stress case because the API itself takes a lane per note. Peaks below are sample peaks at the engine's floating-point output, before any export conversion.

| Patch | Velocity 0.70 | Velocity 0.90 |
|---|---:|---:|
| Felt Hall | −3.17 dBFS | −0.76 dBFS |
| Intimate Felt | −3.21 | −0.58 |
| Bright Meantone | **+0.73** | **+2.59** |
| Solo Felt | −6.39 | −3.79 |
| Solo Mallet | **+1.29** | **+4.63** |
| Solo Drum | −6.45 | −4.04 |
| Solo Pluck | −7.78 | −5.00 |

Even single full-velocity Solo Mallet strikes exceeded unity on 12 of 73 keys in the first 250 ms. The six-key maximum-velocity test exceeded unity on all seven patches. Floating-point audio can retain these peaks. [PCM16 export L55–60](../src/core/wav.cpp#L55) hard-clamps them. [Engine L774–818](../src/core/engine.cpp#L774) sums dry and wet, then applies width, gain and motion without a ceiling. The supplied cue WAVs have safe peaks.

**Build next.** Add a defined note-to-lane map per patch, with ranges, velocity crossfades and separate percussion triggers. Calibrate each patch against a fixed set of quiet lines, low octaves, middle chords, dense pedal holds and flams. Start by trimming Solo Mallet by 6 dB for trials, then retest the bass and larger voicings. Use smooth register-dependent trims if needed. Preserve transient contrast and offer unprocessed floating-point stems. Provide a switchable, latency-reported true-peak guard on the stereo print path. Avoid normalizing every chord or driving a limiter continuously.

**Regression.** Aim for ≥6 dB working headroom on normal gestures, no hard clipping on export, and the blueprint's ≤−1 dBTP protected ceiling and ±1.5 LU library target on comparable material. Log guard gain reduction and audition any regular intervention. Test high Weight, Width and Space together. Include a true-peak scan after sample-rate conversion.

## 3 · Fix pitch tracking before advertising expressive bends

[ModalBank L115–150](../src/core/modal_bank.cpp#L115) clamps the **entire bank** to 0.45 × sample rate divided by its highest configured frequency. Even a nearly inaudible upper partial can stop the fundamental moving. The [verification harness L856–867 and L1039–1087](../src/standalone/verify.cpp#L856) tests accurate ±48-semitone tracking on a single-mode piano and checks that the pluck remains finite. Both tests pass.

**Full-voice check.** Number of keys outside one cent on a requested +2-semitone live change, MIDI 24–96. These are the ratios returned by the actual voice implementations. A separate rendered-frequency check follows.

| Sample rate | Solo Felt | Solo Mallet | Solo Drum | Solo Pluck |
|---|---:|---:|---:|---:|
| 44.1 kHz | 27/73 | 10/73 | 0/73 | 0/73 |
| 48 kHz | 25/73 | 10/73 | 0/73 | 0/73 |
| 96 kHz | 15/73 | 3/73 | 0/73 | 0/73 |

At 48 kHz Solo Felt MIDI 85 applied only **2.18 of 200 cents**. The dry engine's strongest peak in the fundamental band measured 1,109 Hz after the bend, against 1,244.51 Hz requested. Even the five-limit just table missed by over one cent on four piano keys, worst 25.20 cents. The 48 kHz octave-up test missed on 34 piano and 25 mallet keys. A correct reported ratio alone cannot verify a sounding waveguide or a drum's multiple components.

**Build next.** Track the desired pitch independently. Taper each partial toward zero as it approaches the safe ceiling, skip out-of-band modes, and crossfade them back at the correct age and phase on downward bends. Preserve oscillator energy when changing coefficients by updating quadrature state or crossfading banks. Give the membrane bank, thump and cavity a common pitch policy ([percussion.cpp L734–744](../src/core/percussion.cpp#L734)). Define limits when the fundamental itself is out of range. Check returning pluck bends across ring-size boundaries, where the history is only partly preserved ([plucked_string.cpp L447–480](../src/core/plucked_string.cpp#L447)).

**Regression.** Retain the calibration test. Add rendered full patches, microtuning, pre-bends and held sweeps in both directions at 44.1/48/96 kHz. Require ≤1 cent on the intended stable fundamental where physically representable, measure intended beating separately, and inspect transient energy and foldback across mode boundaries.

## 4 · Keep revisions, automation and room tails predictable

| Reproduction at 48 kHz | Code and consequence | Change and acceptance test |
|---|---|---|
| Insert a note on a disabled lane directly before a solo note, leaving its timing, key and velocity untouched. The dry difference signal relative to the original was +0.20 dB on felt and −0.47 dB on pluck over 100–350 ms. | [Engine L596–645](../src/core/engine.cpp#L596) increments one global ID before the enabled check. Seeds include that ID. A difference signal around 0 dB means a substantial waveform change, not a 0 dB loudness change. Identical event lists remain repeatable. | Separate note ownership from the random seed. Use a saved patch seed and stable performance identity, with per-lane and per-key fallback ordinals. Make seed reset and transport chase explicit. Unrelated edits must null in the isolated dry stem. Test one-pass dry stems plus a shared FX return against the stereo sum before any nonlinear processing. |
| Request Hall → Room over 10 ms while automating Width for 500 ms. At 64/128 frames per update there are **zero swaps**. At 256/512 there is one. Repeated identical width requests also delay the mono target. | [setMacro L305–312](../src/core/engine.cpp#L305) reapplies the whole preset. [L462–495](../src/core/engine.cpp#L462) restarts the 240-frame fade-out on each call. [Ramp L206–227](../src/core/engine.h#L206) restarts from the current value even for the same target. | Skip unchanged targets, update only dirty routes, retain the pending swap deadline, and smooth continuously moving controls in sample time. A single transition must complete once under dense unrelated automation, with the same timing across buffer splits. |
| Let a short piano note excite Hall, bypass at 0.5 s, wait 6 s, then re-enable. The next 250 ms measured **−41.94 dBFS RMS** versus −183.01 dBFS with the room left running. | [Engine L286–298, L766–773, L838–846](../src/core/engine.cpp#L766) stops advancing the FDN when disabled and dry. A stale tail returns. Conversely, changing rooms [clears the entire delay state](../src/core/fdn16.cpp#L362). | Fade sends, run the old return to silence or explicitly fade and clear it. Optionally crossfade two preallocated rooms during spillover. Validate bypass return below −100 dBFS for this case, room changes under sustained chords, and the extra CPU cost. |
| **Code review risk.** A transport clear resets IDs and note stacks but explicitly releases only the piano. Multiple overlapping voices on one key also share bend routing. | [Engine L221–240, L574–593](../src/core/engine.cpp#L221), [PolyInstrument L95–135](../src/core/poly_instrument.h#L95). An old non-piano voice could share an ID with a new note after clear. A lane/key bend also moves pedal-held voices of the same key. | Define separate cancel-future-events, all-notes-off, panic and seek operations. Route expression by channel and note identity through release. Test overlapping same-key notes, pedal retriggers, loop boundaries, seek and repeated stop/start. |

## 5 · Develop a signature performance

**What the controls actually do.** In a dry sustained-note comparison, moving each macro to opposite endpoints 100 ms after note-on changed the next 250 ms only for Motion, Width and Weight on every solo. Space was intentionally disabled. Weight includes master gain, Motion is global 4.5 Hz tremolo, and Dynamics changes the velocity exponent for future strikes. Raising that exponent softens intermediate velocities. Timbre and Air largely change future exciters ([preset.cpp L566–624](../src/core/preset.cpp#L566), [engine.cpp L401–410, L788–815](../src/core/engine.cpp#L401), [poly_instrument.h L62–77](../src/core/poly_instrument.h#L62)).

**Design one playable phrase.** Keep velocity as the hammer or pick force. Give CC11 a smooth expression gain on the instrument before the room send, so existing tails decay naturally. Keep the velocity response as a separate setup control. Use CC1 for instrument-specific changes in excitation and spectral energy. On a struck piano, let the player shape damping or body color without resurrecting a spent strike. On a sustained layer, let the wheel continuously introduce energy. Store articulation and controller state with the patch. Verify quiet-to-intense-to-quiet movements under a held note and through pedal changes.

| Model | Current design | Highest-value listening experiment |
|---|---|---|
| Felt piano | Fixed hammer position, analytic partial tilt, main plus sharper twins, alternating twin pan by key ([L139–146, L199–214, L275–287](../src/core/felt_piano.cpp#L139)). The shared [24-string bus](../src/core/sympathetic_bus.h#L19) covers C4–B5 with two pedal states. | Voice bass, middle and treble separately. Try fewer unisons in the bass, slower coupled beating in the middle and smoother register pan. The dry sweep found a 2.99 dB adjacent change in right/left balance at MIDI 68–69. Compare half-pedal, repedaling, key-specific damping, undamped high strings and release-velocity noise. Test close mono first, then in a room. |
| Mallet | One ratio table combines free-bar, octave and bell modes. Strike weighting follows table index, including doublets ([percussion.cpp L21–40, L232–249](../src/core/percussion.cpp#L21)). | Separate wood, tuned bar and glass into three coherent models. Compute strike and pickup weights from mode shape so doublets share the right nodes. Add damped/open hits and alternating strokes. Check a soft repeated pulse against speech. |
| Membrane | Circular mode ratios, index-based strike weighting, a 0.56× cavity and a programmed pitch drop ([L57–74, L592–630, L650–695](../src/core/percussion.cpp#L592)). | Use radial and angular mode shapes at the strike point. Couple air and shell modes, introduce center/edge articulations, hand damping and a controllable roll. Keep a theatrical low hit separate from any claim of tuned timpani realism. |
| Pluck | Calibrated fractional delay and a short tension glide. A velocity-0.70 dry sweep found a 4.64 dB step between MIDI 79 and 80 at 48 kHz with general variation off. | After excitation fixes, measure adjacent-key medians over multiple seeds. Separate finger, nail and muted articulations. Try a dispersive all-pass and a second weak polarization only if matched tests improve long rings. Recheck tuning, mono and CPU. |
| Space and sustained sound | Shared stereo FDN with Room, Plate and Hall. All primary exciters decay. | Offer independent direct, early and late levels with a consistent stage position across patches. Add a quiet, continuously driven modal layer using filtered procedural friction or air, bounded energy, pressure and bow-like spectral motion. Test a 12-second crescendo, breath and release without retriggering. Start with an original hybrid texture. |

These experiments keep the [pure-code rule](../README.md#the-pure-code-rule). Use analytic modes, procedural noise and parameter-only presets. No recordings, captured responses or extracted tables are needed.

## 6 · Measure what a composer will receive

### The existing demos

I measured the three checked-in PCM files with FFmpeg's EBU R128 filter. Fold loss compares the RMS of (L+R)/2 with stereo RMS. Correlation and fold use the whole file. Low-band side/mid is the energy ratio of (L−R)/2 to (L+R)/2 below 120 Hz, summed over complete one-second Hann-windowed frames.

| Cue | Integrated | Range | True peak | L/R correlation | Mono fold change | Low side/mid |
|---|---:|---:|---:|---:|---:|---:|
| Intimate | −22.7 LUFS | 3.7 LU | −6.7 dBTP | 0.908 | −0.21 dB | −15.3 dB |
| Tension | −22.7 LUFS | 9.3 LU | −4.4 dBTP | 0.930 | −0.16 dB | −18.6 dB |
| Action | −22.5 LUFS | 2.5 LU | −6.6 dBTP | 0.888 | −0.25 dB | −13.6 dB |

The cues are well matched and broadly mono-compatible. Some low-frequency side energy remains despite the blueprint's mono-bass goal. Audition a selectable, phase-aligned low-band narrowing stage and check per-section folds. Do not infer emotional impact from loudness range or widen every patch to meet a correlation target.

All three cue builders set up custom engine configurations and hand-tuned gains ([render.cpp L263–276, L413–428, L673–683](../src/standalone/render.cpp#L263)). The configuration defaults to zero general note variation. The scores do not schedule the new pedal, and the final preset application is a fade. The built-in presets use 0.30 variation. Preserve the originals as controls, then render the same performances from reloadable patches with explicit routing, variation, pedal and CC data. Supply dry, room-only and full stems, plus versions mixed under authorized dialogue. Test whether the patch a composer opens delivers what the demo promises.

### Host reliability

A fresh native Release run passed **297 C++ checks, two Python tests, core verify, and the preset analyzer's Stage B/C, repeat, solo and sustain checks**. The new audit produced identical printed results in native and portable builds. This does not imply universal sample identity. The local native canonical hash differs from the repository snapshot. Pin compiler and CPU flags for bitwise regression and use numeric tolerances across builds.

The [fresh 20-instance run](../artifacts/scoring-audit/bench.json) used **97.44% of one core**, with 39 CPU-time and 40 wall-clock misses in 150 callbacks. Wall p99.9 was 17.63 ms against 5.33 ms. This is a short, unpaced shared-cloud observation. It cannot establish DAW dropouts or a performance regression. [bench.cpp L395–461](../src/standalone/bench.cpp#L395) measures 0.8 seconds after warming already-started voices, with 24 piano modes for the target. It excludes much of the cost of changing notes, pedal releases and automation. The existing gate report also marks deadlines partial.

The current scheduler suits offline rendering. It appends to a vector and sorts in the render entry point ([engine.cpp L498–562, L885–897](../src/core/engine.cpp#L498)). A zero-allocation render check does not cover future live event ingestion. Build a bounded, sample-offset event path with defined overflow and note-off priority. Publish immutable parameter changes to the audio thread. Avoid concurrent mutation of the current engine. Profile bursts of note starts, membrane glide retunes, room swaps, pedal-up tails and voice stealing before adding more modes.

Start with a minimal VST3 development shell, then AU for Logic. Save a versioned base preset, macros, tuning, seed, pedal policy and routing. Test reopen in a fresh process, offline versus live, tempo map changes, stop/seek and stem summation. Run the blueprint's 30-minute 128-frame test and 20 instances at 256 frames on named reference machines with actual host xrun counters. Measure worst callbacks and p99.9, then do the long soak. Revisit quality tiers only with tuning and voicing equivalence tests.

## Decision plan

| Milestone | Work | Evidence needed to proceed |
|---|---|---|
| 1 · Make the current four sounds dependable | Commit failing regression cases first. Correct repeat energy, gain, bends, note identity, automation and tail handling in separate changes. | Repeat the new measurements across rates and buffer sizes. Preserve existing checks or explain each intentional baseline change. A/B each fix in isolation. |
| 2 · Curate a small scoring set | Close felt, open felt, muted pulse, ringing mallet, soft low hit and one sustained resonant texture. Add CC control, pedal depth, explicit articulation, dry/room stems and recall. | An external player can shape an exposed line and a dialogue bed, revise a bar, reopen and print matching stems without technical help. |
| 3 · Test the product decision | Pilot with 12 independent working composers or sound designers. Include scoring assistants for the separate revision and recall exercise. | Record artifact timestamps, patch kept or replaced, corrective edits and paid-cue intent. Expand the sounds people keep. Redesign or retire the rest. |

**Listening protocol.** The current [review pack](../artifacts/prototype/blind_pack/reviewer/START_HERE.md) identifies the synthesis approach and gives one fixed order of three different scores. It can collect reactions to those demos. To compare engines, hold the writing, timing and arrangement constant. Randomize order per reviewer and conceal sources. Include stock, candidate, a level-matched independently authorized reference and a deliberately degraded anchor. Use an identical-input pass and an idiomatically performed pass. Match integrated loudness within a proposed 0.3 LU, retain dynamics, check true peaks and log deviations. Evaluate exposed, mono, dialogue and full-orchestra contexts. Ask where the sound breaks, what work it needs and whether the reviewer would keep it in a paid cue. Judge workflow in the host separately.

Use the [existing blueprint §12](film-scoring-synth-blueprint.md#12-validation-and-release-gates) for release decisions. Across 11 core cues require a mean ≥3.8/5, no cue below 3.3, at least 80% paid-cue intent and no recurring artifact cited by more than 20%. At 12 respondents those last two tests mean at least 10 yes votes and at most two reports of the same issue. Keep the larger 20-user blind panel and 25–30-composer beta for launch. A 12-person pilot guides development. Actual reuse in sessions is the stronger evidence of adoption.

## Reproduce

From the repository root on Linux with CMake, Ninja, GCC, NumPy and FFmpeg. Use a fresh build directory. The probes write only to that directory. The native build and audit executable must agree on CPU flags. For a portable build omit both native options.

```bash
export PATH="$PWD/.venv/bin:$PATH"
b=build/scoring-check
cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DFILM_PROTOTYPE_NATIVE=ON
cmake --build "$b" -j4
ctest --test-dir "$b" --output-on-failure
python -m unittest discover -s tests
"$b"/film_prototype verify --out "$b"/verify.json
"$b"/film_prototype bench --out "$b"/bench.json
"$b"/film_preset_probe --outdir "$b"/preset_realism
python tools/audit_preset_realism.py --dir "$b"/preset_realism --out "$b"/preset_audit.json
g++ -std=c++20 -O3 -march=native -Wall -Wextra -Wpedantic -Werror -Isrc \
  tools/scoring_audit.cpp "$b"/libfilmcore.a -o "$b"/scoring_audit
"$b"/scoring_audit "$b"/repeats.wav > "$b"/measurements.txt
for f in artifacts/prototype/cue_*.wav "$b"/repeats.wav; do
  echo "$f"
  ffmpeg -hide_banner -i "$f" -af ebur128=peak=true -f null - 2>&1 | tail -13
done
```

The new diagnostic reports observations and exits successfully on a completed scan. It does not silently turn proposed listening targets into release gates. No external listening panel, real DAW sessions or long soak were conducted for this report. The prototype DSP, factory presets, original demo WAVs and existing validation thresholds are unchanged.
