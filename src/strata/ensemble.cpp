#include "strata/ensemble.h"

#include "core/dsp_util.h"
#include "core/sine_table.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace strata {
namespace {

constexpr float pi = static_cast<float>(proto::kPi);
constexpr int controlFrames = 48;
constexpr int playerCount = 7;
enum Family { Strings, Brass, Choir, SectionCount };

float unit(float value) {
    return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
}

float smoothstep(float x) {
    x = unit(x);
    return x * x * (3.f - 2.f * x);
}

float square(float x) { return x * x; }

struct Ramp {
    float value = 0, step = 0, end = 0;
    void aim(float target, bool snap = false) {
        // The prior ramp completed exactly one control interval. Recover
        // its intended endpoint so rounding never leaves a pitch offset.
        value = snap ? target : end;
        end = target;
        step = (target - value) / controlFrames;
    }
    float next() {
        const float current = value;
        value += step;
        return current;
    }
};

// Exciters are generated once from harmonic series. Each octave table tapers
// its upper partials to round the bow corner, lip opening or glottal closure.
// The frequency of the highest retained partial also limits the read rate.
constexpr int phaseBits = 12;
constexpr int points = 1 << phaseBits;
constexpr int bands = 9;
constexpr double cycle = 4294967296.;
using Cycle = std::array<float, points + 1>;
using Spectrum = std::array<Cycle, bands>;

constexpr int calibrationHarmonics = 16;
struct Exciters {
    std::array<float, calibrationHarmonics> glottalPower{};
    std::array<Spectrum, SectionCount> data{};

    Exciters() {
        constexpr int maxHarmonic = 1 << (bands - 1);
        for (int h = 1; h <= maxHarmonic; ++h) {
            // Bow-position comb and dispersed bridge reflection, asymmetric
            // lip pressure with even partials, then a softer, two-edge pulse.
            const double amplitude[SectionCount]{
                (1.0 - .39 * std::cos(.83 * h) + .23 * std::sin(2.36 * h)) / std::pow(h, .69),
                (h % 2 == 0 ? 1.12 : .94) / std::pow(h, .68),
                (1.0 - .21 * std::cos(2.65 * h)) / std::pow(h, 1.01)};
            if (h <= calibrationHarmonics)
                glottalPower[h - 1] = static_cast<float>(amplitude[Choir] * amplitude[Choir]);
            const double phase[SectionCount]{
                .31 * std::sin(1.77 * h), 1.1 + .21 * std::sin(.69 * h) + .047 * h * h,
                .52 * std::sin(2.65 * h)};
            const double w = proto::kTwoPi * h / points;
            const double c = std::cos(w), s = std::sin(w);
            for (int family = 0; family < SectionCount; ++family) {
                Cycle partial;
                double x = amplitude[family] * std::cos(phase[family]);
                double y = amplitude[family] * std::sin(phase[family]);
                for (int i = 0; i < points; ++i) {
                    partial[i] = static_cast<float>(y);
                    const double next = c * x - s * y;
                    y = s * x + c * y;
                    x = next;
                }
                for (int b = 0; b < bands; ++b) {
                    if (h > (1 << b)) continue;
                    const float gain = square(1.f - square(float(h - 1) / (1 << b)));
                    auto& table = data[family][b];
                    for (int i = 0; i < points; ++i) table[i] += gain * partial[i];
                    table[points] = table[0];
                }
            }
        }
    }
};

const Exciters& exciters() {
    static const Exciters shared;
    return shared;
}

float lookup(const Cycle& table, uint32_t phase) {
    constexpr int shift = 32 - phaseBits;
    const int i = static_cast<int>(phase >> shift);
    const float fraction = static_cast<float>(phase & ((1u << shift) - 1)) * (1.f / (1u << shift));
    return table[i] + fraction * (table[i + 1] - table[i]);
}

struct Stereo {
    float l = 0, r = 0;
    Stereo operator+(Stereo b) const { return {l + b.l, r + b.r}; }
    Stereo operator-(Stereo b) const { return {l - b.l, r - b.r}; }
    Stereo operator*(float b) const { return {l * b, r * b}; }
};

// Trapezoidal state-variable bandpass, with a unit peak before 'level'.
// Interpolate coefficients at audio rate so vibrato and vowel movements
// pass continuously across resonance peaks.
struct Resonator {
    Stereo x, y;
    Ramp a, b, c, gain;

