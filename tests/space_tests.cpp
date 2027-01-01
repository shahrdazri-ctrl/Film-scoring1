#include "strata/space.h"

#include "core/alloc_tracker.h"
#include "core/dsp_util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

using namespace strata;
constexpr int rate = 48000;
int passed = 0, failed = 0;

void check(bool ok, const char* message) {
    if (ok) ++passed;
    else {
        std::fprintf(stderr, "FAIL %s\n", message);
        ++failed;
    }
}

struct Audio {
    std::vector<float> l, r;
    explicit Audio(int n) : l(n), r(n) {}
    int frames() const { return static_cast<int>(l.size()); }
    bool operator==(const Audio&) const = default;
    double peak() const {
        double value = 0;
        for (auto* ch : {&l, &r}) for (double x : *ch) {
            if (!std::isfinite(x)) return std::numeric_limits<double>::infinity();
            value = std::max(value, std::abs(x));
        }
        return value;
    }
    double energy(int start, int end) const {
        double e = 0;
        for (int i = start; i < end; ++i) e += l[i]*l[i] + r[i]*r[i];
        return e;
    }
};

Audio impulse(Space& rack, int n, const SpaceParams& fx, const Performance& perf = {}) {
    rack.reset();
    Audio audio(n);
    audio.l[0] = audio.r[0] = .5f;
    rack.process(audio.l.data(), audio.r.data(), n, perf, fx);
    return audio;
}

Audio tone(Space& rack, double hz, const SpaceParams& fx, const Performance& perf = {},
           float level = .1f, float right = 1.f, double phase = 0.) {
    rack.reset();
    Audio audio(rate);
    for (int i = 0; i < rate; ++i) {
        audio.l[i] = level * std::sin(proto::kTwoPi * hz * i / rate + phase);
        audio.r[i] = right * audio.l[i];
    }
    rack.process(audio.l.data(), audio.r.data(), rate, perf, fx);
    return audio;
}

// Coherent second-half measurement. Frequencies used below are even Hz.
double amplitude(const Audio& a, int hz, float side = 1.f) {
    double real = 0, imag = 0;
    for (int i = rate/2; i < rate; ++i) {
        const double x = a.l[i] + side * a.r[i];
        const double angle = proto::kTwoPi * hz * i / rate;
        real += x * std::cos(angle);
        imag += x * std::sin(angle);
    }
    return 2. * std::hypot(real, imag) / rate;
}

void colorAndImage(Space& rack) {
    SpaceParams p;
    p.mix = 0;
    const auto dry = tone(rack, 1000, p);
    check(std::abs(amplitude(dry, 1000) - .1) < .0001, "neutral mid gain");
    p.cutoff = .5f;
    check(amplitude(tone(rack, 8000, p), 8000) < .002, "low-pass removes treble");
    p.resonance = 1;
    check(amplitude(tone(rack, 894, p, {}, .01f), 894) > .07, "resonance tracks cutoff");
    p.cutoff = 1;
    p.drive = .92f;
    const auto driven = tone(rack, 1000, p, {}, .2f);
    check(amplitude(driven, 3000) > .02, "drive creates third harmonic");
    const auto high = tone(rack, 11234, p, {}, .2f);
    const double alias = proto::linToDb(amplitude(high, 14298) / amplitude(high, 11234));
    check(amplitude(high, 11234) > .1 && alias < -60, "drive rejects folded third harmonic");
    p.drive = 0;
    const auto bass = tone(rack, 40, p, {}, .1f, 0);
    const auto top = tone(rack, 1000, p, {}, .1f, 0);
    const double sub = amplitude(bass, 40, -1) / amplitude(bass, 40);
    check(sub < .015, "low bass is centred");
    check(std::abs(amplitude(top, 1000, -1) / amplitude(top, 1000) - 1.) < .002,
          "stereo above crossover is preserved");
    Performance perf;
    perf.width = 0;
    const auto mono = tone(rack, 1000, p, perf, .1f, 0);
    check(mono.l == mono.r, "width zero is exact mono");
    perf.weight = 1;
    check(amplitude(tone(rack, 60, p, perf), 60) > .14, "weight shelf");
    perf.air = 1;
    check(amplitude(tone(rack, 12000, p, perf), 12000) > .125, "air shelf");
    std::printf("Drive folded third %.1f dBc, 40 Hz side/mid %.1f dB\n",
                alias, proto::linToDb(sub));
}

