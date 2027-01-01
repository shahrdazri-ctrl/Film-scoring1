#pragma once

#include "strata/patch.h"
#include "public.sdk/source/vst/vsteditcontroller.h"

namespace strata::vst {
using Steinberg::Vst::ParamID;

// Keep these IDs stable across versions. New patch controls are appended to
// parameters.inc, never inserted in or reordered within the existing range.
constexpr ParamID id(Param p) { return 1000 + static_cast<ParamID>(p); }
inline constexpr ParamID programId = 100;
inline constexpr ParamID bypassId = 101;
inline constexpr ParamID sustainId = 102;
inline constexpr ParamID pressureId = 103;
inline constexpr ParamID releaseId = 104;
inline constexpr ParamID panicId = 105;
inline constexpr ParamID meterBase = 300; // stereo peak levels, processor to controller
inline constexpr ParamID pitchBase = 200; // one bipolar wheel per MIDI channel

inline int lastProgram() { return static_cast<int>(factory().size()) - 1; }
inline int programIndex(double normalized) {
    return static_cast<int>(std::round(std::clamp(normalized, 0., 1.) * lastProgram()));
}
inline double programValue(int index) { return index / static_cast<double>(lastProgram()); }
inline Patch readControls(Steinberg::Vst::EditController& controller) {
    Patch patch;
    for (int i = 0; i < parameterCount; ++i)
        patch.set(static_cast<Param>(i), static_cast<float>(controller.getParamNormalized(id(static_cast<Param>(i)))));
    return patch;
}

#ifdef STRATA_EDITOR
Steinberg::IPlugView* makeEditor(Steinberg::Vst::EditController& controller);
#endif
} // namespace strata::vst
