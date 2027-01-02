# Strata VST3

Strata is a stereo software instrument. Insert it on a MIDI or instrument track, arm monitoring and play a chord. The plug-in has one 16-channel event input, one stereo output and no audio inputs. All sound is generated in the shared C++ instrument. No sample folder, impulse response or web service is needed.

![Strata in the Linux SDK editor host](../artifacts/strata/vst.png)

## Install a packaged build

Print approved cues before replacing a previous version. All 108 controls have the same IDs as in 0.3.0, but the sound has changed. The 0.4.0 Linux test package uses the host parameter editor. The graphical editor and its patch import and export buttons described below require a build with VSTGUI enabled. See the [0.4.0 test scope](strata-0.4.md).

Close the DAW, extract the archive and copy the **whole Strata.vst3 directory** for your operating system. Keep the nested Contents folder and all its files together. The two platform folders are alternatives.

| Platform | Bundle in archive | Standard destination |
| --- | --- | --- |
| Windows x86-64 | `Windows/Strata.vst3` | `C:\Program Files\Common Files\VST3\Strata.vst3` |
| Linux x86-64 | `Linux/Strata.vst3` | `~/.vst3/Strata.vst3` |

Reopen the host and rescan its plug-ins. In Cubase, add an instrument track, search for **Strata**, enable monitoring and open the instrument editor. Try **Glass Meridian** with CC1 and CC11. The earlier Windows build was unsigned and tested in Wine. The 0.4.0 package contains only the Linux build. Native Cubase compatibility is unverified. On Linux the graphical build needs X11 or a compatible XWayland host. The archive has no macOS binary.

## Load the scoring presets

In a host that imports VST3 presets, use its **Load Preset** command and choose a file from [VST3-Scoring](../artifacts/strata/VST3-Scoring). Try **Close Felt** at A3 and move the pedal slowly. The six files contain all 108 settings and work without the graphical editor. They load as edits to slot 1, so the factory selector may still say Glass Meridian. Changing programs replaces these edits. Save the project before moving on. Use the [.strata files](../artifacts/strata/Scoring) with Studio or the graphical editor.

The SDK host test compares each imported preset with the audio from the corresponding text patch. To regenerate the six files on Linux after building the test target, use an empty output folder. This command writes the six named files and replaces any existing copies in that folder.

```sh
mkdir -p build/vst/presets
build/vst/bin/strata_vst_tests "$PWD/build/vst/VST3/Release/Strata.vst3" \
  artifacts/strata/Scoring build/vst/presets
```

## Working in a session with the graphical editor

1. Pick a role on the left. Click any of the six patches in that role. **Audition** plays the suggested root for 1.8 seconds and extends tempo-synced lifts through the rise. Click again to end a held preview. This uses the track's actual output, so avoid auditioning during a print. A sleeping or disabled track may need monitoring enabled.
2. Ride **Dynamics** for intensity and **Expression** for independent level. Shape the dry instruments on **Body**, **Ensemble** and **Kinetic**. Turn up a silent layer and play a new note to trigger it.
3. In **Motion**, choose a source and target for either route. Drag Depth away from the centre. A negative depth reverses the movement. Select Steps as the source to hear the sixteen editable step values. The rate then sets the duration of each step. Bar labels assume 4/4.
4. Use **Effects** for room, drive, filtering and echo. Open **Grains** for reverse, interval shifts and Freeze. In **Setup**, select the octave offsets, tuning, bend range, velocity response, legato, glide and note priority.
5. Drag dials vertically, drag slider tracks horizontally or scroll over a control. Hold Shift for fine adjustment. Double-click a continuous control to restore its factory value. Click a list to select an option. Click outside the list or press Escape to cancel.
6. Use **A > B** to copy the current patch, then switch to B and try alternatives. Switching back recalls A. Both snapshots are local to this editor window. Saving the project recalls the active patch, including all 108 control values, its factory slot and bypass. Closing the editor discards the alternate snapshot. Pedal, pressure, pitch wheels and ringing voices are live performance state.

