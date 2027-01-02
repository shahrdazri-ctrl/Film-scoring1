# Strata 0.4.0 sound audit

[Play the instrument](../artifacts/strata/Strata.html) · [Hear the comparison](../artifacts/strata/listen-0.4.mp3) · [Hear Between Tides](../artifacts/strata/between-tides.mp3) · [Playing notes for all 54 sounds](strata-playing-notes.md) · [Measurements and reproduction steps](../artifacts/strata/validation/0.4.0/)

Strata works best as a playable hybrid instrument. The clearest improvements in this revision are a continuous piano pedal transition, less cancellation when layers play together and more headroom on loud chords. The most revealing tests for the next round are exposed sustained strings, repeated brass entrances and a choir passage with no other instruments. A professional listening panel has yet to evaluate the result.

**Before replacing 0.3.0, print approved parts and keep a copy of that build.** The program order, 108 controls and version 2 patch format are unchanged. We saved each of the 48 factory programs with edits to Dynamics, Timbre and Motion in the previous Linux VST3, then restored the sessions in 0.4.0 using Pedalboard. The program, all control values and saved state bytes matched in all 48 cases. Every audio render changed. A recalled session uses the saved values with the revised models. Choosing a fresh factory program also loads the new voicing.

## Listen first

In the [2-minute 40-second reel](../artifacts/strata/listen-0.4.mp3), each pair starts with 0.3.0 and repeats the same ten seconds on 0.4.0. The notes, velocity, pedal, pressure, timing and controller curves come from [one performance script](../tools/strata_listen.cpp). Use the [six scoring patches](../artifacts/strata/Scoring/) alongside the 48 sounds in the plug-in.

| Sound | 0.3.0 | 0.4.0 | What to listen for |
|---|---|---|---|
| Close Felt | 0:00 | 0:10 | Pedal lift, five repeated strikes, the last chord dying away |
| Muted Pulse | 0:20 | 0:30 | How much of the wire is audible behind the initial contact |
| First Desks | 0:40 | 0:50 | Changes of bow and vibrato through the swell |
| Copper Tongue | 1:00 | 1:10 | Air before the lip buzz, then the top of the chord opening |
| Night Choir | 1:20 | 1:30 | Vowel shape as the voices enter and release |
| Hide and Ash | 1:40 | 1:50 | The centre of the drum during the roll and the last low hit |
| Rain on Glass | 2:00 | 2:10 | Separation between the struck layer and the slower bed |
| Updraft | 2:20 | 2:30 | Balance of pitch and breath as the rise lands |

For all 54 pairs, each **whole excerpt** received a single gain adjustment. The loudness target was −23 LUFS or lower if either version needed more peak headroom. No individual note was normalized. The largest measured within-pair loudness gap was 0.16 LU in the 24-bit WAVs and 0.15 LU in the stereo MP3 previews. The highest measured true peaks were −2.10 and −3.06 dBTP respectively. The blind player applies no dynamics processing. The preview files have an additional fixed 1 dB of attenuation before encoding. The eight-pair reel was encoded directly from matched WAVs and measured −2.07 dBTP.

## What changed in the engine

