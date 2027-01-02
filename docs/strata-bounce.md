# Strata MIDI bounce

Turn a Standard MIDI file into a 24-bit stereo WAV, with optional channel stems and labelled picture markers. The renderer uses the same instrument and factory patches as the [studio](strata.md) and [VST3](strata-vst.md). It runs offline without an audio device, plug-in SDK or sample library.

## Build and listen

From the repository root, build the native command and print the patch list. The examples use a single-configuration generator.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target strata_bounce --config Release
./build/strata_bounce --list
```

On a multi-configuration generator, use the executable in `build/Release`. Use `./build/strata_bounce --inspect take.mid` to check the channel numbers, source track names, first sounds and marker times before rendering.

To play a single-channel MIDI take exported by the studio, assign the saved patch to its channel.

```sh
./build/strata_bounce take.mid take.wav --channel 1=MyPatch.strata
```

To hear the included *Between Tides* score, generate its MIDI with Python 3 and render all 13 channels. The file carries its own program changes. Each part follows the same conductor map.

```sh
python3 examples/between_tides.py build/between-tides.mid
./build/strata_bounce --inspect build/between-tides.mid
./build/strata_bounce build/between-tides.mid build/prints/between-tides.wav \
  --tail 5 --headroom 2 --start-sample 172800000 \
  --report build/prints/between-tides.json --stems build/prints/stems
```

For the [six scoring sounds](../artifacts/strata/scoring-set.mid), assign one patch per channel in the order below. Without these assignments the file plays the default sound on every channel. The rendered [scoring demo](../artifacts/strata/scoring-set.mp3) includes 1.5 seconds for the final decay.

```sh
patches=artifacts/strata/Scoring
./build/strata_bounce artifacts/strata/scoring-set.mid build/scoring.wav --tail 1.5 \
  --channel "1=$patches/Close Felt.strata" --channel "2=$patches/Open Upright.strata" \
  --channel "3=$patches/Muted Pulse.strata" --channel "4=$patches/Glass Chimes.strata" \
  --channel "5=$patches/Soft Low Hit.strata" --channel "6=$patches/Bowed Soundboard.strata"
```

For a three-part score, export each part on a separate MIDI channel and include the tempo track. This example uses factory ID 0 on channel 1, Velvet Arc on 2 and a user patch on 3. The score starts one hour into the picture at 48 kHz. Change the paths and assignments to match your cue.

```sh
./build/strata_bounce cue.mid prints/cue.wav \
  --channel 1=0 --channel '2=Velvet Arc' --channel 3=MyPatch.strata \
  --rate 48000 --tail 10 --headroom 3 --start-sample 172800000 \
  --stems prints/stems --report prints/cue.json
```

## Delivery controls

| Option | Meaning |
| --- | --- |
| `--channel N=PATCH` | Pin channel 1–16 to a factory ID from `--list` (zero-based), exact name, or complete `.strata` patch file. Repeat for other parts. |
| `--rate HZ` | 32,000–192,000 Hz, default 48,000. |
| `--tail SECONDS` | Keep this much audio after the last track ends. Range 0–180 seconds, default 6. A long feedback delay may need 30 seconds or more. |
| `--headroom DB` | Reserve 0–36 dB below full scale. Default 3. This uses PCM sample peaks and only attenuates. |
| `--start-sample N` | Write a Broadcast Wave time reference on the mix and stems. Supply an integer sample frame from midnight at the output sample rate, within the first day. Overrides the MIDI SMPTE offset. |
| `--stems DIR` | Write one aligned stereo WAV per channel with note-ons, named `ch01.wav` through `ch16.wav`. |
| `--report FILE` | Write JSON with sample positions, tempo events, markers, source tracks, first sounds, applied program changes, note counts, common gain, measured sample peaks and latency removed. Silence has a null peak. |
| `--replace` | Permit replacement of existing outputs. By default, an existing output stops the bounce. Use a fresh stems directory when the set of playing channels changes. |

Every channel starts on **Glass Meridian** unless pinned. Unpinned channels follow MIDI Program Change numbers directly as Strata factory IDs. An unknown program is reported with its channel so you can override it. Program changes recall the new patch's parameters while keeping the channel's CC7 trim. Pinned channels ignore program changes. Drum channel 10 works like every other channel and needs its own patch assignment. The bank is described in [Strata sounds](strata-bank.md).

## Playing and sync

- Each played MIDI channel has its own voices, pedals, clocked modulation, delay and room. Tracks sharing a channel share that instrument. Route parts to different channels for separate stems.
- Notes, release, velocity, channel pressure and pitch wheel follow MIDI event times. Pitch wheel range comes from the current patch. Repeated note numbers release oldest first.
- CC1 controls Dynamics, CC7 trims the channel, CC10 sets stereo balance, CC11 sets Expression, CC64 holds sustain, CC69 holds or releases grain capture, CC74 adjusts Timbre and CC91 adjusts Space. CC120, CC121 and CC123 invoke the instrument's silence, controller reset and note release operations. Unmapped controllers, per-key pressure and SysEx are ignored.
- Formats 0 and 1 support ticks per quarter note and SMPTE divisions at 24, 25, 29.97 drop-frame and 30 fps. Equal-tick events follow file order. The default tempo is 120 BPM. Tempo events preserve exact note timing, including fractional frame carry. Tempo-synced sound controls operate from 30 to 300 BPM and issue a warning outside that range.
- An SMF SMPTE Offset at tick zero or `--start-sample` adds a `bext` timestamp. Audio begins at MIDI tick zero and includes the file's leading rests. Use the DAW's original-timestamp placement to spot the files. MIDI markers and cue points become RIFF cue labels at positions relative to the WAV start. Names are limited to 255 printable ASCII characters. Markers at the very end of a zero-tail print remain in the report.
- The final end-of-track releases held notes and pedals. Strata's processing delay is trimmed from all files. The mix and every stem have matching lengths. A bounded two-pass render measures the loudest sample across the mix and all stems, then applies one common gain. Each channel receives deterministic triangular dither on nonzero samples. The mix sums those 24-bit integers exactly. Import stems at unity with neutral stereo balance and no additional processing to reproduce the mix.
- This is a performance render. Plug-in parameter automation outside the exported MIDI stream needs a saved patch or a separate host render. For broadcast delivery, measure integrated loudness and true peak on the finished cue.

### Capturing edits

The browser exports the initial patch separately. Assign it to each MIDI channel you recorded. **Initial patch** includes the control settings at record start. A patch stores parameter values only. A frozen buffer or reverb already sounding when you start recording will be present in the WAV. To recreate the whole gesture in MIDI, start recording before playing the first note or engaging Hold.

The browser writes control edits as MIDI NRPNs. The renderer reads CC99 = 83, CC98 = the zero-based parameter index, CC6 = the high seven data bits, and CC38 = the low seven. CC6 also works by itself. Send CC99 and CC98 with value 127 after the edit to deselect. Selection is independent for each channel. The ordered keys are defined by [parameters.inc](../src/strata/parameters.inc), including 16 step controls. The generated [control map](../artifacts/strata/controls.csv) includes all 108 indices and their VST3 IDs. In a VST3 host use named parameter automation for these edits. The VST3 does not decode the NRPN stream.

### Check the print and build an audio session

```sh
python3 tools/check_strata_print.py build/prints/between-tides.wav \
  build/prints/stems build/prints/between-tides.json
