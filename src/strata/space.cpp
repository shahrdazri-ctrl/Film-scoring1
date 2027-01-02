#include "strata/space.h"

#include "core/dsp_util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#if (defined(__SSE2__) || defined(_M_X64)) && !defined(STRATA_SCALAR_ROOM)
#include <emmintrin.h>
#define STRATA_SSE_ROOM
#endif

namespace strata {
namespace {

struct Stereo {
    float l = 0, r = 0;
    Stereo operator+(Stereo x) const { return {l + x.l, r + x.r}; }
    Stereo operator-(Stereo x) const { return {l - x.l, r - x.r}; }
    Stereo operator*(float a) const { return {l * a, r * a}; }
    float peak() const { return std::max(std::abs(l), std::abs(r)); }
};

float clean(float x) { return proto::flushSmall(x); }
Stereo clean(Stereo x) { return {proto::flushSmall(x.l), proto::flushSmall(x.r)}; }

float bounded(float x, float fallback, float high = 1.f) {
    return std::isfinite(x) ? std::clamp(x, 0.f, high) : fallback;
}

float safeInput(float x) {
    return std::isfinite(x) ? std::clamp(x, -32.f, 32.f) : 0.f;
}

float pole(float hz, double rate) {
    return static_cast<float>(1.0 - std::exp(-proto::kTwoPi * hz / rate));
}

// A repeated target must not restart a ramp on a host block boundary.
struct Ramp {
    float value = 0, target = 0, step = 0;
    int remaining = 0;

    void aim(float next, int length) {
        if (!length) {
            value = target = next;
            remaining = 0;
        } else if (next != target) {
            target = next;
            step = (next - value) / length;
            remaining = length;
        }
    }

    float next() {
        if (remaining) value = --remaining ? value + step : target;
        return value;
    }
};

struct LowPass {
    Stereo z;
    Stereo tick(Stereo x, float a) { return z = clean(z + (x - z) * a); }
};

// Trapezoidal state variable filter. g is the prewarped corner frequency.
template<class T>
struct Filter {
    T s1{}, s2{};
    struct Bands { T hp, bp, lp; };

    Bands tick(T x, float g, float k) {
        const T hp = (x - s1 * (k + g) - s2) * (1.f / (1.f + g * (k + g)));
        const T bp = hp * g + s1;
        const T lp = bp * g + s2;
        s1 = clean(bp * 2.f - s1);
        s2 = clean(lp * 2.f - s2);
        return {hp, bp, lp};
    }
};

// Blackman-windowed sinc for 4x resampling. The peak detector uses a
// flatter window to avoid under-reading near Nyquist. Normalize each phase
// at DC to keep the waveshaper quiet on slow signals.
template<int Half>
struct Interpolator {
    static constexpr int taps = Half * 2 + 1;
    std::array<std::array<float, taps>, 4> kernel{};

    enum class Purpose { Interpolate, Decimate, Detect };
    explicit Interpolator(Purpose usage = Purpose::Interpolate) {
        const bool down = usage == Purpose::Decimate;
        if (!down) kernel[0][Half] = 1;
        for (int phase = down ? 0 : 1; phase < 4; ++phase) {
            double sum = 0;
            for (int i = 0; i < taps; ++i) {
                // The integrated waveshaper produces a segment average, so
                // the decimator is centred half an oversampled step early.
                const double x = proto::kPi * (i - Half + .25 * phase - (down ? .125 : 0.));
                const double angle = down ? .92 * x : x;
                const double z = std::min(1., std::abs(x) / (proto::kPi * Half));
                const double window = usage == Purpose::Detect
                    ? (1 - z*z*z*z) * (1 - z*z*z*z)
                    : .42 + .5 * std::cos(proto::kPi * z) + .08 * std::cos(proto::kTwoPi * z);
                const double w = std::sin(angle) / angle * window;
                kernel[phase][i] = static_cast<float>(w);
                sum += w;
            }
            for (float& w : kernel[phase]) w /= static_cast<float>(sum);
        }
    }

    struct History {
        // Mirrored storage gives contiguous samples, newest first.
        std::array<Stereo, 2 * taps> data{};
        int head = 0;
        void push(Stereo x) {
            if (!head) head = taps;
            --head;
            data[head] = data[head + taps] = x;
        }
        Stereo center() const { return data[head + Half]; }
    };