    void tune(float hz, float bandwidth, float level, float seconds, bool start) {
        const float g = std::tan(pi * std::min(.44f, hz * seconds));
        const float k = bandwidth / hz;
        const float alpha = 1.f / (1.f + g * (g + k));
        a.aim(alpha, start);
        b.aim(g * alpha, start);
        c.aim(g * g * alpha, start);
        gain.aim(k * level, start);
    }

    Stereo tick(Stereo source) {
        const float cross = b.next();
        const Stereo error = source - y;
        const Stereo bp = x * a.next() + error * cross;
        y = y + (x * cross + error * c.next()) * 2.f;
        x = bp * 2.f - x;
        return bp * gain.next();
    }
};

// Estimate the vowel's energy from the glottal harmonics and analogue
// bandpass response. This keeps a note directly on a narrow F1 or F2 from
// jumping out of a chord. There is no compressor following the waveform.
struct Band {
    float center, width, level;
};

float choirTrim(const Band* formants, float fundamental, float direct) {
    float energy = 0;
    const auto& power = exciters().glottalPower;
    for (int i = 0; i < calibrationHarmonics; ++i) {
        const float hz = fundamental * (1 + i);
        float real = direct, imaginary = 0;
        for (int b = 0; b < 5; ++b) {
            const auto& [center, width, level] = formants[b];
            const float q = (square(hz) - square(center)) / (hz * width);
            const float x = level / (1.f + q * q);
            real += x;
            imaginary -= q * x;
        }
        energy += power[i] * (real * real + imaginary * imaginary);
    }
    return 1.7f / std::sqrt(.12f + energy);
}

struct Controls {
    float dynamics, timbre, air, motion, weight;
    float vibrato, spread, vowel;
    float level[SectionCount];

    void follow(const Performance& p, const EnsembleParams& e, float k) {
        auto move = [k](float& a, float target) {
            const float value = unit(target);
            a += (value - a) * k;
            if (std::abs(a - value) < 1e-6f) a = value;
        };
        move(dynamics, p.dynamics);
        move(timbre, p.timbre);
        move(air, p.air);
        move(motion, p.motion);
        move(weight, p.weight);
        move(vibrato, e.vibrato);
        move(spread, e.spread);
        move(vowel, e.vowel);
        move(level[Strings], e.strings);
        move(level[Brass], e.brass);
        move(level[Choir], e.choir);
    }
};

float advanceLfo(float& phase, float cycles) {
    phase += cycles;
    if (phase >= 1.f) phase -= 1.f;
    return proto::sharedSineLookup(proto::sharedSineTable().data(), phase * proto::kTwoPi);
}

struct Player {
    uint32_t phase = 0;
    Ramp rate, amplitude;
    float panL = 0, panR = 0;
    float vibrato = 0, drift = 0, bow = 0;
    float variation = 0, delay = 0;

    void seat(int index, proto::SplitMix64& rng) {
        // The principal remains centred. The rest cross the stage in pairs
        // so neither channel carries all the flat or all the sharp desks.
        constexpr float seats[]{0.f, -.87f, .58f, .88f, -.43f, -.68f, .21f};
        phase = static_cast<uint32_t>(rng.next());
        panL = std::sqrt(.5f - .5f * seats[index]);
        panR = std::sqrt(.5f + .5f * seats[index]);
        vibrato = rng.unipolar();
        drift = rng.unipolar();
        bow = rng.unipolar();
        variation = rng.bipolar();
        delay = index == 0 ? 0.f : rng.unipolar();
    }

