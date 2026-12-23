#include "core/fdn16.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {

constexpr std::array<float, 16> kInSign = {
    1.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f,
    1.0f, -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f};
constexpr std::array<float, 16> kOutSignL = {
    1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f,
    1.0f, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f};
// Balanced and pairwise orthogonal to both kInSign and kOutSignL.
constexpr std::array<float, 16> kOutSignR = {
    -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f, -1.0f, -1.0f,
    -1.0f, 1.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f, 1.0f};
// Side-injection row: zero for identical L/R input, orthogonal to kInSign,
// and antisymmetric between the two wet outputs so L-only and R-only inputs
// excite mirror-image fields.
constexpr std::array<float, 16> kSideSign = {
    1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, -1.0f, -1.0f, 1.0f, -1.0f, 0.0f, -1.0f};

// Distinct per-space prime delay tables (48 kHz samples, max 4519).
constexpr std::array<int, 16> kRoomBaseDelays = {
    809, 883, 991, 1069, 1181, 1279, 1381, 1481,
    1571, 1663, 1777, 1877, 1997, 2087, 2207, 2297};
constexpr std::array<int, 16> kHallBaseDelays = {
    1553, 1789, 1999, 2153, 2339, 2503, 2711, 2861,
    3067, 3253, 3469, 3659, 3863, 4091, 4327, 4519};
constexpr std::array<int, 16> kPlateBaseDelays = {
    1213, 1289, 1373, 1459, 1549, 1621, 1699, 1783,
    1861, 1949, 2039, 2131, 2237, 2333, 2437, 2543};

struct EarlyTapDef {
    float delayMs;
    float gain;
    float pan;
    float side;
};
constexpr EarlyTapDef kRoomEarlyTaps[] = {
    {2.5f, 1.00f, -0.65f, 0.45f},  {3.4f, 0.78f, 0.55f, -0.35f},
    {4.6f, 0.64f, 0.25f, 0.30f},   {5.7f, 0.55f, -0.75f, -0.50f},
    {6.8f, 0.47f, 0.65f, 0.40f},   {7.9f, 0.40f, -0.20f, -0.30f},
    {9.0f, 0.34f, 0.80f, 0.55f},   {10.2f, 0.29f, -0.55f, -0.40f},
    {11.3f, 0.25f, 0.35f, 0.30f},  {12.4f, 0.21f, -0.85f, -0.45f},
    {13.2f, 0.18f, 0.10f, 0.35f},  {14.0f, 0.15f, 0.70f, -0.50f}};
constexpr EarlyTapDef kHallEarlyTaps[] = {
    {12.0f, 1.00f, -0.60f, 0.40f}, {16.5f, 0.86f, 0.75f, -0.35f},
    {21.0f, 0.74f, -0.25f, 0.25f}, {26.5f, 0.63f, 0.55f, -0.40f},
    {32.0f, 0.54f, -0.80f, 0.35f}, {38.0f, 0.45f, 0.35f, -0.30f},
    {44.0f, 0.37f, -0.45f, 0.45f}, {50.0f, 0.30f, 0.85f, -0.25f}};
constexpr EarlyTapDef kPlateEarlyTaps[] = {
    {1.5f, 1.00f, -0.50f, 0.50f},  {2.1f, 0.88f, 0.40f, -0.45f},
    {2.7f, 0.79f, -0.15f, 0.40f},  {3.3f, 0.71f, 0.70f, -0.50f},
    {3.9f, 0.64f, -0.70f, 0.35f},  {4.4f, 0.58f, 0.25f, -0.40f},
    {4.9f, 0.52f, -0.35f, 0.45f},  {5.4f, 0.47f, 0.80f, -0.35f},
    {5.9f, 0.42f, -0.60f, 0.50f},  {6.4f, 0.38f, 0.10f, -0.45f},
    {6.9f, 0.34f, 0.60f, 0.40f},   {7.5f, 0.30f, -0.80f, -0.50f},
    {8.3f, 0.26f, 0.45f, 0.35f},   {9.5f, 0.22f, -0.25f, -0.40f}};

constexpr std::array<int, 4> kApBaseDelays = {113, 337, 467, 613};

// Round up to a 64-byte (16-float) multiple with an odd number of cache-line
// blocks. A non-power-of-two stride avoids all 16 lines mapping to the same L1
// cache set; the stride is a multiple of one cache line (the vector base
// pointer itself is not over-aligned).
int paddedStride(int needed) {
    int s = ((std::max(needed, 1024) + 15) / 16) * 16;
    if (((s / 16) & 1) == 0) {
        s += 16;
    }
    return s;
}

constexpr int kMinBaseDelay = 16;
constexpr int kMaxConfiguredBaseDelay = 8192; // cap before stride sizing