    Stereo dot(const History& h, int phase, bool reverse = false) const {
        if (phase == 0 && !reverse) return h.center();
        Stereo y;
        for (int i = 0; i < taps; ++i)
            y = y + h.data[h.head + i] * kernel[phase][reverse ? taps - 1 - i : i];
        return y;
    }
};

// Oversample only the nonlinear correction. The dry path is a pure delay,
// so no-drive and very light drive keep the top octave intact.
struct Drive {
    static constexpr int latency = 24;
    using FIR = Interpolator<latency / 2>;
    FIR filter, down{FIR::Purpose::Decimate};
    Stereo last{};
    FIR::History input;
    std::array<FIR::History, 4> correction;
    int flush = 0, pending = 0;

    void reset() {
        input = {};
        correction = {};
        last = {};
        flush = pending = 0;
    }

    Stereo tick(Stereo x, float gainSquared) {
        // Flush both finite impulse responses before skipping silence.
        if (x.peak() > 0) pending = 2 * FIR::taps + 2;
        if (!pending) return {};
        --pending;
        input.push(x);
        Stereo y = input.data[input.head + latency];
        if (gainSquared > 0) flush = FIR::taps;
        if (!flush) { last = {}; return y; }
        --flush;
        const float makeup = std::sqrt(1.f + (.115f * .115f) * gainSquared);
        const auto norm = [=](Stereo v) {
            return Stereo{std::sqrt(1.f + gainSquared * v.l * v.l),
                          std::sqrt(1.f + gainSquared * v.r * v.r)};
        };
        Stereo prev = norm(last);
        Stereo delta;
        for (int phase = 0; phase < 4; ++phase) {
            const Stereo u = filter.dot(input, phase);
            const Stereo current = norm(u);
            // First-order antiderivative antialiasing of x/sqrt(1+g²x²).
            // Rationalizing the difference removes the division by x[n]-x[n-1].
            const Stereo sum = u + last;
            correction[phase].push({sum.l * (makeup / (prev.l + current.l) - .5f),
                                    sum.r * (makeup / (prev.r + current.r) - .5f)});
            last = u;
            prev = current;
            delta = delta + down.dot(correction[phase], phase, true);
        }
        return y + delta * .25f;
    }
};

// Delay memory with an O(1) clear. No stale samples can reappear on
// reset, even after changing the delay to a longer setting.
struct Ring {
    std::vector<Stereo> data;
    int index = 0, valid = 0;

    void prepare(int length) { data.resize(length); }
    void reset() { index = valid = 0; }
    Stereo read(int delay) const {
        if (delay > valid) return {};
        const int i = index - delay;
        return data[i < 0 ? i + static_cast<int>(data.size()) : i];
    }
    void push(Stereo x) {
        data[index++] = x;
        if (index == static_cast<int>(data.size())) index = 0;
        valid += valid < static_cast<int>(data.size());
    }
};

// Crossfade stationary read heads. Further edits queue only the newest
// destination. No sudden jumps or pitch dives on tempo and room changes.
struct Heads {
    int from = 0, to = 0, requested = 0, pos = 0, length = 1;
    void aim(int n, bool snap) {
        requested = n;
        if (snap) {
            from = to = n;
            pos = 0;
        }
    }
    float next() {
        if (from == to) {
            if (to == requested) return 0.f;
            to = requested;
            pos = 0;
        }
        if (++pos >= length) {
            from = to;
            return 0.f;
        }
        const float t = static_cast<float>(pos) / length;
        return t * t * (3.f - 2.f * t);
    }
    Stereo read(const Ring& ring, Stereo direct = {}) {
        const float f = next();
        const Stereo a = from ? ring.read(from) : direct;
        if (from == to) return a;
        return a + ((to ? ring.read(to) : direct) - a) * f;
    }
};

struct Echo {
    Ring ring;
    Heads heads;
    LowPass bass, treble;
    float hp = 0, lp = 0;
    Ramp feedback;

    void prepare(double sr) {
        ring.prepare(static_cast<int>(std::ceil(4 * sr)) + 2);
        heads.length = static_cast<int>(.027 * sr);
        hp = pole(135, sr);
        lp = pole(6100, sr);
    }
    void reset() {
        ring.reset();
        bass = treble = {};
    }
    void aim(double sr, float beats, float bpm, float amount, int ramp) {
        const double seconds = 60. * beats / bpm;
        heads.aim(static_cast<int>(std::round(sr * seconds)), !ramp);
        const float cap = static_cast<float>(std::pow(.001, seconds / 24.));
        feedback.aim(std::min(.82f * amount, cap), ramp);
    }

