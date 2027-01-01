#include "core/modal_bank.h"

#include <algorithm>
#include <cmath>

#if defined(__AVX2__) && defined(__FMA__)
#include <immintrin.h>
#endif

namespace proto {

#if defined(__AVX2__) && defined(__FMA__)
namespace {

constexpr int kModalBlock = 256;

// Keeps B groups of four modes in YMM registers while walking a block of
// samples. State is loaded once and stored once per block; the per-sample
// accumulation keeps the exact left-to-right order used by processSample()
// (zero + group0 + group1 + ..., then the horizontal lane sum), so output is
// bit-identical to the per-sample path.
template <int B>
inline void accumulateModalGroups(const double* c1, const double* c2, double* y1, double* y2,
                                  double (*lanes)[4], int frames, int groupOffset, bool first) {
    __m256d c1v[B];
    __m256d c2v[B];
    __m256d s1[B];
    __m256d s2[B];
    const size_t base = static_cast<size_t>(groupOffset) * 4;
    for (int b = 0; b < B; ++b) {
        const size_t idx = base + static_cast<size_t>(b) * 4;
        c1v[b] = _mm256_load_pd(&c1[idx]);
        c2v[b] = _mm256_load_pd(&c2[idx]);
        s1[b] = _mm256_load_pd(&y1[idx]);
        s2[b] = _mm256_load_pd(&y2[idx]);
    }
    const __m256d zero = _mm256_setzero_pd();
    for (int i = 0; i < frames; ++i) {
        __m256d acc = first ? zero : _mm256_load_pd(&lanes[i][0]);
        for (int b = 0; b < B; ++b) {
            const __m256d t = _mm256_mul_pd(c2v[b], s2[b]);
            const __m256d y = _mm256_fmadd_pd(c1v[b], s1[b], t);
            s2[b] = s1[b];
            s1[b] = y;
            acc = _mm256_add_pd(acc, y);
        }
        _mm256_store_pd(&lanes[i][0], acc);
    }
    for (int b = 0; b < B; ++b) {
        const size_t idx = base + static_cast<size_t>(b) * 4;
        _mm256_store_pd(&y1[idx], s1[b]);
        _mm256_store_pd(&y2[idx], s2[b]);
    }
}

} // namespace
#endif

int ModalBank::configure(const ModeSpec* modes, int count, double sampleRate, float gain) {
    reset();
    modeCount_ = 0;
    rejectedModes_ = 0;
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    fixedTail_ = 0;
    guarded_ = false;
    pitchRatio_ = 1.0;
    gain_ = gain;
    frequencyHz_.fill(0.0);
    decayR_.fill(0.0);
    amplitude_.fill(0.0);
    sideGain_.fill(0.0);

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
        bandGain_[m] = 1.f;
        if (m && f > .41 * sampleRate_) {
            const double t = std::clamp((.45 - f / sampleRate_) / .04, 0., 1.);
            bandGain_[m] = static_cast<float>(t*t*(3.-2.*t));
            guarded_ = true;
        }
    }

    return modeCount_;
}

double ModalBank::maxPitchRatio() const {
    if (modeCount_ <= 0 || !(frequencyHz_[0] > 0.0) || !(sampleRate_ > 0.0)) {
        return 1.0;
    }
    // Configured modes are all below 0.45 * sampleRate, so this is >= 1.0.
    return 0.45 * sampleRate_ / frequencyHz_[0];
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

    guarded_ = false;
    for (int m = 0; m < modeCount_; ++m) {
        // Fixed modes can themselves lie in the high-frequency fade.
        // A pitch bend on the strings must not open that filter.
        if (m >= modeCount_ - fixedTail_) {
            guarded_ |= bandGain_[m] < 1.f;
            continue;
        }
        bandGain_[m] = 1;
        const double r = decayR_[m];
        const double normalized = frequencyHz_[m] * applied / sampleRate_;
        // Keep an inaudible oscillator running at the edge of the band.
        // Its decay and phase continue when it returns below the ceiling.
        const double w = kTwoPi * std::min(normalized, 0.45);
        const double sinw = std::sin(w), cosw = std::cos(w);
        if (m && normalized > .41) {
            const double t = std::clamp((.45 - normalized) / .04, 0., 1.);
            bandGain_[m] = static_cast<float>(t*t*(3.-2.*t));
            guarded_ = true;
        }
        // Reconstruct the in-phase and quadrature components at the last
        // sample. Leaving the two previous samples unchanged would alter
        // amplitude by up to the inverse pitch ratio on downward bends.
        const double oldCos = c1_[m] / (2*r);
        const double oldSin = std::sqrt(std::max(1.e-24, 1. - oldCos*oldCos));
        const double quadrature = (oldCos*y1_[m] - r*y2_[m]) / oldSin;
        y2_[m] = (cosw*y1_[m] - sinw*quadrature) / r;
        c1_[m] = 2.0 * r * cosw;
        y1Init_[m] = -amplitude_[m] * sinw / r;
        y2Init_[m] = -2.0 * amplitude_[m] * cosw * sinw / (r * r);
    }
    pitchRatio_ = applied;
    return pitchRatio_;
}