| Area | Finding and change | Remaining limitation |
|---|---|---|
| [Pianos](../src/core/felt_piano.cpp) | A simple strike and release made the decay too uniform. A [hammer and string contact calculation](../src/core/hammer_contact.h) now drives the partials. The bridge changes their phase, radiation and decay. Paired strings, a shared [cabinet](../src/strata/cabinet.h) and [twelve lower courses](../src/strata/pedal_strings.h) give held chords a common body. | The contact is solved at note onset. The cabinet and coupling approximate a piano. They do not recreate a particular recorded instrument. |
| [Bowed piano](../src/strata/friction.h) | A random initial bow phase could oppose the hammer and hollow out a quiet note. The first slip now follows the struck string. Bow force, surface noise and bow lift act separately. | A keyboard gesture cannot describe the whole bow path. |
| [Mallets and drums](../src/core/percussion.cpp) | Repeated attacks could sound like different objects or copies of one hit. The object keeps its resonances while impact point, hand and contact texture change. The shell and skin respond separately. | The roll controls still need played repetitions. |
| [Plucks](../src/core/plucked_string.cpp) | Sharp contacts consumed headroom. Fractional delay changes could whistle. The contact now yields under the string, with different nail and pad releases, a fixed bridge and frequency-dependent loss. | Very hard stacked attacks can still work the output guard. |
| [Strings, brass and voices](../src/strata/ensemble.cpp) | Independent phase draws could cancel a layer. Each channel now keeps a seating plan while pressure, pitch, timing and breath vary by strike. Supporting players follow the lead on slurs. Horn pressure steepens the wave and the upper register uses a narrower pitch attack. The vowel opens and closes with the phrase. | The seven seats per section share body resonances. The choir produces vowels only. Exposed solos and long transitions still need musician review. |
| [Pulses, bass and rises](../src/strata/kinetic.cpp) | Short gates lacked a body and low parts lost definition on small speakers. Pulses excite a resonant attack. Low notes carry upper partials. The wind and pitch of a rise move separately toward the landing. | These are deliberately synthetic colours. Check time-critical hits against the actual tempo map. |
| [Grains](../src/strata/grains.cpp) and [space](../src/strata/space.cpp) | Grains could bunch up. Stereo returns could hide the attack or thin out in mono. The grain windows distribute more evenly and stage reflections follow separate floor, wall and overhead paths. | The rooms are procedural stereo models. No measured stage, microphone feeds or surround renderer is supplied. |
| [Factory bank](../src/strata/factory.cpp) | All 48 patches and the six separate scoring files were revoiced for their role and register. Output levels and room contributions were checked on exposed notes and dense events. | Patch gains differ between versions. Some of the extra headroom comes from those trims. |

## Measured results

The reference is 0.3.0 at commit `abc7f0f`. The tables use the instrument output with its patch settings and guard enabled, **before** listening-pack gain matching. The tests measure specific engineering behaviours. They cannot decide which performance belongs in a film.

| Test per version | 0.3.0 | 0.4.0 |
|---|---:|---:|
| Harder velocity produced a drop over 0.05 LU, out of 133,056 adjacent comparisons | 140 | 8 |
| Worst single-note energy loss in mono, 166,320 events | 5.14 dB | 2.32 dB |
| Largest guard reduction on a single note | 2.82 dB | 1.11 dB |
| Four-note attacks with more than 2 dB of guard reduction, out of 6,804 | 1,178 | 143 |
| Worst four-note guard reduction | 12.83 dB | 4.73 dB |
| Worst four-note energy loss in mono | 3.16 dB | 1.33 dB |
| Median change in Close Felt ring level between pedal values 63 and 64 | 18.55 dB | 0.0024 dB |

**Keyboard.** Each sound was played from MIDI 21 through 108 at velocities 24, 47, 72, 99 and 122 at seven rates from 32 to 192 kHz. All eight remaining drops were on Tin Constellation at MIDI 101–108, going from velocity 99 to 122 at 88.2 kHz or higher. The worst was 0.41 LU. No such drops appeared at 32, 44.1 or 48 kHz. A separate 48 kHz check swept all 127 velocities on Distant Signal, Vaulted Stone, Alarm Buoys, High Pass, Pressure Lock and Stone Organ. None of the 66,528 adjacent steps fell in level.

**Chords.** The test sends four simultaneous notes, keeping the patch’s own mono or legato policy, at seven roots, three velocities, three CC1 settings and two takes. The worst cases include Three Against Two, Relay Runner and Soft Low Hit. Leave space for transients when playing those loudly. The guard readings are the deepest attenuation during each event. They are not true peaks or average loudness.

**Does playing more quietly explain the difference?** The median change in maximum momentary level across all chord pairs was −0.49 LU. To check the effect of level, we paired each performance by sound, pitch, velocity, take and CC1. The [per-sound comparison](../artifacts/strata/validation/0.4.0/chord-comparison.csv) groups those pairs by the change in measured output level. No gain adjustment was applied.

| 0.4.0 relative to 0.3.0 | Matched events | Over 2 dB of guard reduction in 0.3.0 | In 0.4.0 |
|---|---:|---:|---:|
| More than 0.5 LU quieter | 3,388 | 489 | 92 |
| Within 0.5 LU | 1,594 | 214 | 20 |
| More than 0.5 LU louder | 1,822 | 475 | 31 |

