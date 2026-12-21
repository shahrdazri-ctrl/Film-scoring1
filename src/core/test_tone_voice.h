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
        amplitude_ = 0.0f;
        releaseGain_ = 1.0f;
        releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
        attackRemaining_ = 0;
        attackTotal_ = 1;
    }

    void start(uint64_t noteId, int /*midi*/, float /*velocity*/, const TestToneParams& params) {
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
        phaseInc_ = 2.0 * kPi * static_cast<double>(params.frequencyHz) / sampleRate_;
        amplitude_ = params.amplitude;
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

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return 69; }
    uint64_t ageSamples() const { return ageSamples_; }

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
            left[i] += sample;
            right[i] += sample;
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
    float amplitude_ = 0.0f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    int attackRemaining_ = 0;
    int attackTotal_ = 1;
    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

using TestToneInstrument = PolyInstrument<TestToneVoice, TestToneParams, 8>;

} // namespace proto