void timingAndEcho(Space& rack) {
    SpaceParams fx;
    fx.mix = 0;
    const int delay = rack.latencySamples();
    check(delay == 96, "latency at 48 kHz");
    const auto dry = impulse(rack, 4 * rate + delay + 256, fx);
    const auto first = std::find_if(dry.l.begin(), dry.l.end(), [](float v) { return v != 0; });
    check(first - dry.l.begin() == delay, "impulse lands at declared latency");

    Performance p;
    p.bpm = 120;
    fx.echo = fx.feedback = 1;
    constexpr int beats24[] = {3, 4, 6, 8, 12, 18, 24, 36, 48};
    for (int i = 0; i < 9; ++i) {
        fx.division = i * .125f;
        const int period = 1000 * beats24[i];
        const auto a = impulse(rack, 2 * period + delay + 64, fx, p);
        const int one = period + delay, two = 2 * period + delay;
        check(std::equal(a.l.begin(), a.l.begin() + one, dry.l.begin()) &&
              std::abs(a.l[one]) > .05f, "echo on the tempo grid");
        check(std::abs(a.l[one]) > 1.7f * std::abs(a.r[one]) &&
              std::abs(a.r[two]) > 1.7f * std::abs(a.l[two]), "alternating stereo repeats");
    }
    p.bpm = 30;
    const auto slow = impulse(rack, dry.frames(), fx, p);
    check(std::abs(slow.l[delay + 4 * rate]) > .05, "longest delay fits ring");
    p.space = 0;
    fx.mix = 1;
    check(impulse(rack, dry.frames(), fx, p) == dry, "space zero removes both returns");
}

void earlyStage(Space& rack) {
    SpaceParams p;
    p.mix = 1.f;
    p.late = p.predelay = 0.f;
    for (float size : {0.f, .6f, 1.f}) {
        p.size = size;
        auto direct = [&](int channel) {
            rack.reset();
            Audio a(rate / 5);
            (channel ? a.r : a.l)[0] = .5f;
            rack.process(a.l.data(), a.r.data(), a.frames(), {}, p);
            return a;
        };
        const auto left = direct(0);
        const auto right = direct(1);
        double ll = 0., lr = 0., rl = 0., rr = 0.;
        for (int i = 0; i < left.frames(); ++i) {
            ll += left.l[i] * left.l[i];
            lr += left.r[i] * left.r[i];
            rl += right.l[i] * right.l[i];
            rr += right.r[i] * right.r[i];
        }
        check(ll > 1.7 * lr && rr > 1.7 * rl && lr > .03 * ll && rl > .03 * rr,
              "floor and walls preserve source direction with audible crossfeed");
        check((ll + lr) / (rr + rl) > .83 && (ll + lr) / (rr + rl) < 1.2,
              "comparable early energy for sources on either side of the stage");
        // Allow the phase-matched stereo filters 100 ms to settle after
        // the last image (under 35 ms at unit room scale).
        const int tail = static_cast<int>(rate * (.100f + .035f * (.32f + size)));
        check(left.energy(tail, left.frames()) < 1.e-11, "only the late send can sustain room energy");
        check(direct(0) == left, "early return resets across sources and sizes");
    }
}

