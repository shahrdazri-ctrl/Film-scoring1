#include "core/alloc_tracker.h"
#include "core/engine.h"
#include "core/fdn16.h"
#include "core/felt_piano.h"
#include "core/modal_bank.h"
#include "core/percussion.h"
#include "core/plucked_string.h"
#include "core/preset.h"
#include "core/test_tone_voice.h"
#include "core/tuning.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace proto;

int gPassed = 0;
int gFailed = 0;

void check(bool condition, const std::string& name) {
    if (condition) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cout << "  FAIL: " << name << "\n";
    }
}

uint64_t framesAt(double sampleRate, double seconds) {
    return static_cast<uint64_t>(std::llround(seconds * sampleRate));
}

void renderEngineToVectors(PrototypeEngine& engine, uint64_t totalFrames, int buffer,
                           std::vector<float>& left, std::vector<float>& right) {
    left.assign(static_cast<size_t>(totalFrames), 0.0f);
    right.assign(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> blockL(static_cast<size_t>(buffer), 0.0f);
    std::vector<float> blockR(static_cast<size_t>(buffer), 0.0f);
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(buffer), totalFrames - pos));
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), n);
        std::copy_n(blockL.data(), n, left.data() + static_cast<size_t>(pos));
        std::copy_n(blockR.data(), n, right.data() + static_cast<size_t>(pos));
        pos += static_cast<uint64_t>(n);
    }
}

size_t countNonFinite(const std::vector<float>& left, const std::vector<float>& right) {
    size_t count = 0;
    for (float v : left) {
        if (!std::isfinite(v)) {
            ++count;
        }
    }
    for (float v : right) {
        if (!std::isfinite(v)) {
            ++count;
        }
    }
    return count;
}

double peakBoth(const std::vector<float>& left, const std::vector<float>& right) {
    double peak = 0.0;
    for (size_t i = 0; i < left.size(); ++i) {
        peak = std::max(peak, static_cast<double>(std::fabs(left[i])));
        peak = std::max(peak, static_cast<double>(std::fabs(right[i])));
    }
    return peak;
}

double measureModalT60(double frequencyHz, double targetT60, double sampleRate) {
    ModalBank bank;
    ModeSpec spec{frequencyHz, 0.5, targetT60};
    bank.configure(&spec, 1, sampleRate, 1.0f);
    bank.trigger(1.0);
    const uint64_t total = framesAt(sampleRate, 2.4);
    const uint64_t t1a = framesAt(sampleRate, 0.15);
    const uint64_t t1b = framesAt(sampleRate, 0.35);
    const uint64_t t2a = framesAt(sampleRate, 1.05);
    const uint64_t t2b = framesAt(sampleRate, 1.25);
    double e1 = 0.0;
    double e2 = 0.0;
    for (uint64_t n = 0; n < total; ++n) {
        const float s = bank.processSample();
        const double sq = static_cast<double>(s) * s;
        if (n >= t1a && n < t1b) {
            e1 += sq;
        }
        if (n >= t2a && n < t2b) {
            e2 += sq;
        }
    }
    const double t1 = 0.25;
    const double t2 = 1.15;
    if (e1 <= 0.0 || e2 <= 0.0) {
        return 0.0;
    }
    return 2.0 * kLn10 * 3.0 * (t2 - t1) / std::log(e1 / e2);
}

double measureSineZeroCrossHz(double frequencyHz, double sampleRate) {
    ModalBank bank;
    ModeSpec spec{frequencyHz, 0.5, 4.0};
    bank.configure(&spec, 1, sampleRate, 1.0f);
    bank.trigger(1.0);
    const uint64_t total = framesAt(sampleRate, 2.0);
    float prev = bank.processSample();
    uint64_t prevIndex = 0;
    bool haveFirst = false;
    double firstTime = 0.0;
    double lastTime = 0.0;
    int cycles = 0;
    const uint64_t skip = framesAt(sampleRate, 0.05);
    for (uint64_t n = 1; n < total; ++n) {
        const float cur = bank.processSample();
        if (prev < 0.0f && cur >= 0.0f) {
            const double frac = static_cast<double>(-prev) / (static_cast<double>(cur) - prev);
            const double time = (static_cast<double>(prevIndex) + frac) / sampleRate;
            if (n >= skip) {
                if (!haveFirst) {
                    haveFirst = true;
                    firstTime = time;
                } else {
                    ++cycles;
                    lastTime = time;
                }
            }
        }
        prev = cur;
        prevIndex = n;
    }
    if (!haveFirst || cycles <= 0) {
        return 0.0;
    }
    return static_cast<double>(cycles) / (lastTime - firstTime);
}

void testModalBank() {
    std::cout << "ModalBank\n";
    const double t60_55 = measureModalT60(55.0, 1.5, 48000.0);
    const double t60_440 = measureModalT60(440.0, 1.5, 48000.0);
    const double t60_3520 = measureModalT60(3520.0, 1.5, 48000.0);
    const double t60_7040 = measureModalT60(7040.0, 1.5, 96000.0);
    check(std::fabs(t60_55 - 1.5) / 1.5 < 0.05, "T60 55 Hz within 5%");
    check(std::fabs(t60_440 - 1.5) / 1.5 < 0.05, "T60 440 Hz within 5%");
    check(std::fabs(t60_3520 - 1.5) / 1.5 < 0.05, "T60 3520 Hz within 5%");
    check(std::fabs(t60_7040 - 1.5) / 1.5 < 0.05, "T60 7040 Hz at 96k within 5%");
    check(std::fabs(t60_55 - 1.5) / 1.5 < 0.02 && std::fabs(t60_440 - 1.5) / 1.5 < 0.02,
          "T60 is within 1% for core frequencies");

    const double hz440 = measureSineZeroCrossHz(440.0, 48000.0);
    const double hz32 = measureSineZeroCrossHz(midiToHz(24.0), 48000.0);
    const double hz96 = measureSineZeroCrossHz(midiToHz(96.0), 44100.0);
    check(hz440 > 0.0 && std::fabs(centsBetween(hz440, 440.0)) < 0.5, "440 Hz modal tuning within 0.5 cent");
    check(hz32 > 0.0 && std::fabs(centsBetween(hz32, midiToHz(24.0))) < 0.5, "C1 modal tuning within 0.5 cent");
    check(hz96 > 0.0 && std::fabs(centsBetween(hz96, midiToHz(96.0))) < 0.5, "C7 modal tuning at 44.1k within 0.5 cent");

    ModalBank bank;
    ModeSpec specs[4] = {{100.0, 0.5, 1.0}, {24000.0, 0.5, 1.0}, {22080.0, 0.5, 1.0}, {-5.0, 0.5, 1.0}};
    const int count = bank.configure(specs, 4, 48000.0, 1.0f);
    check(count == 1, "modes at or above 0.45*sr are rejected");
    check(bank.rejectedModeCount() == 3, "rejected mode counter");

    ModalBank single;
    ModeSpec one{1000.0, 0.5, 1.0};
    single.configure(&one, 1, 48000.0, 1.0f);
    single.trigger(1.0);
    const float y0 = single.processSample();
    const float y1 = single.processSample();
    check(std::fabs(y0) < 1.0e-6f && y1 > 0.0f, "modal trigger starts at zero phase and positive slope");
    const float expectedY1 = 0.5f * static_cast<float>(std::pow(10.0, -3.0 / (1.0 * 48000.0)) *
                                                       std::sin(kTwoPi * 1000.0 / 48000.0));
    check(std::fabs(y1 - expectedY1) < 2.0e-6f, "modal first sample equals A*r*sin(w)");
}

void testFeltPiano() {
    std::cout << "FeltPiano\n";
    FeltPianoInstrument instrument(48000.0, 8, FeltPianoParams{});
    const int slot = instrument.noteOn(1, 60, 0.8f);
    check(slot >= 0 && instrument.activeVoiceCount() == 1, "piano note-on activates one voice");

    std::vector<float> left(4096, 0.0f);
    std::vector<float> right(4096, 0.0f);
    instrument.addSamples(left.data(), right.data(), 4096);
    check(countNonFinite(left, right) == 0 && peakBoth(left, right) > 1.0e-4, "piano produces finite sound");
    check(std::fabs(left[0]) < 1.0e-7f && std::isfinite(right[0]), "piano starts near zero");

    check(instrument.noteOff(1) == 1, "piano note-off releases matching voice");
    for (int i = 0; i < 20; ++i) {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        instrument.addSamples(left.data(), right.data(), 4096);
    }
    check(instrument.activeVoiceCount() == 0, "released piano voice frees after damper");
    check(countNonFinite(left, right) == 0, "piano release output finite");

    // All 24–48 modes must stay below Nyquist across the note range.
    const int pitches[4] = {24, 60, 96, 120};
    bool finiteAll = true;
    for (int midi : pitches) {
        FeltPianoInstrument test(48000.0, 4, FeltPianoParams{48, 0.72f, true, 0.35f, 0.5f});
        test.noteOn(1, midi, 0.8f);
        std::vector<float> l(2048, 0.0f);
        std::vector<float> r(2048, 0.0f);
        test.addSamples(l.data(), r.data(), 2048);
        finiteAll = finiteAll && countNonFinite(l, r) == 0 && peakBoth(l, r) > 0.0;
    }
    check(finiteAll, "48-mode piano finite at C1, C4, C7, C9");
    const double c1T60 = FeltPianoVoice::fundamentalT60Design(24);
    const double c4T60 = FeltPianoVoice::fundamentalT60Design(60);
    const double c7T60 = FeltPianoVoice::fundamentalT60Design(96);
    check(c1T60 > c4T60 && c4T60 > c7T60 && c1T60 <= 8.0 && c7T60 >= 1.0, "piano T60 falls with pitch");
}

void testPercussionAndPluckBasics() {
    std::cout << "Percussion and pluck\n";
    {
        MalletInstrument mallet(48000.0, 8, MalletParams{});
        mallet.noteOn(1, 72, 0.8f);
        std::vector<float> l(2048, 0.0f);
        std::vector<float> r(2048, 0.0f);
        mallet.addSamples(l.data(), r.data(), 2048);
        check(countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-4, "mallet produces finite sound");
        check(mallet.noteOff(1) == 1, "mallet note-off");
        for (int i = 0; i < 14; ++i) {
            mallet.addSamples(l.data(), r.data(), 2048);
        }
        check(mallet.activeVoiceCount() == 0, "mallet voice frees after release");
    }
    {
        MembraneInstrument membrane(48000.0, 8, MembraneParams{});
        membrane.noteOn(1, 48, 0.8f);
        std::vector<float> l(2048, 0.0f);
        std::vector<float> r(2048, 0.0f);
        membrane.addSamples(l.data(), r.data(), 2048);
        check(countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-4, "membrane produces finite sound");
        check(membrane.noteOff(1) == 1, "membrane note-off");
        for (int i = 0; i < 12; ++i) {
            membrane.addSamples(l.data(), r.data(), 2048);
        }
        check(membrane.activeVoiceCount() == 0, "membrane voice frees after release");
    }
    {
        PluckedStringInstrument pluck(48000.0, 8, PluckedStringParams{});
        pluck.noteOn(1, 57, 0.8f);
        std::vector<float> l(2048, 0.0f);
        std::vector<float> r(2048, 0.0f);
        pluck.addSamples(l.data(), r.data(), 2048);
        check(countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-4, "pluck produces finite sound");
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        pluck.addSamples(l.data(), r.data(), 2048);
        check(countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-4, "pluck rings after excitation");
        check(pluck.noteOff(1) == 1, "pluck note-off");
        std::vector<float> bigL(8192, 0.0f);
        std::vector<float> bigR(8192, 0.0f);
        for (int i = 0; i < 4; ++i) {
            pluck.addSamples(bigL.data(), bigR.data(), 8192);
        }
        check(pluck.activeVoiceCount() == 0, "pluck voice frees after release");
    }
}

