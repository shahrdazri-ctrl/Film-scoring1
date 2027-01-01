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
        float ring = 1;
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
        float tilt = 1;
        int remaining = 0;
        float contact = 1, releasePole = 0, releaseScale = 1;
        float motion = 0, speed = 0, grainScale = 1, rateScale = 1;
        float scrape = 0, surface = 0, high = 0, low = 0;
        double phase = 0, step = 0;
        proto::SplitMix64 rng;
        Mode modes[count];
        void tune(double hz, double rate) {
            step = proto::kTwoPi * std::min(.45, hz / rate);
            driftRate = static_cast<float>(1. - std::exp(-27. / rate));
            high = static_cast<float>(1. - std::exp(-proto::kTwoPi * 3980. / rate));
            low = static_cast<float>(1. - std::exp(-proto::kTwoPi * 1370. / rate));
            rateScale = static_cast<float>(1. / rate);
            grainScale = static_cast<float>(std::sqrt(rate / 48000.));
            for (int k = 0; k < count; ++k) {
                auto& m = modes[k];
                const double f = hz * (k + 1) * (1. + .00021 * k * k);
                const double angle = proto::kTwoPi * std::min(.45, f / rate);
                const double radius = std::exp(-(10. + k * 9.) / rate);
                const double position = .72 + .46 * std::sin(proto::kPi * point * (k + 1));
                // On lift the string loses the bow's mechanical load.
                // Preserve the modal phase while changing the loss.
                m.ring = static_cast<float>(std::exp(-(1.75 + k * 1.3) / rate) / radius);
                m.c = radius * std::cos(angle);
                m.s = radius * std::sin(angle);
                m.grain = .293 * std::sqrt(1. - radius * radius);
                m.slip = 1.47 * (1. - radius);
                m.gain = position / (k + 1) * std::clamp((.44 - f / rate) / .055, 0., 1.);
            }
        }
        float tick(const float* sine, float target) {
            // With the bow clear, let the existing modal states decay.
            // Controller movements on the next key must not re-bow a tail.
            if (contact < 1.e-7f) {
                float sum = modes[0].tick(0, 0);
                for (int k = 1; k < count; ++k) sum += modes[k].tick(0, 0) * tilt;
                return sum * level;
            }
            const float grain = rng.bipolar();
            if (held) pressure += driftRate * (target - pressure);
            jitter += driftRate * (grain * grainScale - jitter);
            drift += driftRate * (jitter - drift);
            // Slow changes of bow direction briefly reduce the contact
            // pressure and leave a more audible band of rosin noise.
            if (held) motion += speed * rateScale * std::clamp(1.f + 19.f * drift, .62f, 1.48f);
            if (motion >= proto::kTwoPi) motion -= proto::kTwoPi;
            const float stroke = proto::sharedSineLookup(sine, motion);
            const float turn = 1.f - std::min(1.f, 14.f * stroke * stroke);
            phase += step * (1. + .063 * drift + .00059 * stroke * pressure);
            if (phase >= proto::kTwoPi) phase -= proto::kTwoPi;
            const float x = proto::sharedSineLookup(sine, phase);
            const float force = contact * (1.f - .29f * turn + .067f * stroke);
            const float rasp = contact * grain * (.85f + .28f * pressure + .36f * turn);
            // Cosine recurrence avoids an impulse train folding down
            // through the high modes. All modes share one slip phase.
            float previous = 1.f, harmonic = x;
            float sum = modes[0].tick(force * x, rasp);
            tilt = .32f + 1.23f * pressure + .16f * stroke;
            for (int k = 1; k < count; ++k) {
                const float next = 2.f * x * harmonic - previous;
                sum += modes[k].tick(force * (k % 2 ? -next : next), rasp) * tilt;
                previous = harmonic;
                harmonic = next;
            }
            scrape = proto::flushSmall(scrape + high * (rasp - scrape));
            surface = proto::flushSmall(surface + low * (rasp - surface));
            // A band of dry surface noise exists outside the string modes.
            sum += (scrape - surface) * grainScale * (.073f + .067f * turn);
            return sum * level;
        }
        void lift(float velocity) {
            if (!held) return;
            held = false;
            remaining = static_cast<int>(7.5f / rateScale);
            releaseScale = .7f + .73f * velocity;
            releasePole = std::exp(-rateScale * (49.f + 85.f * velocity));
            for (auto& m : modes) {
                m.c *= m.ring;
                m.s *= m.ring;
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
        v->strength = .081f + .105f * velocity;
        v->pan = .22f * std::tanh((key - 60) / 24.f);
        v->rng = proto::SplitMix64(seed ^ (uint64_t(key) << 32));
        v->point = .13f + .038f * v->rng.bipolar();
        // Capture the first slip in the direction of the struck string.
        // An arbitrary full-turn offset can cancel the hammer fundamental
        // for most of a quiet attack. Keep a small variation in contact.
        v->phase = .25 * proto::kPi + .21 * v->rng.bipolar();
        v->motion = proto::kTwoPi * v->rng.unipolar();
        v->speed = 1.83f + .52f * velocity + .43f * v->rng.bipolar();
        v->tune(hz, rate);
    }
    void retune(uint32_t id, double hz, double rate) {
        for (auto& v : strings) if (v.id == id && v.held) v.tune(hz, rate);
    }
    void release(uint32_t id, float lift) {
        for (auto& v : strings) if (v.id == id) v.lift(lift);
    }
    bool playing() const {
        for (const auto& v : strings) if (v.id) return true;
        return false;
    }
    void add(float* l, float* r, int frames, float mix, float pressure, float slew, float damper) {
        const auto* sine = proto::sharedSineTable().data();
        for (auto& v : strings) {
            if (!v.id) continue;
            const float target = v.strength * mix * pressure;
            const float damp = (.089f + .91f * damper * v.releaseScale) * slew;
            for (int i = 0; i < frames; ++i) {
                if (v.held) {
                    v.level += (target - v.level) * slew;
                } else {
                    v.contact = proto::flushSmall(v.contact * v.releasePole);
                    v.level -= damp * v.level;
                    if (--v.remaining == 0 || v.level < 1.e-7f) { v.id = 0; break; }
                }
                const float sample = v.tick(sine, pressure);
                l[i] += sample * (1.f - v.pan);
                r[i] += sample * (1.f + v.pan);
            }
        }
    }
};
} // namespace strata
