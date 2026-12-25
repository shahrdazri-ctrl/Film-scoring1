#include "core/preset.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {

float clamped(float value, float lo, float hi) {
    return std::min(hi, std::max(lo, value));
}

bool nearlyEqual(float a, float b) {
    return std::fabs(a - b) <= 1.0e-9f;
}

float finiteClamped(float value, float lo, float hi, float fallback) {
    return std::isfinite(value) ? clamped(value, lo, hi) : fallback;
}

double finiteClampedD(double value, double lo, double hi, double fallback) {
    return std::isfinite(value) ? std::clamp(value, lo, hi) : fallback;
}

TuningTable sanitizeTuning(TuningTable table) {
    const int value = static_cast<int>(table);
    return (value >= 0 && value < kTuningTableCount) ? table : TuningTable::TwelveTet;
}

// Base-relative multiplicative span for positive values (gains, wet, noise,
// body mixes, curve exponents). Returns base exactly at t = 0.5, base *
// lowScale at t = 0 and base * highScale at t = 1. Multiplying a positive base
// by a common factor preserves ordering between presets at every t.
float scaleAround(float base, float t, float lowScale, float highScale) {
    if (t < 0.5f) {
        const float k = 1.0f - t / 0.5f; // 1 at 0, 0 at 0.5
        return base * (1.0f + (lowScale - 1.0f) * k);
    }
    if (t > 0.5f) {
        const float k = (t - 0.5f) / 0.5f; // 0 at 0.5, 1 at 1
        return base * (1.0f + (highScale - 1.0f) * k);
    }
    return base;
}

// Base-relative additive span. Returns base exactly at t = 0.5.
float offsetAround(float base, float t, float lowDelta, float highDelta) {
    if (t < 0.5f) {
        return base + lowDelta * (1.0f - t / 0.5f);
    }
    if (t > 0.5f) {
        return base + highDelta * ((t - 0.5f) / 0.5f);
    }
    return base;
}

// Base-relative span for normalized [0, 1] timbre controls. One side shrinks
// toward zero and the other expands toward one; both are strictly monotonic in
// the base value, so distinct bases keep their order at every macro position.
// higherIsBrighter selects whether t = 1 moves toward one (hardness) or zero
// (felt, damping).
float unitSpanAround(float base, float t, bool higherIsBrighter) {
    constexpr float kSpan = 0.45f;
    const float darkSide = base * (1.0f - kSpan);
    const float brightSide = base + (1.0f - base) * kSpan;
    const float low = higherIsBrighter ? darkSide : brightSide;
    const float high = higherIsBrighter ? brightSide : darkSide;
    if (t < 0.5f) {
        return base + (low - base) * (1.0f - t / 0.5f);
    }
    if (t > 0.5f) {
        return base + (high - base) * ((t - 0.5f) / 0.5f);
    }
    return base;
}

// Width is the one route with an explicit zero endpoint: 0 at macro 0, base at
// 0.5, and about 1.4x base at 1.0.
float widthSpan(float base, float t) {
    if (t < 0.5f) {
        return base * (t / 0.5f);
    }
    if (t > 0.5f) {
        return base * (1.0f + 0.4f * ((t - 0.5f) / 0.5f));
    }
    return base;
}

float applyVelocityCurveRaw(const VelocityCurve& curve, float rawVelocity) {
    const float raw = std::isfinite(rawVelocity) ? clamped(rawVelocity, 0.0f, 1.0f) : 0.0f;
    const float exponent = normalizeVelocityCurve(curve).exponent;
    if (raw <= 0.0f) {
        return 0.0f;
    }
    if (raw >= 1.0f) {
        return 1.0f;
    }
    if (exponent == 1.0f) {
        return raw;
    }
    return std::pow(raw, exponent);
}

} // namespace

VelocityCurve normalizeVelocityCurve(const VelocityCurve& curve) {
    VelocityCurve out;
    out.exponent = finiteClamped(curve.exponent, kMinVelocityExponent, kMaxVelocityExponent, 1.0f);
    return out;
}

float applyVelocityCurve(const VelocityCurve& curve, float rawVelocity) {
    return applyVelocityCurveRaw(curve, rawVelocity);
}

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
    case 2:
        return "Bright Meantone";
    case 3:
        return "Solo Felt";
    case 4:
        return "Solo Mallet";
    case 5:
        return "Solo Drum";
    case 6:
        return "Solo Pluck";
    case 7:
        return "Black Tide";
    case 8:
        return "Suspended Floor";
    case 9:
        return "Ascent Engine";
    case 10:
        return "Passing Front";
    default:
        return "Monolith Fall";
    }
}

