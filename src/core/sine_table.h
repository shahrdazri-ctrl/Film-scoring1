#pragma once

#include "core/dsp_util.h"

#include <array>
#include <cmath>

namespace proto {

// Shared 2048-entry full-cycle sine table with linear interpolation. Built at
// first prepare() from std::sin, so it is procedural and shared by all voices
// instead of duplicated per voice. Linear interpolation error at this size is
// below -115 dBFS relative to full scale.
inline constexpr int kSharedSineTableSize = 2048;

inline const std::array<float, kSharedSineTableSize + 1>& sharedSineTable() {
    static const std::array<float, kSharedSineTableSize + 1> table = [] {
        std::array<float, kSharedSineTableSize + 1> values{};
        for (int i = 0; i < kSharedSineTableSize; ++i) {
            values[static_cast<size_t>(i)] =
                static_cast<float>(std::sin(kTwoPi * static_cast<double>(i) /
                                            static_cast<double>(kSharedSineTableSize)));
        }
        values[static_cast<size_t>(kSharedSineTableSize)] = values[0];
        return values;
    }();
    return table;
}

// phase must be in [0, 2*pi). Returns sin(phase).
inline float sharedSineLookup(const float* table, double phase) {
    const double pos = phase * (static_cast<double>(kSharedSineTableSize) / kTwoPi);
    int index = static_cast<int>(pos);
    if (index < 0) {
        index = 0;
    } else if (index >= kSharedSineTableSize) {
        index = kSharedSineTableSize - 1;
    }
    const float frac = static_cast<float>(pos - static_cast<double>(index));
    const float s0 = table[index];
    const float s1 = table[index + 1];
    return s0 + frac * (s1 - s0);
}

} // namespace proto
