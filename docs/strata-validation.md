# Strata 0.2.0 verification

For later builds see the [0.3.0 measurements](strata-scoring.md) and [0.4.0 sound audit](strata-0.4.md).

This development build has automated DSP, export and host checks. Those measurements describe a procedural instrument. They cannot establish a composer's preference or the realism of a recorded orchestra. The original feasibility prototype has a separate, older set of results.

## What ran

| Surface | Checks | Result |
| --- | --- | --- |
| Portable and machine-specific Linux builds | CTest, including the original core, instrument, ensemble, kinetic engine, grains, effects, bank, MIDI renderer and session writer | 10 of 10 passed in each build |
| Instrumented Linux build | AddressSanitizer, UndefinedBehaviorSanitizer and leak detection with the same CTest targets | 10 of 10 passed |
| Linux x86-64 VST3 | SDK 3.8.1 extended validator, then the custom host harness | 537 validator tests and 323 host checks passed |
| Windows x86-64 VST3 under Wine 10 | Windows SDK validator and host executables | 537 validator tests and 323 host checks passed |
| Graphical editors | SDK EditorHost with a private virtual display on Linux and under Wine | Loaded both interfaces, changed presets and opened the granular controls |
| Independent Linux VST3 host | Pedalboard 0.9.26, all 48 programs, state restore, notes and controllers | Distinct bounded output from every sound. Matched samples after recall at 32, 44.1, 48, 96 and 192 kHz |
| Single-file studio | Chromium with real WebAssembly and AudioWorklet on localhost, desktop and phone-sized views | Audition, editing, undo, comparison, patch recall, simulated MIDI CC learn, take playback and MIDI/WAV downloads passed. The native renderer read the exported MIDI and patch |
| Original cue | Linux and Windows renderer under Wine, 48 kHz, 24-bit stereo | Each set of 13 stems summed exactly to its mix. All six markers and the one-hour BWF origin matched |
| DAWproject 1.0 | XML validated against [upstream schemas](https://github.com/bitwig/dawproject/tree/ee4dcdde75940f30e14e55401a26955a58b8322b), ZIP CRCs, media hashes, gain, routing, markers and tempo integration | 13 complete files and exactly 3,340,860 frames on the reconstructed timeline |

The custom VST3 harness compares output with the engine at supplied sample offsets. It also checks meters, automation order, overlapping note IDs, pedal and pitch, bypass and session recall. An independent host can change the timestamps before they reach the plug-in. Pedalboard delivered CCs at the beginning of its blocks. Its notes-only comparison used 127 and 512 frames. The controller comparison used events on a shared 128 and 512 frame grid. Results with arbitrary off-grid CC timestamps in that host varied with the block size.

The stereo room has a four-path SSE2 interpolation path for settled rooms on x86-64. Startup, crossfading and other architectures have a scalar path. A differential test exercised 2,240,000 stereo frames across five rates, including parameter moves and resets. Both paths produced identical samples with contraction disabled in the effects translation unit. The portable renderer also reproduced the prior stereo cue and all 13 individual tracks byte for byte after this optimization.

## Level and timing

*Between Tides* runs for 69.60125 seconds including a five-second tail. FFmpeg's EBU R128 analysis measured −24.2 LUFS integrated, 9.0 LU loudness range and −6.4 dBTP on the stereo WAV. The MP3 audition has 4 dB more gain. The greatest sample difference between the Windows and Linux mixes was −122.9 dBFS. Floating-point math libraries vary by platform. Exact stem recombination applies within a single render.

The [measurement file](../artifacts/strata/performance.json) records unpaced offline processing on one thread in a shared Linux VM on an AMD EPYC 9V74. Each part runs its own effects. The workload includes simultaneous attacks, staggered chords, CC1, sustain, transport and tails. It also measures a separate inactive pass. Block times include synthesis and events. The mean is a fraction of the time available to process one block at 48 kHz.

| Active instances | Frames per block | Budget | Mean wall time as % of budget | Median | 99th percentile | Late blocks |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 128 | 2.67 ms | 2.56% | 0.058 ms | 0.246 ms | 2 / 22,500 |
| 13 | 256 | 5.33 ms | 44.16% | 2.123 ms | 5.331 ms | 57 / 5,625 |
| 13 | 512 | 10.67 ms | 43.67% | 4.266 ms | 8.300 ms | 16 / 2,812 |
| 20 | 512 | 10.67 ms | 69.56% | 7.160 ms | 11.534 ms | 51 / 2,812 |

Every timed pass recorded zero tracked C++ new calls after preparation. This counter covers the instrument in the benchmark. It does not measure a host, graphics, operating-system allocation, browser messaging or recording. Late blocks occurred in every active test. For a dense arrangement, start at 512 frames and freeze or print tracks as needed. Test with your own interface and session before relying on live playback.

## Reproduce the checks

From the repository root, use CMake 3.25 or newer, Ninja, C++20 and Python 3.10 or newer. The C++ instrument works without Python. CMake registers the extra session test when it finds a suitable interpreter.

```bash
cmake -S . -B build/portable -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/portable --parallel 2
ctest --test-dir build/portable --output-on-failure
./build/portable/strata_bench 1 128 60
./build/portable/strata_bench 13 256 30
./build/portable/strata_bench 13 512 30
./build/portable/strata_bench 20 512 30
cmake -S . -B build-sanitize -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFILM_PROTOTYPE_SANITIZE=ON
cmake --build build-sanitize --parallel 2
UBSAN_OPTIONS=halt_on_error=1 ASAN_OPTIONS=detect_leaks=1 ctest --test-dir build-sanitize --output-on-failure
```

See the [web studio](strata.md), [plug-in](strata-vst.md) and [renderer](strata-bounce.md) instructions for the host and print checks.

## Still to verify on a workstation

- Native Windows, Cubase and other commercial DAWs, host scanning, project exchange and native file dialogs.
- A physical MIDI keyboard, hardware pedal, audio interface and a long real-time session with dropout logging.
- DAWproject import into a commercial DAW. The archive and timeline were checked independently.
- macOS builds, signing, installers and formats other than VST3. These are outside this build.
