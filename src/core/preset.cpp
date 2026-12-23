#include "core/preset.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {

float finiteOr(float value, float fallback) {
    return std::isfinite(value) ? value : fallback;
}

float clamped(float value, float lo, float hi) {
    return std::min(hi, std::max(lo, value));
}

// Piecewise linear interpolation between a low anchor (0), the base value
// (0.5) and a high anchor (1). At value 0.5 the result equals base exactly.
float anchorPoint(float base, float value, float low, float high) {
    const float t = clamped(finiteOr(value, 0.5f), 0.0f, 1.0f);
    if (t <= 0.5f) {
        return base + (low - base) * ((0.5f - t) / 0.5f);
    }
    return base + (high - base) * ((t - 0.5f) / 0.5f);
}

bool nearlyEqual(float a, float b) {
    return std::fabs(a - b) <= 1.0e-9f;
}

float finiteClamped(float value, float lo, float hi, float fallback) {
    return std::isfinite(value) ? clamped(value, lo, hi) : fallback;
}

TuningTable sanitizeTuning(TuningTable table) {
    const int value = static_cast<int>(table);
    return (value >= 0 && value < kTuningTableCount) ? table : TuningTable::TwelveTet;
}

} // namespace

const char* macroName(MacroId id) {
    switch (id) {
    case MacroId::Dynamics:
        return "Dynamics";
    case MacroId::Timbre:
        return "Timbre";
    case MacroId::Air:
        return "Air";
    case MacroId::Motion:
        return "Motion";
    case MacroId::Space:
        return "Space";
    case MacroId::Width:
        return "Width";
    case MacroId::Weight:
        return "Weight";
    default:
        return "Unknown";
    }
}

const char* presetName(int presetIndex) {
    switch (std::clamp(presetIndex, 0, kPresetCount - 1)) {
    case 0:
        return "Felt Hall";
    case 1:
        return "Intimate Felt";
    default:
        return "Bright Meantone";
    }
}

EnginePreset makePreset(int presetIndex) {
    const int index = std::clamp(presetIndex, 0, kPresetCount - 1);
    EnginePreset preset;
    preset.macros.fill(0.5f);

    if (index == 0) {
        // "Felt Hall": the prototype defaults.
        preset.id = 0;
        return preset;
    }

    if (index == 1) {
        // "Intimate Felt": soft, close, dark felt piano in a small room.
        preset.id = 1;
        preset.tuning = TuningTable::TwelveTet;
        preset.reverbEnabled = true;
        preset.reverb = makeRoomConfig();
        preset.reverbWet = 0.16f;
        preset.outputGain = 0.85f;
        preset.width = 0.9f;
        preset.velocityScale = 0.95f;
        preset.motionDepth = 0.0f;
        preset.piano.modes = 24;
        preset.piano.felt = 0.88f;
        preset.piano.hammerNoise = true;
        preset.piano.hammerNoiseLevel = 0.25f;
        preset.piano.outputLevel = 0.55f;
        preset.piano.decayScale = 1.1f;
        preset.mallet.hardness = 0.30f;
        preset.mallet.decaySeconds = 1.0f;
        preset.mallet.outputLevel = 0.50f;
        preset.membrane.decaySeconds = 0.9f;
        preset.membrane.damping = 0.65f;
        preset.membrane.pitchDrop = 0.03f;
        preset.membrane.noiseLevel = 0.35f;
        preset.membrane.outputLevel = 0.55f;
        preset.pluck.damping = 0.75f;
        preset.pluck.pluckPosition = 0.25f;
        preset.pluck.decayScale = 1.0f;
        preset.pluck.outputLevel = 0.50f;
        return preset;
    }

    // "Bright Meantone": bright plate space and quarter-comma meantone tuning.
    preset.id = 2;
    preset.tuning = TuningTable::QuarterCommaMeantone;
    preset.reverbEnabled = true;
    preset.reverb = makePlateConfig();
            preset.reverbWet = 0.22f;
        preset.outputGain = 1.10f;
        preset.width = 1.1f;
    preset.velocityScale = 1.05f;
    preset.motionDepth = 0.0f;
    preset.piano.modes = 32;
    preset.piano.felt = 0.30f;
    preset.piano.hammerNoise = true;
    preset.piano.hammerNoiseLevel = 0.45f;
    preset.piano.outputLevel = 0.60f;
    preset.piano.decayScale = 0.9f;
    preset.mallet.hardness = 0.85f;
    preset.mallet.decaySeconds = 1.15f;
    preset.mallet.outputLevel = 0.60f;
    preset.membrane.decaySeconds = 0.85f;
    preset.membrane.damping = 0.55f;
    preset.membrane.pitchDrop = 0.03f;
    preset.membrane.noiseLevel = 0.50f;
    preset.membrane.outputLevel = 0.62f;
    preset.pluck.damping = 0.30f;
    preset.pluck.pluckPosition = 0.14f;
    preset.pluck.decayScale = 0.85f;
    preset.pluck.outputLevel = 0.60f;
    return preset;
}

