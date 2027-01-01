#pragma once

#include "core/dsp_util.h"

#include <array>
#include <span>
#include <cstddef>
#include <cstdint>

#if defined(__AVX2__) && defined(__FMA__)
#include <immintrin.h>
#endif

namespace proto {

struct ModeSpec {
    double frequencyHz = 0.0;
    double amplitude = 0.0;
    double t60Seconds = 1.0;
};

// Per-voice parallel bank of two-pole modal resonators.
//
// Each mode is a decaying sinusoid with exact initial amplitude and T60:
//   y[n] = c1*y[n-1] + c2*y[n-2]
//   c1 = 2*r*cos(w), c2 = -r^2, r = 10^(-3/(T60*sr))
//
// Coefficients and resonator states are double precision. At C1 with a 48 kHz
// sample rate, float coefficients drift by several cents; double keeps the
// zero-crossing frequency far inside the ±0.5 cent gate. State lives in
// contiguous per-mode arrays so the inner loop can vectorise.
// Modes at or above Nyquist are rejected, so modal synthesis never folds a
// partial back into the audible band.
class ModalBank {
public:
    ModalBank() = default;

    // Replaces coefficients and resets the bank to silence. Returns the number
    // of valid modes accepted (modeCount()).
    int configure(const ModeSpec* modes, int count, double sampleRate, float gain = 1.0f);

    // Sets the resonator states to their phase-zero decaying-sine initial conditions.
    void trigger(double amplitude = 1.0);

    // Trigger with optional per-mode phase offsets (radians). The seeded
    // spread adds up to one full turn at 1 and no extra phase at 0.
    void triggerWithPhaseSpread(double spread, uint64_t seed, double amplitude = 1.0,
                                std::span<const double> offsets = {});

    // Optional per-mode side weights for stereo doublet routing. Side gains are
    // zero by default; configure() clears them. processSampleSplit() returns
    // the same mono sum as processSample() plus the gained side sum.
    void setSideGains(const double* gains, int count);

    // Clears state without changing coefficients.
    void reset();

    // Adds frames of modal output into a mono buffer. The inner loop is over modes.
    void addSamples(float* output, int frames);

    // Renders frames of modal output into a mono buffer (overwrites out),
    // producing exactly the same samples as repeated processSample() calls.
    // On AVX2/FMA builds it keeps mode state in registers across blocks of
    // samples and accumulates in the original per-lane order, so the result
    // is bit-identical while avoiding per-sample coefficient/state traffic.
    void renderBlock(float* out, int frames);

    // Single-sample variant with a second weighted sum for stereo doublets.
    // Returns the same total as processSample(); sideOut receives the weighted
    // sum of the modes marked through setSideGains().
    inline float processSampleSplit(float& sideOut) {
        const int count = modeCount_;
        sideOut = 0.0f;
        if (guarded_) return processGuarded(sideOut);
        if (count <= 0) {
            return 0.0f;
        }
        double total = 0.0;
        double side = 0.0;
        int m = 0;
#if defined(__AVX2__) && defined(__FMA__)
        __m256d sumv = _mm256_setzero_pd();
        __m256d sidev = _mm256_setzero_pd();
        for (; m + 3 < count; m += 4) {
            const __m256d c1 = _mm256_load_pd(&c1_[m]);
            const __m256d c2 = _mm256_load_pd(&c2_[m]);
            const __m256d y1 = _mm256_load_pd(&y1_[m]);
            const __m256d y2 = _mm256_load_pd(&y2_[m]);
            const __m256d y = _mm256_fmadd_pd(c1, y1, _mm256_mul_pd(c2, y2));
            _mm256_store_pd(&y2_[m], y1);
            _mm256_store_pd(&y1_[m], y);
            sumv = _mm256_add_pd(sumv, y);
            const __m256d sg = _mm256_load_pd(&sideGain_[m]);
            sidev = _mm256_fmadd_pd(y, sg, sidev);
        }
        alignas(32) double lanes[4];
        alignas(32) double sideLanes[4];
        _mm256_store_pd(lanes, sumv);
        _mm256_store_pd(sideLanes, sidev);
        total = lanes[0] + lanes[1] + lanes[2] + lanes[3];
        side = sideLanes[0] + sideLanes[1] + sideLanes[2] + sideLanes[3];
        for (; m < count; ++m) {
            const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y;
            total += y;
            side += y * sideGain_[m];
        }
#else
        double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
        double t0 = 0.0, t1 = 0.0, t2 = 0.0, t3 = 0.0;
        for (; m + 3 < count; m += 4) {
            const double y0 = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y0;
            s0 += y0;
            t0 += y0 * sideGain_[m];
            const double y1 = c1_[m + 1] * y1_[m + 1] + c2_[m + 1] * y2_[m + 1];
            y2_[m + 1] = y1_[m + 1];
            y1_[m + 1] = y1;
            s1 += y1;
            t1 += y1 * sideGain_[m + 1];
            const double y2 = c1_[m + 2] * y1_[m + 2] + c2_[m + 2] * y2_[m + 2];
            y2_[m + 2] = y1_[m + 2];
            y1_[m + 2] = y2;
            s2 += y2;
            t2 += y2 * sideGain_[m + 2];
            const double y3 = c1_[m + 3] * y1_[m + 3] + c2_[m + 3] * y2_[m + 3];
            y2_[m + 3] = y1_[m + 3];
            y1_[m + 3] = y3;
            s3 += y3;
            t3 += y3 * sideGain_[m + 3];
        }
        for (; m < count; ++m) {
            const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y;
            s0 += y;
            t0 += y * sideGain_[m];
        }
        total = s0 + s1 + s2 + s3;
        side = t0 + t1 + t2 + t3;
#endif
        sideOut = static_cast<float>(side * static_cast<double>(gain_));
        return static_cast<float>(total * static_cast<double>(gain_));
    }

