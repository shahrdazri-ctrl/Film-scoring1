#pragma once

#include "core/dsp_util.h"

#include <array>
#include <cstddef>
#include <vector>

namespace proto {

// Parameters for the 16-line feedback-delay-network reverb. All time constants
// are independent of sample rate once prepared.
struct ReverbConfig {
    std::array<int, 16> baseDelays{
        1553, 1789, 1999, 2153, 2339, 2503, 2711, 2861,
        3067, 3253, 3469, 3659, 3863, 4091, 4327, 4519}; // prime samples at 48 kHz
    float rt60 = 3.0f;                // seconds
    float size = 1.0f;                // 0.2..1.35 multiplier on line lengths
    float damping = 0.42f;            // 0 = bright, 1 = dark (high-frequency loss)
    float preDelaySeconds = 0.022f;
    float diffusion = 0.65f;          // input all-pass strength 0..0.9
    float modulationDepthMs = 0.40f;  // slow delay modulation depth
    float modulationRateHz = 0.23f;   // base rate; lines use slightly different rates
    float lowCutHz = 110.0f;          // input high-pass corner
    float inputGain = 0.25f;
    float outputGain = 1.0f;
    // Procedural early reflections and stereo input. The neutral defaults
    // (0 / 0 / false) select the bit-exact legacy FDN path for A/B tests.
    float earlyLevel = 0.0f;   // 0 disables the early-reflection path
    int earlyPattern = 0;      // 0 = none, 1 = short room, 2 = sparse hall, 3 = dense plate
    bool stereoInput = false;  // inject mid/side rows to keep source direction
    // Stereo input uses a bounded side pre-delay ring: preDelaySeconds is
    // clamped to 0.04 s when stereoInput is true so mid and side stay aligned.
    // Mono input (stereoInput false) keeps the full 0..0.19 s pre-delay range.
    // Note: custom baseDelays are clamped in prepare()/configureDerived() so
    // the effective delay (base plus LFO swing) stays in [2, stride-2] for the
    // current sample rate, size, and modulation depth.
};

ReverbConfig makeRoomConfig();
ReverbConfig makeHallConfig();
ReverbConfig makePlateConfig();

// Clamps every reverb parameter, including base delays for the given delay
// geometry, to the ranges used by FdnReverb16::configureDerived(). Non-finite
// scalar values fall back to ReverbConfig defaults. Pure and idempotent.
ReverbConfig clampReverbConfig(const ReverbConfig& config, double sampleRate = 48000.0, int stride = 8192);

// 16-line feedback-delay-network algorithmic reverb. No convolution and no
// stored impulse responses.
//
// Signal flow per sample:
//   mono input sum -> pre-delay -> one-pole high-pass -> 4 all-pass diffusers
//   -> orthogonally signed injection -> 16 delay lines with slow LFO
//   modulation -> per-line damping -> Householder feedback (y - sum/8)
//   -> line T60 gains -> orthogonally signed stereo wet output.
class FdnReverb16 {
public:
    FdnReverb16() = default;

    void prepare(double sampleRate);
    // Sets the reverb config and clears state. restartFadeSeconds > 0 fades the
    // FDN input in from zero after the clear, so a config swap under a running
    // signal does not inject a broadband restart transient (the pre-delay and
    // line buffers start from zero). Default 0 keeps the raw clear behavior.
    void setConfig(const ReverbConfig& config, float restartFadeSeconds = 0.0f);
    const ReverbConfig& config() const { return config_; }
    // Clamps a config for this reverb's prepared sample rate and stride.
    ReverbConfig normalizedConfig(const ReverbConfig& config) const {
        return clampReverbConfig(config, sampleRate_, stride_);
    }
    void reset();

    // Adds wet reverb into wetL/wetR (caller zeroes them first). Inputs may be
    // null to process silence.
    void addSamples(const float* inL, const float* inR, float* wetL, float* wetR, int frames);

    double sampleRate() const { return sampleRate_; }
    double lineBaseDelaySamples(int line) const;
    double lineT60Gain(int line) const;
    float statePeak() const;
    bool isStateFinite() const;
    int lineBufferStride() const { return stride_; }
    // Heap bytes owned by this reverb (line, pre-delay, and all-pass buffers).
    std::size_t memoryBytes() const;

private:
    struct EarlyTap {
        int delaySamples = 0;
        float gainL = 0.0f;
        float gainR = 0.0f;
        float sideL = 0.0f;
        float sideR = 0.0f;
    };
    void configureDerived();
    void clearState();
    void addSamplesLegacy(const float* inL, const float* inR, float* wetL, float* wetR, int frames);

    double sampleRate_ = 48000.0;
    ReverbConfig config_{};
    bool prepared_ = false;

    int stride_ = 8192;
    std::vector<float> lineBuf_{};
    std::array<double, 16> baseDelaySamples_{};
    std::array<float, 16> baseDelayFloat_{}; // cached float form of baseDelaySamples_
    std::array<float, 16> lineGain_{};
    std::array<float, 16> dampCoeff_{};
    std::array<float, 16> dampState_{};
    std::array<float, 16> rawRead_{};
    std::array<float, 16> fb_{};
    std::array<float, 16> lfoDepth_{};
    std::array<float, 16> lfoInc_{};
    std::array<float, 16> lfoPhase_{};
    int writeIndex_ = 0;

    std::vector<float> preRing_{};
    int preSize_ = 1;
    int prePos_ = 0;
    int preDelaySamples_ = 0;
    float hpState_ = 0.0f;
    float hpCoeff_ = 0.0f;

    std::array<std::vector<float>, 4> apBuf_{};
    std::array<int, 4> apLen_{};
    std::array<int, 4> apPos_{};
    std::array<float, 4> apG_{};

    std::array<float, 2048> sineTable_{};
    int inputFadeRemaining_ = 0;
    int inputFadeTotal_ = 1;

    // Stereo pre-delay / high-pass side state (used when stereoInput is true;
    // sized for the 0.04 s stereo pre-delay limit, see ReverbConfig).
    std::vector<float> preSideRing_{};
    int preSideSize_ = 1;
    int preSidePos_ = 0;
    int preSideDelaySamples_ = 0;
    float hpSideState_ = 0.0f;

    // Procedural early reflections.
    std::vector<float> earlyMid_{};
    std::vector<float> earlySide_{};
    int earlySize_ = 1;
    int earlyPos_ = 0;
    std::array<EarlyTap, 16> earlyTaps_{};
    int earlyTapCount_ = 0;
    float earlyLevel_ = 0.0f;
};

} // namespace proto
