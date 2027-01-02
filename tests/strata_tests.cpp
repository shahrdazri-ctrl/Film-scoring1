#include "strata/instrument.h"
#include "strata/exchange.h"
#include "core/alloc_tracker.h"
#include "core/hammer_contact.h"
#include "core/modal_bank.h"
#include "core/voicing_variation.h"
#include "strata/cabinet.h"
#include "strata/pedal_strings.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

using namespace strata;
using P = Param;
namespace {
int passed = 0, failed = 0;

void check(bool ok, const char* name) {
    if (ok)
        ++passed;
    else {
        ++failed;
        std::fprintf(stderr, "FAIL %s\n", name);
    }
}

struct Audio {
    std::vector<float> l, r;
    explicit Audio(int size) : l(size), r(size) {}
    float peak() const {
        float peak = 0;
        for (const auto* channel : {&l, &r})
            for (float v : *channel) {
                if (!std::isfinite(v))
                    return std::numeric_limits<float>::infinity();
                peak = std::max(peak, std::abs(v));
            }
        return peak;
    }
    double rms(int start = 0) const {
        double energy = 0;
        for (auto i = static_cast<size_t>(start); i < l.size(); ++i)
            energy += l[i] * l[i] + r[i] * r[i];
        return std::sqrt(energy / (2 * (l.size() - start)));
    }
    bool operator==(const Audio&) const = default;
};

Patch hybrid() {
    Patch p;
    for (P lane : {P::Piano, P::Mallet, P::Drum, P::Pluck, P::Section, P::Synth})
        p[lane] = .55f;
    p[P::Brass] = p[P::Choir] = .4f;
    p[P::Echo] = .4f;
    p[P::Drive] = .3f;
    p[P::GrainMix] = .55f;
    p[P::Interval] = 1.f;
    p[P::DepthA] = .8f;
    p[P::SourceA] = 4.f / 7;
    p[P::SpeedA] = 1.f;
    p[P::Cutoff] = .75f;
    p[P::Pulse] = .55f;
    return p;
}

Audio phrase(Instrument& inst, int block) {
    Audio a(67200);
    inst.setPatch(hybrid());
    inst.setTempo(120);
    inst.sync(-.5);
    int pos = 0;
    auto until = [&](int end) {
        while (pos < end) {
            int n = std::min(end - pos, block);
            inst.render(a.l.data() + pos, a.r.data() + pos, n);
            pos += n;
        }
    };
    inst.noteOn(0, 48, .9f);
    until(1875);
    inst.cc(0, 64, 127);
    inst.noteOn(1, 48, .6f);
    inst.noteOn(2, 55, .7f);
    until(5561);
    inst.noteOff(0, 48);
    inst.bend(1, .78f);
    until(9973);
    inst.cc(0, 1, 96);
    inst.cc(0, 11, 80);
    inst.cc(0, 74, 99);
    inst.set(P::Tuning, .5f);
    inst.pressure(.75f);
    until(15800);
    inst.noteOff(1, 48);
    inst.noteOff(2, 55);
    inst.cc(0, 64, 0);
    until(23009);
    inst.noteOn(0, 55, .8f);
    until(33000);
    inst.allNotesOff();
    until(static_cast<int>(a.l.size()));
    return a;
}

void menus() {
    for (const auto& p : parameters) {
        for (int i = 0; i <= p.steps() && p.steps() > 0; ++i)
            check(!p.choice(i).empty(), "menu label");
    }
}

void repeatability() {
    Instrument inst;
    inst.prepare(48000);
    auto ref = phrase(inst, 128);
    check(ref.rms() > .004 && ref.peak() < 1, "hybrid bounded and audible");
    for (int block : {1, 17, 256, 2048}) {
        inst.reset();
        auto other = phrase(inst, block);
        if (ref != other) {
            auto i = std::mismatch(ref.l.begin(), ref.l.end(), other.l.begin()).first - ref.l.begin();
            std::printf("First left mismatch at %td for block %d\n", i, block);
        }
        check(ref == other, "identical after reset and buffer splits");
    }
    inst.reset();
    Audio quiet(9000);
    inst.render(quiet.l.data(), quiet.r.data(), 9000);
    check(quiet.peak() == 0, "reset clears tails and controllers");
}

void isolated() {
    Instrument inst;
    inst.prepare(48000);
    Patch empty;
    empty[P::Piano] = empty[P::Section] = empty[P::Space] = 0;
    for (P id : {P::Piano, P::Mallet, P::Drum, P::Pluck, P::Section, P::Synth}) {
        auto p = empty;
        p[id] = 1;
        p[P::Master] = .70710678f;
        inst.reset();
        inst.setPatch(p);
        inst.noteOn(0, 55, .8f);
        Audio a(48000);
        inst.render(a.l.data(), a.r.data(), 48000);
        std::printf("%-12s peak %6.2f  RMS %6.2f dBFS\n", info(id).name, 20 * std::log10(a.peak()),
                    20 * std::log10(a.rms()));
        check(a.rms() > .002 && a.peak() < 1, info(id).name);
    }
    inst.reset();
    inst.setPatch(empty);
    inst.noteOn(0, 55, .8f);
    Audio quiet(4800);
    inst.render(quiet.l.data(), quiet.r.data(), 4800);
    check(quiet.peak() == 0, "all-off mixer is silent");
}

void controllers() {
    Instrument inst;
    inst.prepare(48000);
    Patch p;
    p[P::Piano] = p[P::Space] = 0;
    p[P::Section] = .8f;
    p[P::Tail] = 0;
    inst.setPatch(p);
    inst.noteOn(0, 55, .7f);
    inst.noteOn(0, 55, .7f);
    inst.noteOff(0, 55);
    Audio audio(24000);
    auto render = [&] {
        inst.render(audio.l.data(), audio.r.data(), 24000);
        return audio.rms(20000);
    };
    check(render() > .001, "one overlapping note still sounding");
    inst.cc(0, 64, 127);
    inst.noteOn(0, 55, 0);
    check(render() > .001, "pedal sustains second note");
    inst.cc(0, 64, 0);
    check(render() < .00001, "pedal releases second note");
    inst.cc(0, 1, 100);
    inst.cc(0, 11, 45);
    inst.cc(0, 74, 77);
    check(inst.patch()[P::Dynamics] == 100 / 127.f && inst.patch()[P::Expression] == 45 / 127.f &&
              inst.patch()[P::Timbre] == 77 / 127.f,
          "independent performance controls");
    inst.set(P::Tuning, .4f);
    inst.set(P::Dynamics, INFINITY);
    inst.set(P::Echo, -42.f);
    inst.set(P::Master, 42.f);
    check(inst.patch()[P::Dynamics] == .5f && inst.patch()[P::Echo] == 0 && inst.patch()[P::Master] == 1 &&
              inst.patch()[P::Tuning] == .5f,
          "parameter normalization");
}

// Measure actual output, not just internal voice IDs. This projection is
// intentionally evaluated after the attack and glide have settled.
double magnitude(const Audio& a, int hz) {
    double sine = 0, cosine = 0;
    for (int i = 12000; i < 24000; ++i) {
        const double phase = (6.283185307179586 * i / 48000) * hz;
        const double v = a.l[i] + a.r[i];
        sine += v * std::sin(phase);
        cosine += v * std::cos(phase);
    }
    return std::hypot(sine, cosine) / 12000.;
}

void legato() {
    Patch p;
    p[P::Section] = p[P::Piano] = p[P::Space] = p[P::Sub] = p[P::Unison] = p[P::Motion] = 0;
    p[P::Synth] = p[P::Legato] = 1;
    p[P::Glide] = .32f;
    Instrument inst;
    inst.prepare(48000);
    inst.setPatch(p);
    Audio audio(24000);
    auto render = [&] { inst.render(audio.l.data(), audio.r.data(), 24000); };
    inst.noteOn(0, 57, .95f, 3);
    render();
    const double original = magnitude(audio, 220);
    check(original > .015, "legato fundamental");
    inst.noteOn(0, 69, .015f, 4);
    render();
    check(magnitude(audio, 440) > .4 * original && magnitude(audio, 220) < .05 * original,
          "last priority glides without a soft retrigger or double stop");
    inst.set(P::Priority, 1);
    render();
    check(magnitude(audio, 220) > .4 * original, "low priority returns to held key");
    inst.set(P::Priority, .5f);
    render();
    check(magnitude(audio, 220) < .05 * original, "high priority");
    inst.cc(0, 64, 127);
    inst.noteOff(0, 69, 4);
    render();
    check(magnitude(audio, 220) > .4 * original, "held key wins over pedal");
    inst.noteOn(1, 69, .65f, 10);
    render();
    check(magnitude(audio, 220) > .4 * original && magnitude(audio, 440) > .25 * original,
          "independent legato lines on two MIDI channels");
    inst.allNotesOff();
    render();
    render();
    render();
    check(audio.rms(20000) < .00001, "legato panic releases both channels");

    inst.reset();
    inst.set(P::Legato, 0);
    inst.noteOn(0, 57, .95f, 32);
    inst.noteOn(0, 57, .01f, 33);
    inst.noteOff(0, 57, 33);
    render();
    check(magnitude(audio, 220) > .8 * original, "release by ID preserves older unison");
    inst.noteOff(0, 57, 32);
    render();
    render();
    render();
    check(audio.rms(20000) < .00001, "release by ID frees the remaining unison");
}

void acoustic() {
    // No reverb to mask release differences. Re-pedalling catches the ring
    // after the key is released, without striking a second hammer.
    auto play = [](int pedal, float lift, bool catchTail) {
        Instrument inst;
        inst.prepare(48000);
        Patch p = factory()[1].patch;
        p[P::Space] = 0;
        inst.setPatch(p);
        Audio a(24000);
        inst.noteOn(0, 57, .8f);
        inst.render(a.l.data(), a.r.data(), 4800);
        inst.cc(0, 64, pedal);
        inst.noteOff(0, 57, -1, lift);
        inst.render(a.l.data()+4800, a.r.data()+4800, 1200);
        if (catchTail) inst.cc(0, 64, 127);
        inst.render(a.l.data()+6000, a.r.data()+6000, 18000);
        return a.rms(13000);
    };
    const auto dry = play(0, .5f, false);
    const auto half = play(42, .5f, false);
    check(dry < half && half < play(127, .5f, false), "pedal travel orders release energy");
    const double edge = play(63, .5f, false) / play(64, .5f, false);
    check(edge > .98 && edge < 1.02, "half pedal crosses the sustain switch without a release level step");
    check(dry < play(0, .5f, true), "re-pedalling catches a release");
    check(play(0, 1.f, false) < play(0, 0.f, false), "key lift controls damper speed");

    Instrument inst;
    inst.prepare(48000);
    Patch p = factory()[1].patch;
    p[P::Space] = 0;
    p[P::Friction] = .9f;
    inst.setPatch(p);
    inst.noteOn(0, 57, .6f);
    Audio a(48000);
    double quiet = 0, loud = 0;
    for (int i = 0; i < 12; ++i) {
        inst.cc(0, 1, 12 + std::min(i, 12-i) * 18);
        inst.render(a.l.data(), a.r.data(), 48000);
        if (i == 6) loud = a.rms();
        if (i == 11) quiet = a.rms();
    }
    check(loud > .004 && loud > quiet * 2 && quiet > .00001, "held friction follows a 12 second swell");
    inst.allNotesOff();
    for (int i = 0; i < 3; ++i) inst.render(a.l.data(), a.r.data(), 48000);
    check(a.peak() < .0001, "bow stops after release");

    // A silent key on the drum side of a split must not perturb piano RNG.
    p[P::Layout] = .5f;
    auto strike = [&](bool insert, float seed) {
        inst.reset();
        p[P::Sequence] = seed;
        inst.setPatch(p);
        if (insert) inst.noteOn(0, 33, .7f);
        inst.noteOn(0, 58, .7f);
        Audio out(4096);
        inst.render(out.l.data(), out.r.data(), 4096);
        return out;
    };
    check(strike(true, 0) == strike(false, 0), "unrelated key edit preserves acoustic take");
    check(strike(true, 0) != strike(true, .4f), "take selection changes excitation");
}

void hammerContact() {
    // A passive hammer cannot reverse faster than it arrived. The
    // normalized force spectrum of a compression-only strike is bounded
    // by unity at every frequency, even at extreme velocities.
    bool finite = true;
    for (int midi : {0, 21, 29, 36, 49, 57, 73, 93, 108, 127}) {
        const double hz = proto::midiToHz(midi);
        for (double touch : {.008, .35, .73, 1.}) {
            for (double felt : {0., .5, 1.}) {
                proto::HammerContact h;
                h.strike(midi, hz, .00019 + .00044 * std::pow(hz / 440., 1.23),
                         .106, touch, felt, 1.095);
                finite &= h.impulse > 0 && h.impulse < 2.01 * (.19 + 4.75 * touch);
                finite &= h.centroid > 0 && h.centroid < 8.;
                for (int i = 0; i < h.observed; ++i)
                    finite &= h.magnitude[i] >= 0. && h.magnitude[i] <= 1.000001 &&
                              std::isfinite(h.phase[i]);
            }
        }
    }
    check(finite, "bounded felt contact and modal transfer");
    proto::HammerContact soft, hard;
    soft.strike(57, 220., .00037, .107, .3, .88, 1.095);
    hard.strike(57, 220., .00037, .107, .9, .24, 1.095);
    check(soft.centroid > hard.centroid && soft.magnitude[2] < hard.magnitude[2],
          "felt compliance and velocity change the contact spectrum");
}

void layeredPedal() {
    Instrument inst;
    inst.prepare(48000);
    auto play = [&](int pedal) {
        inst.reset();
        auto patch = factory()[0].patch;
        patch[P::Space] = patch[P::Echo] = 0;
        inst.setPatch(patch);
        inst.cc(0, 64, pedal);
        inst.noteOn(0, 53, .69f);
        Audio a(76800);
        inst.render(a.l.data(), a.r.data(), 28800);
        inst.noteOff(0, 53);
        inst.render(a.l.data() + 28800, a.r.data() + 28800, 48000);
        return a.rms(52800);
    };
    const double threshold = play(63) / play(64);
    check(threshold > .94 && threshold < 1.06, "keyboard layer and section agree near the sustain switch");
    check(play(0) < play(63), "partial pedal carries the keyboard layer through key-up");
}

void bowLift() {
    Instrument inst;
    inst.prepare(48000);
    auto play = [&](int pedal, bool lift) {
        inst.reset();
        Patch patch = factory()[1].patch;
        patch[P::Space] = patch[P::Sympathy] = 0.f;
        patch[P::Friction] = .95f;
        inst.setPatch(patch);
        Audio a(96000);
        inst.cc(0, 64, pedal);
        inst.noteOn(0, 60, .42f);
        inst.render(a.l.data(), a.r.data(), 24000);
        if (lift) inst.noteOff(0, 60);
        inst.render(a.l.data() + 24000, a.r.data() + 24000, 72000);
        return a.rms(67200);
    };
    const double ring = play(127, true);
    check(ring > play(0, true) && ring < .42 * play(127, false),
          "pedal lets the string ring without sustaining the bow stroke");
    const double threshold = play(63, true) / play(64, true);
    check(threshold > .97 && threshold < 1.03, "bow leaves the string on either side of half pedal");
}

void modalBend() {
    constexpr double sr = 48000.;
    constexpr proto::ModeSpec frame[]{{220., 0., 2.}, {.43 * sr, 1., 1.}};
    proto::ModalBank bank;
    bank.configure(frame, 2, sr);
    bank.setFixedTail(1);
    constexpr double phase[]{0., proto::kPi * .5};
    bank.retune(1.23);
    bank.triggerWithPhaseSpread(0., 5, 1., phase);
    check(std::abs(bank.processSample() - .5f) < 1.e-5f,
          "pitch bend preserves the guard band and starting phase of frame modes");
    constexpr proto::ModeSpec string{500., 1., 1.};
    bank.configure(&string, 1, sr);
    bank.retune(2.);
    bank.trigger();
    const double zero = bank.processSample();
    const double next = bank.processSample();
    check(std::abs(zero) < 1.e-6 &&
          std::abs(next - std::sin(proto::kTwoPi * 1000. / sr) * std::pow(.001, 1. / sr)) < 1.e-6,
          "zero-phase trigger uses the current tuned frequency");
}

void cabinet() {
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        Cabinet box;
        box.prepare(rate);
        Audio a(rate / 2);
        a.l[0] = a.r[0] = 1.f;
        box.add(a.l.data(), a.r.data(), rate / 2);
        check(a.l != a.r && a.rms(rate / 4) < 1.e-6 && !box.playing(),
              "cabinet disperses then decays to idle");
        // The impulse is the transfer function of both pickups, including
        // the direct path. Check for a missing note when folded to mono.
        bool balanced = true;
        for (int note = 21; note <= 108; note += 3) {
            const double phase = proto::kTwoPi * proto::midiToHz(note) / rate;
            const double c = std::cos(phase), s = std::sin(phase);
            double re = 1, im = 0, ml = 0, mq = 0, sl = 0, sq = 0;
            for (int i = 0; i < rate / 8; ++i) {
                const double mid = .5 * (a.l[i] + a.r[i]);
                const double side = .5 * (a.l[i] - a.r[i]);
                ml += mid * re;
                mq += mid * im;
                sl += side * re;
                sq += side * im;
                const double next = c * re - s * im;
                im = s * re + c * im;
                re = next;
            }
            const double center = ml * ml + mq * mq;
            const double width = sl * sl + sq * sq;
            balanced &= center > .79 && center < 1.26 && width < .42 * center;
        }
        check(balanced, "cabinet preserves center pitch levels within 1 dB and fold loss under 1.53 dB");
        box.add(a.l.data(), a.r.data(), rate / 60);
        box.reset();
        Audio rest(rate / 60);
        box.add(rest.l.data(), rest.r.data(), rate / 60);
        check(!box.playing() && rest.peak() == 0.f, "cabinet reset invalidates old paths");
    }
}

