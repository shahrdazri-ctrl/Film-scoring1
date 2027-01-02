#pragma once

#include "core/dsp_util.h"
#include <array>
#include <cmath>

namespace strata {

// Shared under-lid paths. The bridge moves a single case, even when
// several keys are down. Eight short paths feed different microphone
// positions. A lossy scattering junction redistributes reflected pressure
// between paths. Path lengths and losses stay fixed under MIDI pitch bend.
class Cabinet {
    static constexpr int capacity = 2048;
    struct Path {
        std::array<float, capacity> line{};
        int length = 0;
        float returnGain = 0, low = 0;
    };
    std::array<Path, 8> paths{};
    int cursor = 0, valid = 0, active = 0, tail = 0;
    float air = 0, rumble = 0, floor = 0;

public:
    void prepare(double rate) {
        // Effective distances in metres, including edge reflections.
        // Tuned together with the pickups for a smooth mono response.
        // At 192 kHz the longest delay uses 1494 of the 2048 samples.
        constexpr double lengths[]{0.5060, 0.7473, 0.7497, 1.4986, 2.0285, 2.0228, 2.6683, 2.2535};
        for (int i = 0; i < 8; ++i) {
            const double seconds = lengths[i] / 343.;
            auto& path = paths[i];
            path.length = static_cast<int>(std::lround(rate * seconds));
            path.returnGain = static_cast<float>(std::exp(-6.907755 * seconds / .052));
        }
        air = static_cast<float>(1. - std::exp(-proto::kTwoPi * 3908. / rate));
        rumble = static_cast<float>(1. - std::exp(-proto::kTwoPi * 118. / rate));
        tail = static_cast<int>(rate * .47);
        reset();
    }

    void reset() {
        cursor = valid = active = 0;
        floor = 0;
        for (auto& path : paths) path.low = 0;
    }

    bool playing() const { return active > 0; }

    void add(float* l, float* r, int count) {
        for (int frame = 0; frame < count; ++frame) {
            const float bridge = .5f * (l[frame] + r[frame]);
            if (std::abs(bridge) > 1.e-12f) active = tail;
            if (!active) continue;
            floor = proto::flushSmall(floor + rumble * (bridge - floor));
            const float strike = (bridge - floor) * .35355339f;
            float wave[8], total = 0;
            for (int i = 0; i < 8; ++i) {
                auto& p = paths[i];
                const float y = valid < p.length ? 0.f : p.line[(cursor - p.length) & (capacity - 1)];
                p.low = proto::flushSmall(p.low + air * (y - p.low));
                wave[i] = p.returnGain * (.32f * y + .68f * p.low);
                total += wave[i];
            }
            // Householder junction. The signed source/pickup vectors
            // are mutually orthogonal to keep the direct attack clear.
            constexpr float drive[]{1,1,-1,-1,-1,1,1,-1};
            for (int i = 0; i < 8; ++i)
                paths[i].line[cursor] = .25f * total - wave[i] + drive[i] * strike;
            cursor = (cursor + 1) & (capacity - 1);
            if (valid < capacity) ++valid;
            const float front = wave[0] + wave[1] + wave[2] + wave[3];
            const float back = wave[4] + wave[5] + wave[6] + wave[7];
            const float side = wave[0] - wave[1] + wave[2] - wave[3]
                             + wave[4] - wave[5] + wave[6] - wave[7];
            const float center = 0.0541f * (front - back);
            l[frame] = .97f * l[frame] + center + 0.2950f * side;
            r[frame] = .97f * r[frame] + center - 0.2950f * side;
            if (--active == 0) reset();
        }
    }
};
} // namespace strata
