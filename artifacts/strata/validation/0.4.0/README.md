# Reproducing the Strata 0.4.0 measurements

See the [audit](../../../../docs/strata-0.4.md) for interpretation and limitations. Run commands at the repository root. Keep a separate results directory per build. The CSVs use one-based sound numbers. The C++ command-line tools take zero-based half-open program ranges. The last six entries come from files under [Scoring](../../Scoring/).

| Files | Meaning |
|---|---|
| [audition.csv](audition.csv) | Suggested note, normalized velocity 0.79 at 120 BPM, four seconds held and 0.5 seconds of release. |
| [keys 0.3](keys-0.3.csv) and [0.4](keys-0.4.csv) | One row per sound and sample rate. MIDI 21–108, five velocities, default Take. `max_step_v99_LU` is the largest absolute adjacent-key change at velocity 99. `median_span_LU` compares 122 to 24 over all notes. `velocity_drops` counts downward steps greater than 0.05 LU. |
| [chords 0.3](chords-0.3.csv) and [0.4](chords-0.4.csv) | Four note-ons at offsets 0, 7, 15 and 26 semitones. Roots every four semitones from 14 below the suggested note to 10 above. Velocities 72, 99 and 122 with CC1 at 64, 110 and 127, takes 0 and 29703. |
| [chord-comparison.csv](chord-comparison.csv) | Paired by program, pitch, velocity, take, rate and wheel. Similar means a change in maximum momentary level of at most 0.5 LU in either direction. Changes are current minus previous. Empty groups have no median. |
| [takes 0.3](takes-0.3.csv) and [0.4](takes-0.4.csv) | For each key and velocity, calculate the population standard deviation and range of the maximum momentary readings across 24 takes. Report the median deviation and largest range among the 30 groups. |
| [pedal.csv](pedal.csv) | Static pedal settings 0, 24, 42, 58, 63, 64, 93 and 127. The jump is the absolute difference in ring RMS in dB at 63 and 64. The last column compares 127 to 0. Summary restricted to MIDI 21–85. |
| [velocity.csv](velocity.csv) | All MIDI velocities on six programs at 48 kHz. The minimum step is the smallest change in maximum momentary level between successive velocities of the same key. A negative step counts as a drop here. |
| [preview-levels.csv](preview-levels.csv) | Measurements of the MP3s embedded in the listening room. |
| [listening-key.csv](listening-key.csv) | **Reveals the answers.** Integrated LUFS and true peak before and after matching each WAV, plus the applied gain. |
| [between-tides.json](between-tides.json) | Channel list, peaks, timing, alignment and cue metadata from the MIDI renderer. |
| [48 kHz, 128 frames](soak-48000-128-20.csv), [48 kHz, 256 frames](soak-48000-256-60.csv), [48 kHz, 512](soak-48000-512-40.csv) and [96 kHz, 512](soak-96000-512-60.csv) | One paced single-instrument run at each setting. Times in the filenames give seconds per sound. |
| [templates.csv](templates.csv) | Idle and active serial playback on both releases. Each row comes from one run of the benchmark. |
| [core.json](core.json) | Standalone prototype verification, including stress levels before the Strata output guard. |

The level sweeps report sample peak. The listening files use true peak. The momentary meter applies two K-weighting stages independently per channel, then uses the largest stereo energy in a 400 ms window on a 100 ms hop. Mono loss compares mean-square energy of (L + R)/2 with the mean of left and right energies. A negative value is a loss. Positive `max_reduction_dB` reports the largest attenuation by the guard. Measurements in a row can come from different events.

## Build and compare

Use a release build, C++20, CMake, Ninja, Python 3.12 and FFmpeg with libmp3lame. The Python analysis of the prototype additionally needs NumPy. For the local CPU build used for the matrices, configure with `-DFILM_PROTOTYPE_NATIVE=ON`. Leave it off for a portable build. Floating-point results can vary across targets.

```sh
cmake -S . -B build/current -G Ninja -DCMAKE_BUILD_TYPE=Release -DFILM_PROTOTYPE_NATIVE=ON
cmake --build build/current --parallel 2
ctest --test-dir build/current --output-on-failure
python3 -m unittest discover -s tests
build/current/strata_responses --list
build/current/strata_listen build/after
```

The older release lacks the comparison tools. Compile the current drivers against the old headers and static libraries. Keep the old scoring files with the old renderer. Use a fresh directory for the archive.

```sh
mkdir -p build/source-03
git archive abc7f0f | tar -x -C build/source-03
cmake -S build/source-03 -B build/old -G Ninja -DCMAKE_BUILD_TYPE=Release -DFILM_PROTOTYPE_NATIVE=ON
cmake --build build/old --target strata --parallel 2
for name in strata_listen strata_responses
do
  c++ -std=c++20 -O3 -march=native -Itools -Ibuild/source-03/src "tools/$name.cpp" \
    build/old/libstrata.a build/old/libfilmcore.a -o "build/old/$name"
done
old_patches=build/source-03/artifacts/strata/Scoring
build/old/strata_listen build/before 0 54 48000 "$old_patches"
python3 tools/match_scoring.py build/before build/after build/matched --seed 715032
python3 tools/strata_review.py build/matched build/listen
```

