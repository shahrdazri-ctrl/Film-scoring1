#include "core/master_chain.h"

#include "core/dsp_util.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {

float finiteClamped(float value, float lo, float hi, float fallback) {
    return std::isfinite(value) ? clampf(value, lo, hi) : fallback;
}

bool nearly(float a, float b) {
    return std::fabs(a - b) <= 1.0e-9f;
}

struct Coefficients {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

template <typename BiquadType>
void assign(BiquadType& target, const Coefficients& c) {
    target.b0 = c.b0;
    target.b1 = c.b1;
    target.b2 = c.b2;
    target.a1 = c.a1;
    target.a2 = c.a2;
}

double clampHz(double hz, double sampleRate) {
    return clampd(hz, 10.0, 0.45 * sampleRate);
}

Coefficients highPass(double hz, double sampleRate, double q) {
    const double w0 = kTwoPi * clampHz(hz, sampleRate) / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double a0 = 1.0 + alpha;
    Coefficients c;
    c.b0 = (1.0 + cw) * 0.5 / a0;
    c.b1 = -(1.0 + cw) / a0;
    c.b2 = (1.0 + cw) * 0.5 / a0;
    c.a1 = -2.0 * cw / a0;
    c.a2 = (1.0 - alpha) / a0;
    return c;
}

Coefficients lowShelf(double hz, double sampleRate, double gainDb) {
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = kTwoPi * clampHz(hz, sampleRate) / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw * 0.5 * std::sqrt(2.0);
    const double twoRootAAlpha = 2.0 * std::sqrt(A) * alpha;
    const double a0 = (A + 1.0) + (A - 1.0) * cw + twoRootAAlpha;
    Coefficients c;
    c.b0 = A * ((A + 1.0) - (A - 1.0) * cw + twoRootAAlpha) / a0;
    c.b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw) / a0;
    c.b2 = A * ((A + 1.0) - (A - 1.0) * cw - twoRootAAlpha) / a0;
    c.a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw) / a0;
    c.a2 = ((A + 1.0) + (A - 1.0) * cw - twoRootAAlpha) / a0;
    return c;
}

Coefficients highShelf(double hz, double sampleRate, double gainDb) {
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = kTwoPi * clampHz(hz, sampleRate) / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw * 0.5 * std::sqrt(2.0);
    const double twoRootAAlpha = 2.0 * std::sqrt(A) * alpha;
    const double a0 = (A + 1.0) - (A - 1.0) * cw + twoRootAAlpha;
    Coefficients c;
    c.b0 = A * ((A + 1.0) + (A - 1.0) * cw + twoRootAAlpha) / a0;
    c.b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw) / a0;
    c.b2 = A * ((A + 1.0) + (A - 1.0) * cw - twoRootAAlpha) / a0;
    c.a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw) / a0;
    c.a2 = ((A + 1.0) - (A - 1.0) * cw - twoRootAAlpha) / a0;
    return c;
}

Coefficients peaking(double hz, double sampleRate, double gainDb, double q) {
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = kTwoPi * clampHz(hz, sampleRate) / sampleRate;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double a0 = 1.0 + alpha / A;
    Coefficients c;
    c.b0 = (1.0 + alpha * A) / a0;
    c.b1 = -2.0 * cw / a0;
    c.b2 = (1.0 - alpha * A) / a0;
    c.a1 = -2.0 * cw / a0;
    c.a2 = (1.0 - alpha / A) / a0;
    return c;
}

} // namespace

