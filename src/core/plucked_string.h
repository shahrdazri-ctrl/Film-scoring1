#pragma once

#include "core/body_resonator.h"
#include "core/dsp_util.h"
#include "core/impact.h"
#include "core/poly_instrument.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace proto {

enum class PluckTouch { Finger, Nail, Muted };

struct PluckedStringParams {
    float damping = 0.55f;      // 0 = bright/long highs, 1 = mellow/fast high decay
    float pluckPosition = 0.21f; // 0.05..0.5 of speaking length
    float decayScale = 1.0f;    // multiplier on pitch-dependent T60 design
    float outputLevel = 0.55f;
    // P1 voicing (neutral defaults preserve the original sound):
    float pickNoiseMix = 1.0f;   // 1 = original noise excitation; <1 blends a pluck pulse
    float pickToneScale = 1.0f;  // pick/excitation brightness scale, independent of damping
    double pickWidth = 0.015;    // pick width as a fraction of the string period
    float bodyMix = 0.17f;
    float bodyScale = 1.0f;
    float stereoSpread = 0.0f;   // 0 = original pan; >0 widens pan spread
    double releaseSeconds = 0.035;
    float pickTransient = -1.f;  // negative links direct pick to loop excitation
    bool displacement = false; // launch a deflected string and a second polarization
    PluckTouch touch = PluckTouch::Finger;
    uint64_t strikeSeed = 0; // zero uses the owning note ID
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
// band-limited, windowed comb-shaped noise burst, plus a short direct pick/
// finger transient. A driven wooden body resonator colours the output, a
// velocity-dependent damping law opens the tone for harder plucks, and a
// short tension-modulation glide starts slightly sharp and settles to pitch.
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
    double targetPitchRatio() const { return targetPitchRatio_; }
    bool tensionGlideActive() const { return !cleanProbe_ && pitchGlideElapsed_ < pitchGlideTotal_; }

    // Diagnostic clean-path probe: drives a pure sine into the same delay,
    // all-pass fractional delay, damping filter and loop-gain path as normal
    // plucks. Noise excitation, pick transient, body colour, tension glide and
    // stereo panning are bypassed; both output channels receive the loop's raw
    // sample at equal gain.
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

    float filterReturn(float raw, float& history);
    float dispersion_ = 0, dispersionState_ = 0;
    std::array<float, 6> bridge_{};
    float bridgeForce(float current);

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
    float excNoiseLpState_ = 0.0f;
    float excNoiseLpCoeff_ = 1.0f;
    float excNoiseMix_ = 1.0f;
    double excPulseSamples_ = 1;
    float combFraction_ = 0, previousTap_ = 0;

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
    double targetPitchRatio_ = 1.0;
    double dampingParam_ = 0.55;
    double baseFrequencyHz_ = 0.0;
    double baseDampingCoeff_ = 0.2;
    double pitchGlideDrop_ = 0.0;
    int pitchGlideElapsed_ = 0;
    int pitchGlideTotal_ = 1;

    // Driven wooden body resonances (main path only).
    using Plate = BodyResonatorT<8>;
    Plate body_{};
    Impact contactWaves_{};
    float releaseState_ = 0, releaseRate_ = 0;
    float muteDrive_ = 0;
    uint64_t muteSeed_ = 0;

    // Direct pick/finger transient noise.
    bool pickNoiseActive_ = false;
    float pickGain_ = 0.0f;
    float pickEnv_ = 0.0f;
    float pickDecay_ = 1.0f;
    float pickLp1_ = 0.0f;
    float pickLp2_ = 0.0f;
    float pickA1_ = 0.0f;
    float pickA2_ = 0.0f;
    int pickAttackRemaining_ = 0;
    int pickAttackTotal_ = 1;

    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    // Dry stereo radiation: a high-passed string/body component with opposite
    // sign in L and R. The mono sum is unchanged; stereoSpread = 0 disables it.
    float radSideGain_ = 0.0f;
    float radHpCoeff_ = 1.0f;
    float radHpState_ = 0.0f;

    // The bridge transmits the second plane of motion more weakly and
    // with a slightly different effective length. Rotation keeps amplitude
    // and phase continuous on a bend, including the decaying high modes.
    struct Polarization {
        double x = 0, y = 0, c = 0, s = 0;
        float weight = 0;
        float tick() {
            const double next = c*x - s*y;
            y = s*x + c*y;
            x = next;
            return static_cast<float>(y) * weight;
        }
    };
    std::array<Polarization, 3> cross_{};
    bool displacement_ = false;
    void tuneCross(double hz);
    float radiation(float& main, float hp, float amount);
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;
    SplitMix64 rng_{}, contact_{};
    float contactBlend_ = 0.f;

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
