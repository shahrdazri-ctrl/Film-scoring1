#pragma once

#include "strata/controls.h"

#include <memory>

namespace strata {

// Three independently voiced sections, played from the same note stream.
// Prepare before use. All remaining calls belong to the audio thread and do
// not allocate. Take controls each gesture. A shared seating seed gives
// consecutive gestures the same underlying section of players.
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
    void noteOn(uint32_t id, float frequencyHz, float velocity, uint64_t take = 0, uint64_t seating = 0);
    void connect(uint32_t id, float velocity, float semitones);
    void noteOff(uint32_t id);
    // For an ensemble layered over a half-pedalled keyboard. Fully
    // sustained notes remain owned by the instrument until pedal-up.
    void setDamperLoad(float load);
    void retune(uint32_t id, float frequencyHz);
    void renderAdd(float* left, float* right, int frames,
                   const Performance& performance, const EnsembleParams& params);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace strata