void testRealismFeatures() {
    std::cout << "Realism features\n";
    {
        BodyResonator body;
        body.prepare(48000.0);
        const BodyResonanceSpec specs[5] = {
            {200.0, 2.0, 0.5f},
            {30000.0, 1.0, 0.5f},
            {400.0, 0.0, 0.5f},
            {800.0, 1.5, 0.3f},
            {900.0, 1.0, 0.3f},
        };
        body.configure(specs, 5, 0.2f);
        check(body.bandCount() == 2, "body resonator skips invalid bands and clamps to four");
        const BodyResonanceSpec extra[6] = {
            {-10.0, 1.0, 0.5f}, {30000.0, 1.0, 0.5f}, {400.0, 0.0, 0.5f},
            {500.0, 1.0, std::numeric_limits<float>::quiet_NaN()}, {200.0, 2.0, 0.5f}, {800.0, 1.5, 0.3f},
        };
        body.configure(extra, 4, 0.2f);
        const int badAccepted = body.bandCount();
        body.configure(extra + 4, 2, 0.2f);
        check(badAccepted == 0 && body.bandCount() == 2,
              "body resonator rejects negative, out-of-band, zero-Q and NaN bands");
        bool finite = true;
        float prev = 0.0f;
        for (int i = 0; i < 2000; ++i) {
            const float x = (i == 0) ? 1.0f : 0.0f;
            prev = body.process(x);
            finite = finite && std::isfinite(prev);
        }
        check(finite, "body resonator impulse response finite");
        body.reset();
        const float afterReset = body.process(0.0f);
        const float afterReset2 = body.process(0.0f);
        check(std::fabs(afterReset) < 1.0e-9f && std::fabs(afterReset2) < 1.0e-9f,
              "body resonator reset clears filter state");
        const BodyResonanceSpec drySpec{200.0, 2.0, 0.5f};
        body.configure(&drySpec, 1, 0.0f);
        check(body.process(0.37f) == 0.37f, "body resonator with zero mix is transparent");
        body.configure(nullptr, 0, 0.5f);
        check(body.bandCount() == 0 && body.process(0.25f) == 0.25f,
              "body resonator empty config passes input through");
    }
    {
        FeltPianoVoice voice;
        voice.prepare(48000.0);
        FeltPianoParams params{};
        voice.start(1, 60, 0.8f, params);
        check(voice.mainModeCount() == 32 && voice.twinModeCount() == 8,
              "full piano builds 32 main partials plus 8 unison twins");
        std::vector<float> l(static_cast<size_t>(framesAt(48000.0, 0.25)), 0.0f);
        std::vector<float> r(l.size(), 0.0f);
        for (size_t pos = 0; pos < l.size(); pos += 256) {
            voice.addSamples(l.data() + pos, r.data() + pos,
                             static_cast<int>(std::min<size_t>(256, l.size() - pos)));
        }
        double sideEnergy = 0.0;
        for (size_t i = 0; i < l.size(); ++i) {
            const double side = 0.5 * (static_cast<double>(l[i]) - static_cast<double>(r[i]));
            sideEnergy += side * side;
        }
        check(sideEnergy > 1.0e-8, "piano unison twins and pan produce stereo width");
        FeltPianoParams probe{};
        probe.modes = 1;
        probe.hammerNoise = false;
        voice.start(2, 60, 0.8f, probe);
        check(voice.mainModeCount() == 1 && voice.twinModeCount() == 0,
              "single-mode piano probes stay single-mode with no twins");
    }
    {
        MalletVoice soft;
        MalletVoice hard;
        soft.prepare(48000.0);
        hard.prepare(48000.0);
        MalletParams p{};
        p.hardness = 0.15f;
        soft.start(1, 60, 0.9f, p);
        p.hardness = 0.95f;
        hard.start(2, 60, 0.9f, p);
        check(soft.modalModeCount() == 18 && hard.modalModeCount() == 18,
              "mallet uses all 18 partial/doublet modes at C4");
        std::vector<float> ls(2048, 0.0f), rs(2048, 0.0f), lh(2048, 0.0f), rh(2048, 0.0f);
        soft.addSamples(ls.data(), rs.data(), 2048);
        hard.addSamples(lh.data(), rh.data(), 2048);
        check(countNonFinite(ls, rs) == 0 && countNonFinite(lh, rh) == 0 &&
                  peakBoth(ls, rs) > 0.0 && peakBoth(lh, rh) > 0.0,
              "soft and hard mallet voices are finite and audible");
        double softDelta = 0.0;
        double hardDelta = 0.0;
        double softEnergy = 0.0;
        double hardEnergy = 0.0;
        for (int i = 1; i < 2048; ++i) {
            softDelta += std::fabs(ls[i] - ls[i - 1]) + std::fabs(rs[i] - rs[i - 1]);
            hardDelta += std::fabs(lh[i] - lh[i - 1]) + std::fabs(rh[i] - rh[i - 1]);
            softEnergy += ls[i] * ls[i] + rs[i] * rs[i];
            hardEnergy += lh[i] * lh[i] + rh[i] * rh[i];
        }
        const double softBrightness = softDelta / std::sqrt(std::max(softEnergy, 1.0e-18));
        const double hardBrightness = hardDelta / std::sqrt(std::max(hardEnergy, 1.0e-18));
        check(hardBrightness > softBrightness * 1.15,
              "hard mallet produces a brighter strike than a soft mallet");
    }
    {
        MembraneVoice voice;
        voice.prepare(48000.0);
        MembraneParams params{};
        voice.start(1, 48, 0.8f, params);
        check(voice.modalModeCount() == 24, "membrane builds 16 modes plus 8 split doublets");
        check(voice.pitchGlideActive(), "membrane tension glide active at note start");
        const double target = voice.targetPitchRatio();
        check(voice.modalPitchRatio() > target, "membrane modal bank starts sharp of target");
        const int total = static_cast<int>(framesAt(48000.0, 0.090));
        std::vector<float> l(static_cast<size_t>(total), 0.0f), r(static_cast<size_t>(total), 0.0f);
        for (int pos = 0; pos < total; pos += 128) {
            voice.addSamples(l.data() + pos, r.data() + pos, std::min(128, total - pos));
        }
        check(!voice.pitchGlideActive(), "membrane tension glide ends after 50 ms");
        check(std::fabs(voice.modalPitchRatio() - target) < 1.0e-12,
              "membrane modal bank settles at exact tuned pitch");
        check(countNonFinite(l, r) == 0 && peakBoth(l, r) > 0.0, "gliding membrane output finite");
        voice.setPitchRatio(1.01);
        check(std::fabs(voice.modalPitchRatio() - 1.01) < 1.0e-12 &&
                  std::fabs(voice.targetPitchRatio() - 1.01) < 1.0e-12,
              "membrane live retune updates modal bank and target");
    }
    {
        PluckedStringVoice voice;
        voice.prepare(48000.0);
        PluckedStringParams params{};
        voice.start(1, 60, 0.7f, params);
        check(voice.tensionGlideActive(), "pluck tension glide active at note start");
        float earlyL[64] = {};
        float earlyR[64] = {};
        voice.addSamples(earlyL, earlyR, 64);
        double earlyPeak = 0.0;
        for (int i = 0; i < 64; ++i) {
            earlyPeak = std::max(earlyPeak, static_cast<double>(std::fabs(earlyL[i])));
        }
        check(earlyPeak > 1.0e-5, "pluck direct pick/finger transient sounds before first loop period");
        std::vector<float> l(static_cast<size_t>(framesAt(48000.0, 0.070)), 0.0f);
        std::vector<float> r(l.size(), 0.0f);
        for (size_t pos = 0; pos < l.size(); pos += 256) {
            voice.addSamples(l.data() + pos, r.data() + pos,
                             static_cast<int>(std::min<size_t>(256, l.size() - pos)));
        }
        check(!voice.tensionGlideActive(), "pluck tension glide ends after 50 ms");
        voice.start(2, 60, 0.7f, params);
        voice.setPitchRatio(1.012);
        check(!voice.tensionGlideActive() && std::fabs(voice.targetPitchRatio() - 1.012) < 1.0e-9,
              "pluck live retune cancels the attack glide");

        voice.startCleanPathProbe(440.0, 0.25, 2.0, params);
        check(voice.isCleanPathProbe() && !voice.tensionGlideActive(),
              "plucked-string clean-path probe bypasses tension glide");
        std::vector<float> cl(4800, 0.0f), cr(4800, 0.0f);
        voice.addSamples(cl.data(), cr.data(), 4800);
        bool identical = true;
        for (int i = 0; i < 4800; ++i) {
            identical = identical && (cl[i] == cr[i]);
        }
        check(countNonFinite(cl, cr) == 0 && peakBoth(cl, cr) > 0.05 && identical,
              "clean-path probe stays dual-mono and finite");
    }
    {
        FeltPianoVoice silent;
        silent.prepare(48000.0);
        FeltPianoParams params;
        params.outputLevel = 0.0f;
        params.hammerNoise = false;
        silent.start(1, 60, 0.9f, params);
        std::vector<float> l(2400, 0.0f), r(2400, 0.0f);
        silent.addSamples(l.data(), r.data(), 1200);
        silent.release();
        silent.addSamples(l.data() + 1200, r.data() + 1200, 1200);
        check(peakBoth(l, r) == 0.0,
              "piano with outputLevel 0 and hammerNoise off emits no hammer or release noise");
    }
}

void testPluckLoopStability() {
    std::cout << "Pluck waveguide stability\n";
    const double rates[4] = {44100.0, 48000.0, 96000.0, 192000.0};
    const PluckedStringParams variants[3] = {
        PluckedStringParams{0.55f, 0.21f, 1.0f, 0.55f},
        PluckedStringParams{1.0f, 0.5f, 2.0f, 0.55f},
        PluckedStringParams{0.0f, 0.05f, 0.25f, 0.55f},
    };
    bool gainsBounded = true;
    bool gainBelowClamp = true;
    bool delaysBounded = true;
    bool finite = true;
    bool peakBounded = true;
    double worstPeak = 0.0;
    int cases = 0;
    PluckedStringVoice voice;
    for (double sr : rates) {
        voice.prepare(sr);
        for (int v = 0; v < 3; ++v) {
            for (int midi = 0; midi <= 127; ++midi) {
                voice.start(static_cast<uint64_t>(midi + 1), midi, 0.85f, variants[v]);
                const double g = voice.loopGain();
                const double d = voice.loopDelaySamples();
                gainsBounded = gainsBounded && (g > 0.5) && (g < 1.0);
                gainBelowClamp = gainBelowClamp && (g < 0.9999);
                delaysBounded = delaysBounded && (d >= 1.0) && (d < static_cast<double>(voice.bufferSize() - 2));
                float l[512] = {};
                float r[512] = {};
                voice.addSamples(l, r, 512);
                for (int i = 0; i < 512; ++i) {
                    finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
                    worstPeak = std::max(worstPeak, static_cast<double>(std::fabs(l[i])));
                    worstPeak = std::max(worstPeak, static_cast<double>(std::fabs(r[i])));
                }
                ++cases;
            }
        }
    }
    peakBounded = worstPeak < 10.0;
    check(cases == 4 * 3 * 128, "pluck loop stress case count");
    check(gainsBounded, "pluck loop gain strictly below 1 for MIDI 0-127");
    check(gainBelowClamp, "pluck loop gain meets design below safety clamp for MIDI 0-127");
    check(delaysBounded, "pluck delay bounded inside ring buffer");
    check(finite, "pluck loop stress output finite");
    check(peakBounded, "pluck loop stress does not run away");
}

void testPolyInstrument() {
    std::cout << "PolyInstrument\n";
    {
        FeltPianoInstrument inst(48000.0, 4, FeltPianoParams{});
        const int s0 = inst.noteOn(1, 60, 0.9f);
        const int s1 = inst.noteOn(2, 62, 0.3f);
        const int s2 = inst.noteOn(3, 64, 0.7f);
        const int s3 = inst.noteOn(4, 65, 0.5f);
        check(s0 != s1 && s1 != s2 && s2 != s3, "distinct slots allocated");

        std::vector<float> l(1024, 0.0f);
        std::vector<float> r(1024, 0.0f);
        inst.addSamples(l.data(), r.data(), 1024);
        const int s4 = inst.noteOn(5, 67, 0.8f);
        check(s4 == s1 && inst.lastStolenSlot() == s1, "quietest held voice is stolen first");
        check(inst.stealCount() == 1 && inst.activeVoiceCount() == 4, "steal keeps voice count fixed");

        check(inst.noteOff(3) == 1, "note-off releases one voice");
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        inst.addSamples(l.data(), r.data(), 256);
        const int s5 = inst.noteOn(6, 69, 0.4f);
        check(s5 == s2 && inst.lastStolenSlot() == s2, "released voice is stolen before held voices");

        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        for (int i = 0; i < 6; ++i) {
            inst.addSamples(l.data(), r.data(), 1024);
        }
        check(inst.activeGhostCount() == 0, "ghost fade completes within 5 ms");
        check(countNonFinite(l, r) == 0 && peakBoth(l, r) > 0.0, "ghost fade keeps output finite");
    }
    {
        FeltPianoInstrument inst(48000.0, 4, FeltPianoParams{});
        inst.noteOn(10, 60, 0.8f);
        inst.noteOn(11, 60, 0.7f);
        check(inst.activeVoiceCount() == 2, "repeated same note uses a separate voice");
        check(inst.noteOff(10) == 1, "first note-off releases one same-note voice");
        std::vector<float> l(5120, 0.0f);
        std::vector<float> r(5120, 0.0f);
        for (int i = 0; i < 44; ++i) {
            inst.addSamples(l.data(), r.data(), 512);
        }
        check(inst.activeVoiceCount() == 1, "overlapping same note survives first release");
        check(inst.noteOff(11) == 1, "second note-off releases the other voice");
        for (int i = 0; i < 44; ++i) {
            inst.addSamples(l.data(), r.data(), 512);
        }
        check(inst.activeVoiceCount() == 0, "both same-note voices eventually free");
    }
}

void testReverb() {
    std::cout << "FdnReverb16\n";
    const ReverbConfig configs[3] = {makeRoomConfig(), makePlateConfig(), makeHallConfig()};
    const char* names[3] = {"room", "plate", "hall"};
    bool gainsOk = true;
    bool delaysUnique = true;
    bool dryZero = true;
    bool impulseFinite = true;
    bool stereoDifferent = true;
    for (int c = 0; c < 3; ++c) {
        FdnReverb16 reverb;
        reverb.prepare(48000.0);
        reverb.setConfig(configs[c]);
        for (int i = 0; i < 16; ++i) {
            const double g = reverb.lineT60Gain(i);
            gainsOk = gainsOk && (g > 0.0) && (g < 1.0);
            for (int j = 0; j < i; ++j) {
                delaysUnique = delaysUnique &&
                               (std::fabs(reverb.lineBaseDelaySamples(i) - reverb.lineBaseDelaySamples(j)) > 10.0);
            }
        }
        std::vector<float> zero(4800, 0.0f);
        std::vector<float> wetL(4800, 0.0f);
        std::vector<float> wetR(4800, 0.0f);
        reverb.addSamples(zero.data(), zero.data(), wetL.data(), wetR.data(), 4800);
        dryZero = dryZero && peakBoth(wetL, wetR) == 0.0;

        reverb.reset();
        const int frames = 48000;
        std::vector<float> inL(static_cast<size_t>(frames), 0.0f);
        std::vector<float> inR(static_cast<size_t>(frames), 0.0f);
        std::vector<float> outL(static_cast<size_t>(frames), 0.0f);
        std::vector<float> outR(static_cast<size_t>(frames), 0.0f);
        inL[0] = 1.0f;
        inR[0] = 1.0f;
        reverb.addSamples(inL.data(), inR.data(), outL.data(), outR.data(), frames);
        impulseFinite = impulseFinite && reverb.isStateFinite() && countNonFinite(outL, outR) == 0;
        double diff = 0.0;
        for (int i = 0; i < frames; ++i) {
            diff += std::fabs(static_cast<double>(outL[static_cast<size_t>(i)] - outR[static_cast<size_t>(i)]));
        }
        stereoDifferent = stereoDifferent && diff > 1.0e-3 && peakBoth(outL, outR) > 1.0e-3;
        (void)names[c];
    }
    check(gainsOk, "all FDN line gains are below 1");
    check(delaysUnique, "all 16 base delay lengths are distinct");
    check(dryZero, "FDN output is exactly zero with zero input");
    check(impulseFinite, "FDN impulse response finite for Room/Plate/Hall");
    check(stereoDifferent, "FDN stereo outputs differ");

    // Long tail: Hall impulse should fall below -100 dBFS well before 8 s.
    {
        FdnReverb16 reverb;
        reverb.prepare(48000.0);
        reverb.setConfig(makeHallConfig());
        const int frames = 8 * 48000;
        std::vector<float> inL(static_cast<size_t>(frames), 0.0f);
        std::vector<float> inR(static_cast<size_t>(frames), 0.0f);
        std::vector<float> outL(static_cast<size_t>(frames), 0.0f);
        std::vector<float> outR(static_cast<size_t>(frames), 0.0f);
        inL[0] = 1.0f;
        inR[0] = 1.0f;
        reverb.addSamples(inL.data(), inR.data(), outL.data(), outR.data(), frames);
        float tailPeak = 0.0f;
        for (int i = frames - 4800; i < frames; ++i) {
            tailPeak = std::max(tailPeak, std::fabs(outL[static_cast<size_t>(i)]));
            tailPeak = std::max(tailPeak, std::fabs(outR[static_cast<size_t>(i)]));
        }
        check(std::isfinite(tailPeak) && tailPeak < 1.0e-5f, "Hall tail after 8 s is below -100 dBFS");
    }

    // Extreme but legal configuration remains finite and bounded.
    {
        ReverbConfig extreme = makeHallConfig();
        extreme.rt60 = 20.0f;
        extreme.size = 1.35f;
        extreme.diffusion = 0.9f;
        extreme.modulationDepthMs = 1.0f;
        extreme.inputGain = 2.0f;
        FdnReverb16 reverb;
        reverb.prepare(48000.0);
        reverb.setConfig(extreme);
        bool gainsOkExtreme = true;
        for (int i = 0; i < 16; ++i) {
            gainsOkExtreme = gainsOkExtreme && reverb.lineT60Gain(i) < 1.0;
        }
        const int frames = 96000;
        std::vector<float> inL(static_cast<size_t>(frames), 0.0f);
        std::vector<float> inR(static_cast<size_t>(frames), 0.0f);
        std::vector<float> outL(static_cast<size_t>(frames), 0.0f);
        std::vector<float> outR(static_cast<size_t>(frames), 0.0f);
        inL[0] = 1.0f;
        inR[0] = 1.0f;
        reverb.addSamples(inL.data(), inR.data(), outL.data(), outR.data(), frames);
        check(gainsOkExtreme && reverb.isStateFinite() && countNonFinite(outL, outR) == 0 &&
                  peakBoth(outL, outR) < 10.0,
              "extreme FDN config stays finite and bounded");
    }
}

EngineConfig smallEngineConfig(double sampleRate) {
    EngineConfig cfg;
    cfg.sampleRate = sampleRate;
    cfg.pianoVoices = 12;
    cfg.malletVoices = 8;
    cfg.membraneVoices = 8;
    cfg.pluckVoices = 8;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.25f;
    cfg.reverb = makeHallConfig();
    return cfg;
}

void scheduleSmallDenseScore(PrototypeEngine& engine, double sampleRate) {
    SplitMix64 rng(0x123456789ABCDEF0ULL);
    const uint64_t span = framesAt(sampleRate, 0.45);
    for (int i = 0; i < 28; ++i) {
        const uint64_t start = rng.next() % span;
        const int lane = i % kLaneCount;
        int midi = 40 + static_cast<int>(rng.next() % 30);
        if (lane == kLanePluck) {
            midi = 40 + static_cast<int>(rng.next() % 24);
        }
        const float vel = 0.3f + 0.6f * rng.unipolar();
        const double dur = 0.08 + 0.35 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, lane, midi, vel, framesAt(sampleRate, dur));
    }
}

