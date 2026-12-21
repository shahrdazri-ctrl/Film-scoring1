#pragma once

#include "core/dsp_util.h"
#include "core/modal_bank.h"
#include "core/poly_instrument.h"

#include <cstddef>
#include <cstdint>

namespace proto {

struct FeltPianoParams {
    int modes = 32;                 // 24–48 is the blueprint range; 32 is the prototype default
    float felt = 0.72f;             // 0 = bright hammer, 1 = very soft felt
    bool hammerNoise = true;        // short procedural hammer thump
    float hammerNoiseLevel = 0.35f; // relative level of the thump
    float outputLevel = 0.55f;      // amplitude calibration
    float decayScale = 1.0f;        // multiplier on the pitch-dependent T60 design
};

// One felt-piano voice: stiff-string modal bank + felt-shaped hammer spectrum +
// short deterministic hammer noise + smooth release damper.
class FeltPianoVoice {
public:
    FeltPianoVoice() = default;

    void prepare(double sampleRate);
    // pitchRatio is an absolute frequency multiplier on top of midiToHz(midi).
    void start(uint64_t noteId, int midi, float velocity, const FeltPianoParams& params,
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

    // Diagnostics used by the gate harness and profile tool.
    int modalModeCount() const { return bank_.modeCount(); }
    double t60Fundamental() const { return t60Fund_; }
    // Heap bytes owned outside this voice object (inline storage is counted
    // by PolyInstrument::memoryBytes via sizeof(Voice)).
    std::size_t memoryBytes() const { return 0; }

    static double fundamentalT60Design(int midi);

private:
    ModalBank bank_{};
    double sampleRate_ = 48000.0;
    double pitchRatio_ = 1.0;

    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;

    bool active_ = false;
    bool releasing_ = false;
    bool hammerActive_ = false;

    float velocity_ = 0.0f;
    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;
    float t60Fund_ = 4.0f;

    // Deterministic hammer noise (band-limited, short).
    SplitMix64 rng_{};
    float noiseGain_ = 0.0f;
    float noiseEnv_ = 0.0f;
    float noiseDecay_ = 0.0f;
    float noiseLp1_ = 0.0f;
    float noiseLp2_ = 0.0f;
    float noiseA1_ = 0.0f;
    float noiseA2_ = 0.0f;
    int noiseAttackRemaining_ = 0;
    int noiseAttackTotal_ = 1;

    // Linear fade used only when this voice lives in a ghost slot.
    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

using FeltPianoInstrument = PolyInstrument<FeltPianoVoice, FeltPianoParams, 8>;

} // namespace proto
