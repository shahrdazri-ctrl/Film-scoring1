#pragma once

#include <array>
#include <optional>
#include <cstdint>
#include <filesystem>
#include <string>

namespace strata::bounce {

struct Options {
    std::filesystem::path input, mix, stems, report;
    std::array<std::string, 16> routes{};
    int rate = 48000;
    double tail = 6., headroom = 3.;
    std::optional<uint64_t> startSample;
    bool replace = false, floatStems = false, guard = true;
};

void inspect(const std::filesystem::path& file);
void bounce(const Options& options);

} // namespace strata::bounce