void woundStrings() {
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        PedalStrings strings;
        strings.prepare(rate);
        auto ring = [&](float pedal, float amount, int block) {
            strings.reset();
            Audio a(rate);
            const int strike = rate / 20;
            a.l[strike] = a.r[strike] = 1.f;
            for (int i = 0; i < rate;) {
                const int n = std::min(block, rate - i);
                strings.add(a.l.data() + i, a.r.data() + i, n, pedal, amount);
                i += n;
            }
            a.l[strike] = a.r[strike] = 0;
            return a;
        };
        const auto full = ring(1.f, 1.f, rate);
        check(full == ring(1.f, 1.f, 79), "wound-string response is invariant to host block splits");
        check(full.rms(rate / 5) > ring(.25f, 1.f, 63).rms(rate / 5) && full.l != full.r,
              "pedal opens stereo resonance");
        check(ring(0.f, 1.f, rate).peak() == 0 && ring(1.f, 0.f, rate).peak() == 0,
              "closed dampers and zero sympathy bypass the wound strings");
        strings.tune(proto::TuningTable::FiveLimitJust);
        const auto just = ring(1.f, 1.f, 113);
        check(just != full && just.peak() < .05f, "wound strings track the tuning table");
        Audio rest(rate);
        strings.add(rest.l.data(), rest.r.data(), rate, 0.f, 1.f);
        check(!strings.playing() && rest.rms(rate * 3 / 4) == 0., "lowering the dampers ends the return");
    }
}

