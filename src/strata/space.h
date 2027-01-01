#pragma once

#include "strata/controls.h"

#include <memory>

namespace strata {

// Shared stereo insert. prepare() builds the delay lines and interpolation
// kernels. All subsequent calls, including reset(), are allocation-free.
// Use from a single render thread. Input and output are planar, in place.
class Space {
public:
    Space() noexcept;
    ~Space();
    Space(Space&&) noexcept;
    Space& operator=(Space&&) noexcept;

    void prepare(double sampleRate);
    // Discard tails, rewind modulation and snap controls on the next sample.
    void reset() noexcept;
    void process(float* left, float* right, int frames, const Performance& performance,
                 const SpaceParams& params, float outputGain = 1.f) noexcept;
    // True only after input, returns and output have remained negligible
    // longer than the longest supported delay. Independent of master mute.
    bool quiet() const noexcept;
    // Includes drive filters and stereo-linked peak control, even when dry.
    // Offline print options. Set before rendering. Bypass preserves latency.
    void enableGuard(bool enabled);
    float guardReductionDb() const;
    int latencySamples() const noexcept;

    // Rounded index 0..8 selects 1/32, 1/16T, 1/16, 1/8T, 1/8, 1/8D,
    // 1/4, 1/4D, 1/2. Returned duration is in quarter notes.
    static float delayBeats(float division) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace strata