void testEngineDeterminismAndRates() {
    std::cout << "Engine determinism and sample rates\n";
    {
        PrototypeEngine engine(smallEngineConfig(48000.0));
        scheduleSmallDenseScore(engine, 48000.0);
        const uint64_t totalFrames = framesAt(48000.0, 1.0);
        std::vector<float> refL;
        std::vector<float> refR;
        renderEngineToVectors(engine, totalFrames, 128, refL, refR);
        check(countNonFinite(refL, refR) == 0 && peakBoth(refL, refR) > 1.0e-4, "mixed engine produces sound");

        PrototypeEngine engineB(smallEngineConfig(48000.0));
        scheduleSmallDenseScore(engineB, 48000.0);
        std::vector<float> otherL;
        std::vector<float> otherR;
        renderEngineToVectors(engineB, totalFrames, 128, otherL, otherR);
        check(std::memcmp(refL.data(), otherL.data(), refL.size() * sizeof(float)) == 0 &&
                  std::memcmp(refR.data(), otherR.data(), refR.size() * sizeof(float)) == 0,
              "two engine instances render bit-identical output");

        const int buffers[7] = {1, 7, 64, 256, 512, 1024, 4096};
        bool allExact = true;
        for (int buffer : buffers) {
            engine.reset();
            std::vector<float> l;
            std::vector<float> r;
            renderEngineToVectors(engine, totalFrames, buffer, l, r);
            allExact = allExact && (std::memcmp(refL.data(), l.data(), refL.size() * sizeof(float)) == 0) &&
                       (std::memcmp(refR.data(), r.data(), refR.size() * sizeof(float)) == 0);
        }
        check(allExact, "output is bit-identical across buffers 1,7,64,256,512,1024,4096");
    }
    {
        const double rates[4] = {44100.0, 48000.0, 96000.0, 192000.0};
        bool ok = true;
        for (double sr : rates) {
            PrototypeEngine engine(smallEngineConfig(sr));
            scheduleSmallDenseScore(engine, sr);
            std::vector<float> l;
            std::vector<float> r;
            renderEngineToVectors(engine, framesAt(sr, 0.9), 128, l, r);
            ok = ok && countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-4 && peakBoth(l, r) < 20.0 &&
                 engine.reverb().isStateFinite();
        }
        check(ok, "engine finite at 44.1/48/96/192 kHz");
    }
    {
        // Verify that resetting keeps scheduled events and reproduces output.
        PrototypeEngine engine(smallEngineConfig(48000.0));
        scheduleSmallDenseScore(engine, 48000.0);
        const uint64_t totalFrames = framesAt(48000.0, 0.5);
        std::vector<float> aL;
        std::vector<float> aR;
        std::vector<float> bL;
        std::vector<float> bR;
        renderEngineToVectors(engine, totalFrames, 128, aL, aR);
        engine.reset();
        renderEngineToVectors(engine, totalFrames, 128, bL, bR);
        check(std::memcmp(aL.data(), bL.data(), aL.size() * sizeof(float)) == 0 &&
                  std::memcmp(aR.data(), bR.data(), aR.size() * sizeof(float)) == 0,
              "engine reset reproduces the scheduled score");
    }
}

double bandMagnitude(const std::vector<float>& x, double sampleRate, double frequencyHz,
                     size_t begin, size_t end) {
    double re = 0.0;
    double im = 0.0;
    const double count = static_cast<double>(end - begin);
    for (size_t i = begin; i < end; ++i) {
        const double win = 0.5 - 0.5 * std::cos(kTwoPi * static_cast<double>(i - begin) / (count - 1.0));
        const double phase = kTwoPi * frequencyHz * static_cast<double>(i) / sampleRate;
        re += static_cast<double>(x[i]) * win * std::cos(phase);
        im -= static_cast<double>(x[i]) * win * std::sin(phase);
    }
    return std::sqrt(re * re + im * im);
}

double measureProjectionHz(const std::vector<float>& x, double sampleRate, double expectedHz) {
    double best = expectedHz;
    double bestMag = -1.0;
    for (int pass = 0; pass < 2; ++pass) {
        const double lo = pass == 0 ? expectedHz * 0.85 : best * 0.997;
        const double hi = pass == 0 ? expectedHz * 1.15 : best * 1.003;
        const int steps = pass == 0 ? 400 : 300;
        for (int s = 0; s <= steps; ++s) {
            const double f = lo + (hi - lo) * static_cast<double>(s) / steps;
            const double mag = bandMagnitude(x, sampleRate, f, 0, x.size());
            if (mag > bestMag) {
                bestMag = mag;
                best = f;
            }
        }
    }
    return best;
}

void testPluckHighRegister() {
    std::cout << "Pluck high register\n";
    const double sr = 48000.0;
    const PluckedStringParams params{};
    const int notes[4] = {96, 100, 108, 127};
    for (int midi : notes) {
        PluckedStringVoice voice;
        voice.prepare(sr);
        voice.start(static_cast<uint64_t>(midi), midi, 0.8f, params);
        check(voice.loopGain() < 0.9999, "pluck high-note loop gain stays below safety clamp at MIDI " +
                                              std::to_string(midi));
        const size_t total = static_cast<size_t>(framesAt(sr, 2.3));
        std::vector<float> left(total, 0.0f);
        std::vector<float> right(total, 0.0f);
        for (size_t pos = 0; pos < total; pos += 256) {
            voice.addSamples(left.data() + pos, right.data() + pos,
                             static_cast<int>(std::min<size_t>(256, total - pos)));
        }
        const size_t segA = static_cast<size_t>(framesAt(sr, 0.10));
        const size_t segB = static_cast<size_t>(framesAt(sr, 0.60));
        std::vector<float> seg(left.begin() + static_cast<std::ptrdiff_t>(segA),
                               left.begin() + static_cast<std::ptrdiff_t>(segB));
        const double expected = midiToHz(static_cast<double>(midi));
        const double measured = measureProjectionHz(seg, sr, expected);
        check(std::fabs(centsBetween(measured, expected)) < 0.5,
              "pluck high-note fundamental within 0.5 cent at MIDI " + std::to_string(midi));
    }
    // C7 and E7 decay should match the loop design, not the old clamp-shortened T60.
    for (int midi : {96, 100}) {
        PluckedStringVoice voice;
        voice.prepare(sr);
        voice.start(1, midi, 0.8f, params);
        const size_t total = static_cast<size_t>(framesAt(sr, 2.3));
        std::vector<float> left(total, 0.0f);
        std::vector<float> right(total, 0.0f);
        for (size_t pos = 0; pos < total; pos += 256) {
            voice.addSamples(left.data() + pos, right.data() + pos,
                             static_cast<int>(std::min<size_t>(256, total - pos)));
        }
        const double f0 = midiToHz(static_cast<double>(midi));
        const size_t a1 = static_cast<size_t>(framesAt(sr, 0.15));
        const size_t b1 = static_cast<size_t>(framesAt(sr, 0.35));
        const size_t a2 = static_cast<size_t>(framesAt(sr, 1.05));
        const size_t b2 = static_cast<size_t>(framesAt(sr, 1.25));
        const double m1 = bandMagnitude(left, sr, f0, a1, b1);
        const double m2 = bandMagnitude(left, sr, f0, a2, b2);
        const double measuredT60 = (m1 > 0.0 && m2 > 0.0 && m1 > m2)
                                       ? 2.0 * std::log(1000.0) * 0.90 / std::log((m1 * m1) / (m2 * m2))
                                       : 0.0;
        const double designT60 = voice.fundamentalT60Design();
        check(measuredT60 > 0.0 && std::fabs(measuredT60 - designT60) / designT60 < 0.05,
              "pluck fundamental T60 within 5% of design at MIDI " + std::to_string(midi));
    }
}

void testEnginePrefilledBuffer() {
    std::cout << "Prefilled destination buffer\n";
    const double sr = 48000.0;
    const uint64_t totalFrames = framesAt(sr, 0.5);
    const int buffer = 128;

    PrototypeEngine clean(smallEngineConfig(sr));
    scheduleSmallDenseScore(clean, sr);
    std::vector<float> cleanL;
    std::vector<float> cleanR;
    renderEngineToVectors(clean, totalFrames, buffer, cleanL, cleanR);

    PrototypeEngine prefilled(smallEngineConfig(sr));
    scheduleSmallDenseScore(prefilled, sr);
    std::vector<float> mixedL(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> mixedR(static_cast<size_t>(totalFrames), 0.0f);
    for (uint64_t pos = 0; pos < totalFrames; pos += static_cast<uint64_t>(buffer)) {
        const int n = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(buffer), totalFrames - pos));
        for (int i = 0; i < n; ++i) {
            const double t = static_cast<double>(pos + static_cast<uint64_t>(i)) / sr;
            mixedL[static_cast<size_t>(pos) + static_cast<size_t>(i)] =
                static_cast<float>(0.15 * std::sin(kTwoPi * 220.0 * t) + 0.05);
            mixedR[static_cast<size_t>(pos) + static_cast<size_t>(i)] =
                static_cast<float>(0.12 * std::sin(kTwoPi * 330.0 * t) - 0.04);
        }
        prefilled.renderAdd(mixedL.data() + static_cast<size_t>(pos),
                            mixedR.data() + static_cast<size_t>(pos), n);
    }
    double maxDiff = 0.0;
    for (size_t i = 0; i < cleanL.size(); ++i) {
        const double preL = static_cast<double>(mixedL[i]) - static_cast<double>(cleanL[i]);
        const double preR = static_cast<double>(mixedR[i]) - static_cast<double>(cleanR[i]);
        const double t = static_cast<double>(i) / sr;
        const double wantL = 0.15 * std::sin(kTwoPi * 220.0 * t) + 0.05;
        const double wantR = 0.12 * std::sin(kTwoPi * 330.0 * t) - 0.04;
        maxDiff = std::max(maxDiff, std::fabs(preL - wantL));
        maxDiff = std::max(maxDiff, std::fabs(preR - wantR));
    }
    check(maxDiff < 1.0e-5, "renderAdd adds dry+wet into pre-filled destination buffers");
    check(countNonFinite(mixedL, mixedR) == 0, "pre-filled buffer render stays finite");
}

double plateauAmplitude(const std::vector<float>& x, double sampleRate, double start, double end) {
    const size_t a = static_cast<size_t>(framesAt(sampleRate, start));
    const size_t b = std::min(x.size(), static_cast<size_t>(framesAt(sampleRate, end)));
    double sum = 0.0;
    for (size_t i = a; i < b; ++i) {
        sum += static_cast<double>(x[i]) * x[i];
    }
    return b > a ? std::sqrt(2.0 * sum / static_cast<double>(b - a)) : 0.0;
}

void testMemoryAndCleanProbeTools() {
    std::cout << "Memory footprint and waveguide clean-path probe\n";
    // Fast sine approximation used by the membrane thump oscillator.
    double maxSinError = 0.0;
    for (int i = 0; i < 4096; ++i) {
        const double phase = kTwoPi * static_cast<double>(i) / 4096.0;
        maxSinError = std::max(maxSinError, std::fabs(static_cast<double>(fastSin2Pi(phase)) - std::sin(phase)));
    }
    check(maxSinError < 5.0e-6, "fastSin2Pi error below 5e-6 across [0, 2pi)");

    // Pluck ring sizing: committed capacity stays at 8192 at 48 kHz, while the
    // active logical ring shrinks with pitch and still exceeds the delay.
    {
        PluckedStringVoice voice;
        voice.prepare(48000.0);
        check(voice.maxBufferSize() == 8192, "pluck max ring capacity is 8192 at 48 kHz");
        voice.start(1, 127, 0.8f, PluckedStringParams{});
        check(voice.bufferSize() == 64 && voice.loopDelaySamples() < voice.bufferSize() - 2.0,
              "pluck MIDI 127 uses a small bounded active ring");
        voice.start(2, 60, 0.8f, PluckedStringParams{});
        check(voice.bufferSize() == 256 && voice.loopDelaySamples() < voice.bufferSize() - 2.0,
              "pluck MIDI 60 uses a bounded active ring");
    }

    // FDN stride is padded to an odd number of 64-byte blocks, not a power of two.
    {
        FdnReverb16 reverb;
        reverb.prepare(48000.0);
        reverb.setConfig(makeHallConfig());
        const int stride = reverb.lineBufferStride();
        check(stride >= 6173 && stride % 16 == 0 && (stride & (stride - 1)) != 0 && ((stride / 16) & 1) == 1,
              "FDN stride is a 64-byte multiple, non-power-of-two, odd block count");
        check(reverb.memoryBytes() < 480000, "FDN Hall buffer footprint reduced below 480 kB");

        // Custom baseDelays larger than the prepared stride must be clamped,
        // not allowed to index out of bounds.
        ReverbConfig custom = makeHallConfig();
        custom.baseDelays.fill(60000);
        custom.size = 1.35f;
        custom.modulationDepthMs = 1.0f;
        reverb.setConfig(custom);
        bool delaysFit = true;
        for (int i = 0; i < 16; ++i) {
            delaysFit = delaysFit &&
                        reverb.lineBaseDelaySamples(i) + 0.001 * 48000.0 < reverb.lineBufferStride();
        }
        std::vector<float> inL(2400, 0.0f);
        std::vector<float> inR(2400, 0.0f);
        std::vector<float> wetL(2400, 0.0f);
        std::vector<float> wetR(2400, 0.0f);
        inL[0] = 1.0f;
        inR[0] = 1.0f;
        reverb.reset();
        reverb.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), 2400);
        check(delaysFit && countNonFinite(wetL, wetR) == 0 && reverb.isStateFinite(),
              "FDN clamps custom baseDelays to the prepared stride");

        // Small base delays with maximum modulation must keep effective delay
        // at or above two samples and never read outside the line buffer.
        ReverbConfig small = makeHallConfig();
        small.baseDelays.fill(16);
        small.size = 0.2f;
        small.modulationDepthMs = 1.0f;
        reverb.setConfig(small);
        bool smallDelaySafe = true;
        for (int i = 0; i < 16; ++i) {
            smallDelaySafe = smallDelaySafe &&
                             reverb.lineBaseDelaySamples(i) - 0.001 * 48000.0 >= 2.0 - 1.0e-9;
        }
        std::vector<float> longL(96000, 0.0f);
        std::vector<float> longR(96000, 0.0f);
        std::vector<float> longWL(96000, 0.0f);
        std::vector<float> longWR(96000, 0.0f);
        longL[0] = 1.0f;
        longR[0] = 1.0f;
        reverb.reset();
        reverb.addSamples(longL.data(), longR.data(), longWL.data(), longWR.data(), 96000);
        check(smallDelaySafe && countNonFinite(longWL, longWR) == 0 && reverb.isStateFinite(),
              "FDN small base delays with maximum modulation stay in bounds");
    }

    // A custom config set before prepare() must size a bounded stride.
    {
        FdnReverb16 pre;
        ReverbConfig custom = makeHallConfig();
        custom.baseDelays.fill(60000);
        custom.size = 1.35f;
        custom.modulationDepthMs = 1.0f;
        pre.setConfig(custom);
        pre.prepare(48000.0);
        std::vector<float> inL(4800, 0.0f);
        std::vector<float> inR(4800, 0.0f);
        std::vector<float> wetL(4800, 0.0f);
        std::vector<float> wetR(4800, 0.0f);
        inL[0] = 1.0f;
        inR[0] = 1.0f;
        pre.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), 4800);
        check(pre.lineBufferStride() > 0 && pre.lineBufferStride() < 20000 &&
                  countNonFinite(wetL, wetR) == 0 && pre.isStateFinite(),
              "FDN config before prepare keeps stride bounded and output finite");
    }

    // Pluck ghost copies must not allocate after prepare().
    {
        PluckedStringInstrument instrument(48000.0, 4, PluckedStringParams{});
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        for (int i = 0; i < 4; ++i) {
            instrument.noteOn(static_cast<uint64_t>(i + 1), 48 + i, 0.8f);
            instrument.addSamples(l.data(), r.data(), 128);
        }
        resetTrackedAllocations();
        setAllocationTracking(true);
        for (int i = 0; i < 6; ++i) {
            instrument.noteOn(static_cast<uint64_t>(100 + i), 43 + (i % 8), 0.8f);
        }
        const bool noGhostOverwrite = instrument.ghostOverwriteCount() == 0 && instrument.activeGhostCount() == 6;
        instrument.addSamples(l.data(), r.data(), 128);
        for (int i = 0; i < 10; ++i) {
            instrument.noteOn(static_cast<uint64_t>(200 + i), 43 + (i % 8), 0.8f);
            instrument.addSamples(l.data(), r.data(), 128);
        }
        setAllocationTracking(false);
        check(trackedAllocations() == 0, "pluck voice stealing and ghost copies allocate nothing");
        check(noGhostOverwrite, "pluck burst of six simultaneous steals creates no ghost overwrite");
    }

    // Clean-path diagnostic probe at 1 kHz and 12 kHz: plateau near -12.04 dBFS
    // per channel, both channels identical, finite, and releases to inactive.
    for (int freq : {1000, 12000}) {
        PluckedStringVoice voice;
        voice.prepare(48000.0);
        voice.startCleanPathProbe(static_cast<double>(freq), 0.25, 1.0, PluckedStringParams{});
        const size_t total = static_cast<size_t>(framesAt(48000.0, 2.8));
        std::vector<float> left(total, 0.0f);
        std::vector<float> right(total, 0.0f);
        const size_t driveFrames = static_cast<size_t>(framesAt(48000.0, 2.3));
        voice.addSamples(left.data(), right.data(), static_cast<int>(driveFrames));
        voice.release();
        voice.addSamples(left.data() + driveFrames, right.data() + driveFrames,
                         static_cast<int>(total - driveFrames));
        const double amp = plateauAmplitude(left, 48000.0, 1.8, 2.2);
        double channelDiff = 0.0;
        for (size_t i = 0; i < driveFrames; ++i) {
            channelDiff = std::max(channelDiff, std::fabs(static_cast<double>(left[i]) - right[i]));
        }
        check(std::fabs(amp - 0.25) / 0.25 < 0.02 && channelDiff < 1.0e-7 && countNonFinite(left, right) == 0 &&
                  !voice.isActive() && voice.isCleanPathProbe(),
              "waveguide clean-path probe plateau and release at " + std::to_string(freq) + " Hz");
    }
}