MasterChainConfig normalizeMasterChain(const MasterChainConfig& config) {
    MasterChainConfig out;
    out.enabled = config.enabled;
    out.highPassHz = finiteClamped(config.highPassHz, 10.0f, 120.0f, 24.0f);
    out.lowShelfHz = finiteClamped(config.lowShelfHz, 40.0f, 600.0f, 110.0f);
    out.lowShelfGainDb = finiteClamped(config.lowShelfGainDb, -12.0f, 12.0f, 0.0f);
    out.midHz = finiteClamped(config.midHz, 120.0f, 2000.0f, 350.0f);
    out.midQ = finiteClamped(config.midQ, 0.3f, 8.0f, 0.9f);
    out.midGainDb = finiteClamped(config.midGainDb, -12.0f, 12.0f, 0.0f);
    out.highShelfHz = finiteClamped(config.highShelfHz, 2500.0f, 16000.0f, 8500.0f);
    out.highShelfGainDb = finiteClamped(config.highShelfGainDb, -12.0f, 12.0f, 0.0f);

    out.compressorEnabled = config.compressorEnabled;
    out.compressorThresholdDb = finiteClamped(config.compressorThresholdDb, -48.0f, 0.0f, -16.0f);
    out.compressorRatio = finiteClamped(config.compressorRatio, 1.0f, 20.0f, 2.0f);
    out.compressorAttackMs = finiteClamped(config.compressorAttackMs, 0.1f, 200.0f, 20.0f);
    out.compressorReleaseMs = finiteClamped(config.compressorReleaseMs, 10.0f, 3000.0f, 180.0f);
    out.compressorKneeDb = finiteClamped(config.compressorKneeDb, 0.0f, 24.0f, 6.0f);
    out.compressorMakeupDb = finiteClamped(config.compressorMakeupDb, -12.0f, 24.0f, 0.0f);

    out.monoBassEnabled = config.monoBassEnabled;
    out.monoBassHz = finiteClamped(config.monoBassHz, 40.0f, 300.0f, 120.0f);

    out.limiterEnabled = config.limiterEnabled;
    out.limiterCeilingDb = finiteClamped(config.limiterCeilingDb, -12.0f, 0.0f, -1.0f);
    out.limiterLookaheadMs = finiteClamped(config.limiterLookaheadMs, 0.5f, 5.0f, 2.5f);
    out.limiterReleaseMs = finiteClamped(config.limiterReleaseMs, 10.0f, 2000.0f, 80.0f);
    out.outputTrimDb = finiteClamped(config.outputTrimDb, -24.0f, 0.0f, 0.0f);
    return out;
}

bool masterChainConfigsEqual(const MasterChainConfig& a, const MasterChainConfig& b) {
    return a.enabled == b.enabled && nearly(a.highPassHz, b.highPassHz) &&
           nearly(a.lowShelfHz, b.lowShelfHz) && nearly(a.lowShelfGainDb, b.lowShelfGainDb) &&
           nearly(a.midHz, b.midHz) && nearly(a.midQ, b.midQ) && nearly(a.midGainDb, b.midGainDb) &&
           nearly(a.highShelfHz, b.highShelfHz) && nearly(a.highShelfGainDb, b.highShelfGainDb) &&
           a.compressorEnabled == b.compressorEnabled &&
           nearly(a.compressorThresholdDb, b.compressorThresholdDb) &&
           nearly(a.compressorRatio, b.compressorRatio) &&
           nearly(a.compressorAttackMs, b.compressorAttackMs) &&
           nearly(a.compressorReleaseMs, b.compressorReleaseMs) &&
           nearly(a.compressorKneeDb, b.compressorKneeDb) &&
           nearly(a.compressorMakeupDb, b.compressorMakeupDb) &&
           a.monoBassEnabled == b.monoBassEnabled && nearly(a.monoBassHz, b.monoBassHz) &&
           a.limiterEnabled == b.limiterEnabled &&
           nearly(a.limiterCeilingDb, b.limiterCeilingDb) &&
           nearly(a.limiterLookaheadMs, b.limiterLookaheadMs) &&
           nearly(a.limiterReleaseMs, b.limiterReleaseMs) &&
           nearly(a.outputTrimDb, b.outputTrimDb);
}

