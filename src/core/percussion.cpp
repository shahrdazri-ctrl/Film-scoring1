#include "core/percussion.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {
constexpr float kSqrtHalf = 0.7071067811865475f;

inline float percVelocityGain(float velocity, double exponent) {
    return static_cast<float>(std::pow(std::max(velocity, 0.001f), exponent));
}

// Rational-like bar partials. k=1 has two near-degenerate components.
constexpr double kMalletRatios[13] = {
    1.0, 1.003, 2.0, 2.77, 4.0, 5.40, 6.08, 8.00, 8.93, 9.00, 10.0, 12.0, 13.0};

// Approximate tuned membrane partial ratios (musically scaled set, not exact
// Bessel zeros of an ideal circular membrane; scaled by the fundamental).
constexpr double kMembraneRatios[16] = {
    1.0, 1.593, 2.136, 2.296, 2.653, 2.918, 3.156, 3.501,
    3.600, 3.652, 4.060, 4.154, 4.230, 4.480, 4.600, 4.830};
} // namespace

// ---------------------------------------------------------------------------
// MalletVoice
// ---------------------------------------------------------------------------

void MalletVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    bank_ = ModalBank{};
    active_ = false;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    pitchRatio_ = 1.0;
    panL_ = panR_ = kSqrtHalf;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.045 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    rng_ = SplitMix64{};
    clickGain_ = clickEnv_ = 0.0f;
    clickDecay_ = 1.0f;
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = clickA2_ = 0.0f;
    clickAttackRemaining_ = 0;
    clickAttackTotal_ = 1;
}

void MalletVoice::start(uint64_t noteId, int midi, float velocity, const MalletParams& params,
                        double pitchRatio) {
    active_ = true;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    releaseGain_ = 1.0f;

    const double sr = sampleRate_;
    const double f0 = midiToHz(static_cast<double>(midi_));
    const double appliedPitchRatio = (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0;
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double velGain = std::pow(vel, 1.15);
    const double hardness = clampd(static_cast<double>(params.hardness) + 0.25 * (vel - 0.6), 0.0, 1.0);

    ModeSpec specs[kMaxModalModes];
    double weights[kMaxModalModes];
    int n = 0;
    double sumAbs = 0.0;

    for (int k = 0; k < 13; ++k) {
        const double ratio = kMalletRatios[k];
        const double fn = f0 * ratio;
        if (fn >= 0.45 * sr) {
            continue;
        }
        const double comb = 0.35 + 0.65 * std::fabs(std::sin(kPi * (k + 1) * 0.25));
        const double tilt = std::exp(-(1.0 - hardness) * 1.6 * (ratio - 1.0));
        const double weight = comb * tilt / std::pow(ratio, 0.65);
        weights[n] = weight;
        sumAbs += std::fabs(weight);
        specs[n].frequencyHz = fn;
        specs[n].amplitude = 0.0;
        specs[n].t60Seconds = 1.0;
        ++n;
    }
    if (n == 0) {
        specs[0] = {std::min(f0, 0.44 * sr), 0.0, 1.0};
        weights[0] = 1.0;
        sumAbs = 1.0;
        n = 1;
    }
    if (sumAbs < 1.0e-12) {
        sumAbs = 1.0;
    }

    double baseT60 = params.decaySeconds * std::exp2(-((static_cast<double>(midi_) - 60.0) / 36.0));
    baseT60 *= (1.12 - 0.28 * vel);
    baseT60 = clampd(baseT60, 0.12, 4.0);
    const double out = clampd(static_cast<double>(params.outputLevel), 0.0, 2.0) * velGain;

    for (int i = 0; i < n; ++i) {
        const double ratio = specs[i].frequencyHz / f0;
        specs[i].t60Seconds = std::max(0.03, baseT60 / (1.0 + 0.55 * (ratio - 1.0)));
        specs[i].amplitude = weights[i] / sumAbs * out;
    }

    bank_.configure(specs, n, sr, 1.0f);
    if (appliedPitchRatio != 1.0) {
        pitchRatio_ = bank_.retune(appliedPitchRatio);
    } else {
        pitchRatio_ = 1.0;
    }
    bank_.trigger(1.0);

    const double pan = clampd((static_cast<double>(midi_) - 62.0) / 40.0, -1.0, 1.0) * 0.30;
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));

    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.045 * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (baseT60 * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);

    clickGain_ = static_cast<float>(out * (0.10 + 0.22 * hardness));
    clickEnv_ = 1.0f;
    clickDecay_ = static_cast<float>(std::exp(-1.0 / (0.0022 * sr)));
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 6000.0 / sr));
    clickA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 1200.0 / sr));
    clickAttackTotal_ = std::max(1, static_cast<int>(std::lround(0.0004 * sr)));
    clickAttackRemaining_ = clickAttackTotal_;
    rng_ = SplitMix64(mixSeed(noteId, static_cast<uint64_t>(midi_) * 2654435761ULL + 17ULL));
}

void MalletVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0) {
        releasing_ = true;
    }
}

void MalletVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    active_ = true;
}

void MalletVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    pitchRatio_ = bank_.retune(pitchRatio);
}

float MalletVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void MalletVoice::addSamples(float* left, float* right, int frames) {
    if (!active_) {
        return;
    }

    for (int i = 0; i < frames; ++i) {
        float sample = bank_.processSample();

        if (clickEnv_ > 1.0e-5f) {
            const float white = rng_.bipolar();
            clickLp1_ += clickA1_ * (white - clickLp1_);
            clickLp2_ += clickA2_ * (clickLp1_ - clickLp2_);
            float attackGain = 1.0f;
            if (clickAttackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(clickAttackRemaining_) /
                                          static_cast<float>(clickAttackTotal_);
                attackGain = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                --clickAttackRemaining_;
            }
            sample += (clickLp1_ - clickLp2_) * clickEnv_ * clickGain_ * 1.5f * attackGain;
            clickEnv_ *= clickDecay_;
        }

        sample *= releaseGain_;
        bool ghostDone = false;
        if (ghostFadeRemaining_ > 0) {
            sample *= ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
            --ghostFadeRemaining_;
            ghostDone = (ghostFadeRemaining_ == 0);
        }
        if (!std::isfinite(sample)) {
            active_ = false;
            return;
        }

        left[i] += sample * panL_;
        right[i] += sample * panR_;
        if (ghostDone) {
            active_ = false;
            return;
        }

        if (releasing_) {
            releaseGain_ *= releaseCoeff_;
            if (releaseGain_ < 1.0e-5f) {
                active_ = false;
                return;
            }
        }
        ++ageSamples_;
        levelEstimate_ *= levelDecay_;
        if (levelEstimate_ < 1.0e-7f && ghostFadeRemaining_ == 0) {
            active_ = false;
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// MembraneVoice
// ---------------------------------------------------------------------------

void MembraneVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    bank_ = ModalBank{};
    active_ = false;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    panL_ = panR_ = kSqrtHalf;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.04 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    drop_ = dropEnv_ = 0.0f;
    dropDecay_ = 1.0f;
    thumpPhase_ = 0.0;
    thumpFrequencyHz_ = 0.0;
    baseThumpFrequencyHz_ = 0.0;
    pitchRatio_ = 1.0;
    thumpAmp_ = 0.0f;
    thumpEnv_ = 0.0f;
    thumpEnvDecay_ = 1.0f;
    rng_ = SplitMix64{};
    clickGain_ = clickEnv_ = 0.0f;
    clickDecay_ = 1.0f;
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = clickA2_ = 0.0f;
    clickAttackRemaining_ = 0;
    clickAttackTotal_ = 1;
}

void MembraneVoice::start(uint64_t noteId, int midi, float velocity, const MembraneParams& params,
                          double pitchRatio) {
    active_ = true;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    releaseGain_ = 1.0f;

    const double sr = sampleRate_;
    const double f0 = midiToHz(static_cast<double>(midi_));
    const double appliedPitchRatio = (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0;
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double velGain = std::pow(vel, 1.2);
    const double out = clampd(static_cast<double>(params.outputLevel), 0.0, 2.0) * velGain;

    double baseT60 = params.decaySeconds * (1.15 - 0.55 * clampd(params.damping, 0.0, 1.0));
    baseT60 *= std::exp2(-((static_cast<double>(midi_) - 60.0) / 36.0));
    baseT60 *= (1.12 - 0.28 * vel);
    baseT60 = clampd(baseT60, 0.06, 4.0);

    ModeSpec specs[kMaxModalModes];
    double weights[kMaxModalModes];
    int n = 0;
    double sumAbs = 0.0;
    for (int k = 0; k < 16; ++k) {
        const double ratio = kMembraneRatios[k];
        const double fn = f0 * ratio;
        if (fn >= 0.45 * sr) {
            continue;
        }
        const double weight = 1.0 / (1.0 + 0.35 * (ratio - 1.0));
        weights[n] = weight;
        sumAbs += weight;
        specs[n].frequencyHz = fn;
        specs[n].amplitude = 0.0;
        specs[n].t60Seconds = 1.0;
        ++n;
    }
    if (n == 0) {
        specs[0] = {std::min(f0, 0.44 * sr), 0.0, 1.0};
        weights[0] = 1.0;
        sumAbs = 1.0;
        n = 1;
    }
    if (sumAbs < 1.0e-12) {
        sumAbs = 1.0;
    }

    for (int i = 0; i < n; ++i) {
        const double ratio = specs[i].frequencyHz / f0;
        specs[i].t60Seconds = std::max(0.025, baseT60 / (1.0 + 0.85 * (ratio - 1.0)));
        specs[i].amplitude = weights[i] / sumAbs * out * 0.72;
    }
    bank_.configure(specs, n, sr, 1.0f);
    if (appliedPitchRatio != 1.0) {
        pitchRatio_ = bank_.retune(appliedPitchRatio);
    } else {
        pitchRatio_ = 1.0;
    }
    bank_.trigger(1.0);

    // Low thump: a sine phase accumulator with a real downward pitch glide
    // from f0*(1+pitchDrop) toward f0 over about 30 ms.
    drop_ = static_cast<float>(clampd(params.pitchDrop, 0.0, 0.15));
    dropEnv_ = 1.0f;
    dropDecay_ = static_cast<float>(std::exp(-1.0 / (0.03 * sr)));
    thumpPhase_ = 0.0;
    baseThumpFrequencyHz_ = std::min(f0, 0.44 * sr);
    thumpFrequencyHz_ = std::min(baseThumpFrequencyHz_ * pitchRatio_, 0.44 * sr);
    thumpAmp_ = static_cast<float>(out * 0.42);
    thumpEnv_ = 1.0f;
    thumpEnvDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (std::max(0.05, baseT60 * 0.65) * sr)));

    const double pan = clampd((static_cast<double>(midi_) - 48.0) / 36.0, -1.0, 1.0) * 0.26;
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));

    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.04 * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (baseT60 * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);

    clickGain_ = static_cast<float>(clampd(params.noiseLevel, 0.0, 2.0) * out * 0.5);
    clickEnv_ = 1.0f;
    clickDecay_ = static_cast<float>(std::exp(-1.0 / (0.0018 * sr)));
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 6000.0 / sr));
    clickA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 1800.0 / sr));
    clickAttackTotal_ = std::max(1, static_cast<int>(std::lround(0.0003 * sr)));
    clickAttackRemaining_ = clickAttackTotal_;
    rng_ = SplitMix64(mixSeed(noteId, static_cast<uint64_t>(midi_) * 2654435761ULL + 29ULL));
}

void MembraneVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0) {
        releasing_ = true;
    }
}

void MembraneVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    active_ = true;
}

void MembraneVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    pitchRatio_ = bank_.retune(pitchRatio);
    thumpFrequencyHz_ = std::min(baseThumpFrequencyHz_ * pitchRatio_, 0.44 * sampleRate_);
}

float MembraneVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void MembraneVoice::addSamples(float* left, float* right, int frames) {
    if (!active_) {
        return;
    }

    const double phaseScale = kTwoPi / sampleRate_;
    for (int i = 0; i < frames; ++i) {
        float sample = bank_.processSample();
        if (thumpAmp_ > 0.0f && thumpEnv_ > 1.0e-6f) {
            const double freqNow = thumpFrequencyHz_ *
                                   (1.0 + static_cast<double>(drop_) * static_cast<double>(dropEnv_));
            thumpPhase_ += phaseScale * freqNow;
            if (thumpPhase_ >= kTwoPi) {
                thumpPhase_ -= kTwoPi;
            }
            sample += thumpAmp_ * thumpEnv_ * fastSin2Pi(thumpPhase_);
            thumpEnv_ *= thumpEnvDecay_;
            dropEnv_ *= dropDecay_;
        }

        if (clickEnv_ > 1.0e-5f) {
            const float white = rng_.bipolar();
            clickLp1_ += clickA1_ * (white - clickLp1_);
            clickLp2_ += clickA2_ * (clickLp1_ - clickLp2_);
            float attackGain = 1.0f;
            if (clickAttackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(clickAttackRemaining_) /
                                          static_cast<float>(clickAttackTotal_);
                attackGain = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                --clickAttackRemaining_;
            }
            sample += (clickLp1_ - clickLp2_) * clickEnv_ * clickGain_ * 1.5f * attackGain;
            clickEnv_ *= clickDecay_;
        }

        sample *= releaseGain_;
        bool ghostDone = false;
        if (ghostFadeRemaining_ > 0) {
            sample *= ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
            --ghostFadeRemaining_;
            ghostDone = (ghostFadeRemaining_ == 0);
        }
        if (!std::isfinite(sample)) {
            active_ = false;
            return;
        }

        left[i] += sample * panL_;
        right[i] += sample * panR_;
        if (ghostDone) {
            active_ = false;
            return;
        }

        if (releasing_) {
            releaseGain_ *= releaseCoeff_;
            if (releaseGain_ < 1.0e-5f) {
                active_ = false;
                return;
            }
        }
        ++ageSamples_;
        levelEstimate_ *= levelDecay_;
        if (levelEstimate_ < 1.0e-7f && ghostFadeRemaining_ == 0) {
            active_ = false;
            return;
        }
    }
}

} // namespace proto
