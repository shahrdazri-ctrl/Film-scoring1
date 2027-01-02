#include "strata/ensemble.h"

#include "core/dsp_util.h"
#include "core/sine_table.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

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
constexpr int maxHarmonic = 1 << (bands - 1);
constexpr double cycle = 4294967296.;
using Cycle = std::array<float, points + 1>;
struct Pressure { float relaxed = 0.f, difference = 0.f; };
using Wave = std::array<Pressure, points + 1>;

constexpr int calibrationHarmonics = 16;
// A pair of band-limited waveforms per seat. Interpolating their difference
// during a gesture allows bow contact, lip pressure or vocal effort to
// change the relative phase and strength of partials within one note.
struct Source {
    std::array<Wave, bands> spectrum{};
};
using Desks = std::array<Source, playerCount>;
using Phasor = std::complex<double>;

Phasor rotation(double angle) {
    return {std::cos(angle), std::sin(angle)};
}

// Fourier coefficient of the derivative of a Rosenberg glottal pulse.
// Flow rises on a raised cosine and closes on a quarter cosine. Integrate
// the two derivative segments analytically to avoid sampling the closure.
Phasor glottis(int h, double rise, double fall) {
    auto integral = [](double cycles) {
        const double x = proto::kPi * cycles;
        return std::abs(x) < 1.e-10 ? Phasor{1., 0.} : rotation(-x) * (std::sin(x) / x);
    };
    auto segment = [&](double length, double cycles) {
        return (integral(h * length - cycles) - integral(h * length + cycles)) *
               Phasor{0., -.25 * proto::kPi};
    };
    return segment(rise, .5) - rotation(-proto::kTwoPi * h * rise) * segment(fall, .25);
}

// A pressure crest travels faster than a trough in the bore.
// For scaled distance s before shock formation, a sinusoidal wave
// reaches the bell at t' = t - s sin(t). The amplitude of harmonic
// h is proportional to J_h(h*s)/h. Compute the Bessel integral once
// during table construction by midpoint quadrature on [0, pi].
// Use the cosine recurrence so no special functions are required.
struct Bore {
    std::array<double, maxHarmonic + 1> amplitude{};
    explicit Bore(double distance) {
        // The common quadrature weight cancels when the fundamental
        // is normalized. Bell radiation below cancels the factor 1/h.
        constexpr int steps = 2 * maxHarmonic;
        for (int i = 0; i < steps; ++i) {
            const double t = proto::kPi * (i + .5) / steps;
            const double c = std::cos(t - distance * std::sin(t));
            double prev = 1., current = c;
            for (int h = 1; h <= maxHarmonic; ++h) {
                amplitude[h] += current;
                const double next = 2. * c * current - prev;
                prev = current;
                current = next;
            }
        }
    }
};

// Shapes before normalization. x identifies a player's instrument or voice.
Phasor partial(Family family, double x, int h, bool firm, const Bore& bore) {
    if (family == Strings) {
        // Changing distance from the bridge moves the bow-position comb.
        const double point = (firm ? .083 : .148) + .034 * x;
        const double edge = proto::kTwoPi * point * h;
        const double travel = proto::kTwoPi * h * (.237 + .061 * x);
        const double surface = 1. - .36 * std::cos(edge) + .25 * std::sin(travel)
                                 - .23 * std::cos((2.17 + .57 * x) * h + x);
        const double slope = (firm ? .778 : 1.021) + .093 * x;
        // Different string lengths stagger the phase of the upper
        // partials while the principal pitch stays aligned.
        const double lag = .28 * x * h + .012 * h * h * x;
        return rotation(lag + .55 * std::sin(edge) + .55 * std::sin(travel)) *
               (surface / std::pow(h, slope));
    }
    if (family == Brass) {
        // Approximate radiation at the bell by differentiating up
        // to a soft roll-off. The returned wave favours different
        // partials as effective tube length and embouchure vary.
        const double width = (firm ? .427 : .366) + .049 * x;
        const double pulse = proto::kTwoPi * h * width;
        const double radiation = 1. / std::pow(1. + .113 * h, .201);
        const double amplitude = (1. + .29 * std::cos(pulse)) * (h % 2 ? 1.04 : .92);
        const double skew = (.014 + .014 * x) * h * h;
        return rotation(.25 * std::sin(pulse) + skew) * (bore.amplitude[h] * amplitude * radiation);
    }
    const double fall = (firm ? .079 : .158) + .032 * x;
    const double rise = (firm ? .351 : .475) - .049 * x;
    // Align the closure of the folds before interpolating pressure.
    // Otherwise the two pulses partly cancel the singer's formants.
    return rotation(proto::kTwoPi * h * (rise + fall)) * glottis(h, rise, fall)
           / (1. + std::pow(h * (firm ? .008 : .019), 2.));
}

struct Exciters {
    // For complex amplitudes a + t*b, retain the exact power curve
    // |a|² + 2 t Re(conj(a) b) + t² |b|² for the two source tables.
    struct Power {
        float low = 0, cross = 0, high = 0;
        float at(float t) const { return low + t * (cross + t * high); }
    };
    std::array<Power, calibrationHarmonics> glottalPower{};
    std::array<Desks, SectionCount> data{};