// Base-delay bounds (in 48 kHz table units) for the current sample rate, size,
// modulation depth and prepared stride. The lower bound keeps the effective
// delay (base minus full LFO swing) at or above 2 samples so both integer and
// fractional reads stay in range; the upper bound leaves modulation and
// interpolation margin inside the stride.
struct DelayBounds {
    int minBase;
    int maxBase;
};

DelayBounds delayBounds(double sampleRate, float size, float modulationDepthMs, int stride) {
    const double sizeScale = std::max(1.0e-9, (sampleRate / 48000.0) * static_cast<double>(size));
    const double depthSamples = std::max(0.0, static_cast<double>(modulationDepthMs)) * 0.001 * sampleRate;
    const int minBase = std::max(kMinBaseDelay, static_cast<int>(std::ceil((depthSamples + 2.0) / sizeScale)));
    const int maxBase = std::max(minBase, static_cast<int>(std::floor(
        (static_cast<double>(stride) - depthSamples - 8.0) / sizeScale)));
    return {minBase, maxBase};
}

float clampReverbScalar(float value, double lo, double hi, float fallback) {
    return std::isfinite(value) ? static_cast<float>(clampd(static_cast<double>(value), lo, hi)) : fallback;
}

} // namespace

ReverbConfig clampReverbConfig(const ReverbConfig& input, double sampleRate, int stride) {
    const ReverbConfig fallback{};
    ReverbConfig config = input;
    if (!(sampleRate > 0.0) || !std::isfinite(sampleRate)) {
        sampleRate = 48000.0;
    }
    if (stride < 16) {
        stride = 8192;
    }
    config.size = clampReverbScalar(input.size, 0.2, 1.35, fallback.size);
    config.rt60 = clampReverbScalar(input.rt60, 0.1, 20.0, fallback.rt60);
    config.damping = clampReverbScalar(input.damping, 0.0, 1.0, fallback.damping);
    config.diffusion = clampReverbScalar(input.diffusion, 0.0, 0.9, fallback.diffusion);
    // Stereo input buffers its side channel in a fixed 40 ms ring, so clamp
    // stereo pre-delay to that limit and keep mid/side aligned. Mono input
    // keeps the full 190 ms range.
    const float maxPreDelay = config.stereoInput ? 0.040f : 0.19f;
    config.preDelaySeconds =
        clampReverbScalar(input.preDelaySeconds, 0.0, maxPreDelay, fallback.preDelaySeconds);
    config.modulationDepthMs = clampReverbScalar(input.modulationDepthMs, 0.0, 1.0, fallback.modulationDepthMs);
    config.modulationRateHz = clampReverbScalar(input.modulationRateHz, 0.01, 2.0, fallback.modulationRateHz);
    config.lowCutHz = clampReverbScalar(input.lowCutHz, 20.0, 1000.0, fallback.lowCutHz);
    config.inputGain = clampReverbScalar(input.inputGain, 0.0, 4.0, fallback.inputGain);
    config.outputGain = clampReverbScalar(input.outputGain, 0.0, 4.0, fallback.outputGain);
    config.earlyLevel = clampReverbScalar(input.earlyLevel, 0.0, 2.0, fallback.earlyLevel);
    config.earlyPattern = std::clamp(input.earlyPattern, 0, 3);
    config.stereoInput = input.stereoInput;

    const DelayBounds bounds = delayBounds(sampleRate, config.size, config.modulationDepthMs, stride);
    for (int i = 0; i < 16; ++i) {
        const auto ui = static_cast<size_t>(i);
        config.baseDelays[ui] = std::clamp(input.baseDelays[ui], bounds.minBase, bounds.maxBase);
    }
    return config;
}

ReverbConfig makeRoomConfig() {
    ReverbConfig c;
    c.baseDelays = kRoomBaseDelays;
    c.size = 0.46f;
    c.rt60 = 0.62f;
    c.damping = 0.58f;
    c.preDelaySeconds = 0.0025f;
    c.diffusion = 0.66f;
    c.modulationDepthMs = 0.22f;
    c.modulationRateHz = 0.27f;
    c.lowCutHz = 150.0f;
    c.inputGain = 0.28f;
    c.outputGain = 1.0f;
    c.earlyLevel = 0.55f;
    c.earlyPattern = 1;
    c.stereoInput = true;
    return c;
}

ReverbConfig makeHallConfig() {
    ReverbConfig c;
    c.baseDelays = kHallBaseDelays;
    c.size = 1.0f;
    c.rt60 = 2.70f;
    c.damping = 0.46f;
    c.preDelaySeconds = 0.024f;
    c.diffusion = 0.68f;
    c.modulationDepthMs = 0.40f;
    c.modulationRateHz = 0.23f;
    c.lowCutHz = 125.0f;
    c.inputGain = 0.23f;
    c.outputGain = 1.0f;
    c.earlyLevel = 0.32f;
    c.earlyPattern = 2;
    c.stereoInput = true;
    return c;
}