    // Single-sample variant for integration inside a larger voice. Four
    // independent recurrence chains hide the per-mode dependency latency
    // without changing coefficients or resonator state; the final sum is
    // combined once per sample.
    inline float processSample() {
        if (guarded_) {
            float side;
            return processGuarded(side);
        }
        const int count = modeCount_;
        if (count <= 0) {
            return 0.0f;
        }
        double total = 0.0;
        int m = 0;
#if defined(__AVX2__) && defined(__FMA__)
        // Four independent modes per vector: c1_/c2_/y1_/y2_ are 32-byte
        // aligned and every block starts on a 4-double boundary. Double
        // precision and exact FMA rounding keep pitch/T60 accuracy intact.
        __m256d sumv = _mm256_setzero_pd();
        for (; m + 3 < count; m += 4) {
            const __m256d c1 = _mm256_load_pd(&c1_[m]);
            const __m256d c2 = _mm256_load_pd(&c2_[m]);
            const __m256d y1 = _mm256_load_pd(&y1_[m]);
            const __m256d y2 = _mm256_load_pd(&y2_[m]);
            const __m256d y = _mm256_fmadd_pd(c1, y1, _mm256_mul_pd(c2, y2));
            _mm256_store_pd(&y2_[m], y1);
            _mm256_store_pd(&y1_[m], y);
            sumv = _mm256_add_pd(sumv, y);
        }
        alignas(32) double lanes[4];
        _mm256_store_pd(lanes, sumv);
        total = lanes[0] + lanes[1] + lanes[2] + lanes[3];
        for (; m < count; ++m) {
            const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y;
            total += y;
        }
#else
        // Scalar fallback: four independent recurrence chains hide the
        // per-mode dependency latency without requiring fast-math.
        double s0 = 0.0;
        double s1 = 0.0;
        double s2 = 0.0;
        double s3 = 0.0;
        for (; m + 3 < count; m += 4) {
            const double y0 = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y0;
            s0 += y0;
            const double y1 = c1_[m + 1] * y1_[m + 1] + c2_[m + 1] * y2_[m + 1];
            y2_[m + 1] = y1_[m + 1];
            y1_[m + 1] = y1;
            s1 += y1;
            const double y2 = c1_[m + 2] * y1_[m + 2] + c2_[m + 2] * y2_[m + 2];
            y2_[m + 2] = y1_[m + 2];
            y1_[m + 2] = y2;
            s2 += y2;
            const double y3 = c1_[m + 3] * y1_[m + 3] + c2_[m + 3] * y2_[m + 3];
            y2_[m + 3] = y1_[m + 3];
            y1_[m + 3] = y3;
            s3 += y3;
        }
        for (; m < count; ++m) {
            const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y;
            s0 += y;
        }
        total = s0 + s1 + s2 + s3;
#endif
        return static_cast<float>(total * static_cast<double>(gain_));
    }

    int modeCount() const { return modeCount_; }
    int rejectedModeCount() const { return rejectedModes_; }
    double sampleRate() const { return sampleRate_; }
    float gain() const { return gain_; }

    // Largest absolute resonator state; used for cheap periodic silence checks.
    float statePeak() const;

    // Frequency that configure() used, or 0 if the mode was rejected.
    double modeFrequency(int index) const;
    // Per-mode stereo side weight set through setSideGains().
    double sideWeight(int index) const {
        return (index >= 0 && index < modeCount_) ? sideGain_[static_cast<size_t>(index)] : 0.0;
    }

    // Mode zero is the pitch reference. Fade upper modes independently
    // through the guard band so they cannot pin a bend. Frame modes at
    // the end of a coupled piano bank are mechanically fixed.
    void setFixedTail(int count) { fixedTail_ = std::clamp(count, 0, modeCount_); }
    double retune(double ratio);
    double pitchRatio() const { return pitchRatio_; }
    double maxPitchRatio() const;

    // Inline storage footprint of this bank (all mode arrays are fixed size).
    std::size_t memoryBytes() const { return sizeof(*this); }

private:
    alignas(32) std::array<double, kMaxModalModes> c1_{};
    alignas(32) std::array<double, kMaxModalModes> c2_{};
    alignas(32) std::array<double, kMaxModalModes> y1Init_{};
    alignas(32) std::array<double, kMaxModalModes> y2Init_{};
    alignas(32) std::array<double, kMaxModalModes> y1_{};
    alignas(32) std::array<double, kMaxModalModes> y2_{};
    alignas(32) std::array<double, kMaxModalModes> frequencyHz_{}; // base frequencies from configure()
    alignas(32) std::array<double, kMaxModalModes> decayR_{};
    alignas(32) std::array<double, kMaxModalModes> amplitude_{};
    alignas(32) std::array<double, kMaxModalModes> sideGain_{};

    int modeCount_ = 0;
    int rejectedModes_ = 0;
    double sampleRate_ = 48000.0;
    float processGuarded(float& side);
    std::array<float, kMaxModalModes> bandGain_{};
    int fixedTail_ = 0;
    bool guarded_ = false;
    double pitchRatio_ = 1.0;
    float gain_ = 1.0f;
};

} // namespace proto