    Exciters() {
        constexpr double contact[]{0., -.71, .45, -.36, .83, .15, -.18};
        for (int desk = 0; desk < playerCount; ++desk) {
            const double x = contact[desk];
            const Bore gentle(.55 + .056 * x);
            const Bore pushed(.991 + .0063 * x);
            for (int f = 0; f < SectionCount; ++f) {
                const auto family = static_cast<Family>(f);
                auto& source = data[f][desk];
                const Phasor relaxed = partial(family, x, 1, false, gentle);
                const Phasor firm = partial(family, x, 1, true, pushed);
                for (int h = 1; h <= maxHarmonic; ++h) {
                    // Align the two fundamentals. The shared first table
                    // can also carry the principal's balance correction.
                    const Phasor a = partial(family, x, h, false, gentle) / relaxed;
                    const Phasor b = partial(family, x, h, true, pushed) / firm;
                    if (f == Choir && h <= calibrationHarmonics) {
                        auto& power = glottalPower[h - 1];
                        power.low += static_cast<float>(std::norm(a) / playerCount);
                        power.cross += static_cast<float>(2. * std::real(std::conj(a)*(b-a)) / playerCount);
                        power.high += static_cast<float>(std::norm(b-a) / playerCount);
                    }
                    const Phasor step = rotation(proto::kTwoPi * h / points);
                    Phasor position{1., 0.};
                    Cycle base, delta;
                    for (int i = 0; i < points; ++i) {
                        base[i] = static_cast<float>((position * a).imag());
                        delta[i] = static_cast<float>((position * (b - a)).imag());
                        position *= step;
                    }
                    for (int band = 0; band < bands; ++band) {
                        if (h > (1 << band)) continue;
                        const float gain = square(1.f - square(float(h - 1) / (1 << band)));
                        auto& wave = source.spectrum[band];
                        for (int i = 0; i < points; ++i) {
                            wave[i].relaxed += gain * base[i];
                            wave[i].difference += gain * delta[i];
                        }
                        wave[points] = wave[0];
                    }
                }
            }
        }
    }
};

const Exciters& exciters() {
    static const Exciters shared;
    return shared;
}

// Adjacent pressure values share a memory fetch and every waveform
// at this seat shares the same interpolating fraction.
struct ReadHead {
    static constexpr int shift = 32 - phaseBits;
    int i;
    float fraction;
    explicit ReadHead(uint32_t phase)
        : i(static_cast<int>(phase >> shift)),
          fraction(static_cast<float>(phase & ((1u << shift) - 1)) * (1.f / (1u << shift))) {}

    Pressure read(const Wave& table) const {
        const auto a = table[i], b = table[i + 1];
        return {a.relaxed + fraction * (b.relaxed - a.relaxed),
                a.difference + fraction * (b.difference - a.difference)};
    }
};

struct Stereo {
    float l = 0, r = 0;
    Stereo operator+(Stereo b) const { return {l + b.l, r + b.r}; }
    Stereo operator-(Stereo b) const { return {l - b.l, r - b.r}; }
    Stereo operator*(float b) const { return {l * b, r * b}; }
};

// Trapezoidal state-variable bandpass, with a unit peak before 'level'.
// Interpolate coefficients at audio rate so vibrato and vowel movements
// pass continuously across resonance peaks.
// Store each state across the parallel modes so a compiler can vectorize
// the recurrences. The single contact band uses the same signal path.
template<int N>
struct Resonators {
    using Row = std::array<float, N>;
    struct Line {
        Row current{}, step{}, end{};
        void aim(int i, float value, bool snap) {
            current[i] = snap ? value : end[i];
            end[i] = value;
            step[i] = (value - current[i]) / controlFrames;
        }
    };
    Row xL{}, xR{}, yL{}, yR{};
    Line a, b, c, gain;

    void tune(int i, float hz, float bandwidth, float level, float seconds, bool start) {
        const float g = std::tan(pi * std::min(.44f, hz * seconds));
        const float k = bandwidth / hz;
        const float alpha = 1.f / (1.f + g * (g + k));
        a.aim(i, alpha, start);
        b.aim(i, g * alpha, start);
        c.aim(i, g * g * alpha, start);
        gain.aim(i, k * level, start);
    }

    Stereo add(Stereo source, Stereo sum = {}) {
        Row l, r;
        for (int i = 0; i < N; ++i) {
            const float errorL = source.l - yL[i], errorR = source.r - yR[i];
            const float bpL = xL[i] * a.current[i] + errorL * b.current[i];
            const float bpR = xR[i] * a.current[i] + errorR * b.current[i];
            yL[i] += (xL[i] * b.current[i] + errorL * c.current[i]) * 2.f;
            yR[i] += (xR[i] * b.current[i] + errorR * c.current[i]) * 2.f;
            xL[i] = bpL * 2.f - xL[i];
            xR[i] = bpR * 2.f - xR[i];
            l[i] = bpL * gain.current[i];
            r[i] = bpR * gain.current[i];
            a.current[i] += a.step[i];
            b.current[i] += b.step[i];
            c.current[i] += c.step[i];
            gain.current[i] += gain.step[i];
        }
        // Preserve the original summation order.
        for (int i = 0; i < N; ++i)
            sum = sum + Stereo{l[i], r[i]};
        return sum;
    }
};