void ambience(Space& rack) {
    SpaceParams p;
    p.mix = 1;
    const auto ir = impulse(rack, 3 * rate, p);
    const int onset = static_cast<int>(std::find_if(ir.l.begin(), ir.l.end(),
        [](float v) { return std::abs(v) > 1.e-6f; }) - ir.l.begin());
    check(onset > rate / 40 && onset < rate / 28, "predelay precedes first reflection");
    double ll = 0, rr = 0, lr = 0;
    int dense = 0;
    for (int i = rate / 10; i < rate / 2; ++i) {
        ll += ir.l[i] * ir.l[i];
        rr += ir.r[i] * ir.r[i];
        lr += ir.l[i] * ir.r[i];
        dense += std::abs(ir.l[i]) > 1.e-6;
    }
    const double correlation = lr / std::sqrt(ll * rr);
    check(std::abs(correlation) < .3 && ll / rr > .7 && ll / rr < 1.4,
          "balanced decorrelated diffuse field");
    check(dense > .39 * rate, "tail is dense by 100 ms");
    const double energy = ir.energy(0, ir.frames());
    check(energy > .03 && energy < .5 && ir.energy(2 * rate, 3 * rate) < 1.e-4 * energy,
          "default room audible, stable and decaying");
    const auto early = ir.energy(rate / 2, rate);
    p.decay = 0;
    const auto small = impulse(rack, rate, p);
    p.decay = 1;
    const auto longTail = impulse(rack, rate, p);
    check(small.energy(rate / 2, rate) < early * .005 &&
          longTail.energy(rate / 2, rate) > early * 3, "decay affects sustained energy");
    p.damping = 0;
    const auto bright = impulse(rack, rate, p);
    p.damping = 1;
    const auto dark = impulse(rack, rate, p);
    auto brilliance = [](const Audio& a) {
        double sum = 0;
        for (int i = rate / 8; i < rate; ++i) {
            const double diff = a.l[i] - a.l[i-1];
            sum += diff * diff;
        }
        return sum / a.energy(rate / 8, rate);
    };
    check(brilliance(bright) > 2 * brilliance(dark), "damping controls high-frequency decay");
    p.size = 0;
    p.damping = 0;
    const auto stress = impulse(rack, 6 * rate, p);
    check(stress.peak() < .3 && stress.energy(5 * rate, 6 * rate) < .01 * stress.energy(0, rate),
          "longest bright decay in smallest geometry is stable");
    std::printf("Wet impulse energy %.4f, late correlation %.3f\n", energy, correlation);
}

// Independent 16x sinc reconstruction over 97 samples, using a different
// window and lengths than the limiter. This is a regression probe, not a
// certification of a broadcast true-peak meter.
double reconstructedPeak(const std::vector<float>& x) {
    constexpr int half = 48;
    double peak = 0;
    for (int phase = 1; phase < 16; ++phase) {
        std::array<double, 2*half+1> kernel;
        double sum = 0;
        for (int j = -half; j <= half; ++j) {
            const double omega = proto::kPi * (j + phase / 16.);
            const double z = proto::kPi * j / half;
            sum += kernel[j + half] = std::sin(omega) / omega *
                (.42 + .5 * std::cos(z) + .08 * std::cos(2*z));
        }
        for (int i = half; i + half < static_cast<int>(x.size()); ++i) {
            double y = 0;
            for (int j = -half; j <= half; ++j) y += kernel[j + half] * x[i-j];
            peak = std::max(peak, std::abs(y / sum));
        }
    }
    return peak;
}

void protection(Space& rack) {
    SpaceParams p;
    p.mix = 0;
    auto x = tone(rack, 12000, p, {}, 3.f, 1.f, proto::kPi / 4);
    const double sine = reconstructedPeak(x.l);
    check(x.peak() < .7 && sine < .8913 && sine > .72, "intersample overload limited");
    proto::SplitMix64 noise;
    for (int i = 0; i < rate; ++i) {
        x.l[i] = 2 * noise.bipolar();
        x.r[i] = -1.7f * noise.bipolar();
    }
    rack.reset();
    rack.process(x.l.data(), x.r.data(), rate, {}, p);
    const double wide = std::max(reconstructedPeak(x.l), reconstructedPeak(x.r));
    check(x.peak() < .823 && wide < .8913 && wide > .6, "wideband overload limited");
    std::printf("Reconstructed peak %.2f dBFS sine, %.2f dBFS noise\n",
                proto::linToDb(sine), proto::linToDb(wide));
}

