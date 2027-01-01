#include "strata/kinetic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

using strata::Kinetic;
using strata::KineticParams;
using strata::Performance;
using Samples = std::vector<float>;
int checks = 0, failures = 0;

void check(bool ok, const char* message) {
    ++checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

struct Audio {
    Samples l, r;
    explicit Audio(int size) : l(size), r(size) {}
    bool operator==(const Audio&) const = default;
};

Audio render(Kinetic& synth, int frames, Performance p = {}, KineticParams k = {}) {
    Audio a(frames);
    synth.renderAdd(a.l.data(), a.r.data(), frames, p, k);
    return a;
}

double rms(const Samples& samples, int start, int length) {
    double sum = 0.;
    for (int i = start; i < start + length; ++i) sum += samples[i] * samples[i];
    return std::sqrt(sum / length);
}

// The windows used for projection contain an integer number of cycles.
double magnitude(const Samples& samples, int start, int length, int bin) {
    const double omega = proto::kTwoPi * bin / length;
    double s = 0., c = 0.;
    for (int i = 0; i < length; ++i) {
        s += samples[start + i] * std::sin(omega * i);
        c += samples[start + i] * std::cos(omega * i);
    }
    return 2. * std::hypot(c, s) / length;
}

void tone() {
    Kinetic synth;
    synth.prepare(48000.);
    synth.noteOn(1, 220.f, .8f);
    const Audio a = render(synth, 48000);
    const double db = proto::linToDb(rms(a.l, 0, 48000));
    std::printf("Default A3 left RMS %.2f dBFS\n", db);
    check(db > -26. && db < -22., "nominal note gain");
    check(magnitude(a.l, 0, 48000, 220) > .05, "tuned A3");
    check(magnitude(a.l, 0, 48000, 110) > .012, "octave-down bass");
    Samples side(48000);
    for (int i = 0; i < 48000; ++i) side[i] = .5f * (a.l[i] - a.r[i]);
    check(rms(side, 0, 48000) > .002, "stereo overtones");
    check(magnitude(side, 0, 48000, 110) < .0001, "mono bass");

    synth.retune(1, 500.f);
    KineticParams k;
    k.sub = 0.f;
    k.unison = 0.f;
    Performance p;
    p.air = p.motion = 0.f;
    const Audio b = render(synth, 48000, p, k);
    check(magnitude(b.r, 24000, 24000, 250) > .05, "held retune");
    check(magnitude(b.r, 24000, 24000, 110) < .0001, "old pitch gone");
    check(magnitude(b.r, 24000, 24000, 125) < .0001, "sub removed");

    p.timbre = 0.f;
    const Audio dark = render(synth, 48000, p, k);
    p.timbre = 1.f;
    const Audio bright = render(synth, 48000, p, k);
    check(magnitude(bright.l, 24000, 24000, 250 * 8)
           > 3. * magnitude(dark.l, 24000, 24000, 250 * 8), "expressive filter");
    k.edge = 1.f;
    const Audio metal = render(synth, 48000, p, k);
    // Half-second window at 500 Hz. The 2f + 2.756f PM sideband lies
    // exactly on bin 1189 and is absent from the clean analogue spectrum.
    check(magnitude(metal.l, 24000, 24000, 1189) > .003
          && magnitude(bright.l, 24000, 24000, 1189) < .0001, "inharmonic PM sideband");

    synth.noteOff(1);
    const Audio tail = render(synth, 96000, p, k);
    check(rms(tail.l, 0, 2400) > .015 && rms(tail.l, 90000, 6000) < 1.e-7,
          "musical release to silence");
    synth.reset();
    Samples left(1024, .125f), right(1024, -.25f);
    synth.renderAdd(left.data(), right.data(), 1024, p, k);
    check(left == Samples(1024, .125f) && right == Samples(1024, -.25f), "additive idle");
}

void rhythm() {
    Kinetic synth;
    synth.prepare(48000.);
    Performance p;
    p.bpm = 120.f;
    KineticParams k;
    k.attack = 0.f;
    k.pulse = 1.f;
    for (const float division : {.375f, .5f, .625f, .75f}) {
        k.division = division;
        const int rate = static_cast<int>(division * 8.f) - 2;
        const int period = 24000 / rate;
        synth.reset();
        synth.sync(-.5 / rate);
        synth.noteOn(2, 220.f, .8f);
        const Audio a = render(synth, 96000, p, k);
        for (int i = period / 2; i + period / 5 < 96000; i += period) {
            check(rms(a.l, i, period / 5) > 6. * rms(a.l, i - period / 5, period / 5),
                  "host-synchronised pulse attack");
        }
    }
    k.pulse = 0.f;
    k.sweep = 1.f;
    k.length = .25f; // two beats, one second
    synth.reset();
    synth.noteOn(3, 440.f, .8f);
    const Audio up = render(synth, 72000, p, k);
    check(rms(up.l, 41000, 6000) > 12. * rms(up.l, 1000, 6000), "crescendo");
    check(magnitude(up.l, 48000, 24000, 220) > .04, "riser arrives on key");
    k.sweep = 0.f;
    synth.reset();
    synth.noteOn(3, 55.f, .8f);
    const Audio down = render(synth, 72000, p, k);
    check(rms(down.l, 0, 2400) > .035, "impact attack");
    check(rms(down.l, 60000, 12000) < 1.e-6, "held impact decays completely");
}

void tempoChange() {
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        Kinetic synth;
        synth.prepare(rate);
        Performance p;
        p.air = p.motion = 0.f;
        p.bpm = 120.f;
        KineticParams k;
        k.unison = k.sub = k.attack = 0.f;
        k.sweep = 1.f;
        k.length = .5f;
        synth.noteOn(5, 440.f, .83f);
        // One beat at 120 and three beats at 180. The four-beat rise
        // must land 1.5 seconds after key-down even as the tempo changes.
        render(synth, rate / 2, p, k);
        p.bpm = 180.f;
        const Audio a = render(synth, rate * 5 / 4, p, k);
        auto target = [&](int offset) { return magnitude(a.l, offset, rate / 10, 44); };
        const double after = target(rate);
        check(after > .06 && target(rate / 2) < .1 * after, "lift follows new tempo");
        check(target(9 * rate / 10) > .82 * after, "pitch settles into the destination beat");
    }
}