void registerDamping() {
    Instrument inst;
    inst.prepare(48000);
    auto decay = [&](int key, bool lift) {
        inst.reset();
        Patch p;
        p[P::Piano] = .8f;
        p[P::Space] = p[P::Section] = p[P::Sympathy] = p[P::Friction] = 0;
        inst.setPatch(p);
        inst.noteOn(0, key, .8f);
        Audio a(24000);
        inst.render(a.l.data(), a.r.data(), 4800);
        if (lift) inst.noteOff(0, key);
        inst.render(a.l.data() + 4800, a.r.data() + 4800, 19200);
        return a.rms(14400);
    };
    const double held = decay(95, false);
    const double open = decay(95, true);
    check(held > .00001 && std::abs(open / held - 1.) < .002, "undamped treble rings after lift");
    check(decay(76, true) < .2 * decay(76, false), "lower strings damp after lift");
}

void movingStringDelay() {
    Instrument inst;
    inst.prepare(48000);
    inst.setPatch(factory()[4].patch);
    // Near whole-sample delay crossings this used to whistle at one
    // specific touch, with a sudden jump of up to 2 dB and a louder
    // Nyquist component than the entire neighbouring note.
    for (auto [note, velocity] : {std::pair{80, 18}, std::pair{93, 99}}) {
        double previous = 0, previousSlope = 0;
        for (int v = velocity - 1; v <= velocity + 1; ++v) {
            inst.reset();
            inst.setPatch(factory()[4].patch);
            inst.noteOn(0, note, v / 127.f);
            Audio a(12000);
            inst.render(a.l.data(), a.r.data(), 12000);
            double slope = 0;
            for (int i = 1; i < 12000; ++i) {
                const double d = a.l[i] - a.l[i-1] + a.r[i] - a.r[i-1];
                slope += d * d;
            }
            const double level = a.rms();
            const double tilt = std::sqrt(slope) / level;
            check(level > previous, "moving string delay preserves velocity ordering");
            check(!previousSlope || (tilt < 1.15 * previousSlope && tilt > .85 * previousSlope),
                  "whole-sample delay crossing avoids a bright transient");
            previous = level;
            previousSlope = tilt;
        }
    }
}

