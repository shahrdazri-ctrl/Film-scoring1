#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace proto {

// Shared master output stage. Disabled by default so every legacy preset keeps
// the original bit-exact dry + wet sum. When enabled the signal path is:
//   DC high-pass -> low shelf -> mid bell -> high shelf -> stereo-linked glue
//   compressor -> mono bass crossover (4th-order high-pass on the side channel)
//   -> look-ahead true-peak limiter -> output trim.
struct MasterChainConfig {
    bool enabled = false;

    float highPassHz = 24.0f;

    float lowShelfHz = 110.0f;
    float lowShelfGainDb = 0.0f;
    float midHz = 350.0f;
    float midQ = 0.9f;
    float midGainDb = 0.0f;
    float highShelfHz = 8500.0f;
    float highShelfGainDb = 0.0f;

    bool compressorEnabled = false;
    float compressorThresholdDb = -16.0f;
    float compressorRatio = 2.0f;
    float compressorAttackMs = 20.0f;
    float compressorReleaseMs = 180.0f;
    float compressorKneeDb = 6.0f;
    float compressorMakeupDb = 0.0f;

    bool monoBassEnabled = false;
    float monoBassHz = 120.0f;

    bool limiterEnabled = false;
    float limiterCeilingDb = -1.0f;
    float limiterLookaheadMs = 2.5f;
    float limiterReleaseMs = 80.0f;

    float outputTrimDb = 0.0f;
};

// Pure, idempotent sanitizer. Non-finite values fall back to defaults.
MasterChainConfig normalizeMasterChain(const MasterChainConfig& config);

// Exact field comparison used to detect real preset changes.
bool masterChainConfigsEqual(const MasterChainConfig& a, const MasterChainConfig& b);

class MasterChain {
public:
    MasterChain() = default;

    // Allocates look-ahead buffers. Call from prepare, never from render.
    void prepare(double sampleRate);
    void reset();
    void setConfig(const MasterChainConfig& config);

    bool enabled() const { return config_.enabled; }
    const MasterChainConfig& config() const { return config_; }

    // Processes frames in place. Does nothing when disabled. Allocates nothing.
    void process(float* left, float* right, int frames);

    // Output latency in samples (0 when disabled or limiter off).
    int latencySamples() const;
    // Peak limiter gain reduction observed since reset, in dB (0 = none).
    double maxLimiterReductionDb() const { return maxLimiterReductionDb_; }
    // Peak compressor gain reduction observed since reset, in dB (0 = none).
    double maxCompressorReductionDb() const { return maxCompressorReductionDb_; }
    std::size_t memoryBytes() const;

private:
    struct Biquad {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
        double z1 = 0.0;
        double z2 = 0.0;

        void clear() { z1 = 0.0; z2 = 0.0; }
        double run(double x) {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (y < 1.0e-25 && y > -1.0e-25) {
                z1 = 0.0;
                z2 = 0.0;
                return 0.0;
            }
            return y;
        }
    };

    void rebuildCoefficients();
    void resetLimiter();
    double truePeakAtCenter(uint64_t centerSample, uint64_t nowSample) const;

    double sampleRate_ = 48000.0;
    MasterChainConfig config_{};
    bool prepared_ = false;

    Biquad hpL_{};
    Biquad hpR_{};
    Biquad lowL_{};
    Biquad lowR_{};
    Biquad midL_{};
    Biquad midR_{};
    Biquad highL_{};
    Biquad highR_{};
    Biquad sideLow1_{};
    Biquad sideLow2_{};

    // Compressor detector.
    double compEnv_ = 0.0;
    double compAttackCoef_ = 0.0;
    double compReleaseCoef_ = 0.0;
    double compMakeupLin_ = 1.0;
    double maxCompressorReductionDb_ = 0.0;

    // Limiter state. All storage is allocated in prepare().
    uint64_t limiterCounter_ = 0;
    int limiterLookahead_ = 0;
    int limiterWindow_ = 1;
    int limiterDelay_ = 0;
    double limiterCeilingLin_ = 1.0;
    double limiterReleaseCoef_ = 0.0;
    double limiterGain_ = 1.0;
    double maxLimiterReductionDb_ = 0.0;
    size_t ringCapacity_ = 0;
    size_t ringMask_ = 0;
    std::vector<float> delayL_;
    std::vector<float> delayR_;
    std::vector<float> histL_;
    std::vector<float> histR_;
    std::vector<float> minDequeValue_;
    std::vector<uint64_t> minDequeIndex_;
    int minDequeHead_ = 0;
    int minDequeCount_ = 0;
    std::vector<float> mRing_;
    int mRingPos_ = 0;
    double mRunningSum_ = 0.0;

    // 4x true-peak interpolation kernel: 3 fractional phases, 24 taps.
    static constexpr int kTpPhaseCount = 3;
    static constexpr int kTpFuture = 12;
    static constexpr int kTpPast = 11;
    static constexpr int kTpTaps = kTpPast + kTpFuture + 1;
    double tpCoeff_[kTpPhaseCount][kTpTaps]{};

    double outputTrimLin_ = 1.0;
};

} // namespace proto