void testEngineNoAllocations() {
    std::cout << "Engine allocation check\n";
    PrototypeEngine engine(smallEngineConfig(48000.0));
    scheduleSmallDenseScore(engine, 48000.0);
    std::vector<float> warmL;
    std::vector<float> warmR;
    renderEngineToVectors(engine, framesAt(48000.0, 0.25), 128, warmL, warmR);
    engine.reset();

    std::vector<float> l(128, 0.0f);
    std::vector<float> r(128, 0.0f);
    resetTrackedAllocations();
    setAllocationTracking(true);
    for (uint64_t pos = 0; pos < framesAt(48000.0, 1.0); pos += 128) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine.renderAdd(l.data(), r.data(), 128);
    }
    setAllocationTracking(false);
    const uint64_t allocations = trackedAllocations();
    check(allocations == 0, "render path performs zero global allocations");
}

// --- Tuning tables, live retune, presets, macros, bends, transitions ---

double measureZeroCrossHz(const std::vector<float>& x, double sampleRate, double startSeconds, double endSeconds) {
    const size_t a = std::min(x.size(), static_cast<size_t>(framesAt(sampleRate, startSeconds)));
    const size_t b = std::min(x.size(), static_cast<size_t>(framesAt(sampleRate, endSeconds)));
    if (b <= a + 2) {
        return 0.0;
    }
    float prev = x[a];
    size_t prevIndex = a;
    bool haveFirst = false;
    double firstTime = 0.0;
    double lastTime = 0.0;
    int cycles = 0;
    for (size_t n = a + 1; n < b; ++n) {
        const float cur = x[n];
        if (prev < 0.0f && cur >= 0.0f) {
            const double frac = static_cast<double>(-prev) / (static_cast<double>(cur) - prev);
            const double time = (static_cast<double>(prevIndex) + frac) / sampleRate;
            if (!haveFirst) {
                haveFirst = true;
                firstTime = time;
            } else {
                ++cycles;
                lastTime = time;
            }
        }
        prev = cur;
        prevIndex = n;
    }
    if (!haveFirst || cycles <= 0 || lastTime <= firstTime) {
        return 0.0;
    }
    return static_cast<double>(cycles) / (lastTime - firstTime);
}

double measureToneHz(const std::vector<float>& x, double sampleRate, double expectedHz,
                     double startSeconds, double endSeconds) {
    const size_t a = std::min(x.size(), static_cast<size_t>(framesAt(sampleRate, startSeconds)));
    const size_t b = std::min(x.size(), static_cast<size_t>(framesAt(sampleRate, endSeconds)));
    if (b <= a + 16) {
        return 0.0;
    }
    double best = expectedHz;
    double bestMag = -1.0;
    for (int pass = 0; pass < 2; ++pass) {
        const double lo = pass == 0 ? expectedHz * 0.97 : best * 0.9985;
        const double hi = pass == 0 ? expectedHz * 1.03 : best * 1.0015;
        const int steps = 120;
        for (int s = 0; s <= steps; ++s) {
            const double f = lo + (hi - lo) * static_cast<double>(s) / steps;
            const double mag = bandMagnitude(x, sampleRate, f, a, b);
            if (mag > bestMag) {
                bestMag = mag;
                best = f;
            }
        }
    }
    return best;
}

void testTuningTables() {
    std::cout << "Tuning tables\n";
    bool a4Ok = true;
    for (int t = 0; t < kTuningTableCount; ++t) {
        const auto table = static_cast<TuningTable>(t);
        a4Ok = a4Ok && std::fabs(tuningCentsOffset(table, 69)) < 1.0e-12 &&
               std::fabs(tuningFrequencyHz(table, 69) - 440.0) < 1.0e-9 &&
               std::fabs(tuningRatio(table, 69) - 1.0) < 1.0e-12;
    }
    check(a4Ok, "A4 = 440 Hz and zero offset in all three tuning tables");

    bool tetZero = true;
    bool finiteAll = true;
    for (int midi = 0; midi <= 127; ++midi) {
        tetZero = tetZero && tuningCentsOffset(TuningTable::TwelveTet, midi) == 0.0;
        for (int t = 0; t < kTuningTableCount; ++t) {
            const auto table = static_cast<TuningTable>(t);
            const double cents = tuningCentsOffset(table, midi);
            const double ratio = tuningRatio(table, midi);
            finiteAll = finiteAll && std::isfinite(cents) && std::isfinite(ratio) && ratio > 0.0 &&
                        std::fabs(ratio - std::exp2(cents / 1200.0)) < 1.0e-12;
        }
    }
    check(tetZero, "12-TET offsets are zero for MIDI 0..127");
    check(finiteAll, "tuning ratios are finite and consistent for MIDI 0..127");

    auto interval = [](TuningTable table, int a, int b) {
        return 1200.0 * std::log2(tuningFrequencyHz(table, b) / tuningFrequencyHz(table, a));
    };
    const double mC4 = tuningCentsOffset(TuningTable::QuarterCommaMeantone, 60);
    const double mThird = interval(TuningTable::QuarterCommaMeantone, 60, 64);
    const double mFifth = interval(TuningTable::QuarterCommaMeantone, 60, 67);
    check(std::fabs(mC4 - 10.265) < 0.01, "meantone C4 offset is about +10.265 cents from 12-TET");
    check(std::fabs(mThird - 386.314) < 0.02 && std::fabs(mFifth - 696.578) < 0.02,
          "meantone C4-E4 and C4-G4 intervals match quarter-comma meantone");
    const double jC4 = tuningCentsOffset(TuningTable::FiveLimitJust, 60);
    const double jThird = interval(TuningTable::FiveLimitJust, 60, 64);
    const double jFifth = interval(TuningTable::FiveLimitJust, 60, 67);
    check(std::fabs(jC4 - 15.641) < 0.01, "just C4 offset is about +15.641 cents from 12-TET");
    check(std::fabs(jThird - 386.314) < 0.02 && std::fabs(jFifth - 701.955) < 0.02,
          "five-limit just C4-E4 and C4-G4 intervals are pure third and fifth");
    check(std::string(tuningTableName(TuningTable::TwelveTet)) == "12-TET" &&
              std::string(tuningTableName(TuningTable::QuarterCommaMeantone)) == "Quarter-comma meantone" &&
              std::string(tuningTableName(TuningTable::FiveLimitJust)) == "Five-limit just" &&
              std::string(tuningTableName(static_cast<TuningTable>(99))) == "12-TET",
          "tuning table names and out-of-range fallback");
    check(tuningCentsOffset(static_cast<TuningTable>(-3), 60) == 0.0 &&
              tuningRatio(static_cast<TuningTable>(7), 60) == 1.0,
          "out-of-range tuning table falls back to 12-TET");
    bool periodic = true;
    for (int midi = 0; midi <= 115; ++midi) {
        periodic = periodic &&
                   std::fabs(tuningCentsOffset(TuningTable::QuarterCommaMeantone, midi) -
                            tuningCentsOffset(TuningTable::QuarterCommaMeantone, midi + 12)) < 1.0e-9 &&
                   std::fabs(tuningCentsOffset(TuningTable::FiveLimitJust, midi) -
                            tuningCentsOffset(TuningTable::FiveLimitJust, midi + 12)) < 1.0e-9;
    }
    check(periodic, "microtuning offsets are octave-periodic");
}

void testModalRetune() {
    std::cout << "ModalBank live retune\n";
    const double sr = 48000.0;
    ModalBank bank;
    ModeSpec spec{440.0, 0.5, 2.0};
    bank.configure(&spec, 1, sr, 1.0f);
    bank.trigger(1.0);
    auto measureBank = [&](double seconds) {
        const size_t n = static_cast<size_t>(framesAt(sr, seconds));
        std::vector<float> x(n, 0.0f);
        for (size_t i = 0; i < n; ++i) {
            x[i] = bank.processSample();
        }
        return measureZeroCrossHz(x, sr, 0.0, seconds);
    };
    const double baseHz = measureBank(0.4);
    check(bank.pitchRatio() == 1.0 && std::fabs(centsBetween(baseHz, 440.0)) < 0.5,
          "ModalBank base pitch is 440 Hz before retune");
    const double applied = bank.retune(1.2);
    check(std::fabs(applied - 1.2) < 1.0e-12 && std::fabs(bank.pitchRatio() - 1.2) < 1.0e-12,
          "ModalBank retune returns and stores the applied ratio");
    const double retunedHz = measureBank(0.4);
    check(std::fabs(centsBetween(retunedHz, 528.0)) < 1.0, "ModalBank live retune moves pitch to 528 Hz within 1 cent");

    const double maxRatio = bank.maxPitchRatio();
    const double clamped = bank.retune(1.0e6);
    check(std::fabs(maxRatio - 0.45 * sr / 440.0) < 1.0e-9 && std::fabs(clamped - maxRatio) < 1.0e-9 &&
              std::fabs(bank.pitchRatio() - maxRatio) < 1.0e-9,
          "ModalBank retune clamps to maxPitchRatio below 0.45*sr");
    const size_t tailN = 2048;
    std::vector<float> tail(tailN, 0.0f);
    for (size_t i = 0; i < tailN; ++i) {
        tail[i] = bank.processSample();
    }
    check(countNonFinite(tail, tail) == 0, "ModalBank output stays finite at the clamped top pitch");
    bank.retune(-1.0);
    bank.retune(0.0);
    bank.retune(std::numeric_limits<double>::quiet_NaN());
    const double ratioAfterInvalid = bank.pitchRatio();
    bank.retune(std::numeric_limits<double>::infinity());
    check(std::fabs(ratioAfterInvalid - maxRatio) < 1.0e-12 && std::fabs(bank.pitchRatio() - maxRatio) < 1.0e-12,
          "ModalBank retune keeps the current ratio for invalid input");
}

void testVoicePitchRatio() {
    std::cout << "Voice pitch ratios\n";
    const double sr = 48000.0;
    {
        FeltPianoParams params;
        params.modes = 1;
        params.hammerNoise = false;
        params.outputLevel = 0.8f;
        FeltPianoVoice voice;
        voice.prepare(sr);
        const double semitone = std::exp2(1.0 / 12.0);
        voice.start(1, 60, 1.0f, params, semitone);
        const size_t n = static_cast<size_t>(framesAt(sr, 1.0));
        std::vector<float> l(n, 0.0f);
        std::vector<float> r(n, 0.0f);
        voice.addSamples(l.data(), r.data(), static_cast<int>(n));
        const double expectedUp = midiToHz(60.0) * semitone;
        const double measuredUp = measureZeroCrossHz(l, sr, 0.05, 0.9);
        check(measuredUp > 0.0 && std::fabs(centsBetween(measuredUp, expectedUp)) < 1.0,
              "piano pitchRatio raises C4 by one semitone within 1 cent");
        voice.setPitchRatio(0.5);
        std::vector<float> l2(n, 0.0f);
        std::vector<float> r2(n, 0.0f);
        voice.addSamples(l2.data(), r2.data(), static_cast<int>(n));
        const double expectedDown = midiToHz(60.0) * 0.5;
        const double measuredDown = measureZeroCrossHz(l2, sr, 0.1, 0.9);
        check(measuredDown > 0.0 && std::fabs(centsBetween(measuredDown, expectedDown)) < 1.0 &&
                  countNonFinite(l2, r2) == 0,
              "piano live setPitchRatio shifts a held note to the new ratio within 1 cent");
    }
    {
        MalletVoice mallet;
        mallet.prepare(sr);
        mallet.start(1, 60, 0.8f, MalletParams{}, 1.5);
        std::vector<float> l(2048, 0.0f);
        std::vector<float> r(2048, 0.0f);
        mallet.addSamples(l.data(), r.data(), 2048);
        bool ok = countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-5;
        mallet.setPitchRatio(0.75);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        mallet.addSamples(l.data(), r.data(), 2048);
        ok = ok && countNonFinite(l, r) == 0;
        check(ok, "mallet pitch ratio and live retune stay finite");
    }
    {
        MembraneVoice membrane;
        membrane.prepare(sr);
        membrane.start(1, 48, 0.8f, MembraneParams{}, 1.5);
        std::vector<float> l(2048, 0.0f);
        std::vector<float> r(2048, 0.0f);
        membrane.addSamples(l.data(), r.data(), 2048);
        bool ok = countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-5;
        membrane.setPitchRatio(0.75);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        membrane.addSamples(l.data(), r.data(), 2048);
        ok = ok && countNonFinite(l, r) == 0;
        check(ok, "membrane pitch ratio and live retune stay finite");
    }
    {
        const PluckedStringParams params{};
        PluckedStringVoice base;
        PluckedStringVoice octave;
        base.prepare(sr);
        octave.prepare(sr);
        base.start(1, 60, 0.8f, params);
        octave.start(2, 60, 0.8f, params, 2.0);
        check(octave.loopDelaySamples() > 0.0 &&
                  std::fabs(octave.loopDelaySamples() * 2.0 - base.loopDelaySamples()) < 1.0,
              "pluck pitchRatio 2.0 halves the loop delay");
        const size_t n = static_cast<size_t>(framesAt(sr, 1.2));
        std::vector<float> l(static_cast<size_t>(framesAt(sr, 1.2)), 0.0f);
        std::vector<float> lBase(static_cast<size_t>(framesAt(sr, 1.2)), 0.0f);
        std::vector<float> rBase(static_cast<size_t>(framesAt(sr, 1.2)), 0.0f);
        std::vector<float> r(n, 0.0f);
        octave.addSamples(l.data(), r.data(), static_cast<int>(n));
        base.addSamples(lBase.data(), rBase.data(), static_cast<int>(n));
        const double expectedOct = midiToHz(60.0) * 2.0;
        const double measuredOct = measureToneHz(l, sr, expectedOct, 0.15, 0.9);
        const double measuredBase = measureToneHz(lBase, sr, midiToHz(60.0), 0.15, 0.9);
        check(std::fabs(centsBetween(measuredOct, expectedOct)) < 2.0 &&
                  std::fabs(centsBetween(measuredBase, midiToHz(60.0))) < 2.0,
              "pluck pitchRatio 2.0 sounds an octave above the base note");

        PluckedStringVoice live;
        live.prepare(sr);
        live.start(3, 60, 0.8f, params);
        float gl[64] = {};
        float gr[64] = {};
        live.addSamples(gl, gr, 64);
        const int beforeSize = live.bufferSize();
        resetTrackedAllocations();
        setAllocationTracking(true);
        live.setPitchRatio(0.5);
        live.setPitchRatio(0.25);
        live.addSamples(gl, gr, 64);
        setAllocationTracking(false);
        const uint64_t allocs = trackedAllocations();
        check(live.bufferSize() > beforeSize && allocs == 0,
              "pluck live downward retune grows the active ring without allocating");
        check(countNonFinite(std::vector<float>(gl, gl + 64), std::vector<float>(gr, gr + 64)) == 0,
              "pluck live retuned output stays finite");
    }
    {
        TestToneVoice tone;
        tone.prepare(sr);
        TestToneParams tp;
        tp.frequencyHz = 1000.0f;
        tone.start(1, 69, 1.0f, tp, 1.5);
        std::vector<float> l(9600, 0.0f);
        std::vector<float> r(9600, 0.0f);
        tone.addSamples(l.data(), r.data(), 9600);
        const double measured = measureZeroCrossHz(l, sr, 0.02, 0.18);
        check(measured > 0.0 && std::fabs(centsBetween(measured, 1500.0)) < 1.0,
              "test tone pitchRatio 1.5 raises 1 kHz to 1500 Hz within 1 cent");
    }
    {
        TestToneVoice tone;
        tone.prepare(sr);
        TestToneParams tp;
        tp.amplitude = 0.25f;
        tp.attackSeconds = 0.0f;
        tp.rightGain = 0.0f;
        tone.start(1, 69, 1.0f, tp);
        std::vector<float> l(960, 0.0f);
        std::vector<float> r(960, 0.0f);
        tone.addSamples(l.data(), r.data(), 960);
        check(peakBoth(l, l) > 0.2 && peakBoth(r, r) == 0.0,
              "test tone rightGain 0 routes the tone hard left");
    }
}

