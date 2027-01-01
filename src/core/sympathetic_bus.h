#pragma once

#include "core/tuning.h"

#include <array>
#include <cstddef>

namespace proto {

// Shared sympathetic string bus for the piano.
//
// A bank of tuned, lightly driven string resonators receives the summed dry
// piano signal (mono send) and returns a stereo resonance. Every piano voice
// feeds the same bank, so the cost does not grow with polyphony and notes can
// excite strings that were not struck. With the pedal down the bank is
// undamped (long ring); with the pedal up it is damped (short ring), matching
// the damper state of a real piano. String pitches follow the active tuning
// table at the fixed MIDI range kFirstMidi .. kFirstMidi + kStringCount - 1.
class SympatheticStringBus {
public:
    static constexpr int kStringCount = 24;
    static constexpr int kFirstMidi = 60; // C4 through B5

    void prepare(double sampleRate);
    void reset();
    void setTuningTable(TuningTable table);
    TuningTable tuningTable() const { return tuning_; }
    void setLevel(float level);
    float level() const { return level_; }
    void setPedal(bool down);
    void setDepth(float depth);
    bool pedalDown() const { return pedalDown_; }

    // Adds the bus return into left/right, driven by the average of the dry
    // left/right signal read before the return is added. The caller owns the
    // dry signal in the destination buffers and the bus never allocates.
    void addSamples(float* left, float* right, int frames);

    bool isActive() const { return active_; }
    bool enabled() const { return level_ > 0.0f; }
    int stringCount() const { return kStringCount; }
    double statePeak() const;
    bool isStateFinite() const;
    std::size_t memoryBytes() const { return sizeof(*this); }

private:
    void recomputeCoefficients();

    double sampleRate_ = 48000.0;
    TuningTable tuning_ = TuningTable::TwelveTet;
    float level_ = 1.0f;
    float depth_ = 0;
    bool pedalDown_ = false;
    bool active_ = false;

    std::array<double, kStringCount> frequencyHz_{};
    alignas(32) std::array<double, kStringCount> openA1_{};
    alignas(32) std::array<double, kStringCount> openA2_{};
    alignas(32) std::array<double, kStringCount> openB_{};
    alignas(32) std::array<double, kStringCount> dampA1_{};
    alignas(32) std::array<double, kStringCount> dampA2_{};
    alignas(32) std::array<double, kStringCount> dampB_{};
    alignas(32) std::array<double, kStringCount> y1_{};
    alignas(32) std::array<double, kStringCount> y2_{};
};

} // namespace proto
