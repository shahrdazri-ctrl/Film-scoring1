# Strata stereo effects

Use **Space** to move the instrument forward or back in a scene. At 0% the room and echoes are dry. At 50% you hear the settings in Effects. At 100% both return levels scale up to 1.7 times their settings, capped at full scale. **Width** folds the output to mono at 0%, preserves the natural upper stereo image at 50%, and raises side gain up to 1.6 at 100%. Check the cue at 0% to hear the mono fold.

### Starting points

Set the two performance controls above to 50% first. All other numbers below are percentages of control travel. Leave controls you are not using at their defaults.

| Use | Reverb | Size | Decay | Absorption | Pre-delay | Echo | Echo time | Feedback |
|---|---|---|---|---|---|---|---|---|
| Close felt piano under dialogue | 15 | 23 | 24 | 73 | 9 | 0 | — | — |
| Wide sustained strings | 38 | 78 | 66 | 47 | 34 | 0 | — | — |
| Moving pluck pattern | 19 | 42 | 35 | 54 | 13 | 36 | 1/8 dotted | 35 |
| Distant metallic bloom | 78 | 94 | 82 | 21 | 57 | 16 | 1/4 | 28 |

- Raise **Pre-delay** to separate the strike from the reflections. Each percent adds one millisecond before sound enters the room.
- For a longer tail, raise **Decay**. Use **Size** to shift the timing of the reflections. On a held sound, either control can move while the tail plays.
- Raise **Absorption** when sustained high frequencies obscure speech. For more definition at the front of the note, try raising **Air** while keeping absorption high.
- For a grittier bass, raise **Drive** and then lower **Cutoff**. **Resonance** emphasizes the moving cutoff. Slightly reduce **Level** before sweeping high resonance.
- Use **Expression** to pull back the playing while leaving a tail audible. **Level** trims the complete return before peak protection. Reverb at 100% with Space at 50% gives a fully wet output.
- For an exposed ending, allow the echo to decay before stopping the render. At long spacings, feedback is limited to a nominal 60 dB drop in 24 seconds after the first echo. The room adds its own tail.

### Signal flow and limits

One stereo rack processes the instrument sum. Only `prepare` allocates. The nominal latency is `round(0.002 × sampleRate)` frames, including when the returns are dry. Sample rates from 32 to 192 kHz are supported. Audio timing and decay are independent of host block size. Reset clears delay histories and restarts modulation.

1. A gain-compensated soft saturator evaluates the nonlinear correction at 4× sample rate using first-order antiderivative antialiasing. The dry path passes through a matched 24-frame delay.
2. A trapezoidal state-variable filter covers 40 Hz to 20 kHz, subject to a 0.45-times-sample-rate limit. The top 3.125% of Cutoff blends to bypass. A 16 Hz high-pass removes DC. Weight, Timbre and Air also adjust the common bass shelf, tilt and treble shelf.
3. A filtered stereo echo rotates the initial field and alternates sides on subsequent repeats. Echo time follows one of nine tempo divisions, from a 32nd note to a half note. Feedback is at most 0.82. Delay changes crossfade between read heads over 27 ms.
4. The room receives the direct signal plus half of the echo return. Eight early taps, four stereo all-pass stages and a modulated 16-line feedback network generate the response. The normalized Hadamard matrix redistributes energy. Decay sets a nominal low-frequency time of `0.55 × 20^decay` seconds for a control value from 0 to 1. Actual broadband decay varies with absorption and the source. Size changes crossfade the internal read heads over 66 ms. Fading a return to zero clears its history.
5. A fourth-order Linkwitz–Riley high-pass at 120 Hz narrows the side channel in the bass. The mid path has matched phase. A stereo-linked limiter uses a 4× interpolated detector, lookahead, a brief peak hold and an 85 ms release. Its internal threshold is −1.7 dBFS. Leave headroom when summing instances and check the final delivery master with a calibrated true-peak meter.

The implementation uses equations, generated interpolation coefficients and runtime delay buffers. It loads no audio or impulse responses.

### Regression checks

`tests/space_tests.cpp` exercises timing, alternating echoes, filtered drive, impulse decay and density, stereo imaging, moving room geometry, reset, buffer splits, invalid inputs and peak control. It also checks for render-time C++ allocations through the existing tracker when enabled.

In a 48 kHz native Release run, the 40 Hz side level was 38.3 dB below mid for a left-only sine. The folded third harmonic of an 11,234 Hz sine at 92% drive measured −93.5 dBc. A separate 16× windowed-sinc reconstruction measured peaks of −1.70 dBFS for a phase-offset 12 kHz overload and −1.53 dBFS for the seeded broadband overload. These measurements cover those signals and do not establish broadcast compliance or listening quality.