void testTestToneTransitions() {
    std::cout << "Test tone transition fades\n";
    const double sr = 48000.0;
    {
        TestToneVoice tone;
        tone.prepare(sr);
        TestToneParams tp;
        tp.attackSeconds = 0.0f;
        tone.start(1, 69, 1.0f, tp);
        std::vector<float> l(400, 0.0f);
        std::vector<float> r(400, 0.0f);
        tone.addSamples(l.data(), r.data(), 400);
        tone.setArticulationLevel(0.6f, 384);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        tone.addSamples(l.data(), r.data(), 400);
        check(std::fabs(tone.articulationLevel() - 0.6f) < 1.0e-6f && countNonFinite(l, r) == 0 &&
                  peakBoth(l, r) > 0.01,
              "setArticulationLevel ramps to the target over the fade");
        tone.setArticulationLevel(0.0f, 384);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        tone.addSamples(l.data(), r.data(), 384);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        tone.addSamples(l.data(), r.data(), 64);
        check(tone.articulationLevel() == 0.0f && peakBoth(l, r) == 0.0,
              "mute articulation ramp reaches exact silence");
    }
    {
        TestToneVoice tone;
        tone.prepare(sr);
        TestToneParams tp;
        tp.attackSeconds = 0.0f;
        tone.start(1, 69, 1.0f, tp);
        std::vector<float> l(192, 0.0f);
        std::vector<float> r(192, 0.0f);
        tone.addSamples(l.data(), r.data(), 64);
        tone.setArticulationLevel(0.6f, 384);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        tone.addSamples(l.data(), r.data(), 192);
        const float mid = tone.articulationLevel();
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        tone.addSamples(l.data(), r.data(), 192);
        check(mid > 0.61f && mid < 0.99f && std::fabs(tone.articulationLevel() - 0.6f) < 1.0e-6f,
              "articulation ramp passes through an intermediate level (no hard step)");
    }
    {
        TestToneInstrument instrument(sr, 2, TestToneParams{});
        instrument.noteOn(1, 69, 1.0f);
        instrument.noteOn(2, 69, 1.0f);
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        instrument.addSamples(l.data(), r.data(), 128);
        const int faded = instrument.fadeOutAll(384);
        std::vector<float> fl(512, 0.0f);
        std::vector<float> fr(512, 0.0f);
        instrument.addSamples(fl.data(), fr.data(), 512);
        check(faded == 2 && instrument.activeVoiceCount() == 0 && countNonFinite(fl, fr) == 0,
              "fadeOutAll fades both active test tones to silence");
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        instrument.noteOn(3, 69, 1.0f);
        instrument.noteOn(4, 69, 1.0f);
        check(instrument.stealCount() == 0 && instrument.activeGhostCount() == 0 &&
                  instrument.activeVoiceCount() == 2,
              "faded test-tone voices return to the free pool");
    }
    {
        TestToneInstrument instrument(sr, 1, TestToneParams{});
        instrument.noteOn(1, 69, 1.0f);
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        instrument.addSamples(l.data(), r.data(), 128);
        instrument.noteOn(2, 69, 1.0f);
        const bool ghostStarted = instrument.stealCount() == 1 && instrument.activeGhostCount() == 1;
        for (int i = 0; i < 4; ++i) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            instrument.addSamples(l.data(), r.data(), 128);
        }
        check(ghostStarted && instrument.activeGhostCount() == 0 && countNonFinite(l, r) == 0,
              "steal on an active test tone creates a ghost that fades out within 5 ms");
    }
}

void testPresetsAndMacros() {
    std::cout << "Presets and macros\n";
    check(std::string(presetName(-5)) == "Felt Hall" && std::string(presetName(0)) == "Felt Hall" &&
              std::string(presetName(1)) == "Intimate Felt" && std::string(presetName(2)) == "Bright Meantone" &&
              std::string(presetName(99)) == "Bright Meantone",
          "preset names and index clamping");
    check(std::string(macroName(MacroId::Dynamics)) == "Dynamics" &&
              std::string(macroName(MacroId::Timbre)) == "Timbre" &&
              std::string(macroName(MacroId::Air)) == "Air" &&
              std::string(macroName(MacroId::Motion)) == "Motion" &&
              std::string(macroName(MacroId::Space)) == "Space" &&
              std::string(macroName(MacroId::Width)) == "Width" &&
              std::string(macroName(MacroId::Weight)) == "Weight" &&
              std::string(macroName(static_cast<MacroId>(42))) == "Unknown",
          "seven macro names and unknown fallback");
    const EnginePreset p0 = makePreset(0);
    const EnginePreset p1 = makePreset(1);
    const EnginePreset p2 = makePreset(2);
    check(p0.id == 0 && p1.id == 1 && p2.id == 2 && p1.tuning == TuningTable::TwelveTet &&
              p2.tuning == TuningTable::QuarterCommaMeantone && p0.macros[0] == 0.5f &&
              p2.macros[kMacroCount - 1] == 0.5f,
          "makePreset returns the three built presets with neutral macros");

    bool neutralOk = true;
    for (int idx = 0; idx < kPresetCount; ++idx) {
        const EnginePreset base = makePreset(idx);
        std::array<float, kMacroCount> neutral{};
        neutral.fill(0.5f);
        const EnginePreset same = presetWithMacros(base, neutral);
        neutralOk = neutralOk && same.piano.modes == base.piano.modes && same.piano.felt == base.piano.felt &&
                    same.piano.hammerNoise == base.piano.hammerNoise &&
                    same.piano.hammerNoiseLevel == base.piano.hammerNoiseLevel &&
                    same.piano.outputLevel == base.piano.outputLevel && same.piano.decayScale == base.piano.decayScale &&
                    same.mallet.hardness == base.mallet.hardness &&
                    same.mallet.decaySeconds == base.mallet.decaySeconds &&
                    same.membrane.noiseLevel == base.membrane.noiseLevel &&
                    same.membrane.outputLevel == base.membrane.outputLevel &&
                    same.pluck.damping == base.pluck.damping &&
                    same.pluck.pluckPosition == base.pluck.pluckPosition &&
                    same.pluck.decayScale == base.pluck.decayScale && same.reverbWet == base.reverbWet &&
                    same.outputGain == base.outputGain && same.width == base.width &&
                    same.velocityScale == base.velocityScale && same.motionDepth == base.motionDepth &&
                    same.tuning == base.tuning && reverbConfigsEqual(same.reverb, base.reverb);
    }
    check(neutralOk, "neutral 0.5 macros leave every anchored preset field unchanged");
    {
        const EnginePreset defaults;
        bool defaultNeutral =
            defaults.macros[0] == 0.5f && defaults.macros[static_cast<size_t>(MacroId::Weight)] == 0.5f;
        const EnginePreset same = presetWithMacros(defaults, defaults.macros);
        defaultNeutral = defaultNeutral && same.outputGain == defaults.outputGain && same.width == defaults.width &&
                         same.motionDepth == defaults.motionDepth && same.reverbWet == defaults.reverbWet &&
                         same.velocityScale == defaults.velocityScale && same.piano.felt == defaults.piano.felt &&
                         same.piano.modes == defaults.piano.modes;
        check(defaultNeutral, "default-constructed EnginePreset has neutral 0.5 macros");
    }

    std::array<float, kMacroCount> low{};
    std::array<float, kMacroCount> high{};
    low.fill(0.5f);
    high.fill(0.5f);
    low[static_cast<size_t>(MacroId::Timbre)] = 0.0f;
    high[static_cast<size_t>(MacroId::Timbre)] = 1.0f;
    const EnginePreset lowT = presetWithMacros(p0, low);
    const EnginePreset highT = presetWithMacros(p0, high);
    check(lowT.piano.felt > p0.piano.felt && highT.piano.felt < p0.piano.felt &&
              lowT.mallet.hardness < p0.mallet.hardness && highT.mallet.hardness > p0.mallet.hardness &&
              lowT.pluck.damping > p0.pluck.damping && highT.pluck.damping < p0.pluck.damping &&
              lowT.macros[static_cast<size_t>(MacroId::Timbre)] == 0.0f &&
              highT.macros[static_cast<size_t>(MacroId::Timbre)] == 1.0f,
          "Timbre macro anchors move felt, mallet hardness and pluck damping");

    std::array<float, kMacroCount> nanMacros{};
    nanMacros.fill(std::numeric_limits<float>::quiet_NaN());
    const EnginePreset nanPreset = presetWithMacros(p0, nanMacros);
    check(nanPreset.piano.felt == p0.piano.felt && nanPreset.outputGain == p0.outputGain &&
              nanPreset.width == p0.width && nanPreset.macros[0] == 0.5f,
          "non-finite macros fall back to neutral");
    std::array<float, kMacroCount> extreme{};
    extreme.fill(2.5f);
    const EnginePreset clamped = presetWithMacros(p0, extreme);
    check(clamped.macros[0] == 1.0f && clamped.macros[static_cast<size_t>(MacroId::Width)] == 1.0f,
          "macro values clamp to 0..1");

    std::array<float, kMacroCount> first{};
    std::array<float, kMacroCount> second{};
    first.fill(0.5f);
    second.fill(0.5f);
    first[static_cast<size_t>(MacroId::Dynamics)] = 0.9f;
    first[static_cast<size_t>(MacroId::Space)] = 0.1f;
    second[static_cast<size_t>(MacroId::Space)] = 0.1f;
    second[static_cast<size_t>(MacroId::Dynamics)] = 0.9f;
    const EnginePreset pa = presetWithMacros(p0, first);
    const EnginePreset pb = presetWithMacros(p0, second);
    check(pa.velocityScale == pb.velocityScale && pa.reverbWet == pb.reverbWet && pa.outputGain == pb.outputGain &&
              pa.velocityScale > p0.velocityScale && pa.reverbWet < p0.reverbWet,
          "macro mapping is order-independent and moves the anchored targets");
    check(reverbConfigsEqual(p0.reverb, makeHallConfig()) &&
              reverbConfigsEqual(makeRoomConfig(), makeRoomConfig()) &&
              !reverbConfigsEqual(makeHallConfig(), makeRoomConfig()) &&
              !reverbConfigsEqual(makeHallConfig(), makePlateConfig()),
          "reverbConfigsEqual distinguishes preset spaces");

    bool rangesOk = true;
    for (int m = 0; m < kMacroCount; ++m) {
        for (float v : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            std::array<float, kMacroCount> vals{};
            vals.fill(0.5f);
            vals[static_cast<size_t>(m)] = v;
            const EnginePreset q = presetWithMacros(p1, vals);
            rangesOk = rangesOk && q.piano.felt >= 0.0f && q.piano.felt <= 1.0f && q.piano.decayScale > 0.0f &&
                       q.mallet.hardness >= 0.0f && q.mallet.hardness <= 1.0f && q.pluck.damping >= 0.0f &&
                       q.pluck.damping <= 1.0f && q.pluck.pluckPosition >= 0.05f && q.pluck.pluckPosition <= 0.5f &&
                       q.reverbWet >= 0.0f && q.reverbWet <= 2.0f && q.width >= 0.0f && q.width <= 2.0f &&
                       q.outputGain >= 0.0f && q.outputGain <= 2.0f && q.motionDepth >= 0.0f &&
                       q.motionDepth <= 1.0f && q.velocityScale >= 0.25f && q.velocityScale <= 2.0f;
        }
    }
    check(rangesOk, "macro anchors stay within documented ranges for all seven macros");
    {
        bool allMove = true;
        for (int m = 0; m < kMacroCount; ++m) {
            std::array<float, kMacroCount> lo{};
            std::array<float, kMacroCount> hi{};
            lo.fill(0.5f);
            hi.fill(0.5f);
            lo[static_cast<size_t>(m)] = 0.0f;
            hi[static_cast<size_t>(m)] = 1.0f;
            const EnginePreset a = presetWithMacros(p0, lo);
            const EnginePreset b = presetWithMacros(p0, hi);
            switch (static_cast<MacroId>(m)) {
            case MacroId::Dynamics:
                allMove = allMove && a.velocityScale < p0.velocityScale && b.velocityScale > p0.velocityScale;
                break;
            case MacroId::Timbre:
                allMove = allMove && a.piano.felt > p0.piano.felt && b.piano.felt < p0.piano.felt;
                break;
            case MacroId::Air:
                allMove = allMove && a.piano.hammerNoiseLevel < p0.piano.hammerNoiseLevel &&
                          b.piano.hammerNoiseLevel > p0.piano.hammerNoiseLevel;
                break;
            case MacroId::Motion:
                allMove = allMove && a.motionDepth < 0.01f && b.motionDepth > 0.2f;
                break;
            case MacroId::Space:
                allMove = allMove && a.reverbWet < p0.reverbWet && b.reverbWet > p0.reverbWet;
                break;
            case MacroId::Width:
                allMove = allMove && a.width < p0.width && b.width > p0.width;
                break;
            case MacroId::Weight:
                allMove = allMove && a.outputGain < p0.outputGain && b.outputGain > p0.outputGain &&
                          a.membrane.outputLevel < p0.membrane.outputLevel &&
                          b.membrane.outputLevel > p0.membrane.outputLevel;
                break;
            }
        }
        check(allMove, "all seven macros move their anchored fields at 0 and 1");
    }
}