void ModalBank::trigger(double amplitude) {
    triggerWithPhaseSpread(0., 0, amplitude);
}

void ModalBank::triggerWithPhaseSpread(double spread, uint64_t seed, double amplitude,
                                       std::span<const double> offsets) {
    const double amount = clampd(spread, 0.0, 1.0);
    if (amount <= 0.0 && offsets.empty() && pitchRatio_ == 1.) {
        // Cached initial conditions are valid only at the base pitch.
        for (int m = 0; m < modeCount_; ++m) {
            y1_[m] = y1Init_[m] * amplitude;
            y2_[m] = y2Init_[m] * amplitude;
        }
        return;
    }
    for (int m = 0; m < modeCount_; ++m) {
        SplitMix64 rng(mixSeed(seed, static_cast<uint64_t>(m) * 0x9E3779B97F4A7C15ULL + 1ULL));
        const double offset = static_cast<size_t>(m) < offsets.size() ? offsets[m] : 0.;
        const double phase = offset + amount * kTwoPi * rng.unipolar();
        const double ratio = m >= modeCount_ - fixedTail_ ? 1. : pitchRatio_;
        const double w = kTwoPi * std::min(.45, frequencyHz_[m] * ratio / sampleRate_);
        const double r = decayR_[m];
        const double a = amplitude_[m] * amplitude;
        // General phase decay: y[n] = A * r^n * sin(w*n + phase).
        y1_[m] = a * std::sin(phase - w) / r;
        y2_[m] = a * std::sin(phase - 2.0 * w) / (r * r);
    }
}

void ModalBank::setSideGains(const double* gains, int count) {
    sideGain_.fill(0.0);
    if (gains == nullptr || count <= 0) {
        return;
    }
    const int limit = std::min(count, kMaxModalModes);
    for (int m = 0; m < limit; ++m) {
        sideGain_[m] = gains[m];
    }
}

void ModalBank::reset() {
    y1_.fill(0.0);
    y2_.fill(0.0);
}

float ModalBank::processGuarded(float& side) {
    double sum = 0, difference = 0;
    for (int m = 0; m < modeCount_; ++m) {
        const double y = c1_[m]*y1_[m] + c2_[m]*y2_[m];
        y2_[m] = y1_[m];
        y1_[m] = y;
        const double audible = y * bandGain_[m];
        sum += audible;
        difference += audible * sideGain_[m];
    }
    side = static_cast<float>(difference * gain_);
    return static_cast<float>(sum * gain_);
}

