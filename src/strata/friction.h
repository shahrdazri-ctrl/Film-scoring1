#pragma once

#include "core/dsp_util.h"
#include <array>
#include <cmath>

namespace strata {

// Bowed piano extension. Broad-band friction continually feeds four narrow
// string modes. Complex state preserves phase and energy across pitch changes.
class Friction {
    struct Mode {
        float re = 0, im = 0, c = 0, s = 0, input = 0;
        float tick(float force) {
            const float next = c * re - s * im + input * force;
            im = s * re + c * im;
            re = next;
            return im;
        }
    };
    struct String {
        uint32_t id = 0;
        bool held = false;
        float level = 0, strength = 0, pan = 0;
        proto::SplitMix64 rng;
        Mode modes[4];
        void tune(double hz, double rate) {
            for (int k = 0; k < 4; ++k) {
                auto& m = modes[k];
                const double f = hz * (k + 1) * (1. + .00021 * k * k);
                const double angle = proto::kTwoPi * std::min(.45, f / rate);
                const double radius = std::exp(-(7. + k * 6.) / rate);
                m.c = radius * std::cos(angle);
                m.s = radius * std::sin(angle);
                m.input = std::sqrt(1. - radius * radius) / (k + 1);
                if (f > .44 * rate) m = {};
            }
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
        for (auto& v : strings) {
            if (!v.id) continue;
            const float target = v.held ? v.strength * mix * pressure : 0.f;
            for (int i = 0; i < frames; ++i) {
                v.level += (target - v.level) * slew;
                if (!v.held && v.level < 1.e-7f) { v.id = 0; break; }
                const float grain = v.rng.bipolar();
                float sum = v.modes[0].tick(grain);
                for (int k = 1; k < 4; ++k) sum += v.modes[k].tick(grain) * (.25f + pressure);
                const float sample = sum * v.level;
                l[i] += sample * (1.f - v.pan);
                r[i] += sample * (1.f + v.pan);
            }
        }
    }
};
} // namespace strata