void MasterChain::prepare(double sampleRate) {
    sampleRate_ = (std::isfinite(sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    const int maxLookahead = std::max(8, static_cast<int>(std::lround(0.005 * sampleRate_)));
    const int maxDelay = 3 * maxLookahead + kTpFuture;
    size_t capacity = 64;
    while (capacity < static_cast<size_t>(maxDelay + 32)) {
        capacity <<= 1;
    }
    ringCapacity_ = capacity;
    ringMask_ = capacity - 1;
    delayL_.assign(capacity, 0.0f);
    delayR_.assign(capacity, 0.0f);
    histL_.assign(capacity, 0.0f);
    histR_.assign(capacity, 0.0f);
    minDequeValue_.assign(capacity, 1.0f);
    minDequeIndex_.assign(capacity, 0);
    mRing_.assign(capacity, 0.0f);

    // 4x true-peak interpolation kernel with a 24-tap Hann-windowed sinc.
    for (int phase = 0; phase < kTpPhaseCount; ++phase) {
        const double fraction = static_cast<double>(phase + 1) / 4.0;
        double sum = 0.0;
        for (int tap = 0; tap < kTpTaps; ++tap) {
            const int m = tap - kTpPast;
            const double u = static_cast<double>(m) - fraction;
            const double sinc = std::fabs(u) < 1.0e-12 ? 1.0 : std::sin(kPi * u) / (kPi * u);
            const double window = std::fabs(u) < 12.0 ? 0.5 * (1.0 + std::cos(kPi * u / 12.0)) : 0.0;
            const double w = sinc * window;
            tpCoeff_[phase][tap] = w;
            sum += w;
        }
        if (std::fabs(sum) > 1.0e-9) {
            for (int tap = 0; tap < kTpTaps; ++tap) {
                tpCoeff_[phase][tap] /= sum;
            }
        }
    }

    prepared_ = true;
    // Preserve any configuration supplied before prepare(); the default
    // config is already normalized by normalizeMasterChain (idempotent).
    config_ = normalizeMasterChain(config_);
    rebuildCoefficients();
    reset();
}

void MasterChain::setConfig(const MasterChainConfig& config) {
    const MasterChainConfig normalized = normalizeMasterChain(config);
    const bool changed = !masterChainConfigsEqual(normalized, config_);
    config_ = normalized;
    rebuildCoefficients();
    if (changed) {
        reset();
    }
}

void MasterChain::rebuildCoefficients() {
    const double sr = sampleRate_;
    const double butterQ = 0.70710678118654752;
    assign(hpL_, highPass(config_.highPassHz, sr, butterQ));
    assign(hpR_, highPass(config_.highPassHz, sr, butterQ));
    assign(lowL_, lowShelf(config_.lowShelfHz, sr, config_.lowShelfGainDb));
    assign(lowR_, lowShelf(config_.lowShelfHz, sr, config_.lowShelfGainDb));
    assign(midL_, peaking(config_.midHz, sr, config_.midGainDb, config_.midQ));
    assign(midR_, peaking(config_.midHz, sr, config_.midGainDb, config_.midQ));
    assign(highL_, highShelf(config_.highShelfHz, sr, config_.highShelfGainDb));
    assign(highR_, highShelf(config_.highShelfHz, sr, config_.highShelfGainDb));

    // Linkwitz-Riley 4th-order high-pass on the side channel for mono bass:
    // two cascaded Butterworth high-pass sections at the crossover frequency.
    const Coefficients hpSide = highPass(config_.monoBassHz, sr, butterQ);
    assign(sideLow1_, hpSide);
    assign(sideLow2_, hpSide);

    compAttackCoef_ = std::exp(-1.0 / (static_cast<double>(config_.compressorAttackMs) * 0.001 * sr));
    compReleaseCoef_ = std::exp(-1.0 / (static_cast<double>(config_.compressorReleaseMs) * 0.001 * sr));
    compMakeupLin_ = std::pow(10.0, static_cast<double>(config_.compressorMakeupDb) / 20.0);
    outputTrimLin_ = std::pow(10.0, static_cast<double>(config_.outputTrimDb) / 20.0);

    limiterLookahead_ = std::max(
        1, std::min(static_cast<int>(std::lround(0.005 * sr)),
                    static_cast<int>(std::lround(static_cast<double>(config_.limiterLookaheadMs) * 0.001 * sr))));
    limiterWindow_ = 2 * limiterLookahead_ + 1;
    limiterDelay_ = 3 * limiterLookahead_ + kTpFuture;
    // Leave 0.20 dB of headroom for interpolation error beyond the 4x estimate.
    // This keeps 8x-sampled true peak at or below the configured ceiling.
    limiterCeilingLin_ = std::pow(10.0, (static_cast<double>(config_.limiterCeilingDb) - 0.20) / 20.0);
    limiterReleaseCoef_ =
        std::exp(-1.0 / (static_cast<double>(config_.limiterReleaseMs) * 0.001 * sr));
}

void MasterChain::resetLimiter() {
    if (!prepared_) {
        return;
    }
    std::fill(delayL_.begin(), delayL_.end(), 0.0f);
    std::fill(delayR_.begin(), delayR_.end(), 0.0f);
    std::fill(histL_.begin(), histL_.end(), 0.0f);
    std::fill(histR_.begin(), histR_.end(), 0.0f);
    std::fill(minDequeValue_.begin(), minDequeValue_.end(), 1.0f);
    std::fill(minDequeIndex_.begin(), minDequeIndex_.end(), 0);
    // mRing_ uses only the first limiterWindow_ slots as a circular buffer,
    // prefilled with unity values so startup gain is exactly 1.0.
    std::fill(mRing_.begin(), mRing_.end(), 0.0f);
    const int window = std::max(1, std::min(limiterWindow_, static_cast<int>(mRing_.size())));
    for (int i = 0; i < window; ++i) {
        mRing_[static_cast<size_t>(i)] = 1.0f;
    }
    mRingPos_ = 0;
    mRunningSum_ = static_cast<double>(window);
    limiterCounter_ = 0;
    limiterGain_ = 1.0;
    maxLimiterReductionDb_ = 0.0;
    minDequeHead_ = 0;
    minDequeCount_ = 0;
}

void MasterChain::reset() {
    hpL_.clear();
    hpR_.clear();
    lowL_.clear();
    lowR_.clear();
    midL_.clear();
    midR_.clear();
    highL_.clear();
    highR_.clear();
    sideLow1_.clear();
    sideLow2_.clear();
    compEnv_ = 0.0;
    maxCompressorReductionDb_ = 0.0;
    resetLimiter();
}

int MasterChain::latencySamples() const {
    if (!config_.enabled || !config_.limiterEnabled) {
        return 0;
    }
    return limiterDelay_;
}

std::size_t MasterChain::memoryBytes() const {
    return sizeof(*this) + (delayL_.capacity() + delayR_.capacity() + histL_.capacity() +
                            histR_.capacity() + minDequeValue_.capacity()) *
                               sizeof(float) +
           minDequeIndex_.capacity() * sizeof(uint64_t) + mRing_.capacity() * sizeof(float);
}

double MasterChain::truePeakAtCenter(uint64_t centerSample, uint64_t nowSample) const {
    double peak = 0.0;
    const int64_t center = static_cast<int64_t>(centerSample);
    const int64_t now = static_cast<int64_t>(nowSample);
    // Integer sample phase.
    if (center >= 0 && center <= now) {
        const size_t pos = static_cast<size_t>(center) & ringMask_;
        peak = std::max(peak, std::fabs(static_cast<double>(histL_[pos])));
        peak = std::max(peak, std::fabs(static_cast<double>(histR_[pos])));
    }
    for (int phase = 0; phase < kTpPhaseCount; ++phase) {
        double sumL = 0.0;
        double sumR = 0.0;
        for (int tap = 0; tap < kTpTaps; ++tap) {
            const int64_t idx = center + static_cast<int64_t>(tap - kTpPast);
            if (idx < 0 || idx > now) {
                continue;
            }
            const size_t pos = static_cast<size_t>(idx) & ringMask_;
            const double w = tpCoeff_[phase][tap];
            sumL += static_cast<double>(histL_[pos]) * w;
            sumR += static_cast<double>(histR_[pos]) * w;
        }
        peak = std::max(peak, std::fabs(sumL));
        peak = std::max(peak, std::fabs(sumR));
    }
    return peak;
}

void MasterChain::process(float* left, float* right, int frames) {
    if (!config_.enabled || left == nullptr || right == nullptr || frames <= 0) {
        return;
    }
    if (!prepared_) {
        prepare(sampleRate_);
    }

    const bool compOn = config_.compressorEnabled;
    const bool monoOn = config_.monoBassEnabled;
    const bool limiterOn = config_.limiterEnabled;
    const double ratioSlope = 1.0 - 1.0 / static_cast<double>(config_.compressorRatio);
    const double knee = static_cast<double>(config_.compressorKneeDb);
    const double threshold = static_cast<double>(config_.compressorThresholdDb);
    const size_t cap = ringCapacity_;

    for (int i = 0; i < frames; ++i) {
        double l = static_cast<double>(left[i]);
        double r = static_cast<double>(right[i]);
        if (!std::isfinite(l) || !std::isfinite(r)) {
            l = 0.0;
            r = 0.0;
        }

        // Tone stage.
        l = hpL_.run(l);
        r = hpR_.run(r);
        l = lowL_.run(l);
        r = lowR_.run(r);
        l = midL_.run(l);
        r = midR_.run(r);
        l = highL_.run(l);
        r = highR_.run(r);

        // Stereo-linked glue compressor with soft knee.
        if (compOn) {
            const double detector = std::max(std::fabs(l), std::fabs(r));
            const double coef = detector > compEnv_ ? compAttackCoef_ : compReleaseCoef_;
            compEnv_ = detector + (compEnv_ - detector) * coef;
            if (compEnv_ < 1.0e-15) {
                compEnv_ = 0.0;
            }
            double reductionDb = 0.0;
            if (compEnv_ > 0.0) {
                const double levelDb = 20.0 * std::log10(compEnv_);
                const double over = levelDb - threshold;
                if (knee > 0.0 && 2.0 * over > -knee && 2.0 * over < knee) {
                    const double t = over + knee * 0.5;
                    reductionDb = ratioSlope * t * t / (2.0 * knee);
                } else if (2.0 * over >= knee) {
                    reductionDb = ratioSlope * over;
                }
                if (reductionDb > maxCompressorReductionDb_) {
                    maxCompressorReductionDb_ = reductionDb;
                }
                const double gain = compMakeupLin_ * std::pow(10.0, -reductionDb / 20.0);
                l *= gain;
                r *= gain;
            } else {
                l *= compMakeupLin_;
                r *= compMakeupLin_;
            }
        }

        // Mono bass: 4th-order Linkwitz-Riley high-pass on the side channel;
        // the side component below the crossover is removed and the mid is
        // untouched, so the low end sums to mono without changing stereo highs.
        if (monoOn) {
            const double mid = 0.5 * (l + r);
            const double wideSide = 0.5 * (l - r);
            const double side = sideLow2_.run(sideLow1_.run(wideSide));
            l = mid + side;
            r = mid - side;
        }

        if (limiterOn) {
            const uint64_t t = limiterCounter_;
            const size_t writePos = static_cast<size_t>(t) & ringMask_;
            delayL_[writePos] = static_cast<float>(l);
            delayR_[writePos] = static_cast<float>(r);
            histL_[writePos] = static_cast<float>(l);
            histR_[writePos] = static_cast<float>(r);

            if (t >= static_cast<uint64_t>(kTpFuture)) {
                const uint64_t c = t - static_cast<uint64_t>(kTpFuture);
                const double peak = truePeakAtCenter(c, t);
                float d = 1.0f;
                if (peak > limiterCeilingLin_) {
                    d = static_cast<float>(limiterCeilingLin_ / peak);
                }

                // Monotonic queue over the last window_ desired gains.
                const uint64_t window = static_cast<uint64_t>(2 * limiterLookahead_);
                const uint64_t minAllowed = c > window ? c - window : 0;
                while (minDequeCount_ > 0 && minDequeIndex_[static_cast<size_t>(minDequeHead_)] < minAllowed) {
                    minDequeHead_ = (minDequeHead_ + 1) % static_cast<int>(cap);
                    --minDequeCount_;
                }
                while (minDequeCount_ > 0) {
                    const int back = (minDequeHead_ + minDequeCount_ - 1) % static_cast<int>(cap);
                    if (minDequeValue_[static_cast<size_t>(back)] >= d) {
                        --minDequeCount_;
                    } else {
                        break;
                    }
                }
                const int insertPos = (minDequeHead_ + minDequeCount_) % static_cast<int>(cap);
                minDequeIndex_[static_cast<size_t>(insertPos)] = c;
                minDequeValue_[static_cast<size_t>(insertPos)] = d;
                ++minDequeCount_;
                const float m = minDequeValue_[static_cast<size_t>(minDequeHead_)];

                // Boxcar smoothing of the minimum over 2L+1 samples. This is a
                // causal FIR on m[] and guarantees the gain applied at sample
                // k is no larger than the desired gain at k.
                const int windowSize = limiterWindow_;
                mRunningSum_ += static_cast<double>(m) - static_cast<double>(mRing_[static_cast<size_t>(mRingPos_)]);
                mRing_[static_cast<size_t>(mRingPos_)] = m;
                mRingPos_ = (mRingPos_ + 1) % windowSize;
                const double target = mRunningSum_ / static_cast<double>(windowSize);
                if (target < limiterGain_) {
                    limiterGain_ = target;
                } else {
                    limiterGain_ = target + (limiterGain_ - target) * limiterReleaseCoef_;
                }
                if (limiterGain_ < 1.0) {
                    const double reduction = -20.0 * std::log10(std::max(limiterGain_, 1.0e-12));
                    if (reduction > maxLimiterReductionDb_) {
                        maxLimiterReductionDb_ = reduction;
                    }
                }
            }

            const uint64_t delay = static_cast<uint64_t>(limiterDelay_);
            if (t >= delay) {
                const uint64_t k = t - delay;
                const size_t readPos = static_cast<size_t>(k) & ringMask_;
                left[i] = static_cast<float>(static_cast<double>(delayL_[readPos]) * limiterGain_ * outputTrimLin_);
                right[i] = static_cast<float>(static_cast<double>(delayR_[readPos]) * limiterGain_ * outputTrimLin_);
            } else {
                left[i] = 0.0f;
                right[i] = 0.0f;
            }
            ++limiterCounter_;
        } else {
            left[i] = static_cast<float>(l * outputTrimLin_);
            right[i] = static_cast<float>(r * outputTrimLin_);
        }
    }
}

} // namespace proto