// Estimate the vowel's energy from the glottal harmonics and analogue
// bandpass response. This keeps a note directly on a narrow F1 or F2 from
// jumping out of a chord. There is no compressor following the waveform.
struct Band {
    float center, width, level;
};

float choirTrim(const Band (&formants)[8], float fundamental, float direct, float effort, float aperture) {
    const int band = std::min(bands - 2, int(aperture));
    const float cutoff = static_cast<float>(1 << band);
    const float mix = aperture - band;
    float energy = 0;
    const auto& power = exciters().glottalPower;
    for (int i = 0; i < calibrationHarmonics; ++i) {
        if (i >= 2 * cutoff) break;
        const float hz = fundamental * (1 + i);
        const float lower = square(std::max(0.f, 1.f - square(i / cutoff)));
        const float upper = square(1.f - square(.5f * i / cutoff));
        const float taper = lower + (upper - lower) * mix;
        float real = direct, imaginary = 0;
        for (const auto& [center, width, level] : formants) {
            const float q = (square(hz) - square(center)) / (hz * width);
            const float x = level / (1.f + q * q);
            real += x;
            imaginary -= q * x;
        }
        // Approximate the contribution to perceived level of the
        // low-frequency roll-off and presence range.
        const float low = square(hz) / (square(hz) + square(38.f));
        const float high = 1.f + 1.45f * square(square(hz)) /
                                  (square(square(hz)) + square(square(1682.f)));
        energy += high * square(low) * power[i].at(effort) * square(taper) * (real * real + imaginary * imaginary);
    }
    return 1.85f / std::sqrt(.076f + energy);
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

// Smoothed aperiodic force. Its clock and generator are independent of the
// audio-rate air source, so a different sample rate preserves the gesture.
struct Force {
    proto::SplitMix64 rng{};
    float from = 0, to = 0, fraction = 1, speed = 0;

    float next(float dt, float rate) {
        if (fraction >= 1.f) {
            fraction -= 1.f;
            speed = rate * (.7f + .7f * rng.unipolar());
            from = to;
            to = rng.bipolar();
        }
        const float value = from + smoothstep(fraction) * (to - from);
        fraction += speed * dt;
        return value;
    }
};

struct Player {
    uint32_t phase = 0;
    Ramp rate, amplitude, color, rootMix, effort;
    float panL = 0, panR = 0;
    float vibrato = 0, drift = 0, bow = 0;
    float variation = 0, delay = 0;
    float timeToChange = 0, duration = 0;
    float x = 0, y = 0, a = 0, b = 0, c = 0;
    // Fast fluctuations of bow friction, lip seal or vocal fold
    // closure. Their clock is independent of the slow phrase envelope.
    Force pressure, texture;
    float turbulence = 0;
    float tracking = 0;

    void seat(int index, Family family, float seconds, proto::SplitMix64& rng,
              proto::SplitMix64& seating) {
        constexpr float seats[]{0.f, -.87f, .58f, .88f, -.43f, -.68f, .21f};
        // Keep the same musicians on the stage. Fully independent phase
        // draws can cancel the fundamental against another held layer.
        // Move at most 2.5% of a cycle along the shorter arc on a new take.
        phase = static_cast<uint32_t>(seating.next());
        const auto delta = static_cast<int32_t>(static_cast<uint32_t>(rng.next()) - phase);
        phase += static_cast<uint32_t>(static_cast<int32_t>(.05f * delta));
        panL = std::sqrt(.5f - .5f * seats[index]);
        panR = std::sqrt(.5f + .5f * seats[index]);
        auto vary = [&](float depth) {
            const float base = seating.unipolar();
            return base + depth * (rng.unipolar() - base);
        };
        vibrato = vary(.065f);
        drift = vary(.065f);
        bow = vary(.15f);
        variation = seating.bipolar();
        variation += .15f * (rng.bipolar() - variation);
        delay = index == 0 ? 0.f : vary(.15f);
        // Keep both streams aligned for the next seat. Pressure and
        // breath timing remain independent on every take.
        seating.next();
        seating.next();
        pressure.rng = proto::SplitMix64(rng.next());
        timeToChange = (.71f + 1.82f * rng.unipolar()) * (family == Strings ? 1.f : 2.2f);
        duration = (family == Strings ? .095f : .27f) * (1.f + .24f * variation);

        // One resonance per player before panning. Bridge hill, bell or
        // singer's formant cluster. Slightly different sizes across seats.
        constexpr float peaks[]{2650.f, 1730.f, 2950.f};
        constexpr float sizes[]{1.f, .88f, 1.12f, .95f, .84f, 1.06f, 1.16f};
        const float g = std::tan(pi * seconds * peaks[family] * sizes[index]);
        a = 1.f / (1.f + g * (g + .29f));
        b = g * a;
        c = g * b;
    }

    // Closely spaced notes use neighboring positions along each player's
    // phrase. Keep breath and pressure noise independent between notes.
    void phrase(int i, float key, uint64_t pitchSeed) {
        auto wrap = [](float t) { return t - std::floor(t); };
        const auto* table = proto::sharedSineTable().data();
        const float x = proto::sharedSineLookup(table, wrap(.023f * key + .31f * i) * proto::kTwoPi);
        const float y = proto::sharedSineLookup(table, wrap(.079f * key + .67f * i) * proto::kTwoPi);
        const auto offset = static_cast<int64_t>(cycle * .015f * (.67f * x + .28f * y));
        phase += static_cast<uint32_t>(offset);
        constexpr float movement = .42f;
        vibrato = wrap(vibrato + movement * (.69f * x + .29f * y));
        bow = wrap(bow + movement * (.5f * x - .42f * y));
        drift = wrap(drift + .0064f * y);
        timeToChange *= 1.f + .7f * movement * x;
        delay *= 1.f + .28f * movement * y;
        variation += .11f * movement * x;
        pressure.rng = proto::SplitMix64(proto::mixSeed(pressure.rng.next(), pitchSeed));
        texture.rng = proto::SplitMix64(proto::mixSeed(pressure.rng.next(), 0x5739));
    }

    float update(Family family, int index, float dt, float phaseStep, float held,
                 float age, float attack, float velocity, const Controls& p,
                 float join, float release, bool start, float level, float fundamental, float scoop) {
        const float force = pressure.next(dt, family == Brass ? 8.f : 5.f);
        const float u = advanceLfo(drift, dt * (.29f + .17f * variation));
        const float v = advanceLfo(vibrato, dt * (5.25f + 1.03f * variation + .34f * u + .52f * force));
        const float change = advanceLfo(bow, dt * (6.8f - variation + u));
        // The principal still owns the event time. Let the other
        // players enter over a few milliseconds even on a short note.
        constexpr float lag[]{.029f, .022f, .045f};
        const float arrival = p.spread * delay * std::min(attack * .53f, .16f * attack + lag[family]);
        constexpr float variety[]{.24f, .19f, .29f};
        const float t = unit((held - arrival) / (attack * (1.f + variation * variety[family])));
        const float onset = family == Choir ? smoothstep(t) :
                            family == Strings ? t * (2.f - t) :
                            smoothstep(1.14f * t) * (1.f + .125f * velocity * (1.f - t));
        constexpr float settle[]{.107f, .083f, .148f};
        const float accent = 1.f - smoothstep(age / (settle[family] * (1.f + .3f * variation)));
        const float extent = family == Brass ? .75f : 1.10f;
        constexpr float seats[]{0.f, -1.f, 1.f, -.56f, .56f, .25f, -.25f};
        const float driftCents = (15.6f * seats[index] + (1.f + 5.f * p.motion) * u +
                                  3.f * force * p.motion) * p.spread;
        const float vibratoCents = p.vibrato * smoothstep((age - .044f - .027f * variation) * 3.7f) *
                                   (24.f + 6.f * u + 6.f * force) * v;
        const float capture = 1.f - smoothstep((age - arrival) / (settle[family] * .62f));
        // The principal changes fingers on the beat. Supporting
        // players settle from the previous pitch over a few ms.
        if (start || join == 0.f) {
            tracking = phaseStep;
        } else {
            constexpr float lagTime[]{.014f, .009f, .020f};
            const float lag = delay * p.spread * lagTime[family];
            const float deviation = (tracking - phaseStep) * (lag / (lag + dt));
            // Keep the pitch inside the guard band of the selected
            // waveform even during a rapid downward leap.
            const float limit = phaseStep * std::min(.082f, (.16f + .18f * delay) * join);
            tracking = phaseStep + std::clamp(deviation, -limit, limit);
        }
        const float startPitch = index ? ((family == Choir ? 32.f : 22.f) * variation) * capture : 0.f;
        // A bow change or a new syllable interrupts the vibrato and
        // player pressure before the next pitch comes into focus.
        constexpr float captureCents[]{-18.f, 17.f, -27.f};
        const float catchPitch = (captureCents[family] + 20.f * variation) * join;
        const float vibratoPitch = vibratoCents * (1.f - .9f * join);
        const float cents = startPitch + catchPitch + extent * (driftCents + vibratoPitch) +
                            (scoop + 15.f * variation) * accent - release * (4.f + 7.f * variation);
        timeToChange -= dt;
        if (timeToChange < 0.f)
            timeToChange += (1.4f + 2.2f * pressure.rng.unipolar()) * (family == Strings ? 1.f : 2.f);
        const float retake = p.motion * smoothstep(1.f - std::abs(2.f * timeToChange / duration - 1.f));
        const float trem = smoothstep((p.motion - .68f) / .32f);
        const float energy = .43f * p.timbre + .37f * p.dynamics + .2f * velocity;
        // Lips come into focus as pressure builds. A string starts
        // with a bite that relaxes once the bow is travelling freely.
        float accentColor = (family == Choir ? .12f : .28f) * accent * velocity;
        if (family == Brass) {
            // A tongue release lets air through before the lip buzz
            // and the upper partials have fully established.
            const float rise = (.054f + .18f * attack) * (1.f + .34f * variation);
            const float tongue = 1.f - smoothstep((held - arrival) / rise);
            accentColor = (.91f * velocity - .31f) * accent - .64f * tongue;
        }
        const float drive = 1.35f * energy - .24f + accentColor + .08f * variation;
        constexpr float slipRate[]{210.f, 179.f, 109.f};
        constexpr float depth[]{.015f, .016f, .013f};
        const float flutter = texture.next(dt, slipRate[family] * (1.f + .20f * variation));
        const float unstable = .98f * p.air + .73f * p.motion + .26f * p.spread +
                               2.57f * capture + 1.22f * retake;
        // Small bounded changes in phase, free from long term pitch drift.
        const float pulse = flutter * depth[family] * unstable;
        const float slip = std::clamp((pulse - turbulence) / dt, -12.f, 12.f);
        turbulence = pulse;
        const float gesture = p.motion * (.17f * force + .11f * u) - .31f * retake +
                              pulse * (family == Strings ? 5.6f : 3.3f);
        effort.aim(smoothstep(drive + gesture - .24f * join - .22f * release), start);
        rootMix.aim(fundamental - 1.f, start);
        float gain = level * onset;
        gain *= 1.f + p.motion * (.095f * u + .105f * force) + .05f * variation;
        gain *= 1.f - .88f * retake;
        gain *= 1.f - trem * (.32f + .46f * change);
        gain *= 1.f + square(velocity) * accent * (family == Choir ? .09f : .39f);
        constexpr float gap[]{.42f, .51f, .31f};
        gain *= 1.f - join * (gap[family] + .15f * variation);
        amplitude.aim(gain * (1.f + (family == Choir ? 3.51f : 2.33f) * pulse));
        color.aim(.29f * (.16f + .5f * p.dynamics + .29f * accent + .18f * p.motion * force)
                  * (1.f - release), start);
        const float limit = .065f * phaseStep;
        const float shift = std::clamp(static_cast<float>(slip * dt * cycle / controlFrames), -limit, limit);
        rate.aim(tracking * std::exp2(cents / 1200.f) + shift, start);
        return retake;
    }

    Stereo tick(const Source& table, int band, float mix) {
        const ReadHead head(phase);
        const auto lo = head.read(table.spectrum[band]);
        const auto hi = head.read(table.spectrum[band + 1]);
        const float correction = rootMix.next() * head.read(table.spectrum[0]).relaxed;
        const float base = lo.relaxed + mix * (hi.relaxed - lo.relaxed);
        const float change = lo.difference + mix * (hi.difference - lo.difference);
        const float wave = base + effort.next() * change;
        phase += static_cast<uint32_t>(rate.next());
        const float raw = (wave + correction) * amplitude.next();
        const float error = raw - y;
        const float bp = a * x + b * error;
        y += 2.f * (b * x + c * error);
        x = 2.f * bp - x;
        const float out = raw + color.next() * bp;
        return {out * panL, out * panR};
    }
};

struct Section {
    std::array<Player, playerCount> players{};
    Resonators<8> body;
    Ramp aperture;
    Ramp gain, direct, air, pickup;
    Resonators<1> contact;
    Force breath;
    float direction = 0.f;
    proto::SplitMix64 noise{};
    Stereo noiseLow, noiseHigh;
    bool active = false;

    void start(uint64_t id, uint64_t layout, Family family, float seconds, float hz) {
        proto::SplitMix64 seating(proto::mixSeed(layout, 0x4445534bull + family));
        noise = proto::SplitMix64(proto::mixSeed(id, 0x4445534bull + family));
        const float key = 12.f * std::log2(hz / 220.f);
        const auto pitchSeed = static_cast<uint64_t>(std::lround(8192.f + key * 16.f));
        for (int i = 0; i < playerCount; ++i) {
            players[i].seat(i, family, seconds, noise, seating);
            players[i].phrase(i, key, pitchSeed);
        }
        noise = proto::SplitMix64(proto::mixSeed(noise.next(), pitchSeed));
        breath.rng = proto::SplitMix64(noise.next());
        direction = noise.unipolar();
    }

    float tone(Family family, float hz, float pressure, float samplingPeriod, float drift,
              const Controls& p, float opening, bool first) {
        const float reg = unit((hz - 100.f) / 380.f);
        const float bodyScale = .72f + .56f * p.weight;
        float edge, trim = 1.f;
        auto brightness = [&](float cutoff) {
            const float end = std::min(cutoff, .45f / samplingPeriod);
            return std::log2(std::clamp(end / hz, 2.f, float(1 << bands))) - 1.f;
        };
        auto band = [&](int i, float center, float width, float magnitude) {
            body.tune(i, center, width, magnitude, samplingPeriod, first);
        };
        if (family == Strings) {
            // The principal corpus modes change with register, while
            // the bridge and fingerboard ring in a higher, narrower range.
            const float s = .51f + .52f * reg;
            band(0, 283.f * s, 95.f * s, .68f * bodyScale);
            band(1, 442.f * s, 95.f * s, .73f * bodyScale);
            band(2, 548.f * s, 111.f * s, .73f);
            band(3, 816.f * s, 169.f * s, .56f);
            band(4, 1132.f * s, 205.f * s, .57f);
            band(5, 1516.f * s, 266.f * s, .45f);
            band(6, 2220.f + 470.f * reg, 921.f, .42f + .97f * pressure);
            band(7, 3190.f + 380.f * reg, 692.f, .19f + .81f * pressure);
            direct.aim(.38f, first);
            edge = 1700.f + 1.75f * hz + 20000.f * square(pressure);
            trim = 1.f / (1.f + .76f * std::max(0.f, pressure - .56f));
        } else if (family == Brass) {
            const float s = .86f + .29f * reg;
            band(0, 360.f * s, 295.f, .36f * bodyScale);
            band(1, 680.f * s, 330.f, .49f + .39f * pressure);
            band(2, 1120.f * s, 450.f, .85f * pressure);
            band(3, 2190.f, 740.f, .72f * square(pressure));
            band(4, 3570.f, 1580.f, 1.14f * square(pressure));
            // Lower bell modes and a wider edge as the lip closes faster.
            band(5, 475.f * s, 164.f, .31f * bodyScale);
            band(6, 1635.f * s, 381.f, .45f * square(pressure));
            band(7, 4170.f * s, 1270.f, .71f * square(pressure));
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
            // Louder syllables open further, leaving the open vowel
            // playable even at lower pressures.
            const float jaw = .115f * square(pressure) * (1.f - .77f * p.vowel);
            const float v = 3.f * unit(p.vowel * (.31f + .69f * opening) + .12f * drift +
                                       .073f * (1.f - opening) + jaw);
            const int index = std::min(2, static_cast<int>(v));
            auto formant = [&](int i) {
                const float a = vowels[index][i];
                const float b = vowels[index + 1][i];
                return (a + (b - a) * (v - index)) * (1.f + .14f * reg + .038f * drift);
            };
            const float open = .41f + .59f * smoothstep(v);
            constexpr float directGain = .125f;
            const float presence = .49f + 1.83f * square(pressure);
            // A closed mouth couples to a nasal cavity, introducing a
            // low resonance and a shallow antiresonance above it.
            const float closed = 1.f - smoothstep(.88f * v);
            const Band formants[]{
                {std::max(formant(0), std::min(hz, 980.f)), 93.f + 162.f * reg,
                 (2.25f + 1.35f * p.vowel) * bodyScale},
                {formant(1), 105.f + 115.f * reg, 3.56f * open},
                {formant(2), 178.f, 3.7f * open * presence},
                {formant(3), 227.f, 1.79f * open * presence},
                {formant(4), 308.f, 1.02f * open * presence},
                {302.f + 80.f * reg, 140.f, .73f * closed},
                {580.f + 145.f * reg, 186.f, -.51f * closed},
                {4070.f + 635.f * reg, 680.f, .7f * presence}};
            for (int i = 0; i < 8; ++i)
                band(i, formants[i].center, formants[i].width, formants[i].level);
            direct.aim(directGain, first);
            // Use the actual gestures, including the aspirated onset,
            // sustained pressure changes and phrase release.
            float effort = 0, level = 0;
            for (const auto& player : players) {
                const float strength = square(player.amplitude.end);
                effort += strength * player.effort.end;
                level += strength;
            }
            edge = 4650.f + 10200.f * pressure;
            const float openingBand = brightness(edge);
            aperture.aim(openingBand, first);
            return choirTrim(formants, hz, directGain, effort / std::max(level, 1.e-9f), openingBand);
        }
        aperture.aim(brightness(edge), first);
        return trim;
    }

    void update(Family family, const Controls& p, float hz, double secondsPerSample,
                float age, float held, float velocity, float attack, float join) {
        if (p.level[family] < .00001f) {
            active = false;
            gain = {};
            return;
        }
        const bool first = !active;
        active = true;
        const float release = smoothstep((age - held) * 7.f);
        const float accent = 1.f - smoothstep(age * (family == Brass ? 12.f : 6.f));
        const float envelope = unit(held / attack);
        const float dt = static_cast<float>(secondsPerSample * controlFrames);
        const float crowd = breath.next(dt, family == Strings ? 3.5f : 2.4f);
        const float arc = advanceLfo(direction, dt * (.39f + .10f * crowd));
        const float motion = p.motion * (.69f * crowd + .31f * arc);
        const float bitePressure = (family == Brass ? .54f : .26f) * velocity * accent;
        const float pressure = unit(.114f * motion + .38f * p.timbre + .43f * p.dynamics + .19f * velocity +
                                    bitePressure - .14f * (1.f - envelope) -
                                    .32f * release + .085f * join);
        const float period = static_cast<float>(secondsPerSample);
        // Very large bends must fade out beyond the passband instead of
        // wrapping the phase increment or sticking at the last usable pitch.
        const float audibility = 1.f - smoothstep((hz * period - .37f) / .035f);
        hz = std::min(hz, .41f / period);
        const float step = static_cast<float>(cycle * hz * secondsPerSample);
        // Give the principal more of the fundamental in low registers.
        // Conserve nominal squared gain across all seven players and keep
        // the full section in the upper partials. At zero spread this has
        // no effect. Ramp the balance through pitch bends and legato.
        constexpr float others = playerCount - 1;
        const float section = smoothstep(2.f * p.spread);
        const float principal = std::sqrt(square(1.35f) + others * (1.f - square(section)));
        const float support = 1.f - .714f * (1.f - .52f * smoothstep((hz - 180.f) / 320.f));
        const float lead = std::sqrt(1.f + others * square(section / principal) * (1.f - square(support)));
        // At high pitch, the same bend in cents accumulates many more
        // cycles before settling. That can flip the phase of a held horn
        // against another layer when playing just a little harder. Narrow
        // the velocity-dependent bend smoothly towards a 13-cent attack.
        // Pressure, overtone buildup and tongue noise still follow touch.
        float scoop = family == Brass ? -23.f + 77.f * velocity :
                      family == Strings ? -16.f : -32.f;
        if (family == Brass && hz > 280.f) {
            const float distance = (hz - 280.f) / 157.f;
            scoop = 13.f + (scoop - 13.f) / (1.f + square(distance));
        }
        float retakes = 0;
        for (int i = 0; i < playerCount; ++i)
            retakes += players[i].update(family, i, dt, step, held, age, attack, velocity, p, join,
                                         release, first, i ? section : principal, i ? support : lead, scoop);
        const float opening = family == Choir ? .098f + 1.53f * attack : 1.4f * attack;
        const float open = smoothstep(held / opening) * (1.f - .83f * release - .42f * join);
        const float trim = tone(family, hz, pressure, period, motion, p, open, first);
        constexpr float calibration[]{.049f, .0292f, .0329f};
        const float dynamicGain = .22f + (1.82f - .58f * p.dynamics) * p.dynamics;
        gain.aim(calibration[family] * p.level[family] * dynamicGain * velocity * trim * audibility);
        const float density = static_cast<float>(std::sqrt(1. / (48000. * secondsPerSample)));
        // A change of bow, a tongue on the mouthpiece and an aspirated
        // vowel have distinct durations. Keep a little of the gesture on
        // a slur, while avoiding a complete restart of the noise envelope.
        constexpr float duration[]{.12f, .077f, .18f};
        constexpr float sustained[]{.71f, .54f, .63f};
        constexpr float initial[]{4.22f, 9.f, 5.16f};
        const float contactTime = duration[family] + .16f * attack;
        const float bite = 1.f - smoothstep(age / contactTime);
        const float change = 1.15f * join + .41f * retakes;
        const float chiff = initial[family] * (bite + change + .31f * release) * (.26f + .83f * velocity);
        const float startWeight = .12f + .88f * smoothstep(.13f + held / (.022f + .37f * attack));
        const float flow = family == Brass ? startWeight + .39f * (1.f - startWeight) : startWeight;
        const float noiseLevel = density * p.air * flow * smoothstep(held * 240.f) *
                                 (1.f - .78f * release);
        const float gust = sustained[family] * (1.f + .34f * motion) + .58f * chiff;
        // Some air always passes through the singer's open vocal tract.
        air.aim(noiseLevel * (family == Choir ? .32f * gust + 1.09f : gust));
        // A broad resonance outside the pitched path keeps the sound
        // of the contact present even during a quiet, dark opening.
        constexpr float center[]{3040.f, 2230.f, 2080.f};
        constexpr float width[]{1770.f, 1630.f, 2200.f};
        contact.tune(0, center[family] * (.78f + .46f * pressure + .12f * motion),
                     width[family], noiseLevel * (chiff + sustained[family]), period, first);
        pickup.aim(.2f * p.motion * smoothstep(held / .04f));
    }

    void add(Stereo* sums, int count, float low, float high, const Desks& tables) {
        // Render one seat at a time. Reuse that player's waveform and
        // filter state while sharing the same cutoff trajectory.
        int band[controlFrames];
        float mix[controlFrames];
        Stereo signal[controlFrames]{};
        for (int j = 0; j < count; ++j) {
            const float level = std::clamp(aperture.next(), 0.f, float(bands - 1));
            band[j] = std::min(bands - 2, int(level));
            mix[j] = level - band[j];
        }
        for (int i = 0; i < playerCount; ++i) {
            auto& player = players[i];
            for (int j = 0; j < count; ++j)
                signal[j] = signal[j] + player.tick(tables[i], band[j], mix[j]);
        }
        for (int j = 0; j < count; ++j)
            sums[j] = sums[j] + tick(signal[j], low, high);
    }

    Stereo tick(Stereo source, float low, float high) {
        const Stereo raw{noise.bipolar(), noise.bipolar()};
        noiseLow = noiseLow + (raw - noiseLow) * low;
        noiseHigh = noiseHigh + (raw - noiseHigh) * high;
        const Stereo surface = contact.add(raw);
        source = source + (noiseHigh - noiseLow) * air.next();
        Stereo sum = source * direct.next();
        sum = body.add(source, sum);
        const float diffuse = pickup.next();
        const Stereo airReturn{surface.l - diffuse * surface.r, surface.r - diffuse * surface.l};
        return (sum + airReturn) * gain.next();
    }
};

struct Voice {
    std::array<Section, SectionCount> section{};
    Controls controls{};
    uint32_t id = 0;
    float frequency = 0, target = 0, velocity = 0;
    float age = 0, held = 0, attack = 0;
    float anchor = 0, arrival = 0, joinAge = 0, joinDepth = 0;
    float releaseGain = 1, releaseDecay = 0;
    float releaseTime = 0, releaseStep = 0;
    bool partial = false;
    int remaining = 0, fading = 0;
    bool active = false, released = false;
};

} // namespace

