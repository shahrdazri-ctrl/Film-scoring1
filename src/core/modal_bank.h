#pragma once

#include "core/dsp_util.h"

#include <array>
#include <cstddef>
#include <cstdint>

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

    // Clears state without changing coefficients.
    void reset();

    // Adds frames of modal output into a mono buffer. The inner loop is over modes.
    void addSamples(float* output, int frames);

    // Single-sample variant for integration inside a larger voice.
    inline float processSample() {
        double sum = 0.0;
        const int count = modeCount_;
        for (int m = 0; m < count; ++m) {
            const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y;
            sum += y;
        }
        return static_cast<float>(sum * static_cast<double>(gain_));
    }

    int modeCount() const { return modeCount_; }
    int rejectedModeCount() const { return rejectedModes_; }
    double sampleRate() const { return sampleRate_; }
    float gain() const { return gain_; }

    // Largest absolute resonator state; used for cheap periodic silence checks.
    float statePeak() const;

    // Frequency that configure() used, or 0 if the mode was rejected.
    double modeFrequency(int index) const;

    // Live pitch retune. Scales every mode frequency by ratio relative to the
    // frequencies passed to configure(). The resonator state (y1_, y2_) is
    // kept, so an active bank changes pitch without a retrigger. ratio is
    // clamped to (0, maxPitchRatio()] so every mode stays below 0.45 * sample
    // rate. Returns the applied ratio. A non-finite or non-positive input
    // keeps the current ratio.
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

    int modeCount_ = 0;
    int rejectedModes_ = 0;
    double sampleRate_ = 48000.0;
    double maxBaseFrequencyHz_ = 0.0;
    double pitchRatio_ = 1.0;
    float gain_ = 1.0f;
};

} // namespace proto
