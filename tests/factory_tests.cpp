#include "strata/instrument.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace {
using namespace strata;
constexpr int sampleRate = 48000;
constexpr int hop = sampleRate / 10;
int checks = 0, failures = 0;

void check(bool ok, const char* name, const char* condition) {
    ++checks;
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "%s: %s\n", name, condition);
}

// ITU-R BS.1770 K weighting at exactly 48 kHz. Compare the strongest
// 400 ms window, stepped by 100 ms. A short hit and a sustained section
// would be hard to compare by averaging silence into an entire file.
struct Biquad {
    double b0, b1, b2, a1, a2;
    double z1 = 0, z2 = 0;
    double tick(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

struct Meter {
    Biquad shelf{1.53512485958697, -2.69169618940638, 1.19839281085285,
                 -1.69065929318241, .73248077421585};
    Biquad highPass{1, -2, 1, -1.99004745483398, .99007225036621};
    double energy(float x) {
        const double y = highPass.tick(shelf.tick(x));
        return y * y;
    }
};

struct Stats {
    double peak = 0, loudest = 0, mono = 0, stereo = 0;
    bool finite = true;
    double momentary() const { return -.691 + 10 * std::log10(loudest); }
};

Stats audition(Instrument& inst, const Preset& preset) {
    inst.reset();
    inst.setPatch(preset.patch);
    inst.noteOn(0, preset.root, .79f);
    Stats stats;
    Meter ml, mr;
    std::array<float, hop> l{}, r{};
    std::array<double, 4> energy{};
    for (int block = 0; block < 45; ++block) {
        // Eight beats lets even the longest lift arrive on its target pitch.
        if (block == 40) inst.noteOff(0, preset.root);
        inst.render(l.data(), r.data(), hop);
        double sum = 0;
        for (int i = 0; i < hop; ++i) {
            const double a = l[i], b = r[i];
            stats.finite &= std::isfinite(a) && std::isfinite(b);
            stats.peak = std::max({stats.peak, std::abs(a), std::abs(b)});
            stats.stereo += .5 * (a*a + b*b);
            stats.mono += .25 * (a + b) * (a + b);
            sum += ml.energy(l[i]) + mr.energy(r[i]);
        }
        energy[block % 4] = sum;
        if (block >= 3) {
            const double mean = (energy[0] + energy[1] + energy[2] + energy[3]) / (4 * hop);
            stats.loudest = std::max(stats.loudest, mean);
        }
    }
    return stats;
}
} // namespace

int main() {
    const auto bank = factory();
    check(bank.size() >= 48, "bank", "missing original programs");
    constexpr std::string_view groups[]{"Keys", "Strings", "Brass", "Voices",
                                        "Textures", "Pulses", "Bass", "Effects"};
    Instrument inst;
    inst.prepare(sampleRate);
    inst.setTempo(120);
    double low = 0, high = -200, peak = 0, mono = 1;
    for (size_t i = 0; i < bank.size(); ++i) {
        const auto& preset = bank[i];
        auto test = [&](bool ok, const char* condition) { check(ok, preset.name, condition); };
        if (i < 48) test(preset.role == groups[i / 6], "unexpected role for program number");
        test(*preset.name && *preset.role && *preset.description, "incomplete browser metadata");
        test(std::string_view(preset.description).size() <= 85, "description too long");
        test(preset.root >= 24 && preset.root <= 96, "invalid audition note");
        auto p = preset.patch;
        p.normalize();
        test(p.values == preset.patch.values, "invalid normalized value or off-grid selection");
        bool distinct = true;
        for (size_t j = 0; j < i; ++j) {
            auto other = bank[j].patch;
            other[Param::Master] = p[Param::Master];
            distinct &= std::string_view(preset.name) != bank[j].name && p.values != other.values;
        }
        test(distinct, "duplicate name or duplicate patch apart from level");
        const auto stats = audition(inst, preset);
        test(stats.finite && stats.peak > 0, "non-finite or silent audition");
        test(stats.peak < .63, "less than 4 dB of sample headroom for one note");
        const double level = stats.momentary();
        test(level > -30 && level < -18, "audition momentary loudness outside design range");
        test(stats.mono > .25 * stats.stereo, "more than 6 dB lost in mono");
        low = std::min(low, level);
        high = std::max(high, level);
        peak = std::max(peak, stats.peak);
        if (stats.stereo > 0) mono = std::min(mono, stats.mono / stats.stereo);
    }
    std::printf("%zu patches, max momentary %.2f to %.2f LUFS, highest sample %.2f dBFS, "
                "worst mono change %.2f dB\n", bank.size(), low, high,
                20 * std::log10(peak), 10 * std::log10(mono));
    std::printf("Factory: %d checks passed, %d failed\n", checks - failures, failures);
    return failures ? 1 : 0;
}