    Stereo tick(Stereo x, float level) {
        const float fb = feedback.next();
        if (!level) {
            reset();
            heads.aim(heads.requested, true);
            return {};
        }
        const Stereo y = heads.read(ring);
        // Rotate the stereo field by 25 degrees. Centred material answers
        // from the left, then crosses on each repeat. Side content survives.
        const Stereo send{.90631f * x.l + .42262f * x.r, .90631f * x.r - .42262f * x.l};
        const Stereo v = send + Stereo{y.r, y.l} * fb;
        const Stereo band = treble.tick(v - bass.tick(v, hp), lp);
        ring.push({band.l / std::sqrt(1.f + band.l * band.l),
                   band.r / std::sqrt(1.f + band.r * band.r)});
        return y * level;
    }
};

// Room changes crossfade the taps inside the feedback network. The
// diffuse field survives edits to size, absorption, predelay and decay.
struct Room {
    using Lines = std::array<float, 16>;
    // Times in seconds at unit scale. Nonuniform gaps decorrelate the modes.
    static constexpr Lines paths{
        .01829f, .02069f, .02411f, .02603f, .02987f, .03253f, .03581f, .03907f,
        .04261f, .04673f, .05021f, .05381f, .05831f, .06347f, .06793f, .07291f};
    static constexpr Lines excitation{1,-1,1,1,-1,1,-1,-1, 1,1,-1,1,-1,-1,1,-1};
    // Equal-energy orthogonal pickups. The projection was fitted on
    // impulses and sustained notes to limit level swings and mono loss.
    // Only readout changes, so the feedback and decay are unaffected.
    static constexpr Lines outL{
        1.218772f, -1.483969f, 1.115981f, -0.852688f,
        0.263360f, -1.351255f, 0.037175f, -0.167860f,
        -0.336647f, -1.045009f, -0.678420f, 0.977230f,
        1.345169f, 1.644175f, 0.380327f, -1.066342f};
    static constexpr Lines outR{
        0.644053f, 0.473403f, -0.334479f, -1.435859f,
        -0.091833f, 1.401318f, 0.523467f, -1.008983f,
        -1.622338f, -0.379714f, 1.307667f, 1.828682f,
        -1.308731f, 0.043018f, 0.414721f, -0.454392f};

    struct Diffuser {
        Ring memory;
        int left = 0, right = 0;
        Stereo tick(Stereo x, float gain) {
            const Stereo old{memory.read(left).l, memory.read(right).r};
            const Stereo v = x + old * gain;
            memory.push(clean(v));
            return old - v * gain;
        }
    };

    Ring pre, early;
    Heads preHeads, sizeHeads;
    std::array<Diffuser, 4> diffusers;
    LowPass bass, treble;
    float hp = 0, lp = 0, shelf = 0;
    std::vector<float> lines;
    int stride = 0, length = 0, write = 0, valid = 0;
    Lines low{}, phase{}, step{}, swing{};
    Ramp brightness, gain;
    std::array<Ramp, 16> feedback{};
    bool active = false;
    int quiet = 0;
    float lastSize = -1, lastDecay = -1;

    void prepare(double sr) {
        pre.prepare(static_cast<int>(.1 * sr) + 2);
        early.prepare(static_cast<int>(.05 * sr) + 2);
        preHeads.length = static_cast<int>(.027 * sr);
        sizeHeads.length = static_cast<int>(.066 * sr);
        constexpr int base[] = {61, 83, 127, 113, 211, 251, 397, 337};
        for (int i = 0; i < 4; ++i) {
            auto& d = diffusers[i];
            d.left = static_cast<int>(std::round(base[2 * i] * sr / 48000));
            d.right = static_cast<int>(std::round(base[2 * i + 1] * sr / 48000));
            d.memory.prepare(std::max(d.left, d.right));
        }
        hp = pole(155, sr);
        lp = pole(10300, sr);
        shelf = pole(3550, sr);
        length = static_cast<int>(std::ceil(.098 * sr)) + 4;
        // Three mirrored samples for a wrap-free cubic read.
        stride = length + 3;
        lines.resize(16 * stride);
        for (int i = 0; i < 16; ++i) {
            step[i] = static_cast<float>((.11 + .0127 * ((7 * i) % 16)) / sr);
            swing[i] = static_cast<float>(sr * (.00013 + .000012 * ((3 * i) % 16)));
        }
    }