ReverbConfig makePlateConfig() {
    ReverbConfig c;
    c.baseDelays = kPlateBaseDelays;
    c.size = 0.68f;
    c.rt60 = 1.55f;
    c.damping = 0.20f;
    c.preDelaySeconds = 0.002f;
    c.diffusion = 0.86f;
    c.modulationDepthMs = 0.12f;
    c.modulationRateHz = 0.31f;
    c.lowCutHz = 180.0f;
    c.inputGain = 0.28f;
    c.outputGain = 0.96f;
    c.earlyLevel = 0.18f;
    c.earlyPattern = 3;
    c.stereoInput = true;
    return c;
}

void FdnReverb16::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;

    // Stride covers the largest legal size (1.35) and maximum modulation.
    // Clamp configured delays before sizing so a custom config set before
    // prepare() cannot request an unbounded allocation or overflow the size
    // calculation. The default Hall table (max 4519) is unaffected.
    int maxBase = kMinBaseDelay;
    for (const int delay : config_.baseDelays) {
        maxBase = std::max(maxBase, std::clamp(delay, kMinBaseDelay, kMaxConfiguredBaseDelay));
    }
    const double maxDelay = static_cast<double>(maxBase) * (sampleRate_ / 48000.0) * 1.35;
    const int needed = static_cast<int>(std::ceil(maxDelay + 0.001 * sampleRate_ + 24.0));
    stride_ = paddedStride(needed);
    lineBuf_.assign(static_cast<size_t>(16) * static_cast<size_t>(stride_), 0.0f);

    preSize_ = static_cast<int>(std::ceil(0.2 * sampleRate_)) + 2;
    preRing_.assign(static_cast<size_t>(preSize_), 0.0f);
    // Side pre-delay ring. clampReverbConfig() limits stereo pre-delay to
    // 0.04 s, so this ring covers every allowed stereoInput configuration.
    preSideSize_ = static_cast<int>(std::ceil(0.040 * sampleRate_)) + 2;
    preSideRing_.assign(static_cast<size_t>(preSideSize_), 0.0f);
    preSidePos_ = 0;
    preSideDelaySamples_ = 0;
    hpSideState_ = 0.0f;

    earlySize_ = static_cast<int>(std::ceil(0.055 * sampleRate_)) + 8;
    earlyMid_.assign(static_cast<size_t>(earlySize_), 0.0f);
    earlySide_.assign(static_cast<size_t>(earlySize_), 0.0f);
    earlyPos_ = 0;

    const double srRatio = sampleRate_ / 48000.0;
    for (int s = 0; s < 4; ++s) {
        const int apMax = static_cast<int>(std::ceil(kApBaseDelays[static_cast<size_t>(s)] * srRatio * 1.15)) + 8;
        apBuf_[static_cast<size_t>(s)].assign(static_cast<size_t>(std::max(apMax, 64)), 0.0f);
    }

    for (int i = 0; i < 2048; ++i) {
        sineTable_[static_cast<size_t>(i)] =
            static_cast<float>(std::sin(kTwoPi * static_cast<double>(i) / 2048.0));
    }

    prepared_ = true;
    configureDerived();
}

void FdnReverb16::setConfig(const ReverbConfig& config, float restartFadeSeconds) {
    config_ = config;
    if (prepared_) {
        configureDerived();
        if (std::isfinite(restartFadeSeconds) && restartFadeSeconds > 0.0f) {
            const int samples = std::max(
                1, static_cast<int>(std::lround(static_cast<double>(restartFadeSeconds) * sampleRate_)));
            inputFadeTotal_ = samples;
            inputFadeRemaining_ = samples;
        }
    }
}

void FdnReverb16::clearState() {
    std::fill(lineBuf_.begin(), lineBuf_.end(), 0.0f);
    writeIndex_ = 0;
    std::fill(preRing_.begin(), preRing_.end(), 0.0f);
    prePos_ = 0;
    hpState_ = 0.0f;
    std::fill(preSideRing_.begin(), preSideRing_.end(), 0.0f);
    preSidePos_ = 0;
    hpSideState_ = 0.0f;
    std::fill(earlyMid_.begin(), earlyMid_.end(), 0.0f);
    std::fill(earlySide_.begin(), earlySide_.end(), 0.0f);
    earlyPos_ = 0;
    for (int s = 0; s < 4; ++s) {
        std::fill(apBuf_[static_cast<size_t>(s)].begin(), apBuf_[static_cast<size_t>(s)].end(), 0.0f);
        apPos_[static_cast<size_t>(s)] = 0;
    }
    dampState_.fill(0.0f);
    rawRead_.fill(0.0f);
    fb_.fill(0.0f);
}

