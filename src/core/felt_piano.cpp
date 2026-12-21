#include "core/felt_piano.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {
constexpr float kSqrtHalf = 0.7071067811865475f;

inline float velocityGain(float velocity) {
    return std::pow(std::max(velocity, 0.001f), 1.3f);
}
} // namespace

double FeltPianoVoice::fundamentalT60Design(int midi) {
    return clampd(7.5 * std::exp2(-(static_cast<double>(midi) - 45.0) / 24.0), 1.0, 8.0);
}

void FeltPianoVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    bank_ = ModalBank{};
    active_ = false;
    releasing_ = false;
    hammerActive_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    velocity_ = 0.0f;
    panL_ = panR_ = kSqrtHalf;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    t60Fund_ = 4.0f;
    pitchRatio_ = 1.0;
    rng_ = SplitMix64{};
    noiseGain_ = 0.0f;
    noiseEnv_ = 0.0f;
    noiseDecay_ = 1.0f;
    noiseLp1_ = noiseLp2_ = 0.0f;
    noiseA1_ = noiseA2_ = 0.0f;
    noiseAttackRemaining_ = 0;
    noiseAttackTotal_ = 1;
}

void FeltPianoVoice::start(uint64_t noteId, int midi, float velocity, const FeltPianoParams& params,
                           double pitchRatio) {
    active_ = true;
    releasing_ = false;
    hammerActive_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    velocity_ = std::clamp(velocity, 0.001f, 1.0f);
    releaseGain_ = 1.0f;

    const double sr = sampleRate_;
    const double f0 = midiToHz(static_cast<double>(midi_));
    const double appliedPitchRatio = (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0;
    const double vel = static_cast<double>(velocity_);
    const double velGain = std::pow(vel, 1.3);
    const double felt = clampd(static_cast<double>(params.felt), 0.0, 1.0);

    // Stiffer strings in the treble: B grows with pitch, giving realistic
    // stretched upper partials. Mode 1 stays at exactly f0.
    const double stiffness = 0.00008 + 0.00030 * std::pow(f0 / 440.0, 1.3);
    const double hammerPosition = 0.118; // fraction of speaking length
    // Felt lowers the hammer spectrum's corner; velocity opens it again.
    const double hammerCornerHz = 500.0 + 4200.0 * vel * (1.0 - 0.82 * felt);

    const int requested = std::clamp(params.modes, 1, kMaxModalModes);
    ModeSpec specs[kMaxModalModes];
    double weights[kMaxModalModes];
    int n = 0;
    double sumAbs = 0.0;

    for (int k = 1; k <= requested; ++k) {
        const double dk = static_cast<double>(k);
        // Anchor mode 1 exactly at f0, then stretch upper partials relative to it.
        const double fn = dk * f0 * std::sqrt((1.0 + stiffness * dk * dk) / (1.0 + stiffness));
        if (fn >= 0.45 * sr) {
            break;
        }
        const double comb = std::sin(kPi * dk * hammerPosition);
        const double ratio = fn / hammerCornerHz;
        const double hammerSpectrum = 1.0 / (1.0 + ratio * ratio);
        double weight = comb * hammerSpectrum / std::pow(dk, 0.85);
        if (std::fabs(weight) < 1.0e-10) {
            weight = 0.0;
        }
        weights[n] = weight;
        sumAbs += std::fabs(weight);
        specs[n].frequencyHz = fn;
        specs[n].amplitude = 0.0;
        specs[n].t60Seconds = 1.0;
        ++n;
    }

    if (n == 0) {
        // Extremely high notes at low sample rates still fall back to f0.
        specs[0].frequencyHz = std::min(f0, 0.44 * sr);
        weights[0] = 1.0;
        sumAbs = 1.0;
        n = 1;
    }
    if (sumAbs < 1.0e-12) {
        sumAbs = 1.0;
    }

    t60Fund_ = clampd(fundamentalT60Design(midi_) * clampd(static_cast<double>(params.decayScale), 0.25, 4.0),
                      0.25, 40.0);
    const double outputLevel = clampd(static_cast<double>(params.outputLevel), 0.0, 2.0);
    for (int i = 0; i < n; ++i) {
        const double fn = specs[i].frequencyHz;
        const double modeIndex = static_cast<double>(i);
        const double t60 = std::max(
            0.04, t60Fund_ / (1.0 + 0.14 * modeIndex + 0.45 * (fn / 4000.0) * (fn / 4000.0)));
        specs[i].t60Seconds = t60;
        specs[i].amplitude = weights[i] / sumAbs * outputLevel * velGain;
    }

    bank_.configure(specs, n, sr, 1.0f);
    if (appliedPitchRatio != 1.0) {
        pitchRatio_ = bank_.retune(appliedPitchRatio);
    } else {
        pitchRatio_ = 1.0;
    }
    bank_.trigger(1.0);

    // Slight constant-power pan based on register: low notes left, high notes right.
    const double pan = clampd((static_cast<double>(midi_) - 60.0) / 42.0, -1.0, 1.0) * 0.22;
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));

    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (t60Fund_ * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);

    if (params.hammerNoise) {
        hammerActive_ = true;
        noiseEnv_ = 1.0f;
        noiseDecay_ = static_cast<float>(std::exp(-1.0 / (0.006 * sr)));
        noiseGain_ = params.hammerNoiseLevel * static_cast<float>(velGain);
        noiseLp1_ = 0.0f;
        noiseLp2_ = 0.0f;
        noiseA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 3000.0 / sr));
        noiseA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 400.0 / sr));
        noiseAttackTotal_ = std::max(1, static_cast<int>(std::lround(0.0008 * sr)));
        noiseAttackRemaining_ = noiseAttackTotal_;
        rng_ = SplitMix64(mixSeed(noteId, static_cast<uint64_t>(midi_) * 2654435761ULL));
    }
}

void FeltPianoVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0) {
        releasing_ = true;
    }
}

void FeltPianoVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    active_ = true;
}

void FeltPianoVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    pitchRatio_ = bank_.retune(pitchRatio);
}

float FeltPianoVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void FeltPianoVoice::addSamples(float* left, float* right, int frames) {
    if (!active_) {
        return;
    }

    for (int i = 0; i < frames; ++i) {
        float sample = bank_.processSample();

        if (hammerActive_) {
            const float white = rng_.bipolar();
            noiseLp1_ += noiseA1_ * (white - noiseLp1_);
            noiseLp2_ += noiseA2_ * (noiseLp1_ - noiseLp2_);
            float attackGain = 1.0f;
            if (noiseAttackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(noiseAttackRemaining_) /
                                          static_cast<float>(noiseAttackTotal_);
                attackGain = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                --noiseAttackRemaining_;
            }
            sample += (noiseLp1_ - noiseLp2_) * noiseEnv_ * noiseGain_ * 1.6f * attackGain;
            noiseEnv_ *= noiseDecay_;
            if (noiseEnv_ < 1.0e-5f) {
                hammerActive_ = false;
            }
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