void fingerContact() {
    const int sr = 48000;
    proto::PluckedStringVoice v;
    v.prepare(sr);
    auto play = [&](proto::PluckTouch touch, float contact, int block) {
        proto::PluckedStringParams p;
        p.displacement = true;
        p.touch = touch;
        p.pickTransient = contact;
        p.pickNoiseMix = .07f;
        p.stereoSpread = .43f;
        p.releaseSeconds = .1;
        v.start(1, 57, .75f, p);
        Audio a(sr);
        const int stop = sr / 2;
        for (int i = 0; i < sr;) {
            if (i == stop) v.release();
            const int size = std::min(block, (i < stop ? stop : sr) - i);
            v.addSamples(a.l.data() + i, a.r.data() + i, size);
            i += size;
        }
        return a;
    };
    for (auto t : {proto::PluckTouch::Finger, proto::PluckTouch::Nail, proto::PluckTouch::Muted}) {
        const auto a = play(t, .47f, sr);
        const auto b = play(t, 0.f, 53);
        check(a == play(t, .47f, 157), "pluck contact and mute are independent of host buffer size");
        auto delta = [&](int start) {
            double sum = 0;
            for (int i = start; i < start + sr / 30; ++i)
                sum += std::abs(a.l[i] - b.l[i]);
            return sum;
        };
        check(delta(0) > .1 && delta(sr / 2) > .001, "string slip and return follow pick detail");
        check(delta(sr / 3) < .0001, "pick detail does not change the sustained string");
    }
}

