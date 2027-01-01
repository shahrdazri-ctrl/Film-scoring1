#pragma once

#include "core/dsp_util.h"
#include "core/sine_table.h"
#include <array>
#include <cmath>

namespace strata {

// A periodically slipping bow drives the stiff piano string. Each mode
// sees a coherent force at the played pitch plus an uncorrelated rosin
// component. The two inputs require different sample-rate compensation.
class Friction {
    static constexpr int count = 8;
    struct Mode {
        float re = 0, im = 0, c = 0, s = 0, grain = 0, slip = 0, gain = 0;
        float tick(float force, float roughness) {
            const float next = c * re - s * im + slip * force + grain * roughness;
            im = s * re + c * im;
            re = next;
            return im * gain;
        }
    };
    struct String {
        uint32_t id = 0;
        bool held = false;
        float level = 0, strength = 0, pan = 0, point = 0;
        float pressure = 0, jitter = 0, drift = 0, driftRate = 0;
        double phase = 0, step = 0;
        proto::SplitMix64 rng;
        Mode modes[count];
        void tune(double hz, double rate) {
            step = proto::kTwoPi * std::min(.45, hz / rate);
            driftRate = static_cast<float>(1. - std::exp(-27. / rate));
            for (int k = 0; k < count; ++k) {
                auto& m = modes[k];
                const double f = hz * (k + 1) * (1. + .00021 * k * k);
                const double angle = proto::kTwoPi * std::min(.45, f / rate);
                const double radius = std::exp(-(10. + k * 9.) / rate);
                const double position = .72 + .46 * std::sin(proto::kPi * point * (k + 1));
                m.c = radius * std::cos(angle);
                m.s = radius * std::sin(angle);
                m.grain = .58 * std::sqrt(1. - radius * radius);
                m.slip = 1.47 * (1. - radius);
                m.gain = position / (k + 1) * std::clamp((.44 - f / rate) / .055, 0., 1.);
            }
        }
        float tick(const float* sine, float target) {
            const float grain = rng.bipolar();
            pressure += driftRate * (target - pressure);
            jitter += driftRate * (grain - jitter);
            drift += driftRate * (jitter - drift);
            phase += step * (1. + .09 * drift);
            if (phase >= proto::kTwoPi) phase -= proto::kTwoPi;
            // Cosine recurrence avoids an impulse train folding down
            // through the high modes. All modes share one slip phase.
            const float x = proto::sharedSineLookup(sine, phase);
            float previous = 1.f, harmonic = x;
            float sum = modes[0].tick(x, grain);
            for (int k = 1; k < count; ++k) {
                const float next = 2.f * x * harmonic - previous;
                const float force = k % 2 ? -next : next;
                sum += modes[k].tick(force, grain) * (.31f + 1.14f * pressure);
                previous = harmonic;
                harmonic = next;
            }
            return sum * level;
        }
    };
    std::array<String, 16> strings;
public:
    void start(uint32_t id, uint64_t seed, int key, double hz, double rate, float velocity) {
        auto* v = &strings.front();
        for (auto& other : strings) {
            if (!other.id) { v = &other; break; }
            if (other.level < v->level) v = &other;
        }
        *v = String();
        v->id = id;
        v->held = true;
        v->strength = .10f + .07f * velocity;
        v->pan = .22f * std::tanh((key - 60) / 24.f);
        v->rng = proto::SplitMix64(seed ^ (uint64_t(key) << 32));
        v->point = .13f + .047f * v->rng.bipolar();
        v->phase = proto::kTwoPi * v->rng.unipolar();
        v->tune(hz, rate);
    }
    void retune(uint32_t id, double hz, double rate) {
        for (auto& v : strings) if (v.id == id) v.tune(hz, rate);
    }
    void release(uint32_t id) {
        for (auto& v : strings) if (v.id == id) v.held = false;
    }
    bool playing() const {
        for (const auto& v : strings) if (v.id) return true;
        return false;
    }
    void add(float* l, float* r, int frames, float mix, float pressure, float slew) {
        const auto* sine = proto::sharedSineTable().data();
        for (auto& v : strings) {
            if (!v.id) continue;
            const float target = v.held ? v.strength * mix * pressure : 0.f;
            for (int i = 0; i < frames; ++i) {
                v.level += (target - v.level) * slew;
                if (!v.held && v.level < 1.e-7f) { v.id = 0; break; }
                const float sample = v.tick(sine, pressure);
                l[i] += sample * (1.f - v.pan);
                r[i] += sample * (1.f + v.pan);
            }
        }
    }
};
} // namespace strata
