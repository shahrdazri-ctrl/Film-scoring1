#pragma once

#include "core/dsp_util.h"
#include "core/poly_instrument.h"

#include <cstdint>

namespace proto {

struct TestToneParams {
    float frequencyHz = 1000.0f;
    float amplitude = 0.25f; // -12.04 dBFS
    float releaseSeconds = 0.035f;
    float attackSeconds = 0.005f; // complements the 5 ms ghost fade on a steal
    float rightGain = 1.0f; // 1 = centred mono; 0 = hard left (for stereo-width probes)
    double startPhaseRadians = 0.0; // lets the harness keep phase continuous across steals
};

// Diagnostic 1 kHz sine voice that runs through the same PolyInstrument voice
// allocator and ghost-fade path as the instrument voices. Used only by the
// transitions gate harness. It is not part of the instrument signal path.
class TestToneVoice {
public:
    TestToneVoice() = default;

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
        active_ = false;
        releasing_ = false;
        ghostFadeRemaining_ = 0;
        ghostFadeTotal_ = 1;
        noteId_ = 0;
        ageSamples_ = 0;
        phase_ = 0.0;
        phaseInc_ = 0.0;
        baseFrequencyHz_ = 1000.0;
        pitchRatio_ = 1.0;
        amplitude_ = 0.0f;
        rightGain_ = 1.0f;
        articulationGain_ = 1.0f;
        artStart_ = artTarget_ = 1.0f;
        artRemaining_ = 0;
        artTotal_ = 1;
        releaseGain_ = 1.0f;
        releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
        attackRemaining_ = 0;
        attackTotal_ = 1;
    }

    void start(uint64_t noteId, int /*midi*/, float /*velocity*/, const TestToneParams& params,
               double pitchRatio = 1.0) {
        active_ = true;
        releasing_ = false;
        ghostFadeRemaining_ = 0;
        ghostFadeTotal_ = 1;
        noteId_ = noteId;
        ageSamples_ = 0;
        phase_ = std::fmod(params.startPhaseRadians, kTwoPi);
        if (phase_ < 0.0) {
            phase_ += kTwoPi;
        }
        baseFrequencyHz_ = static_cast<double>(params.frequencyHz);
        pitchRatio_ = (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0;
        phaseInc_ = 2.0 * kPi * baseFrequencyHz_ * pitchRatio_ / sampleRate_;
        amplitude_ = params.amplitude;
        rightGain_ = std::isfinite(params.rightGain) ? std::clamp(params.rightGain, 0.0f, 1.0f) : 1.0f;
        articulationGain_ = 1.0f;
        artStart_ = artTarget_ = 1.0f;
        artRemaining_ = 0;
        artTotal_ = 1;
        releaseGain_ = 1.0f;
        releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (std::max(0.001f, params.releaseSeconds) * sampleRate_)));
        attackTotal_ = std::max(1, static_cast<int>(std::lround(std::max(0.0f, params.attackSeconds) * sampleRate_)));
        attackRemaining_ = attackTotal_;
    }

    void release() {
        if (active_ && ghostFadeRemaining_ == 0) {
            releasing_ = true;
        }
    }

    void beginFadeOut(int fadeSamples) {
        const int fade = std::max(1, fadeSamples);
        ghostFadeRemaining_ = fade;
        ghostFadeTotal_ = fade;
        active_ = true;
    }

    void setPitchRatio(double pitchRatio) {
        if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
            return;
        }
        pitchRatio_ = pitchRatio;
        phaseInc_ = 2.0 * kPi * baseFrequencyHz_ * pitchRatio_ / sampleRate_;
    }

    double pitchRatio() const { return pitchRatio_; }

    // Raised-cosine articulation gain ramp. `level` is a multiplier on the
    // voice amplitude (clamped to [0, 4]); <= 1 sample snaps to the target.
    void setArticulationLevel(float level, int fadeSamples) {
        const float target = std::isfinite(level) ? std::clamp(level, 0.0f, 4.0f) : 1.0f;
        if (fadeSamples <= 1) {
            articulationGain_ = target;
            artStart_ = target;
            artTarget_ = target;
            artRemaining_ = 0;
            artTotal_ = 1;
            return;
        }
        artStart_ = articulationGain_;
        artTarget_ = target;
        artRemaining_ = fadeSamples;
        artTotal_ = fadeSamples;
    }

    float articulationLevel() const { return articulationGain_; }

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return 69; }
    uint64_t ageSamples() const { return ageSamples_; }
    std::size_t memoryBytes() const { return 0; }

    // Held test tones keep equal score so the first-in-index voice is stolen
    // deterministically (the transitions test intentionally uses one slot).
    float stealScore() const {
        if (ghostFadeRemaining_ > 0) {
            return 0.0f;
        }
        return 1.0f;
    }

    void addSamples(float* left, float* right, int frames) {
        if (!active_) {
            return;
        }
        for (int i = 0; i < frames; ++i) {
            float sample = amplitude_ * static_cast<float>(std::sin(phase_)) * releaseGain_;
            phase_ += phaseInc_;
            if (phase_ >= kTwoPi) {
                phase_ -= kTwoPi;
            }
            // Complementary raised-cosine fade-in. With phase-continuous
            // replacement it sums exactly with the ghost's fade-out to unity.
            if (attackRemaining_ > 0) {
                sample *= 1.0f - ghostFadeGain(attackRemaining_, attackTotal_);
                --attackRemaining_;
            }
            bool ghostDone = false;
            if (ghostFadeRemaining_ > 0) {
                sample *= ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
                --ghostFadeRemaining_;
                ghostDone = (ghostFadeRemaining_ == 0);
            }
            if (artRemaining_ > 0) {
                const float weight = ghostFadeGain(artRemaining_, artTotal_);
                articulationGain_ = artTarget_ + (artStart_ - artTarget_) * weight;
                --artRemaining_;
                if (artRemaining_ == 0) {
                    articulationGain_ = artTarget_;
                }
            }
            sample *= articulationGain_;
            left[i] += sample;
            right[i] += sample * rightGain_;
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
        }
    }

private:
    double sampleRate_ = 48000.0;
    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    bool active_ = false;
    bool releasing_ = false;
    double phase_ = 0.0;
    double phaseInc_ = 0.0;
    double baseFrequencyHz_ = 1000.0;
    double pitchRatio_ = 1.0;
    float amplitude_ = 0.0f;
    float rightGain_ = 1.0f;
    float articulationGain_ = 1.0f;
    float artStart_ = 1.0f;
    float artTarget_ = 1.0f;
    int artRemaining_ = 0;
    int artTotal_ = 1;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    int attackRemaining_ = 0;
    int attackTotal_ = 1;
    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

class TestToneInstrument : public PolyInstrument<TestToneVoice, TestToneParams, 8> {
public:
    using PolyInstrument<TestToneVoice, TestToneParams, 8>::PolyInstrument;

    // Crossfades the articulation gain of every active tone and ghost.
    void setArticulationLevel(float level, int fadeSamples) {
        for (auto& voice : voices_) {
            if (voice.isActive()) {
                voice.setArticulationLevel(level, fadeSamples);
            }
        }
        for (auto& ghost : ghosts_) {
            if (ghost.isActive()) {
                ghost.setArticulationLevel(level, fadeSamples);
            }
        }
    }
};

} // namespace proto