PresetInfo presetInfo(int presetIndex) {
    PresetInfo info;
    switch (std::clamp(presetIndex, 0, kPresetCount - 1)) {
    case 0:
        info.id = 0;
        info.name = "Felt Hall";
        info.role = "Piano-led warm felt piano";
        info.description =
            "Piano-led warm felt piano in a procedural medium-large hall; 12-TET at A4 = 440 Hz; "
            "soft supporting mallet, drum, and pluck colours.";
        info.space = "Hall";
        info.spaceSubtitle = "Hall";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "All keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 1:
        info.id = 1;
        info.name = "Intimate Felt";
        info.role = "Close, shorter-decay felt piano";
        info.description =
            "Close, soft, shorter-decay felt piano in a tight room, with damped supporting lanes; "
            "12-TET at A4 = 440 Hz.";
        info.space = "Room";
        info.spaceSubtitle = "Room";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "All keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 2:
        info.id = 2;
        info.name = "Bright Meantone";
        info.role = "Bright felt piano with meantone tuning";
        info.description =
            "Bright felt piano in a plate space with quarter-comma meantone tuning; pure major "
            "thirds near the central keys, with supporting lanes brighter than Hall.";
        info.space = "Plate";
        info.spaceSubtitle = "Bright Plate - Quarter-comma meantone, A4 = 440 Hz";
        info.tuningCaveat =
            "Quarter-comma meantone at A4 = 440 Hz. Major thirds are pure near the central keys; "
            "the G#-Eb wolf fifth (737.64 cents) makes Ab/Db-type keys unsuitable.";
        info.keyGuidance = "Use central keys; avoid Ab/Db-type keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 3:
        info.id = 3;
        info.name = "Solo Felt";
        info.role = "Solo felt piano";
        info.description =
            "Solo felt piano in a procedural medium-large hall; 12-TET at A4 = 440 Hz; only the "
            "piano lane sounds.";
        info.space = "Hall";
        info.spaceSubtitle = "Hall";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "All keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 4:
        info.id = 4;
        info.name = "Solo Mallet";
        info.role = "Solo struck mallet";
        info.description =
            "Solo struck mallet in a tight room; 12-TET at A4 = 440 Hz; only the mallet lane sounds.";
        info.space = "Room";
        info.spaceSubtitle = "Room";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "All keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 5:
        info.id = 5;
        info.name = "Solo Drum";
        info.role = "Solo membrane drum";
        info.description =
            "Solo membrane drum in a tight room; 12-TET at A4 = 440 Hz; only the membrane lane sounds.";
        info.space = "Room";
        info.spaceSubtitle = "Room";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "All keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 6:
        info.id = 6;
        info.name = "Solo Pluck";
        info.role = "Solo plucked string";
        info.description =
            "Solo plucked string in a tight room; 12-TET at A4 = 440 Hz; only the pluck lane sounds.";
        info.space = "Room";
        info.spaceSubtitle = "Room";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "All keys.";
        info.family = "Acoustic-adjacent";
        info.articulation = "Sustained, Struck, Pluck";
        break;
    case 7:
        info.id = 7;
        info.name = "Black Tide";
        info.role = "Evolving dark drone bed";
        info.description =
            "Low evolving drone with slowly detuned band-limited saws, a mono sub, a centred "
            "fundamental, octave/fifth colour and slow filtered air; procedural Hall, master chain on.";
        info.space = "Hall";
        info.spaceSubtitle = "Hall - dark drone bed";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "Low register (about C1-C3); tracks pitch.";
        info.family = "Hybrid/Noise";
        info.articulation = "Sustained";
        break;
    case 8:
        info.id = 8;
        info.name = "Suspended Floor";
        info.role = "Suspenseful tension bed with pulse";
        info.description =
            "Tension bed: low drone, minor-second and tritone partial clusters, an air band and a "
            "tempo-synced metallic pulse (2 Hz default); procedural Hall, master chain on.";
        info.space = "Hall";
        info.spaceSubtitle = "Hall - tension bed and pulse";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "Low and low-mid keys; each held note layers a cluster.";
        info.family = "Hybrid/Noise";
        info.articulation = "Sustained, Sequenced";
        break;
    case 9:
        info.id = 9;
        info.name = "Ascent Engine";
        info.role = "Tonal/noise riser";
        info.description =
            "Riser: detuned saw cluster rising one octave into an opening filter, band-pass noise "
            "sweeping from 160 Hz toward 9.5 kHz, widening image and a small sub lift; hold to rise.";
        info.space = "Hall";
        info.spaceSubtitle = "Hall - riser";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "Hold a low-mid note; an 8 s hold completes the rise, release drops the tail.";
        info.family = "Hybrid/Noise";
        info.articulation = "Swell, Transition";
        break;
    case 10:
        info.id = 10;
        info.name = "Passing Front";
        info.role = "Stereo transition whoosh";
        info.description =
            "Stereo whoosh: three parallel band-pass noise paths sweep up and back with a pan travel "
            "from left to right, plus a quiet gliding tonal layer; each note triggers one pass.";
        info.space = "Plate";
        info.spaceSubtitle = "Plate - transition whoosh";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "Any key; lower notes put the sweep centre lower. Each note is a 2.8 s pass.";
        info.family = "Hybrid/Noise";
        info.articulation = "One-shot, Transition";
        break;
    default:
        info.id = 11;
        info.name = "Monolith Fall";
        info.role = "Layered trailer impact with sub drop";
        info.description =
            "Trailer impact: aligned mono sub drop, low-mid growl, eight-mode inharmonic metal cluster, "
            "filtered noise transient and air tail; each low note is a complete 5 s hit.";
        info.space = "Hall";
        info.spaceSubtitle = "Hall - layered impact";
        info.tuningCaveat = "12-TET at A4 = 440 Hz.";
        info.keyGuidance = "Low register (about C1-C2); each note triggers a complete hit and rings out.";
        info.family = "Hybrid/Noise";
        info.articulation = "One-shot, Impact";
        break;
    }
    return info;
}

