#pragma once

#include "core/dsp_util.h"
#include "core/poly_instrument.h"

#include <cstddef>
#include <cstdint>

namespace proto {

// Cinematic sound-design modes. All are procedural: band-limited oscillators,
// filtered noise, pitch sweeps, pulse triggers and high-Q inharmonic resonators.
enum class CinematicMode : int {
    Drone = 0,   // evolving dark drone bed
    Tension = 1, // dissonant bed + tempo-synced metallic pulse
    Riser = 2,   // tonal/noise riser with opening filter and width
    Whoosh = 3,  // pan-travelling stereo noise/tonal pass-by
    Impact = 4,  // trailer impact: sub drop, growl, metal cluster, transient
    Braam = 5,   // low-brass/braam hybrid stack with formants and drive
};

inline constexpr int kCinematicModeCount = 6;

const char* cinematicModeName(CinematicMode mode);

struct CinematicParams {
    bool enabled = false;
    CinematicMode mode = CinematicMode::Drone;
    float outputLevel = 0.55f;
    float brightness = 0.50f;
    float motion = 0.35f;
    float noiseMix = 0.25f;
    float subMix = 0.45f;
    float metallicMix = 0.30f;
    float drive = 0.20f;
    float width = 0.80f;
    float attackSeconds = 0.8f;
    float releaseSeconds = 1.2f;
    float durationSeconds = 5.0f;
    float rateHz = 2.0f;
    float clusterSemitones = 0.0f;
    float detuneCents = 10.0f;
    float pitchStartSemitones = 0.0f;
    float pitchEndSemitones = 12.0f;
    float sweepStartHz = 180.0f;
    float sweepEndHz = 8000.0f;
    float formantHz = 850.0f;
    float panTravel = 0.0f;
};

// Pure, idempotent sanitizer. Non-finite values fall back to defaults.
CinematicParams normalizeCinematicParams(const CinematicParams& params);

// Exact field comparison for preset equality checks.
bool cinematicParamsEqual(const CinematicParams& a, const CinematicParams& b);

class CinematicVoice {
public:
    CinematicVoice() = default;

    void prepare(double sampleRate);
    void start(uint64_t noteId, int midi, float velocity, const CinematicParams& params,
               double pitchRatio = 1.0);
    void release();
    void beginFadeOut(int fadeSamples);
    void setPitchRatio(double pitchRatio);
    double pitchRatio() const { return pitchRatioTarget_; }

    bool isActive() const { return active_; }
    bool isReleasing() const { return releasing_ || ghostFadeRemaining_ > 0; }
    uint64_t noteId() const { return noteId_; }
    int midi() const { return midi_; }
    uint64_t ageSamples() const { return ageSamples_; }
    float stealScore() const;
    float progress() const;

    void addSamples(float* left, float* right, int frames);
    std::size_t memoryBytes() const { return 0; }

private:
    struct Svf {
        double ic1 = 0.0;
        double ic2 = 0.0;

        void reset() {
            ic1 = 0.0;
            ic2 = 0.0;
        }
        void process(double x, double g, double k, double& lp, double& bp, double& hp) {
            const double a1 = 1.0 / (1.0 + g * (g + k));
            const double a2 = g * a1;
            const double a3 = g * a2;
            const double v3 = x - ic2;
            const double v1 = a1 * ic1 + a2 * v3;
            const double v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0 * v1 - ic1;
            ic2 = 2.0 * v2 - ic2;
            if (ic1 < 1.0e-25 && ic1 > -1.0e-25) {
                ic1 = 0.0;
            }
            if (ic2 < 1.0e-25 && ic2 > -1.0e-25) {
                ic2 = 0.0;
            }
            lp = v2;
            bp = v1;
            hp = x - k * v1 - v2;
        }
    };

    void resetState();
    void resetFilters();
    double gFor(double hz) const;
    double kFor(double q) const;
    static double sawOsc(double& phase, double dt);
    static void panGains(double pan, double& panL, double& panR);
    void triggerTick();

    double sampleRate_ = 48000.0;
    double invSampleRate_ = 1.0 / 48000.0;
    bool active_ = false;
    bool releasing_ = false;
    uint64_t noteId_ = 0;
    int midi_ = 60;
    uint64_t ageSamples_ = 0;

    CinematicParams p_{};
    double velocity_ = 0.8;
    double nominalHz_ = 261.6255653;
    double pitchRatioTarget_ = 1.0;
    double pitchRatioCurrent_ = 1.0;
    double pitchSmoothCoef_ = 0.01;

    double env_ = 0.0;
    uint64_t attackSamples_ = 1;
    uint64_t releaseSamples_ = 1;
    uint64_t releaseRemaining_ = 0;
    uint64_t releaseTotal_ = 1;
    uint64_t durationSamples_ = 1;
    double releaseStartEnv_ = 0.0;
    double holdProgress_ = 0.0;

    uint64_t earlyReleaseTotal_ = 0;
    uint64_t earlyReleaseRemaining_ = 0;

    int ghostFadeRemaining_ = 0;
    int ghostFadeTotal_ = 1;

    SplitMix64 rng_{};
    double phase_[16]{};
    double phaseSub_ = 0.0;
    double phaseSub2_ = 0.0;
    double phaseLfo1_ = 0.0;
    double phaseLfo2_ = 0.0;
    double phaseLfo3_ = 0.0;
    double pulsePhase_ = 0.0;
    double tickPhase_ = 0.0;
    double tickEnv_ = 0.0;
    double tickAccent_ = 1.0;
    double tickPan_ = 0.0;
    int tickIndex_ = 0;

    Svf svfL_[6]{};
    Svf svfR_[6]{};
    double g_[8]{};
    double k_[8]{};
    double tickDecay_ = 0.0;

    // Impact modal cluster.
    double resY1_[8]{};
    double resY2_[8]{};
    double resC1_[8]{};
    double resC2_[8]{};
    double resGain_[8]{};
    double resPanL_[8]{};
    double resPanR_[8]{};
    double impactStartHz_ = 80.0;
    double impactEndHz_ = 30.0;
    double impactDropTau_ = 0.18;
    double impactBodyHz_ = 1.0;

    double levelEstimate_ = 0.0;
};

// Polyphonic cinematic instrument. One shared parameter set is applied to new
// voices; voices already playing keep the parameters they started with.
class CinematicInstrument : public PolyInstrument<CinematicVoice, CinematicParams, 8> {
public:
    using Base = PolyInstrument<CinematicVoice, CinematicParams, 8>;
    explicit CinematicInstrument(double sampleRate = 48000.0, int maxVoices = 16,
                                 CinematicParams params = CinematicParams{})
        : Base(sampleRate, maxVoices, params) {}
};

} // namespace proto
