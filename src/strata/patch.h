#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>

namespace strata {

enum class Param : int {
#define PARAM(id, group, name, initial, choices, help) id,
#include "strata/parameters.inc"
#undef PARAM
    Count
};
inline constexpr int parameterCount = static_cast<int>(Param::Count);

inline constexpr int legacyCount = static_cast<int>(Param::Material);
static_assert(legacyCount == 96 && parameterCount <= 128);

struct Parameter {
    const char* key;
    const char* group;
    const char* name;
    float initial;
    std::string_view choices;
    const char* help;

    constexpr int steps() const {
        return std::count(choices.begin(), choices.end(), '|');
    }
    constexpr std::string_view choice(int index) const {
        auto s = choices;
        while (index-- > 0 && s.find('|') != s.npos) s.remove_prefix(s.find('|') + 1);
        return s.substr(0, s.find('|'));
    }
};

inline constexpr std::array<Parameter, parameterCount> parameters{{
#define PARAM(id, group, name, initial, choices, help) {#id, #group, name, initial, choices, help},
#include "strata/parameters.inc"
#undef PARAM
}};

constexpr const Parameter& info(Param id) { return parameters[static_cast<int>(id)]; }

struct Patch {
    std::array<float, parameterCount> values{};
    constexpr Patch() {
        for (int i = 0; i < parameterCount; ++i) values[i] = parameters[i].initial;
    }
    constexpr float& operator[](Param id) { return values[static_cast<int>(id)]; }
    constexpr float operator[](Param id) const { return values[static_cast<int>(id)]; }
    int index(Param id) const { return static_cast<int>((*this)[id] * info(id).steps() + .5f); }
    void set(Param id, float value) {
        const auto& desc = info(id);
        value = std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : desc.initial;
        const int steps = desc.steps();
        (*this)[id] = steps ? std::round(value * steps) / steps : value;
    }
    void normalize() {
        for (int i = 0; i < parameterCount; ++i) set(static_cast<Param>(i), values[i]);
    }
};

struct Preset {
    const char* name;
    const char* role;
    const char* description;
    int root; // suggested MIDI note for audition
    Patch patch;
};
std::span<const Preset> factory();

} // namespace strata