struct Ensemble::State {
    std::array<Voice, polyphony> voices{};
    std::array<Voice, 6> tails{};
    double period;
    float smoothing, low, high, damperLoad = 1;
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
        if (v.released && v.releaseDecay == 0.f) {
            v.releaseStep = -6.907755f * period / (.07f + 2.93f * square(unit(e.release)));
            v.releaseDecay = std::exp(v.releaseStep * (v.partial ? damperLoad : 1.f));
        }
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
                v.velocity += smoothing * (v.arrival - v.velocity);
                v.joinAge += dt;
                const float join = v.joinDepth * smoothstep(v.joinAge * 80.f) *
                                   (1.f - smoothstep(v.joinAge * 11.f));
                v.age += dt;
                if (!v.released) {
                    v.held = v.age;
                } else if (v.partial) {
                    // Carry a partially held layer through the piano's ring.
                    // Even a CC value just below the sustain switch must
                    // eventually let the breath or bow finish its phrase.
                    v.releaseTime += dt;
                    const float load = std::max(damperLoad, smoothstep(2.f * (v.releaseTime - 1.3f)));
                    v.held += dt * (1.f - load);
                    v.releaseDecay = std::exp(v.releaseStep * load);
                    if (load >= 1.f) v.partial = false;
                }
                for (int i = 0; i < SectionCount; ++i)
                    v.section[i].update(static_cast<Family>(i), v.controls, v.frequency, period,
                                        v.age, v.held, v.velocity, v.attack, join);
                v.remaining = controlFrames;
            }
            const int count = std::min(frames - pos, v.remaining);
            Stereo sums[controlFrames]{};
            for (int i = 0; i < SectionCount; ++i)
                if (v.section[i].active) v.section[i].add(sums, count, low, high, tables[i]);
            for (int j = 0; j < count; ++j) {
                const Stereo sum = sums[j];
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
    state_->damperLoad = 1.f;
    for (auto& v : state_->voices) v.active = false;
    for (auto& v : state_->tails) v.active = false;
}