    void reset() {
        pre.reset();
        early.reset();
        preHeads.aim(preHeads.requested, true);
        sizeHeads.aim(sizeHeads.requested, true);
        for (auto& d : diffusers) d.memory.reset();
        write = valid = quiet = 0;
        bass = treble = {};
        low.fill(0.f);
        for (int i = 0; i < 16; ++i) phase[i] = std::fmod(.347f + i * .618034f, 1.f);
        active = false;
    }

    void aim(double sr, float size, float decay, float damping, float predelay, int ramp) {
        const float scale = .32f + size;
        preHeads.aim(static_cast<int>(std::round(.1 * sr * predelay)), !ramp || !active);
        sizeHeads.aim(static_cast<int>(std::round(scale * sr)), !ramp || !active);
        brightness.aim(.98f - .91f * damping, ramp);
        if (ramp && size == lastSize && decay == lastDecay) return;
        lastSize = size;
        lastDecay = decay;
        const float rt = .55f * std::pow(20.f, decay);
        float energy = 0;
        for (int i = 0; i < 16; ++i) {
            const float g = std::exp(-6.90775528f * scale * paths[i] / rt);
            energy += g * g;
            feedback[i].aim(g, ramp);
        }
        // Approximate stationary-energy compensation. Extending the decay
        // should not bury a held chord under its own tail.
        gain.aim(std::sqrt(1.f - energy / 16.f), ramp);
    }

    float read(int line, float delay) const {
        const int n = static_cast<int>(delay);
        const float u = delay - n;
        const int start = write - n - 2;
        const float* q = lines.data() + line * stride + (start < 0 ? start + length : start);
        // A head can straddle the freshly reset boundary.
        const float a = valid >= n - 1 ? q[3] : 0.f;
        const float b = valid >= n ? q[2] : 0.f;
        const float c = valid >= n + 1 ? q[1] : 0.f;
        const float d = valid >= n + 2 ? q[0] : 0.f;
        return b + .5f * u * (c - a + u * (2*a - 5*b + 4*c - d + u * (3*(b-c) + d-a)));
    }

    // The general path supports startup and crossfaded delay changes.
    void readMoving(Lines& y, int a, int b, float f, float hf) {
        for (int i = 0; i < 16; ++i) {
            // Smooth periodic modulation without a per-sample sine lookup.
            const float t = std::abs(phase[i] - .5f);
            const float offset = swing[i] * (t * t * (24.f - 32.f * t) - 1.f);
            phase[i] += step[i];
            if (phase[i] >= 1.f)
                phase[i] -= 1.f;
            float s = read(i, paths[i] * a + offset);
            if (a != b)
                s += (read(i, paths[i] * b + offset) - s) * f;
            low[i] = proto::flushSmall(low[i] + shelf * (s - low[i]));
            s = low[i] + hf * (s - low[i]);
            y[i] = s;
        }
    }

#ifdef STRATA_SSE_ROOM
    // Once the circular buffers are full and the room size has settled,
    // four delay paths can share the same interpolation and damping code.
    // Preserve the scalar operation order for feedback and output sums.
    void readSteady(Lines& values, int size, float hf) {
        const auto one = _mm_set1_ps(1.f), half = _mm_set1_ps(.5f);
        const auto mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        for (int i = 0; i < 16; i += 4) {
            const auto position = _mm_loadu_ps(phase.data() + i);
            const auto t = _mm_and_ps(_mm_sub_ps(position, half), mask);
            const auto k = _mm_sub_ps(_mm_set1_ps(24.f), _mm_mul_ps(_mm_set1_ps(32.f), t));
            const auto offset =
                _mm_mul_ps(_mm_loadu_ps(swing.data() + i), _mm_sub_ps(_mm_mul_ps(_mm_mul_ps(t, t), k), one));
            const auto next = _mm_add_ps(position, _mm_loadu_ps(step.data() + i));
            _mm_storeu_ps(phase.data() + i, _mm_sub_ps(next, _mm_and_ps(_mm_cmpge_ps(next, one), one)));
            const auto delay =
                _mm_add_ps(_mm_mul_ps(_mm_loadu_ps(paths.data() + i), _mm_set1_ps(float(size))), offset);
            const auto n = _mm_cvttps_epi32(delay);
            const auto u = _mm_sub_ps(delay, _mm_cvtepi32_ps(n));
            auto start = _mm_sub_epi32(_mm_set1_epi32(write - 2), n);
            start = _mm_add_epi32(start, _mm_and_si128(_mm_srai_epi32(start, 31), _mm_set1_epi32(length)));
            alignas(16) int taps[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(taps), start);
            const auto* p = lines.data() + i * stride;
            // Each window spans four adjacent samples. Transpose so a, b,
            // c, d below have the same meaning as the scalar read() taps.
            auto d = _mm_loadu_ps(p + taps[0]);
            auto c = _mm_loadu_ps(p + stride + taps[1]);
            auto b = _mm_loadu_ps(p + 2 * stride + taps[2]);
            auto a = _mm_loadu_ps(p + 3 * stride + taps[3]);
            _MM_TRANSPOSE4_PS(d, c, b, a);
            const auto cubic = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(3.f), _mm_sub_ps(b, c)), d), a);
            const auto linear = _mm_sub_ps(c, a);
            auto quad = _mm_sub_ps(_mm_add_ps(a, a), _mm_mul_ps(_mm_set1_ps(5.f), b));
            quad = _mm_sub_ps(_mm_add_ps(quad, _mm_mul_ps(_mm_set1_ps(4.f), c)), d);
            const auto inner = _mm_add_ps(linear, _mm_mul_ps(u, _mm_add_ps(quad, _mm_mul_ps(u, cubic))));
            const auto v = _mm_add_ps(b, _mm_mul_ps(_mm_mul_ps(half, u), inner));
            const auto prev = _mm_loadu_ps(low.data() + i);
            auto lp = _mm_add_ps(prev, _mm_mul_ps(_mm_set1_ps(shelf), _mm_sub_ps(v, prev)));
            lp = _mm_andnot_ps(_mm_cmplt_ps(_mm_and_ps(lp, mask), _mm_set1_ps(1.e-20f)), lp);
            _mm_storeu_ps(low.data() + i, lp);
            _mm_storeu_ps(values.data() + i, _mm_add_ps(lp, _mm_mul_ps(_mm_set1_ps(hf), _mm_sub_ps(v, lp))));
        }
    }
