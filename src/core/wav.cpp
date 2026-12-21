#include "core/wav.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace proto {

namespace {
void put16(std::ofstream& out, uint16_t v) {
    const char bytes[2] = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF)};
    out.write(bytes, 2);
}

void put32(std::ofstream& out, uint32_t v) {
    const char bytes[4] = {static_cast<char>(v & 0xFF), static_cast<char>((v >> 8) & 0xFF),
                           static_cast<char>((v >> 16) & 0xFF), static_cast<char>((v >> 24) & 0xFF)};
    out.write(bytes, 4);
}
} // namespace

bool writeWavPcm16(const std::string& path, const std::vector<float>& left,
                   const std::vector<float>& right, int sampleRate) {
    if (left.size() != right.size() || sampleRate <= 0) {
        return false;
    }
    const uint64_t frames = left.size();
    if (frames > 0x3FFFFFF0ULL) {
        return false;
    }

    const uint32_t dataBytes = static_cast<uint32_t>(frames * 4); // 2 channels * 2 bytes
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }

    out.write("RIFF", 4);
    put32(out, 36u + dataBytes);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    put32(out, 16u);
    put16(out, 1u); // PCM
    put16(out, 2u); // stereo
    put32(out, static_cast<uint32_t>(sampleRate));
    put32(out, static_cast<uint32_t>(sampleRate) * 4u);
    put16(out, 4u); // block align
    put16(out, 16u);
    out.write("data", 4);
    put32(out, dataBytes);

    std::vector<char> block;
    block.reserve(8192);
    for (uint64_t i = 0; i < frames; ++i) {
        const float l = std::clamp(left[static_cast<size_t>(i)], -1.0f, 1.0f);
        const float r = std::clamp(right[static_cast<size_t>(i)], -1.0f, 1.0f);
        const int16_t li = static_cast<int16_t>(std::lrint(l * 32767.0f));
        const int16_t ri = static_cast<int16_t>(std::lrint(r * 32767.0f));
        block.push_back(static_cast<char>(li & 0xFF));
        block.push_back(static_cast<char>((li >> 8) & 0xFF));
        block.push_back(static_cast<char>(ri & 0xFF));
        block.push_back(static_cast<char>((ri >> 8) & 0xFF));
        if (block.size() >= 8192) {
            out.write(block.data(), static_cast<std::streamsize>(block.size()));
            block.clear();
        }
    }
    if (!block.empty()) {
        out.write(block.data(), static_cast<std::streamsize>(block.size()));
    }
    return static_cast<bool>(out);
}

bool writeWavFloat32(const std::string& path, const std::vector<float>& left,
                     const std::vector<float>& right, int sampleRate) {
    if (left.size() != right.size() || sampleRate <= 0) {
        return false;
    }
    const uint64_t frames = left.size();
    if (frames > 0x1FFFFFF0ULL) {
        return false;
    }

    const uint32_t dataBytes = static_cast<uint32_t>(frames * 8); // 2 channels * 4 bytes
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }

    out.write("RIFF", 4);
    put32(out, 48u + dataBytes);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    put32(out, 16u);
    put16(out, 3u); // IEEE float
    put16(out, 2u); // stereo
    put32(out, static_cast<uint32_t>(sampleRate));
    put32(out, static_cast<uint32_t>(sampleRate) * 8u);
    put16(out, 8u); // block align
    put16(out, 32u);
    out.write("fact", 4);
    put32(out, 4u);
    put32(out, static_cast<uint32_t>(frames));
    out.write("data", 4);
    put32(out, dataBytes);

    for (uint64_t i = 0; i < frames; ++i) {
        for (int ch = 0; ch < 2; ++ch) {
            const float value = ch == 0 ? left[static_cast<size_t>(i)] : right[static_cast<size_t>(i)];
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            const char bytes[4] = {static_cast<char>(bits & 0xFF), static_cast<char>((bits >> 8) & 0xFF),
                                   static_cast<char>((bits >> 16) & 0xFF), static_cast<char>((bits >> 24) & 0xFF)};
            out.write(bytes, 4);
        }
    }
    return static_cast<bool>(out);
}

} // namespace proto
