#pragma once

#include "core/body_resonator.h"
#include "core/dsp_util.h"
#include "core/modal_bank.h"
#include "core/poly_instrument.h"
#include "core/sine_table.h"

#include <cstddef>
#include <cstdint>

namespace proto {

enum class BarMaterial { Wood, Alloy, Glass, Legacy };

struct MalletParams {
    float hardness = 0.62f;     // 0 = soft mallet, 1 = hard mallet
    float decaySeconds = 1.15f; // T60 scale at C4
    float outputLevel = 0.55f;
    // P1 voicing (neutral defaults preserve the original sound):
    double strikePosition = 0.23;   // strike weighting fraction
    float contactSecondsScale = 1.0f;
    float clickLevelScale = 1.0f;
    float bodyMix = 0.10f;
    float bodyScale = 1.0f;
    double releaseSeconds = 0.045;
    float stereoSpread = 0.0f;      // 0 = original pan; >0 widens pan spread
    uint64_t strikeSeed = 0; // zero uses the owning note ID
    BarMaterial material = BarMaterial::Legacy;
};

// Ratio of mono modal levels for two mallet parameter sets at the same note
// and velocity. Used to trim per-note variation so its overall level stays
// close to the unvaried preset.
double malletVariationLevelGain(const MalletParams& base, const MalletParams& varied, int midi,
                                float velocity, double sampleRate);

// Struck bar / bell-like voice: paired near-degenerate fundamental and upper
// partials, progressively faster high-partial decay, mallet-contact low-pass,
// driven wooden/bar body colour and a hardness/velocity-dependent mallet click.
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
    BodyResonator body_{};
    double sampleRate_ = 48000.0;
    double pitchRatio_ = 1.0;
    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;
    bool active_ = false;
    bool releasing_ = false;
    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float sideL_ = 0.0f;
    float sideR_ = 0.0f;
    bool useDoubletSide_ = false;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 1.0f;
    float levelEstimate_ = 0.0f;
    float levelDecay_ = 1.0f;
    float levelVelocityScale_ = 1.0f;

    int attackRemaining_ = 0;
    int attackTotal_ = 1;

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
    float pitchDrop = 0.03f;    // fractional downward tension glide after a stroke
    float noiseLevel = 0.45f;   // relative level of the hand/finger click
    float outputLevel = 0.6f;
    // P1 voicing (neutral defaults preserve the original sound):
    float strikePosition = 0.0f;     // 0 = legacy weighting; >0 applies strike comb
    double contactSeconds = 0.0;     // 0 = instant contact; >0 softened contact attack
    float cavityLevelScale = 1.0f;
    float thumpLevelScale = 1.0f;
    float bodyMix = 0.11f;
    float bodyScale = 1.0f;
    double releaseSeconds = 0.04;
    float stereoSpread = 0.0f;        // 0 = original pan; >0 widens pan spread
    uint64_t strikeSeed = 0; // zero uses the owning note ID
    bool radialModes = false;
    float azimuth = .57f; // radians from the first shell axis
};

// Struck membrane / hand-drum voice: circular-membrane mode series with split
// doublets, velocity-dependent spectral tilt, driven shell/body resonances, a
// low thump with downward pitch glide, a sub-octave air-cavity mode and a
// velocity-dependent strike click. The modal bank itself glides down with
// tension over the first 50 ms, then settles at the exact tuned pitch.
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
    double targetPitchRatio() const { return targetPitchRatio_; }
    double modalPitchRatio() const { return bank_.pitchRatio(); }
    bool pitchGlideActive() const { return pitchGlideElapsed_ < pitchGlideTotal_; }

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return midi_; }
    uint64_t ageSamples() const { return ageSamples_; }
    float stealScore() const;

    void addSamples(float* left, float* right, int frames);
    int modalModeCount() const { return bank_.modeCount(); }
    // Diagnostics for the gate harness: base configured frequency ratio to f0
    // and whether the mode is a split doublet partner routed to the side sum.
    double modalModeRatio(int index) const {
        if (!active_ || index < 0 || index >= bank_.modeCount()) {
            return 0.0;
        }
        return bank_.modeFrequency(index) / midiToHz(static_cast<double>(midi_));
    }
    bool modalModeIsSide(int index) const { return bank_.sideWeight(index) > 0.5; }
    // Heap bytes outside this object; inline storage is counted by PolyInstrument.
    std::size_t memoryBytes() const { return 0; }

private:
    ModalBank bank_{};
    BodyResonator body_{};
    double sampleRate_ = 48000.0;
    double pitchRatio_ = 1.0;
    double targetPitchRatio_ = 1.0;
    double baseThumpFrequencyHz_ = 0.0;
    double pitchGlideDrop_ = 0.0;
    int pitchGlideElapsed_ = 0;
    int pitchGlideTotal_ = 1;
    uint64_t noteId_ = 0;
    uint64_t ageSamples_ = 0;
    int midi_ = 60;
    bool active_ = false;
    bool releasing_ = false;
    float panL_ = 0.70710678f;
    float panR_ = 0.70710678f;
    float sideL_ = 0.0f;
    float sideR_ = 0.0f;
    bool useDoubletSide_ = false;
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
    int contactRemaining_ = 0;
    int contactTotal_ = 1;

    // A separate, short shell impulse. Air and skin pitch can glide
    // without retuning the wooden rim.
    BodyResonator shell_{};
    int shellRemaining_ = 0, shellAttack_ = 0;
    float shellDrive_ = 0;

    // Sub-octave kettle/air-cavity mode.
    float airDrive_ = 0, airState_ = 0, airRate_ = 0;
    double cavityPhase_ = 0.0;
    double cavityFrequencyHz_ = 0.0;
    float cavityAmp_ = 0.0f;
    float cavityEnv_ = 0.0f;
    float cavityEnvDecay_ = 1.0f;
    const float* sineTable_ = nullptr;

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