bool Ensemble::playing() const noexcept {
    if (!state_) return false;
    for (const auto& v : state_->voices) if (v.active) return true;
    for (const auto& v : state_->tails) if (v.active) return true;
    return false;
}

void Ensemble::noteOn(uint32_t id, float frequencyHz, float velocity, uint64_t take, uint64_t seating) {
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
    v.velocity = v.anchor = v.arrival = unit(velocity);
    const auto gesture = take ? take : id;
    for (int i = 0; i < SectionCount; ++i)
        v.section[i].start(gesture, seating ? seating : gesture, static_cast<Family>(i),
                           state_->period, v.frequency);
}

void Ensemble::connect(uint32_t id, float velocity, float semitones) {
    if (!state_) return;
    for (auto& v : state_->voices) {
        if (!v.active || v.released || v.id != id) continue;
        // Carry most of the first attack through the phrase, even when a
        // lightly touched key changes pitch. Never compound on each join.
        v.arrival = .65f * v.anchor + .35f * unit(velocity);
        v.joinAge = 0;
        v.joinDepth = .22f + .78f * unit(std::abs(semitones) / 9.f);
    }
}

void Ensemble::noteOff(uint32_t id) {
    if (!state_) return;
    for (auto& v : state_->voices)
        if (v.active && !v.released && v.id == id) {
            v.released = true;
            v.partial = state_->damperLoad < 1.f;
        }
}

void Ensemble::setDamperLoad(float load) {
    if (state_) state_->damperLoad = unit(load);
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