void pluckRates() {
    // Resolve the 15th partial of a G3 pluck near 3 kHz, including its
    // small upward stretch. Project onto a Hann window after the glide.
    double low = 0., high = -200.;
    for (int sr : {32000, 44100, 48000, 96000, 192000}) {
        proto::PluckedStringVoice v;
        v.prepare(sr);
        proto::PluckedStringParams p;
        p.displacement = true;
        p.pickNoiseMix = .06f;
        p.damping = .43f;
        p.pluckPosition = .2255f;
        p.decayScale = 1.86f;
        p.bodyMix = .44f;
        const int key = 55;
        v.start(1, key, .78f, p);
        Audio a(sr * 3 / 5);
        v.addSamples(a.l.data(), a.r.data(), static_cast<int>(a.l.size()));
        const double f = proto::midiToHz(key);
        auto power = [&](double hz, int start, int count) {
            double x = 0., y = 0.;
            for (int i = 0; i < count; ++i) {
                const double w = 1. - std::cos(proto::kTwoPi * i / count);
                const double q = proto::kTwoPi * hz * i / sr;
                x += w * a.l[start + i] * std::cos(q);
                y += w * a.l[start + i] * std::sin(q);
            }
            return x*x + y*y;
        };
        auto early = [&](double hz) { return power(hz, sr / 10, sr / 10); };
        double top = 0;
        for (int i = -6; i <= 36; i += 3)
            top = std::max(top, early(15*f + i));
        const double ratio = 10. * std::log10(top / early(f));
        low = std::min(low, ratio);
        high = std::max(high, ratio);
        auto held = [&](double hz) { return power(hz, sr / 5, sr * 2 / 5); };
        check(std::isfinite(ratio) && held(f) > std::max(held(f - .25), held(f + .25)),
              "stiff string settles at its intended pitch");
    }
    check(high - low < 3., "pluck brilliance is consistent across render rates");
}