void lowReed() {
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        Kinetic synth;
        synth.prepare(rate);
        Performance p;
        p.motion = p.air = 0.f;
        p.timbre = .51f;
        p.dynamics = .66f;
        KineticParams k;
        k.sub = .5f;
        k.edge = .81f;
        k.resonance = .71f;
        k.unison = 0.f;
        synth.noteOn(1, 80.f, .73f);
        const Audio a = render(synth, rate, p, k);
        const int n = rate / 2;
        const double sub = magnitude(a.l, n, n, 20);
        const double root = magnitude(a.l, n, n, 40);
        // Reproduce the reed on smaller speakers, without attenuating the
        // sub or pushing the entire sound up. Use 400–720 Hz harmonics.
        double body = 0;
        for (int i = 5; i <= 9; ++i) {
            const double overtone = magnitude(a.l, n, n, 40 * i);
            body += overtone * overtone;
        }
        check(sub > .038 && sub < .042 && root > .083 && root < .092, "stable bass and sub");
        check(std::sqrt(body) > .43 * root && std::sqrt(body) < .56 * root, "low reed presence");
    }
}

void repeatedContact() {
    // With a low, dark voice the inharmonic modes stand clear of the
    // filter. Measure the second stroke of a held note, not its key-on.
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        Performance p;
        p.air = p.motion = 0.f;
        p.timbre = .25f;
        p.dynamics = .45f;
        p.bpm = 120.f;
        KineticParams k;
        k.unison = k.sub = k.attack = 0.f;
        k.edge = .87f;
        k.resonance = .5f;
        k.pulse = 1.f;
        Kinetic synth;
        synth.prepare(rate);
        synth.noteOn(3, 74.f, .86f);
        const Audio a = render(synth, rate / 2, p, k);
        const int n = rate / 50;
        const int edge = rate / 4;
        const double body = magnitude(a.l, edge, n, 38); // 1.9 kHz
        const double rim = magnitude(a.l, edge, n, 63);  // 3.15 kHz
        check(body > .0015 && rim > .0025, "gate re-excites both contact bands");
        check(body > 5. * magnitude(a.l, edge + rate / 10, n, 38),
              "contact decays while the key is held");
    }
}

