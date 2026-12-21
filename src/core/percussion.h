#pragma once

#include "core/dsp_util.h"
#include "core/modal_bank.h"
#include "core/poly_instrument.h"

#include <cstddef>
#include <cstdint>

namespace proto {

struct MalletParams {
    float hardness = 0.62f;     // 0 = soft mallet, 1 = hard mallet
    float decaySeconds = 1.15f; // T60 scale at C4
    float outputLevel = 0.55f;
};

// Struck bar / bell-like voice: two nearly degenerate fundamental modes plus
// inharmonic bar partials and a short band-limited mallet click.
class MalletVoice {
public:
    MalletVoice() = default;

    void prepare(double sampleRate);
    // pitchRatio is an absolute frequency multiplier on top of midiToHz(midi).
    void start(uint64_t noteId, int midi, float velocity, const MalletParams& params,
               double pitchRatio = 1.0);
    void release();
    void beginFadeOut(int fadeSamples);
    // Live pitch change on an active voice (table retune or per-note bend).
    void setPitchRatio(double pitchRatio);
    double pitchRatio() const { return pitchRatio_; }

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return midi_; }
    uint64_t ageSamples() const { return ageSamples_; }
    float stealScore() const;

    void addSamples(float* left, float* right, int frames);
    int modalModeCount() const { return bank_.modeCount(); }
    // Heap bytes outside this object; inline storage is counted by PolyInstrument.
    std::size_t memoryBytes() const { return 0; }

private:
    ModalBank bank_{};
    double sampleRate_ = 48000.0;
    double pitchRatio_ = 1.0;
    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;
    bool active_ = false;
    bool releasing_ = false;
    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;

    SplitMix64 rng_{};
    float clickGain_ = 0.0f;
    float clickEnv_ = 0.0f;
    float clickDecay_ = 0.0f;
    float clickLp1_ = 0.0f;
    float clickLp2_ = 0.0f;
    float clickA1_ = 0.0f;
    float clickA2_ = 0.0f;
    int clickAttackRemaining_ = 0;
    int clickAttackTotal_ = 1;

    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

using MalletInstrument = PolyInstrument<MalletVoice, MalletParams, 8>;

struct MembraneParams {
    float decaySeconds = 0.9f;  // T60 scale at C4 before damping
    float damping = 0.6f;       // 0 = long ring, 1 = short damped stroke
    float pitchDrop = 0.03f;    // fractional downward pitch glide of the thump (3% fall over ~30 ms)
    float noiseLevel = 0.45f;   // relative level of the hand/finger click
    float outputLevel = 0.6f;
};

// Struck membrane / hand-drum voice: circular-membrane mode series plus a
// low thump with a short downward pitch glide and a brief click.
class MembraneVoice {
public:
    MembraneVoice() = default;

    void prepare(double sampleRate);
    // pitchRatio is an absolute frequency multiplier on top of midiToHz(midi).
    void start(uint64_t noteId, int midi, float velocity, const MembraneParams& params,
               double pitchRatio = 1.0);
    void release();
    void beginFadeOut(int fadeSamples);
    // Live pitch change on an active voice (table retune or per-note bend).
    void setPitchRatio(double pitchRatio);
    double pitchRatio() const { return pitchRatio_; }

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return midi_; }
    uint64_t ageSamples() const { return ageSamples_; }
    float stealScore() const;

    void addSamples(float* left, float* right, int frames);
    int modalModeCount() const { return bank_.modeCount(); }
    // Heap bytes outside this object; inline storage is counted by PolyInstrument.
    std::size_t memoryBytes() const { return 0; }

private:
    ModalBank bank_{};
    double sampleRate_ = 48000.0;
    double pitchRatio_ = 1.0;
    double baseThumpFrequencyHz_ = 0.0;
    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;
    bool active_ = false;
    bool releasing_ = false;
    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;
    float drop_ = 0.0f;
    float dropEnv_ = 0.0f;
    float dropDecay_ = 1.0f;
    double thumpPhase_ = 0.0;
    double thumpFrequencyHz_ = 0.0;
    float thumpAmp_ = 0.0f;
    float thumpEnv_ = 0.0f;
    float thumpEnvDecay_ = 1.0f;

    SplitMix64 rng_{};
    float clickGain_ = 0.0f;
    float clickEnv_ = 0.0f;
    float clickDecay_ = 0.0f;
    float clickLp1_ = 0.0f;
    float clickLp2_ = 0.0f;
    float clickA1_ = 0.0f;
    float clickA2_ = 0.0f;
    int clickAttackRemaining_ = 0;
    int clickAttackTotal_ = 1;

    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

using MembraneInstrument = PolyInstrument<MembraneVoice, MembraneParams, 8>;

} // namespace proto