void ModalBank::addSamples(float* output, int frames) {
    if (output == nullptr || frames <= 0 || modeCount_ == 0) {
        return;
    }

    if (guarded_) {
        for (int i = 0; i < frames; ++i) output[i] += processSample();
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

void ModalBank::renderBlock(float* out, int frames) {
    if (out == nullptr || frames <= 0) {
        return;
    }
    if (guarded_) {
        for (int i = 0; i < frames; ++i) out[i] = processSample();
        return;
    }
    const int count = modeCount_;
    if (count <= 0) {
        for (int i = 0; i < frames; ++i) {
            out[i] = 0.0f;
        }
        return;
    }
#if defined(__AVX2__) && defined(__FMA__)
    const int groups = count / 4;
    const int tailStart = groups * 4;
    if (groups == 1 && count == 6) {
        // Single modal group plus two scalar tail modes (the 24/32-mode piano
        // twin string group at 6 modes): keep all six states in registers for
        // the whole call, with the same addition order as processSample().
        const double outGain = static_cast<double>(gain_);
        const __m256d zero = _mm256_setzero_pd();
        __m256d c1v = _mm256_load_pd(&c1_[0]);
        __m256d c2v = _mm256_load_pd(&c2_[0]);
        __m256d s1v = _mm256_load_pd(&y1_[0]);
        __m256d s2v = _mm256_load_pd(&y2_[0]);
        const double c1a = c1_[4];
        const double c2a = c2_[4];
        const double c1b = c1_[5];
        const double c2b = c2_[5];
        double s1a = y1_[4];
        double s2a = y2_[4];
        double s1b = y1_[5];
        double s2b = y2_[5];
        for (int i = 0; i < frames; ++i) {
            const __m256d t = _mm256_mul_pd(c2v, s2v);
            const __m256d yv = _mm256_add_pd(zero, _mm256_fmadd_pd(c1v, s1v, t));
            s2v = s1v;
            s1v = yv;
            const __m128d lo = _mm256_castpd256_pd128(yv);
            const __m128d hi = _mm256_extractf128_pd(yv, 1);
            const double s01 = _mm_cvtsd_f64(_mm_add_sd(lo, _mm_unpackhi_pd(lo, lo)));
            const double l2 = _mm_cvtsd_f64(hi);
            const double l3 = _mm_cvtsd_f64(_mm_unpackhi_pd(hi, hi));
            const double ya = c1a * s1a + c2a * s2a;
            s2a = s1a;
            s1a = ya;
            const double yb = c1b * s1b + c2b * s2b;
            s2b = s1b;
            s1b = yb;
            double total = (s01 + l2) + l3;
            total += ya;
            total += yb;
            out[i] = static_cast<float>(total * outGain);
        }
        _mm256_store_pd(&y1_[0], s1v);
        _mm256_store_pd(&y2_[0], s2v);
        y1_[4] = s1a;
        y2_[4] = s2a;
        y1_[5] = s1b;
        y2_[5] = s2b;
        return;
    }
    if (groups >= 2) {
        const double outGain = static_cast<double>(gain_);
        alignas(32) double lanes[kModalBlock][4];
        for (int base = 0; base < frames; base += kModalBlock) {
            const int n = std::min(kModalBlock, frames - base);
            int g = 0;
            bool first = true;
            while (g < groups) {
                const int batch = std::min(3, groups - g);
                if (batch == 3) {
                    accumulateModalGroups<3>(c1_.data(), c2_.data(), y1_.data(), y2_.data(), lanes, n, g,
                                             first);
                } else if (batch == 2) {
                    accumulateModalGroups<2>(c1_.data(), c2_.data(), y1_.data(), y2_.data(), lanes, n, g,
                                             first);
                } else {
                    accumulateModalGroups<1>(c1_.data(), c2_.data(), y1_.data(), y2_.data(), lanes, n, g,
                                             first);
                }
                g += batch;
                first = false;
            }
            for (int i = 0; i < n; ++i) {
                const __m256d s = _mm256_load_pd(&lanes[i][0]);
                const __m128d lo = _mm256_castpd256_pd128(s);
                const __m128d hi = _mm256_extractf128_pd(s, 1);
                const double s01 = _mm_cvtsd_f64(_mm_add_sd(lo, _mm_unpackhi_pd(lo, lo)));
                const double l2 = _mm_cvtsd_f64(hi);
                const double l3 = _mm_cvtsd_f64(_mm_unpackhi_pd(hi, hi));
                double total = (s01 + l2) + l3;
                for (int m = tailStart; m < count; ++m) {
                    const double y = c1_[m] * y1_[m] + c2_[m] * y2_[m];
                    y2_[m] = y1_[m];
                    y1_[m] = y;
                    total += y;
                }
                out[base + i] = static_cast<float>(total * outGain);
            }
        }
        return;
    }
#endif
    for (int i = 0; i < frames; ++i) {
        out[i] = processSample();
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
