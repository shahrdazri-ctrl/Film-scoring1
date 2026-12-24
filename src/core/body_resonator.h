#pragma once

#include "core/dsp_util.h"

#include <array>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace proto {

// One driven body-resonance band. The filter is a constant-peak-gain band-pass
// biquad; it colours an instrument's vibrating string/membrane/bar, it is not a
// stored audio sample or a modal voice.
struct BodyResonanceSpec {
    double frequencyHz = 100.0;
    double q = 1.0;
    float gain = 1.0f;
};

// Small fixed bank of driven band-pass resonators that adds instrument-body
// colouration (wood, shell, soundboard, or tube) to a voice. It is deliberately
// cheaper than another ModalBank: four biquads per vector, no per-mode
// oscillators, and stable at every supported sample rate. The filtered signal is
// summed with the dry input, so the voice never depends on the body filter for
// its pitch or modal decay.
//
// The default capacity stays four bands so existing instruments keep their
// inline size, vector path and output. Piano voices use BodyResonatorT<8> for
// an upper soundboard pair. The first four lanes are processed with exactly the
// same vector arithmetic as the original four-band bank; a second vector runs
// only when more than four bands are configured.
template <int MaxBands = 4>
class BodyResonatorT {
    static_assert(MaxBands >= 4 && (MaxBands % 4) == 0, "BodyResonator capacity must be a multiple of four");

public:
    static constexpr int kMaxBands = MaxBands;

