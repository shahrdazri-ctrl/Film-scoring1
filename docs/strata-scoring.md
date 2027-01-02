# Scoring with Strata 0.3.0

This page records the 0.3.0 tests and the earlier comparison. The instrument, patch downloads and scoring set demo now point to 0.4.0. See [the current sound audit](strata-0.4.md) for the new comparison, measurements and build instructions. To reproduce the older test with the original code and files, use commit `abc7f0f`.

[Play Strata](../artifacts/strata/Strata.html) · [Compare releases](../artifacts/strata/comparison.mp3) · [Hear the scoring set](../artifacts/strata/scoring-set.mp3) · [Get the patches](../artifacts/strata/Scoring)

## Listen to the changes

The [comparison reel](../artifacts/strata/comparison.mp3) plays 10 seconds from 0.2.0 followed by 10 seconds from 0.3.0 for each sound. Both builds received identical note and controller events. Each excerpt received one constant gain adjustment. No individual notes were levelled. The [WAV measurements](../artifacts/strata/validation/loudness.csv) include the full 13-channel cue and show a maximum pair difference of 0.05 LU. The decoded MP3 reel peaked at −2.0 dBTP at 48 and 44.1 kHz.

| Sound | Before | After | Listen for |
|---|---|---|---|
| Blackwood Felt | 0:00 | 0:10 | Seven identical C5 strikes, then a change of pedal depth |
| Salt Harp | 0:20 | 0:30 | The pick separates from the string as the arpeggio climbs |
| Bone Marimba | 0:40 | 0:50 | Alternating contacts on the same bar and a shorter wooden ring |
| Hide and Ash | 1:00 | 1:10 | A soft roll rising into a low open hit |
| Glass Meridian | 1:20 | 1:30 | A single chord swells and recedes under CC1 and CC11 |

[Between Tides](../artifacts/strata/between-tides.mp3) uses the [original MIDI](../artifacts/strata/between-tides.mid) with a five-second tail. The new 48 kHz mix measured −23.78 LUFS and −6.26 dBTP before MP3 encoding. None of the 13 channel guards reduced gain on this cue.

## Play the scoring set

Import any of the six small `.strata` files from the [Scoring folder](../artifacts/strata/Scoring). The [demonstration](../artifacts/strata/scoring-set.mp3) gives each sound eight seconds. The [MIDI](../artifacts/strata/scoring-set.mid) uses channels 1–6 in this order. The measured sections span −28.5 to −27.2 LUFS.

| Start | Patch | Playing suggestion |
|---|---|---|
| 0:00 | Close Felt | Use light velocity and release the final key slowly. |
| 0:08 | Open Upright | Repeat the same phrase and half-pedal through the harmony change. |
| 0:16 | Muted Pulse | Play short notes around D3 and accent the first of each four. |
| 0:24 | Glass Chimes | Leave space between high notes for the split modes to beat. |
| 0:32 | Soft Low Hit | Alternate keys near D2. Raise Hit radius for a thinner edge. |
| 0:40 | Bowed Soundboard | Hold a wide voicing and move the wheel slowly. Add pressure to brighten the sustain. |

On the **Acoustic** page, set Bowed string above zero before striking a piano note. The wheel controls energy and CC11 shapes expression before the room. CC64 values 1–63 slow the damper and 64–127 hold released notes. Catch a fading piano note by pressing the pedal again. Note-off velocity changes the damper speed. Zero release velocity from a MIDI or VST host uses the default lift.

Sticking alternates hands on repeated notes. Damped roll combines alternation with short decay. Play the repetitions at the desired speed. Use Key map to reserve keys below MIDI 48 for membrane or crossfade piano and pluck into mallet and drum over velocities 0.32–0.78 after the velocity curve. The ensemble and synth remain independently playable. Take selects a repeatable sequence per key and MIDI channel. Restart the instrument to rewind strike counts.

The original 48 program slots keep their positions. New controls use VST3 IDs 1096–1107. A version 1 patch or session restores its 96 values and fills the appended controls with defaults. Old builds cannot read version 2 files. Existing performances will sound different through the revised models. Print any production-critical old mix before upgrading.

## Measurements and limits

The [original audit](scoring-quality-audit.md) covered the four-voice offline prototype. Its [baseline](../artifacts/scoring-audit/measurements.txt) and [new measurements](../artifacts/strata/validation/scoring.txt) use a separate test from the playable Strata reel.

