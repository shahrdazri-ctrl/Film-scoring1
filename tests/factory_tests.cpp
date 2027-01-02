#include "strata/instrument.h"
#include "../tools/strata_bank.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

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

Stats measure(Instrument& inst, const Patch& patch, int root, float velocity, int hold) {
    inst.reset();
    inst.setPatch(patch);
    inst.noteOn(0, root, velocity);
    Stats stats;
    Meter ml, mr;
    std::array<float, hop> l{}, r{};
    std::array<double, 4> energy{};
    for (int block = 0; block < hold + 5; ++block) {
        if (block == hold) inst.noteOff(0, root);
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

Stats audition(Instrument& inst, const char* name, const Patch& patch, int root) {
    // Eight beats lets even the longest lift arrive on its target pitch.
    const auto stats = measure(inst, patch, root, .79f, 40);
    const auto level = stats.momentary();
    check(stats.finite && stats.peak > 0, name, "non-finite or silent audition");
    check(stats.peak < .63, name, "less than 4 dB of sample headroom for one note");
    check(level > -30 && level < -18, name, "audition momentary loudness outside design range");
    check(stats.mono > .25 * stats.stereo, name, "more than 6 dB lost in mono");
    return stats;
}

// The mute should speak immediately without masking the body. Inspect
// the original transient before the lookahead limiter can conceal it.
void mutedAttack(const Patch& patch, int rate) {
    Instrument inst;
    inst.prepare(rate);
    inst.enableGuard(false);
    inst.setPatch(patch);
    inst.cc(0, 1, 127);
    for (const int note : {51, 58, 66, 77}) inst.noteOn(0, note, 122.f / 127);
    const int begin = inst.latencySamples();
    const int end = rate / 10;
    std::vector<float> l(begin + end), r(begin + end);
    inst.render(l.data(), r.data(), begin + end);
    double attack = 0, body = 0, peak = 0;
    for (int i = 0; i < end; ++i) {
        const double a = l[begin + i], b = r[begin + i];
        peak = std::max({peak, std::abs(a), std::abs(b)});
        if (i < rate / 200) attack += .5 * (a*a + b*b);
        if (i >= rate / 50) body += .5 * (a*a + b*b);
    }
    attack = std::sqrt(attack / (rate / 200));
    body = std::sqrt(body / (end - rate / 50));
    check(body > .05 && peak < 8 * body, "Muted Pulse", "stacked contacts dominate the string");
    check(attack > .75 * body && attack < 3 * body, "Muted Pulse", "unbalanced first 5 ms");
}

int scoring(const char* dir) {
    Instrument inst;
    inst.prepare(sampleRate);
    inst.setTempo(120);
    for (int i = 48; i < audit::count; ++i) {
        const auto sound = audit::sound(i, dir);
        const auto* name = sound.name.c_str();
        audition(inst, name, sound.patch, sound.root);
        if (sound.name == "Muted Pulse")
            for (int rate : {32000, 44100, 48000, 96000, 192000}) mutedAttack(sound.patch, rate);
    }
    std::printf("Scoring: %d checks passed, %d failed\n", checks - failures, failures);
    return failures ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2) return scoring(argv[1]);
    if (argc != 1) return 2;
    const auto bank = factory();
    check(bank.size() >= 48, "bank", "missing original programs");
    constexpr std::string_view groups[]{"Keys", "Strings", "Brass", "Voices",
                                        "Textures", "Pulses", "Bass", "Effects"};
    Instrument inst;
    inst.prepare(sampleRate);
    inst.setTempo(120);
    // A harder accent must not cancel the held note in layered brass.
    // Exercise the pitches where that happened, including the bass
    // patches when they are played well above their usual range.
    struct Accent { int program, key; };
    for (const auto& [program, key] : std::array<Accent, 5>{{
             {14, 73}, {16, 89}, {17, 79}, {34, 93}, {41, 97}}}) {
        const auto& sound = bank[program];
        const auto firm = measure(inst, sound.patch, key, 99.f/127, 13);
        const auto forte = measure(inst, sound.patch, key, 122.f/127, 13);
        check(firm.finite && forte.finite && forte.momentary() > firm.momentary() + .75,
              sound.name, "upper brass accent lost to phase cancellation");
    }
    // Stone Organ layers a reed, brass and choir here. Re-seating
    // everyone on each take used to move the same B3 by seven LU.
    double quiet = 0, loud = -200;
    const auto& organ = bank[41];
    for (int i = 1; i <= 24; ++i) {
        auto patch = organ.patch;
        patch.set(Param::Sequence, ((3449 * i) % 65536) / 65535.f);
        const auto stats = measure(inst, patch, 59, 99.f/127, 13);
        check(stats.finite && stats.peak > 0., organ.name, "invalid repeated take");
        quiet = std::min(quiet, stats.momentary());
        loud = std::max(loud, stats.momentary());
    }
    check(loud - quiet > .1 && loud - quiet < 3., organ.name, "take variation outside range");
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
        const auto stats = audition(inst, preset.name, p, preset.root);
        const double level = stats.momentary();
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