void surfaceStrikes() {
    // Retakes change the local strike, but never retune the drum or
    // change the level of the whole note by several dB near a nodal line.
    for (int sr : {32000, 48000, 96000}) {
        proto::MembraneVoice drum;
        drum.prepare(sr);
        proto::MembraneParams base;
        base.radialModes = true;
        base.strikePosition = .18f;
        base.noiseLevel = .20f;
        base.thumpLevelScale = 1.3f;
        base.cavityLevelScale = 1.2f;
        base.contactSeconds = .0016;
        double low = 1., high = 0.;
        for (int take = 0; take < 12; ++take) {
            const uint64_t seed = 1 + (static_cast<uint64_t>(take) << 32);
            auto p = proto::varyMembraneParams(base, .42f, seed, 38);
            p.strikeSeed = seed;
            drum.start(11, 38, .75f, p);
            Audio out(sr * 2 / 5);
            drum.addSamples(out.l.data(), out.r.data(), static_cast<int>(out.l.size()));
            low = std::min(low, out.rms());
            high = std::max(high, out.rms());
        }
        check(low > .001 && high < low * 1.29, "radial drum level stable through centre strikes");

        proto::MalletVoice mallet;
        mallet.prepare(sr);
        for (auto kind : {proto::BarMaterial::Wood, proto::BarMaterial::Glass, proto::BarMaterial::Alloy}) {
            auto play = [&](uint64_t seed, int block) {
                proto::MalletParams m;
                m.material = kind;
                m.strikeSeed = seed;
                mallet.start(5, 57, .8f, m);
                const int size = sr / 4;
                Audio a(size);
                for (int j = 0; j < size; j += block)
                    mallet.addSamples(a.l.data() + j, a.r.data() + j, std::min(block, size - j));
                return a;
            };
            const auto a = play(1, sr);
            const auto b = play(2, 37);
            check(a == play(1, 109), "surface and bar survive retrigger and block splits");
            double difference = 0;
            for (int i = sr / 100; i < sr / 30; ++i)
                difference += std::abs(a.l[i] - b.l[i]);
            check(difference > .02, "mallet contact continues beyond initial click");
            check(std::equal(a.l.begin() + sr / 5, a.l.end(), b.l.begin() + sr / 5),
                  "surface dies away leaving identical pitched modes");
        }
    }
}

