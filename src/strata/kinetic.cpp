#include "strata/kinetic.h"

#include <algorithm>
#include <cmath>

namespace strata {
namespace {

constexpr int kTick = 16;
constexpr float kTurn = 4294967296.f; // unsigned phase accumulator, one cycle
constexpr float kPi = static_cast<float>(proto::kPi);

float unit(float v) { return std::clamp(v, 0.f, 1.f); }
float square(float x) { return x * x; }

float ease(float x) {
    x = unit(x);
    return x * x * (3.f - 2.f * x);
}

// Sample rate independent, stable prewarping for the topology-preserving SVF.
float warp(float hz, double rate) {
    return std::tan(kPi * std::min(0.41f, static_cast<float>(hz / rate)));
}

// Carrier at 2f and modulators at 3f and 2.756f. J_n(beta) <=
// (beta/2)^n / n! bounds sidebands at and above the first folded order.
// Use the higher modulator as the conservative bound for both. Crossfade
// down to the PREVIOUS safe limit as a sideband approaches Nyquist.
float indexLimit(float harmonics) {
    constexpr float limits[] = {0.f, 0.f, .045f, .24f, .57f, 1.02f, 1.52f, 2.1f, 2.75f, 3.f};
    const float order = std::clamp((harmonics - 2.f) / 3.f, 0.f, 9.f);
    const int n = std::min(static_cast<int>(order), 8);
    return limits[n] + (limits[n + 1] - limits[n]) * (order - n);
}

// Host-synchronous soft attack, exponentially closing gate and a repeating
// dynamic accent cycle. A triplet clock wraps the same accent cycle as a
// straight clock. Negative preroll positions retain musical phase.
float gate(double beat, float division, float bpm, float motion) {
    constexpr double rates[] = { .25, .5, 2. / 3., 1., 2., 3., 4., 6., 8. };
    constexpr float accent[] = {1.f, .58f, .75f, .84f, .62f, .82f, .71f, .58f,
                                .96f, .68f, .74f, .88f, .65f, .76f, .84f, .65f};
    const double rate = rates[static_cast<int>(division * 8.f + .5f)];
    const double clock = beat * rate;
    const double step = std::floor(clock);
    const float x = static_cast<float>(clock - step);
    const float attack = std::min(.12f, static_cast<float>(.003 * bpm * rate / 60.));
    const float shape = ease(x / attack) * std::exp2(-(3.5f + 4.f * motion) * std::max(0.f, x - attack))
                      * ease((1.f - x) * 10.f);
    const int i = static_cast<int>(step - 16. * std::floor(step / 16.));
    return shape * (1.f + motion * (accent[i] - 1.f));
}

} // namespace

// A saw expressed without its fundamental. Keeping that component separate
// avoids unison cancellation in the bass. Every octave has an explicit maximum
// partial number. The table gets quieter and then vanishes in the top octave.
struct Kinetic::Bank {
    static constexpr int size = 4096;
    using Wave = std::array<float, size + 1>;
    Wave sine{};
    std::array<Wave, 9> harmonics{}; // partials 2..2^octave, level 0 silent

    Bank() {
        for (int j = 0; j < size; ++j) {
            sine[j] = static_cast<float>(std::sin(proto::kTwoPi * j / size));
        }
        for (int i = 1; i <= 8; ++i) {
            Wave& wave = harmonics[i];
            wave = harmonics[i - 1];
            for (int h = (1 << (i - 1)) + 1; h <= (1 << i); ++h) {
                for (int j = 0; j < size; ++j) {
                    wave[j] += sine[(j * h) & (size - 1)] / static_cast<float>(h);
                }
            }
            wave[size] = wave[0];
        }
    }

    static float read(const Wave& wave, uint32_t phase) {
        const uint32_t i = phase >> 20;
        const float x = static_cast<float>(phase & 0xfffffu) * (1.f / 1048576.f);
        return wave[i] + x * (wave[i + 1] - wave[i]);
    }