    BodyResonatorT() = default;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
        count_ = 0;
        mix_ = 0.0f;
        b0g_.fill(0.0f);
        a1_.fill(0.0f);
        a2_.fill(0.0f);
        reset();
    }

    // Replaces the bands and resets the filter state. Invalid or out-of-band
    // specs are skipped. mix is clamped to [0, 1].
    void configure(const BodyResonanceSpec* specs, int count, float mix) {
        reset();
        count_ = 0;
        mix_ = clampf(mix, 0.0f, 1.0f);
        b0g_.fill(0.0f);
        a1_.fill(0.0f);
        a2_.fill(0.0f);
        if (specs == nullptr || count <= 0) {
            return;
        }
        const int limit = count < kMaxBands ? count : kMaxBands;
        for (int i = 0; i < limit; ++i) {
            const BodyResonanceSpec& s = specs[i];
            if (!(s.frequencyHz > 0.0) || !(s.frequencyHz < 0.45 * sampleRate_) || !(s.q > 0.0) ||
                !std::isfinite(s.gain)) {
                continue;
            }
            const double w0 = kTwoPi * s.frequencyHz / sampleRate_;
            const double alpha = std::sin(w0) / (2.0 * s.q);
            const double a0 = 1.0 + alpha;
            if (!(a0 > 0.0)) {
                continue;
            }
            // Direct-form-I band-pass: y[n] = b0*g*(x[n] - x[n-2]) - a1*y[n-1] - a2*y[n-2].
            // Folding the band gain into b0 saves one multiply per band. Unused
            // lanes stay zero, so all four lanes can be processed as one vector.
            const int dst = count_++;
            b0g_[static_cast<size_t>(dst)] =
                static_cast<float>((alpha / a0) * static_cast<double>(s.gain));
            a1_[static_cast<size_t>(dst)] = static_cast<float>(-2.0 * std::cos(w0) / a0);
            a2_[static_cast<size_t>(dst)] = static_cast<float>((1.0 - alpha) / a0);
        }
    }

    void reset() {
        x1_.fill(0.0f);
        x2_.fill(0.0f);
        y1_.fill(0.0f);
        y2_.fill(0.0f);
    }

    // Local copy of the filter state for a tight render loop. Keeping the
    // state in a caller-local object lets the compiler hold it in registers
    // across the loop even when output buffers are written in the same loop.
    // Coefficients are copied too so processWith() does not reload them from
    // the voice object; restoreState() only writes back the filter state.
    // Arithmetic is identical to process().
    struct State {
        alignas(16) float b0g[MaxBands]{};
        alignas(16) float a1[MaxBands]{};
        alignas(16) float a2[MaxBands]{};
        alignas(16) float x1[MaxBands]{};
        alignas(16) float x2[MaxBands]{};
        alignas(16) float y1[MaxBands]{};
        alignas(16) float y2[MaxBands]{};
        float mix = 0.0f;
        int activeBands = 0;
    };

    State captureState() const {
        State s;
        for (int i = 0; i < kMaxBands; ++i) {
            const auto idx = static_cast<size_t>(i);
            s.b0g[idx] = b0g_[idx];
            s.a1[idx] = a1_[idx];
            s.a2[idx] = a2_[idx];
            s.x1[idx] = x1_[idx];
            s.x2[idx] = x2_[idx];
            s.y1[idx] = y1_[idx];
            s.y2[idx] = y2_[idx];
        }
        s.mix = mix_;
        s.activeBands = count_;
        return s;
    }

    static inline float processWith(State& s, float input) {
#if defined(__SSE2__)
        const __m128 x = _mm_set1_ps(input);
        const __m128 b0g = _mm_load_ps(s.b0g);
        const __m128 a1 = _mm_load_ps(s.a1);
        const __m128 a2 = _mm_load_ps(s.a2);
        const __m128 x1 = _mm_load_ps(s.x1);
        const __m128 x2 = _mm_load_ps(s.x2);
        const __m128 y1 = _mm_load_ps(s.y1);
        const __m128 y2 = _mm_load_ps(s.y2);
        const __m128 y = _mm_sub_ps(_mm_mul_ps(b0g, _mm_sub_ps(x, x2)),
                                    _mm_add_ps(_mm_mul_ps(a1, y1), _mm_mul_ps(a2, y2)));
        _mm_store_ps(s.x2, x1);
        _mm_store_ps(s.x1, x);
        _mm_store_ps(s.y2, y1);
        _mm_store_ps(s.y1, y);
        alignas(16) float lanes[4];
        _mm_store_ps(lanes, y);
        float sum = (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
        if constexpr (MaxBands > 4) {
            if (s.activeBands > 4) {
                const __m128 b0g2 = _mm_load_ps(s.b0g + 4);
                const __m128 a12 = _mm_load_ps(s.a1 + 4);
                const __m128 a22 = _mm_load_ps(s.a2 + 4);
                const __m128 x12 = _mm_load_ps(s.x1 + 4);
                const __m128 x22 = _mm_load_ps(s.x2 + 4);
                const __m128 y12 = _mm_load_ps(s.y1 + 4);
                const __m128 y22 = _mm_load_ps(s.y2 + 4);
                const __m128 y2nd = _mm_sub_ps(_mm_mul_ps(b0g2, _mm_sub_ps(x, x22)),
                                               _mm_add_ps(_mm_mul_ps(a12, y12), _mm_mul_ps(a22, y22)));
                _mm_store_ps(s.x2 + 4, x12);
                _mm_store_ps(s.x1 + 4, x);
                _mm_store_ps(s.y2 + 4, y12);
                _mm_store_ps(s.y1 + 4, y2nd);
                alignas(16) float upper[4];
                _mm_store_ps(upper, y2nd);
                sum = sum + ((upper[0] + upper[1]) + (upper[2] + upper[3]));
            }
        }
        return input + s.mix * sum;
#else
        float sum = 0.0f;
        for (int i = 0; i < s.activeBands; ++i) {
            const auto idx = static_cast<size_t>(i);
            const float x = input;
            const float y = s.b0g[idx] * (x - s.x2[idx]) - s.a1[idx] * s.y1[idx] - s.a2[idx] * s.y2[idx];
            s.x2[idx] = s.x1[idx];
            s.x1[idx] = x;
            s.y2[idx] = s.y1[idx];
            s.y1[idx] = y;
            sum += y;
        }
        return input + s.mix * sum;
#endif
    }

    void restoreState(const State& s) {
        for (int i = 0; i < kMaxBands; ++i) {
            const auto idx = static_cast<size_t>(i);
            x1_[idx] = s.x1[idx];
            x2_[idx] = s.x2[idx];
            y1_[idx] = s.y1[idx];
            y2_[idx] = s.y2[idx];
        }
    }

    inline float process(float input) {
#if defined(__SSE2__)
        const __m128 x = _mm_set1_ps(input);
        const __m128 b0g = _mm_load_ps(b0g_.data());
        const __m128 a1 = _mm_load_ps(a1_.data());
        const __m128 a2 = _mm_load_ps(a2_.data());
        const __m128 x1 = _mm_load_ps(x1_.data());
        const __m128 x2 = _mm_load_ps(x2_.data());
        const __m128 y1 = _mm_load_ps(y1_.data());
        const __m128 y2 = _mm_load_ps(y2_.data());
        const __m128 y = _mm_sub_ps(_mm_mul_ps(b0g, _mm_sub_ps(x, x2)),
                                    _mm_add_ps(_mm_mul_ps(a1, y1), _mm_mul_ps(a2, y2)));
        _mm_store_ps(x2_.data(), x1);
        _mm_store_ps(x1_.data(), x);
        _mm_store_ps(y2_.data(), y1);
        _mm_store_ps(y1_.data(), y);
        alignas(16) float lanes[4];
        _mm_store_ps(lanes, y);
        float sum = (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
        if constexpr (MaxBands > 4) {
            if (count_ > 4) {
                const __m128 b0g2 = _mm_load_ps(b0g_.data() + 4);
                const __m128 a12 = _mm_load_ps(a1_.data() + 4);
                const __m128 a22 = _mm_load_ps(a2_.data() + 4);
                const __m128 x12 = _mm_load_ps(x1_.data() + 4);
                const __m128 x22 = _mm_load_ps(x2_.data() + 4);
                const __m128 y12 = _mm_load_ps(y1_.data() + 4);
                const __m128 y22 = _mm_load_ps(y2_.data() + 4);
                const __m128 y2nd = _mm_sub_ps(_mm_mul_ps(b0g2, _mm_sub_ps(x, x22)),
                                               _mm_add_ps(_mm_mul_ps(a12, y12), _mm_mul_ps(a22, y22)));
                _mm_store_ps(x2_.data() + 4, x12);
                _mm_store_ps(x1_.data() + 4, x);
                _mm_store_ps(y2_.data() + 4, y12);
                _mm_store_ps(y1_.data() + 4, y2nd);
                alignas(16) float upper[4];
                _mm_store_ps(upper, y2nd);
                sum = sum + ((upper[0] + upper[1]) + (upper[2] + upper[3]));
            }
        }
        return input + mix_ * sum;
#else
        float sum = 0.0f;
        for (int i = 0; i < count_; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const float x = input;
            const float y = b0g_[idx] * (x - x2_[idx]) - a1_[idx] * y1_[idx] - a2_[idx] * y2_[idx];
            x2_[idx] = x1_[idx];
            x1_[idx] = x;
            y2_[idx] = y1_[idx];
            y1_[idx] = y;
            sum += y;
        }
        return input + mix_ * sum;
#endif
    }

    int bandCount() const { return count_; }
    double sampleRate() const { return sampleRate_; }

private:
    // Structure-of-arrays layout so groups of four bands form 16-byte vectors.
    alignas(16) std::array<float, kMaxBands> b0g_{};
    alignas(16) std::array<float, kMaxBands> a1_{};
    alignas(16) std::array<float, kMaxBands> a2_{};
    alignas(16) std::array<float, kMaxBands> x1_{};
    alignas(16) std::array<float, kMaxBands> x2_{};
    alignas(16) std::array<float, kMaxBands> y1_{};
    alignas(16) std::array<float, kMaxBands> y2_{};
    double sampleRate_ = 48000.0;
    int count_ = 0;
    float mix_ = 0.0f;
};

using BodyResonator = BodyResonatorT<4>;

} // namespace proto