void sectionTakes() {
    Instrument inst;
    inst.prepare(48000);
    for (auto layer : {P::Section, P::Synth}) {
        auto play = [&](bool edit, float seed) {
            inst.reset();
            Patch p;
            p[P::Piano] = p[P::Section] = p[P::Synth] = 0;
            p[P::Sequence] = seed;
            inst.setPatch(p);
            // An earlier MIDI event with the layer disabled still gets an ID.
            if (edit) {
                inst.noteOn(1, 38, .7f);
                inst.noteOff(1, 38);
            }
            inst.set(layer, 1);
            inst.noteOn(0, 57, .7f);
            Audio out(16000);
            inst.render(out.l.data(), out.r.data(), 16000);
            return out;
        };
        const auto base = play(false, 0);
        check(base.rms() > .001, "take fixture sounds");
        check(base == play(true, 0), "unrelated key edit preserves sustained take");
        check(base != play(false, .5f), "sequence selects another sustained take");
    }
}

void exchange() {
    for (const auto& item : factory()) {
        const auto encoded = encodePatch(item.patch, item.name);
        Patch roundtrip;
        std::string name;
        check(decodePatch(encoded, roundtrip, name) && roundtrip.values == item.patch.values &&
                  name == item.name,
              "versioned preset roundtrip");
        const auto before = roundtrip;
        check(!decodePatch(encoded.substr(0, encoded.size() / 2), roundtrip, name) &&
                  before.values == roundtrip.values && name == item.name,
              "atomic truncated patch rejection");
    }
    auto text = encodePatch(Patch{}, "One");
    auto old = text.substr(0, text.find("Material="));
    old[7] = '1';
    Patch migrated;
    std::string title;
    check(decodePatch(old, migrated, title) && migrated.values == Patch{}.values,
          "v1 recall fills acoustic controls with defaults");
    old[7] = '2';
    check(!decodePatch(old, migrated, title), "incomplete new snapshot rejected");
    const auto at = text.find("Dynamics=");
    for (auto row :
         {"Dynamics=nan", "Dynamics=1e999", "Dynamics=-0.1", "Dynamics=1.01", "Unknown=.4", "Air=.3"}) {
        auto invalid = text;
        invalid.replace(at, text.find('\n', at) - at, row);
        Patch p;
        std::string name;
        check(!decodePatch(invalid, p, name), "reject malformed or duplicate patch control");
    }
}

void automation() {
    Instrument a;
    a.prepare(48000);
    for (int i = 0; i < parameterCount; ++i) {
        const int channel = i % 16;
        const auto key = static_cast<P>(i);
        const auto initial = a.patch()[key];
        a.cc(channel, 99, 83);
        a.cc(channel, 98, i);
        a.cc((channel + 1) % 16, 6, 57);
        a.cc(channel, 38, 60);
        check(a.patch()[key] == initial, "isolated NRPN selection, LSB requires data entry");
        a.cc(channel, 6, 48);
        a.cc(channel, 38, 113);
        Patch expected;
        expected.set(key, 6257.f / 16383);
        check(a.patch()[key] == expected[key], "high resolution edit");
        a.cc(channel, 101, 0);
        a.cc(channel, 6, 127);
        check(a.patch()[key] == expected[key], "RPN cancels NRPN");
    }
    a.cc(0, 99, 83);
    a.cc(0, 98, static_cast<int>(P::Lookback));
    a.cc(0, 6, 45);
    check(a.patch()[P::Lookback] == 45 / 127.f, "coarse data entry");
    a.cc(0, 121, 0);
    a.cc(0, 38, 1);
    check(a.patch()[P::Lookback] == 45 / 127.f, "controller reset clears data entry");
    a.cc(0, 7, 0);
    a.setPatch(factory()[0].patch);
    a.cc(0, 99, 83);
    a.cc(0, 98, static_cast<int>(P::Master));
    a.cc(0, 6, 127);
    a.cc(0, 38, 127);
    a.cc(0, 10, 64);
    check(a.patch()[P::Master] == 1.f && a.patch()[P::Pan] == .5f,
          "CC7 independent of master automation, exact CC10 centre");
    Audio audio(4096);
    a.noteOn(0, 60, .7f);
    a.render(audio.l.data(), audio.r.data(), 4096);
    check(audio.peak() == 0, "volume remains muted through patch recall and master automation");
    a.cc(0, 7, 127);
    a.render(audio.l.data(), audio.r.data(), 4096);
    check(audio.peak() > .001f, "volume recovers without retrigger");
}