#endif

    // Image sources for a 13.6 x 20.7 x 7.3 m stage at unit size.
    // Keep the seven strongest floor, wall and overhead paths per
    // source/receiver pair. Each row holds left-to-left, right-to-left,
    // right-to-right and left-to-right arrivals, in seconds and gain.
    struct Arrival { float seconds, gain; };
    static constexpr Arrival rays[][4]{
        {{0.002766f, 0.15377f}, {0.002889f, 0.03820f}, {0.003072f, 0.15549f}, {0.002454f, 0.04600f}},
        {{0.014356f, 0.11290f}, {0.015521f, 0.03821f}, {0.016480f, 0.05936f}, {0.013582f, 0.04496f}},
        {{0.014736f, 0.13214f}, {0.016564f, 0.01571f}, {0.016576f, 0.10965f}, {0.015182f, 0.02938f}},
        {{0.016020f, 0.07273f}, {0.017245f, 0.02476f}, {0.016743f, 0.12757f}, {0.015527f, 0.02027f}},
        {{0.017511f, 0.05272f}, {0.023851f, 0.04468f}, {0.018352f, 0.07078f}, {0.024965f, 0.04850f}},
        {{0.024521f, 0.07768f}, {0.032852f, 0.02986f}, {0.027788f, 0.04437f}, {0.032810f, 0.03060f}},
        {{0.026990f, 0.04640f}, {0.033562f, 0.01963f}, {0.027862f, 0.06845f}, {0.034108f, 0.02022f}},
    };
    struct Pickup {
        int size = 0;
        int delay[std::size(rays)][4]{};

        Stereo read(const Ring& history, int scale) {
            if (scale != size) {
                size = scale;
                for (size_t i = 0; i < std::size(rays); ++i)
                    for (int j = 0; j < 4; ++j)
                        delay[i][j] = static_cast<int>(size * rays[i][j].seconds);
            }
            Stereo out;
            for (size_t i = 0; i < std::size(rays); ++i) {
                out.l += history.read(delay[i][0]).l * rays[i][0].gain
                       + history.read(delay[i][1]).r * rays[i][1].gain;
                out.r += history.read(delay[i][2]).r * rays[i][2].gain
                       + history.read(delay[i][3]).l * rays[i][3].gain;
            }
            return out;
        }
    } currentPickup, nextPickup;

    Stereo tick(Stereo x, float wet, float earlyLevel, float lateLevel) {
        const float hf = brightness.next();
        const float level = gain.next();
        if (!wet || (!active && !x.peak())) {
            if (active) reset();
            for (auto& g : feedback) g.next();
            return {};
        }
        active = true;
        const Stereo send = treble.tick(x - bass.tick(x, hp), lp);
        Stereo v = preHeads.read(pre, send);
        pre.push(send);
        const float f = sizeHeads.next();
        const int a = sizeHeads.from, b = sizeHeads.to;
        Stereo direct = currentPickup.read(early, a);
        if (a != b) direct = direct + (nextPickup.read(early, b) - direct) * f;
        early.push(v);
        for (int i = 0; i < 4; ++i)
            v = diffusers[i].tick(v, (i % 2) ? -.64f : .69f);

        Lines y;
#ifdef STRATA_SSE_ROOM
        if (valid == length && a == b) readSteady(y, a, hf);
        else
#endif
            readMoving(y, a, b, f, hf);
        Stereo result;
        for (int i = 0; i < 16; ++i) {
            result.l += y[i] * outL[i];
            result.r += y[i] * outR[i];
            y[i] *= feedback[i].next();
        }
        // Orthogonal Hadamard mixing. Normalization is folded into write.
        for (int d = 1; d < 16; d *= 2) {
            for (int j = 0; j < 16; j += 2*d) {
                for (int k = j; k < j + d; ++k) {
                    const float p = y[k], q = y[k + d];
                    y[k] = p + q;
                    y[k + d] = p - q;
                }
            }
        }
        for (int i = 0; i < 16; ++i) {
            const float inject = excitation[i] * ((i % 2) ? v.r : v.l);
            const float sample = proto::flushSmall(y[i] * .25f + inject);
            float* p = lines.data() + i * stride;
            p[write] = sample;
            if (write < 3) p[write + length] = sample;
        }
        if (++write == length) write = 0;
        valid += valid < length;
        const Stereo diffuse = result * (.25f * level);
        const Stereo output = diffuse * lateLevel + direct * earlyLevel;
        // Let empty instances go idle after at least three longest paths
        // below -240 dBFS. A quiet input alone must never truncate a tail.
        if (x.peak() >= 1.e-12f || diffuse.peak() >= 1.e-12f || direct.peak() >= 1.e-12f) quiet = 0;
        else if (++quiet > 3 * length) reset();
        return output;
    }
};

