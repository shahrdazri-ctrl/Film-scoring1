#pragma once

#include "strata/patch.h"
#include <cstdint>
#include <memory>

namespace strata {

// Single audio-thread owner. Deliver events between render calls at the
// desired sample offsets. Only prepare allocates. render overwrites stereo.
class Instrument {
  public:
    Instrument();
    ~Instrument();
    void prepare(double sampleRate);
    void reset();
    void setPatch(const Patch& patch);
    const Patch& patch() const;
    void set(Param id, float value);
    void setTempo(double bpm);
    void sync(double quarterNotes);
    // Supply an external ID when the host identifies overlapping notes.
    void noteOn(int channel, int key, float velocity, int noteId = -1);
    void noteOff(int channel, int key, int noteId = -1, float lift = .5f);
    void setWheel(float normalized);
    void bend(int channel, float bipolar);
    void pressure(float amount);
    void cc(int channel, int number, int value);
    void allNotesOff();
    void render(float* left, float* right, int frames);
    // Offline print options. Set before rendering. Bypass preserves latency.
    void enableGuard(bool enabled);
    float guardReductionDb() const;
    int latencySamples() const;
    bool idle() const;

  private:
    struct State;
    std::unique_ptr<State> s_;
};

} // namespace strata
