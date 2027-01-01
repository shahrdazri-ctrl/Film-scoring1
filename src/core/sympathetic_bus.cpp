#include "core/sympathetic_bus.h"

#include <algorithm>
#include <cmath>

#if defined(__AVX2__) && defined(__FMA__)
#include <immintrin.h>
#endif

namespace proto {

namespace {
constexpr double kLn1000 = 6.907755278982137;
// Peak driven response of one string, before the shared level control.
constexpr double kStringGain = 0.055;
// Pedal-down ring time at C4, shortening gently into the treble.
constexpr double kOpenT60Base = 3.0;
// Pedal-up damper time. Short enough to satisfy the dry tail gates and to
// follow the acoustic damper feel, but long enough for the resonant colour to
// stay narrow-band while a key is held.
constexpr double kDampedT60 = 0.16;
constexpr int kSplitIndex = 12; // low group C4-B4 and high group C5-B5 (3 AVX2 groups each)
static_assert(SympatheticStringBus::kStringCount % 4 == 0, "bus strings must fill AVX2 groups");
static_assert(kSplitIndex % 4 == 0 && kSplitIndex < SympatheticStringBus::kStringCount,
              "bus split must align to AVX2 group boundaries");
constexpr double kLowPanL = 0.8314696123025452;  // -3/16 pi constant-power pan
constexpr double kLowPanR = 0.5555702330196022;
constexpr double kHighPanL = 0.5555702330196022;
constexpr double kHighPanR = 0.8314696123025452;
constexpr int kBusBlock = 256;
// Below this state peak the float return rounds to zero; clearing here lets the
// bus go idle again without changing any rendered float sample.
constexpr double kIdlePeak = 1.0e-48;

#if defined(__AVX2__) && defined(__FMA__)
// Keeps G groups of four string resonators in registers across a whole block
// and accumulates their output in lane order, so every caller buffer split
// runs the same per-sample arithmetic.
template <int G>
inline void accumulateBusGroups(const double* b, const double* a1, const double* a2,
                                double* y1, double* y2, const double* mono,
                                double (*lanes)[4], int frames, int groupOffset, bool first) {
    __m256d bv[G];
    __m256d a1v[G];
    __m256d a2v[G];
    __m256d s1[G];
    __m256d s2[G];
    const size_t base = static_cast<size_t>(groupOffset) * 4;
    for (int g = 0; g < G; ++g) {
        const size_t idx = base + static_cast<size_t>(g) * 4;
        bv[g] = _mm256_load_pd(&b[idx]);
        a1v[g] = _mm256_load_pd(&a1[idx]);
        a2v[g] = _mm256_load_pd(&a2[idx]);
        s1[g] = _mm256_load_pd(&y1[idx]);
        s2[g] = _mm256_load_pd(&y2[idx]);
    }
    const __m256d zero = _mm256_setzero_pd();
    for (int i = 0; i < frames; ++i) {
        const __m256d xv = _mm256_broadcast_sd(&mono[i]);
        __m256d acc = first ? zero : _mm256_load_pd(&lanes[i][0]);
        for (int g = 0; g < G; ++g) {
            const __m256d t = _mm256_mul_pd(a2v[g], s2[g]);
            const __m256d y = _mm256_fmadd_pd(a1v[g], s1[g], t);
            const __m256d yy = _mm256_fmadd_pd(bv[g], xv, y);
            s2[g] = s1[g];
            s1[g] = yy;
            acc = _mm256_add_pd(acc, yy);
        }
        _mm256_store_pd(&lanes[i][0], acc);
    }
    for (int g = 0; g < G; ++g) {
        const size_t idx = base + static_cast<size_t>(g) * 4;
        _mm256_store_pd(&y1[idx], s1[g]);
        _mm256_store_pd(&y2[idx], s2[g]);
    }
}
#endif
} // namespace

void SympatheticStringBus::prepare(double sampleRate) {
    sampleRate_ = (std::isfinite(sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    for (int m = 0; m < kStringCount; ++m) {
        frequencyHz_[static_cast<size_t>(m)] =
            tuningFrequencyHz(tuning_, kFirstMidi + m);
    }
    reset();
    recomputeCoefficients();
}

void SympatheticStringBus::reset() {
    y1_.fill(0.0);
    y2_.fill(0.0);
    active_ = false;
}

void SympatheticStringBus::setTuningTable(TuningTable table) {
    const int value = static_cast<int>(table);
    tuning_ = (value >= 0 && value < kTuningTableCount) ? table : TuningTable::TwelveTet;
    for (int m = 0; m < kStringCount; ++m) {
        frequencyHz_[static_cast<size_t>(m)] =
            tuningFrequencyHz(tuning_, kFirstMidi + m);
    }
    recomputeCoefficients();
}

void SympatheticStringBus::setLevel(float level) {
    const double value = std::isfinite(level)
        ? std::clamp(static_cast<double>(level), 0.0, 2.0) : 0.0;
    if (value == level_) return;
    level_ = static_cast<float>(value);
    if (level_ <= 0.0f) {
        reset();
        return;
    }
    recomputeCoefficients();
}

void SympatheticStringBus::setPedal(bool down) {
    setDepth(down ? 1.f : 0.f);
}

void SympatheticStringBus::setDepth(float depth) {
    if (depth_ == depth) return;
    const bool refresh = depth_ > 0 && depth_ < .5f;
    depth_ = depth;
    pedalDown_ = depth >= .5f;
    if (refresh || (depth > 0 && !pedalDown_)) recomputeCoefficients();
}

void SympatheticStringBus::recomputeCoefficients() {
    const double sr = sampleRate_;
    const double level = static_cast<double>(level_);
    const double nyquistLimit = 0.45 * sr;
    for (int m = 0; m < kStringCount; ++m) {
        const auto mi = static_cast<size_t>(m);
        const int midi = kFirstMidi + m;
        const double f = std::min(frequencyHz_[mi], nyquistLimit);
        const double w = 2.0 * 3.14159265358979323846 * f / sr;
        const double cosw = std::cos(w);
        const double sinw = std::sin(w);
        const double openT60 = std::max(0.05, kOpenT60Base * std::exp2(-(midi - 60) / 40.0));
        const double rOpen = std::exp(-kLn1000 / (openT60 * sr));
        const double half = pedalDown_ ? 0. : 2. * depth_;
        const double dampTime = kDampedT60 + (openT60 - kDampedT60) * half * half * half;
        const double rDamp = std::exp(-kLn1000 / (dampTime * sr));
        const double openDenom =
            std::sqrt((1.0 - rOpen) * (1.0 - rOpen) + 4.0 * rOpen * sinw * sinw);
        const double dampDenom =
            std::sqrt((1.0 - rDamp) * (1.0 - rDamp) + 4.0 * rDamp * sinw * sinw);
        openA1_[mi] = 2.0 * rOpen * cosw;
        openA2_[mi] = -rOpen * rOpen;
        openB_[mi] = kStringGain * level * (1.0 - rOpen) * openDenom;
        dampA1_[mi] = 2.0 * rDamp * cosw;
        dampA2_[mi] = -rDamp * rDamp;
        dampB_[mi] = kStringGain * level * (1.0 - rDamp) * dampDenom;
    }
}

void SympatheticStringBus::addSamples(float* left, float* right, int frames) {
    if (frames <= 0 || !(level_ > 0.0f)) {
        return;
    }
    const double* b = (pedalDown_ ? openB_ : dampB_).data();
    const double* a1 = (pedalDown_ ? openA1_ : dampA1_).data();
    const double* a2 = (pedalDown_ ? openA2_ : dampA2_).data();
    double* y1 = y1_.data();
    double* y2 = y2_.data();
    bool anyInput = false;
#if defined(__AVX2__) && defined(__FMA__)
    alignas(32) double lanes[kBusBlock][4];
    alignas(32) double mono[kBusBlock];
    alignas(32) double busL[kBusBlock];
    alignas(32) double busR[kBusBlock];
    static_assert(kBusBlock % 4 == 0, "bus block must align to AVX2 groups");
    for (int base = 0; base < frames; base += kBusBlock) {
        const int n = std::min(kBusBlock, frames - base);
        for (int i = 0; i < n; ++i) {
            const int frame = base + i;
            const double input = 0.5 * (static_cast<double>(left[frame]) +
                                        static_cast<double>(right[frame]));
            mono[i] = input;
            if (input != 0.0) {
                anyInput = true;
                active_ = true;
            }
        }
        // Low strings: 3 groups of 4, kept in YMMs for the whole block.
        accumulateBusGroups<3>(b, a1, a2, y1, y2, mono, lanes, n, 0, true);
        for (int i = 0; i < n; ++i) {
            const __m256d s = _mm256_load_pd(&lanes[i][0]);
            const __m128d lo = _mm256_castpd256_pd128(s);
            const __m128d hi = _mm256_extractf128_pd(s, 1);
            const double s01 = _mm_cvtsd_f64(_mm_add_sd(lo, _mm_unpackhi_pd(lo, lo)));
            const double l2 = _mm_cvtsd_f64(hi);
            const double l3 = _mm_cvtsd_f64(_mm_unpackhi_pd(hi, hi));
            const double low = (s01 + l2) + l3;
            busL[i] = kLowPanL * low;
            busR[i] = kLowPanR * low;
        }
        // High strings: 3 groups of 4.
        accumulateBusGroups<3>(b, a1, a2, y1, y2, mono, lanes, n, 3, true);
        for (int i = 0; i < n; ++i) {
            const __m256d s = _mm256_load_pd(&lanes[i][0]);
            const __m128d lo = _mm256_castpd256_pd128(s);
            const __m128d hi = _mm256_extractf128_pd(s, 1);
            const double s01 = _mm_cvtsd_f64(_mm_add_sd(lo, _mm_unpackhi_pd(lo, lo)));
            const double l2 = _mm_cvtsd_f64(hi);
            const double l3 = _mm_cvtsd_f64(_mm_unpackhi_pd(hi, hi));
            const double high = (s01 + l2) + l3;
            const int frame = base + i;
            left[frame] += static_cast<float>(busL[i] + kHighPanL * high);
            right[frame] += static_cast<float>(busR[i] + kHighPanR * high);
        }
    }
#else
    for (int i = 0; i < frames; ++i) {
        const auto ui = static_cast<size_t>(i);
        const double input =
            0.5 * (static_cast<double>(left[ui]) + static_cast<double>(right[ui]));
        if (input != 0.0) {
            anyInput = true;
            active_ = true;
        }
        double low = 0.0;
        double high = 0.0;
        for (int m = 0; m < kSplitIndex; ++m) {
            const auto mi = static_cast<size_t>(m);
            const double y = b[mi] * input + a1[mi] * y1[mi] + a2[mi] * y2[mi];
            y2[mi] = y1[mi];
            y1[mi] = y;
            low += y;
        }
        for (int m = kSplitIndex; m < kStringCount; ++m) {
            const auto mi = static_cast<size_t>(m);
            const double y = b[mi] * input + a1[mi] * y1[mi] + a2[mi] * y2[mi];
            y2[mi] = y1[mi];
            y1[mi] = y;
            high += y;
        }
        left[ui] += static_cast<float>(kLowPanL * low + kHighPanL * high);
        right[ui] += static_cast<float>(kLowPanR * low + kHighPanR * high);
    }
#endif
    // State decays per sample and is cleared only below the float-rounding
    // floor, so arbitrary caller buffer splits stay bit-exact and the bus can
    // return to idle after its tail has decayed.
    if (!anyInput && active_ && statePeak() < kIdlePeak) {
        y1_.fill(0.0);
        y2_.fill(0.0);
        active_ = false;
    }
}

double SympatheticStringBus::statePeak() const {
    double peak = 0.0;
    for (int m = 0; m < kStringCount; ++m) {
        const auto mi = static_cast<size_t>(m);
        peak = std::max(peak, std::fabs(y1_[mi]));
        peak = std::max(peak, std::fabs(y2_[mi]));
    }
    return peak;
}

bool SympatheticStringBus::isStateFinite() const {
    for (int m = 0; m < kStringCount; ++m) {
        const auto mi = static_cast<size_t>(m);
        if (!std::isfinite(y1_[mi]) || !std::isfinite(y2_[mi])) {
            return false;
        }
    }
    return true;
}

} // namespace proto
