#include "strata/ensemble.h"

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

int checks = 0, failures = 0;

void check(bool ok, const char* name) {
    ++checks;
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL %s\n", name);
    }
}

struct Audio {
    std::vector<float> l, r;
    explicit Audio(int length) : l(length), r(length) {}
    bool operator==(const Audio&) const = default;

    double rms(int from, int count) const {
        double energy = 0;
        for (int i = from; i < from + count; ++i)
            energy += double(l[i]) * l[i] + double(r[i]) * r[i];
        return std::sqrt(energy / (2 * count));
    }

    // A gain-independent spectral tilt proxy.
    double brightness(int from) const {
        double energy = 0, difference = 0;
        for (int i = from; i < int(l.size()); ++i) {
            energy += l[i] * l[i];
            const double step = l[i] - l[i - 1];
            difference += step * step;
        }
        return std::sqrt(difference / energy);
    }

    // Single-sided spectral projection, using integer-cycle windows.
    double amplitude(double hz, int from = 24000, int count = 24000) const {
        double c = 0, s = 0;
        for (int i = 0; i < count; ++i) {
            const double angle = proto::kTwoPi * i * hz / 48000;
            c += l[i + from] * std::cos(angle);
            s += l[i + from] * std::sin(angle);
        }
        return 2 * std::hypot(c, s) / count;
    }
};

Audio render(Ensemble& synth, const Performance& p, const EnsembleParams& e, int frames = 48000) {
    Audio a(frames);
    synth.renderAdd(a.l.data(), a.r.data(), frames, p, e);
    return a;
}

EnsembleParams only(int family) {
    EnsembleParams e;
    e.strings = family == 0;
    e.brass = family == 1;
    e.choir = family == 2;
    return e;
}

// Same registration, dynamics and velocity for every section. Measure a
// full interval after the attack to include beating and pitch movement.
void registration() {
    Ensemble synth;
    synth.prepare(48000);
    constexpr const char* names[] = {"Strings", "Brass", "Choir"};
    for (int family = 0; family < 3; ++family) {
        const auto e = only(family);
        constexpr int notes = 21;
        double sum = 0, squares = 0, mid = 0, side = 0;
        bool withinRange = true;
        for (int j = 0; j < notes; ++j) {
            synth.reset();
            synth.noteOn(j + 1, proto::midiToHz(24 + j * 3), .8f);
            auto a = render(synth, {}, e, 62400);
            const double db = proto::linToDb(a.rms(12000, 50400));
            withinRange &= db > -29. && db < -19.;
            sum += db;
            squares += db * db;
            for (int i = 12000; i < 62400; ++i) {
                const double m = a.l[i] + a.r[i], s = a.l[i] - a.r[i];
                mid += m * m;
                side += s * s;
            }
        }
        const double mean = sum / notes;
        const double sigma = std::sqrt(squares / notes - mean * mean);
        std::printf("%s C1-C6 mean %.2f dBFS, sigma %.2f dB, side/mid %.2f dB\n",
                    names[family], mean, sigma, proto::linToDb(std::sqrt(side / mid)));
        check(std::abs(mean + 24) < 1.5 && sigma < 1.65 && withinRange, "registration and level");
        check(side > .04 * mid && side < .5 * mid, "stereo energy with stable centre");
    }
}

