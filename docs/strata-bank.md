# Strata factory sounds

The 48 patches use the same [parameter library](../src/strata/factory.cpp) in each host. The numbers here count from 1. Program indices in the C++ API start at 0. Suggested pitches below use middle C = C4 (MIDI 60).

For individual playing suggestions, see [all 54 sounds](strata-playing-notes.md). The [0.4.0 audit](strata-0.4.md) covers loud chords, repeated takes and the full keyboard.

## Find a starting point

| Programs | Role | Try first | Other sounds in order |
| --- | --- | --- | --- |
| 01–06 | Keys | Glass Meridian · D3 | Blackwood Felt, Wire Lanterns, Bone Marimba, Salt Harp, Tin Constellation |
| 07–12 | Strings | First Desks · G3 | Velvet Arc, Cinder Tremolo, Threadbare, Rope Bridge, North Window |
| 13–18 | Brass | Distant Signal · D3 | Copper Tongue, Vaulted Stone, Steel Horizon, Alarm Buoys, High Pass |
| 19–24 | Voices | Chapel Hum · D3 | Night Choir, Open Canticle, Hollow Vespers, Tidal Mouths, Ash Dialect |
| 25–30 | Textures | Rain on Glass · C4 | Heliosphere, Low Cloud, Porcelain Ice, Lantern Wake, Violet Static |
| 31–36 | Pulses | Relay Runner · A2 | Suture, Three Against Two, Switchyard, Pressure Lock, Signal Flags |
| 37–42 | Bass | Sinew · E2 | Red Earth, Bowed Current, Glass Jaw, Inductor, Stone Organ |
| 43–48 | Effects | Hide and Ash · G2 | Sinkhole, Alloy Knock, Fall Line, Updraft, Airlock |

**Glass Meridian** pairs a felt hammer and a quiet mallet with a slower layer of strings and vowels. Play D3, A3 and E4 together. Let the attack pass, then raise the mod wheel to carry the phrase into the bowed layer. Pull Expression down before releasing to leave the room ringing.

For a dry starting point, turn Space to zero. Blackwood Felt, Bone Marimba, Salt Harp and Hide and Ash each isolate one acoustic model. First Desks, Distant Signal and Chapel Hum isolate the three [ensemble sections](ensemble.md). Sinew exposes the oscillator and sub. When introducing a layer from zero, play a fresh note to start it.

## Shape a cue

- **Under dialogue** try Blackwood Felt and a short pedal. CC64 holds the notes and opens the sympathetic strings. Reduce Sympathy if close harmonies blur. For strings, start with Velvet Arc, pull down Air and lift Expression after the line.
- **For a slow reveal** hold Tidal Mouths through two bars of 4/4. A shared oscillator opens the vowel and changes Dynamics. Reducing Depth A toward centre narrows the vowel movement. Depth B independently controls the swell.
- **For a rhythmic bed** hold Relay Runner. The two modulation routes read the same 16 steps, accenting Dynamics and Cutoff in groups of 3 + 3 + 2 sixteenths. Draw a different accent shape or invert one depth around the midpoint. The steps change sound parameters and leave the pitches to the player.
- **For a hit point** line up a key press four quarter notes ahead with Updraft or eight ahead with Airlock. Hold until the cut. At 96 BPM that gives 2.5 or 5 seconds of lead time. Sinkhole supplies a separate downward gesture at the cut. Reduce Space or shorten Decay for a tighter stop.
- **For a hybrid bass entrance** try Steel Horizon around D2 or Bowed Current around A2. Both already have a lower octave. Check the low register before adding another bass track.

- **For a connected line** try Threadbare, Sinew, Bowed Current or Glass Jaw. Overlap two keys to hear a single line change pitch. Release the second key while holding the first to return. Shorten Glide on Setup for quicker transitions.
- **For a held texture** start with Lantern Wake. Play a chord for a second, then use CC69 or **Grains → Freeze → Hold**. Lift the keys, raise Grain mix and move Lookback. Return Freeze to Live before the cut to let the phrase decay.

## Controller and tuning notes

CC1 sets Dynamics and drives routes assigned to Wheel. CC11 controls Expression separately. CC69 switches grain capture between Live and Hold. CC74 adjusts Timbre and CC91 adjusts Space. Channel pressure changes vibrato on First Desks, opens the vowel on Chapel Hum and increases drive on Steel Horizon. Pressure routes require the host or input device to deliver that signal.

Most programs use equal temperament and a ±2-semitone bend. **Open Canticle** uses five-limit just tuning and **Hollow Vespers** uses quarter-comma meantone. Both anchor A4 at 440 Hz. Check intervals against other tracks or choose Equal when stacking them. The extended bend ranges are Violet Static ±7, Porcelain Ice ±12, Fall Line ±24 and Airlock ±48 semitones. Large bends can take notes beyond the useful range of individual models.

## Level check

The [factory test](../tests/factory_tests.cpp) plays each suggested note at normalized velocity 0.79 for eight beats at 120 BPM and measures another half-second after release. It checks normalized control values, unique patches, finite output, headroom, mono compatibility and maximum momentary loudness. The meter uses stereo K-weighted energy at 48 kHz in 400 ms windows every 100 ms.

In a native Linux release run, the 48 maximum momentary readings ranged from −27.85 to −20.50 LUFS. The highest single-note sample was −10.75 dBFS. The largest energy loss after averaging left and right was 1.27 dB. These figures describe that audition only. Chords, held pedal, edits and controller changes can move levels substantially. Check the output meter and trim Level when combining layers. The measurements do not establish listener preference or acoustic realism.
