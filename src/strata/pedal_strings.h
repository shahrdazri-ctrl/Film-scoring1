#pragma once

#include "core/dsp_util.h"
#include "core/tuning.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace strata {

// Long wound strings complement the two octaves of sympathetic treble
// resonators. Each round trip contains a fractional tuning delay, a
// dispersive allpass for stiffness and a low-pass bridge termination.
// Feed only the piano bridge into these strings, never the room return.
class PedalStrings {
    // The lowest course stays above 60 Hz in all three tunings.
    // At 192 kHz a full period fits in 3200 samples.
    static constexpr int capacity = 4096;
    struct Allpass {
        float a = 0, memory = 0;
        void tune(double delay) { a = static_cast<float>((1. - delay) / (1. + delay)); }
        float tick(float x) {
            const float out = memory + a * x;
            memory = proto::flushSmall(x - a * out);
            return out;
        }
    };
    struct String {
        std::array<float, capacity> buffer{};
        int delay = 0;
        float open = 0, damped = 0, pan = 0, low = 0;
        Allpass tuning, stiffness;
    };
    std::array<String, 12> strings{};
    int cursor = 0, valid = 0, active = 0, tail = 0, release = 0;
    double rate = 0;
    float smooth = 0, lift = 0, gain = 0, loss = 0, cut = 0, bass = 0;

public:
    void prepare(double sampleRate) {
        rate = sampleRate;
        smooth = static_cast<float>(1. - std::exp(-1. / (.008 * rate)));
        loss = static_cast<float>(1. - std::exp(-proto::kTwoPi * 4619. / rate));
        cut = static_cast<float>(1. - std::exp(-proto::kTwoPi * 248. / rate));
        tail = static_cast<int>(rate * 4.02);
        release = static_cast<int>(rate * .55);
        tune(proto::TuningTable::TwelveTet);
        reset();
    }

    void tune(proto::TuningTable table) {
        for (int i = 0; i < 12; ++i) {
            auto& string = strings[i];
            const double hz = proto::tuningFrequencyHz(table, 36 + i) *
                              std::exp2(3.648 * std::sin(1.6050 + 1.7 * i) / 1200.);
            const double period = rate / hz;
            const double stretch = 0.043995 * period * (1. + .11 * std::sin(1.2038 + .68 * i));
            // Account for the DC group delay of both the low-pass and
            // stiffness filters before splitting off the fractional part.
            const double length = period - stretch - (1. - loss) / loss;
            string.delay = static_cast<int>(length - .5);
            string.tuning.tune(length - string.delay);
            string.stiffness.tune(stretch);
            string.damped = static_cast<float>(std::exp(-6.907755 / (.117 * hz)));
            string.open = static_cast<float>(std::exp(-6.907755 / (1.6080 * hz)));
            string.pan = static_cast<float>(1.1582 * std::sin(2.41 * i + .3));
        }
    }

    void reset() {
        valid = cursor = active = 0;
        bass = lift = gain = 0;
        for (auto& s : strings) s.tuning.memory = s.stiffness.memory = s.low = 0;
    }

    bool playing() const { return active > 0; }

    void add(float* l, float* r, int count, float depth, float sympathy) {
        if (!playing() && (depth == 0.f || sympathy == 0.f)) return;
        if (depth == 0.f) active = std::min(active, release);
        const float target = depth * (2.f - depth);
        const float drive = 0.009266f * sympathy * target;
        for (int frame = 0; frame < count; ++frame) {
            const float x = .5f * (l[frame] + r[frame]);
            if (drive > 0. && std::abs(x) > 1.e-10) active = tail;
            if (!active) continue;
            lift += smooth * (target - lift);
            gain += smooth * (drive - gain);
            bass = proto::flushSmall(bass + cut * (x - bass));
            const float input = gain * (x - bass);
            float mid = 0, side = 0;
            for (auto& s : strings) {
                const float y = valid < s.delay ? 0.f : s.buffer[(cursor - s.delay) & (capacity - 1)];
                const float v = s.stiffness.tick(s.tuning.tick(y));
                s.low = proto::flushSmall(s.low + loss * (v - s.low));
                const float reflection = s.damped + lift * (s.open - s.damped);
                s.buffer[cursor] = input + reflection * s.low;
                mid += s.low;
                side += s.low * s.pan;
            }
            l[frame] += mid + side;
            r[frame] += mid - side;
            cursor = (cursor + 1) & (capacity - 1);
            if (valid < capacity) ++valid;
            if (--active == 0) reset();
        }
    }
};
} // namespace strata