// Linked lookahead limiter. The detector measures four phases. A moving
// minimum holds the requested gain across the interpolation kernel, then
// two boxcar passes soften the attack *before* the transient reaches output.
struct Limiter {
    static constexpr float ceiling = .82224265f; // -1.7 dBFS, with reconstruction margin
    using FIR = Interpolator<20>;
    FIR detector{FIR::Purpose::Detect};
    FIR::History history;
    int hot = 0;
    Ring delay;
    int lookahead = 0;
    float release = 0, gain = 1, minimumGain = 1;
    bool enabled = true;

    struct Entry { uint64_t frame; float gain; };
    std::vector<Entry> queue;
    int first = 0, count = 0;
    uint64_t frame = 0;

    struct Average {
        std::vector<float> values;
        int index = 0;
        double sum = 0;
        void reset() {
            std::fill(values.begin(), values.end(), 1.f);
            sum = static_cast<double>(values.size());
            index = 0;
        }
        float tick(float v) {
            sum += static_cast<double>(v) - values[index];
            values[index] = v;
            if (++index == static_cast<int>(values.size())) index = 0;
            return static_cast<float>(sum / values.size());
        }
    };
    Average attackA, attackB;

    void prepare(double sr, int n) {
        lookahead = n;
        delay.prepare(n);
        // The additional hold covers the gap between sub-bass peaks, so
        // the release does not modulate sustained bass at twice its pitch.
        queue.resize(n + 2 + static_cast<int>(.023 * sr));
        const int attack = std::max(1, (n - FIR::taps + 1) / 2);
        attackA.values.resize(attack);
        attackB.values.resize(attack);
        release = static_cast<float>(1. - std::exp(-1. / (.085 * sr)));
    }
    void reset() {
        delay.reset();
        history = {};
        frame = 0;
        count = first = hot = 0;
        gain = 1.f;
        attackA.reset();
        attackB.reset();
    }

