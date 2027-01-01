#pragma once

#include "strata/controls.h"
#include <memory>

namespace strata {

// Stereo granulation of the live layer sum. The circular history contains only
// sound synthesized during this performance. No file, audio input or capture
// data is needed to recall a patch. Single audio-thread owner after prepare.
class Grains {
  public:
    Grains();
    ~Grains();
    void prepare(double rate);
    void reset() noexcept;
    void process(float* left, float* right, int frames, const GrainParams& p) noexcept;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace strata