void FdnReverb16::configureDerived() {
    // Clamp user-facing values to safe ranges (including base delays for the
    // prepared stride) through the same pure helper used by preset storage.
    config_ = clampReverbConfig(config_, sampleRate_, stride_);

    const double sr = sampleRate_;
    const double srRatio = sr / 48000.0;
    const double dampCornerHz = 9000.0 * std::pow(0.35, static_cast<double>(config_.damping));
    const float dampCoef = static_cast<float>(1.0 - std::exp(-kTwoPi * dampCornerHz / sr));

    for (int i = 0; i < 16; ++i) {
        const auto ui = static_cast<size_t>(i);
        baseDelaySamples_[ui] = static_cast<double>(config_.baseDelays[ui]) * srRatio * config_.size;
        baseDelayFloat_[ui] = static_cast<float>(baseDelaySamples_[ui]);
        lineGain_[ui] = static_cast<float>(
            std::pow(10.0, -3.0 * baseDelaySamples_[ui] / (static_cast<double>(config_.rt60) * sr)));
        dampCoeff_[ui] = dampCoef;
        lfoDepth_[ui] = static_cast<float>(
            config_.modulationDepthMs * 0.001 * sr * (0.55 + 0.45 * static_cast<double>((i * 7) % 16) / 15.0));
        const double rate = static_cast<double>(config_.modulationRateHz) *
                            (0.72 + 0.56 * static_cast<double>((i * 5) % 16) / 15.0);
        lfoInc_[ui] = static_cast<float>(rate / sr);
        const double phase = std::fmod(0.37 + 0.6180339887498949 * static_cast<double>(i * i + 1), 1.0);
        lfoPhase_[ui] = static_cast<float>(phase);
    }

    preDelaySamples_ = std::clamp(static_cast<int>(std::lround(config_.preDelaySeconds * sr)), 0,
                                  std::max(0, preSize_ - 2));
    preSideDelaySamples_ = preDelaySamples_;
    hpCoeff_ = static_cast<float>(1.0 - std::exp(-kTwoPi * config_.lowCutHz / sr));

    const float g = static_cast<float>(clampd(config_.diffusion, 0.0, 0.9) * 0.75);
    for (int s = 0; s < 4; ++s) {
        const auto us = static_cast<size_t>(s);
        const double len = static_cast<double>(kApBaseDelays[us]) * srRatio * (0.85 + 0.15 * config_.size);
        apLen_[us] = std::clamp(static_cast<int>(std::lround(len)), 1, static_cast<int>(apBuf_[us].size()));
        apG_[us] = g;
    }

    // Procedural early-reflection taps. Levels are normalized so earlyLevel is
    // the early-field amplitude relative to the high-passed input gain stage.
    earlyTapCount_ = 0;
    earlyLevel_ = 0.0f;
    const EarlyTapDef* defs = nullptr;
    int defCount = 0;
    if (config_.earlyPattern == 1) {
        defs = kRoomEarlyTaps;
        defCount = static_cast<int>(sizeof(kRoomEarlyTaps) / sizeof(kRoomEarlyTaps[0]));
    } else if (config_.earlyPattern == 2) {
        defs = kHallEarlyTaps;
        defCount = static_cast<int>(sizeof(kHallEarlyTaps) / sizeof(kHallEarlyTaps[0]));
    } else if (config_.earlyPattern == 3) {
        defs = kPlateEarlyTaps;
        defCount = static_cast<int>(sizeof(kPlateEarlyTaps) / sizeof(kPlateEarlyTaps[0]));
    }
    if (defs != nullptr && config_.earlyLevel > 0.0f && earlySize_ > 4) {
        const int count = std::min(defCount, static_cast<int>(earlyTaps_.size()));
        double energy = 0.0;
        for (int t = 0; t < count; ++t) {
            const EarlyTapDef& d = defs[t];
            const double angle = (clampd(static_cast<double>(d.pan), -1.0, 1.0) + 1.0) * kPi * 0.25;
            const double gL = static_cast<double>(d.gain) * std::cos(angle);
            const double gR = static_cast<double>(d.gain) * std::sin(angle);
            const double sideGain = static_cast<double>(d.side) * 0.5;
            energy += gL * gL + gR * gR + 2.0 * sideGain * sideGain;
        }
        const double norm = std::sqrt(std::max(energy * 0.5, 1.0e-12));
        for (int t = 0; t < count; ++t) {
            const EarlyTapDef& d = defs[t];
            const double angle = (clampd(static_cast<double>(d.pan), -1.0, 1.0) + 1.0) * kPi * 0.25;
            EarlyTap& tap = earlyTaps_[static_cast<size_t>(t)];
            const double delay = clampd(static_cast<double>(d.delayMs) * 0.001 * sr, 2.0,
                                        static_cast<double>(earlySize_ - 2));
            tap.delaySamples = static_cast<int>(std::lround(delay));
            tap.gainL = static_cast<float>(static_cast<double>(d.gain) * std::cos(angle) / norm);
            tap.gainR = static_cast<float>(static_cast<double>(d.gain) * std::sin(angle) / norm);
            tap.sideL = static_cast<float>(static_cast<double>(d.side) * 0.5 / norm);
            tap.sideR = static_cast<float>(-static_cast<double>(d.side) * 0.5 / norm);
        }
        earlyTapCount_ = count;
        earlyLevel_ = config_.earlyLevel;
    }

    clearState();
    inputFadeRemaining_ = 0;
    inputFadeTotal_ = 1;
}

