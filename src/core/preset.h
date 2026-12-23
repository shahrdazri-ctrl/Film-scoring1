#pragma once

#include "core/fdn16.h"
#include "core/felt_piano.h"
#include "core/percussion.h"
#include "core/plucked_string.h"
#include "core/tuning.h"

#include <array>
#include <cstdint>

namespace proto {

// Seven fixed performance macros. Each moves a small, deterministic set of
// parameters; 0.5 leaves the base preset values unchanged.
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
inline constexpr int kPresetCount = 3;

const char* macroName(MacroId id);

// Minimal prototype preset snapshot: tuning table, space, master controls,
// four lane timbre parameter sets, and seven macro values. The engine applies
// it with smoothed gain/wet/width/motion transitions.
struct EnginePreset {
    int id = 0;
    TuningTable tuning = TuningTable::TwelveTet;
    bool reverbEnabled = true;
    ReverbConfig reverb = makeHallConfig();
    float reverbWet = 0.26f;
    float outputGain = 1.0f;
    float width = 1.0f;
    float velocityScale = 1.0f;
    float motionDepth = 0.0f;
    FeltPianoParams piano{};
    MalletParams mallet{};
    MembraneParams membrane{};
    PluckedStringParams pluck{};
    std::array<float, kMacroCount> macros{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f}; // 0..1; 0.5 = neutral
};

// Human-readable preset name. presetIndex is clamped to [0, kPresetCount-1].
const char* presetName(int presetIndex);

// Returns one of the built prototype presets with all macros at 0.5.
// presetIndex is clamped to [0, kPresetCount-1].
EnginePreset makePreset(int presetIndex);

// Applies macro values (each clamped to 0..1; non-finite -> 0.5) to base.
// The mapping is deterministic and pure: 0.5 returns the base anchored fields
// unchanged, 0 and 1 move each field to its low/high anchor.
EnginePreset presetWithMacros(const EnginePreset& base, const std::array<float, kMacroCount>& macroValues);

// Pure, idempotent sanitizer for preset state. It clamps every scalar, voice
// parameter and reverb parameter (including base delays) to safe ranges, and
// replaces non-finite values with defaults or neutral macro values.
EnginePreset normalizePreset(const EnginePreset& preset);

// True when two reverb configurations have the same parameters.
bool reverbConfigsEqual(const ReverbConfig& a, const ReverbConfig& b);

} // namespace proto