The improvement persists at similar measured levels across 40 sounds. Since the meter sits after the guard and the new voicings also changed tone and duration, this comparison cannot isolate the effect of output trim. Four sounds had more events above 2 dB of reduction overall. Bone Marimba rose from 3 to 15 of its 126 events. Ash Dialect and Pressure Lock rose from 0 to 2 each and Stone Organ from 0 to 1. Check the attack when bringing these forward in a mix.

**Pedal.** Five piano-led sounds each received eight pedal depths on 88 keys at four velocities. The pedal was set before the note. Each comparison measures stereo energy 0.5–1.2 seconds after releasing a key held for 600 ms. The summary focuses on MIDI 21–85, below the undamped treble, for 260 comparisons per patch. The largest 63→64 jump on Close Felt fell from 25.00 dB to 0.031 dB. This test compares static depths. It does not measure mechanical pedal noise or the feel of a hardware pedal.

**Repeated takes.** The test changes Take with a fresh instrument reset for each note. It covers 24 takes at six pitches and five velocities for each patch, or 38,880 events. Several 0.3.0 sounds produced identical levels across these takes. In 0.4.0 the largest within-note range was 4.24 LU on High Pass. The widest Stone Organ spread fell from 7.00 LU during development to 2.05 LU after the change to seating. That comparison is against an intermediate build. A live repeated phrase can differ further because earlier notes and rooms are still sounding.

**Scope of the final retest.** The last change stabilizes player identity between strikes. A first strike at default Take uses the same random draws as before. The complete seven-rate keyboard sweep and the fine velocity and pedal checks precede that change. The final build reproduced every recorded field on all 23,760 first strikes at 48 kHz and another 12,960 across the other six rates. The repeat, chord, whole-phrase, cue and host tests were rerun on the final model.

## Production checks

- GCC 14.2 on Linux x86-64 passed 12 native test suites in both portable Release and local CPU builds, 10 targeted suites under AddressSanitizer and UndefinedBehaviorSanitizer, and 11 Python tests. The standalone core verification and preset analysis also passed. The older prototype is only one layer of this product.
- The 54 ten-second gestures agreed sample for sample with 257-frame reference blocks when rendered in blocks of 1, 64, 128, 511 and 1,024 frames at 44.1, 48 and 96 kHz. All 810 comparisons used the same binary. Comparing portable and locally optimized builds at 48 kHz, all 54 renders differed in samples but their total RMS levels agreed within 0.001 dB.
- The Linux VST3 with the host parameter editor passed the SDK host comparison and all 537 extended validator checks. For the [six extra VST3 presets](../artifacts/strata/VST3-Scoring), the SDK host checked every parameter and matched the rendered samples to the original patches. Pedalboard loaded the files and reproduced the audio and saved preset data obtained by editing the controls directly. Some hosts can leave the original factory name or control display visible after importing a preset. Pedalboard rendered 48 distinct programs and exercised state and buffer changes at 32, 44.1, 48, 96 and 192 kHz. This pass did not validate Windows, macOS, Audio Unit or the optional graphical plug-in editor.
- Headless Chromium ran Studio and the listening room over a private loopback server. Studio recorded all 54 audition gestures, including the six imported files. Every resulting WAV decoded with audible signal on both channels. Tests also covered playback, editing, saved patches, WAV and MIDI, a mobile viewport, all 108 decoded previews, switching during playback, mono, repeat and review export. Direct local-file playback and physical MIDI hardware were not tested here.
- [Between Tides](../artifacts/strata/between-tides.mp3) was printed at 48 kHz, 24-bit stereo. Its 13 stems summed exactly to the 3,340,860-frame master, with six markers and a start sample of 172,800,000. The WAV measured −25.82 LUFS and −8.73 dBTP. The DAWproject export contains printed tracks. Import in a commercial DAW still needs checking.

## Playback cost

Start at **48 kHz and 512 frames** if the playing latency is acceptable. For an exposed live line, freeze heavy background layers first. When synchronizing to picture, check the audio interface and host compensation as well as the instrument’s 2 ms lookahead. A larger buffer alone cannot rescue a session whose average processing time already exceeds the time available.