    float update(Family family, int index, float dt, float phaseStep, float held,
                 float age, float attack, float velocity, const Controls& p, bool start) {
        const float u = advanceLfo(drift, dt * (.29f + .17f * variation));
        const float v = advanceLfo(vibrato, dt * (5.35f + .81f * variation + .14f * u));
        const float change = advanceLfo(bow, dt * (6.8f - variation + u));
        const float t = unit((held / attack - delay * .30f * p.spread) / (1.f + variation * .14f));
        const float onset = t * (2.f - t);
        const float accent = 1.f - smoothstep(age / (.12f + .05f * variation));
        const float extent = family == Brass ? .62f : 1.f;
        constexpr float seats[]{0.f, -1.f, 1.f, -.56f, .56f, .25f, -.25f};
        const float driftCents = (13.f * p.spread * seats[index] +
                                  (1.f + 5.f * p.motion) * u * p.spread);
        const float vibratoCents = p.vibrato * smoothstep((age - .04f) * 4.f) *
                                   (21.f + 3.f * u) * v;
        // A tongue settles from above, a bow/singer takes up pitch from below.
        const float scoop = family == Brass ? 20.f + 45.f * velocity : -11.f;
        const float cents = extent * (driftCents + vibratoCents) + (scoop + 9.f * variation) * accent;
        // Staggered bow changes and breaths open brief holes in long notes.
        const float trem = smoothstep((p.motion - .68f) / .32f);
        const float retake = p.motion * smoothstep((std::abs(u) - .963f) * 32.f) *
                             smoothstep((age - .15f) * 3.f);
        // Crossfade toward a single focused principal at low spread.
        // Random initial phases must never null a perfectly tuned unison.
        const float section = smoothstep(2.f * p.spread);
        const float principal = std::sqrt(square(1.35f) + 6.f * (1.f - square(section)));
        float gain = (index == 0 ? principal : section) * onset;
        gain *= 1.f + .13f * p.motion * u + .05f * variation;
        gain *= 1.f - .82f * retake;
        gain *= 1.f - trem * (.32f + .46f * change);
        gain *= 1.f + square(velocity) * accent * (family == Choir ? .09f : .39f);
        amplitude.aim(gain);
        rate.aim(phaseStep * std::exp2(cents / 1200.f), start);
        return retake;
    }

    Stereo tick(const Cycle& low, const Cycle& high, float mix) {
        const float a = lookup(low, phase);
        const float b = lookup(high, phase);
        phase += static_cast<uint32_t>(rate.next());
        const float x = (a + mix * (b - a)) * amplitude.next();
        return {x * panL, x * panR};
    }
};

struct Section {
    std::array<Player, playerCount> players{};
    std::array<Resonator, 5> body{};
    Ramp aperture;
    Ramp gain, direct, air;
    proto::SplitMix64 noise{};
    Stereo noiseLow, noiseHigh;
    bool active = false;

    void start(uint32_t id, Family family) {
        noise = proto::SplitMix64(proto::mixSeed(id, 0x4445534bull + family));
        for (int i = 0; i < playerCount; ++i) players[i].seat(i, noise);
    }