**Export** writes a portable `.strata` file. Use that extension in the save dialog. **Import** applies its values as edits to the current factory slot, preserving the original factory library. The browser studio and [offline renderer](strata-bounce.md) use the same text format. On Linux the native VSTGUI file dialogs require Zenity or KDialog. Project recall and the host's own preset management work without either helper.

### MIDI and automation

| Input | Mapping |
| --- | --- |
| Note on/off | Velocity and VST3 note IDs, including overlaps on the same key |
| CC1 | Dynamics and the Wheel modulation source |
| CC11 | Expression |
| CC64 | Sustain and sympathetic piano bus |
| CC69 | Grain capture, Live below 64 and Hold from 64 |
| CC74 | Timbre |
| CC91 | Space |
| Channel pressure | Pressure modulation source |
| Pitch bend | Independent on all 16 channels, selectable range of 2, 7, 12, 24 or 48 semitones |

The host must honor VST3 MIDI controller mappings, or automation can target the named parameters directly. Dynamics automation also updates the Wheel source. Pitch bend and legato lines are channel-specific. Other controls and effects are shared. Use the DAW mixer for channel volume and pan. CC120 invokes panic and CC123 releases all notes. The left and right peak meters are read-only and display the output after bypass gain. The plug-in does not advertise full MPE. Controller changes and note events apply at their supplied sample offsets. A program change takes precedence as the base at the same sample, followed by parameter overrides, then note events. The DSP smooths audible changes. Tempo follows the host from 30 to 300 BPM, with a 100 BPM default. The step clock locks to quarter-note position during playback.

## Build and install

Use CMake 3.25 or newer, a C++20 compiler and Steinberg VST3 SDK 3.8.1. The normal Strata engine build is independent of the SDK. These commands run from the repository root. Keep the SDK outside the repository's tracked files.

```bash
git clone --branch v3.8.1_build_84 --depth 1 https://github.com/steinbergmedia/vst3sdk.git build/vst3sdk
git -C build/vst3sdk submodule update --init --depth 1 base cmake pluginterfaces public.sdk vstgui4
cmake -S . -B build/vst -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSTRATA_VST3_SDK="$PWD/build/vst3sdk"
cmake --build build/vst --target Strata strata_vst_tests --parallel 2
ctest --test-dir build/vst -R '^strata_vst_tests$' --output-on-failure
```

For the Linux graphical build, use the SDK's [system requirements](https://steinbergmedia.github.io/vst3_dev_portal/pages/Getting+Started/How+to+setup+my+system.html#for-linux). On Debian 13, the relevant development packages include `pkg-config libx11-dev libxrandr-dev libxcb-util-dev libxcb-cursor-dev libxcb-keysyms1-dev libxcb-xkb-dev libxkbcommon-x11-dev libpango1.0-dev libcairo2-dev libgtkmm-3.0-dev libsqlite3-dev libexpat1-dev libwayland-dev wayland-protocols`. The editor uses X11 embedding, including under XWayland with a compatible host. For a smaller build using the DAW's parameter editor, add `-DSMTG_ENABLE_VSTGUI_SUPPORT=OFF` at configure time and omit the vstgui4 submodule.

The build writes the **entire** `Strata.vst3` bundle under `build/vst/VST3/Release/` on Linux. Copy that directory, including Contents and Resources, to `~/.vst3/` and rescan the host. No system installation runs automatically. The bundle includes the SDK and, for graphical builds, VSTGUI notices under Resources/licenses. Use the SDK matching your target platform. A Linux bundle cannot run directly on Windows or macOS.

### Optional Windows cross-build from Linux

The tested path used Debian 13, GCC 14 MinGW-w64 x86-64 with POSIX threads, Ninja and Wine 10. The [preparation script](../tools/prepare_mingw_sdk.py) copies the specified SDK into a new build directory. It adjusts the aligned allocator, Unicode entry point, shell integration and Windows headers. For this copy, VSTGUI uses standard C++ tasks and skips an optional DirectComposition opacity effect. The Strata canvas is opaque. Keep the SDK and VSTGUI notices in the distributed bundle.