void testPresetStateOwnership() {
    std::cout << "Preset normalization and state ownership\n";
    {
        EnginePreset raw = makePreset(0);
        raw.tuning = static_cast<TuningTable>(99);
        raw.reverb.rt60 = 99.0f;
        raw.reverb.size = -4.0f;
        raw.reverb.inputGain = -2.0f;
        raw.reverb.baseDelays[0] = 1000000;
        raw.reverbWet = 9.0f;
        raw.outputGain = -3.0f;
        raw.width = 5.0f;
        raw.velocityScale = 9.0f;
        raw.motionDepth = -2.0f;
        raw.piano.modes = 1000;
        raw.piano.felt = 2.0f;
        raw.mallet.hardness = -1.0f;
        raw.membrane.pitchDrop = 99.0f;
        raw.pluck.pluckPosition = -1.0f;
        raw.macros[0] = std::numeric_limits<float>::quiet_NaN();
        raw.macros[1] = 4.0f;
        const EnginePreset norm = normalizePreset(raw);
        check(norm.tuning == TuningTable::TwelveTet && norm.reverb.rt60 <= 20.0f &&
                  norm.reverb.rt60 >= 0.1f && norm.reverb.size >= 0.2f && norm.reverb.inputGain >= 0.0f &&
                  norm.reverb.baseDelays[0] >= 16 && norm.reverb.baseDelays[0] < 1000000 &&
                  norm.reverbWet == 2.0f && norm.outputGain == 0.0f && norm.width == 2.0f &&
                  norm.velocityScale == 2.0f && norm.motionDepth == 0.0f && norm.piano.modes == kMaxModalModes &&
                  norm.piano.felt == 1.0f && norm.mallet.hardness == 0.0f &&
                  norm.membrane.pitchDrop <= 0.15f && norm.pluck.pluckPosition >= 0.05f &&
                  norm.macros[0] == 0.5f && norm.macros[1] == 1.0f,
              "normalizePreset clamps out-of-range values and non-finite fallbacks");
        const EnginePreset again = normalizePreset(norm);
        check(again.tuning == norm.tuning && again.reverbWet == norm.reverbWet &&
                  again.outputGain == norm.outputGain && again.width == norm.width &&
                  again.piano.felt == norm.piano.felt && again.mallet.hardness == norm.mallet.hardness &&
                  again.macros[0] == norm.macros[0] && reverbConfigsEqual(again.reverb, norm.reverb),
              "normalizePreset is idempotent");
    }
    {
        const double sr = 48000.0;
        PrototypeEngine engine(smallEngineConfig(sr));
        EnginePreset bad = makePreset(2);
        bad.reverb.rt60 = 9999.0f;
        bad.reverb.inputGain = -7.0f;
        bad.reverb.baseDelays[0] = 1000000;
        bad.reverbWet = 9.0f;
        engine.applyPreset(bad, 0.0);
        const uint64_t swapsAfterLoad = engine.reverbConfigSwaps();
        const ReverbConfig expected = clampReverbConfig(bad.reverb, sr, engine.reverb().lineBufferStride());
        check(reverbConfigsEqual(engine.currentPreset().reverb, engine.reverb().config()) &&
                  reverbConfigsEqual(engine.basePreset().reverb, engine.reverb().config()) &&
                  engine.currentPreset().reverbWet == 2.0f && swapsAfterLoad >= 1 &&
                  reverbConfigsEqual(engine.reverb().config(), expected),
              "engine stores clamped reverb in base and current preset state");
        for (int m = 0; m < kMacroCount; ++m) {
            engine.setMacro(static_cast<MacroId>(m), 0.15f);
            engine.setMacro(static_cast<MacroId>(m), 0.85f);
        }
        engine.applyPreset(bad, 0.010);
        engine.setMacro(MacroId::Space, 0.9f);
        check(engine.reverbConfigSwaps() == swapsAfterLoad,
              "macro moves and repeated clamped-reverb loads cause no extra reverb swaps");
    }
    {
        const double sr = 48000.0;
        PrototypeEngine engine(smallEngineConfig(sr));
        engine.applyPreset(makePreset(0), 0.0);
        engine.setMacro(MacroId::Timbre, 1.0f);
        engine.setMacro(MacroId::Space, 0.9f);
        const EnginePreset baseBefore = engine.basePreset();
        EnginePreset edited = baseBefore;
        edited.piano.felt = 0.50f;
        edited.mallet.hardness = 0.40f;
        engine.setTimbres(edited.piano, edited.mallet, edited.membrane, edited.pluck);
        EnginePreset expected = presetWithMacros(engine.basePreset(), engine.basePreset().macros);
        const bool timbreOk = engine.basePreset().piano.felt == 0.50f &&
                              engine.currentPreset().macros[static_cast<size_t>(MacroId::Timbre)] == 1.0f &&
                              engine.currentPreset().piano.felt == expected.piano.felt &&
                              engine.currentPreset().mallet.hardness == expected.mallet.hardness &&
                              engine.currentPreset().piano.felt != 0.50f;
        engine.setReverbWet(0.30f, true);
        expected = presetWithMacros(engine.basePreset(), engine.basePreset().macros);
        const bool wetOk = engine.basePreset().reverbWet == 0.30f &&
                           engine.currentPreset().reverbWet == expected.reverbWet &&
                           engine.currentPreset().piano.felt == expected.piano.felt &&
                           engine.currentPreset().macros[static_cast<size_t>(MacroId::Space)] == 0.9f;
        ReverbConfig raw = makePlateConfig();
        raw.rt60 = 500.0f;
        raw.baseDelays[0] = 999999;
        engine.setReverb(raw, true, 0.25f);
        expected = presetWithMacros(engine.basePreset(), engine.basePreset().macros);
        const bool reverbOk =
            engine.basePreset().reverb.rt60 <= 20.0f &&
            engine.currentPreset().reverb.rt60 == engine.basePreset().reverb.rt60 &&
            reverbConfigsEqual(engine.currentPreset().reverb, expected.reverb) &&
            reverbConfigsEqual(engine.reverb().config(), engine.currentPreset().reverb) &&
            engine.currentPreset().reverbWet == expected.reverbWet && engine.basePreset().reverbWet == 0.25f;
        check(timbreOk && wetOk && reverbOk,
              "direct setters keep base preset and derived macro state consistent");
        const uint64_t swapsAfterReverb = engine.reverbConfigSwaps();
        engine.setMacro(MacroId::Space, 0.55f);
        engine.setReverbWet(0.20f, true);
        check(engine.reverbConfigSwaps() == swapsAfterReverb,
              "macro and wet calls after a clamped setReverb cause no extra reverb swaps");
    }
    {
        PrototypeEngine engine(smallEngineConfig(48000.0));
        engine.applyPreset(makePreset(2), 0.0);
        const uint64_t swapsAfterPlate = engine.reverbConfigSwaps();
        engine.applyPreset(makePreset(0), 0.020); // pending Hall swap (wet is non-zero)
        engine.setReverbWet(0.20f, true);
        const ReverbConfig hall = clampReverbConfig(makePreset(0).reverb, 48000.0,
                                                     engine.reverb().lineBufferStride());
        check(engine.reverbConfigSwaps() == swapsAfterPlate + 1 &&
                  reverbConfigsEqual(engine.reverb().config(), hall) &&
                  engine.basePreset().reverbWet == 0.20f && engine.basePreset().reverbEnabled &&
                  engine.currentPreset().reverbWet == 0.20f && engine.currentPreset().reverbEnabled &&
                  engine.currentPreset().macros[static_cast<size_t>(MacroId::Space)] == 0.5f,
              "setReverbWet commits a pending swap once and snaps wet without losing base state");
        const uint64_t swapsAfterWet = engine.reverbConfigSwaps();
        engine.setMacro(MacroId::Space, 0.8f);
        check(engine.reverbConfigSwaps() == swapsAfterWet,
              "macro move after setReverbWet causes no extra reverb swap");
    }
}

void testEnginePresetRecall() {
    std::cout << "Engine preset and macro recall\n";
    const double sr = 48000.0;
    const uint64_t totalFrames = framesAt(sr, 1.0);
    auto renderPreset = [&](int presetIndex, bool dirtyHistory, std::vector<float>& outL, std::vector<float>& outR) {
        PrototypeEngine engine(smallEngineConfig(sr));
        if (dirtyHistory) {
            engine.applyPreset(makePreset(0), 0.010);
            engine.applyPreset(makePreset(1), 0.010);
        }
        engine.applyPreset(makePreset(presetIndex), 0.010);
        engine.reset();
        scheduleSmallDenseScore(engine, sr);
        renderEngineToVectors(engine, totalFrames, 128, outL, outR);
    };
    std::vector<float> aL;
    std::vector<float> aR;
    std::vector<float> bL;
    std::vector<float> bR;
    std::vector<float> zeroL;
    std::vector<float> zeroR;
    renderPreset(2, false, aL, aR);
    renderPreset(2, true, bL, bR);
    renderPreset(0, false, zeroL, zeroR);
    check(countNonFinite(aL, aR) == 0 && peakBoth(aL, aR) > 1.0e-4 && std::isfinite(peakBoth(aL, aR)),
          "preset 2 render produces finite sound");
    check(std::memcmp(aL.data(), bL.data(), aL.size() * sizeof(float)) == 0 &&
              std::memcmp(aR.data(), bR.data(), aR.size() * sizeof(float)) == 0,
          "preset 2 recall is bit-identical from a different preset history");
    check(std::memcmp(aL.data(), zeroL.data(), aL.size() * sizeof(float)) != 0 ||
              std::memcmp(aR.data(), zeroR.data(), aR.size() * sizeof(float)) != 0,
          "preset 2 output differs from the default preset");

    auto renderMacro = [&](bool dirtyHistory, std::vector<float>& outL, std::vector<float>& outR) {
        PrototypeEngine engine(smallEngineConfig(sr));
        if (dirtyHistory) {
            engine.applyPreset(makePreset(2), 0.010);
            engine.setMacro(MacroId::Weight, 0.1f);
            engine.setMacro(MacroId::Timbre, 0.9f);
            engine.applyPreset(makePreset(0), 0.010);
        } else {
            engine.applyPreset(makePreset(0), 0.010);
        }
        if (dirtyHistory) {
            // Same three macro values, set in a different order after a dirty history.
            engine.setMacro(MacroId::Space, 0.9f);
            engine.setMacro(MacroId::Air, 0.25f);
            engine.setMacro(MacroId::Timbre, 0.8f);
        } else {
            engine.setMacro(MacroId::Air, 0.25f);
            engine.setMacro(MacroId::Timbre, 0.8f);
            engine.setMacro(MacroId::Space, 0.9f);
        }
        engine.reset();
        scheduleSmallDenseScore(engine, sr);
        renderEngineToVectors(engine, totalFrames, 128, outL, outR);
    };
    std::vector<float> mAL;
    std::vector<float> mAR;
    std::vector<float> mBL;
    std::vector<float> mBR;
    renderMacro(false, mAL, mAR);
    renderMacro(true, mBL, mBR);
    check(std::memcmp(mAL.data(), mBL.data(), mAL.size() * sizeof(float)) == 0 &&
              std::memcmp(mAR.data(), mBR.data(), mAR.size() * sizeof(float)) == 0,
          "macro-edited preset recall is bit-identical from different histories");
    check(std::memcmp(mAL.data(), zeroL.data(), mAL.size() * sizeof(float)) != 0 ||
              std::memcmp(mAR.data(), zeroR.data(), mAR.size() * sizeof(float)) != 0,
          "macro-edited preset output differs from the unedited preset");
    PrototypeEngine engine(smallEngineConfig(sr));
    engine.applyPreset(makePreset(0), 0.0);
    engine.setMacro(MacroId::Width, 1.0f);
    check(std::fabs(engine.currentPreset().width - 1.5f) < 1.0e-6f &&
              std::isfinite(engine.currentPreset().outputGain),
          "setMacro updates the derived current preset");
}

