#pragma once
#include "strata/exchange.h"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace strata::audit {
namespace fs = std::filesystem;
struct Sound {
    std::string name;
    int root;
    Patch patch;
};

constexpr int count = 54;

inline Sound sound(int program, const fs::path& dir) {
    if (program < 0 || program >= count) throw std::out_of_range("Unknown program");
    if (program < 48) {
        const auto& p = factory()[program];
        return {p.name, p.root, p.patch};
    }
    constexpr const char* patches[] = {"Close Felt", "Open Upright", "Muted Pulse",
                                      "Glass Chimes", "Soft Low Hit", "Bowed Soundboard"};
    constexpr int roots[] = {57, 57, 53, 64, 38, 53};
    Sound result{patches[program-48], roots[program-48], {}};
    const auto path = dir / (result.name + ".strata");
    std::ifstream in(path, std::ios::binary);
    const std::string data{std::istreambuf_iterator<char>(in), {}};
    std::string name;
    if (!decodePatch(data, result.patch, name) || name != result.name)
        throw std::runtime_error("Invalid scoring patch " + path.string());
    return result;
}

} // namespace strata::audit