```bash
python3 tools/prepare_mingw_sdk.py --sdk build/vst3sdk --output build/win-sdk
cmake -S . -B build/win -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/src/vst/mingw.cmake" \
  -DSTRATA_VST3_SDK="$PWD/build/win-sdk" \
  -DSMTG_RUN_VST_VALIDATOR=OFF -DSMTG_CREATE_MODULE_INFO=OFF \
  -DSMTG_CREATE_BUNDLE_FOR_WINDOWS=ON
cmake --build build/win --parallel 2 --target strata_bounce strata_vst_tests validator moduleinfotool

# In a Wine environment with the normal Z drive mapping
plugin="Z:$PWD/build/win/VST3/Release/Strata.vst3"
wine build/win/bin/moduleinfotool.exe -create -version 0.4.0 -path "$plugin" \
  -output "$plugin/Contents/Resources/moduleinfo.json"
wine build/win/bin/strata_vst_tests.exe "$plugin"
wine build/win/bin/validator.exe -e "$plugin"
```

The toolchain defaults to the system MinGW prefix under /usr. For a custom MinGW prefix, set WINROOT and add its bin directory to PATH. The native Linux build continues to use the unmodified SDK.

## Validation and limits

The plug-in accepts 32–192 kHz with float or double host buffers. Synthesis uses float stereo buses. It reports approximately 2 ms of processing latency and a conservative 45-second tail allowance for effects. The tail estimate applies to ordinary releases. A frozen grain texture can continue indefinitely while the host processes audio. Return Freeze to Live before the end of a print. This is a development build. A commercial DAW session, real-time dropouts on a dedicated audio interface and native Windows hardware remain untested.

The host test loads the exported plug-in through the SDK, sends MIDI, automation, transport and state, and compares PCM sample for sample with direct engine calls. It covers 44.1 kHz float and 96 kHz double, including meters, program changes, grain controls, bypass, a rejected truncated state and recall. The SDK also runs its validator on build. Run the extensive suite with

```bash
build/vst/bin/Release/validator -e "$PWD/build/vst/VST3/Release/Strata.vst3"
```

The validator logs setup errors for intentionally unsupported rates, including 22.05 and 384 kHz and three synthetic rates outside the supported range. Inspect the final test counts as well as the per-rate messages. In an earlier version the graphical editor was separately exercised in Steinberg EditorHost under Xvfb, including factory selection, a modulation menu, knob dragging and A/B comparison. Native file dialogs and hardware MIDI devices require testing on the intended workstation.


The [independent host test](../tests/strata_host.py) uses Pedalboard 0.9.26 and NumPy. It renders all factory programs, compares the six saved scoring presets against direct edits, and checks sessions across block sizes at five sample rates. The tested Pedalboard host forwarded mapped controller events at block starts. In the comparison, CCs sit on boundaries shared by both buffer sizes. The SDK host test separately exercises parameter offsets inside a block.

```bash
cmake --build build/vst --target strata_catalog
python3 tests/strata_host.py build/vst/VST3/Release/Strata.vst3 build/vst/strata_catalog
```

## Optional Audio Unit development target

For Xcode on macOS with the Steinberg 3.8.1 SDK and Apple's AudioUnitSDK, configure the wrapper explicitly. The SDK post-build step installs a linked component in the developer's user plug-in folder. Keep the matching VST3 build in place. This target still requires a Mac build, signing, validation and a Logic session recall test.

```sh
cmake -S . -B build/apple -G Xcode -DSTRATA_VST3_SDK="$VST3_SDK" \
  -DSMTG_AUDIOUNIT_SDK_PATH="$AUDIOUNIT_SDK" -DSMTG_ENABLE_AUV2_BUILDS=ON -DSTRATA_AUV2=ON
cmake --build build/apple --config Release --target StrataAU
auval -v aumu Strt FlSc
```