EnginePreset presetWithMacros(const EnginePreset& base, const std::array<float, kMacroCount>& macroValues) {
    EnginePreset out = base;
    std::array<float, kMacroCount> m{};
    for (int i = 0; i < kMacroCount; ++i) {
        const float v = macroValues[static_cast<size_t>(i)];
        m[static_cast<size_t>(i)] = std::isfinite(v) ? clamped(v, 0.0f, 1.0f) : 0.5f;
    }
    out.macros = m;

    // Dynamics: note-on velocity response.
    out.velocityScale = clamped(anchorPoint(base.velocityScale, m[0], 0.60f, 1.25f), 0.25f, 2.0f);

    // Timbre: brightness / hardness / damping of the organic voices.
    out.piano.felt = clamped(anchorPoint(base.piano.felt, m[1], 0.95f, 0.15f), 0.0f, 1.0f);
    out.mallet.hardness = clamped(anchorPoint(base.mallet.hardness, m[1], 0.20f, 0.98f), 0.0f, 1.0f);
    out.pluck.damping = clamped(anchorPoint(base.pluck.damping, m[1], 0.85f, 0.15f), 0.0f, 1.0f);

    // Air: hammer / click noise and pluck excitation brightness.
    out.piano.hammerNoiseLevel =
        clamped(anchorPoint(base.piano.hammerNoiseLevel, m[2], 0.05f, 0.90f), 0.0f, 2.0f);
    out.membrane.noiseLevel = clamped(anchorPoint(base.membrane.noiseLevel, m[2], 0.10f, 0.90f), 0.0f, 2.0f);
    out.pluck.pluckPosition = clamped(anchorPoint(base.pluck.pluckPosition, m[2], 0.45f, 0.08f), 0.05f, 0.5f);

    // Motion: amplitude-motion depth.
    out.motionDepth = clamped(anchorPoint(base.motionDepth, m[3], 0.0f, 0.25f), 0.0f, 1.0f);

    // Space: reverb send level.
    out.reverbWet = clamped(anchorPoint(base.reverbWet, m[4], 0.0f, 0.65f), 0.0f, 2.0f);

    // Width: stereo width.
    out.width = clamped(anchorPoint(base.width, m[5], 0.0f, 1.5f), 0.0f, 2.0f);

    // Weight: master level and membrane body level.
    out.outputGain = clamped(anchorPoint(base.outputGain, m[6], 0.65f, 1.15f), 0.0f, 2.0f);
    out.membrane.outputLevel = clamped(anchorPoint(base.membrane.outputLevel, m[6], 0.40f, 0.80f), 0.0f, 2.0f);

    return out;
}