    float tone(Family family, float hz, float pressure, float samplingPeriod,
              const Controls& p, float opening, bool first) {
        const float reg = unit((hz - 100.f) / 380.f);
        const float bodyScale = .72f + .56f * p.weight;
        float edge, trim = 1.f;
        auto band = [&](int i, float center, float width, float magnitude) {
            body[i].tune(center, width, magnitude, samplingPeriod, first);
        };
        if (family == Strings) {
            const float s = .56f + .59f * reg;
            band(0, 290.f * s, 83.f * s, .88f * bodyScale);
            band(1, 454.f * s, 114.f * s, .72f * bodyScale);
            band(2, 591.f * s, 150.f * s, .59f);
            band(3, 1070.f * s, 380.f * s, .42f);
            band(4, 2210.f + 590.f * reg, 1040.f, .76f + 2.05f * pressure);
            direct.aim(.53f, first);
            edge = 1700.f + 1.75f * hz + 20000.f * square(pressure);
            trim = 1.f / (1.f + .76f * std::max(0.f, pressure - .56f));
        } else if (family == Brass) {
            const float s = .86f + .29f * reg;
            band(0, 360.f * s, 295.f, .36f * bodyScale);
            band(1, 680.f * s, 330.f, .49f + .39f * pressure);
            band(2, 1120.f * s, 450.f, .85f * pressure);
            band(3, 2190.f, 740.f, .72f * square(pressure));
            band(4, 3570.f, 1580.f, 1.28f * square(pressure));
            direct.aim(.72f * bodyScale, first);
            trim = 1.f / (1.f + 2.68f * square(std::max(0.f, pressure - .5f)));
            edge = 580.f + 2.4f * hz + 16800.f * (.4f + .6f * pressure) * square(pressure);
        } else {
            // Vocal tract targets for closed mouth, oo, oh, ah. Widen the
            // lowest formants for upper voices and let F1 follow the note.
            constexpr float vowels[][5]{
                {248,  940, 2080, 2780, 3450},
                {337,  823, 2190, 2850, 3470},
                {508,  914, 2400, 2900, 3560},
                {774, 1210, 2630, 3110, 3890}};
            const float v = 3.f * p.vowel * (.58f + .42f * opening);
            const int index = std::min(2, static_cast<int>(v));
            auto formant = [&](int i) {
                const float a = vowels[index][i];
                const float b = vowels[index + 1][i];
                return (a + (b - a) * (v - index)) * (1.f + .14f * reg);
            };
            const float open = .18f + .82f * smoothstep(v);
            constexpr float directGain = .22f;
            const float presence = .25f + 1.65f * square(pressure);
            const Band formants[]{
                {std::max(formant(0), std::min(hz, 980.f)), 93.f + 162.f * reg,
                 (2.25f + 1.35f * p.vowel) * bodyScale},
                {formant(1), 105.f + 115.f * reg, 2.7f * open},
                {formant(2), 178.f, 2.54f * open * presence},
                {formant(3), 227.f, 1.79f * open * presence},
                {formant(4), 308.f, 1.02f * open * presence}};
            for (int i = 0; i < 5; ++i)
                band(i, formants[i].center, formants[i].width, formants[i].level);
            direct.aim(directGain, first);
            trim = choirTrim(formants, hz, directGain);
            edge = 4650.f + 10200.f * pressure;
        }
        const float limit = .45f / samplingPeriod;
        aperture.aim(std::log2(std::clamp(std::min(edge, limit) / hz, 2.f, float(1 << bands))) - 1.f,
                     first);
        return trim;
    }

    void update(Family family, const Controls& p, float hz, double secondsPerSample,
                float age, float held, float velocity, float attack) {
        if (p.level[family] < .00001f) {
            active = false;
            gain = {};
            return;
        }
        const bool first = !active;
        active = true;
        const float accent = 1.f - smoothstep(age * 6.f);
        const float envelope = unit(held / attack);
        const float pressure = unit(.38f * p.timbre + .43f * p.dynamics + .19f * velocity +
                                    .26f * velocity * accent - .14f * (1.f - envelope));
        const float period = static_cast<float>(secondsPerSample);
        const float dt = period * controlFrames;
        // Very large bends must fade out beyond the passband instead of
        // wrapping the phase increment or sticking at the last usable pitch.
        const float audibility = 1.f - smoothstep((hz * period - .37f) / .035f);
        hz = std::min(hz, .41f / period);
        const float step = static_cast<float>(cycle * hz * secondsPerSample);
        float retakes = 0;
        for (int i = 0; i < playerCount; ++i)
            retakes += players[i].update(family, i, dt, step, held, age, attack, velocity, p, first);
        const float trim = tone(family, hz, pressure, period, p, smoothstep(held / (1.4f * attack)), first);
        constexpr float calibration[]{.037f, .039f, .036f};
        const float dynamicGain = .22f + (1.82f - .58f * p.dynamics) * p.dynamics;
        gain.aim(calibration[family] * p.level[family] * dynamicGain * velocity * trim * audibility);
        const float breath = (family == Strings ? .14f : .074f) * p.air;
        const float chiff = (family == Choir ? .18f : .53f) * accent * velocity;
        air.aim(smoothstep(held * 240.f) * (breath * (1.f + .65f * retakes) + chiff * p.air));
    }