python3 tools/strata_session.py build/prints/between-tides.json build/prints/stems \
  build/prints/Between-Tides.dawproject --title "Between Tides"
```

The checker needs NumPy. It reads 24-bit PCM integers, cue labels, sample positions and the optional Broadcast Wave origin independently. It fails on a missing or mismatched stem. Use an empty print directory for a fresh cue.

The session exporter uses Python 3.10 or later and its standard library. It packs the actual stereo WAVs, named tracks, neutral faders and pan, master routing, stepped tempo automation and markers into a [DAWproject 1.0](https://github.com/bitwig/dawproject) archive. The arrangement starts at beat zero. The files carry the original BWF time reference when one was specified. The exporter reads the frame-based tempo map back onto the MIDI grid. Time signatures and instrument instances are omitted. Keep the MIDI alongside the session for note editing. For a host without DAWproject support, extract the ZIP container and import the WAVs under `audio/` at a common start.

For optional XML validation, install lxml and pass `--schemas /path/to/dawproject` pointing to the upstream directory with Project.xsd and MetaData.xsd. Use `--replace` only when intentionally replacing a session.

## Limits and tests

Each WAV uses standard RIFF with a maximum size near 4 GiB. Reduce the sample rate or split long scores if a render exceeds the limit. The reader accepts MIDI files up to 64 MiB, 1,024 tracks, two million retained events and 4,096 markers. Invalid track bounds, incomplete events and malformed patches fail before export.

```sh
cmake --build build --target strata_bounce strata_bounce_tests --config Release
ctest --test-dir build -C Release -R strata_bounce --output-on-failure
```

## Floating-point handoff

Use the default 24-bit stems to reconstruct the PCM master exactly. For a mix engineer who wants independent levels, use this command.

```sh
build/strata_bounce cue.mid reference.wav --stems tracks --float-stems --no-guard --report print.json
```

Each float stem is 32-bit IEEE stereo at the engine rate. The file includes the patch effects, automation, cue markers and any BWF timestamp. It precedes master headroom attenuation, dither and PCM rounding. Float stems can exceed unity. The reference mix still receives peak headroom and 24-bit quantization. Apply the reported gain when comparing a sum with the reference.

The guard is on by default. The optional switch bypasses its gain changes on every instrument while retaining the same delay compensation. Read `guard_enabled`, `max_reduction_db` and `stem_bits` per channel in the report. Check the final summed print after any sample-rate conversion. The DAWproject and integer recombination tools expect default 24-bit stems.

For separate room prints, recall the same automation and patch in three passes. Leave Space and Reverb unchanged. Solo one of Close, Reflections and Hall tail by turning the other two to zero. Use float stems with the guard disabled for these passes. Close includes the echo return.