Open `build/listen/Listening-room.html` or serve that directory on localhost. The page embeds its stereo MP3 previews. A and B play in sync. Use **Mark time** during playback and **Save notes** before leaving. Review the 24-bit WAVs in `build/matched/Blind` for final judgments. A new seed changes the key. Keep the measurements separate from reviewers. Both the generated HTML source and the key contain the assignments. Keep the page source hidden if running a blind session.

For the checked-in eight-pair reel, use the following after matching. The input order is the old performance followed by the new one in every pair.

```sh
PYTHONPATH=tools python3 - <<'PY'
from pathlib import Path
from match_scoring import reel
pairs = [next((Path("build/matched") / version).glob(f"{n:02}-*.wav"))
         for n in [49, 51, 7, 14, 20, 43, 25, 47] for version in ["Before", "After"]]
reel(pairs, Path("build/listen/comparison.mp3"))
PY
```

## Instrument sweeps

Start with a single note or range. Full matrices are offline jobs and can take several hours. The [measurement driver](../../../../tools/strata_responses.cpp) resets the instrument between events. Single notes last 1.3 seconds, chord tests 2.5 seconds, and the two rises 2.8 and 5 seconds, followed by 0.5 seconds of release. Pedal tests use 0.6 seconds held and 1.2 seconds released.

```sh
build/current/strata_responses 13 14 48000 0 55 55
build/current/strata_responses --pedal 48 49 48000 0 21 108 >build/close-felt.csv
build/current/strata_responses --velocity 17 18 48000 0 21 108 >build/high-pass.csv
python3 tools/strata_matrix.py build/results --probe build/current/strata_responses \
  --rates 32000 44100 48000 88200 96000 176400 192000
python3 tools/strata_matrix.py build/results --probe build/current/strata_responses --suite chords
python3 tools/strata_matrix.py build/results --probe build/current/strata_responses --suite takes
```

For 0.3.0, substitute `build/old/strata_responses`, pass `--scoring "$old_patches"` to the Python driver and choose a separate results directory. Omit `--probe` to validate and summarize existing measurements. Raw files are intentionally separate from the compact summaries checked in here.

Once both raw chord runs are complete, produce the paired comparison without rendering again. Use the folder containing the older `bank.tsv` and `chords/` for the last argument. Both program lists and all event identifiers must agree.

```sh
python3 tools/strata_matrix.py build/results --suite chords --compare-to build/results-03
```

## Host and playback tests

With Playwright for Node and Chromium installed, pass the browser binary in `CHROMIUM` if needed. See [the VST3 instructions](../../../../docs/strata-vst.md) for SDK setup. The plug-in check uses Pedalboard and NumPy.

```sh
node tests/review_smoke.cjs build/listen/Listening-room.html
mkdir -p build/browser
cp artifacts/strata/Strata.html build/browser/
node tests/studio_smoke.cjs build/browser --bank
python3 tests/strata_host.py build/vst/VST3/Release/Strata.vst3 build/current/strata_catalog
build/current/strata_bench 13 256 8 48000
build/current/strata_soak 48000 128 20 --paced
build/current/strata_soak 48000 256 60 --paced
build/current/strata_soak 96000 512 60 --paced
build/current/strata_soak 48000 512 40 --paced
```

The optional `--bank` pass records the complete Studio audition of every factory program and each imported scoring patch. Chromium decodes the resulting WAVs at 48 kHz. The test checks for signal on both channels, the correct name and a duration over one second. It also runs the usual Studio interaction and export checks. These tests do not measure audio interface latency or establish glitch-free playback.

The [paced test](../../../../tools/strata_soak.cpp) resets one instrument per sound, varies articulation and controllers at 120 BPM, changes between one and four notes every two seconds and leaves four seconds to decay. It reports per-sound peak, guard action and tracked C++ allocations. Timing is measured against frames divided by sample rate. `cpu_over` counts buffers whose thread CPU time exceeded that budget. `wall_over` counts slow calls, including preemption. `deadline_misses` counts finishes after the scheduled end of a buffer, including late wake-ups. A stall can affect multiple deadlines. This is a user-space simulation on a shared Linux machine. No physical audio driver or real-time priority was used.

The [serial driver](../../../../src/standalone/strata_bench.cpp) renders a fixed set of parts as fast as possible. Each invocation reports an idle and an active result. In the CSV, `mean_budget_percent` uses wall time and `thread_budget_percent` uses CPU time. Divide `thread_over_budget` by `buffers` for the overrun rate. The table in the audit takes the median of each active metric separately. To repeat the comparison with the libraries built above, run the following in Bash.

```bash
c++ -std=c++20 -O3 -march=native -Ibuild/source-03/src src/standalone/strata_bench.cpp \
  build/old/libstrata.a build/old/libfilmcore.a -o build/old/strata_bench
for pass in 1 2 3
do
  versions="old current"
  if [ "$pass" = 2 ]; then versions="current old"; fi
  for test in 1-256-48000 13-256-48000 13-512-48000 20-256-48000 20-512-48000 13-512-96000
  do
    IFS=- read -r parts frames rate <<< "$test"
    for v in $versions
    do
      "build/$v/strata_bench" "$parts" "$frames" 8 "$rate" >"build/$v/$test-$pass.json"
    done
  done
done
for v in old current
do
  "build/$v/strata_bench" 13 512 180 48000 >"build/$v/three-minutes.json"
done
```
