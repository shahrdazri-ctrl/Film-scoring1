#pragma once

#include "strata/controls.h"
#include "core/dsp_util.h"

#include <array>
#include <cstdint>

namespace strata {

// Phase-coherent bass, detuned analogue overtones, PM and swept noise.
// A call to prepare() builds shared analytic tables outside the audio path.
// Controls, envelopes and the pulser advance independently of host block size.
class Kinetic {
public:
    void prepare(double sampleRate);
    void reset();
    bool playing() const noexcept;
    void noteOn(uint32_t id, float frequencyHz, float velocity, uint64_t take = 0);
    void connect(uint32_t id, float velocity);
    void noteOff(uint32_t id);
    void retune(uint32_t id, float frequencyHz);
    void sync(double beats);
    void renderAdd(float* left, float* right, int frames,
                   const Performance& performance, const KineticParams& params);

private:
    struct Bank;

    struct Ramp {
        float value = 0.f;
        float step = 0.f;
        void aim(float end, float inverseSamples, bool snap);
        float next() { return value += step; }
    };

    // Topology-preserving state variable filter integrators.
    struct Filter {
        float s1 = 0.f, s2 = 0.f;
        float low(float x, float g, float d);
        float band(float x, float g, float d);
        float high(float x, float g, float k);
    };

    // A stroke changes the velocity of a mode, leaving its displacement
    // continuous. The ringing body keeps its tuning between clock edges.
    struct Mode {
        float x = 0, y = 0, c = 0, s = 0;
        void strike(double rate, float hz, float decay, float speed);
        float next();
    };

    struct Voice {
        uint32_t id = 0;
        bool active = false, fresh = true, released = false;
        int fade = 0;
        double age = 0.0, sweepProgress = 0.0;
        float pitch = 0.f, target = 0.f, velocity = 0.f, anchor = 0, arrival = 0.f;
        float attack = 0.f, tail = 1.f;
        float driftRate = 0.f, driftStart = 0.f;
        float transient = 1.f, lastPulse = 0.f;
        float gateLevel = 0.f;
        int ring = 0;
        std::array<Mode, 3> modes{};
        proto::SplitMix64 noise{};
        uint32_t phase = 0, metalPhase = 0;
        std::array<uint32_t, 4> stack{};
        std::array<float, 4> spread{};
        Ramp gain, increment, octave, fundamental, saw, cloud, sub;
        Ramp growl, breeze, edgeCut;
        Ramp shimmer, overtone, glint;
        Ramp throat, ridge, formantGain;
        Filter bore, lip;
        Ramp pmDepth, pmGain, metal, duty, pwm, noiseGain, noiseCut, cut, damping;
        Filter toneMid, toneSide, airMid, airSide, edgeAir;

        void update(const Kinetic& synth, int count);
        void render(const Kinetic& synth, float* mid, float* side, int count);
    };

    void updateControls(const Performance& perf, const KineticParams& params);

    const Bank* bank_ = nullptr;
    double rate_ = 48000.0, beat_ = 0.0;
    int remaining_ = 0, fadeSamples_ = 240;
    bool initial_ = true;
    float smoothing_ = 0.f, pulse_ = 1.f, bassG_ = 0.f;
    float dcPole_ = 0.f, dc_ = 0.f;
    Filter bass1_, bass2_;
    Performance performance_{};
    KineticParams params_{};
    std::array<Voice, 16> voices_{};
    std::array<Voice, 8> ghosts_{};
};

} // namespace strata
