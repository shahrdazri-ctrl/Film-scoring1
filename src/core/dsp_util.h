#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace proto {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kLn10 = 2.302585092994045684017991454684364208;
constexpr int kMaxModalModes = 48;

inline double midiToHz(double midi) {
    return 440.0 * std::exp2((midi - 69.0) / 12.0);
}

inline double centsBetween(double measuredHz, double referenceHz) {
    return 1200.0 * std::log2(measuredHz / referenceHz);
}

inline float dbToLin(double db) {
    return static_cast<float>(std::pow(10.0, db / 20.0));
}

inline double linToDb(double lin) {
    return 20.0 * std::log10(std::max(lin, 1.0e-20));
}

inline double clampd(double v, double lo, double hi) {
    return std::min(hi, std::max(lo, v));
}

inline float clampf(float v, float lo, float hi) {
    return std::min(hi, std::max(lo, v));
}

// Deterministic generator: no std::random_device and no wall-clock seeding.
struct SplitMix64 {
    uint64_t state = 0x9E3779B97F4A7C15ULL;

    explicit SplitMix64(uint64_t seed = 0x9E3779B97F4A7C15ULL) : state(seed) {}

    uint64_t next() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    // Uniform in [-1, 1).
    float bipolar() {
        const uint64_t r = next() >> 11; // 53 random bits
        const double unit = static_cast<double>(r) * (1.0 / 9007199254740992.0);
        return static_cast<float>(unit * 2.0 - 1.0);
    }

    float unipolar() {
        return 0.5f * (bipolar() + 1.0f);
    }
};

inline uint64_t mixSeed(uint64_t a, uint64_t b) {
    uint64_t z = a + 0x9E3779B97F4A7C15ULL + (b << 6) + (b >> 2);
    z ^= z >> 30;
    z *= 0xBF58476D1CE4E5B9ULL;
    z ^= z >> 27;
    z *= 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return z;
}

inline float flushSmall(float x) {
    return std::fabs(x) < 1.0e-20f ? 0.0f : x;
}

// Raised-cosine fade-out gain for a ghost voice. `remaining` counts down from
// `total` to 1, so the first faded sample starts at full gain (continuous with
// the sample before the steal) and the last sample reaches zero.
inline float ghostFadeGain(int remaining, int total) {
    if (remaining <= 0 || total <= 0) {
        return 0.0f;
    }
    const float p = 1.0f - static_cast<float>(remaining - 1) / static_cast<float>(total);
    const float clamped = std::min(1.0f, std::max(0.0f, p));
    return 0.5f * (1.0f + std::cos(3.14159265358979323846f * clamped));
}

// Fast sine for a phase in [0, 2*pi). Folds the phase into [-pi/2, pi/2] and
// evaluates a 9th-order Taylor polynomial. Worst error is below 5e-6 (about
// -106 dBFS), well under 16-bit quantisation. Used for the decaying membrane
// thump oscillator, where it replaces a libm sin() call per sample.
inline float fastSin2Pi(double phase) {
    double x = phase - kPi; // [-pi, pi) when phase is in [0, 2*pi)
    if (x > 0.5 * kPi) {
        x = kPi - x;
    } else if (x < -0.5 * kPi) {
        x = -kPi - x;
    }
    const double x2 = x * x;
    const double s = x * (1.0 - x2 * (1.0 / 6.0 - x2 * (1.0 / 120.0 - x2 * (1.0 / 5040.0 - x2 * (1.0 / 362880.0)))));
    // x = phase - pi, so sin(phase) = -sin(x).
    return static_cast<float>(-s);
}

} // namespace proto
