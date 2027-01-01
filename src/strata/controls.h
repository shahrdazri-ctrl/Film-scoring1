#pragma once
#include <cstdint>

namespace strata {

// All fields normalized [0,1] except tempo. Passed as targets at each render.
// Reset or first render after prepare snaps, subsequent changes are smoothed.
struct Performance {
    float dynamics = .5f, timbre = .5f, air = .5f, motion = .5f;
    float space = .5f, width = .5f, weight = .5f;
    float bpm = 100.f; // 30..300
};

struct EnsembleParams {
    float strings = 1.f, brass = 0.f, choir = 0.f;
    float attack = .25f, release = .4f, vibrato = .35f, spread = .5f, vowel = .5f;
};

struct KineticParams {
    float edge = .25f, unison = .4f, sub = .3f, pulse = 0.f;
    float division = .5f, sweep = .5f, length = .5f, resonance = .2f;
    float attack = .05f, release = .35f;
};

struct GrainParams {
    float mix = 0.f, length = .55f, lookback = .12f, scatter = .38f;
    int interval = 2;
    float reverse = .32f, drift = .4f;
    bool freeze = false;
};

struct SpaceParams {
    float drive = 0.f, cutoff = 1.f, resonance = 0.f;
    float echo = 0.f, division = .5f, feedback = .35f;
    float mix = .25f, size = .6f, decay = .5f, damping = .5f, predelay = .25f;
    float direct = .5f, early = .5f, late = .5f;
};

} // namespace strata