    Stereo tick(float low, float high, const Spectrum& tables) {
        const float level = std::clamp(aperture.next(), 0.f, float(bands - 1));
        const int band = std::min(bands - 2, int(level));
        const float mix = level - band;
        Stereo source;
        for (auto& player : players)
            source = source + player.tick(tables[band], tables[band + 1], mix);
        const Stereo raw{noise.bipolar(), noise.bipolar()};
        noiseLow = noiseLow + (raw - noiseLow) * low;
        noiseHigh = noiseHigh + (raw - noiseHigh) * high;
        source = source + (noiseHigh - noiseLow) * air.next();
        Stereo sum = source * direct.next();
        for (auto& mode : body) sum = sum + mode.tick(source);
        return sum * gain.next();
    }
};

struct Voice {
    std::array<Section, SectionCount> section{};
    Controls controls{};
    uint32_t id = 0;
    float frequency = 0, target = 0, velocity = 0;
    float age = 0, held = 0, attack = 0;
    float releaseGain = 1, releaseDecay = 0;
    int remaining = 0, fading = 0;
    bool active = false, released = false;
};

} // namespace

struct Ensemble::State {
    std::array<Voice, polyphony> voices{};
    std::array<Voice, 6> tails{};
    double period;
    float smoothing, low, high;
    int fadeFrames;

    explicit State(double sampleRate) {
        period = 1.0 / sampleRate;
        smoothing = 1.f - std::exp(-controlFrames * period / .009f);
        low = 1.f - std::exp(-2.f * pi * 850.f * period);
        high = 1.f - std::exp(-2.f * pi * 7000.f * period);
        fadeFrames = static_cast<int>(.005 * sampleRate);
    }

    static float pitch(float hz) {
        return std::clamp(hz, 1.f, 1000000.f);
    }

    Voice& acquire() {
        Voice* victim = nullptr;
        float best = 1e9f;
        for (auto& v : voices) {
            if (!v.active) return v;
            const float level = v.velocity * v.releaseGain * unit(v.held / std::max(v.attack, .001f));
            const float score = v.released ? level : 2.f + v.velocity;
            if (!victim || score < best || (score == best && v.age > victim->age)) {
                best = score;
                victim = &v;
            }
        }
        if (victim->age == 0.f) return *victim;
        auto* tail = &tails[0];
        for (auto& candidate : tails)
            if (!candidate.active || candidate.fading < tail->fading) tail = &candidate;
        *tail = *victim;
        tail->fading = fadeFrames;
        return *victim;
    }