EnginePreset makePreset(int presetIndex) {
    const int index = std::clamp(presetIndex, 0, kPresetCount - 1);
    EnginePreset preset;
    preset.macros.fill(0.5f);
    preset.reverbEnabled = true;
    preset.motionDepth = 0.0f;
    // Small deterministic voicing variation per note for every factory preset.
    preset.noteVariation = 0.30f;
    // Neutral lane defaults; each preset sets its own trims below.
    for (LaneOptions& lane : preset.lanes) {
        lane = LaneOptions{};
    }

    if (index >= kCinematicPresetStart) {
        // Cinematic presets 7..11. They share one master-chain setting so
        // switching between them does not reconfigure or reset the shared
        // output stage. The cinematic voice is routed through lane 0 only.
        preset = makePreset(0);
        preset.id = index;
        preset.reverbEnabled = true;
        preset.tuning = TuningTable::TwelveTet;
        preset.velocityCurve.exponent = 1.0f;
        preset.noteVariation = 0.30f;
        preset.lanes = {{{true, 1.00f, 1.0f}, {false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}}};

        MasterChainConfig master;
        master.enabled = true;
        master.highPassHz = 24.0f;
        master.lowShelfHz = 110.0f;
        master.lowShelfGainDb = 1.5f;
        master.midHz = 330.0f;
        master.midQ = 0.9f;
        master.midGainDb = -1.5f;
        master.highShelfHz = 9000.0f;
        master.highShelfGainDb = 0.5f;
        master.compressorEnabled = true;
        master.compressorThresholdDb = -14.0f;
        master.compressorRatio = 2.0f;
        master.compressorAttackMs = 30.0f;
        master.compressorReleaseMs = 200.0f;
        master.compressorKneeDb = 6.0f;
        master.compressorMakeupDb = 2.0f;
        master.monoBassEnabled = true;
        master.monoBassHz = 160.0f;
        master.limiterEnabled = true;
        master.limiterCeilingDb = -1.0f;
        master.limiterLookaheadMs = 2.5f;
        master.limiterReleaseMs = 90.0f;
        master.outputTrimDb = 0.0f;
        preset.master = master;

        CinematicParams& c = preset.cinematic;
        c.enabled = true;
        c.attackSeconds = 1.0f;
        c.releaseSeconds = 1.4f;
        c.durationSeconds = 6.0f;
        c.rateHz = 1.0f;
        c.clusterSemitones = 0.0f;
        c.detuneCents = 10.0f;
        c.pitchStartSemitones = 0.0f;
        c.pitchEndSemitones = 12.0f;
        c.sweepStartHz = 180.0f;
        c.sweepEndHz = 8000.0f;
        c.formantHz = 850.0f;
        c.panTravel = 0.0f;

        switch (index) {
        case 7: // Black Tide: evolving dark drone bed.
            preset.reverb = makeHallConfig();
            preset.reverbWet = 0.28f;
            preset.outputGain = 0.38f;
            preset.width = 0.95f;
            c.mode = CinematicMode::Drone;
            c.outputLevel = 0.55f;
            c.brightness = 0.62f;
            c.motion = 0.55f;
            c.noiseMix = 0.34f;
            c.subMix = 0.28f;
            c.metallicMix = 0.0f;
            c.drive = 0.24f;
            c.width = 0.90f;
            c.attackSeconds = 1.6f;
            c.releaseSeconds = 2.4f;
            c.durationSeconds = 6.0f;
            c.rateHz = 0.8f;
            c.clusterSemitones = 0.0f;
            c.detuneCents = 11.0f;
            c.sweepStartHz = 140.0f;
            c.sweepEndHz = 1800.0f;
            break;
        case 8: // Suspended Floor: tension bed with tempo-synced pulse.
            preset.reverb = makeHallConfig();
            preset.reverbWet = 0.24f;
            preset.outputGain = 0.443f;
            preset.width = 0.95f;
            c.mode = CinematicMode::Tension;
            c.outputLevel = 0.52f;
            c.brightness = 0.72f;
            c.motion = 0.48f;
            c.noiseMix = 0.45f;
            c.subMix = 0.16f;
            c.metallicMix = 0.72f;
            c.drive = 0.18f;
            c.width = 0.90f;
            c.attackSeconds = 0.8f;
            c.releaseSeconds = 1.1f;
            c.durationSeconds = 5.0f;
            c.rateHz = 2.0f;
            c.clusterSemitones = 1.0f;
            c.detuneCents = 9.0f;
            c.sweepStartHz = 520.0f;
            c.sweepEndHz = 3600.0f;
            c.formantHz = 1100.0f;
            break;
        case 9: // Ascent Engine: tonal/noise riser.
            preset.reverb = makeHallConfig();
            preset.reverbWet = 0.22f;
            preset.outputGain = 0.40f;
            preset.width = 0.90f;
            preset.velocityCurve.exponent = 0.90f;
            c.mode = CinematicMode::Riser;
            c.outputLevel = 0.50f;
            c.brightness = 0.60f;
            c.motion = 0.45f;
            c.noiseMix = 0.55f;
            c.subMix = 0.18f;
            c.metallicMix = 0.0f;
            c.drive = 0.20f;
            c.width = 0.85f;
            c.attackSeconds = 0.20f;
            c.releaseSeconds = 0.90f;
            c.durationSeconds = 8.0f;
            c.rateHz = 2.0f;
            c.clusterSemitones = 0.0f;
            c.detuneCents = 18.0f;
            c.pitchStartSemitones = 0.0f;
            c.pitchEndSemitones = 12.0f;
            c.sweepStartHz = 160.0f;
            c.sweepEndHz = 9500.0f;
            break;
        case 10: // Passing Front: pan-travelling transition whoosh.
            preset.reverb = makePlateConfig();
            preset.reverbWet = 0.18f;
            preset.outputGain = 0.58f;
            preset.width = 1.00f;
            c.mode = CinematicMode::Whoosh;
            c.outputLevel = 0.35f;
            c.brightness = 0.50f;
            c.motion = 0.35f;
            c.noiseMix = 0.82f;
            c.subMix = 0.05f;
            c.metallicMix = 0.0f;
            c.drive = 0.10f;
            c.width = 1.00f;
            c.attackSeconds = 0.05f;
            c.releaseSeconds = 0.25f;
            c.durationSeconds = 2.8f;
            c.rateHz = 1.0f;
            c.clusterSemitones = 0.0f;
            c.detuneCents = 0.0f;
            c.pitchStartSemitones = 0.0f;
            c.pitchEndSemitones = 0.0f;
            c.sweepStartHz = 180.0f;
            c.sweepEndHz = 5600.0f;
            c.formantHz = 1000.0f;
            c.panTravel = 1.0f;
            break;
        default: // 11: Monolith Fall: layered trailer impact.
            preset.reverb = makeHallConfig();
            preset.reverbWet = 0.22f;
            preset.outputGain = 0.64f;
            preset.width = 0.90f;
            preset.velocityCurve.exponent = 0.90f;
            c.mode = CinematicMode::Impact;
            c.outputLevel = 0.55f;
            c.brightness = 0.68f;
            c.motion = 0.25f;
            c.noiseMix = 0.68f;
            c.subMix = 0.72f;
            c.metallicMix = 0.80f;
            c.drive = 0.50f;
            c.width = 0.85f;
            c.attackSeconds = 0.002f;
            c.releaseSeconds = 0.05f;
            c.durationSeconds = 5.0f;
            c.rateHz = 1.0f;
            c.clusterSemitones = 0.0f;
            c.detuneCents = 6.0f;
            c.pitchStartSemitones = 11.0f;
            c.pitchEndSemitones = -5.0f;
            c.sweepStartHz = 100.0f;
            c.sweepEndHz = 6000.0f;
            c.formantHz = 900.0f;
            c.panTravel = 0.0f;
            break;
        }
        return preset;
    }

    if (index == 0) {
        // "Felt Hall": piano-led warm felt piano in a medium-large hall.
        preset.id = 0;
        preset.tuning = TuningTable::TwelveTet;
        preset.reverb = makeHallConfig();
        preset.reverbWet = 0.25f;
        preset.outputGain = 1.00f;
        preset.width = 1.00f;
        preset.velocityCurve.exponent = 1.05f;
        preset.lanes = {{{true, 1.00f, 1.0f}, {true, 0.50f, 1.0f}, {true, 0.60f, 1.0f}, {true, 0.36f, 1.0f}}};

        preset.piano.modes = 32;
        preset.piano.felt = 0.78f;
        preset.piano.hammerNoise = true;
        preset.piano.hammerNoiseLevel = 0.34f;
        preset.piano.outputLevel = 0.55f;
        preset.piano.decayScale = 1.00f;
        preset.piano.bodyMix = 0.20f;
        preset.piano.unisonLevelScale = 1.20f;
        preset.piano.unisonDetuneScale = 1.00f;
        preset.piano.twinPhaseRandom = 0.40f;
        preset.piano.attackScale = 1.10f;
        preset.piano.releaseSeconds = 0.050f;
        preset.piano.damperNoiseScale = 1.25f;
        preset.piano.stereoSpread = 1.08f;
        preset.piano.octaveStretchCents = 0.0f;
        preset.piano.bodyScale = 1.15f;
        preset.piano.sympatheticLevel = 1.10f;

        preset.mallet.hardness = 0.40f;
        preset.mallet.decaySeconds = 1.30f;
        preset.mallet.outputLevel = 0.47f;
        // Strike near 0.30 strengthens the fundamental against the 1.0032
        // doublet beat, which linearises the early T60 fit; the wider spread
        // keeps the dry mallet image under the stereo correlation gate.
        preset.mallet.strikePosition = 0.30f;
        preset.mallet.contactSecondsScale = 1.10f;
        preset.mallet.clickLevelScale = 0.55f;
        preset.mallet.bodyMix = 0.14f;
        preset.mallet.bodyScale = 0.92f;
        preset.mallet.releaseSeconds = 0.10f;
        preset.mallet.stereoSpread = 0.20f;

        preset.membrane.decaySeconds = 1.05f;
        preset.membrane.damping = 0.68f;
        preset.membrane.pitchDrop = 0.022f;
        preset.membrane.noiseLevel = 0.30f;
        preset.membrane.outputLevel = 0.60f;
        preset.membrane.strikePosition = 0.35f;
        preset.membrane.contactSeconds = 0.0020f;
        preset.membrane.cavityLevelScale = 0.85f;
        preset.membrane.thumpLevelScale = 0.90f;
        preset.membrane.bodyMix = 0.14f;
        preset.membrane.bodyScale = 0.92f;
        preset.membrane.releaseSeconds = 0.060f;
        preset.membrane.stereoSpread = 0.12f;

        preset.pluck.damping = 0.68f;
        preset.pluck.pluckPosition = 0.24f;
        preset.pluck.decayScale = 1.05f;
        preset.pluck.outputLevel = 0.55f;
        preset.pluck.pickNoiseMix = 0.35f;
        preset.pluck.pickToneScale = 0.65f;
        preset.pluck.pickWidth = 0.015f;
        preset.pluck.bodyMix = 0.21f;
        preset.pluck.bodyScale = 0.95f;
        preset.pluck.stereoSpread = 0.15f;
        preset.pluck.releaseSeconds = 0.045f;
        return preset;
    }

    if (index == 1) {
        // "Intimate Felt": close, soft, shorter-decay felt piano in a tight room.
        preset.id = 1;
        preset.tuning = TuningTable::TwelveTet;
        preset.reverb = makeRoomConfig();
        preset.reverbWet = 0.105f;
        preset.outputGain = 0.92f;
        preset.width = 0.88f;
        preset.velocityCurve.exponent = 1.12f;
        preset.lanes = {{{true, 1.00f, 1.0f}, {true, 0.56f, 1.0f}, {true, 0.67f, 1.0f}, {true, 0.60f, 1.0f}}};

        preset.piano.modes = 24;
        preset.piano.felt = 0.92f;
        preset.piano.hammerNoise = true;
        preset.piano.hammerNoiseLevel = 0.22f;
        preset.piano.outputLevel = 0.57f;
        preset.piano.decayScale = 0.85f;
        preset.piano.bodyMix = 0.22f;
        preset.piano.unisonLevelScale = 0.90f;
        preset.piano.unisonDetuneScale = 0.80f;
        preset.piano.twinPhaseRandom = 0.30f;
        preset.piano.attackScale = 1.12f;
        preset.piano.releaseSeconds = 0.028f;
        preset.piano.damperNoiseScale = 1.00f;
        preset.piano.stereoSpread = 0.78f;
        preset.piano.octaveStretchCents = 0.0f;
        preset.piano.bodyScale = 1.10f;
        preset.piano.sympatheticLevel = 0.85f;

        preset.mallet.hardness = 0.24f;
        preset.mallet.decaySeconds = 0.65f;
        preset.mallet.outputLevel = 0.50f;
        preset.mallet.strikePosition = 0.20f;
        preset.mallet.contactSecondsScale = 1.15f;
        preset.mallet.clickLevelScale = 0.50f;
        preset.mallet.bodyMix = 0.12f;
        preset.mallet.bodyScale = 0.90f;
        preset.mallet.releaseSeconds = 0.09f;
        preset.mallet.stereoSpread = 0.40f;

        preset.membrane.decaySeconds = 0.55f;
        preset.membrane.damping = 0.82f;
        preset.membrane.pitchDrop = 0.018f;
        preset.membrane.noiseLevel = 0.22f;
        preset.membrane.outputLevel = 0.55f;
        preset.membrane.strikePosition = 0.30f;
        preset.membrane.contactSeconds = 0.0010f;
        preset.membrane.cavityLevelScale = 0.55f;
        preset.membrane.thumpLevelScale = 0.65f;
        preset.membrane.bodyMix = 0.09f;
        preset.membrane.bodyScale = 0.90f;
        preset.membrane.releaseSeconds = 0.025f;
        preset.membrane.stereoSpread = 0.30f;

        preset.pluck.damping = 0.84f;
        preset.pluck.pluckPosition = 0.28f;
        preset.pluck.decayScale = 0.60f;
        preset.pluck.outputLevel = 0.50f;
        preset.pluck.pickNoiseMix = 0.40f;
        preset.pluck.pickToneScale = 0.40f;
        preset.pluck.pickWidth = 0.10f;
        preset.pluck.bodyMix = 0.21f;
        preset.pluck.bodyScale = 0.86f;
        preset.pluck.stereoSpread = 0.30f;
        preset.pluck.releaseSeconds = 0.020f;
        return preset;
    }

    if (index == 2) {
    // "Bright Meantone": bright plate space and quarter-comma meantone tuning.
    preset.id = 2;
    preset.tuning = TuningTable::QuarterCommaMeantone;
    preset.reverb = makePlateConfig();
    preset.reverbWet = 0.24f;
    preset.outputGain = 1.00f;
    preset.width = 1.05f;
    preset.velocityCurve.exponent = 0.85f;
    preset.lanes = {{{true, 1.00f, 1.0f}, {true, 0.80f, 1.0f}, {true, 0.65f, 1.0f}, {true, 0.80f, 1.0f}}};

    preset.piano.modes = 32;
    preset.piano.felt = 0.22f;
    preset.piano.hammerNoise = true;
    preset.piano.hammerNoiseLevel = 0.44f;
    preset.piano.outputLevel = 0.62f;
    preset.piano.decayScale = 0.86f;
    preset.piano.bodyMix = 0.13f;
    preset.piano.unisonLevelScale = 1.00f;
    preset.piano.unisonDetuneScale = 0.82f;
    preset.piano.twinPhaseRandom = 0.38f;
    preset.piano.attackScale = 0.78f;
    preset.piano.releaseSeconds = 0.030f;
    preset.piano.damperNoiseScale = 0.90f;
    preset.piano.stereoSpread = 1.10f;
    preset.piano.octaveStretchCents = 0.0f;
    preset.piano.bodyScale = 0.95f;
    preset.piano.sympatheticLevel = 1.00f;

    preset.mallet.hardness = 0.90f;
    preset.mallet.decaySeconds = 0.95f;
    preset.mallet.outputLevel = 0.48f;
    preset.mallet.strikePosition = 0.16f;
    preset.mallet.contactSecondsScale = 0.80f;
    preset.mallet.clickLevelScale = 1.25f;
    preset.mallet.bodyMix = 0.05f;
    preset.mallet.bodyScale = 1.30f;
    preset.mallet.releaseSeconds = 0.02f;
    preset.mallet.stereoSpread = 0.35f;

    preset.membrane.decaySeconds = 0.72f;
    preset.membrane.damping = 0.72f;
    preset.membrane.pitchDrop = 0.045f;
    preset.membrane.noiseLevel = 0.58f;
    preset.membrane.outputLevel = 0.44f;
    preset.membrane.strikePosition = 0.68f;
    preset.membrane.contactSeconds = 0.0008f;
    preset.membrane.cavityLevelScale = 0.50f;
    preset.membrane.thumpLevelScale = 0.60f;
    preset.membrane.bodyMix = 0.08f;
    preset.membrane.bodyScale = 1.30f;
    preset.membrane.releaseSeconds = 0.025f;
    preset.membrane.stereoSpread = 0.35f;

    preset.pluck.damping = 0.20f;
    preset.pluck.pluckPosition = 0.12f;
    preset.pluck.decayScale = 0.80f;
    preset.pluck.outputLevel = 0.48f;
    preset.pluck.pickNoiseMix = 0.30f;
    preset.pluck.pickToneScale = 1.30f;
    preset.pluck.pickWidth = 0.02f;
    preset.pluck.bodyMix = 0.12f;
    preset.pluck.bodyScale = 1.30f;
    preset.pluck.stereoSpread = 0.30f;
    preset.pluck.releaseSeconds = 0.020f;
    return preset;
    }

    if (index == 3) {
        // "Solo Felt": piano lane only. Start from Felt Hall voicing so every
        // lane keeps valid non-zero parameters, then mute the support lanes.
        preset = makePreset(0);
        preset.id = 3;
        preset.lanes = {{{true, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}}};
        preset.piano.outputLevel = 0.68f;
        return preset;
    }

    if (index == 4) {
        // "Solo Mallet": mallet lane only.
        preset = makePreset(0);
        preset.id = 4;
        preset.reverb = makeRoomConfig();
        preset.reverbWet = 0.14f;
        preset.outputGain = 1.00f;
        preset.width = 0.95f;
        preset.velocityCurve.exponent = 1.00f;
        preset.lanes = {{{false, 1.0f, 1.0f}, {true, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}}};

        preset.mallet.hardness = 0.45f;
        preset.mallet.decaySeconds = 1.15f;
        preset.mallet.outputLevel = 0.70f;
        preset.mallet.strikePosition = 0.21f;
        preset.mallet.contactSecondsScale = 1.00f;
        preset.mallet.clickLevelScale = 0.60f;
        preset.mallet.bodyMix = 0.14f;
        preset.mallet.bodyScale = 1.00f;
        preset.mallet.releaseSeconds = 0.090f;
        preset.mallet.stereoSpread = 0.25f;
        return preset;
    }

    if (index == 5) {
        // "Solo Drum": membrane lane only.
        preset = makePreset(0);
        preset.id = 5;
        preset.reverb = makeRoomConfig();
        preset.reverbWet = 0.12f;
        preset.outputGain = 1.00f;
        preset.width = 0.95f;
        preset.velocityCurve.exponent = 1.00f;
        preset.lanes = {{{false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {true, 1.0f, 1.0f}, {false, 1.0f, 1.0f}}};

        preset.membrane.decaySeconds = 1.00f;
        preset.membrane.damping = 0.68f;
        preset.membrane.pitchDrop = 0.022f;
        preset.membrane.noiseLevel = 0.32f;
        preset.membrane.outputLevel = 0.72f;
        preset.membrane.strikePosition = 0.35f;
        preset.membrane.contactSeconds = 0.0015f;
        preset.membrane.cavityLevelScale = 0.85f;
        preset.membrane.thumpLevelScale = 0.90f;
        preset.membrane.bodyMix = 0.14f;
        preset.membrane.bodyScale = 1.00f;
        preset.membrane.releaseSeconds = 0.050f;
        preset.membrane.stereoSpread = 0.20f;
        return preset;
    }

    // "Solo Pluck": pluck lane only.
    preset = makePreset(0);
    preset.id = 6;
    preset.reverb = makeRoomConfig();
    preset.reverbWet = 0.16f;
    preset.outputGain = 1.00f;
    preset.width = 1.00f;
    preset.velocityCurve.exponent = 1.00f;
    preset.lanes = {{{false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {false, 1.0f, 1.0f}, {true, 1.0f, 1.0f}}};

    preset.pluck.damping = 0.68f;
    preset.pluck.pluckPosition = 0.24f;
    preset.pluck.decayScale = 1.05f;
    preset.pluck.outputLevel = 0.70f;
    preset.pluck.pickNoiseMix = 0.35f;
    preset.pluck.pickToneScale = 0.65f;
    preset.pluck.pickWidth = 0.015;
    preset.pluck.bodyMix = 0.21f;
    preset.pluck.bodyScale = 0.95f;
    preset.pluck.stereoSpread = 0.20f;
    preset.pluck.releaseSeconds = 0.040f;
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

    // One explicit route table. Every helper is base-relative and returns the
    // base value bit-exactly at macro 0.5. Routes that move ordered preset
    // identity fields use order-preserving spans (positive multiplicative or
    // monotone normalized spans).

    // Dynamics: velocity-curve exponent; raw velocity 1.0 stays 1.0.
    const float dynamics = m[static_cast<size_t>(MacroId::Dynamics)];
    out.velocityCurve.exponent =
        clamped(scaleAround(base.velocityCurve.exponent, dynamics, 0.60f, 1.50f), kMinVelocityExponent,
                kMaxVelocityExponent);

    // Timbre: brightness/hardness/damping and contact hardness in every lane.
    const float timbre = m[static_cast<size_t>(MacroId::Timbre)];
    out.piano.felt = clamped(unitSpanAround(base.piano.felt, timbre, false), 0.0f, 1.0f);
    out.mallet.hardness = clamped(unitSpanAround(base.mallet.hardness, timbre, true), 0.0f, 1.0f);
    out.mallet.contactSecondsScale =
        clamped(scaleAround(base.mallet.contactSecondsScale, timbre, 1.35f, 0.65f), 0.25f, 4.0f);
    out.membrane.damping = clamped(unitSpanAround(base.membrane.damping, timbre, false), 0.0f, 1.0f);
    out.membrane.contactSeconds =
        clamped(scaleAround(base.membrane.contactSeconds, timbre, 1.35f, 0.65f), 0.0f, 0.05f);
    out.pluck.damping = clamped(unitSpanAround(base.pluck.damping, timbre, false), 0.0f, 1.0f);
    out.cinematic.brightness = clamped(offsetAround(base.cinematic.brightness, timbre, -0.22f, 0.25f), 0.0f, 1.0f);
    out.cinematic.metallicMix =
        clamped(scaleAround(base.cinematic.metallicMix, timbre, 0.60f, 1.50f), 0.0f, 1.5f);
    out.cinematic.formantHz =
        clamped(scaleAround(base.cinematic.formantHz, timbre, 0.80f, 1.30f), 150.0f, 4000.0f);

    // Air: noise/pick levels multiply around the base by 0.25x to 2x. The
    // physical pluck position is not moved.
    const float air = m[static_cast<size_t>(MacroId::Air)];
    out.piano.hammerNoiseLevel =
        clamped(scaleAround(base.piano.hammerNoiseLevel, air, 0.25f, 2.0f), 0.0f, 2.0f);
    out.piano.damperNoiseScale = clamped(scaleAround(base.piano.damperNoiseScale, air, 0.25f, 2.0f), 0.0f, 4.0f);
    out.mallet.clickLevelScale = clamped(scaleAround(base.mallet.clickLevelScale, air, 0.25f, 2.0f), 0.0f, 4.0f);
    out.membrane.noiseLevel = clamped(scaleAround(base.membrane.noiseLevel, air, 0.25f, 2.0f), 0.0f, 2.0f);
    out.pluck.pickNoiseMix = clamped(scaleAround(base.pluck.pickNoiseMix, air, 0.25f, 2.0f), 0.0f, 1.0f);
    out.pluck.pickToneScale = clamped(scaleAround(base.pluck.pickToneScale, air, 0.25f, 2.0f), 0.05f, 4.0f);
    out.cinematic.noiseMix = clamped(scaleAround(base.cinematic.noiseMix, air, 0.25f, 2.0f), 0.0f, 1.5f);

    // Motion: global tremolo depth around the base value (base 0 in presets).
    const float motion = m[static_cast<size_t>(MacroId::Motion)];
    out.motionDepth = clamped(offsetAround(base.motionDepth, motion, -0.10f, 0.25f), 0.0f, 1.0f);
    out.cinematic.motion = clamped(offsetAround(base.cinematic.motion, motion, -0.10f, 0.25f), 0.0f, 1.0f);

    // Space: wet send around the base value. The reverb config (RT60, delays)
    // is never moved, so macro moves trigger no config swaps.
    const float space = m[static_cast<size_t>(MacroId::Space)];
    out.reverbWet = clamped(scaleAround(base.reverbWet, space, 0.10f, 2.0f), 0.0f, 2.0f);

    // Width: 0 at macro 0, base at 0.5, 1.4x base at 1.0.
    const float width = m[static_cast<size_t>(MacroId::Width)];
    out.width = clamped(widthSpan(base.width, width), 0.0f, 2.0f);

    // Weight: master gain plus body/cavity weight in every lane (not only
    // membrane level).
    const float weight = m[static_cast<size_t>(MacroId::Weight)];
    out.outputGain = clamped(scaleAround(base.outputGain, weight, 0.80f, 1.15f), 0.0f, 4.0f);
    out.piano.bodyMix = clamped(scaleAround(base.piano.bodyMix, weight, 0.75f, 1.25f), 0.0f, 1.0f);
    out.mallet.bodyMix = clamped(scaleAround(base.mallet.bodyMix, weight, 0.75f, 1.25f), 0.0f, 1.0f);
    out.mallet.bodyScale = clamped(scaleAround(base.mallet.bodyScale, weight, 0.85f, 1.15f), 0.25f, 4.0f);
    out.membrane.outputLevel = clamped(scaleAround(base.membrane.outputLevel, weight, 0.85f, 1.15f), 0.0f, 2.0f);
    out.membrane.bodyMix = clamped(scaleAround(base.membrane.bodyMix, weight, 0.75f, 1.25f), 0.0f, 1.0f);
    out.membrane.bodyScale = clamped(scaleAround(base.membrane.bodyScale, weight, 0.85f, 1.15f), 0.25f, 4.0f);
    out.membrane.cavityLevelScale =
        clamped(scaleAround(base.membrane.cavityLevelScale, weight, 0.80f, 1.20f), 0.0f, 4.0f);
    out.membrane.thumpLevelScale =
        clamped(scaleAround(base.membrane.thumpLevelScale, weight, 0.80f, 1.20f), 0.0f, 4.0f);
    out.pluck.bodyMix = clamped(scaleAround(base.pluck.bodyMix, weight, 0.75f, 1.25f), 0.0f, 1.0f);
    out.pluck.bodyScale = clamped(scaleAround(base.pluck.bodyScale, weight, 0.85f, 1.15f), 0.25f, 4.0f);
    out.cinematic.outputLevel =
        clamped(scaleAround(base.cinematic.outputLevel, weight, 0.85f, 1.15f), 0.0f, 2.0f);
    out.cinematic.subMix = clamped(scaleAround(base.cinematic.subMix, weight, 0.75f, 1.25f), 0.0f, 1.5f);
    out.cinematic.drive = clamped(scaleAround(base.cinematic.drive, weight, 0.75f, 1.25f), 0.0f, 1.0f);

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
    out.velocityCurve = normalizeVelocityCurve(preset.velocityCurve);
    out.motionDepth = finiteClamped(preset.motionDepth, 0.0f, 1.0f, presetDefaults.motionDepth);
    out.noteVariation = finiteClamped(preset.noteVariation, 0.0f, 1.0f, 0.0f);
    for (int i = 0; i < kMacroCount; ++i) {
        const auto index = static_cast<size_t>(i);
        out.macros[index] = finiteClamped(preset.macros[index], 0.0f, 1.0f, 0.5f);
    }
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        LaneOptions defaults{};
        out.lanes[index].enabled = preset.lanes[index].enabled;
        out.lanes[index].trimGain =
            finiteClamped(preset.lanes[index].trimGain, 0.0f, 2.0f, defaults.trimGain);
        out.lanes[index].reverbSend =
            finiteClamped(preset.lanes[index].reverbSend, 0.0f, 2.0f, defaults.reverbSend);
    }

    out.piano.modes = std::clamp(preset.piano.modes, 1, kMaxModalModes);
    out.piano.felt = finiteClamped(preset.piano.felt, 0.0f, 1.0f, pianoDefaults.felt);
    out.piano.hammerNoise = preset.piano.hammerNoise;
    out.piano.hammerNoiseLevel =
        finiteClamped(preset.piano.hammerNoiseLevel, 0.0f, 2.0f, pianoDefaults.hammerNoiseLevel);
    out.piano.outputLevel = finiteClamped(preset.piano.outputLevel, 0.0f, 2.0f, pianoDefaults.outputLevel);
    out.piano.decayScale = finiteClamped(preset.piano.decayScale, 0.25f, 4.0f, pianoDefaults.decayScale);
    out.piano.bodyMix = finiteClamped(preset.piano.bodyMix, 0.0f, 1.0f, pianoDefaults.bodyMix);
    out.piano.unisonLevelScale =
        finiteClamped(preset.piano.unisonLevelScale, 0.0f, 4.0f, pianoDefaults.unisonLevelScale);
    out.piano.unisonDetuneScale =
        finiteClamped(preset.piano.unisonDetuneScale, 0.0f, 4.0f, pianoDefaults.unisonDetuneScale);
    out.piano.twinPhaseRandom =
        finiteClamped(preset.piano.twinPhaseRandom, 0.0f, 1.0f, pianoDefaults.twinPhaseRandom);
    out.piano.attackScale = finiteClamped(preset.piano.attackScale, 0.25f, 4.0f, pianoDefaults.attackScale);
    out.piano.releaseSeconds =
        finiteClampedD(preset.piano.releaseSeconds, 0.005, 2.0, pianoDefaults.releaseSeconds);
    out.piano.damperNoiseScale =
        finiteClamped(preset.piano.damperNoiseScale, 0.0f, 4.0f, pianoDefaults.damperNoiseScale);
    out.piano.stereoSpread = finiteClamped(preset.piano.stereoSpread, 0.0f, 4.0f, pianoDefaults.stereoSpread);
    out.piano.octaveStretchCents =
        finiteClamped(preset.piano.octaveStretchCents, -50.0f, 50.0f, pianoDefaults.octaveStretchCents);
    out.piano.bodyScale = finiteClamped(preset.piano.bodyScale, 0.5f, 1.5f, pianoDefaults.bodyScale);
    out.piano.sympatheticLevel =
        finiteClamped(preset.piano.sympatheticLevel, 0.0f, 2.0f, pianoDefaults.sympatheticLevel);

    out.mallet.hardness = finiteClamped(preset.mallet.hardness, 0.0f, 1.0f, malletDefaults.hardness);
    out.mallet.decaySeconds = finiteClamped(preset.mallet.decaySeconds, 0.05f, 20.0f, malletDefaults.decaySeconds);
    out.mallet.outputLevel = finiteClamped(preset.mallet.outputLevel, 0.0f, 2.0f, malletDefaults.outputLevel);
    out.mallet.strikePosition =
        finiteClampedD(preset.mallet.strikePosition, 0.02, 0.5, malletDefaults.strikePosition);
    out.mallet.contactSecondsScale =
        finiteClamped(preset.mallet.contactSecondsScale, 0.25f, 4.0f, malletDefaults.contactSecondsScale);
    out.mallet.clickLevelScale =
        finiteClamped(preset.mallet.clickLevelScale, 0.0f, 4.0f, malletDefaults.clickLevelScale);
    out.mallet.bodyMix = finiteClamped(preset.mallet.bodyMix, 0.0f, 1.0f, malletDefaults.bodyMix);
    out.mallet.bodyScale = finiteClamped(preset.mallet.bodyScale, 0.25f, 4.0f, malletDefaults.bodyScale);
    out.mallet.releaseSeconds =
        finiteClampedD(preset.mallet.releaseSeconds, 0.005, 2.0, malletDefaults.releaseSeconds);
    out.mallet.stereoSpread = finiteClamped(preset.mallet.stereoSpread, 0.0f, 1.0f, malletDefaults.stereoSpread);

    out.membrane.decaySeconds =
        finiteClamped(preset.membrane.decaySeconds, 0.05f, 20.0f, membraneDefaults.decaySeconds);
    out.membrane.damping = finiteClamped(preset.membrane.damping, 0.0f, 1.0f, membraneDefaults.damping);
    out.membrane.pitchDrop = finiteClamped(preset.membrane.pitchDrop, 0.0f, 0.15f, membraneDefaults.pitchDrop);
    out.membrane.noiseLevel = finiteClamped(preset.membrane.noiseLevel, 0.0f, 2.0f, membraneDefaults.noiseLevel);
    out.membrane.outputLevel = finiteClamped(preset.membrane.outputLevel, 0.0f, 2.0f, membraneDefaults.outputLevel);
    out.membrane.strikePosition =
        finiteClamped(preset.membrane.strikePosition, 0.0f, 1.0f, membraneDefaults.strikePosition);
    out.membrane.contactSeconds =
        finiteClampedD(preset.membrane.contactSeconds, 0.0, 0.05, membraneDefaults.contactSeconds);
    out.membrane.cavityLevelScale =
        finiteClamped(preset.membrane.cavityLevelScale, 0.0f, 4.0f, membraneDefaults.cavityLevelScale);
    out.membrane.thumpLevelScale =
        finiteClamped(preset.membrane.thumpLevelScale, 0.0f, 4.0f, membraneDefaults.thumpLevelScale);
    out.membrane.bodyMix = finiteClamped(preset.membrane.bodyMix, 0.0f, 1.0f, membraneDefaults.bodyMix);
    out.membrane.bodyScale = finiteClamped(preset.membrane.bodyScale, 0.25f, 4.0f, membraneDefaults.bodyScale);
    out.membrane.releaseSeconds =
        finiteClampedD(preset.membrane.releaseSeconds, 0.005, 2.0, membraneDefaults.releaseSeconds);
    out.membrane.stereoSpread =
        finiteClamped(preset.membrane.stereoSpread, 0.0f, 1.0f, membraneDefaults.stereoSpread);

    out.pluck.damping = finiteClamped(preset.pluck.damping, 0.0f, 1.0f, pluckDefaults.damping);
    out.pluck.pluckPosition = finiteClamped(preset.pluck.pluckPosition, 0.05f, 0.5f, pluckDefaults.pluckPosition);
    out.pluck.decayScale = finiteClamped(preset.pluck.decayScale, 0.25f, 2.0f, pluckDefaults.decayScale);
    out.pluck.outputLevel = finiteClamped(preset.pluck.outputLevel, 0.0f, 2.0f, pluckDefaults.outputLevel);
    out.pluck.pickNoiseMix = finiteClamped(preset.pluck.pickNoiseMix, 0.0f, 1.0f, pluckDefaults.pickNoiseMix);
    out.pluck.pickToneScale = finiteClamped(preset.pluck.pickToneScale, 0.05f, 4.0f, pluckDefaults.pickToneScale);
    out.pluck.pickWidth = finiteClampedD(preset.pluck.pickWidth, 0.005, 0.5, pluckDefaults.pickWidth);
    out.pluck.bodyMix = finiteClamped(preset.pluck.bodyMix, 0.0f, 1.0f, pluckDefaults.bodyMix);
    out.pluck.bodyScale = finiteClamped(preset.pluck.bodyScale, 0.25f, 4.0f, pluckDefaults.bodyScale);
    out.pluck.stereoSpread = finiteClamped(preset.pluck.stereoSpread, 0.0f, 1.0f, pluckDefaults.stereoSpread);
    out.pluck.releaseSeconds =
        finiteClampedD(preset.pluck.releaseSeconds, 0.005, 2.0, pluckDefaults.releaseSeconds);
    out.cinematic = normalizeCinematicParams(preset.cinematic);
    out.master = normalizeMasterChain(preset.master);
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
           nearlyEqual(a.inputGain, b.inputGain) && nearlyEqual(a.outputGain, b.outputGain) &&
           nearlyEqual(a.earlyLevel, b.earlyLevel) && a.earlyPattern == b.earlyPattern &&
           a.stereoInput == b.stereoInput;
}

} // namespace proto