void testEngineLiveRetuneBendPresets() {
    std::cout << "Engine live retune, pitch bend and macro transitions\n";
    const double sr = 48000.0;
    auto pianoOnlyConfig = [&](double sampleRate) {
        EngineConfig cfg;
        cfg.sampleRate = sampleRate;
        cfg.pianoVoices = 4;
        cfg.malletVoices = 1;
        cfg.membraneVoices = 1;
        cfg.pluckVoices = 1;
        cfg.reverbEnabled = false;
        cfg.reverbWet = 0.0f;
        cfg.piano.modes = 1;
        cfg.piano.hammerNoise = false;
        cfg.piano.outputLevel = 0.8f;
        return cfg;
    };
    {
        PrototypeEngine engine(pianoOnlyConfig(sr));
        engine.scheduleNoteOn(0, kLanePiano, 60, 1.0f);
        std::vector<float> firstL;
        std::vector<float> firstR;
        std::vector<float> secondL;
        std::vector<float> secondR;
        renderEngineToVectors(engine, framesAt(sr, 0.4), 128, firstL, firstR);
        const double before = measureZeroCrossHz(firstL, sr, 0.05, 0.39);
        engine.setTuningTable(TuningTable::QuarterCommaMeantone);
        renderEngineToVectors(engine, framesAt(sr, 0.6), 128, secondL, secondR);
        const double after = measureZeroCrossHz(secondL, sr, 0.05, 0.59);
        const double shift = 1200.0 * std::log2(after / before);
        const double expectedShift = tuningCentsOffset(TuningTable::QuarterCommaMeantone, 60);
        check(before > 0.0 && after > 0.0 && std::fabs(centsBetween(before, midiToHz(60.0))) < 0.5 &&
                  std::fabs(shift - expectedShift) < 1.0,
              "live setTuningTable retunes a held piano note by the meantone offset");
        check(engine.tuningTable() == TuningTable::QuarterCommaMeantone &&
                  engine.activeVoiceCount(kLanePiano) == 1 && engine.pendingEventCount() == 0,
              "tuning table state and the active voice survive live retune");
    }
    {
        PrototypeEngine engine(pianoOnlyConfig(sr));
        engine.scheduleNoteOn(0, kLanePiano, 60, 1.0f);
        engine.schedulePitchBend(framesAt(sr, 0.1), kLanePiano, 60, 12.0f);
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(engine, framesAt(sr, 0.8), 128, l, r);
        const double expected = midiToHz(60.0) * 2.0;
        const double measured = measureZeroCrossHz(l, sr, 0.25, 0.8);
        check(measured > 0.0 && std::fabs(centsBetween(measured, expected)) < 1.0 &&
                  engine.pendingEventCount() == 0,
              "schedulePitchBend +12 raises a held piano note by one octave within 1 cent");
    }
    {
        const EngineConfig cfg = pianoOnlyConfig(sr);
        PrototypeEngine up(cfg);
        up.scheduleNoteOn(0, kLanePiano, 48, 1.0f);
        up.schedulePitchBend(framesAt(sr, 0.05), kLanePiano, 48, 48.0f);
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(up, framesAt(sr, 0.8), 128, l, r);
        const double expectedUp = midiToHz(48.0) * 16.0;
        const double measuredUp = measureZeroCrossHz(l, sr, 0.2, 0.8);
        PrototypeEngine upClamp(cfg);
        upClamp.scheduleNoteOn(0, kLanePiano, 48, 1.0f);
        upClamp.schedulePitchBend(framesAt(sr, 0.05), kLanePiano, 48, 100.0f);
        renderEngineToVectors(upClamp, framesAt(sr, 0.8), 128, l, r);
        const double measuredUpClamp = measureZeroCrossHz(l, sr, 0.2, 0.8);
        check(measuredUp > 0.0 && std::fabs(centsBetween(measuredUp, expectedUp)) < 1.0 &&
                  measuredUpClamp > 0.0 && std::fabs(centsBetween(measuredUpClamp, expectedUp)) < 1.0,
              "schedulePitchBend +48 tracks 16x pitch within 1 cent and +100 clamps to +48");
        PrototypeEngine down(cfg);
        down.scheduleNoteOn(0, kLanePiano, 48, 1.0f);
        down.schedulePitchBend(framesAt(sr, 0.05), kLanePiano, 48, -48.0f);
        renderEngineToVectors(down, framesAt(sr, 1.8), 128, l, r);
        const double expectedDown = midiToHz(48.0) / 16.0;
        const double measuredDown = measureZeroCrossHz(l, sr, 0.3, 1.8);
        PrototypeEngine downClamp(cfg);
        downClamp.scheduleNoteOn(0, kLanePiano, 48, 1.0f);
        downClamp.schedulePitchBend(framesAt(sr, 0.05), kLanePiano, 48, -100.0f);
        renderEngineToVectors(downClamp, framesAt(sr, 1.8), 128, l, r);
        const double measuredDownClamp = measureZeroCrossHz(l, sr, 0.3, 1.8);
        check(measuredDown > 0.0 && std::fabs(centsBetween(measuredDown, expectedDown)) < 1.0 &&
                  measuredDownClamp > 0.0 && std::fabs(centsBetween(measuredDownClamp, expectedDown)) < 1.0,
              "schedulePitchBend -48 tracks 1/16 pitch within 1 cent and -100 clamps to -48");
    }
    {
        EngineConfig cfg;
        cfg.sampleRate = sr;
        cfg.pianoVoices = 1;
        cfg.malletVoices = 1;
        cfg.membraneVoices = 1;
        cfg.pluckVoices = 2;
        cfg.reverbEnabled = false;
        cfg.reverbWet = 0.0f;
        bool pluckOk = true;
        for (float bend : {48.0f, -48.0f}) {
            PrototypeEngine engine(cfg);
            engine.scheduleNoteOn(0, kLanePluck, 60, 0.9f);
            engine.schedulePitchBend(framesAt(sr, 0.05), kLanePluck, 60, bend);
            std::vector<float> l;
            std::vector<float> r;
            renderEngineToVectors(engine, framesAt(sr, 1.5), 128, l, r);
            pluckOk = pluckOk && countNonFinite(l, r) == 0 && peakBoth(l, r) > 1.0e-6 &&
                      peakBoth(l, r) < 20.0 && engine.reverb().isStateFinite() &&
                      engine.pendingEventCount() == 0 && engine.activeVoiceCount(kLanePluck) == 1;
        }
        check(pluckOk, "pluck lane survives +48 and -48 semitone bends with finite output");
    }
    {
        PrototypeEngine engine(smallEngineConfig(sr));
        scheduleSmallDenseScore(engine, sr);
        engine.applyPreset(makePreset(1), 0.010);
        engine.setMacro(MacroId::Space, 0.9f);
        engine.setMacro(MacroId::Width, 0.2f);
        engine.setMacro(MacroId::Motion, 0.9f);
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        size_t nonFinite = 0;
        for (int block = 0; block < 60; ++block) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            engine.renderAdd(l.data(), r.data(), 128);
            for (int i = 0; i < 128; ++i) {
                if (!std::isfinite(l[static_cast<size_t>(i)]) || !std::isfinite(r[static_cast<size_t>(i)])) {
                    ++nonFinite;
                }
            }
        }
        check(nonFinite == 0 && engine.reverb().isStateFinite(),
              "preset and macro transitions while notes sound stay finite");
    }
    {
        PrototypeEngine engine(smallEngineConfig(sr));
        scheduleSmallDenseScore(engine, sr);
        engine.schedulePitchBend(framesAt(sr, 0.2), kLanePiano, 48, 12.0f);
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        resetTrackedAllocations();
        setAllocationTracking(true);
        size_t nonFinite = 0;
        for (int block = 0; block < 120; ++block) {
            if (block % 10 == 0) {
                engine.applyPreset(makePreset((block / 10) % kPresetCount), 0.010);
            }
            if (block % 4 == 1) {
                engine.setMacro(static_cast<MacroId>(block % kMacroCount),
                                0.2f + 0.06f * static_cast<float>(block % 10));
            }
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            engine.renderAdd(l.data(), r.data(), 128);
            for (int i = 0; i < 128; ++i) {
                if (!std::isfinite(l[static_cast<size_t>(i)]) || !std::isfinite(r[static_cast<size_t>(i)])) {
                    ++nonFinite;
                }
            }
        }
        setAllocationTracking(false);
        const uint64_t allocations = trackedAllocations();
        check(nonFinite == 0 && engine.reverb().isStateFinite(),
              "rapid preset, macro and bend changes stay finite");
        check(allocations == 0, "rapid preset, macro and bend control path and render allocate nothing");
    }
}

void testEnginePresetTransitions() {
    std::cout << "Engine preset transitions\n";
    const double sr = 48000.0;
    const uint64_t totalFrames = framesAt(sr, 0.6);
    {
        const EngineConfig cfg = smallEngineConfig(sr);
        auto renderTransition = [&](int blockSize, std::vector<float>& outL, std::vector<float>& outR) {
            PrototypeEngine engine(cfg);
            scheduleSmallDenseScore(engine, sr);
            engine.applyPreset(makePreset(2), 0.010); // Hall -> Plate, gain 1.0 -> 1.10, meantone, wider
            engine.setMacro(MacroId::Motion, 0.8f);
            engine.setMacro(MacroId::Space, 0.35f);
            renderEngineToVectors(engine, totalFrames, blockSize, outL, outR);
        };
        std::vector<float> refL;
        std::vector<float> refR;
        renderTransition(128, refL, refR);
        bool same = countNonFinite(refL, refR) == 0 && peakBoth(refL, refR) > 1.0e-4f;
        for (int blockSize : {37, 64, 256, 512}) {
            std::vector<float> l;
            std::vector<float> r;
            renderTransition(blockSize, l, r);
            same = same && std::memcmp(refL.data(), l.data(), refL.size() * sizeof(float)) == 0 &&
                   std::memcmp(refR.data(), r.data(), refR.size() * sizeof(float)) == 0;
        }
        check(same, "preset load with reverb swap and macros is buffer-size independent");
    }
    {
        PrototypeEngine engine(smallEngineConfig(sr));
        engine.scheduleNoteOn(0, kLanePiano, 60, 0.9f);
        engine.applyPreset(makePreset(2), 0.010);
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(engine, framesAt(sr, 0.25), 128, l, r);
        const EnginePreset target = makePreset(2);
        check(reverbConfigsEqual(engine.reverb().config(), target.reverb) &&
                  engine.currentPreset().reverbWet == target.reverbWet &&
                  engine.currentPreset().outputGain == target.outputGain &&
                  engine.currentPreset().width == target.width && engine.pendingEventCount() == 0 &&
                  countNonFinite(l, r) == 0,
              "preset load finishes its reverb swap and reaches gain/wet/width targets");
    }
    {
        PrototypeEngine engine(smallEngineConfig(sr));
        engine.scheduleNoteOn(0, kLanePiano, 60, 0.9f);
        engine.applyPreset(makePreset(2), 0.050);
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        engine.renderAdd(l.data(), r.data(), 128); // mid-fade: the swap is still pending
        engine.reset();
        const bool swapApplied = reverbConfigsEqual(engine.reverb().config(), makePreset(2).reverb);
        renderEngineToVectors(engine, framesAt(sr, 0.2), 128, l, r);
        check(swapApplied && countNonFinite(l, r) == 0, "reset applies a pending reverb swap");
    }
    {
        const EngineConfig cfg = smallEngineConfig(sr);
        auto renderWidth = [&](float widthMacro, std::vector<float>& l, std::vector<float>& r) {
            PrototypeEngine engine(cfg);
            scheduleSmallDenseScore(engine, sr);
            engine.applyPreset(makePreset(0), 0.010);
            engine.setMacro(MacroId::Width, widthMacro);
            engine.reset();
            renderEngineToVectors(engine, framesAt(sr, 0.4), 128, l, r);
        };
        std::vector<float> monoL;
        std::vector<float> monoR;
        std::vector<float> wideL;
        std::vector<float> wideR;
        renderWidth(0.0f, monoL, monoR);
        renderWidth(1.0f, wideL, wideR);
        const bool mono = std::memcmp(monoL.data(), monoR.data(), monoL.size() * sizeof(float)) == 0;
        const bool wider = std::memcmp(wideL.data(), wideR.data(), wideL.size() * sizeof(float)) != 0;
        check(mono && wider && countNonFinite(wideL, wideR) == 0,
              "Width macro at 0 renders mono; at 1 stereo channels differ");
    }
    {
        EngineConfig cfg;
        cfg.sampleRate = sr;
        cfg.pianoVoices = 2;
        cfg.malletVoices = 1;
        cfg.membraneVoices = 1;
        cfg.pluckVoices = 1;
        cfg.reverbEnabled = false;
        cfg.reverbWet = 0.0f;
        cfg.piano.modes = 1;
        cfg.piano.hammerNoise = false;
        cfg.piano.outputLevel = 0.5f;
        auto renderSingle = [&](float dynMacro, float motionMacro, std::vector<float>& l,
                                std::vector<float>& r) {
            PrototypeEngine engine(cfg);
            engine.applyPreset(makePreset(0), 0.010);
            engine.setMacro(MacroId::Dynamics, dynMacro);
            engine.setMacro(MacroId::Motion, motionMacro);
            engine.reset();
            engine.scheduleNoteOn(0, kLanePiano, 60, 0.5f);
            renderEngineToVectors(engine, framesAt(sr, 0.8), 128, l, r);
        };
        std::vector<float> softL;
        std::vector<float> softR;
        std::vector<float> loudL;
        std::vector<float> loudR;
        std::vector<float> flatL;
        std::vector<float> flatR;
        std::vector<float> modL;
        std::vector<float> modR;
        renderSingle(0.0f, 0.5f, softL, softR);
        renderSingle(1.0f, 0.5f, loudL, loudR);
        const double softPeak = peakBoth(softL, softR);
        const double loudPeak = peakBoth(loudL, loudR);
        check(loudPeak > softPeak * 1.20 && countNonFinite(loudL, loudR) == 0,
              "Dynamics macro at 1 is clearly louder than at 0");
        renderSingle(0.5f, 0.5f, flatL, flatR);
        renderSingle(0.5f, 1.0f, modL, modR);
        auto windowRms = [&](const std::vector<float>& l, const std::vector<float>& r, double t0,
                             double t1) {
            const size_t a = static_cast<size_t>(t0 * sr);
            const size_t b = std::min(l.size(), static_cast<size_t>(t1 * sr));
            double sum = 0.0;
            for (size_t i = a; i < b; ++i) {
                sum += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
            }
            return b > a ? std::sqrt(sum / (2.0 * static_cast<double>(b - a))) : 0.0;
        };
        // Motion runs at 4.5 Hz from phase 0: trough near 0.111 s, crest near 0.222 s.
        const double modTrough = windowRms(modL, modR, 0.085, 0.135);
        const double modCrest = windowRms(modL, modR, 0.195, 0.245);
        const double flatTrough = windowRms(flatL, flatR, 0.085, 0.135);
        const double flatCrest = windowRms(flatL, flatR, 0.195, 0.245);
        const double modRatio = modCrest > 0.0 ? modTrough / modCrest : 1.0;
        const double flatRatio = flatCrest > 0.0 ? flatTrough / flatCrest : 1.0;
        check(modRatio < 0.90 * flatRatio && modRatio < 0.95 && flatRatio > 0.5 && countNonFinite(modL, modR) == 0,
              "Motion macro at 1 modulates level while motion 0.5 stays flat");
    }
}

void testFdnLfoInterpolation() {
    std::cout << "FDN LFO interpolation\n";
    const double sr = 48000.0;
    const int totalFrames = 12 * 48000;
    const int skipFrames = 6 * 48000;
    const int block = 240;
    FdnReverb16 reverb;
    reverb.prepare(sr);
    reverb.setConfig(makeHallConfig());
    const double toneRad = kTwoPi * 1000.0 / sr;
    double phase = 0.0;
    std::vector<float> inL(static_cast<size_t>(block), 0.0f);
    std::vector<float> inR(static_cast<size_t>(block), 0.0f);
    std::vector<float> wetL(static_cast<size_t>(block), 0.0f);
    std::vector<float> wetR(static_cast<size_t>(block), 0.0f);
    std::vector<float> mono;
    mono.reserve(static_cast<size_t>(totalFrames - skipFrames));
    for (int pos = 0; pos < totalFrames; pos += block) {
        for (int i = 0; i < block; ++i) {
            const float s = static_cast<float>(0.25 * std::sin(phase));
            phase += toneRad;
            inL[static_cast<size_t>(i)] = s;
            inR[static_cast<size_t>(i)] = s;
            wetL[static_cast<size_t>(i)] = 0.0f;
            wetR[static_cast<size_t>(i)] = 0.0f;
        }
        reverb.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), block);
        if (pos >= skipFrames) {
            for (int i = 0; i < block; ++i) {
                mono.push_back(0.5f * (wetL[static_cast<size_t>(i)] + wetR[static_cast<size_t>(i)]));
            }
        }
    }
    // Short-time Hann analysis (10 ms frames, 5 ms hop) at 100 Hz bins from
    // 2 kHz to 8 kHz on the mono sum, amplitude-scaled in dBFS.
    const int winN = 480;
    std::vector<double> window(static_cast<size_t>(winN), 0.0);
    double wsum = 0.0;
    for (int i = 0; i < winN; ++i) {
        window[static_cast<size_t>(i)] = 0.5 * (1.0 - std::cos(kTwoPi * i / (winN - 1)));
        wsum += window[static_cast<size_t>(i)];
    }
    const int kFirst = 20; // 2 kHz at 48 kHz / 480
    const int kLast = 80;  // 8 kHz
    const int bins = kLast - kFirst + 1;
    std::vector<double> cosTab(static_cast<size_t>(bins * winN), 0.0);
    std::vector<double> sinTab(static_cast<size_t>(bins * winN), 0.0);
    for (int b = 0; b < bins; ++b) {
        const double w = kTwoPi * static_cast<double>(kFirst + b) / static_cast<double>(winN);
        for (int n = 0; n < winN; ++n) {
            cosTab[static_cast<size_t>(b * winN + n)] = std::cos(w * n);
            sinTab[static_cast<size_t>(b * winN + n)] = std::sin(w * n);
        }
    }
    double peak = 0.0;
    for (size_t start = 0; start + static_cast<size_t>(winN) <= mono.size(); start += 240) {
        for (int b = 0; b < bins; ++b) {
            double re = 0.0;
            double im = 0.0;
            const size_t base = static_cast<size_t>(b * winN);
            for (int n = 0; n < winN; ++n) {
                const double v = static_cast<double>(mono[start + static_cast<size_t>(n)]) *
                                 window[static_cast<size_t>(n)];
                re += v * cosTab[base + static_cast<size_t>(n)];
                im += v * sinTab[base + static_cast<size_t>(n)];
            }
            peak = std::max(peak, 2.0 * std::sqrt(re * re + im * im) / wsum);
        }
    }
    const double db = 20.0 * std::log10(std::max(1.0e-30, peak));
    check(db <= -85.0, "Hall FDN steady 1 kHz tone has no >=2 kHz component above -85 dBFS");
}

