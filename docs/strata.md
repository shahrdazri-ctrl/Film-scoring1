# Playing Strata

Strata turns a keyboard performance into layered acoustic and electronic sounds. It runs in a browser, as a VST3 instrument and as a command-line MIDI renderer. All three use the same 108 patch settings. You can write a sound in the browser and take it into a project as a small `.strata` text file.

[Open the instrument](../artifacts/strata/Strata.html) · [Hear the demo](../artifacts/strata/between-tides.mp3) · [Get the score](../artifacts/strata/between-tides.mid) · [Find a sound](strata-bank.md)

**Moving to 0.4.0** — Keep a copy of the old plug-in and print approved cues before upgrading. Saved settings remain usable but the models and factory voicings have changed. See [the listening guide and measurements](strata-0.4.md).

## First minute

1. Open **Strata.html** in a current desktop browser and click **Audition** to enable audio. If a file preview displays code, download the file and open the local copy. Some browsers require localhost, as described under [Browser setup](#browser-setup).
2. Play **A**, **G** and **K** together on a computer keyboard. Hold **Space** and release the keys. Move **Dynamics** up slowly while the strings emerge behind the hammer.
3. Select **Textures → Lantern Wake**. Let the chord play for a second. In **Grains**, change **Freeze** to **Hold**. Raise **Grain mix** toward 100% and move **Lookback**. Try **Interval → Fifths**. Return to **Live** when the scene changes.
4. Choose **Pulses → Relay Runner**. In **Modulation**, change the sixteen vertical steps and try a slower **Rate A**. The steps shape the sound of notes you play.
5. To compare your edit, use **A → B**, switch to **B**, then change one thing. Return to **A** to hear your starting point. **Save** keeps the sound in this browser or downloads it for another host.

![The browser instrument](../artifacts/strata/studio.png)

## Performance controls

| Action | Browser control |
| --- | --- |
| Chromatic octave | A W S E D F T G Y H U J K |
| Harder attack | Hold Shift while playing a computer key or press lower on a screen key |
| Octave down or up | Z or X |
| Sustain | Hold Space or toggle Sustain |
| Move a dial | Drag vertically or use the arrow keys. Hold Shift for finer adjustments |
| Return to saved value | Double-click a control |
| Enable or mute a source | Click its layer name. Play a fresh note when enabling a silent source |
| Undo or redo | Ctrl/Cmd + Z or Ctrl/Cmd + Shift + Z |
| Cut hanging sound | Escape or Panic |
| Assign a hardware knob | Right-click a control, move a free controller or choose a CC number, then Apply |

**MIDI** opens a list of available inputs after browser permission. Use CC1 for Dynamics, CC11 for Expression, CC64 for sustain, CC69 for grain Hold, CC74 for Timbre and CC91 for Space. CC7 sets a separate output trim and CC10 sets stereo balance in the browser and MIDI renderer. Pitch wheels are channel-specific. Pressure, pedals, the patch and its effects are shared across the browser instrument. Use separate plug-in instances or render distinct MIDI channels to obtain independent mixes.

The browser remembers favourites, user sounds and learned CC assignments in local storage on the current origin. Saved files are the portable copy. Moving the HTML, changing ports, private browsing or clearing browser data may hide stored sounds. Export valuable patches before changing machines.

## Sound design

| Page | What to try |
| --- | --- |
| Perform | Balance six sources. Dynamics shapes intensity. Timbre and Air shape attack and spectral detail. Motion sets movement, Space feeds the room and echo, Width controls the stereo image, and Weight shapes the low end. |
| Body | Change felt and sympathetic coupling on the piano, strike position on the mallet, pitch drop on the membrane and damping on the pluck. Variation gives deterministic differences between successive attacks. Many of these settings act on new strikes. |
| Acoustic | Choose materials, articulation, drum radius, hand alternation, soft pedal and string friction. Balance direct sound, early reflections and late reverb. See the [scoring guide](strata-scoring.md). |
| Ensemble | Blend strings, brass and a wordless vowel. Raise Spread for player detuning. Use a slower Attack and lift Dynamics after note-on for a soft entrance. |
| Kinetic | Combine oscillator edge, unison, sub, pulse and sweeps. Try **Updraft** four beats ahead of a hit, then **Airlock** eight beats ahead. |
| Grains | The instrument retains four seconds of its own stereo layer mix before expression and effects. Six overlapping grains can reverse, transpose, scatter and drift. A held patch with empty history arms on its first sound. It needs about 550 ms of material. |
| Effects | Drive uses fourfold oversampling. Shape the tone, add tempo-synced echo and set the room. The stereo output includes lookahead limiting. Leave headroom on the output meter. |
| Modulation | Two routes use oscillators, random hold, steps, pressure, velocity or wheel. Set a destination, then move Depth away from centre. The left half inverts the source. The two routes share one pattern with independent speeds. Bar labels assume 4/4. |
| Setup | Choose equal temperament, quarter-comma meantone or five-limit just intonation. Set bend range and octave offsets. Legato links overlapping Ensemble or Kinetic notes by MIDI channel. Select Last, High or Low priority. Acoustic attacks remain polyphonic. |

**One evolving cue sound.** Load Threadbare, copy A to B and switch to B. Play two overlapping notes a fifth apart. Raise Glide until you hear the transition. Set the second modulation route to Pressure → Vowel, add some choir and move Depth B to the right. Add a little Grain mix with Reverse at 100%. Hold after the second note. Return to A to compare the same gesture without those edits.

A patch saves parameters. It does not include recorded audio or the live grain history. To preserve a particular frozen chord, record the audio. For more detail see [ensemble](ensemble.md), [space](space.md), [the bank](strata-bank.md) and [the parameter map](../artifacts/strata/controls.csv).

## Capture and print

Set the tempo first. Click **Record** before playing. Let the reverb decay, then stop. Listen in the take window and download **24-bit WAV**, **MIDI** and **Initial patch** before choosing **New take**. The browser captures up to ten minutes at 48 kHz. A long stereo take can occupy several hundred megabytes of memory. Use the WAV for the exact performance.

The MIDI file uses 960 ticks per quarter with one tempo. Knob edits are encoded on Strata's NRPN page. The [offline renderer](strata-bounce.md) reads those edits. In a DAW, use [VST3 automation](strata-vst.md) for the plug-in controls. Tempo, controller routing, render latency and tails can differ between hosts. For clean MIDI recall, start a take with the old voices silent and the pedal and Freeze released.

## Working with Between Tides

The original 24-bar cue uses 13 instances and six tempo regions. The [score generator](../examples/between_tides.py) includes pickups, pedal, note overlaps, dynamics rides, stepped tempo, pitch bends and granular edits. The MP3 audition copy has a 4 dB level lift. The 24-bit prints keep the session gain.

| Cue marker | Beat | BPM | Listen for |
| --- | ---: | ---: | --- |
| Shore | 0 | 78 | Exposed felt attack, then its suspended grain trail |
| Lantern | 16 | 86 | Plucked movement and string entries |
| Crossing | 32 | 99 | Pulse, low strings and the first lift |
| White water | 56 | 108 | Layered rhythmic and ensemble writing |
| Horizon | 76 | 90 | The full sound falling away |
| Afterimage | 84 | 71 | Return to the keys and the room tail |

Open the DAWproject file in a compatible application to mix the printed stereo tracks. To change notes and instrumentation, use the MIDI file and load one Strata instance per part. MIDI channel 10 uses **Hide and Ash**. Disable automatic drum-kit assignment if your host applies one. For exact controller interpretation across all 13 parts, render the MIDI with **strata_bounce**.

## Browser setup

The built instrument is a self-contained HTML file. It needs WebAssembly SIMD, Web Audio and AudioWorklet. Hardware input also needs Web MIDI. To serve the repository copy locally, run this from the repository root, then open [the local instrument](http://127.0.0.1:8765/Strata.html). In an extracted distribution, replace `artifacts/strata` with the folder containing Strata.html.

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory artifacts/strata
```

To rebuild the web instrument on Linux, install CMake, Ninja, a C++20 compiler and [WASI SDK 25](https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-25). Use the SDK directory appropriate to your machine.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target strata_catalog strata_bounce
python3 tools/build_studio.py --sdk /path/to/wasi-sdk
```

The builder creates `build/Strata.html`, `build/strata.wasm` and `build/controls.csv`. It embeds the instrument binary and catalog data directly. The optional smoke test needs Node.js, Playwright and Chromium. It serves the bundle on a temporary loopback port.

```bash
CHROMIUM=/usr/bin/chromium node tests/studio_smoke.cjs
./build/strata_bounce build/smoke.mid build/replay.wav --channel 1=build/smoke.strata --replace
```

See [verification and limitations](strata-0.4.md) for the measured range of the build.
