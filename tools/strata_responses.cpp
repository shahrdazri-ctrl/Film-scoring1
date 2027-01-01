// Offline sweep of the actual 48 factory and six scoring patches, including
// effects, post-fader mono fold and guard action. One CSV row per onset.
// A worker takes whole programs, so order and sharding cannot change a take.
#include "strata_bank.h"
#include "strata/instrument.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace strata;
double db(double power) {
    return 10 * std::log10(std::max(1e-20,power));
}

// Two stereo K-weighting stages, derived at the render rate. Report maximum
// 400 ms energy in 100 ms steps so short percussion and long swells are both
// measurable. These momentary readings are separate from integrated LUFS.
struct Biquad {
    double b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
    double tick(double x) {
        const double y = b0*x + z1;
        z1 = b1*x - a1*y + z2;
        z2 = b2*x - a2*y;
        return y;
    }
};

struct Weight {
    Biquad shelf{}, hp{};
    explicit Weight(double rate) {
        constexpr double pi = 3.14159265358979323846;
        const double g = std::tan(pi*1681.974450955533/rate), q = .7071752369554196;
        const double vh = std::pow(10.,3.999843853973347/20.);
        const double vb = std::pow(vh,.4996667741545416);
        const double a = 1. + g/q + g*g;
        shelf = {(vh + vb*g/q + g*g)/a, 2*(g*g - vh)/a, (vh - vb*g/q + g*g)/a,
                 2*(g*g - 1.)/a, (1. - g/q + g*g)/a};
        const double z = std::tan(pi*38.13547087602444/rate), k = z/.5003270373238773;
        hp = {1.,-2.,1., 2*(z*z - 1.)/(1. + k + z*z), (1. - k + z*z)/(1. + k + z*z)};
    }
    double squared(double x) {
        const double v = hp.tick(shelf.tick(x));
        return v*v;
    }
};

struct Accumulator {
    Weight l,r;
    double stereo = 0, mono = 0, peak = 0, diff = 0, previous = 0;
    double loudest = 0, onset = 0, release = 0, mid = 0, high = 0;
    std::array<double,4> windows{};
    int count = 0, fs;
    explicit Accumulator(int rate) : l(rate),r(rate),fs(rate) {}
    void measure(double left,double right,int hold) {
        const int hop = fs/10;
        const int slot = (count/hop)%4;
        if (count%hop==0) windows[slot] = 0;
        windows[slot] += l.squared(left) + r.squared(right);
        const double x = (left+right)*.5;
        const double power = .5*(left*left+right*right);
        mono += x*x;
        stereo += power;
        peak = std::max({peak,std::abs(left),std::abs(right)});
        diff = std::max(diff,std::abs(x-previous));
        high += (x-previous)*(x-previous);
        previous = x;
        if (count < fs/20) onset += power;
        if (count >= fs/5 && count < 3*fs/5) mid += power;
        if (count >= hold) release += power;
        ++count;
        if (count%hop==0 && count>=4*hop) {
            double sum = 0;
            for (double block : windows) sum += block;
            loudest = std::max(loudest, sum/(4*hop));
        }
    }
    void report(float reduction) const {
        if (!std::isfinite(stereo) || !std::isfinite(loudest))
            throw std::runtime_error("Non-finite samples");
        std::cout << ',' << db(peak*peak) << ',' << db(loudest)-.691 << ',' << db(stereo/count)
                  << ',' << db(onset/(fs/20)) << ',' << db(mid/(.4*fs)) << ',' << db(release/(.5*fs))
                  << ',' << db(mono/std::max(1e-20,stereo)) << ',' << db(diff*diff)
                  << ',' << db(high/std::max(1e-20,mono)) << ',' << reduction << '\n';
    }
};