    float minimum(float v) {
        const int size = static_cast<int>(queue.size());
        if (count && frame - queue[first].frame > queue.size() - 2) {
            if (++first == size) first = 0;
            --count;
        }
        while (count) {
            int i = first + count - 1;
            if (i >= size) i -= size;
            if (queue[i].gain < v) break;
            --count;
        }
        int i = first + count;
        if (i >= size) i -= size;
        queue[i] = {frame++, v};
        ++count;
        return queue[first].gain;
    }

    Stereo tick(Stereo x) {
        history.push(x);
        // Each phase has L1 norm < 3. Skip interpolation if *every*
        // sample contributing to all the phases is quiet enough.
        if (x.peak() > ceiling / 3.f) hot = FIR::taps;
        float peak = x.peak();
        if (hot) {
            --hot;
            for (int phase = 1; phase < 4; ++phase)
                peak = std::max(peak, detector.dot(history, phase).peak());
        }
        const float target = minimum(peak > ceiling ? ceiling / peak : 1.f);
        gain = std::min(target, gain + release * (1.f - gain));
        if (target == 1.f && gain > .9999f) gain = 1.f;
        const float smoothed = attackB.tick(attackA.tick(gain));
        const Stereo delayed = delay.read(lookahead);
        delay.push(x);
        if (!enabled) return delayed;
        const float applied = std::min(smoothed, ceiling / std::max(ceiling, delayed.peak()));
        minimumGain = std::min(minimumGain, applied);
        return delayed * applied;
    }
};

float prewarp(float hz, double rate) {
    return static_cast<float>(std::tan(proto::kPi * std::min(.45, hz / rate)));
}

constexpr float butterworth = 1.41421356f;

struct Tone {
    Filter<Stereo> low, dc;
    LowPass bass, tilt, high;
    float dcG = 0, bassPole = 0, tiltPole = 0, highPole = 0;
    Ramp corner, damping, lowMix, weight, timbre, air;

    void prepare(double sr) {
        dcG = prewarp(16, sr);
        bassPole = pole(170, sr);
        tiltPole = pole(1100, sr);
        highPole = pole(5100, sr);
    }
    void reset() {
        low = dc = {};
        bass = tilt = high = {};
    }

    void aim(double sr, const Performance& p, const SpaceParams& params, int ramp) {
        const float ctl = bounded(params.cutoff, 1.f);
        const float q = bounded(params.resonance, 0.f);
        corner.aim(prewarp(40.f * std::pow(500.f, ctl), sr), ramp);
        damping.aim(butterworth * std::pow(.08838835f, q), ramp);
        lowMix.aim(std::clamp((1.f - ctl) * 32.f, 0.f, 1.f), ramp);
        const auto shelf = [](float control) { return bounded(control, .5f) * 8.f - 4.f; };
        weight.aim(proto::dbToLin(shelf(p.weight)) - 1.f, ramp);
        timbre.aim(.5f * shelf(p.timbre) * .11512925f, ramp);
        air.aim(proto::dbToLin(shelf(p.air)) - 1.f, ramp);
    }

    Stereo tick(Stereo x) {
        const Stereo filtered = low.tick(x, corner.next(), damping.next()).lp;
        x = x + (filtered - x) * lowMix.next();
        x = dc.tick(x, dcG, butterworth).hp;
        x = x + bass.tick(x, bassPole) * weight.next();
        x = x + (x - tilt.tick(x, tiltPole) * 2.f) * timbre.next();
        return x + (x - high.tick(x, highPole)) * air.next();
    }
};

struct Image {
    float g = 0;
    Filter<float> mid, sideA, sideB;

    Stereo tick(Stereo x, float width) {
        // A Linkwitz-Riley fourth-order side high-pass. Apply its matched
        // all-pass to mid, preserving phase alignment through the crossover.
        const float m = (x.l + x.r) * .5f;
        const float s = (x.l - x.r) * .5f;
        const float center = m - 2.f * butterworth * mid.tick(m, g, butterworth).bp;
        const float hp = sideA.tick(s, g, butterworth).hp;
        const float sides = width * sideB.tick(hp, g, butterworth).hp;
        return {center + sides, center - sides};
    }
};

} // namespace

struct Space::State {
    double sr;
    int latency;
    int silent = 0;
    bool initial = true;
    Drive drive;
    Echo echo;
    Room room;
    Tone tone;
    Image image;
    Limiter limiter;
    Ramp driveAmount, repeats, dry, wet, width, output, early, late;

    explicit State(double rate) : sr(rate), latency(static_cast<int>(std::round(sr * .002))) {
        room.prepare(sr);
        echo.prepare(sr);
        tone.prepare(sr);
        limiter.prepare(sr, latency - Drive::latency);
        reset();
    }