    void add(Voice& v, float* left, float* right, int frames,
             const Performance& p, const EnsembleParams& e) const {
        const auto& tables = exciters().data;
        if (v.released && v.releaseDecay == 0.f)
            v.releaseDecay = std::exp(-6.907755f * period / (.07f + 2.93f * square(unit(e.release))));
        for (int pos = 0; pos < frames && v.active;) {
            if (!v.remaining) {
                const float dt = period * controlFrames;
                const bool start = v.age == 0.f;
                v.controls.follow(p, e, start ? 1.f : smoothing);
                if (start)
                    v.attack = (.008f + 1.26f * square(unit(e.attack))) * (1.31f - .44f * v.velocity);
                const float glide = (v.target - v.frequency) * std::min(1.f, dt / .003f);
                v.frequency += std::clamp(glide, -.25f * v.frequency, .3333f * v.frequency);
                if (std::abs(v.target - v.frequency) < v.target * 1.e-6f) v.frequency = v.target;
                v.age += dt;
                if (!v.released) v.held = v.age;
                for (int i = 0; i < SectionCount; ++i)
                    v.section[i].update(static_cast<Family>(i), v.controls, v.frequency, period,
                                        v.age, v.held, v.velocity, v.attack);
                v.remaining = controlFrames;
            }
            const int count = std::min(frames - pos, v.remaining);
            for (int j = 0; j < count; ++j) {
                Stereo sum;
                for (int i = 0; i < SectionCount; ++i)
                    if (v.section[i].active) sum = sum + v.section[i].tick(low, high, tables[i]);
                float gain = v.releaseGain;
                if (v.released) v.releaseGain *= v.releaseDecay;
                if (v.fading > 0) {
                    gain *= smoothstep(float(v.fading) / fadeFrames);
                    if (--v.fading == 0) v.active = false;
                }
                left[pos] += sum.l * gain;
                right[pos] += sum.r * gain;
                ++pos;
                if (!v.active || v.releaseGain < .00001f) {
                    v.active = false;
                    return;
                }
            }
            v.remaining -= count;
        }
    }
};

Ensemble::Ensemble() = default;
Ensemble::~Ensemble() = default;
Ensemble::Ensemble(Ensemble&&) noexcept = default;
Ensemble& Ensemble::operator=(Ensemble&&) noexcept = default;

void Ensemble::prepare(double sampleRate) {
    sampleRate = std::isfinite(sampleRate) ? std::clamp(sampleRate, 32000., 192000.) : 48000.;
    (void)exciters();
    (void)proto::sharedSineTable();
    state_ = std::make_unique<State>(sampleRate);
}

void Ensemble::reset() {
    if (!state_) return;
    for (auto& v : state_->voices) v.active = false;
    for (auto& v : state_->tails) v.active = false;
}

bool Ensemble::playing() const noexcept {
    if (!state_) return false;
    for (const auto& v : state_->voices) if (v.active) return true;
    for (const auto& v : state_->tails) if (v.active) return true;
    return false;
}

void Ensemble::noteOn(uint32_t id, float frequencyHz, float velocity) {
    if (unit(velocity) == 0.f) {
        noteOff(id);
        return;
    }
    if (!state_ || !(frequencyHz > 0.f) || !std::isfinite(frequencyHz)) return;
    noteOff(id);
    auto& v = state_->acquire();
    v = Voice{};
    v.id = id;
    v.active = true;
    v.frequency = v.target = state_->pitch(frequencyHz);
    v.velocity = unit(velocity);
    for (int i = 0; i < SectionCount; ++i)
        v.section[i].start(id, static_cast<Family>(i));
}

void Ensemble::noteOff(uint32_t id) {
    if (!state_) return;
    for (auto& v : state_->voices)
        if (v.active && v.id == id) v.released = true;
}

void Ensemble::retune(uint32_t id, float frequencyHz) {
    if (!state_ || !(frequencyHz > 0.f) || !std::isfinite(frequencyHz)) return;
    for (auto& v : state_->voices)
        if (v.active && !v.released && v.id == id) v.target = state_->pitch(frequencyHz);
}

void Ensemble::renderAdd(float* left, float* right, int frames,
                         const Performance& p, const EnsembleParams& e) {
    if (!state_ || frames <= 0) return;
    for (auto& v : state_->voices)
        if (v.active) state_->add(v, left, right, frames, p, e);
    for (auto& v : state_->tails)
        if (v.active) state_->add(v, left, right, frames, p, e);
}

} // namespace strata
