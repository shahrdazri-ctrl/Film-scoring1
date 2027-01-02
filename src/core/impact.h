#pragma once

#include "core/body_resonator.h"
#include <algorithm>
#include <cmath>

namespace proto {

// A local strike excites short, irregular surface waves in addition to the
// long, tuned modes. A compressing tip drives the surface once coherently,
// then individual fibres lose contact over a longer interval. Only the
// latter is noisy. Both paths pass through the same resonating material.
class Impact {
public:
    void stop() { remaining_ = 0; }
    bool active() const { return remaining_ > 0; }

    void strike(double rate, const BodyResonanceSpec (&bands)[8], double duration,
                double contact, double release, double pressure, double friction,
                uint64_t seed) {
        surface_.prepare(rate);
        surface_.configure(bands, 8, 1.f);
        random_ = SplitMix64(seed);
        remaining_ = std::max(2, static_cast<int>(duration * rate));
        attack_ = std::max(2, static_cast<int>(std::lround(contact * rate)));
        fade_ = std::max(2, static_cast<int>(.009 * rate));
        age_ = 0;
        pressure_ = static_cast<float>(pressure);
        // White-noise density per Hz is inversely proportional to rate.
        brush_ = static_cast<float>(friction * std::sqrt(rate / 48000.));
        loss_ = static_cast<float>(std::exp(-1. / (release * rate)));
    }

    float tick() {
        if (!remaining_) return 0;
        float force = 0;
        float area = 1;
        if (age_ < attack_) {
            area = .5f - .5f * static_cast<float>(std::cos(kTwoPi * age_ / attack_));
            force = pressure_ * area;
            if (2 * age_ >= attack_) area = 1;
        }
        force += area * brush_ * random_.bipolar();
        brush_ *= loss_;
        const float wet = surface_.process(force) - force;
        const float window = remaining_ < fade_ ? static_cast<float>(remaining_) / fade_ : 1.f;
        --remaining_;
        ++age_;
        return wet * window;
    }

private:
    BodyResonatorT<8> surface_{};
    SplitMix64 random_{};
    int remaining_ = 0, attack_ = 1, fade_ = 1, age_ = 0;
    float pressure_ = 0, brush_ = 0, loss_ = 0;
};

} // namespace proto