    float overtones(uint32_t phase, int level, float x) const {
        const float a = read(harmonics[level], phase);
        const float b = read(harmonics[level + 1], phase);
        return a + x * (b - a);
    }
};

void Kinetic::Ramp::aim(float end, float inverseSamples, bool snap) {
    if (snap) value = end;
    step = (end - value) * inverseSamples;
}

float Kinetic::Filter::band(float x, float g, float d) {
    const float b = d * (s1 + g * (x - s2));
    s1 = 2.f * b - s1;
    s2 += 2.f * g * b;
    return b;
}

float Kinetic::Filter::low(float x, float g, float d) {
    const float old = s2;
    return old + g * band(x, g, d);
}

float Kinetic::Filter::high(float x, float g, float k) {
    const float old = s2;
    const float b = band(x, g, 1.f / (1.f + g * (g + k)));
    s1 = proto::flushSmall(s1);
    s2 = proto::flushSmall(s2);
    return x - (g + k) * b - old;
}

void Kinetic::Mode::strike(double rate, float hz, float decay, float speed) {
    const double angle = proto::kTwoPi * hz / rate;
    const double loss = std::exp(-1. / (decay * rate));
    c = static_cast<float>(loss * std::cos(angle));
    s = static_cast<float>(loss * std::sin(angle));
    // Bound the energy if transport seeks retrigger a still-ringing mode.
    const float available = std::sqrt(std::max(0.f, .25f - x * x));
    y = std::clamp(y + speed, -available, available);
}

float Kinetic::Mode::next() {
    const float old = x;
    x = c * old + s * y;
    y = c * y - s * old;
    return x;
}

void Kinetic::prepare(double sampleRate) {
    static const Bank shared;
    bank_ = &shared;
    rate_ = std::isfinite(sampleRate) ? std::clamp(sampleRate, 32000., 192000.) : 48000.;
    fadeSamples_ = static_cast<int>(.005 * rate_);
    smoothing_ = static_cast<float>(-std::expm1(-kTick / (.008 * rate_)));
    bassG_ = warp(205.f, rate_);
    dcPole_ = static_cast<float>(-std::expm1(-proto::kTwoPi * 10. / rate_));
    reset();
}

void Kinetic::reset() {
    remaining_ = 0;
    beat_ = 0.;
    initial_ = true;
    pulse_ = 1.f;
    dc_ = 0.f;
    bass1_ = bass2_ = {};
    for (auto& v : voices_) v.active = false;
    for (auto& v : ghosts_) v.active = false;
}

bool Kinetic::playing() const noexcept {
    for (const auto& v : voices_) if (v.active) return true;
    for (const auto& v : ghosts_) if (v.active) return true;
    return false;
}

void Kinetic::noteOn(uint32_t id, float frequencyHz, float velocity, uint64_t take) {
    if (!std::isfinite(velocity) || velocity <= 0.f) {
        noteOff(id);
        return;
    }
    if (!std::isfinite(frequencyHz) || frequencyHz <= 0.f) return;

    // Reusing an ID releases any previous owner. Prefer released and quiet
    // voices, breaking ties by age. A short parallel fade keeps steals smooth.
    noteOff(id);
    auto* slot = &voices_.front();
    const auto cost = [](const Voice& v) {
        return v.released ? v.gain.value : 2.f + v.velocity;
    };
    for (auto& v : voices_) {
        if (!v.active) {
            slot = &v;
            break;
        }
        if (cost(v) < cost(*slot) || (cost(v) == cost(*slot) && v.age > slot->age)) slot = &v;
    }
    if (slot->active && slot->gain.value > 0.f) {
        auto* ghost = &ghosts_.front();
        for (auto& v : ghosts_) {
            if (!v.active) {
                ghost = &v;
                break;
            }
            if (v.fade < ghost->fade) ghost = &v;
        }
        *ghost = *slot;
        ghost->fade = fadeSamples_;
    }

    *slot = Voice{};
    slot->id = id;
    slot->active = true;
    slot->velocity = slot->anchor = slot->arrival = unit(velocity);
    slot->target = slot->pitch = std::clamp(frequencyHz, 1.f, 1000000.f);
    slot->noise = proto::SplitMix64(proto::mixSeed(take ? take : id, 0xA51E0147ULL));
    slot->driftRate = .12f + .15f * slot->noise.unipolar();
    slot->driftStart = proto::kTwoPi * slot->noise.unipolar();
    for (auto& phase : slot->stack) phase = static_cast<uint32_t>(slot->noise.next());
}

void Kinetic::connect(uint32_t id, float velocity) {
    for (auto& v : voices_)
        if (v.active && !v.released && v.id == id)
            v.arrival = .65f * v.anchor + .35f * unit(velocity);
}

void Kinetic::noteOff(uint32_t id) {
    for (auto& v : voices_) {
        if (v.active && v.id == id) v.released = true;
    }
}

void Kinetic::retune(uint32_t id, float frequencyHz) {
    if (!std::isfinite(frequencyHz) || frequencyHz <= 0.f) return;
    for (auto& v : voices_) {
        if (v.active && !v.released && v.id == id) {
            v.target = std::clamp(frequencyHz, 1.f, 1000000.f);
        }
    }
}

void Kinetic::sync(double beats) {
    const int offset = remaining_ ? kTick - remaining_ : 0;
    const double start = beats - offset * static_cast<double>(performance_.bpm) / (60. * rate_);
    if (std::isfinite(start) && std::abs(start) < 1.e10 && std::abs(start - beat_) > 1.e-7) {
        beat_ = start;
    }
}

void Kinetic::updateControls(const Performance& perf, const KineticParams& params) {
    const float amount = initial_ ? 1.f : smoothing_;
    auto follow = [amount](float& value, float target, float fallback = .5f) {
        const float end = std::isfinite(target) ? unit(target) : fallback;
        value = amount == 1.f ? end : value + amount * (end - value);
        if (std::abs(end - value) < 1.e-5f) value = end;
    };
    Performance& p = performance_;
    follow(p.dynamics, perf.dynamics);
    follow(p.timbre, perf.timbre);
    follow(p.air, perf.air);
    follow(p.motion, perf.motion);
    follow(p.weight, perf.weight);
    p.bpm = std::isfinite(perf.bpm) ? std::clamp(perf.bpm, 30.f, 300.f) : 100.f;

    KineticParams& k = params_;
    follow(k.edge, params.edge, .25f);
    follow(k.unison, params.unison, .4f);
    follow(k.sub, params.sub, .3f);
    follow(k.pulse, params.pulse, 0.f);
    follow(k.sweep, params.sweep);
    follow(k.length, params.length);
    follow(k.resonance, params.resonance, .2f);
    follow(k.attack, params.attack, .05f);
    follow(k.release, params.release, .35f);
    k.division = std::isfinite(params.division) ? unit(params.division) : .5f;

    const double endBeat = beat_ + kTick * p.bpm / (60. * rate_);
    const float target = gate(endBeat, k.division, p.bpm, p.motion);
    // Retiming a live gate (tempo jump/seek/rate switch) cannot hard-cut audio.
    const float maxChange = static_cast<float>(kTick / (.0015 * rate_));
    pulse_ = initial_ ? target : pulse_ + std::clamp(target - pulse_, -maxChange, maxChange);
    initial_ = false;
}

void Kinetic::Voice::update(const Kinetic& s, int count) {
    const Performance& p = s.performance_;
    const KineticParams& k = s.params_;
    const float dt = static_cast<float>(count / s.rate_);
    const float inv = 1.f / count;
    age += count / s.rate_;
    velocity += (arrival - velocity) * std::min(1.f, dt / .012f);
    if (released) {
        tail *= std::exp(-6.907755f * dt / (.05f + 6.f * square(k.release)));
        if (tail < 1.e-6f || attack == 0.f) {
            active = false;
            return;
        }
    } else {
        attack = unit(attack + dt / (.002f + 3.f * square(k.attack)));
    }

    // Sweep is bipolar. Down creates a pitch dive and impact body, up
    // approaches the played note over a beat-locked crescendo. Intermediate
    // depths retain a sustained component for playable brass and hybrid bass.
    const float down = std::max(0.f, 1.f - 2.f * k.sweep);
    const float up = std::max(0.f, 2.f * k.sweep - 1.f);
    sweepProgress = std::min(1., sweepProgress + count * p.bpm / (60. * s.rate_ * std::exp2(4.f * k.length)));
    const float position = static_cast<float>(sweepProgress);
    const float strike = std::exp2(-36.f * position);
    // Keep a short punch at the head of an impact and let a slower
    // pitch component settle behind it. At the top of a lift ease into
    // the held pitch, so the slope reaches zero on the destination beat.
    const float drop = down * (.69f * strike + .31f * std::exp2(-15.f * position));
    const float rise = up * (1.f - position) * ease(1.35f * (1.f - position));
    const float lift = up * ease(5.f * position) * ease(5.f * (1.f - position));
    const float wake = square(down) * std::exp2(-19.f * position);
    const float sweep = (lift + wake) * p.motion;
    const float impact = 1.f + down * (std::exp2(-10.f * position) * ease(3.f * (1.f - position)) - 1.f);
    const float swell = 1.f + up * (position * (.21f + .79f * position) - 1.f);
    const float pulse = 1.f + k.pulse * (s.pulse_ - 1.f);
    const float accent = k.pulse * s.pulse_;
    // A pressure peak follows the opening edge of a stroke. It relaxes
    // independently of the transport gate. Slow pads skip the extra bite.
    transient *= std::exp(-dt / (.035f + .093f * k.resonance));
    transient = std::min(1.f, transient + std::max(0.f, accent - lastPulse));
    lastPulse = accent;
    const float bite = transient * velocity * (1.f - ease(3.f * k.attack));

    // Independent drift only in the wings. The tuned root, sub and harmonic
    // PM pair use integer multiples of one continuous phase, including bends.
    const float breath = std::sin(static_cast<float>(age * proto::kTwoPi * .367) + driftStart);
    const float drift = std::sin(static_cast<float>(age * proto::kTwoPi * driftRate) + driftStart +
                                 .76f * breath);
    const float roll = std::sin(static_cast<float>(age * proto::kTwoPi * .093) + .7f * driftStart);
    // Slightly separate the upper partials during flight. The centre
    // oscillator keeps the destination precise, including tempo changes.
    const float detune = k.unison * (.002f + .005f * k.unison + .063f * sweep);
    spread[0] = 1.f - detune * (1.f - .21f * p.motion * drift);
    spread[1] = 1.f + detune * (.44f + .18f * p.motion * roll);
    spread[2] = 1.f + detune * (1.f + .18f * p.motion * drift);
    spread[3] = 1.f - detune * (.44f - .21f * p.motion * roll);

    // Limit rapid pitch jumps to protect the interpolated octave crossfade.
    const float slew = dt * 200.f * pitch;
    pitch += std::clamp((target - pitch) * dt * 500.f, -slew, slew);
    if (std::abs(target - pitch) < target * 1.e-5f) pitch = target;
    const float hz = pitch * std::exp2(2.f * (drop - rise));
    // A physical attack on the opening gate. Low Edge taps a hollow
    // wooden body, high Edge excites a short metal tine. Follow register
    // more slowly than the oscillator, like striking a fixed-size frame.
    if (gateLevel <= .05f && s.pulse_ > .05f && !released && k.pulse > .001f) {
        const float hard = ease((k.edge - .37f) * 2.30f);
        const float scale = std::sqrt(110.f * std::min(hz, 750.f));
        const float body = 175.f + 2.25f * scale + hard * (378.f + 12.8f * scale);
        const float decay = .008f + .012f * k.resonance + .010f * hard;
        const float force = square(k.pulse) * (.30f + .7f * velocity) * (.4f + .6f * p.motion)
                          * (.28f + .72f * p.timbre) * (1.f - ease(3.f * k.attack));
        const float point = .16f * p.motion * noise.bipolar();
        modes[0].strike(s.rate_, body, decay, force * (.44f - .16f * hard));
        modes[1].strike(s.rate_, body * (2.35f - .69f * hard), .75f * decay,
                        force * (.21f + .24f * hard + point));
        modes[2].strike(s.rate_, body * (3.58f - 1.55f * hard), .4f * decay,
                        force * (.11f + .49f * hard - point));
        ring = static_cast<int>(s.rate_ * 11.f * decay);
    }
    gateLevel = s.pulse_;
    const float allowed = static_cast<float>(s.rate_ * .435) / hz;
    const float upper = ease((allowed - 1.f) * 4.f);
    const float root = ease((hz - 9.f) / 12.f);
    increment.aim(kTurn * std::min(.44f, static_cast<float>(hz / s.rate_)), inv, fresh);
    octave.aim(std::clamp(std::log2(allowed) - 1.f, 0.f, 8.f), inv, fresh);

    // On a slow entry the root speaks before the outlying harmonics.
    // The two sides breathe at different rates. Only reinforce the
    // second, third and fifth partials, so the root stays centred.
    const float bloom = ease((k.attack - .12f) * 3.4f) * k.unison * ease(attack)
                      * (.4f + .6f * p.motion);
    const float sheen = bloom * (.67f + .33f * p.timbre) + 1.35f * sweep * k.unison;
    shimmer.aim(sheen * (.22f + .12f * k.edge + .07f * roll) * ease(allowed - 2.f), inv, fresh);
    overtone.aim(sheen * (.18f - .065f * k.edge + .064f * breath) * ease(allowed - 3.f), inv, fresh);
    glint.aim(sheen * (.048f + .106f * k.edge + .042f * drift) * ease(allowed - 5.f), inv, fresh);
    // On an airy rise let turbulent energy take over from the whistle.
    // Keep the centre tone for tuning the hit to the destination chord.
    const float mist = up * ease((p.air - .43f) * 2.15f);
    const float energy = .32f + 1.20f * p.dynamics;
    const float level = .112f * std::pow(velocity, .8f) * energy * (1.f + .42f * k.pulse);
    gain.aim(level * ease(attack) * tail * impact * swell * pulse * upper, inv, false);
    fundamental.aim((.81f + .08f * p.weight - .20f * k.edge)
                  * root * (1.f - .47f * sweep) * (1.f - .68f * mist), inv, fresh);
    const float subWindow = ease((hz - 28.f) / 16.f) * ease((500.f - hz) / 280.f);
    sub.aim(k.sub * (.25f + 1.20f * p.weight) * subWindow, inv, fresh);

    // A third and fifth partial of the sub make the octave perceptible
    // on smaller speakers. They track the same phase and sub passband.
    growl.aim((.075f + .16f * p.timbre + .12f * bite) * ease((210.f - hz) / 140.f), inv, fresh);

    // Spectral energy depends on both the initial strike and live performance.
    const float bright = unit(.62f * p.timbre + .28f * p.dynamics + .10f * velocity
                        + .10f * p.motion * drift + .35f * drop - .38f * rise
                        + .30f * accent - .25f * k.pulse + .15f * bite
                        - .11f * (1.f - tail) + .037f * breath * p.motion);
    const float source = (.32f + .78f * bright) * (1.f - .76f * k.edge)
                       * (1.f - .32f * bloom) * (1.f - .41f * mist);
    saw.aim(source * (1.f - .30f * k.unison), inv, fresh);
    cloud.aim(source * k.unison * .67f, inv, fresh);
    // Moving one band-limited saw against another creates asymmetric pulse
    // overtones without disturbing the phase-locked bass underneath.
    duty.aim(kTurn * (.43f + .21f * roll + .092f * drift), inv, fresh);
    pwm.aim(.50f * p.motion, inv, fresh);

    const float depth = k.edge * (.29f + 2.50f * bright + .4f * p.motion * roll + .8f * drop);
    pmDepth.aim(std::clamp(depth, 0.f, indexLimit(allowed)) * (kTurn / (2.f * kPi)), inv, fresh);
    pmGain.aim((.08f + .48f * k.edge) * (1.f - .65f * bloom)
             * (1.f - .63f * mist) * ease(allowed - 2.f), inv, fresh);
    metal.aim(ease((k.edge - .60f) * 2.5f) * (.23f + .33f * strike + .19f * accent + .13f * bite), inv, fresh);

    // Keep a low reed audible above the sub. These short resonances
    // follow pressure and articulation, so a swell lights up successive
    // partials while the played pitch and the octave below stay locked.
    const float lowNote = ease((260.f - hz) / 130.f);
    const float push = unit(.49f * p.timbre + .36f * p.dynamics + .15f * velocity
                          + .23f * bite + .13f * drift * p.motion);
    const float vowel = unit(push + .14f * breath * p.motion + .28f * sweep * (1.f - 2.f * position));
    throat.aim(warp(248.f + 830.f * square(vowel), s.rate_), inv, fresh);
    ridge.aim(warp(900.f + 980.f * push + 550.f * k.edge, s.rate_), inv, fresh);
    const float reed = lowNote * square(k.resonance) * (.1f + .79f * k.edge)
                     * (.28f + .72f * push) * (1.f - .75f * k.pulse);
    formantGain.aim(reed + .42f * sweep * p.air, inv, fresh);

    const float cutoff = hz * 1.55f + 96.f * std::exp2(7.2f * bright);
    cut.aim(warp(cutoff, s.rate_), inv, fresh);
    damping.aim(1.64f - 1.20f * k.resonance, inv, fresh);
    const float airHz = (1.f - up) * (850.f + 6200.f * bright)
                      + up * 220.f * std::exp2(5.5f * position);
    noiseCut.aim(warp(airHz, s.rate_), inv, fresh);
    // Swept coloured air is an overt part of transitions, restrained on pads.
    const float noiseLevel = square(p.air) * (.062f + 1.6f * up + 1.55f * drop + .28f * accent);
    // Air moves in two bands. The narrower lower band lags the brightest
    // part of a rise. Correct the white source for filter bandwidth in Hz.
    const float turbulence = unit(up + drop + .49f * accent);
    const float lower = airHz * (.41f + .11f * breath * p.motion - .19f * mist);
    edgeCut.aim(warp(lower, s.rate_), inv, fresh);
    breeze.aim(.55f * turbulence + 1.24f * sweep + .32f * mist, inv, fresh);
    const float density = static_cast<float>(std::sqrt(s.rate_ / 48000.));
    noiseGain.aim(noiseLevel * (1.f - .22f * turbulence + .44f * sweep - .08f * mist) * density, inv, fresh);
    fresh = false;
}

void Kinetic::Voice::render(const Kinetic& s, float* mid, float* side, int count) {
    const Bank& bank = *s.bank_;
    const auto sine = [&bank](uint32_t p) { return Bank::read(bank.sine, p); };
    for (int i = 0; i < count; ++i) {
        const uint32_t root = phase * 2u;
        const uint32_t carrier = phase * 4u;
        const float index = octave.next();
        const int level = std::clamp(static_cast<int>(index), 0, 7);
        const float x = unit(index - level);
        const auto sawAt = [&](uint32_t p) { return bank.overtones(p, level, x); };

        const float analogL = sawAt(stack[0]) + sawAt(stack[1]);
        const float analogR = sawAt(stack[2]) + sawAt(stack[3]);
        const float depth = pmDepth.next();
        const auto pmAt = [&](uint32_t mod) {
            const int32_t offset = static_cast<int32_t>(depth * sine(mod));
            return sine(carrier + static_cast<uint32_t>(offset));
        };
        const float phaseMod = pmAt(root * 3u);
        const float chime = metal.next() * (pmAt(metalPhase) - phaseMod);
        const float pm = pmGain.next();
        const float pwmSaw = sawAt(root) - pwm.next() * sawAt(root + static_cast<uint32_t>(duty.next()));
        const float unison = cloud.next() * .5f;
        const float two = shimmer.next(), three = overtone.next(), five = glint.next();
        float left = 0, right = 0;
        if (two != 0.f || three != 0.f || five != 0.f) {
            left = two * sine(stack[1] * 2u) + three * sine(stack[0] * 3u) + five * sine(stack[1] * 5u);
            right = two * sine(stack[3] * 2u) + three * sine(stack[2] * 3u) + five * sine(stack[3] * 5u);
        }
        const float sourceMid = .5f * (left + right) + fundamental.next() * sine(root) + saw.next() * pwmSaw
                              + pm * (phaseMod + chime) + unison * (analogL + analogR);
        const float sourceSide = .5f * (left - right) + unison * (analogL - analogR) + .54f * pm * chime;
        const float g = cut.next();
        const float d = 1.f / (1.f + g * (g + damping.next()));
        const float ng = noiseCut.next();
        const float nd = 1.f / (1.f + ng * (ng + .82f));
        const float air = noiseGain.next();
        const float wind = noise.bipolar();
        const float eg = edgeCut.next();
        const float lower = edgeAir.band(wind, eg, 1.f / (1.f + eg * (eg + .29f)));
        const float odd = sine(3u * phase) - .47f * sine(5u * phase);
        const float bass = sub.next() * (sine(phase) + growl.next() * odd);
        float tap = 0.f;
        if (ring > 0) {
            tap = modes[0].next() + modes[1].next() + modes[2].next();
            if (--ring == 0) modes = {};
        }
        const float tube = throat.next();
        const float rim = ridge.next();
        const float resonant = formantGain.next();
        float reed = 0;
        if (resonant > 1.e-6f) {
            const float x = sourceMid + .24f * pwmSaw + .15f * air * wind;
            const float lowerBody = bore.band(x, tube, 1.f / (1.f + tube * (tube + .22f)));
            const float upperBody = lip.band(x, rim, 1.f / (1.f + rim * (rim + .14f)));
            reed = resonant * (lowerBody + .72f * upperBody);
        } else {
            bore = lip = {};
        }
        const float center = toneMid.low(sourceMid, g, d) + bass + tap + reed
                           + air * (airMid.band(wind, ng, nd) + breeze.next() * lower);
        const float stereo = toneSide.low(sourceSide, g, d)
                           + air * .58f * airSide.band(noise.bipolar(), ng, nd);

        const float step = increment.next();
        phase += static_cast<uint32_t>(step * .5f);
        metalPhase += 2u * static_cast<uint32_t>(step) + static_cast<uint32_t>(step * .756f);
        for (int j = 0; j < 4; ++j) stack[j] += static_cast<uint32_t>(step * spread[j]);

        float scale = gain.next();
        if (fade > 0) {
            scale *= ease(static_cast<float>(fade) / s.fadeSamples_);
            if (--fade == 0) active = false;
        }
        mid[i] += scale * center;
        side[i] += scale * stereo;
        if (!active) return;
    }
}

void Kinetic::renderAdd(float* left, float* right, int frames,
                        const Performance& performance, const KineticParams& params) {
    if (!bank_) return;
    while (frames > 0) {
        const bool tick = remaining_ == 0;
        if (tick) {
            updateControls(performance, params);
            remaining_ = kTick;
        }
        const int count = std::min(frames, remaining_);
        float mid[kTick]{}, side[kTick]{};
        const auto mix = [&](Voice& v) {
            if (!v.active) return;
            if (tick || v.fresh) v.update(*this, remaining_);
            if (v.active) v.render(*this, mid, side, count);
        };
        for (auto& v : voices_) mix(v);
        for (auto& v : ghosts_) mix(v);

        // DC servo on the mid path. The side signal passes through a 4th-order
        // Butterworth high-pass so the bass remains anchored on the centreline.
        for (int i = 0; i < count; ++i) {
            dc_ = proto::flushSmall(dc_ + dcPole_ * (mid[i] - dc_));
            const float m = mid[i] - dc_;
            const float high = bass1_.high(side[i], bassG_, 1.847759f);
            const float wide = bass2_.high(high, bassG_, .765367f);
            left[i] += m + wide;
            right[i] += m - wide;
        }
        remaining_ -= count;
        if (!remaining_) beat_ += kTick * performance_.bpm / (60. * rate_);
        left += count;
        right += count;
        frames -= count;
    }
}

} // namespace strata
