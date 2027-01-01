#pragma once
#include "midi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace strata::bounce {

constexpr int block = 512;
constexpr int fullScale = 1 << 23;
using Samples = std::array<int32_t, 2 * block>;

inline void le(std::string& b, uint32_t v, int bytes = 4) {
    for (int i = 0; i < bytes; ++i) b.push_back(static_cast<char>(v >> (8*i)));
}

// Mirror MIDI markers and cue points as indexed RIFF cue points. Each label
// chunk must start on an even byte, including after a null-terminated string.
inline std::string waveHeader(const Score& score, int sampleRate, uint32_t frames) {
    std::string points, labels;
    uint32_t count = 0;
    for (const auto& e : score.events) {
        if (e.status != 0xff || e.a == 0x51 || e.frame >= frames) continue;
        le(points, ++count);
        le(points, e.frame);
        points += "data";
        le(points, 0);
        le(points, 0);
        le(points, e.frame);
        const auto& name = score.markers[e.value];
        labels += "labl";
        le(labels, static_cast<uint32_t>(name.size()) + 5);
        le(labels, count);
        labels += name;
        labels.push_back(0);
        if (labels.size() % 2) labels.push_back(0);
    }
    std::string body = "WAVEfmt ";
    le(body, 16);
    le(body, 1, 2);
    le(body, 2, 2);
    le(body, sampleRate);
    le(body, sampleRate*6);
    le(body, 6, 2);
    le(body, 24, 2);
    if (score.startSample) {
        // EBU Tech 3285 version 0. Keep the timestamp as metadata rather
        // than adding hours of leading silence to the rendered samples.
        body += "bext";
        le(body, 602);
        std::string bext = "Strata MIDI bounce";
        bext.resize(256, 0);
        bext += "Strata";
        bext.resize(338, 0);
        le(bext, static_cast<uint32_t>(*score.startSample));
        le(bext, static_cast<uint32_t>(*score.startSample >> 32));
        bext.resize(602, 0);
        body += bext;
    }
    if (count) {
        body += "cue ";
        le(body, static_cast<uint32_t>(points.size()) + 4);
        le(body, count);
        body += points;
        body += "LIST";
        le(body, static_cast<uint32_t>(labels.size()) + 4);
        body += "adtl";
        body += labels;
    }
    const uint64_t total = body.size() + 8 + 6ULL * frames;
    if (total > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("render exceeds RIFF size limit (reduce rate or tail)");
    std::string header = "RIFF";
    le(header, static_cast<uint32_t>(total));
    header += body;
    header += "data";
    le(header, frames * 6);
    return header;
}

struct Peak {
    int value = 0;
    void measure(const Samples& pcm, int n) {
        for (int i = 0; i < n*2; ++i) value = std::max(value, std::abs(pcm[i]));
    }
    double db() const {
        return value ? 20 * std::log10(value / double(fullScale)) :
                       -std::numeric_limits<double>::infinity();
    }
};

struct Wave {
    std::ofstream file;
    Peak peak;
    void open(const std::filesystem::path& path, const std::string& header) {
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(path, std::ios::binary);
        file << header;
    }
    void write(const Samples& pcm, int frames) {
        peak.measure(pcm, frames);
        if (peak.value >= fullScale) throw std::runtime_error("24-bit output overflow");
        if (!file.is_open()) return;
        std::array<char, 6 * block> bytes;
        for (int i = 0; i < frames*2; ++i) {
            auto v = static_cast<uint32_t>(pcm[i]);
            bytes[3*i] = static_cast<char>(v);
            bytes[3*i+1] = static_cast<char>(v >> 8);
            bytes[3*i+2] = static_cast<char>(v >> 16);
        }
        file.write(bytes.data(), 6*frames);
    }
    void close() { if (file.is_open()) file.close(); }
};

} // namespace strata::bounce