void FdnReverb16::reset() {
    if (prepared_) {
        configureDerived();
    }
}

double FdnReverb16::lineBaseDelaySamples(int line) const {
    if (line < 0 || line >= 16) {
        return 0.0;
    }
    return baseDelaySamples_[static_cast<size_t>(line)];
}

double FdnReverb16::lineT60Gain(int line) const {
    if (line < 0 || line >= 16) {
        return 0.0;
    }
    return static_cast<double>(lineGain_[static_cast<size_t>(line)]);
}

std::size_t FdnReverb16::memoryBytes() const {
    // Heap buffers only; FdnReverb16 is an inline member of PrototypeEngine, so
    // its object size is already counted in PrototypeEngine::memoryBytes().
    std::size_t bytes = lineBuf_.capacity() * sizeof(float) +
                        preRing_.capacity() * sizeof(float) +
                        preSideRing_.capacity() * sizeof(float) +
                        earlyMid_.capacity() * sizeof(float) +
                        earlySide_.capacity() * sizeof(float);
    for (const auto& buf : apBuf_) {
        bytes += buf.capacity() * sizeof(float);
    }
    return bytes;
}

float FdnReverb16::statePeak() const {
    float peak = 0.0f;
    for (float v : lineBuf_) {
        peak = std::max(peak, std::fabs(v));
    }
    for (float v : dampState_) {
        peak = std::max(peak, std::fabs(v));
    }
    for (float v : preRing_) {
        peak = std::max(peak, std::fabs(v));
    }
    for (const auto& buf : apBuf_) {
        for (float v : buf) {
            peak = std::max(peak, std::fabs(v));
        }
    }
    for (float v : preSideRing_) {
        peak = std::max(peak, std::fabs(v));
    }
    for (float v : earlyMid_) {
        peak = std::max(peak, std::fabs(v));
    }
    for (float v : earlySide_) {
        peak = std::max(peak, std::fabs(v));
    }
    return peak;
}

bool FdnReverb16::isStateFinite() const {
    for (float v : lineBuf_) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    for (float v : dampState_) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    for (const auto& buf : apBuf_) {
        for (float v : buf) {
            if (!std::isfinite(v)) {
                return false;
            }
        }
    }
    for (float v : preSideRing_) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    for (float v : earlyMid_) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    for (float v : earlySide_) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    return std::isfinite(hpState_) && std::isfinite(hpSideState_) &&
           std::isfinite(writeIndex_ == 0 ? 0.0f : 1.0f);
}