void dormancy() {
    constexpr int rate = 32000;
    Instrument a, b;
    a.prepare(rate);
    b.prepare(rate);
    a.setTempo(120);
    b.setTempo(120);
    auto p = factory()[30].patch;
    p[P::Echo] = p[P::Reverb] = 0;
    p[P::Fall] = 0.f;
    a.setPatch(p);
    b.setPatch(p);
    Audio rest(5 * rate + 3711);
    check(a.idle(), "new instances skip silent work");
    a.render(rest.l.data(), rest.r.data(), rest.l.size());
    check(a.idle() && rest.peak() == 0, "silent preroll");
    b.sync(2. * rest.l.size() / rate);
    for (auto* inst : {&a, &b})
        inst->noteOn(1, 55, .8f);
    Audio x(14000), y(14000);
    a.render(x.l.data(), x.r.data(), 14000);
    b.render(y.l.data(), y.r.data(), 14000);
    check(x == y && !a.idle() && x.peak() > .001f, "clock advances while silent");
    a.noteOff(1, 55);
    a.render(rest.l.data(), rest.r.data(), rest.l.size());
    check(a.idle(), "released instance suspends after tails");
    b.set(P::GrainMix, 1);
    b.cc(1, 69, 127);
    b.render(x.l.data(), x.r.data(), 14000);
    b.allNotesOff();
    b.render(rest.l.data(), rest.r.data(), rest.l.size());
    check(!b.idle() && rest.rms(4 * rate) > .001, "held grains outlive note release");
    b.cc(1, 69, 0);
    b.render(rest.l.data(), rest.r.data(), rest.l.size());
    b.render(rest.l.data(), rest.r.data(), rest.l.size());
    check(b.idle() && rest.peak() == 0, "grain release permits suspension");
}

void stress(double rate) {
    Instrument inst;
    inst.prepare(rate);
    auto p = hybrid();
    Audio a(127);
    bool safe = true;
    proto::resetTrackedAllocations();
    proto::setAllocationTracking(true);
    inst.setPatch(p);
    inst.cc(0, 64, 127);
    for (int i = 0; i < 160; ++i) {
        const int c = i % 16;
        inst.noteOn(c, (37 * i) % 128, .98f);
        inst.bend(c, i % 2 ? 1.f : -1.f);
        if (i == 40)
            inst.set(P::Legato, 1.f);
        if (i == 90)
            inst.set(P::Priority, .5f);
        inst.set(P::Resonance, 1);
        inst.set(P::Drive, (i % 32) / 31.f);
        inst.set(P::Size, (i % 16) / 15.f);
        inst.set(P::Sweep, (i % 25) / 24.f);
        inst.set(P::Bend, 1.f);
        inst.render(a.l.data(), a.r.data(), 127);
        safe &= a.peak() < 1.f;
    }
    inst.allNotesOff();
    inst.reset();
    proto::setAllocationTracking(false);
    check(safe, "stress finite and bounded");
#ifndef FILM_PROTOTYPE_NO_ALLOC_HOOKS
    check(proto::trackedAllocations() == 0, "no allocation during events, steals, controls, FX or reset");
#endif
}
} // namespace

int main() {
    menus();
    repeatability();
    isolated();
    controllers();
    legato();
    exchange();
    acoustic();
    hammerContact();
    layeredPedal();
    bowLift();
    modalBend();
    cabinet();
    woundStrings();
    registerDamping();
    sectionTakes();
    surfaceStrikes();
    pluckRates();
    fingerContact();
    movingStringDelay();
    automation();
    dormancy();
    stress(44100);
    stress(96000);
    std::printf("Strata: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
