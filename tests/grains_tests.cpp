#include "strata/grains.h"

#include "core/alloc_tracker.h"
#include "core/dsp_util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace strata;
int passed = 0, failed = 0;
void check(bool condition, const char* label) {
    if (condition)
        ++passed;
    else {
        ++failed;
        std::fprintf(stderr, "FAIL %s\n", label);
    }
}

struct Buffer {
    std::vector<float> l, r;
    explicit Buffer(int frames) : l(frames), r(frames) {}
    bool operator==(const Buffer&) const = default;
    int size() const { return static_cast<int>(l.size()); }
    void sine(int rate, int start, int end, double hz) {
        for (int i = start; i < end; ++i) {
            l[i] = .35 * std::sin(proto::kTwoPi * hz * i / rate);
            r[i] = -.71 * l[i];
        }
    }
    double rms(int start, int end) const {
        double power = 0;
        for (int i = start; i < end; ++i)
            power += l[i] * l[i] + r[i] * r[i];
        return std::sqrt(power / (2 * (end - start)));
    }
    double amplitude(double freq, int rate) const {
        double sine = 0, cosine = 0;
        int start = size() - rate / 6;
        for (int i = start; i < size(); ++i) {
            double angle = proto::kTwoPi * i * freq / rate;
            sine += l[i] * std::sin(angle);
            cosine += l[i] * std::cos(angle);
        }
        return 2 * std::hypot(sine, cosine) / (size() - start);
    }
    void run(Grains& g, const GrainParams& p, int first, int end, int block) {
        for (int i = first; i < end; i += block)
            g.process(l.data() + i, r.data() + i, std::min(end - i, block), p);
    }
};

void transposition() {
    constexpr int rate = 48000;
    Grains g;
    g.prepare(rate);
    GrainParams p{1, .75f, .03f, .15f, 0, 0, 0, false};
    for (int i = 0; i < 6; ++i) {
        constexpr int steps[] = {-12, -7, 0, 5, 7, 12};
        const double target = 440. * std::exp2(steps[i] / 12.);
        for (int reverse = 0; reverse <= 1; ++reverse) {
            g.reset();
            Buffer a(2 * rate);
            a.sine(rate, 0, a.size(), 440);
            p.interval = i;
            p.reverse = reverse;
            a.run(g, p, 0, a.size(), 128);
            const double energy = a.amplitude(target, rate);
            check(energy > .017 && energy > 8 * a.amplitude(target + 47., rate),
                  "pitch follows selected interval in either direction");
            check(a.rms(0, 190) == 0, "no future reads");
        }
    }
    Buffer high(2 * rate);
    high.sine(rate, 0, high.size(), 17440);
    g.reset();
    high.run(g, p, 0, high.size(), 127);
    double rejection = 20. * std::log10(high.rms(rate, 2 * rate) / .21);
    std::printf("Octave-up 17.44 kHz stop band %.1f dB\n", rejection);
    check(rejection < -60, "anti-aliasing during upward transposition");
}

void freeze() {
    constexpr int rate = 44100;
    Grains g;
    g.prepare(rate);
    GrainParams p{1.f, .4f, .1f, .3f, 2, .5f, .3f, false};
    Buffer a(7 * rate), b(7 * rate);
    a.sine(rate, 0, rate, 261.63);
    b.sine(rate, 0, rate, 261.63);
    b.sine(rate, rate, 4 * rate, 551.);
    for (Buffer* buffer : {&a, &b}) {
        g.reset();
        p.freeze = false;
        buffer->run(g, p, 0, rate, 257);
        p.freeze = true;
        buffer->run(g, p, rate, 4 * rate, 113);
        p.freeze = false;
        buffer->run(g, p, 4 * rate, 7 * rate, 512);
    }
    check(a == b, "hold ignores incoming sound and overwrites history only after resume");
    check(a.rms(3 * rate, 4 * rate) > .025, "held signal persists");
    check(a.rms(6 * rate, 7 * rate) == 0, "live mode releases capture");
    g.reset();
    p.freeze = true;
    Buffer armed(5 * rate);
    armed.sine(rate, rate, rate * 2, 220.);
    armed.run(g, p, 0, armed.size(), 257);
    check(armed.rms(4 * rate, 5 * rate) > .025, "hold on a new session arms on the first note");
    // A patch saved with Hold active must still work before four seconds
    // of history exist, even at the most demanding pitch and scan settings.
    for (int reverse : {0, 1}) {
        g.reset();
        Buffer shortHold(4 * rate);
        shortHold.sine(rate, rate, rate * 2, 220.);
        p = {1, 1, 1, 1, 5, static_cast<float>(reverse), 1, true};
        shortHold.run(g, p, 0, shortHold.size(), 127);
        check(shortHold.rms(3 * rate, 4 * rate) > .02,
              "early hold adapts long grains and distant lookback to the available signal");
    }
    g.reset();
    Buffer blank(4 * rate);
    blank.run(g, p, 0, blank.size(), 64);
    check(blank.rms(0, blank.size()) == 0, "reset invalidates all history");
}

void stability(int rate) {
    Grains g;
    g.prepare(rate);
    GrainParams p;
    Buffer in(rate * 7);
    in.sine(rate, 0, in.size(), 330.);
    Buffer a = in, b = in;
    b.run(g, p, 0, b.size(), 173);
    check(b == in, "zero mix is transparent");
    p = {1, 1, 1, 1, 5, 1, 1, false};
    proto::resetTrackedAllocations();
    proto::setAllocationTracking(true);
    int block = 1;
    for (Buffer* buffer : {&a, &b}) {
        g.reset();
        p.interval = 5;
        p.freeze = false;
        buffer->run(g, p, 0, rate * 5, block);
        p.interval = 7;
        p.freeze = true;
        buffer->run(g, p, rate * 5, rate * 6, block);
        p.freeze = false;
        buffer->run(g, p, rate * 6, rate * 7, block);
        block = 1024;
    }
    proto::setAllocationTracking(false);
#ifndef FILM_PROTOTYPE_NO_ALLOC_HOOKS
    check(proto::trackedAllocations() == 0, "constant storage after prepare");
#endif
    check(a == b, "identical through buffer splits, wrap and freeze");
    auto level = b.rms(5 * rate, 7 * rate);
    check(level > .025 && level < .9, "long reverse reads bounded and audible");
}
} // namespace

int main() {
    transposition();
    freeze();
    stability(32000);
    stability(48000);
    stability(192000);
    std::printf("Grains: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