EnginePreset normalizePreset(const EnginePreset& preset) {
    const FeltPianoParams pianoDefaults{};
    const MalletParams malletDefaults{};
    const MembraneParams membraneDefaults{};
    const PluckedStringParams pluckDefaults{};
    const EnginePreset presetDefaults{};

    EnginePreset out = preset;
    out.tuning = sanitizeTuning(preset.tuning);
    out.reverb = clampReverbConfig(preset.reverb);
    out.reverbWet = finiteClamped(preset.reverbWet, 0.0f, 2.0f, 0.0f);
    out.outputGain = finiteClamped(preset.outputGain, 0.0f, 4.0f, presetDefaults.outputGain);
    out.width = finiteClamped(preset.width, 0.0f, 2.0f, presetDefaults.width);
    out.velocityScale = finiteClamped(preset.velocityScale, 0.25f, 2.0f, presetDefaults.velocityScale);
    out.motionDepth = finiteClamped(preset.motionDepth, 0.0f, 1.0f, presetDefaults.motionDepth);
    for (int i = 0; i < kMacroCount; ++i) {
        const auto index = static_cast<size_t>(i);
        out.macros[index] = finiteClamped(preset.macros[index], 0.0f, 1.0f, 0.5f);
    }

    out.piano.modes = std::clamp(preset.piano.modes, 1, kMaxModalModes);
    out.piano.felt = finiteClamped(preset.piano.felt, 0.0f, 1.0f, pianoDefaults.felt);
    out.piano.hammerNoise = preset.piano.hammerNoise;
    out.piano.hammerNoiseLevel =
        finiteClamped(preset.piano.hammerNoiseLevel, 0.0f, 2.0f, pianoDefaults.hammerNoiseLevel);
    out.piano.outputLevel = finiteClamped(preset.piano.outputLevel, 0.0f, 2.0f, pianoDefaults.outputLevel);
    out.piano.decayScale = finiteClamped(preset.piano.decayScale, 0.25f, 4.0f, pianoDefaults.decayScale);

    out.mallet.hardness = finiteClamped(preset.mallet.hardness, 0.0f, 1.0f, malletDefaults.hardness);
    out.mallet.decaySeconds = finiteClamped(preset.mallet.decaySeconds, 0.05f, 20.0f, malletDefaults.decaySeconds);
    out.mallet.outputLevel = finiteClamped(preset.mallet.outputLevel, 0.0f, 2.0f, malletDefaults.outputLevel);

    out.membrane.decaySeconds =
        finiteClamped(preset.membrane.decaySeconds, 0.05f, 20.0f, membraneDefaults.decaySeconds);
    out.membrane.damping = finiteClamped(preset.membrane.damping, 0.0f, 1.0f, membraneDefaults.damping);
    out.membrane.pitchDrop = finiteClamped(preset.membrane.pitchDrop, 0.0f, 0.15f, membraneDefaults.pitchDrop);
    out.membrane.noiseLevel = finiteClamped(preset.membrane.noiseLevel, 0.0f, 2.0f, membraneDefaults.noiseLevel);
    out.membrane.outputLevel = finiteClamped(preset.membrane.outputLevel, 0.0f, 2.0f, membraneDefaults.outputLevel);

    out.pluck.damping = finiteClamped(preset.pluck.damping, 0.0f, 1.0f, pluckDefaults.damping);
    out.pluck.pluckPosition = finiteClamped(preset.pluck.pluckPosition, 0.05f, 0.5f, pluckDefaults.pluckPosition);
    out.pluck.decayScale = finiteClamped(preset.pluck.decayScale, 0.25f, 2.0f, pluckDefaults.decayScale);
    out.pluck.outputLevel = finiteClamped(preset.pluck.outputLevel, 0.0f, 2.0f, pluckDefaults.outputLevel);
    return out;
}

bool reverbConfigsEqual(const ReverbConfig& a, const ReverbConfig& b) {
    for (size_t i = 0; i < a.baseDelays.size(); ++i) {
        if (a.baseDelays[i] != b.baseDelays[i]) {
            return false;
        }
    }
    return nearlyEqual(a.rt60, b.rt60) && nearlyEqual(a.size, b.size) && nearlyEqual(a.damping, b.damping) &&
           nearlyEqual(a.preDelaySeconds, b.preDelaySeconds) && nearlyEqual(a.diffusion, b.diffusion) &&
           nearlyEqual(a.modulationDepthMs, b.modulationDepthMs) &&
           nearlyEqual(a.modulationRateHz, b.modulationRateHz) && nearlyEqual(a.lowCutHz, b.lowCutHz) &&
           nearlyEqual(a.inputGain, b.inputGain) && nearlyEqual(a.outputGain, b.outputGain);
}

} // namespace proto