void FdnReverb16::addSamples(const float* inL, const float* inR, float* wetL, float* wetR, int frames) {
    if (!prepared_ || wetL == nullptr || wetR == nullptr || frames <= 0) {
        return;
    }
    if (inL == nullptr || inR == nullptr) {
        inL = nullptr;
        inR = nullptr;
    }
    const bool earlyActive = earlyLevel_ > 0.0f && earlyTapCount_ > 0;
    if (!earlyActive) {
        // Neutral early level selects the bit-exact legacy FDN path for A/B tests.
        addSamplesLegacy(inL, inR, wetL, wetR, frames);
        return;
    }

    const bool stereoIn = config_.stereoInput;
    float* const lineData = lineBuf_.data();
    const int stride = stride_;
    const float outGain = config_.outputGain;
    const float inGain = config_.inputGain;
    const int preDelay = preDelaySamples_;
    const int preSize = preSize_;
    const int preSideSize = preSideSize_;
    const int preSideDelay = preSideDelaySamples_;
    const float hp = hpCoeff_;
    const int earlySize = earlySize_;
    const float earlyLevel = earlyLevel_;
    const int earlyTapCount = earlyTapCount_;
    const auto earlyTaps = earlyTaps_;
    float* const earlyMid = earlyMid_.data();
    float* const earlySide = earlySide_.data();
    int earlyPos = earlyPos_;
    float* const preSideRing = preSideRing_.data();
    int preSidePos = preSidePos_;
    float hpSideState = hpSideState_;

    const std::array<float, 16> baseDelay = baseDelayFloat_;
    const std::array<float, 16> lineGain = lineGain_;
    const std::array<float, 16> dampCoeff = dampCoeff_;
    const std::array<float, 16> lfoDepth = lfoDepth_;
    const std::array<float, 16> lfoInc = lfoInc_;
    std::array<float, 16> lfoPhase = lfoPhase_;
    std::array<float, 16> dampState = dampState_;
    std::array<float, 16> rawRead{};
    const float* const sineTable = sineTable_.data();

    float* apBuf[4];
    int apLen[4];
    int apPos[4];
    float apG[4];
    for (int s = 0; s < 4; ++s) {
        const auto us = static_cast<size_t>(s);
        apBuf[s] = apBuf_[us].data();
        apLen[s] = apLen_[us];
        apPos[s] = apPos_[us];
        apG[s] = apG_[us];
    }
    float* const preRing = preRing_.data();
    int prePos = prePos_;
    float hpState = hpState_;
    int writeIndex = writeIndex_;
    int inputFadeRemaining = inputFadeRemaining_;

    for (int n = 0; n < frames; ++n) {
        float mid = 0.0f;
        float side = 0.0f;
        if (inL != nullptr) {
            mid = 0.5f * (inL[n] + inR[n]);
            if (stereoIn) {
                side = 0.5f * (inL[n] - inR[n]);
            }
        }
        if (inputFadeRemaining > 0) {
            const float fade = 1.0f - ghostFadeGain(inputFadeRemaining, inputFadeTotal_);
            mid *= fade;
            side *= fade;
            --inputFadeRemaining;
        }

        float preMid;
        if (preDelay > 0) {
            preRing[prePos] = mid;
            int readPos = prePos - preDelay;
            if (readPos < 0) {
                readPos += preSize;
            }
            preMid = preRing[static_cast<size_t>(readPos)];
        } else {
            preRing[prePos] = mid;
            preMid = mid;
        }
        ++prePos;
        if (prePos >= preSize) {
            prePos = 0;
        }

        float preSide = 0.0f;
        if (stereoIn) {
            if (preSideDelay > 0) {
                preSideRing[preSidePos] = side;
                int readPos = preSidePos - preSideDelay;
                if (readPos < 0) {
                    readPos += preSideSize;
                }
                preSide = preSideRing[static_cast<size_t>(readPos)];
            } else {
                preSideRing[preSidePos] = side;
                preSide = side;
            }
            ++preSidePos;
            if (preSidePos >= preSideSize) {
                preSidePos = 0;
            }
        }

        hpState += hp * (preMid - hpState);
        const float diffMid = (preMid - hpState) * inGain;
        float diffSide = 0.0f;
        if (stereoIn) {
            hpSideState += hp * (preSide - hpSideState);
            diffSide = (preSide - hpSideState) * inGain;
        }

        // Procedural early reflections from the pre-diffusion, pre-delayed and
        // low-cut signal. The mid and side lines keep source direction.
        earlyMid[earlyPos] = diffMid;
        earlySide[earlyPos] = diffSide;
        float earlyL = 0.0f;
        float earlyR = 0.0f;
        for (int t = 0; t < earlyTapCount; ++t) {
            const EarlyTap& tap = earlyTaps[static_cast<size_t>(t)];
            int idx = earlyPos - tap.delaySamples;
            if (idx < 0) {
                idx += earlySize;
            }
            const float em = earlyMid[idx];
            const float es = earlySide[idx];
            earlyL += tap.gainL * em + tap.sideL * es;
            earlyR += tap.gainR * em + tap.sideR * es;
        }
        earlyL *= earlyLevel;
        earlyR *= earlyLevel;
        ++earlyPos;
        if (earlyPos >= earlySize) {
            earlyPos = 0;
        }

        float diff = diffMid;

        // Four Schroeder all-pass diffusers.
        for (int s = 0; s < 4; ++s) {
            const int len = apLen[s];
            int idx = apPos[s];
            float* const buf = apBuf[s];
            const float bufOut = buf[idx];
            const float g = apG[s];
            const float v = diff + g * bufOut;
            buf[idx] = v;
            diff = bufOut - g * v;
            ++idx;
            if (idx >= len) {
                idx = 0;
            }
            apPos[s] = idx;
        }

        // Read all 16 delay lines with slow LFO modulation and damping.
        for (int i = 0; i < 16; ++i) {
            const auto ui = static_cast<size_t>(i);
            const float ph = lfoPhase[ui] * 2048.0f;
            const int sidx = static_cast<int>(ph) & 2047;
            const float lfoFrac = ph - static_cast<float>(sidx);
            const int sidxNext = (sidx + 1) & 2047;
            const float s0 = sineTable[static_cast<size_t>(sidx)];
            const float s1 = sineTable[static_cast<size_t>(sidxNext)];
            const float sine = s0 + (s1 - s0) * lfoFrac;
            const float modulation = lfoDepth[ui] * sine;
            float phase = lfoPhase[ui] + lfoInc[ui];
            if (phase >= 1.0f) {
                phase -= 1.0f;
            }
            lfoPhase[ui] = phase;

            float delay = baseDelay[ui] + modulation;
            if (!(delay >= 2.0f)) {
                delay = 2.0f;
            }
            if (delay > static_cast<float>(stride - 2)) {
                delay = static_cast<float>(stride - 2);
            }
            const int i0 = static_cast<int>(delay);
            const float frac = delay - static_cast<float>(i0);
            const int a0 = writeIndex - i0;
            const int idxA = a0 < 0 ? a0 + stride : a0;
            const int b0 = idxA - 1;
            const int idxB = b0 < 0 ? b0 + stride : b0;
            const float* const line = lineData + ui * static_cast<size_t>(stride);
            const float y = (1.0f - frac) * line[idxA] + frac * line[idxB];

            const float state = dampState[ui] + dampCoeff[ui] * (y - dampState[ui]);
            dampState[ui] = state;
            rawRead[ui] = state;
        }

        float sum = 0.0f;
        for (int i = 0; i < 16; ++i) {
            sum += rawRead[static_cast<size_t>(i)];
        }
        const float householder = 0.125f * sum;

        float wetLeft = 0.0f;
        float wetRight = 0.0f;
        for (int i = 0; i < 16; ++i) {
            const auto ui = static_cast<size_t>(i);
            const float damped = rawRead[ui];
            const float fb = damped - householder;
            wetLeft += kOutSignL[ui] * damped;
            wetRight += kOutSignR[ui] * damped;
            const float injection = kInSign[ui] * diff + kSideSign[ui] * diffSide;
            float w = lineGain[ui] * fb + injection;
            if (std::fabs(w) < 1.0e-18f) {
                w = 0.0f;
            }
            float* const line = lineData + ui * static_cast<size_t>(stride);
            line[writeIndex] = w;
        }
        ++writeIndex;
        if (writeIndex >= stride) {
            writeIndex = 0;
        }

        wetL[n] += (wetLeft + earlyL) * outGain;
        wetR[n] += (wetRight + earlyR) * outGain;
    }

    lfoPhase_ = lfoPhase;
    dampState_ = dampState;
    prePos_ = prePos;
    hpState_ = hpState;
    preSidePos_ = preSidePos;
    hpSideState_ = hpSideState;
    earlyPos_ = earlyPos;
    writeIndex_ = writeIndex;
    inputFadeRemaining_ = inputFadeRemaining;
    for (int s = 0; s < 4; ++s) {
        apPos_[static_cast<size_t>(s)] = apPos[s];
    }
}