    void reset() {
        drive.reset();
        echo.reset();
        room.reset();
        tone.reset();
        image = {};
        image.g = prewarp(120, sr);
        limiter.reset();
        silent = 0;
        initial = true;
    }

    void aim(const Performance& p, const SpaceParams& params, float outputGain) {
        const int ramp = initial ? 0 : static_cast<int>(sr * .014);
        initial = false;
        const float depth = bounded(p.space, .5f);
        const float scale = depth <= .5f ? depth * 2.f : 1.f + (depth - .5f) * 1.4f;
        const float mix = std::min(1.f, bounded(params.mix, .25f) * scale);
        wet.aim(mix, ramp);
        dry.aim(std::sqrt(1.f - mix * mix) * 2.f * bounded(params.direct, .5f), ramp);
        early.aim(2.f * bounded(params.early, .5f), ramp);
        late.aim(2.f * bounded(params.late, .5f), ramp);
        repeats.aim(.75f * std::min(1.f, bounded(params.echo, 0.f) * scale), ramp);
        const float w = bounded(p.width, .5f);
        width.aim(w <= .5f ? w * 2.f : 1.f + (w - .5f) * 1.2f, ramp);
        const float amount = std::pow(19.f, bounded(params.drive, 0.f)) - 1.f;
        driveAmount.aim(amount, ramp);
        output.aim(bounded(outputGain, 1.f, 2.f), ramp);

        tone.aim(sr, p, params, ramp);
        room.aim(sr, bounded(params.size, .6f), bounded(params.decay, .5f),
                 bounded(params.damping, .5f), bounded(params.predelay, .25f), ramp);
        const float bpm = std::max(30.f, bounded(p.bpm, 100.f, 300.f));
        echo.aim(sr, Space::delayBeats(params.division), bpm,
                 bounded(params.feedback, .35f), ramp);
    }

    Stereo tick(Stereo x) {
        const float amount = driveAmount.next();
        const Stereo source = tone.tick(drive.tick(x, amount * amount));
        const Stereo answer = echo.tick(source, repeats.next());
        const float mix = wet.next();
        const Stereo ambience = room.tick(source + answer * .5f, mix, early.next(), late.next());
        const Stereo bus = (source + answer) * dry.next() + ambience * mix;
        const Stereo result = limiter.tick(image.tick(bus, width.next()) * output.next());
        // Count quiet frames before output gain. A mute must not discard
        // delayed notes that could become audible after raising the fader.
        if (source.peak() > 1.e-10f || answer.peak() > 1.e-10f ||
            ambience.peak() > 1.e-10f || result.peak() > 1.e-10f)
            silent = 0;
        else if (silent < 1000000) ++silent;
        return result;
    }
};

Space::Space() noexcept = default;
Space::~Space() = default;
Space::Space(Space&&) noexcept = default;
Space& Space::operator=(Space&&) noexcept = default;

void Space::prepare(double sampleRate) {
    const double sr = std::isfinite(sampleRate) ? std::clamp(sampleRate, 32000., 192000.) : 48000.;
    state_ = std::make_unique<State>(sr);
}

void Space::reset() noexcept {
    if (state_) state_->reset();
}

bool Space::quiet() const noexcept {
    return !state_ || state_->silent >= 4.25 * state_->sr;
}

float Space::delayBeats(float division) noexcept {
    constexpr float values[] = {.125f, 1.f/6.f, .25f, 1.f/3.f, .5f, .75f, 1.f, 1.5f, 2.f};
    return values[static_cast<int>(bounded(division, .5f) * 8.f + .5f)];
}

void Space::enableGuard(bool enabled) {
    state_->limiter.enabled = enabled;
    state_->limiter.minimumGain = 1;
}

float Space::guardReductionDb() const {
    return -20.f * std::log10(state_->limiter.minimumGain);
}

int Space::latencySamples() const noexcept { return state_ ? state_->latency : 0; }

void Space::process(float* left, float* right, int frames, const Performance& p,
                    const SpaceParams& params, float outputGain) noexcept {
    if (!state_ || !left || !right || frames <= 0) return;
    state_->aim(p, params, outputGain);
    for (int i = 0; i < frames; ++i) {
        const Stereo y = state_->tick({safeInput(left[i]), safeInput(right[i])});
        left[i] = y.l;
        right[i] = y.r;
    }
}

} // namespace strata