Audio performance(Kinetic& synth, int block) {
    synth.reset();
    Performance p;
    p.bpm = 123.45f;
    KineticParams k;
    k.pulse = .88f;
    k.sweep = .62f;
    Audio a(36000);
    int frame = 0;
    auto advance = [&](int end) {
        while (frame < end) {
            const int n = std::min(block, end - frame);
            synth.sync(-.381 + frame * static_cast<double>(p.bpm) / (60. * 44100.));
            synth.renderAdd(a.l.data() + frame, a.r.data() + frame, n, p, k);
            frame += n;
        }
    };
    synth.noteOn(0, 110.f, .8f);
    advance(4133);
    synth.noteOn(27, 132.f, .76f);
    p.air = .77f;
    p.motion = .12f;
    advance(9931);
    k.edge = 1.f;
    k.resonance = .99f;
    k.division = .75f;
    synth.retune(0, 1760.f);
    advance(15201);
    synth.noteOff(27);
    for (int i = 1; i <= 23; ++i) {
        synth.noteOn(i, 110.f + 19.f * i, .57f);
        advance(frame + 341);
    }
    advance(36000);
    return a;
}

void repeatability() {
    Kinetic synth;
    synth.prepare(44100.);
    const Audio a = performance(synth, 1);
    check(rms(a.l, 0, 36000) > .01, "audible test passage");
    for (int block : {64, 113, 256, 4096}) {
        check(a == performance(synth, block), "deterministic render across buffer sizes");
    }
}

// Project all legal harmonics out of a bin-coherent, stationary tone. The
// residual catches oscillator images, folded PM sidebands and table leakage.
// Unison, sub, inharmonic blend, noise and drift are deliberately excluded.
void spectral() {
    constexpr int window = 4096;
    Performance p;
    p.air = p.motion = 0.f;
    p.timbre = p.dynamics = 1.f;
    KineticParams k;
    k.sub = k.unison = 0.f;
    Kinetic synth;
    double worst = -200.;
    for (int rate : {44100, 48000, 96000}) {
        synth.prepare(rate);
        for (float edge : {0.f, .6f}) {
            k.edge = edge;
            for (int bin : {41, 97, 179, 271, 379, 631}) {
                synth.reset();
                synth.noteOn(4, static_cast<float>(bin * rate) / window, 1.f);
                const Audio a = render(synth, 5 * window, p, k);
                double energy = 0.;
                for (int i = 4 * window; i < 5 * window; ++i) {
                    energy += static_cast<double>(a.l[i]) * a.l[i];
                }
                energy *= 2. / window;
                double residual = energy;
                for (int i = bin; i < window / 2; i += bin) {
                    const double amp = magnitude(a.l, 4 * window, window, i);
                    residual -= amp * amp;
                }
                const double ratio = std::sqrt(std::max(0., residual) / energy);
                worst = std::max(worst, proto::linToDb(ratio));
                check(energy > .001 && ratio < .001, "nonharmonic residual below -60 dB");
            }
        }
    }
    std::printf("Worst stationary nonharmonic residual %.2f dB relative to signal\n", worst);
}

void extremes() {
    Kinetic synth;
    proto::SplitMix64 rng;
    constexpr float invalid = std::numeric_limits<float>::quiet_NaN();
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        synth.prepare(rate);
        synth.sync(invalid);
        synth.noteOn(1, invalid, .2f);
        synth.noteOn(2, 440.f, invalid);
        const Audio silent = render(synth, 512);
        check(rms(silent.r, 0, 512) == 0., "invalid note ignored");
        Performance p;
        KineticParams k;
        bool finite = true;
        double peak = 0.;
        for (int i = 0; i < 400; ++i) {
            synth.noteOn(i % 29, 14.f * std::exp2(11.f * rng.unipolar()), rng.unipolar());
            synth.retune((i + 21) % 29, i % 2 ? 1.e6f : 1.f);
            if (i % 4 == 0) synth.noteOff((i + 24) % 29);
            p.dynamics = p.air = p.timbre = p.motion = p.weight = 1.f;
            p.bpm = (i % 2) ? 300.f : 30.f;
            k.edge = i % 3 ? 1.f : invalid;
            k.pulse = rng.unipolar();
            k.length = 0.f;
            k.unison = k.resonance = k.sub = 1.f;
            k.attack = 0.f;
            k.sweep = rng.unipolar();
            const Audio a = render(synth, 113, p, k);
            for (const Samples* channel : {&a.l, &a.r}) {
                for (float sample : *channel) {
                    finite &= std::isfinite(sample);
                    peak = std::max(peak, std::abs(static_cast<double>(sample)));
                }
            }
        }
        check(finite && peak > .01 && peak < 5., "bounded output under automation and steals");
    }
}

} // namespace

int main() {
    tone();
    rhythm();
    repeatedContact();
    lowReed();
    tempoChange();
    repeatability();
    spectral();
    extremes();
    std::printf("Kinetic tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
