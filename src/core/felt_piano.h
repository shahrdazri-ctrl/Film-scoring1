#pragma once

#include "core/body_resonator.h"
#include "core/dsp_util.h"
#include "core/modal_bank.h"
#include "core/poly_instrument.h"

#include <cstddef>
#include <cstdint>

namespace proto {

struct FeltPianoParams {
    int modes = 32;                 // main stiff-string partials (24-48); the first 8 get detuned twins
    float felt = 0.72f;             // 0 = bright hammer, 1 = very soft felt
    bool hammerNoise = true;        // short procedural hammer thump
    float hammerNoiseLevel = 0.35f; // relative level of the thump
    float outputLevel = 0.55f;      // amplitude calibration
    float decayScale = 1.0f;        // multiplier on the pitch-dependent T60 design
    // P1 voicing defaults (normalized on preset load):
    float bodyMix = 0.125f;           // soundboard resonance mix
    float unisonLevelScale = 1.0f;    // unison-twin amplitude scale
    float unisonDetuneScale = 1.0f;   // unison-twin detune scale
    float twinPhaseRandom = 0.0f;     // 0 = phase zero twins, 1 = full random phase
    float attackScale = 1.0f;         // felt hammer-contact time scale
    double releaseSeconds = 0.035;    // damper time constant
    float damperNoiseScale = 1.0f;    // damper-release noise level scale
    float stereoSpread = 1.0f;        // register/twin pan spread scale
    float octaveStretchCents = 0.0f;  // piano-only octave stretch, cents per octave
    float bodyScale = 1.0f;           // soundboard frequency scale (0.5-1.5)
    float sympatheticLevel = 1.0f;    // sympathetic string mode amplitude scale (0-2)
};

// One felt-piano voice: stiff-string modal bank + detuned unison twins (the
// free-string "chorus" and double decay of a real piano), three quiet
// sympathetic string modes (fifth, octave, twelfth), a six-band driven wooden
// soundboard, velocity-dependent felt hammer spectrum/contact and thump, and a
// soft damper-release noise. Mode 1 of the main bank stays anchored at exactly
// f0, and single-mode calibration probes stay single-mode.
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
    int modalModeCount() const { return bank_.modeCount() + twinBank_.modeCount(); }
    int mainModeCount() const { return bank_.modeCount(); }
    // Partner bank: unison twins plus sympathetic string modes.
    int twinModeCount() const { return twinBank_.modeCount(); }
    int sympatheticModeCount() const { return sympatheticModes_; }
    double t60Fundamental() const { return t60Fund_; }
    // Heap bytes owned outside this voice object (inline storage is counted
    // by PolyInstrument::memoryBytes via sizeof(Voice)).
    std::size_t memoryBytes() const { return 0; }

    static double fundamentalT60Design(int midi);

private:
    ModalBank bank_{};
    ModalBank twinBank_{};
    BodyResonatorT<8> body_{};
    BodyResonatorT<8> twinBody_{};
    double sampleRate_ = 48000.0;
    double pitchRatio_ = 1.0;

    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;

    bool active_ = false;
    bool releasing_ = false;
    bool hammerActive_ = false;
    bool twinActive_ = false;

    float velocity_ = 0.0f;
    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float twinPanL_ = 0.70710678f;
    float twinPanR_ = 0.70710678f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;
    float t60Fund_ = 4.0f;
    float releaseNoiseLevel_ = 0.0f;

    // Soft hammer-contact envelope applied to the modal strings.
    int attackRemaining_ = 0;
    int attackTotal_ = 1;

    // Deterministic hammer noise and damper-release noise.
    SplitMix64 rng_{};
    float noiseGain_ = 0.0f;
    float noiseEnv_ = 0.0f;
    float noiseDecay_ = 0.0f;
    float noiseBrushGain_ = 0.72f;
    float noiseThumpGain_ = 0.45f;
    int sympatheticModes_ = 0;
    float noiseLp1_ = 0.0f;
    float noiseLp2_ = 0.0f;
    float noiseA1_ = 0.0f;
    float noiseA2_ = 0.0f;
    int noiseAttackRemaining_ = 0;
    int noiseAttackTotal_ = 1;

    bool releaseNoiseActive_ = false;
    float releaseNoiseGain_ = 0.0f;
    float releaseNoiseEnv_ = 0.0f;
    float releaseNoiseDecay_ = 1.0f;
    float releaseNoiseLp1_ = 0.0f;
    float releaseNoiseLp2_ = 0.0f;
    float releaseNoiseA1_ = 0.0f;
    float releaseNoiseA2_ = 0.0f;
    int releaseNoiseAttackRemaining_ = 0;
    int releaseNoiseAttackTotal_ = 1;

    // Linear fade used only when this voice lives in a ghost slot.
    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;
};

using FeltPianoInstrument = PolyInstrument<FeltPianoVoice, FeltPianoParams, 8>;

} // namespace proto