void performance() {
    Ensemble synth;
    synth.prepare(48000);
    Performance p;
    p.motion = p.air = 0;
    for (int family = 0; family < 3; ++family) {
        synth.reset();
        auto e = only(family);
        e.spread = e.vibrato = 0;
        p.dynamics = p.timbre = .5f;
        synth.noteOn(7, 220.f, .8f);
        const auto base = render(synth, p, e);
        check(base.amplitude(220) > .01 && base.amplitude(218) < .0002, "tuned principal");
        check(base.l == base.r, "principal alone centred");
        synth.retune(7, 130.f);
        const auto bent = render(synth, p, e);
        check(bent.amplitude(130) > .01 && bent.amplitude(220) < .0002, "held pitch retunes");
        p.dynamics = .05f;
        const auto soft = render(synth, p, e);
        p.dynamics = 1;
        const auto forte = render(synth, p, e);
        check(forte.rms(24000, 24000) > 3.5 * soft.rms(24000, 24000), "dynamic range");
        check(forte.brightness(24000) > 1.04 * soft.brightness(24000), "dynamic articulation");

        p.dynamics = .5f;
        p.timbre = 0;
        const auto dark = render(synth, p, e);
        p.timbre = 1;
        const auto bright = render(synth, p, e);
        check(bright.brightness(24000) > 1.05 * dark.brightness(24000), "timbre brightens");
        if (family == 2) {
            e.vowel = 0;
            const auto closed = render(synth, p, e);
            e.vowel = 1;
            const auto open = render(synth, p, e);
            check(closed.amplitude(260) > 2 * open.amplitude(260), "closed hum formant");
            check(open.amplitude(780) > 2 * closed.amplitude(780), "open ah formant");
            check(std::abs(proto::linToDb(closed.rms(24000, 24000) / open.rms(24000, 24000))) < 3.,
                  "vowel compensation");
        }
        e.release = .4f;
        synth.noteOff(7);
        const auto tail = render(synth, p, e);
        check(tail.rms(0, 2400) > .01 && tail.rms(46000, 2000) == 0, "natural release to idle");

        // 9 kHz at 48 kHz admits only the fundamental and second partial.
        synth.reset();
        p.dynamics = p.timbre = 1;
        synth.noteOn(9, 9000, .8f);
        const auto top = render(synth, p, e);
        const double h1 = top.amplitude(9000), h2 = top.amplitude(18000);
        const double rms = top.rms(24000, 24000);
        const double residual = 1 - .5 * (h1 * h1 + h2 * h2) / (rms * rms);
        check(rms > .001 && std::abs(residual) < 1.e-8, "top-register spectral purity");
        synth.retune(9, 48000.f);
        const auto ultrasonic = render(synth, p, e);
        check(ultrasonic.rms(24000, 24000) < 1.e-8, "bends above Nyquist fall silent");
    }
}

void articulation() {
    Ensemble synth;
    synth.prepare(48000);
    Performance p;
    EnsembleParams e;
    p.air = p.motion = 0;
    e.spread = e.vibrato = 0;
    e.attack = 1;
    synth.noteOn(1, 200.f, .9f);
    const auto slow = render(synth, p, e, 2400);
    synth.reset();
    e.attack = 0;
    synth.noteOn(1, 200.f, .9f);
    const auto fast = render(synth, p, e);
    check(fast.rms(0, 2400) > 5 * slow.rms(0, 2400), "accent and swell attack contrast");

    p.motion = 1;
    const auto trem = render(synth, p, e);
    double lo = 1, hi = 0;
    for (int pos = 12000; pos < 48000; pos += 1200) {
        const double rms = trem.rms(pos, 1200);
        lo = std::min(lo, rms);
        hi = std::max(hi, rms);
    }
    check(hi > 2 * lo, "motion reaches tremolo");

    p.motion = 0;
    e.vibrato = 1;
    const auto vibrato = render(synth, p, e);
    // A moving pitch redistributes energy around the carrier.
    const double around = vibrato.amplitude(194) + vibrato.amplitude(196)
                        + vibrato.amplitude(204) + vibrato.amplitude(206);
    check(around > .1 * fast.amplitude(200), "vibrato sidebands");
    p.air = 1;
    const auto air = render(synth, p, e);
    check(air.l != air.r, "independent friction noise");
}

// Stress bends, layer changes, overlapping notes and steal tails, including
// event positions that cut straight through the control-rate ramps.
Audio gesture(Ensemble& synth, int block) {
    synth.reset();
    Audio a(24000);
    EnsembleParams e;
    Performance p;
    int pos = 0;
    auto advance = [&](int end) {
        while (pos < end) {
            const int n = std::min(block, end - pos);
            synth.renderAdd(&a.l[pos], &a.r[pos], n, p, e);
            pos += n;
        }
    };
    proto::resetTrackedAllocations();
    proto::setAllocationTracking(true);
    for (int j = 0; j < Ensemble::polyphony; ++j)
        synth.noteOn(1 + j, float(proto::midiToHz(34 + 3 * j)), .42f);
    advance(1283);
    e.choir = .8f;
    e.strings = 0;
    e.vibrato = 1;
    e.vowel = 1;
    synth.noteOff(4);
    advance(3891);
    e.brass = .48f;
    p.motion = 1;
    synth.noteOn(100, 302.f, .7f);
    synth.retune(6, 15000.f);
    advance(9130);
    e.vowel = 0;
    e.release = 0;
    e.strings = .3f;
    synth.retune(6, 46.f);
    synth.noteOn(101, 196.f, .8f);
    advance(13941);
    for (int j = 0; j < Ensemble::polyphony; ++j) synth.noteOff(1 + j);
    synth.noteOff(100);
    synth.noteOff(101);
    advance(24000);
    synth.reset();
    proto::setAllocationTracking(false);
    check(proto::trackedAllocations() == 0, "no allocations during gesture");
    return a;
}

