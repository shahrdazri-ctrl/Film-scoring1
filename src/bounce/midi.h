#pragma once

#include <array>
#include <optional>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace strata::bounce {

struct Event {
    uint64_t tick;
    uint32_t frame;
    uint8_t status, a, b;  // 0xFF: tempo or marker, a is the meta type
    uint32_t value;       // microseconds per quarter, or marker index
    double beat;
};

struct Score {
    int format = 0;
    int tracks = 0;
    uint16_t division = 0;
    uint32_t frames = 0;
    std::optional<uint64_t> startSample;
    std::vector<Event> events;
    std::vector<std::string> markers;
    std::array<int, 16> notes{};
    std::array<int, 16> firstPrograms{};
    std::array<std::string, 16> trackNames{};
};

Score parseMidi(std::span<const uint8_t> bytes, int sampleRate);

} // namespace strata::bounce