Audio automated(Space& rack, int block) {
    Audio x(rate);
    proto::SplitMix64 sequence;
    for (int i = 0; i < rate; ++i) {
        x.l[i] = sequence.bipolar() * .25f;
        x.r[i] = sequence.bipolar() * .15f;
    }
    SpaceParams fx;
    Performance p;
    proto::resetTrackedAllocations();
    proto::setAllocationTracking(true);
    rack.reset();
    int index = 0;
    for (int event = 0; index < rate; ++event) {
        const int end = std::min(rate, index + 997);
        const float t = (event % 7) / 6.f;
        fx.size = fx.echo = t;
        fx.predelay = fx.cutoff = 1.f - t;
        fx.drive = fx.mix = (event % 4) / 3.f;
        fx.resonance = fx.feedback = 1;
        p.bpm = 64 + 160*t;
        p.width = 1.f - .8f*t;
        while (index < end) {
            const int n = std::min(block, end - index);
            rack.process(x.l.data()+index, x.r.data()+index, n, p, fx, 2.f*t);
            index += n;
        }
    }
    proto::setAllocationTracking(false);
    check(proto::trackedAllocations() == 0, "no new calls in render or reset");
    return x;
}

void movingRoom(Space& rack) {
    // An impulsive excitation followed by a size change in the tail must
    // remain audible through the entire read-head crossfade.
    rack.reset();
    SpaceParams p;
    p.mix = 1;
    p.decay = .95f;
    p.size = .75f;
    Audio signal(rate);
    signal.l[0] = signal.r[0] = .5f;
    const int split = rate/3;
    rack.process(signal.l.data(), signal.r.data(), split, {}, p);
    p.size = .05f;
    p.predelay = 1.f;
    rack.process(signal.l.data() + split, signal.r.data() + split, rate - split, {}, p);
    const double before = signal.energy(split - 4800, split);
    const double during = signal.energy(split, split + 3200);
    const double after = signal.energy(split + 3200, split + 8000);
    check(before > 1.e-5 && during > .05 * before && after > .005 * before,
          "editing size leaves a continuous diffuse field");

    // Exercise queued read-head moves faster than their crossfade time.
    rack.reset();
    Performance perf;
    for (int i = 0; i < rate; ++i) {
        signal.l[i] = signal.r[i] = .05f * std::sin(proto::kTwoPi * i * 330 / rate);
    }
    p.echo = .9f;
    p.mix = .55f;
    for (int i = 0; i < rate; i += 563) {
        p.division = (i % 17) / 16.f;
        p.size = (i % 13) / 12.f;
        p.predelay = (i % 7) / 6.f;
        perf.bpm = 100 + (i % 117);
        rack.process(signal.l.data() + i, signal.r.data() + i,
                     std::min(563, rate - i), perf, p);
    }
    float slope = 0;
    for (int i = 1; i < rate; ++i) {
        slope = std::max({slope, std::abs(signal.l[i] - signal.l[i-1]),
                         std::abs(signal.r[i] - signal.r[i-1])});
    }
    check(signal.peak() > .01 && slope < .015f, "tempo and geometry edits avoid jumps");
    std::printf("Automated delay and room max adjacent change %.6f\n", slope);
}

void automation() {
    Space rack;
    for (int sr : {32000, 44100, 48000, 96000, 192000}) {
        rack.prepare(sr);
        check(rack.latencySamples() == std::lround(.002 * sr), "constant latency in seconds");
        const auto reference = automated(rack, rate);
        check(reference.peak() > .01 && reference.peak() < .823, "automated chain bounded and audible");
        check(automated(rack, 37) == reference, "automation invariant across split blocks");
        if (sr == rate) check(automated(rack, 1) == reference, "one-sample block invariance");
        rack.reset();
        Audio zero(10000);
        SpaceParams invalid;
        invalid.cutoff = invalid.feedback = invalid.drive = invalid.size = NAN;
        Performance p;
        p.bpm = INFINITY;
        zero.l[0] = NAN;
        zero.r[1] = -INFINITY;
        rack.process(zero.l.data(), zero.r.data(), zero.frames(), p, invalid, INFINITY);
        check(zero.peak() == 0, "reset discards all tails and nonfinite input");
    }
}

} // namespace

int main() {
    Space rack;
    rack.prepare(rate);
    timingAndEcho(rack);
    colorAndImage(rack);
    earlyStage(rack);
    ambience(rack);
    protection(rack);
    movingRoom(rack);
    automation();
    std::printf("Space: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
