#pragma once

#include "core/dsp_util.h"
#include "core/felt_piano.h"
#include "core/percussion.h"
#include "core/plucked_string.h"

#include <cmath>
#include <cstdint>

namespace proto {

// Deterministic per-note voicing variation.
//
// Each note draws a fixed sequence of small bipolar offsets from a seed built
// from its note id, MIDI note and lane. The offsets move voicing fields only:
// pitch, release time, stereo spread and the decay-controlling damping fields
// stay untouched. Mallet and membrane notes also vary decay time and get a
// small loudness trim (mallet gain in the engine from its modal level model,
// membrane outputLevel from measured dB sensitivities), so repeated notes
// differ clearly in tone and ring length while their overall level, tuning and
// stereo image stay close. An amount of 0 returns the base parameters
// bit-exactly and consumes no random draws, so default renders are unchanged.

inline float clampNoteVariation(float amount) {
    return std::isfinite(amount) ? clampf(amount, 0.0f, 1.0f) : 0.0f;
}

inline SplitMix64 voicingVariationRng(uint64_t noteId, int midi, uint64_t laneTag) {
    return SplitMix64(mixSeed(mixSeed(noteId, static_cast<uint64_t>(midi) * 2654435761ULL), laneTag));
}

inline FeltPianoParams varyFeltPianoParams(const FeltPianoParams& base, float amount, uint64_t noteId,
                                           int midi) {
    const float a = clampNoteVariation(amount);
    if (a == 0.0f) {
        return base;
    }
    SplitMix64 rng = voicingVariationRng(noteId, midi, 0x5049414E4FULL); // "PIANO"
    auto u = [&rng]() { return rng.bipolar(); };
    FeltPianoParams out = base;
    out.felt = clampf(out.felt + 0.06f * a * u(), 0.0f, 1.0f);
    out.hammerNoiseLevel = clampf(out.hammerNoiseLevel * (1.0f + 0.12f * a * u()), 0.0f, 2.0f);
    out.unisonLevelScale = clampf(out.unisonLevelScale * (1.0f + 0.08f * a * u()), 0.0f, 4.0f);
    out.unisonDetuneScale = clampf(out.unisonDetuneScale * (1.0f + 0.08f * a * u()), 0.0f, 4.0f);
    out.twinPhaseRandom = clampf(out.twinPhaseRandom + 0.06f * a * u(), 0.0f, 1.0f);
    out.attackScale = clampf(out.attackScale * (1.0f + 0.12f * a * u()), 0.25f, 4.0f);
    out.damperNoiseScale = clampf(out.damperNoiseScale * (1.0f + 0.15f * a * u()), 0.0f, 4.0f);
    out.bodyMix = clampf(out.bodyMix * (1.0f + 0.10f * a * u()), 0.0f, 1.0f);
    return out;
}

inline MalletParams varyMalletParams(const MalletParams& base, float amount, uint64_t noteId, int midi) {
    const float a = clampNoteVariation(amount);
    if (a == 0.0f) {
        return base;
    }
    SplitMix64 rng = voicingVariationRng(noteId, midi, 0x4D414C4C4554ULL); // "MALLET"
    auto u = [&rng]() { return rng.bipolar(); };
    MalletParams out = base;
    out.hardness = clampf(out.hardness + 0.30f * a * u(), 0.0f, 1.0f);
    out.strikePosition = clampd(out.strikePosition + 0.12 * static_cast<double>(a) * u(), 0.02, 0.5);
    out.contactSecondsScale = clampf(out.contactSecondsScale * (1.0f + 0.50f * a * u()), 0.25f, 4.0f);
    out.clickLevelScale = clampf(out.clickLevelScale * (1.0f + 1.20f * a * u()), 0.0f, 4.0f);
    out.bodyMix = clampf(out.bodyMix * (1.0f + 0.60f * a * u()), 0.0f, 1.0f);
    out.bodyScale = clampf(out.bodyScale * (1.0f + 0.30f * a * u()), 0.25f, 4.0f);
    out.decaySeconds = clampf(out.decaySeconds * (1.0f + 0.30f * a * u()), 0.05f, 20.0f);
    // outputLevel is trimmed in the engine with malletVariationLevelGain.
    return out;
}

inline MembraneParams varyMembraneParams(const MembraneParams& base, float amount, uint64_t noteId,
                                         int midi) {
    // On short, very high membranes a tiny decay-time variation can
    // dominate the entire tail. Narrow the random range in that register.
    const float a = clampNoteVariation(amount) * (1.f - .52f * clampf((midi - 74) / 12.f, 0.f, 1.f));
    if (a == 0.0f) {
        return base;
    }
    SplitMix64 rng = voicingVariationRng(noteId, midi, 0x4D454D4252414E45ULL); // "MEMBRANE"
    auto u = [&rng]() { return rng.bipolar(); };
    MembraneParams out = base;
    out.strikePosition = clampf(out.strikePosition + 0.35f * a * u(), 0.0f, 1.0f);
    out.noiseLevel = clampf(out.noiseLevel * (1.0f + 0.60f * a * u()), 0.0f, 2.0f);
    out.contactSeconds = clampd(out.contactSeconds * (1.0 + 0.45 * static_cast<double>(a) * u()), 0.0, 0.05);
    out.cavityLevelScale = clampf(out.cavityLevelScale * (1.0f + 0.45f * a * u()), 0.0f, 4.0f);
    out.thumpLevelScale = clampf(out.thumpLevelScale * (1.0f + 0.20f * a * u()), 0.0f, 4.0f);
    out.bodyMix = clampf(out.bodyMix * (1.0f + 0.20f * a * u()), 0.0f, 1.0f);
    out.bodyScale = clampf(out.bodyScale * (1.0f + 0.12f * a * u()), 0.25f, 4.0f);
    out.decaySeconds = clampf(out.decaySeconds * (1.0f + 0.35f * a * u()), 0.05f, 20.0f);
    // Small output trim that offsets the loudness drift of the voicing moves
    // above. The coefficients are mono-RMS dB sensitivities measured by
    // single-parameter sweeps on factory membrane notes: strike (dB per full
    // 0..1 step), cavity/thump/body (dB per relative scale change) and decay
    // (dB per relative decay change). The decay term is only partly
    // compensated, so ring-length differences stay audible.
    const double ds = static_cast<double>(out.strikePosition) - base.strikePosition;
    const double dcav =
        base.cavityLevelScale > 1.0e-6f ? static_cast<double>(out.cavityLevelScale) / base.cavityLevelScale - 1.0 : 0.0;
    const double dth =
        base.thumpLevelScale > 1.0e-6f ? static_cast<double>(out.thumpLevelScale) / base.thumpLevelScale - 1.0 : 0.0;
    const double dbm = base.bodyMix > 1.0e-6f ? static_cast<double>(out.bodyMix) / base.bodyMix - 1.0 : 0.0;
    const double dbs =
        base.bodyScale > 1.0e-6f ? static_cast<double>(out.bodyScale) / base.bodyScale - 1.0 : 0.0;
    const double dd =
        base.decaySeconds > 1.0e-6f ? static_cast<double>(out.decaySeconds) / base.decaySeconds - 1.0 : 0.0;
    // On a radial head the shell keeps its size and the beater moves.
    // The first radial mode projects most at the centre of the skin.
    const double trimDb = base.radialModes ?
        -0.5 * ds + 0.8 * dcav + 3.3 * dth + 0.52 * dbm + 0.52 * dbs + 3.6 * dd :
        2.8 * ds + 0.62 * dcav + 5.3 * dth + 0.52 * dbm + 0.52 * dbs + 5.0 * dd;
    out.outputLevel =
        clampf(static_cast<float>(static_cast<double>(base.outputLevel) * std::pow(10.0, -trimDb / 20.0)), 0.0f, 2.0f);
    return out;
}

inline PluckedStringParams varyPluckedStringParams(const PluckedStringParams& base, float amount, uint64_t noteId,
                                                   int midi) {
    // A bass period may exceed the entire attack window. Keep the
    // exposed contact transient steady until the first loop return.
    const float a = clampNoteVariation(amount) * (.25f + .75f * clampf((midi - 24) / 9.f, 0.f, 1.f));
    if (a == 0.0f) {
        return base;
    }
    SplitMix64 rng = voicingVariationRng(noteId, midi, 0x504C55434BULL); // "PLUCK"
    auto u = [&rng]() { return rng.bipolar(); };
    PluckedStringParams out = base;
    // Fractional pulse edges allow small contact changes without moving
    // the string position or the decay of the loop.
    out.pickToneScale = clampf(out.pickToneScale * (1.0f + 0.35f * a * u()), 0.05f, 4.0f);
    out.pickNoiseMix = clampf(out.pickNoiseMix + 0.08f * a * u(), 0.0f, 1.0f);
    out.bodyMix = clampf(out.bodyMix * (1.0f + 0.35f * a * u()), 0.0f, 1.0f);
    if (out.pickTransient >= 0) out.pickWidth *= 1. + .055 * a * u();
    if (out.pickTransient > 0)
        out.pickTransient = clampf(out.pickTransient * (1.f + .45f * a * u()), 0.f, 1.f);
    return out;
}

} // namespace proto