void run(Instrument& inst, const audit::Sound& sound, int number, int note, int velocity,
         int take, int fs, int pedal = -1, int wheel = -1) {
    inst.reset();
    inst.enableGuard(true);
    inst.setTempo(120);
    inst.setPatch(sound.patch);
    if (take) inst.set(Param::Sequence, take/65535.f);
    if (pedal >= 0) inst.cc(0, 64, pedal);
    // Chord stress test. Attack together so adding voices can expose
    // coherent peaks. Keep the patch's legato and note priority intact.
    constexpr int voicing[]{0, 7, 15, 26};
    const bool chord = wheel >= 0;
    if (chord) inst.cc(0, 1, wheel);
    const int keys = chord ? 4 : 1;
    for (int i = 0; i < keys; ++i)
        inst.noteOn(0, note + voicing[i], velocity / 127.f);
    const int tenths = number == 47 ? 50 : number == 46 ? 28 : chord ? 25 : 13;
    const int hold = (pedal >= 0 ? 6 : tenths) * (fs / 10);
    const int end = pedal >= 0 ? 9 * fs / 5 : hold + fs / 2;
    Accumulator meter(fs);
    std::array<float, 512> l{}, r{};
    double ring = 0;
    for (int t = 0; t < end;) {
        if (t == hold)
            for (int i = 0; i < keys; ++i)
                inst.noteOff(0, note + voicing[i]);
        const int n = std::min(512, (t < hold ? hold : end) - t);
        inst.render(l.data(), r.data(), n);
        for (int i = 0; i < n; ++i) {
            meter.measure(l[i], r[i], hold);
            // In pedal mode isolate the late decay 0.5–1.2 s after key-up.
            if (pedal >= 0 && t + i >= hold + fs / 2)
                ring += .5 * (l[i] * l[i] + r[i] * r[i]);
        }
        t += n;
    }
    std::cout << number << ',' << note << ',' << velocity << ',' << take << ',' << fs;
    if (pedal >= 0) {
        if (!std::isfinite(ring) || !std::isfinite(meter.stereo))
            throw std::runtime_error("Non-finite samples");
        std::cout << ',' << pedal << ',' << db(ring / (.7 * fs)) << ',' << db(meter.peak * meter.peak)
                  << ',' << inst.guardReductionDb() << '\n';
        return;
    }
    if (chord) std::cout << ',' << wheel;
    meter.report(inst.guardReductionDb());
}
} // namespace

int main(int argc, char** argv) try {
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "--list" && argc <= 3) {
        const std::filesystem::path dir = argc == 3 ? argv[2] : "artifacts/strata/Scoring";
        for (int i = 0; i < audit::count; ++i) {
            const auto p = audit::sound(i, dir);
            std::cout << i << '\t' << p.root << '\t' << p.name << '\n';
        }
        return 0;
    }
    const bool pedal = mode == "--pedal";
    const bool velocity = mode == "--velocity";
    const bool chords = mode == "--chords";
    if (pedal || velocity || chords) {
        ++argv;
        --argc;
    }
    if (argc<3 || argc>9) {
        std::cerr << "Usage: strata_responses --list [SCORING_DIR]\n"
                  << "       strata_responses [--pedal|--velocity|--chords] PROGRAM_BEGIN PROGRAM_END [RATE [TAKE [LOW [HIGH [STEP [SCORING_DIR]]]]]]\n";
        return 2;
    }
    int begin=std::stoi(argv[1]), end=std::stoi(argv[2]);
    int rate=argc>3 ? std::stoi(argv[3]) : 48000;
    int take=argc>4 ? std::stoi(argv[4]) : 0;
    int lo=argc>5 ? std::stoi(argv[5]) : 21;
    int hi=argc>6 ? std::stoi(argv[6]) : chords ? 101 : 108;
    int step=argc>7 ? std::stoi(argv[7]) : 1;
    const std::filesystem::path dir=argc>8?argv[8]:"artifacts/strata/Scoring";
    if (begin<0 || end>audit::count || end<=begin || rate<32000 || rate>192000 || rate%20 ||
        take<0 || take>65535 || lo<0 || hi>(chords ? 101 : 127) || hi<lo || step<1 || step>128) return 2;
    std::cout << "program,note,velocity,take,rate," << (chords ? "wheel," : "")
              << (pedal ? "pedal,ring,peak,reduction\n"
                        : "peak,momentary,rms,onset,body,release,mono,step,tilt,reduction\n")
              << std::fixed << std::setprecision(pedal ? 5 : 4);
    Instrument inst;
    inst.prepare(rate);
    for (int i=begin;i<end;++i) {
        const auto p = audit::sound(i,dir);
        for (int key=lo;key<=hi;key+=step) {
            if (pedal) {
                for (int v : {30, 64, 101, 122})
                    for (int depth : {0, 24, 42, 58, 63, 64, 93, 127})
                        run(inst, p, i, key, v, take, rate, depth);
            } else if (chords) {
                for (int v : {72, 99, 122})
                    for (int wheel : {64, 110, 127})
                        run(inst, p, i, key, v, take, rate, -1, wheel);
            } else if (velocity) {
                for (int v = 1; v <= 127; ++v) run(inst, p, i, key, v, take, rate);
            } else {
                for (int v : {24, 47, 72, 99, 122}) run(inst, p, i, key, v, take, rate);
            }
            std::cout.flush();
        }
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