| Prototype probe at 48 kHz | Before | After |
|---|---:|---:|
| Piano MIDI 72, 32-strike RMS range | 10.675 dB | 0.611 dB |
| Pluck MIDI 67, same test | 4.384 dB | 1.243 dB |
| Largest adjacent-key change in piano stereo balance | 2.988 dB | 0.176 dB |
| Largest adjacent-key change in pluck RMS | 4.64 dB | 0.727 dB |
| Middle C major triad, Solo Mallet, velocity 0.7 | +1.294 dBFS | −13.838 dBFS |
| Piano MIDI 85 bent up two semitones, expected 1244.5 Hz | 1109 Hz | 1245 Hz |

All seven prototype patches stayed within unity on the ten-key test. The preset analyser records actual levels and subtracts the explicit performance trim when comparing relative lane balance to historical targets. The tolerances are unchanged. The shorter Intimate Felt decay scale is now 0.72. Full-voice pitch ratios passed ±1 cent for the tested upward two- and twelve-semitone changes and two tuning tables at 44.1, 48 and 96 kHz. The rendered pitch check is one exposed note. Transient glides, beating and the spectral peak of an entire patch can differ from a requested fundamental.

The [extended repeat screen](../artifacts/strata/validation/repeats.csv) uses four dry voice models, MIDI 24–96, five velocities and 32 seeds at 48 kHz. Each row gives the 95th–5th percentile spread and full range in dB for 0–30 and 30–250 ms. All 1,460 rows fell within 1.5 and 3 dB respectively. The screen excludes effects, overlapping notes and deliberate changes of articulation.

The Linux Release build passed all 11 CTest suites, both Python tests, core verification and the preset realism gates. Address and undefined behaviour sanitizers passed the core, instrument and bounce suites. Chromium passed the studio workflow. The SDK host matched direct renders at 44.1 and 96 kHz, the extensive validator passed 537 checks, and Pedalboard loaded all 48 programs and tested recall at five rates from 32 to 192 kHz. This Linux VST3 build uses the host parameter editor.

**Dense sessions still need care.** Serial offline runs on a shared Linux machine at 48 kHz showed zero tracked allocations after preparation but missed some deadlines. With 256 frames, [13 instances](../artifacts/strata/validation/instances-13.json) exceeded budget on 29 of 1,500 blocks and [20 instances](../artifacts/strata/validation/instances-20.json) on 75. [13 instances at 512 frames](../artifacts/strata/validation/instances-13-512.json) exceeded budget on 18 of 750 blocks. Print or freeze parts in large templates. Test a real session on the intended interface before tracking.

The [AUv2 wrapper](strata-vst.md#optional-audio-unit-development-target) needs macOS validation. Windows, the native graphical editor, hardware MIDI and independent composer preferences remain unverified for this release. For a listening trial give each reviewer a fresh randomized Blind folder without its measurements. Collect a choice, timestamp, required mix edits and willingness to keep the sound in a paid cue. Follow up with a separate recall and stem revision exercise.

## Reproduce

Use matching Release flags for both builds. The following commands assume Linux, CMake, Ninja, Python, a C++20 compiler and FFmpeg. Use new output paths for each run.

```sh
git worktree add --detach ../strata-before cc20cf9
cmake -S ../strata-before -B build/old -G Ninja -DCMAKE_BUILD_TYPE=Release -DFILM_PROTOTYPE_NATIVE=ON
cmake -S . -B build/new -G Ninja -DCMAKE_BUILD_TYPE=Release -DFILM_PROTOTYPE_NATIVE=ON
cmake --build build/old --target strata_bounce
cmake --build build/new
ctest --test-dir build/new --output-on-failure
build/new/scoring_audit
build/new/scoring_audit --matrix > build/repeats.csv
c++ -std=c++20 -O3 -march=native -I../strata-before/src tools/scoring_comparison.cpp \
  build/old/libstrata.a build/old/libfilmcore.a -o build/old/compare
build/old/compare build/before
build/new/scoring_comparison build/after
build/old/strata_bounce artifacts/strata/between-tides.mid build/before/06-Between-Tides.wav --tail 5
build/new/strata_bounce artifacts/strata/between-tides.mid build/after/06-Between-Tides.wav --tail 5
python tools/match_scoring.py build/before build/after build/listening
```