// With the air layer off, check that a hard tongue still excites
// upper partials and then resolves to a steadier, rounder tone.
void brassAttack() {
    Ensemble synth;
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        synth.prepare(rate);
        auto e = only(1);
        e.spread = e.vibrato = 0;
        e.attack = .045f;
        Performance p;
        p.air = p.motion = 0;
        p.dynamics = .52f;
        p.timbre = .45f;
        synth.noteOn(1, 200, .93f, 716);
        const auto note = render(synth, p, e, rate / 3);
        auto upper = [&](int from) {
            const int length = rate / 50;
            double energy = 0;
            for (int t = from; t < from + length; ++t) {
                const double d = note.l[t] - note.l[t - 1];
                energy += d * d;
            }
            return std::sqrt(energy / length) / note.rms(from, length);
        };
        const auto accent = upper(rate / 100);
        const auto ring = upper(rate / 5);
        check(accent > 2 * ring && accent < 3 * ring, "tongued brass rounds into the held note");
    }
}

// Join two held pitches without restarting the attack. A large
// interval should briefly interrupt pressure, then settle in tune.
void slurs() {
    Ensemble synth;
    synth.prepare(48000);
    Performance p;
    p.air = p.motion = 0;
    for (int family = 0; family < 3; ++family) {
        auto e = only(family);
        e.vibrato = e.spread = 0;
        e.attack = .44f;
        auto line = [&](int block, bool connect) {
            synth.reset();
            synth.noteOn(1, 220, .8f, 716);
            render(synth, p, e, 21000);
            if (connect) synth.connect(1, .8f, 12);
            synth.retune(1, 440);
            Audio out(48000);
            for (int j = 0; j < 48000; j += block)
                synth.renderAdd(out.l.data() + j, out.r.data() + j, std::min(block, 48000 - j), p, e);
            return out;
        };
        const auto joined = line(512, true);
        const auto bend = line(512, false);
        const double dip = joined.rms(900, 1000) / bend.rms(900, 1000);
        check(dip > .25 && dip < .94, "connected interval eases pressure without a fresh attack");
        check(joined.amplitude(440) > .005 && joined.amplitude(220) < .0005,
              "slurred principal settles at the new pitch");
        e.spread = .83f;
        e.vibrato = .6f;
        check(line(511, true) == line(53, true), "players settle independently of host block size");
    }
}

void stress() {
    Ensemble synth;
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        synth.prepare(rate);
        const auto ref = gesture(synth, 512);
        const auto split = gesture(synth, 67);
        check(ref.rms(0, 12000) > .002 && ref.rms(0, 24000) < .5, "finite audible gesture");
        check(ref == split, "buffer splits and deterministic reset");
        if (rate == 48000) {
            check(ref == gesture(synth, 1), "one-sample calls");
            check(ref.rms(22000, 2000) == 0, "no stuck notes after stealing");
        }
    }
    synth.reset();
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    synth.noteOn(1, nan, .5f);
    synth.noteOn(2, 220.f, nan);
    std::array<float, 8> l, r;
    l.fill(.25f);
    r.fill(-.35f);
    synth.renderAdd(l.data(), r.data(), 8, {}, {});
    check(l.back() == .25f && r.back() == -.35f, "invalid notes ignored, existing bus preserved");
}
} // namespace

int main() {
    registration();
    performance();
    articulation();
    brassAttack();
    slurs();
    stress();
    std::printf("Ensemble: %d passed, %d failed\n", checks - failures, failures);
    return failures != 0;
}
