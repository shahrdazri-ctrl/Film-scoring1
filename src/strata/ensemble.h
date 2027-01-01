#pragma once

#include "strata/controls.h"

#include <memory>

namespace strata {

// Three independently voiced sections, played from the same note stream.
// Prepare before use. All remaining calls belong to the audio thread and do
// not allocate. Note IDs also seed repeatable differences between attacks.
class Ensemble {
public:
    static constexpr int polyphony = 16;

    Ensemble();
    ~Ensemble();
    Ensemble(Ensemble&&) noexcept;
    Ensemble& operator=(Ensemble&&) noexcept;

    void prepare(double sampleRate);
    void reset();
    bool playing() const noexcept;
    void noteOn(uint32_t id, float frequencyHz, float velocity);
    void noteOff(uint32_t id);
    void retune(uint32_t id, float frequencyHz);
    void renderAdd(float* left, float* right, int frames,
                   const Performance& performance, const EnsembleParams& params);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace strata
