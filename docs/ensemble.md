# Playing the Strata ensemble

Turn up the **Ensemble** mixer channel, hold a note, and move the three section levels. All three follow the same key, tuning and pitch bend. New sections can fade in during a held note. Keep the Ensemble channel open when playing the note so the engine starts a voice for it.

- **Strings** has a bowed harmonic source, a register-dependent wooden body and an upper bridge resonance. Raise Timbre for a brighter edge. Push Motion above 68% for increasingly deep tremolo.
- **Brass** reaches the note from slightly below on a light low strike or from above on a firm one. High notes settle from a narrower pitch range. Play firmly with a short Attack for an accent. Raise Dynamics during a held chord to open the upper harmonics.
- **Choir** uses a glottal pulse, five vowel formants, nasal resonances and filtered breath. Vowel moves from a closed hum through *oo* at 33%, *oh* at 67% and *ah* at 100%. Each attack starts with a more closed vowel. A model of the harmonic energy compensates for level changes when a strong harmonic passes through a resonance.

For a gradual brass entrance beneath strings, try Strings at 65%, Brass at 10%, Spread at 45% and Attack near 35%. Raise Brass and Dynamics together as the phrase builds. Use Expression to duck the phrase without darkening it. For a focused vocal line, start with Choir at 80%, Vowel near 35%, Spread near 20% and Vibrato near 25%. Open the vowel as the note develops. Leave room at the mixer when stacking layers.

## Performance controls

| Control | Musical response |
| --- | --- |
| Dynamics | Changes loudness and the intensity of the exciter. The instrument maps CC1 here. |
| Timbre | Adjusts harmonic bandwidth, bridge and bell resonances, and the upper vocal formants. |
| Air | Adds independent filtered bow or breath noise, strongest at the attack and during bow changes or breaths. |
| Motion | Varies drift, retakes and tremolo depth. Each player has independent timing. |
| Weight | Emphasizes lower resonances. The choir also compensates for vowel level. |
| Spread | Fades from a single centered principal to seven players by 50%. Higher values increase pitch and onset dispersion. |
| Vibrato | Introduces pitch movement after the attack. Independent rates center near 5.35 Hz. |
| Attack | Sets a base rise time of 8 ms plus 1.26 seconds times the squared control value. Velocity and individual player timing adjust it. The attack setting is sampled on entry. |
| Release | Sets the time to fall by 60 dB after note release, from 70 ms to 3 seconds with a quadratic curve. The release setting is sampled when release begins. |

## What the engine generates

Each MIDI channel keeps a stable seating plan. Take and strike count change the gesture, while each pitch changes the timing and phase of individual players. A connected line keeps its section. The lead player changes pitch first, the rest of the section follows and vibrato relaxes briefly. Slurs use the existing players. Repeated strikes start a fresh attack.

Each seat has pressure-dependent waveforms calculated from harmonic series during preparation. Strings use a bow contour with bridge phase differences. For brass a steepening pressure wave adds upper harmonics as the lip buzz establishes itself. The choir couples the glottal pulse to the vowel resonances and closes down on release. Each player has a resonance before panning. Each section has a stereo bank of eight resonators and a separate contact path. Control changes use 48-frame intervals with audio-rate ramps. A real-time render can hold 16 notes and six additional 5 ms fades for voice stealing. The layer has no recorded input, sample library or impulse response.

The engine models hybrid orchestral colours. A player is an oscillator with individual pitch, timing, articulation and pan. Players in one section share its resonances. The choir sings vowels only. The dry mix is additive, so a loud chord can exceed unity before the instrument effects and output stage.

## Verification

[The ensemble tests](../tests/ensemble_tests.cpp) sweep 21 pitches from MIDI 24 through 84 in three-semitone steps. Each dry note runs for 1.3 seconds at 48 kHz with velocity 0.8, one section at unity and other controls at their defaults. The measurement omits the first 250 ms and averages the remaining stereo energy per note. The following values summarize the per-note dB readings from the Linux release build.

| Section | Mean RMS | Standard deviation | Side/mid energy ratio |
| --- | ---: | ---: | ---: |
| Strings | −24.08 dBFS | 1.44 dB | −11.20 dB |
| Brass | −23.83 dBFS | 0.78 dB | −10.33 dB |
| Choir | −23.54 dBFS | 0.55 dB | −9.59 dB |

The tests also check pitch, vowel movement, articulation, high-register purity, release, reset, allocation and host block splits. These measurements establish repeatability and signal behaviour. Evaluating the musical realism of the ensemble still requires listening in context.
