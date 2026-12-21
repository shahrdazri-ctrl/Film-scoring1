#pragma once

#include "core/dsp_util.h"
#include "core/poly_instrument.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace proto {

struct PluckedStringParams {
    float damping = 0.55f;      // 0 = bright/long highs, 1 = mellow/fast high decay
    float pluckPosition = 0.21f; // 0.05..0.5 of speaking length
    float decayScale = 1.0f;    // multiplier on pitch-dependent T60 design
    float outputLevel = 0.55f;
};

// Small float buffer whose copy assignment keeps an already-reserved capacity,
// so ghost voice copies do not allocate in the render path. std::vector copy
// assignment is not required by the standard to preserve capacity.
class ReusableFloatBuffer {
public:
    ReusableFloatBuffer() = default;
    ReusableFloatBuffer(const ReusableFloatBuffer& other) : data_(other.data_) {}
    ReusableFloatBuffer(ReusableFloatBuffer&&) noexcept = default;
    ReusableFloatBuffer& operator=(const ReusableFloatBuffer& other) {
        if (this != &other) {
            data_.resize(other.data_.size());
            std::copy(other.data_.begin(), other.data_.end(), data_.begin());
        }
        return *this;
    }
    ReusableFloatBuffer& operator=(ReusableFloatBuffer&&) noexcept = default;

    void assign(std::size_t count, float value) { data_.assign(count, value); }
    void resize(std::size_t count) { data_.resize(count); }
    void clear() { data_.clear(); }
    std::size_t size() const { return data_.size(); }
    std::size_t capacity() const { return data_.capacity(); }
    float* begin() { return data_.data(); }
    const float* begin() const { return data_.data(); }
    float* end() { return data_.data() + data_.size(); }
    const float* end() const { return data_.data() + data_.size(); }
    float* data() { return data_.data(); }
    const float* data() const { return data_.data(); }
    float& operator[](std::size_t i) { return data_[i]; }
    const float& operator[](std::size_t i) const { return data_[i]; }

private:
    std::vector<float> data_;
};

// Waveguide plucked-string voice. A fractional-delay loop is excited by a
// deterministic comb-shaped noise burst. Loop delay is phase-calibrated at
// note-on so the fundamental lands on the target pitch even with the damping
// filter and first-order all-pass fractional-delay interpolation included.
class PluckedStringVoice {
public:
    PluckedStringVoice() = default;

    void prepare(double sampleRate);
    // pitchRatio is an absolute frequency multiplier on top of midiToHz(midi);
    // it is clamped so the loop period fits the retained ring and stays below
    // 0.4 * sampleRate.
    void start(uint64_t noteId, int midi, float velocity, const PluckedStringParams& params,
               double pitchRatio = 1.0);
    void release();
    void beginFadeOut(int fadeSamples);
    // Live pitch change on an active voice (table retune or per-note bend).
    // Recalibrates the loop and grows the active ring within retained capacity.
    void setPitchRatio(double pitchRatio);
    double pitchRatio() const { return pitchRatio_; }

    // Diagnostic clean-path probe: drives a pure sine into the same delay,
    // all-pass fractional delay, damping filter and loop-gain path as normal
    // plucks. Noise excitation and stereo panning are bypassed; both output
    // channels receive the loop's raw sample at equal gain.
    void startCleanPathProbe(double frequencyHz, double targetAmplitude, double t60Seconds,
                             const PluckedStringParams& params);
    bool isCleanPathProbe() const { return cleanProbe_; }

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return midi_; }
    uint64_t ageSamples() const { return ageSamples_; }
    float stealScore() const;

    void addSamples(float* left, float* right, int frames);

    // Diagnostics.
    double loopDelaySamples() const { return delaySamples_; }
    double loopGain() const { return loopGain_; }
    double fundamentalT60Design() const { return t60_; }
    int bufferSize() const { return bufferSize_; }
    int maxBufferSize() const { return maxBufferSize_; }
    std::size_t memoryBytes() const;

private:
    static int nextPowerOfTwo(int value);
    void calibrateLoop(double f0, double dampingCoeff, double t60Target);
    double dampingForLoop(double f0, double dampingParam, double t60Target) const;

    double sampleRate_ = 48000.0;
    int bufferSize_ = 8192;
    int bufferMask_ = 8191;
    int maxBufferSize_ = 8192;
    ReusableFloatBuffer buffer_{};
    int writePos_ = 0;

    ReusableFloatBuffer excBuffer_{}; // retained capacity for deterministic note starts
    int excRingLength_ = 1;
    int excNear_ = 0;
    int excFar_ = 1;
    int excPos_ = 0;
    int excNoiseSamples_ = 0;
    int excTotalSamples_ = 0;

    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;
    bool active_ = false;
    bool releasing_ = false;

    float loopGain_ = 0.99f;
    double delaySamples_ = 100.0;
    int delayInt_ = 100;
    float delayFrac_ = 0.0f;
    float allpassCoeff_ = 0.0f;
    float prevApY_ = 0.0f;
    float dampingCoeff_ = 0.2f;
    float prevRaw_ = 0.0f;
    float excGain_ = 0.0f;
    double t60_ = 4.0;
    double pitchRatio_ = 1.0;
    double dampingParam_ = 0.55;

    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;
    SplitMix64 rng_{};

    bool cleanProbe_ = false;
    double probeFrequencyHz_ = 1000.0;
    double probeDriveAmp_ = 0.0;
    double probePhase_ = 0.0;
    float probeRampGain_ = 0.0f;
    float probeRampInc_ = 0.0f;

    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

using PluckedStringInstrument = PolyInstrument<PluckedStringVoice, PluckedStringParams, 8>;

} // namespace proto