void FdnReverb16::addSamplesLegacy(const float* inL, const float* inR, float* wetL, float* wetR, int frames) {
    float* const lineData = lineBuf_.data();
    const int stride = stride_;
    const float outGain = config_.outputGain;
    const float inGain = config_.inputGain;
    const int preDelay = preDelaySamples_;
    const int preSize = preSize_;
    const float hp = hpCoeff_;

    // Copy the small per-line parameter and state arrays into locals so the
    // inner loops do not reload them through `this` after every output-buffer
    // store. All arithmetic and summation order is unchanged.
    const std::array<float, 16> baseDelay = baseDelayFloat_;
    const std::array<float, 16> lineGain = lineGain_;
    const std::array<float, 16> dampCoeff = dampCoeff_;
    const std::array<float, 16> lfoDepth = lfoDepth_;
    const std::array<float, 16> lfoInc = lfoInc_;
    std::array<float, 16> lfoPhase = lfoPhase_;
    std::array<float, 16> dampState = dampState_;
    std::array<float, 16> rawRead{};
    const float* const sineTable = sineTable_.data();

    float* apBuf[4];
    int apLen[4];
    int apPos[4];
    float apG[4];
    for (int s = 0; s < 4; ++s) {
        const auto us = static_cast<size_t>(s);
        apBuf[s] = apBuf_[us].data();
        apLen[s] = apLen_[us];
        apPos[s] = apPos_[us];
        apG[s] = apG_[us];
    }
    float* const preRing = preRing_.data();
    int prePos = prePos_;
    float hpState = hpState_;
    int writeIndex = writeIndex_;
    int inputFadeRemaining = inputFadeRemaining_;

    for (int n = 0; n < frames; ++n) {
        float mono = inL != nullptr ? 0.5f * (inL[n] + inR[n]) : 0.0f;
        if (inputFadeRemaining > 0) {
            mono *= 1.0f - ghostFadeGain(inputFadeRemaining, inputFadeTotal_);
            --inputFadeRemaining;
        }

        float pre;
        if (preDelay > 0) {
            preRing[prePos] = mono;
            int readPos = prePos - preDelay;
            if (readPos < 0) {
                readPos += preSize;
            }
            pre = preRing[static_cast<size_t>(readPos)];
        } else {
            preRing[prePos] = mono;
            pre = mono;
        }
        ++prePos;
        if (prePos >= preSize) {
            prePos = 0;
        }

        hpState += hp * (pre - hpState);
        float diff = (pre - hpState) * inGain;

        // Four Schroeder all-pass diffusers.
        for (int s = 0; s < 4; ++s) {
            const int len = apLen[s];
            int idx = apPos[s];
            float* const buf = apBuf[s];
            const float bufOut = buf[idx];
            const float g = apG[s];
            const float v = diff + g * bufOut;
            buf[idx] = v;
            diff = bufOut - g * v;
            ++idx;
            if (idx >= len) {
                idx = 0;
            }
            apPos[s] = idx;
        }

        // Read all 16 delay lines with slow LFO modulation and damping.
        for (int i = 0; i < 16; ++i) {
            const auto ui = static_cast<size_t>(i);
            // Linear interpolation between sine-table entries: the previous
            // zero-order lookup produced a staircase modulation whose steps
            // added audible-sideband content at and above 2 kHz.
            const float ph = lfoPhase[ui] * 2048.0f;
            // lfoPhase is in [0, 1), so truncation equals floor and the & 2047
            // is a no-op; this keeps the exact same table indices and fraction.
            const int sidx = static_cast<int>(ph) & 2047;
            const float lfoFrac = ph - static_cast<float>(sidx);
            const int sidxNext = (sidx + 1) & 2047;
            const float s0 = sineTable[static_cast<size_t>(sidx)];
            const float s1 = sineTable[static_cast<size_t>(sidxNext)];
            const float sine = s0 + (s1 - s0) * lfoFrac;
            const float modulation = lfoDepth[ui] * sine;
            float phase = lfoPhase[ui] + lfoInc[ui];
            if (phase >= 1.0f) {
                phase -= 1.0f;
            }
            lfoPhase[ui] = phase;

            float delay = baseDelay[ui] + modulation;
            // Defensive read clamp: geometry bounds already keep delay in
            // [2, stride-2]; this guarantees safe indices even under rounding.
            if (!(delay >= 2.0f)) {
                delay = 2.0f;
            }
            if (delay > static_cast<float>(stride - 2)) {
                delay = static_cast<float>(stride - 2);
            }
            const int i0 = static_cast<int>(delay);
            const float frac = delay - static_cast<float>(i0);
            const int a0 = writeIndex - i0;
            const int idxA = a0 < 0 ? a0 + stride : a0;
            const int b0 = idxA - 1;
            const int idxB = b0 < 0 ? b0 + stride : b0;
            const float* const line = lineData + ui * static_cast<size_t>(stride);
            const float y = (1.0f - frac) * line[idxA] + frac * line[idxB];

            const float state = dampState[ui] + dampCoeff[ui] * (y - dampState[ui]);
            dampState[ui] = state;
            rawRead[ui] = state;
        }

        float sum = 0.0f;
        for (int i = 0; i < 16; ++i) {
            sum += rawRead[static_cast<size_t>(i)];
        }
        const float householder = 0.125f * sum;

        // Householder feedback, stereo wet sum and line write fused per line.
        float wetLeft = 0.0f;
        float wetRight = 0.0f;
        for (int i = 0; i < 16; ++i) {
            const auto ui = static_cast<size_t>(i);
            const float damped = rawRead[ui];
            const float fb = damped - householder;
            wetLeft += kOutSignL[ui] * damped;
            wetRight += kOutSignR[ui] * damped;
            float w = lineGain[ui] * fb + kInSign[ui] * diff;
            if (std::fabs(w) < 1.0e-18f) {
                w = 0.0f;
            }
            float* const line = lineData + ui * static_cast<size_t>(stride);
            line[writeIndex] = w;
        }
        ++writeIndex;
        if (writeIndex >= stride) {
            writeIndex = 0;
        }

        wetL[n] += wetLeft * outGain;
        wetR[n] += wetRight * outGain;
    }

    lfoPhase_ = lfoPhase;
    dampState_ = dampState;
    prePos_ = prePos;
    hpState_ = hpState;
    writeIndex_ = writeIndex;
    inputFadeRemaining_ = inputFadeRemaining;
    for (int s = 0; s < 4; ++s) {
        apPos_[static_cast<size_t>(s)] = apPos[s];
    }
}

} // namespace proto