These are simulations on a shared Linux x86-64 VM with an AMD EPYC 9V74 CPU and a four-CPU quota, using GCC 14.2 Release with local CPU optimizations. Both drivers render on **one thread**. The tests use no physical interface or real-time priority. A host can distribute independent tracks across cores. Plug-in wrappers, effects, other tracks and a different CPU can all change the result.

### Playing one sound at a time

All 54 sounds received repeated entrances, one to four simultaneous note-ons, pedal changes and continuous controller rides at 120 BPM. Each test resets the instrument before the next sound. A CPU overrun means the calling thread consumed more than one buffer’s time. Late finishes include the scheduling delay before a call even starts. A stall can affect several deadlines.

| Rate | Frames | Seconds per sound | Blocks | Mean CPU budget used | CPU overruns | Late finishes |
|---|---:|---:|---:|---:|---:|---:|
| 48 kHz | 128 | 20 | 405,000 | 10.79% | 1,646 (0.41%) | 7,561 (1.87%) |
| 48 kHz | 256 | 60 | 607,500 | 12.34% | 2,493 (0.41%) | 7,457 (1.23%) |
| 48 kHz | 512 | 40 | 202,500 | 10.20% | 301 (0.15%) | 822 (0.41%) |
| 96 kHz | 512 | 60 | 607,500 | 17.40% | 3,506 (0.58%) | 9,622 (1.58%) |

The runs differ in length and machine load. Across 162 minutes and 1,822,500 blocks, the harness found no nonfinite samples, peaks above full scale or tracked calls to C++ allocation operators during performance and rendering. At 48 kHz and 256 frames, Low Cloud, Airlock and Porcelain Ice had the most CPU overruns. At 96 kHz and 512 frames, Fall Line exceeded its budget on 508 of 11,250 blocks.

### Playing many parts together

For each [serial template](../artifacts/strata/validation/0.4.0/templates.csv), the same driver ran against both releases. Each active run starts with a simultaneous entrance, then staggers further strikes. The table shows medians across three eight-second runs per version. The final column counts blocks that took longer than the budget on the rendering thread.

| Active parts | Rate | Frames | 0.3.0 mean CPU | 0.4.0 mean CPU | 0.4.0 overruns |
|---:|---|---:|---:|---:|---:|
| 1 | 48 kHz | 256 | 2.2% | 2.9% | 0 / 1,500 |
| 13 | 48 kHz | 256 | 48.2% | 82.1% | 202 / 1,500 |
| 13 | 48 kHz | 512 | 50.3% | 74.9% | 60 / 750 |
| 20 | 48 kHz | 256 | 92.8% | 121.3% | 1,095 / 1,500 |
| 20 | 48 kHz | 512 | 82.1% | 126.8% | 599 / 750 |
| 13 | 96 kHz | 512 | 108.3% | 138.9% | 1,433 / 1,500 |

A separate **three-minute** run at 48 kHz and 512 frames with 13 parts used 50.3% of the budget on 0.3.0 and 73.2% on 0.4.0. CPU overruns increased from 204 to 730 out of 16,875 blocks. The 99th percentile rose from 11.45 to 14.36 ms against a 10.67 ms budget. The mean hides the cost of bursts. The next performance pass should profile simultaneous attacks and overlapping releases separately, then repeat the test on a scoring workstation before recommending a live instance count.

## What to test with composers

1. Use the blind player or the lossless pairs at a fixed listening level. Start with 02, 07, 14, 20, 42, 49 and 54. Record which take you would keep, a timestamp, the part that breaks the illusion and the edit you would make. Allow **Neither**. Reveal versions only after writing the judgment.
2. Give each player a cue with dialogue, an exposed line and a dense entrance. Have them record dynamics and expression in real time. Compare the time to a usable cue, the number of corrective edits, and which parts they replace. Repeat the test in mono.
3. Compare the best passages against independently licensed references in the reviewer's studio. Look first at bow changes, transitions between vowels, the piano decay and room depth. No external recordings were used in this build or supplied as benchmarks.
4. Prioritize the next model change from repeated, timestamped objections. Check the extreme treble of Tin Constellation, the spread of High Pass takes, and CPU cost at the actual session buffer. Keep current-project prints for recall comparisons.

No professional panel, blind preference score or endorsement is claimed.
