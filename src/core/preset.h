#pragma once

#include "core/cinematic.h"
#include "core/fdn16.h"
#include "core/felt_piano.h"
#include "core/lane.h"
#include "core/master_chain.h"
#include "core/percussion.h"
#include "core/plucked_string.h"
#include "core/tuning.h"

#include <array>
#include <cstdint>

namespace proto {

// Seven fixed performance macros. Each moves a small, deterministic set of
// parameters from the preset's own base values; 0.5 leaves the base preset
// values unchanged.
enum class MacroId : int {
    Dynamics = 0,
    Timbre = 1,
    Air = 2,
    Motion = 3,
    Space = 4,
    Width = 5,
    Weight = 6,
};

inline constexpr int kMacroCount = 7;
// Presets 0..2 are the original four-lane blends; presets 3..6 are legacy solo
// presets; presets 7..11 are the five cinematic sound-design presets, which
// route the cinematic voice through the enabled primary lane with the master
// output chain active.
inline constexpr int kPresetCount = 12;
inline constexpr int kLegacyPresetCount = 7;
inline constexpr int kBlendedPresetCount = 3;
inline constexpr int kCinematicPresetStart = 7;
inline constexpr int kCinematicPresetCount = kPresetCount - kCinematicPresetStart;

constexpr float kMinVelocityExponent = 0.25f;
constexpr float kMaxVelocityExponent = 4.0f;

// Normalized note-on velocity response: effective = raw^exponent. Raw
// velocity 1.0 always maps to exactly 1.0, so no note can saturate above the
// top of the range. Exponents above 1 widen dynamics (softer low velocities);
// exponents below 1 compress them.
struct VelocityCurve {
    float exponent = 1.0f;
};

// Applies the curve to a raw velocity. Non-finite input maps to 0; raw values
// are clamped to [0, 1]; the result never exceeds 1.0.
float applyVelocityCurve(const VelocityCurve& curve, float rawVelocity);
// Pure clamp for the curve exponent; non-finite values fall back to 1.0.
VelocityCurve normalizeVelocityCurve(const VelocityCurve& curve);

const char* macroName(MacroId id);

// Minimal prototype preset snapshot: tuning table, space, master controls,
// four per-lane mix options, four lane timbre parameter sets, velocity curve,
// and seven macro values. The engine applies it with smoothed gain/wet/width/
// motion and lane trim/send transitions.
struct EnginePreset {
    int id = 0;
    TuningTable tuning = TuningTable::TwelveTet;
    bool reverbEnabled = true;
    ReverbConfig reverb = makeHallConfig();
    float reverbWet = 0.26f;
    float outputGain = 1.0f;
    float width = 1.0f;
    VelocityCurve velocityCurve{};
    float motionDepth = 0.0f;
    // Deterministic per-note voicing variation amount (0..1). 0 is off and
    // keeps default renders bit-exact; small values vary timbre per note while
    // pitch, level, decay scale and stereo spread stay fixed.
    float noteVariation = 0.0f;
    std::array<LaneOptions, kLaneCount> lanes{};
    FeltPianoParams piano{};
    MalletParams mallet{};
    MembraneParams membrane{};
    PluckedStringParams pluck{};
    // Cinematic lane: disabled for presets 0-6, enabled and routed through the
    // primary (piano) lane for presets 7-11.
    CinematicParams cinematic{};
    // Master output chain: bypassed for presets 0-6 so their renders stay
    // bit-exact; enabled for presets 7-11.
    MasterChainConfig master{};
    std::array<float, kMacroCount> macros{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f}; // 0..1; 0.5 = neutral
};

// Read-only preset description view. Display strings and tuning guidance live
// here, not in the audio-state EnginePreset struct.
struct PresetInfo {
    int id = 0;
    const char* name = "";
    const char* role = "";
    const char* description = "";
    const char* space = "";
    const char* spaceSubtitle = "";
    const char* tuningCaveat = "";
    const char* keyGuidance = "";
    const char* family = "";
    const char* articulation = "";
};

// Human-readable preset name. presetIndex is clamped to [0, kPresetCount-1].
const char* presetName(int presetIndex);

// Read-only preset description. presetIndex is clamped to [0, kPresetCount-1].
PresetInfo presetInfo(int presetIndex);

// Returns one of the built prototype presets with all macros at 0.5.
// presetIndex is clamped to [0, kPresetCount-1].
EnginePreset makePreset(int presetIndex);

// Applies macro values (each clamped to 0..1; non-finite -> 0.5) to base.
// Every route is base-relative and deterministic: 0.5 returns every base
// field bit-exactly, 0 and 1 move each routed field to a relative low/high
// span around the base value. Distinct bases stay ordered at every macro value
// for order-preserving routes (Timbre, Air, Dynamics exponent and Space wet);
// Width is 0 at 0 and about 1.4x base at 1.0.
EnginePreset presetWithMacros(const EnginePreset& base, const std::array<float, kMacroCount>& macroValues);

// Pure, idempotent sanitizer for preset state. It clamps every scalar, lane
// option, voice parameter and reverb parameter (including base delays) to safe
// ranges, and replaces non-finite values with defaults or neutral macro values.
EnginePreset normalizePreset(const EnginePreset& preset);

// True when two reverb configurations have the same parameters.
bool reverbConfigsEqual(const ReverbConfig& a, const ReverbConfig& b);

} // namespace proto
