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
    config.preDelaySeconds = clampReverbScalar(input.preDelaySeconds, 0.0, 0.19, fallback.preDelaySeconds);
    config.modulationDepthMs = clampReverbScalar(input.modulationDepthMs, 0.0, 1.0, fallback.modulationDepthMs);
    config.modulationRateHz = clampReverbScalar(input.modulationRateHz, 0.01, 2.0, fallback.modulationRateHz);
    config.lowCutHz = clampReverbScalar(input.lowCutHz, 20.0, 1000.0, fallback.lowCutHz);
    config.inputGain = clampReverbScalar(input.inputGain, 0.0, 4.0, fallback.inputGain);
    config.outputGain = clampReverbScalar(input.outputGain, 0.0, 4.0, fallback.outputGain);

    const DelayBounds bounds = delayBounds(sampleRate, config.size, config.modulationDepthMs, stride);
    for (int i = 0; i < 16; ++i) {
        const auto ui = static_cast<size_t>(i);
        config.baseDelays[ui] = std::clamp(input.baseDelays[ui], bounds.minBase, bounds.maxBase);
    }
    return config;
}

ReverbConfig makeRoomConfig() {
    ReverbConfig c;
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
    return c;
}

ReverbConfig makeHallConfig() {
    ReverbConfig c;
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
    return c;
}

ReverbConfig makePlateConfig() {
    ReverbConfig c;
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
    hpCoeff_ = static_cast<float>(1.0 - std::exp(-kTwoPi * config_.lowCutHz / sr));

    const float g = static_cast<float>(clampd(config_.diffusion, 0.0, 0.9) * 0.75);
    for (int s = 0; s < 4; ++s) {
        const auto us = static_cast<size_t>(s);
        const double len = static_cast<double>(kApBaseDelays[us]) * srRatio * (0.85 + 0.15 * config_.size);
        apLen_[us] = std::clamp(static_cast<int>(std::lround(len)), 1, static_cast<int>(apBuf_[us].size()));
        apG_[us] = g;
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
                        preRing_.capacity() * sizeof(float);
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
    return std::isfinite(hpState_) && std::isfinite(writeIndex_ == 0 ? 0.0f : 1.0f);
}

void FdnReverb16::addSamples(const float* inL, const float* inR, float* wetL, float* wetR, int frames) {
    if (!prepared_ || wetL == nullptr || wetR == nullptr || frames <= 0) {
        return;
    }
    if (inL == nullptr || inR == nullptr) {
        inL = nullptr;
        inR = nullptr;
    }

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
