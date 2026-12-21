#include "core/modal_bank.h"

#include <algorithm>
#include <cmath>

namespace proto {

int ModalBank::configure(const ModeSpec* modes, int count, double sampleRate, float gain) {
    reset();
    modeCount_ = 0;
    rejectedModes_ = 0;
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBaseFrequencyHz_ = 0.0;
    pitchRatio_ = 1.0;
    gain_ = gain;
    frequencyHz_.fill(0.0);
    decayR_.fill(0.0);
    amplitude_.fill(0.0);

    if (modes == nullptr || count <= 0 || sampleRate <= 0.0) {
        return 0;
    }

    const int limit = std::min(count, kMaxModalModes);
    for (int i = 0; i < limit; ++i) {
        const ModeSpec& spec = modes[i];
        const double f = spec.frequencyHz;
        if (!(f > 0.0) || !(f < 0.45 * sampleRate_) || spec.t60Seconds <= 0.0 ||
            !std::isfinite(spec.amplitude)) {
            ++rejectedModes_;
            continue;
        }

        const double t60 = std::max(spec.t60Seconds, 1.0e-4);
        const double w = kTwoPi * f / sampleRate_;
        const double r = std::pow(10.0, -3.0 / (t60 * sampleRate_));
        const double sinw = std::sin(w);
        const double cosw = std::cos(w);
        if (std::fabs(sinw) < 1.0e-12 || r <= 0.0 || r >= 1.0) {
            ++rejectedModes_;
            continue;
        }

        // Initial conditions for y[n] = A * r^n * sin(w*n), phase zero.
        // y[-1] and y[-2] are chosen so y[0] = 0 and y[1] = A*r*sin(w).
        const double y1Init = -spec.amplitude * sinw / r;
        const double y2Init = -2.0 * spec.amplitude * cosw * sinw / (r * r);

        const int m = modeCount_++;
        c1_[m] = 2.0 * r * cosw;
        c2_[m] = -r * r;
        y1Init_[m] = y1Init;
        y2Init_[m] = y2Init;
        frequencyHz_[m] = f;
        decayR_[m] = r;
        amplitude_[m] = spec.amplitude;
        maxBaseFrequencyHz_ = std::max(maxBaseFrequencyHz_, f);
    }

    return modeCount_;
}

double ModalBank::maxPitchRatio() const {
    if (modeCount_ <= 0 || !(maxBaseFrequencyHz_ > 0.0) || !(sampleRate_ > 0.0)) {
        return 1.0;
    }
    // Configured modes are all below 0.45 * sampleRate, so this is >= 1.0.
    return 0.45 * sampleRate_ / maxBaseFrequencyHz_;
}

double ModalBank::retune(double ratio) {
    if (!std::isfinite(ratio) || ratio <= 0.0) {
        return pitchRatio_;
    }
    const double applied = std::min(ratio, maxPitchRatio());
    if (applied == pitchRatio_ || modeCount_ <= 0) {
        if (modeCount_ <= 0 && std::isfinite(ratio) && ratio > 0.0) {
            pitchRatio_ = applied;
        }
        return pitchRatio_;
    }

    const double sr = sampleRate_;
    for (int m = 0; m < modeCount_; ++m) {
        const double w = kTwoPi * (frequencyHz_[m] * applied) / sr;
        const double sinw = std::sin(w);
        const double cosw = std::cos(w);
        const double r = decayR_[m];
        // Coefficients and phase-zero initial conditions for the retuned
        // frequency, using the stored radius and amplitude. Resonator state
        // y1_/y2_ is intentionally left untouched.
        c1_[m] = 2.0 * r * cosw;
        c2_[m] = -r * r;
        y1Init_[m] = -amplitude_[m] * sinw / r;
        y2Init_[m] = -2.0 * amplitude_[m] * cosw * sinw / (r * r);
    }
    pitchRatio_ = applied;
    return pitchRatio_;
}

void ModalBank::trigger(double amplitude) {
    for (int m = 0; m < modeCount_; ++m) {
        y1_[m] = y1Init_[m] * amplitude;
        y2_[m] = y2Init_[m] * amplitude;
    }
}

void ModalBank::reset() {
    y1_.fill(0.0);
    y2_.fill(0.0);
}

void ModalBank::addSamples(float* output, int frames) {
    if (output == nullptr || frames <= 0 || modeCount_ == 0) {
        return;
    }

    const int count = modeCount_;
    const double outGain = static_cast<double>(gain_);

    for (int i = 0; i < frames; ++i) {
        double sum = 0.0;
        for (int m = 0; m < count; ++m) {
            const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
            y2_[m] = y1_[m];
            y1_[m] = y;
            sum += y;
        }
        output[i] += static_cast<float>(sum * outGain);
    }
}

float ModalBank::statePeak() const {
    double peak = 0.0;
    for (int m = 0; m < modeCount_; ++m) {
        peak = std::max(peak, std::fabs(y1_[m]));
        peak = std::max(peak, std::fabs(y2_[m]));
    }
    return static_cast<float>(peak);
}

double ModalBank::modeFrequency(int index) const {
    if (index < 0 || index >= modeCount_) {
        return 0.0;
    }
    return frequencyHz_[index];
}

} // namespace proto