void testFdnRestartFade() {
    std::cout << "FDN restart fade\n";
    const double sr = 48000.0;
    const int fadeSamples = 480; // 10 ms at 48 kHz
    auto renderMono = [](FdnReverb16& reverb, const std::vector<float>& input,
                         std::vector<float>& output) {
        const int block = 240;
        output.assign(input.size(), 0.0f);
        std::vector<float> inL(static_cast<size_t>(block), 0.0f);
        std::vector<float> inR(static_cast<size_t>(block), 0.0f);
        std::vector<float> wetL(static_cast<size_t>(block), 0.0f);
        std::vector<float> wetR(static_cast<size_t>(block), 0.0f);
        size_t pos = 0;
        while (pos < input.size()) {
            const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), input.size() - pos));
            for (int i = 0; i < n; ++i) {
                const float v = input[pos + static_cast<size_t>(i)];
                inL[static_cast<size_t>(i)] = v;
                inR[static_cast<size_t>(i)] = v;
                wetL[static_cast<size_t>(i)] = 0.0f;
                wetR[static_cast<size_t>(i)] = 0.0f;
            }
            reverb.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), n);
            for (int i = 0; i < n; ++i) {
                output[pos + static_cast<size_t>(i)] =
                    0.5f * (wetL[static_cast<size_t>(i)] + wetR[static_cast<size_t>(i)]);
            }
            pos += static_cast<size_t>(n);
        }
    };
    auto sineInput = [sr](size_t frames) {
        std::vector<float> v(frames, 0.0f);
        const double w = kTwoPi * 1000.0 / sr;
        for (size_t i = 0; i < frames; ++i) {
            v[i] = static_cast<float>(0.25 * std::sin(w * static_cast<double>(i)));
        }
        return v;
    };
    auto peakOf = [](const std::vector<float>& v, size_t end) {
        double peak = 0.0;
        for (size_t i = 0; i < end && i < v.size(); ++i) {
            peak = std::max(peak, static_cast<double>(std::fabs(v[i])));
        }
        return peak;
    };
    const ReverbConfig hall = makeHallConfig();

    // Default/zero restart fade keeps the raw clear behavior.
    {
        FdnReverb16 raw;
        FdnReverb16 zero;
        raw.prepare(sr);
        zero.prepare(sr);
        raw.setConfig(hall);
        zero.setConfig(hall, 0.0f);
        const std::vector<float> input = sineInput(static_cast<size_t>(framesAt(sr, 0.20)));
        std::vector<float> outRaw;
        std::vector<float> outZero;
        renderMono(raw, input, outRaw);
        renderMono(zero, input, outZero);
        check(outRaw == outZero && peakOf(outRaw, outRaw.size()) > 1.0e-4,
              "FDN setConfig with zero restart fade matches default raw clear");
    }

    // A 10 ms restart fade starts near zero and suppresses the early wet onset.
    ReverbConfig shortDelay = makeRoomConfig();
    shortDelay.preDelaySeconds = 0.0f;
    shortDelay.size = 0.2f;
    {
        FdnReverb16 raw;
        FdnReverb16 faded;
        raw.prepare(sr);
        faded.prepare(sr);
        raw.setConfig(shortDelay);
        faded.setConfig(shortDelay, 0.010f);
        const std::vector<float> input = sineInput(static_cast<size_t>(framesAt(sr, 0.15)));
        std::vector<float> outRaw;
        std::vector<float> outFaded;
        renderMono(raw, input, outRaw);
        renderMono(faded, input, outFaded);
        const size_t fadeWindow = static_cast<size_t>(fadeSamples);
        const double rawEarly = peakOf(outRaw, fadeWindow);
        const double fadedEarly = peakOf(outFaded, fadeWindow);
        check(rawEarly > 1.0e-4 && fadedEarly < 0.75 * rawEarly,
              "FDN restart fade starts from zero and lowers early wet output");
    }

    // After the fade interval is consumed in silence, the faded FDN has the same
    // zero state and LFO phases as a raw-cleared FDN, so later input is unchanged.
    const std::vector<float> silence(static_cast<size_t>(fadeSamples), 0.0f);
    const std::vector<float> laterInput = sineInput(static_cast<size_t>(framesAt(sr, 0.20)));
    {
        FdnReverb16 raw;
        FdnReverb16 faded;
        raw.prepare(sr);
        faded.prepare(sr);
        raw.setConfig(shortDelay);
        faded.setConfig(shortDelay, 0.010f);
        std::vector<float> sink;
        renderMono(raw, silence, sink);
        renderMono(faded, silence, sink);
        std::vector<float> outRaw;
        std::vector<float> outFaded;
        renderMono(raw, laterInput, outRaw);
        renderMono(faded, laterInput, outFaded);
        check(outRaw == outFaded && peakOf(outRaw, outRaw.size()) > 1.0e-4,
              "FDN restart fade completes and does not alter later input");
    }

    auto cancellationMatchesRaw = [&](bool useReset) {
        FdnReverb16 raw;
        FdnReverb16 target;
        raw.prepare(sr);
        target.prepare(sr);
        raw.setConfig(shortDelay);
        target.setConfig(shortDelay, 0.020f);
        std::vector<float> partial;
        renderMono(target, sineInput(static_cast<size_t>(framesAt(sr, 0.005))), partial);
        if (useReset) {
            target.reset();
        } else {
            target.setConfig(shortDelay);
        }
        std::vector<float> sink;
        renderMono(raw, silence, sink);
        renderMono(target, silence, sink);
        std::vector<float> outRaw;
        std::vector<float> outTarget;
        renderMono(raw, laterInput, outRaw);
        renderMono(target, laterInput, outTarget);
        return outRaw == outTarget && peakOf(outRaw, outRaw.size()) > 1.0e-4;
    };
    check(cancellationMatchesRaw(true), "FDN reset cancels an in-progress restart fade");
    check(cancellationMatchesRaw(false), "FDN default setConfig cancels an in-progress restart fade");
}

void testEngineDiagnosticTonePath() {
    std::cout << "Engine diagnostic tone path\n";
    const double sr = 48000.0;
    {
        EngineConfig cfg = smallEngineConfig(sr);
        cfg.reverbEnabled = false;
        cfg.reverbWet = 0.0f;
        PrototypeEngine engine(cfg);
        check(!engine.diagnosticToneEnabled(), "diagnostic tone lane is disabled by default");
        engine.diagnosticToneNoteOn(0.0, 1.0f);
        engine.diagnosticToneSetArticulation(0.5f, 240);
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(engine, framesAt(sr, 0.05), 128, l, r);
        check(peakBoth(l, r) == 0.0 && engine.diagnosticToneStealCount() == 0 &&
                  engine.diagnosticToneGhostOverwriteCount() == 0 && engine.reverbConfigSwaps() == 0,
              "disabled diagnostic tone lane methods are silent no-ops");
    }
    {
        EngineConfig cfg = smallEngineConfig(sr);
        cfg.reverbEnabled = false;
        cfg.reverbWet = 0.0f;
        cfg.reverb = makeHallConfig();
        cfg.diagnosticTone.enabled = true;
        cfg.diagnosticTone.frequencyHz = 1000.0f;
        cfg.diagnosticTone.amplitude = 0.25f;
        cfg.diagnosticTone.rightGain = 1.0f;
        PrototypeEngine engine(cfg);
        check(engine.diagnosticToneEnabled(), "diagnostic tone lane enables when configured");
        engine.diagnosticToneNoteOn(0.0, 1.0f);
        auto tailRms = [](const std::vector<float>& l, const std::vector<float>& r) {
            const size_t n = l.size();
            const size_t a = n - n / 2;
            double sum = 0.0;
            for (size_t i = a; i < n; ++i) {
                sum += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
            }
            return n > a ? std::sqrt(sum / (2.0 * static_cast<double>(n - a))) : 0.0;
        };
        std::vector<float> l0;
        std::vector<float> r0;
        renderEngineToVectors(engine, framesAt(sr, 0.20), 128, l0, r0);
        const double rms0 = tailRms(l0, r0);
        EnginePreset dryPreset = makePreset(1);
        dryPreset.reverb = makeHallConfig();
        dryPreset.reverbEnabled = false;
        dryPreset.reverbWet = 0.0f;
        engine.applyPreset(dryPreset, 0.010);
        std::vector<float> l1;
        std::vector<float> r1;
        renderEngineToVectors(engine, framesAt(sr, 0.20), 128, l1, r1);
        const double rms1 = tailRms(l1, r1);
        check(rms0 > 0.1 && std::fabs(rms1 - 0.85 * rms0) < 0.01 * rms0,
              "dry diagnostic tone follows applyPreset gain ramp (1.0 -> 0.85)");
        check(engine.diagnosticToneStealCount() == 0 && engine.reverbConfigSwaps() == 0,
              "dry preset load through applyPreset causes no reverb config swap");
        engine.diagnosticToneNoteOn(1.0, 1.0f);
        check(engine.diagnosticToneStealCount() == 1, "diagnostic tone note-on steals through the allocator");
    }
    {
        EngineConfig cfg = smallEngineConfig(sr);
        cfg.reverbEnabled = true;
        cfg.reverbWet = 0.26f;
        cfg.reverb = makeHallConfig();
        cfg.diagnosticTone.enabled = true;
        cfg.diagnosticTone.frequencyHz = 1000.0f;
        cfg.diagnosticTone.amplitude = 0.5f;
        cfg.diagnosticTone.rightGain = 0.0f;
        cfg.diagnosticTone.voices = 1;
        PrototypeEngine engine(cfg);
        engine.diagnosticToneNoteOn(0.0, 1.0f);
        std::vector<float> allL;
        std::vector<float> allR;
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(engine, framesAt(sr, 0.35), 128, l, r);
        allL.insert(allL.end(), l.begin(), l.end());
        allR.insert(allR.end(), r.begin(), r.end());
        for (int presetIndex : {1, 2, 0}) {
            engine.applyPreset(makePreset(presetIndex), 0.010);
            renderEngineToVectors(engine, framesAt(sr, 0.40), 128, l, r);
            allL.insert(allL.end(), l.begin(), l.end());
            allR.insert(allR.end(), r.begin(), r.end());
        }
        check(engine.reverbConfigSwaps() == 3 &&
                  reverbConfigsEqual(engine.reverb().config(), makePreset(0).reverb),
              "wet preset loads swap the reverb config once each and end on Hall");
        check(countNonFinite(allL, allR) == 0 && engine.reverb().isStateFinite() &&
                  engine.diagnosticToneStealCount() == 0,
              "wet diagnostic tone + config swaps stay finite with no steals or ghost overwrites");
        const int winN = 480;
        std::vector<double> window(static_cast<size_t>(winN), 0.0);
        double wsum = 0.0;
        for (int i = 0; i < winN; ++i) {
            window[static_cast<size_t>(i)] = 0.5 * (1.0 - std::cos(kTwoPi * i / (winN - 1)));
            wsum += window[static_cast<size_t>(i)];
        }
        const int probeBins[] = {20, 25, 30, 40, 60, 80}; // 2, 2.5, 3, 4, 6, 8 kHz
        double peak2k = 0.0;
        const size_t leadIn = static_cast<size_t>(framesAt(sr, 0.010));
        for (size_t start = leadIn; start + static_cast<size_t>(winN) <= allL.size(); start += 240) {
            for (int k : probeBins) {
                double re = 0.0;
                double im = 0.0;
                const double w = kTwoPi * static_cast<double>(k) / static_cast<double>(winN);
                for (int n = 0; n < winN; ++n) {
                    const double v = 0.5 * (static_cast<double>(allL[start + static_cast<size_t>(n)]) +
                                            static_cast<double>(allR[start + static_cast<size_t>(n)])) *
                                     window[static_cast<size_t>(n)];
                    re += v * std::cos(w * n);
                    im += v * std::sin(w * n);
                }
                peak2k = std::max(peak2k, 2.0 * std::sqrt(re * re + im * im) / wsum);
            }
        }
        const double db = 20.0 * std::log10(std::max(1.0e-30, peak2k));
        check(db <= -70.0,
              "wet diagnostic tone with applyPreset config swaps: >=2 kHz splatter <= -70 dBFS after lead-in");
    }
}

void testBitExactFastPaths() {
    std::cout << "Steady-state fast paths\n";
    {
        // renderBlock must be bit-identical to processSample for all mode
        // counts (including the 6-mode twin path and scalar tails) and frame
        // sizes.
        bool identical = true;
        for (int count : {1, 2, 3, 4, 5, 6, 7, 8, 15, 18, 24, 32, 48}) {
            std::vector<ModeSpec> specs(static_cast<size_t>(count));
            for (int m = 0; m < count; ++m) {
                specs[static_cast<size_t>(m)] = {110.0 * (m + 1), 0.05 / (m + 1), 0.8 + 0.1 * m};
            }
            ModalBank blockBank;
            ModalBank sampleBank;
            blockBank.configure(specs.data(), count, 48000.0, 0.75f);
            sampleBank.configure(specs.data(), count, 48000.0, 0.75f);
            blockBank.trigger(1.0);
            sampleBank.trigger(1.0);
            for (int frames : {1, 7, 128, 255, 256, 257}) {
                std::vector<float> block(static_cast<size_t>(frames), 0.0f);
                blockBank.renderBlock(block.data(), frames);
                for (int i = 0; i < frames; ++i) {
                    const float sample = sampleBank.processSample();
                    if (std::memcmp(&block[static_cast<size_t>(i)], &sample, sizeof(float)) != 0) {
                        identical = false;
                    }
                }
            }
        }
        check(identical, "ModalBank::renderBlock is bit-identical to processSample for all counts and frame sizes");
    }
    {
        BodyResonator direct;
        BodyResonator captured;
        direct.prepare(48000.0);
        captured.prepare(48000.0);
        const BodyResonanceSpec specs[4] = {
            {92.0, 1.8, 0.4f}, {176.0, 2.2, 0.5f}, {315.0, 1.5, 0.3f}, {640.0, 1.0, 0.2f}};
        direct.configure(specs, 4, 0.35f);
        captured.configure(specs, 4, 0.35f);
        BodyResonator::State state = captured.captureState();
        bool same = true;
        for (int i = 0; i < 4096; ++i) {
            const float x = (i < 64) ? static_cast<float>((i * 37) % 23) * 0.05f - 0.5f : 0.0f;
            const float expected = direct.process(x);
            const float actual = BodyResonator::processWith(state, x);
            if (std::memcmp(&expected, &actual, sizeof(float)) != 0) {
                same = false;
            }
        }
        captured.restoreState(state);
        for (int i = 0; i < 512; ++i) {
            const float expected = direct.process(0.125f);
            const float actual = captured.process(0.125f);
            if (std::memcmp(&expected, &actual, sizeof(float)) != 0) {
                same = false;
            }
        }
        check(same, "BodyResonator::processWith and restoreState are bit-identical to process");
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string jsonPath;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--json" && i + 1 < argc) {
            jsonPath = argv[++i];
        }
    }
    std::cout << "film_core_tests\n";
    testModalBank();
    testFeltPiano();
    testRealismFeatures();
    testPercussionAndPluckBasics();
    testPluckLoopStability();
    testPluckHighRegister();
    testPolyInstrument();
    testReverb();
    testEngineDeterminismAndRates();
    testEnginePrefilledBuffer();
    testMemoryAndCleanProbeTools();
    testEngineNoAllocations();
    testTuningTables();
    testModalRetune();
    testVoicePitchRatio();
    testTestToneTransitions();
    testPresetsAndMacros();
    testPresetStateOwnership();
    testEnginePresetRecall();
    testEngineLiveRetuneBendPresets();
    testEnginePresetTransitions();
    testFdnLfoInterpolation();
    testFdnRestartFade();
    testEngineDiagnosticTonePath();
    testBitExactFastPaths();

    std::cout << (gFailed == 0 ? "PASSED" : "FAILED") << ": " << gPassed << " checks passed, " << gFailed
              << " failed\n";
    if (!jsonPath.empty()) {
        std::error_code ec;
        const std::filesystem::path path(jsonPath);
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        std::ofstream out(jsonPath);
        if (out) {
            out << "{\"checksPassed\": " << gPassed << ", \"checksFailed\": " << gFailed
                << ", \"checksTotal\": " << (gPassed + gFailed) << "}\n";
        } else {
            std::cerr << "Cannot write " << jsonPath << "\n";
            return 1;
        }
    }
    return gFailed == 0 ? 0 : 1;
}
