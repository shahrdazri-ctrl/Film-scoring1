#include "core/alloc_tracker.h"
#include "core/engine.h"
#include "core/fdn16.h"
#include "core/cinematic.h"
#include "core/felt_piano.h"
#include "core/master_chain.h"
#include "core/modal_bank.h"
#include "core/percussion.h"
#include "core/plucked_string.h"
#include "core/preset.h"
#include "core/test_tone_voice.h"
#include "core/tuning.h"
#include "core/voicing_variation.h"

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

    ModeSpec four[4] = {{200.0, 0.30, 1.5}, {400.0, 0.20, 1.2}, {700.0, 0.20, 1.0}, {1100.0, 0.15, 0.9}};
    ModalBank referenceBank;
    ModalBank splitBank;
    referenceBank.configure(four, 4, 48000.0, 1.0f);
    splitBank.configure(four, 4, 48000.0, 1.0f);
    const double sideGains[4] = {0.0, 1.0, 0.0, 1.0};
    splitBank.setSideGains(sideGains, 4);
    referenceBank.trigger(1.0);
    splitBank.trigger(1.0);
    bool totalMatches = true;
    double sideEnergy = 0.0;
    double totalEnergy = 0.0;
    for (int i = 0; i < 2000; ++i) {
        float side = 0.0f;
        const float total = splitBank.processSampleSplit(side);
        const float expected = referenceBank.processSample();
        totalMatches = totalMatches && (std::fabs(total - expected) <= 1.0e-7f);
        sideEnergy += static_cast<double>(side) * side;
        totalEnergy += static_cast<double>(expected) * expected;
    }
    check(totalMatches && sideEnergy > 0.0 && sideEnergy < totalEnergy,
          "ModalBank processSampleSplit keeps the total and returns the side sum");
    ModalBank clearedBank;
    clearedBank.configure(four, 4, 48000.0, 1.0f);
    clearedBank.trigger(1.0);
    float clearedSide = 1.0f;
    (void)clearedBank.processSampleSplit(clearedSide);
    check(clearedSide == 0.0f, "configure clears modal side gains");
}

double measureToneHz(const std::vector<float>& x, double sampleRate, double expectedHz,
                     double startSeconds, double endSeconds);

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
        FeltPianoParams wideParams{};
        wideParams.modes = 48;
        wideParams.felt = 0.72f;
        wideParams.outputLevel = 0.5f;
        FeltPianoInstrument test(48000.0, 4, wideParams);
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
    {
        auto renderVoice = [](const FeltPianoParams& params, uint64_t noteId, int midi, int chunk,
                              int totalFrames, std::vector<float>& l, std::vector<float>& r) {
            FeltPianoVoice voice;
            voice.prepare(48000.0);
            voice.start(noteId, midi, 0.8f, params);
            l.assign(static_cast<size_t>(totalFrames), 0.0f);
            r.assign(static_cast<size_t>(totalFrames), 0.0f);
            for (int pos = 0; pos < totalFrames; pos += chunk) {
                voice.addSamples(l.data() + pos, r.data() + pos, std::min(chunk, totalFrames - pos));
            }
        };
        FeltPianoParams deterministic{};
        deterministic.twinPhaseRandom = 0.5f;
        const int frames = static_cast<int>(framesAt(48000.0, 0.5));
        std::vector<float> aL, aR, bL, bR, zeroL, zeroR, otherL, otherR;
        renderVoice(deterministic, 7, 60, 37, frames, aL, aR);
        renderVoice(deterministic, 7, 60, 128, frames, bL, bR);
        FeltPianoParams aligned{};
        renderVoice(aligned, 7, 60, 128, frames, zeroL, zeroR);
        renderVoice(deterministic, 8, 60, 128, frames, otherL, otherR);
        const bool bufferExact =
            std::memcmp(aL.data(), bL.data(), aL.size() * sizeof(float)) == 0 &&
            std::memcmp(aR.data(), bR.data(), aR.size() * sizeof(float)) == 0;
        const bool phaseDiffers =
            std::memcmp(aL.data(), zeroL.data(), aL.size() * sizeof(float)) != 0 ||
            std::memcmp(aR.data(), zeroR.data(), aR.size() * sizeof(float)) != 0;
        const bool seedDiffers =
            std::memcmp(aL.data(), otherL.data(), aL.size() * sizeof(float)) != 0 ||
            std::memcmp(aR.data(), otherR.data(), aR.size() * sizeof(float)) != 0;
        check(countNonFinite(aL, aR) == 0 && bufferExact && phaseDiffers && seedDiffers,
              "piano twin phase spread is deterministic, seeded, and level-neutral across buffers");
    }
    {
        FeltPianoParams base{};
        base.modes = 1;
        base.hammerNoise = false;
        base.bodyMix = 0.0f;
        check(base.octaveStretchCents == 0.0f && makePreset(0).piano.octaveStretchCents == 0.0f &&
                  makePreset(1).piano.octaveStretchCents == 0.0f && makePreset(2).piano.octaveStretchCents == 0.0f,
              "piano octave stretch defaults to zero");
        auto renderTone = [](const FeltPianoParams& params, int midi, std::vector<float>& l) {
            FeltPianoVoice voice;
            voice.prepare(48000.0);
            voice.start(1, midi, 0.8f, params);
            const int n = static_cast<int>(framesAt(48000.0, 1.4));
            l.assign(static_cast<size_t>(n), 0.0f);
            std::vector<float> r(static_cast<size_t>(n), 0.0f);
            for (int pos = 0; pos < n; pos += 256) {
                voice.addSamples(l.data() + pos, r.data() + pos, std::min(256, n - pos));
            }
        };
        FeltPianoParams stretched = base;
        stretched.octaveStretchCents = 12.0f;
        std::vector<float> flatL, stretchL;
        renderTone(base, 84, flatL);
        renderTone(stretched, 84, stretchL);
        const double flatHz = measureToneHz(flatL, 48000.0, midiToHz(84.0), 0.2, 1.2);
        const double expectedStretch = midiToHz(84.0) * std::exp2(12.0 * ((84.0 - 69.0) / 12.0) / 1200.0);
        const double stretchHz = measureToneHz(stretchL, 48000.0, expectedStretch, 0.2, 1.2);
        check(std::fabs(centsBetween(flatHz, midiToHz(84.0))) < 0.5 &&
                  std::fabs(centsBetween(stretchHz, expectedStretch)) < 2.0,
              "piano optional octave stretch moves the fundamental by the design cents");
        FeltPianoParams bodyBase = base;
        bodyBase.bodyMix = 0.8f;
        FeltPianoParams lowBody = bodyBase;
        lowBody.bodyScale = 0.5f;
        FeltPianoParams highBody = bodyBase;
        highBody.bodyScale = 1.5f;
        std::vector<float> lowBodyL, highBodyL;
        renderTone(lowBody, 60, lowBodyL);
        renderTone(highBody, 60, highBodyL);
        const double lowBodyHz = measureToneHz(lowBodyL, 48000.0, midiToHz(60.0), 0.2, 1.2);
        const double highBodyHz = measureToneHz(highBodyL, 48000.0, midiToHz(60.0), 0.2, 1.2);
        double bodyColourDiff = 0.0;
        for (size_t i = 0; i < lowBodyL.size(); ++i) {
            bodyColourDiff += std::fabs(lowBodyL[i] - highBodyL[i]);
        }
        check(std::fabs(centsBetween(lowBodyHz, midiToHz(60.0))) < 0.5 &&
                  std::fabs(centsBetween(highBodyHz, midiToHz(60.0))) < 0.5 &&
                  bodyColourDiff > 1.0e-3,
              "piano bodyScale shifts soundboard colour without moving pitch");
    }
    {
        // Twin-bearing piano voices pass through the twin soundboard body; the
        // body mix must change the rendered twin colour without breaking
        // determinism or finiteness.
        auto renderVoice = [](const FeltPianoParams& params, std::vector<float>& l,
                              std::vector<float>& r) {
            FeltPianoVoice voice;
            voice.prepare(48000.0);
            voice.start(11, 60, 0.8f, params);
            const int totalFrames = static_cast<int>(framesAt(48000.0, 0.4));
            l.assign(static_cast<size_t>(totalFrames), 0.0f);
            r.assign(static_cast<size_t>(totalFrames), 0.0f);
            for (int pos = 0; pos < totalFrames; pos += 128) {
                voice.addSamples(l.data() + pos, r.data() + pos,
                                 std::min(128, totalFrames - pos));
            }
            check(voice.twinModeCount() == 8,
                  "default piano carries 8 unison twin modes");
        };
        FeltPianoParams dryBody{};
        dryBody.hammerNoise = false;
        dryBody.bodyMix = 0.0f;
        dryBody.twinPhaseRandom = 0.5f;
        FeltPianoParams coloured = dryBody;
        coloured.bodyMix = 0.6f;
        std::vector<float> dryL, dryR, bodyL, bodyR, repeatL, repeatR;
        renderVoice(dryBody, dryL, dryR);
        renderVoice(coloured, bodyL, bodyR);
        renderVoice(coloured, repeatL, repeatR);
        double diffEnergy = 0.0;
        double refEnergy = 0.0;
        for (size_t i = 0; i < dryL.size(); ++i) {
            const double dl = static_cast<double>(bodyL[i]) - static_cast<double>(dryL[i]);
            const double dr = static_cast<double>(bodyR[i]) - static_cast<double>(dryR[i]);
            diffEnergy += dl * dl + dr * dr;
            refEnergy += static_cast<double>(bodyL[i]) * bodyL[i] +
                         static_cast<double>(bodyR[i]) * bodyR[i];
        }
        const bool bodyExact =
            std::memcmp(bodyL.data(), repeatL.data(), bodyL.size() * sizeof(float)) == 0 &&
            std::memcmp(bodyR.data(), repeatR.data(), bodyR.size() * sizeof(float)) == 0;
        const double relativeDiff = std::sqrt(diffEnergy / std::max(refEnergy, 1.0e-30));
        check(countNonFinite(bodyL, bodyR) == 0 && bodyExact && relativeDiff > 0.01 && relativeDiff < 2.0,
              "piano twin body colour changes the output deterministically");
    }
}

void testPianoSustainAndSympatheticBus() {
    std::cout << "Piano sustain pedal and shared sympathetic bus\n";
    const double sr = 48000.0;
    {
        SympatheticStringBus bus;
        bus.prepare(sr);
        check(bus.stringCount() == 24 && bus.tuningTable() == TuningTable::TwelveTet &&
                  bus.enabled() && !bus.pedalDown(),
              "sympathetic bus prepares 24 tuned strings with pedal up");

        auto renderBus = [&](bool pedal, bool& finiteOut, double& tailRms, double& peakOut) {
            SympatheticStringBus b;
            b.prepare(sr);
            b.setLevel(1.0f);
            b.setPedal(pedal);
            const int driveFrames = static_cast<int>(framesAt(sr, 0.30));
            const int tailStart = driveFrames + static_cast<int>(framesAt(sr, 0.15));
            const int totalFrames = static_cast<int>(framesAt(sr, 0.90));
            std::vector<float> blkL(128, 0.0f);
            std::vector<float> blkR(128, 0.0f);
            double tailEnergy = 0.0;
            peakOut = 0.0;
            finiteOut = true;
            for (int pos = 0; pos < totalFrames; pos += 128) {
                const int n = std::min(128, totalFrames - pos);
                for (int i = 0; i < n; ++i) {
                    const int frame = pos + i;
                    const double t = static_cast<double>(frame) / sr;
                    const double drive = frame < driveFrames
                        ? 0.1 * std::sin(kTwoPi * midiToHz(60.0) * t) : 0.0;
                    blkL[static_cast<size_t>(i)] = static_cast<float>(drive);
                    blkR[static_cast<size_t>(i)] = static_cast<float>(drive);
                }
                b.addSamples(blkL.data(), blkR.data(), n);
                for (int i = 0; i < n; ++i) {
                    const float l = blkL[static_cast<size_t>(i)];
                    const float r = blkR[static_cast<size_t>(i)];
                    finiteOut = finiteOut && std::isfinite(l) && std::isfinite(r);
                    peakOut = std::max(peakOut, std::max(std::fabs(static_cast<double>(l)),
                                                          std::fabs(static_cast<double>(r))));
                    if (pos + i >= tailStart) {
                        tailEnergy += static_cast<double>(l) * l + static_cast<double>(r) * r;
                    }
                }
            }
            tailRms = std::sqrt(tailEnergy / static_cast<double>(2 * (totalFrames - tailStart)));
        };
        bool finiteOpen = true;
        bool finiteShut = true;
        double tailOpen = 0.0;
        double tailShut = 0.0;
        double peakOpen = 0.0;
        double peakShut = 0.0;
        renderBus(true, finiteOpen, tailOpen, peakOpen);
        renderBus(false, finiteShut, tailShut, peakShut);
        check(finiteOpen && finiteShut && peakOpen < 0.5 && peakShut < 0.5,
              "sympathetic bus output is finite and bounded with pedal up and down");
        check(tailOpen > 1.0e-5 && tailOpen > tailShut * 8.0,
              "sympathetic bus rings long with pedal down and damps with pedal up");
        bus.reset();
        check(bus.statePeak() == 0.0 && !bus.isActive(), "sympathetic bus reset clears string state");
        bus.setLevel(0.0f);
        std::vector<float> bypassL(256, 0.125f);
        std::vector<float> bypassR(256, -0.0625f);
        const std::vector<float> bypassOrigL = bypassL;
        const std::vector<float> bypassOrigR = bypassR;
        bus.addSamples(bypassL.data(), bypassR.data(), 256);
        check(!bus.enabled() && !bus.isActive() && bypassL == bypassOrigL && bypassR == bypassOrigR,
              "sympatheticLevel = 0 bypasses the shared bus unchanged");
        bus.setLevel(1.0f);
        bus.setTuningTable(TuningTable::QuarterCommaMeantone);
        std::vector<float> tunedL(512, 0.0f);
        std::vector<float> tunedR(512, 0.0f);
        for (int i = 0; i < 512; ++i) {
            const double t = static_cast<double>(i) / sr;
            tunedL[static_cast<size_t>(i)] = static_cast<float>(0.1 * std::sin(kTwoPi * midiToHz(60.0) * t));
            tunedR[static_cast<size_t>(i)] = tunedL[static_cast<size_t>(i)];
        }
        bus.addSamples(tunedL.data(), tunedR.data(), 512);
        check(bus.tuningTable() == TuningTable::QuarterCommaMeantone && bus.isStateFinite() &&
                  bus.statePeak() > 0.0,
              "sympathetic bus retunes from the active tuning table");
        auto renderTunedBus = [&](TuningTable table, std::vector<float>& l, std::vector<float>& r) {
            SympatheticStringBus tunedBus;
            tunedBus.prepare(sr);
            tunedBus.setLevel(1.0f);
            tunedBus.setPedal(true);
            tunedBus.setTuningTable(table);
            const int total = static_cast<int>(framesAt(sr, 0.75));
            const int drive = static_cast<int>(framesAt(sr, 0.10));
            l.assign(static_cast<size_t>(total), 0.0f);
            r.assign(static_cast<size_t>(total), 0.0f);
            for (int pos = 0; pos < total; pos += 256) {
                const int n = std::min(256, total - pos);
                for (int i = 0; i < n; ++i) {
                    const int frame = pos + i;
                    const double v = frame < drive
                        ? 0.1 * std::sin(kTwoPi * midiToHz(60.0) * static_cast<double>(frame) / sr) : 0.0;
                    l[static_cast<size_t>(frame)] = static_cast<float>(v);
                    r[static_cast<size_t>(frame)] = static_cast<float>(v);
                }
                tunedBus.addSamples(l.data() + pos, r.data() + pos, n);
            }
        };
        std::vector<float> tetL, tetR, justL, justR;
        renderTunedBus(TuningTable::TwelveTet, tetL, tetR);
        renderTunedBus(TuningTable::FiveLimitJust, justL, justR);
        double tuneDiff = 0.0;
        double tuneRef = 0.0;
        for (size_t i = 0; i < tetL.size(); ++i) {
            const double dl = static_cast<double>(tetL[i]) - justL[i];
            const double dr = static_cast<double>(tetR[i]) - justR[i];
            tuneDiff += dl * dl + dr * dr;
            tuneRef += static_cast<double>(tetL[i]) * tetL[i] + static_cast<double>(tetR[i]) * tetR[i];
        }
        check(tuneRef > 0.0 && tuneDiff / std::max(tuneRef, 1.0e-30) > 1.0e-4,
              "sympathetic bus resonance changes with the active tuning table");
        SympatheticStringBus idleBus;
        idleBus.prepare(sr);
        idleBus.setLevel(1.0f);
        idleBus.setPedal(false);
        idleBus.reset();
        std::vector<float> idleL(64, 0.0f), idleR(64, 0.0f);
        for (int i = 0; i < 64; ++i) {
            idleL[static_cast<size_t>(i)] = 0.1f * static_cast<float>(std::sin(kTwoPi * midiToHz(60.0) * i / sr));
            idleR[static_cast<size_t>(i)] = idleL[static_cast<size_t>(i)];
        }
        idleBus.addSamples(idleL.data(), idleR.data(), 64);
        const bool idleStarted = idleBus.isActive();
        for (int chunk = 0; chunk < 3200; ++chunk) {
            std::fill(idleL.begin(), idleL.end(), 0.0f);
            std::fill(idleR.begin(), idleR.end(), 0.0f);
            idleBus.addSamples(idleL.data(), idleR.data(), 64);
        }
        check(idleStarted && !idleBus.isActive() && idleBus.statePeak() == 0.0 && idleBus.isStateFinite(),
              "shared bus returns to idle after its damped tail decays");
    }
    {
        FeltPianoParams quietParams{};
        quietParams.sympatheticLevel = 0.0f;
        FeltPianoInstrument quiet(48000.0, 4, quietParams);
        FeltPianoInstrument full(48000.0, 4, FeltPianoParams{});
        check(quiet.sympatheticStringCount() == 24 && full.sympatheticStringCount() == 24 &&
                  !quiet.sympatheticBus().enabled() && full.sympatheticBus().enabled(),
              "piano instrument owns one shared 24-string sympathetic bus");
        FeltPianoVoice quietVoice;
        quietVoice.prepare(48000.0);
        quietVoice.start(1, 60, 0.8f, quietParams);
        check(quietVoice.mainModeCount() == 32 && quietVoice.twinModeCount() == 8,
              "sympatheticLevel = 0 keeps all 8 unison twins");
        quiet.noteOn(1, 60, 0.8f);
        full.noteOn(1, 60, 0.8f);
        const int totalFrames = static_cast<int>(framesAt(sr, 0.4));
        std::vector<float> ql(totalFrames, 0.0f), qr(totalFrames, 0.0f);
        std::vector<float> fl(totalFrames, 0.0f), fr(totalFrames, 0.0f);
        for (int pos = 0; pos < totalFrames; pos += 256) {
            const int n = std::min(256, totalFrames - pos);
            quiet.addSamples(ql.data() + pos, qr.data() + pos, n);
            full.addSamples(fl.data() + pos, fr.data() + pos, n);
        }
        double diffEnergy = 0.0;
        double refEnergy = 0.0;
        for (int i = 0; i < totalFrames; ++i) {
            const auto ui = static_cast<size_t>(i);
            const double dl = static_cast<double>(fl[ui]) - static_cast<double>(ql[ui]);
            const double dr = static_cast<double>(fr[ui]) - static_cast<double>(qr[ui]);
            diffEnergy += dl * dl + dr * dr;
            refEnergy += static_cast<double>(fl[ui]) * fl[ui] + static_cast<double>(fr[ui]) * fr[ui];
        }
        check(countNonFinite(fl, fr) == 0 && countNonFinite(ql, qr) == 0 &&
                  full.sympatheticBusActive() && !quiet.sympatheticBusActive() &&
                  diffEnergy / std::max(refEnergy, 1.0e-30) > 1.0e-4,
              "shared sympathetic bus changes the piano output when enabled");
        full.setParams(quietParams);
        check(!full.sympatheticBus().enabled(), "piano setParams updates the shared bus level");
        full.setBusTuningTable(TuningTable::FiveLimitJust);
        check(full.tuningTable() == TuningTable::FiveLimitJust, "piano instrument passes tuning to the bus");
    }
    {
        FeltPianoInstrument inst(48000.0, 4, FeltPianoParams{});
        inst.setSustainPedal(true);
        inst.noteOn(7, 60, 0.8f);
        std::vector<float> l(5120, 0.0f);
        std::vector<float> r(5120, 0.0f);
        for (int i = 0; i < 4; ++i) {
            inst.addSamples(l.data(), r.data(), 512);
        }
        check(inst.sustainPedalDown() && inst.noteOff(7) == 1 && inst.sustainedVoiceCount() == 1 &&
                  inst.sympatheticBus().pedalDown(),
              "piano pedal-down note-off holds the voice");
        for (int i = 0; i < 53; ++i) {
            inst.addSamples(l.data(), r.data(), 512);
        }
        check(inst.activeVoiceCount() == 1 && inst.sustainedVoiceCount() == 1,
              "sustained piano voice keeps sounding after its key is released");
        inst.setSustainPedal(false);
        check(!inst.sustainPedalDown() && inst.sustainedVoiceCount() == 0 &&
                  !inst.sympatheticBus().pedalDown(),
              "piano pedal-up releases sustained voices and re-damps the bus");
        for (int i = 0; i < 100; ++i) {
            inst.addSamples(l.data(), r.data(), 512);
        }
        check(inst.activeVoiceCount() == 0 && countNonFinite(l, r) == 0,
              "piano sustained voice frees after pedal-up release");
        inst.setBusTuningTable(TuningTable::QuarterCommaMeantone);
        check(inst.tuningTable() == TuningTable::QuarterCommaMeantone,
              "piano instrument tracks its tuning table for the shared bus");
    }
    {
        EngineConfig cfg;
        cfg.sampleRate = sr;
        cfg.pianoVoices = 8;
        cfg.reverbEnabled = false;
        const uint64_t offFrame = framesAt(sr, 0.10);
        const uint64_t pedalUpFrame = framesAt(sr, 0.65);
        const uint64_t totalFrames = framesAt(sr, 1.4);
        PrototypeEngine ped(cfg);
        PrototypeEngine dry(cfg);
        ped.scheduleSustainPedal(0, true);
        ped.scheduleNote(0, kLanePiano, 60, 0.8f, offFrame);
        ped.scheduleSustainPedal(pedalUpFrame, false);
        dry.scheduleNote(0, kLanePiano, 60, 0.8f, offFrame);
        std::vector<float> pl, pr, dl, dr;
        renderEngineToVectors(ped, totalFrames, 128, pl, pr);
        renderEngineToVectors(dry, totalFrames, 128, dl, dr);
        const uint64_t winA = framesAt(sr, 0.25);
        const uint64_t winB = framesAt(sr, 0.55);
        double pedEnergy = 0.0;
        double dryEnergy = 0.0;
        for (uint64_t i = winA; i < winB; ++i) {
            const auto ui = static_cast<size_t>(i);
            pedEnergy += static_cast<double>(pl[ui]) * pl[ui] + static_cast<double>(pr[ui]) * pr[ui];
            dryEnergy += static_cast<double>(dl[ui]) * dl[ui] + static_cast<double>(dr[ui]) * dr[ui];
        }
        check(ped.eventCount() == 4 && ped.pendingEventCount() == 0 &&
                  !ped.sustainPedalDown() && !dry.sustainPedalDown(),
              "engine applies scheduled sustain pedal events");
        check(pedEnergy > dryEnergy * 4.0 && countNonFinite(pl, pr) == 0,
              "engine pedal-down keeps energy after the scheduled note-off");
        check(ped.activeVoiceCount(kLanePiano) == 0 && dry.activeVoiceCount(kLanePiano) == 0,
              "engine frees pedal-held piano voice after pedal-up");

        PrototypeEngine ped64(cfg);
        ped64.scheduleSustainPedal(0, true);
        ped64.scheduleNote(0, kLanePiano, 60, 0.8f, offFrame);
        ped64.scheduleSustainPedal(pedalUpFrame, false);
        std::vector<float> pl64, pr64;
        renderEngineToVectors(ped64, totalFrames, 64, pl64, pr64);
        const bool bufferExact =
            std::memcmp(pl.data(), pl64.data(), pl.size() * sizeof(float)) == 0 &&
            std::memcmp(pr.data(), pr64.data(), pr.size() * sizeof(float)) == 0;
        check(bufferExact, "engine sustain pedal render is buffer-size invariant");

        ped.reset();
        std::vector<float> rl, rr;
        renderEngineToVectors(ped, totalFrames, 128, rl, rr);
        const bool resetExact =
            std::memcmp(pl.data(), rl.data(), pl.size() * sizeof(float)) == 0 &&
            std::memcmp(pr.data(), rr.data(), pr.size() * sizeof(float)) == 0;
        check(resetExact && !ped.sustainPedalDown(), "engine reset replays scheduled pedal score bit-identically");

        const uint64_t sameFrame = framesAt(sr, 0.20);
        const uint64_t orderFrames = framesAt(sr, 0.60);
        PrototypeEngine noteFirst(cfg);
        PrototypeEngine pedalFirst(cfg);
        noteFirst.scheduleNoteOn(0, kLanePiano, 60, 0.8f);
        noteFirst.scheduleNoteOff(sameFrame, kLanePiano, 60);
        noteFirst.scheduleSustainPedal(sameFrame, true);
        pedalFirst.scheduleNoteOn(0, kLanePiano, 60, 0.8f);
        pedalFirst.scheduleSustainPedal(sameFrame, true);
        pedalFirst.scheduleNoteOff(sameFrame, kLanePiano, 60);
        std::vector<float> nfL, nfR, pfL, pfR;
        renderEngineToVectors(noteFirst, orderFrames, 128, nfL, nfR);
        renderEngineToVectors(pedalFirst, orderFrames, 128, pfL, pfR);
        double nfEnergy = 0.0;
        double pfEnergy = 0.0;
        for (uint64_t i = sameFrame + framesAt(sr, 0.05); i < orderFrames; ++i) {
            const auto ui = static_cast<size_t>(i);
            nfEnergy += static_cast<double>(nfL[ui]) * nfL[ui] + static_cast<double>(nfR[ui]) * nfR[ui];
            pfEnergy += static_cast<double>(pfL[ui]) * pfL[ui] + static_cast<double>(pfR[ui]) * pfR[ui];
        }
        check(pfEnergy > nfEnergy * 4.0 && countNonFinite(nfL, nfR) == 0 &&
                  countNonFinite(pfL, pfR) == 0,
              "engine sustain pedal same-frame order follows schedule order");

        PrototypeEngine cleared(cfg);
        cleared.scheduleSustainPedal(0, true);
        cleared.scheduleNote(0, kLanePiano, 60, 0.8f, offFrame);
        std::vector<float> cl0, cr0;
        renderEngineToVectors(cleared, framesAt(sr, 0.30), 128, cl0, cr0);
        const bool heldBefore = cleared.sustainPedalDown() && cleared.activeVoiceCount(kLanePiano) == 1;
        cleared.clearEvents();
        const bool pedalCleared = !cleared.sustainPedalDown() && cleared.pendingEventCount() == 0;
        std::vector<float> cl1, cr1;
        renderEngineToVectors(cleared, framesAt(sr, 1.20), 128, cl1, cr1);
        check(heldBefore && pedalCleared && cleared.activeVoiceCount(kLanePiano) == 0 &&
                  countNonFinite(cl1, cr1) == 0,
              "engine clearEvents returns pedal up and releases active piano voices");

        PrototypeEngine busTune(cfg);
        busTune.setTuningTable(TuningTable::FiveLimitJust);
        const bool directTuning = busTune.pianoTuningTable() == TuningTable::FiveLimitJust &&
                                  busTune.tuningTable() == TuningTable::FiveLimitJust;
        busTune.applyPreset(makePreset(2), 0.0);
        check(directTuning && busTune.pianoTuningTable() == TuningTable::QuarterCommaMeantone,
              "engine tuning and preset application update the shared piano bus");

        ped.reset();
        std::vector<float> blkL(128, 0.0f), blkR(128, 0.0f);
        resetTrackedAllocations();
        setAllocationTracking(true);
        for (uint64_t pos = 0; pos < totalFrames; pos += 128) {
            const int n = static_cast<int>(std::min<uint64_t>(128, totalFrames - pos));
            for (int i = 0; i < n; ++i) {
                blkL[static_cast<size_t>(i)] = 0.0f;
                blkR[static_cast<size_t>(i)] = 0.0f;
            }
            ped.renderAdd(blkL.data(), blkR.data(), n);
        }
        setAllocationTracking(false);
        check(trackedAllocations() == 0, "engine sustain pedal and shared bus render allocate nothing");
    }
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
        BodyResonatorT<8> wideBody;
        wideBody.prepare(48000.0);
        const BodyResonanceSpec wideSpecs[6] = {
            {92.0, 1.6, 0.4f}, {176.0, 1.9, 0.5f}, {315.0, 2.1, 0.4f},
            {640.0, 1.5, 0.3f}, {1180.0, 1.8, 0.2f}, {2450.0, 2.2, 0.1f},
        };
        wideBody.configure(wideSpecs, 6, 0.2f);
        float wideOut = 0.0f;
        for (int i = 0; i < 64; ++i) {
            wideOut = wideBody.process(i == 0 ? 1.0f : 0.0f);
        }
        check(body.bandCount() == 2 && wideBody.bandCount() == 6 && std::isfinite(wideOut),
              "body resonator skips invalid bands, clamps to capacity and supports eight bands");
        wideBody.prepare(96000.0);
        check(wideBody.bandCount() == 0 && wideBody.process(0.42f) == 0.42f,
              "body resonator prepare clears bands and passes input until configured");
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
              "full piano builds 32 main partials and 8 unison twins");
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
        FeltPianoParams reduced{};
        reduced.modes = 2;
        voice.start(4, 60, 0.8f, reduced);
        check(voice.mainModeCount() == 2 && voice.twinModeCount() == 2,
              "modes = 2 carries two unison twins");
        reduced.modes = 24;
        voice.start(5, 60, 0.8f, reduced);
        check(voice.mainModeCount() == 24 && voice.twinModeCount() == 6,
              "modes = 24 carries six unison twins for the fast path");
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
        // Verified circular-membrane Bessel-zero ratios, with only the eight
        // non-radial doublets split. Radial m = 0 modes stay single and unsplit.
        struct ExpectedMembraneMode {
            double ratio;
            double split;
            bool radial;
        };
        const ExpectedMembraneMode expected[16] = {
            {1.000000, 0.0000, true},  {1.593341, 0.0045, false}, {2.135549, 0.0060, false},
            {2.295417, 0.0000, true},  {2.653066, 0.0035, false}, {2.917295, 0.0050, false},
            {3.155465, 0.0070, false}, {3.500147, 0.0040, false}, {3.598485, 0.0000, true},
            {3.647451, 0.0055, false}, {4.058932, 0.0042, false}, {4.131738, 0.0000, false},
            {4.230439, 0.0000, false}, {4.601045, 0.0000, false}, {4.610052, 0.0000, false},
            {4.831885, 0.0000, false}};
        MembraneVoice probe;
        probe.prepare(48000.0);
        MembraneParams probeParams{};
        probe.start(1, 48, 0.75f, probeParams);
        int expectedIndex = 0;
        int splitCount = 0;
        bool ratiosMatch = true;
        bool splitFlagsMatch = true;
        bool radialUnsplit = true;
        for (int k = 0; k < 16; ++k) {
            const ExpectedMembraneMode& mode = expected[k];
            ratiosMatch = ratiosMatch &&
                          std::fabs(probe.modalModeRatio(expectedIndex) - mode.ratio) < 1.0e-5;
            splitFlagsMatch = splitFlagsMatch && !probe.modalModeIsSide(expectedIndex);
            if (mode.radial) {
                // A radial mode must be followed by the next base mode, never
                // by a split partner.
                radialUnsplit = radialUnsplit &&
                                (k == 15 || std::fabs(probe.modalModeRatio(expectedIndex + 1) -
                                                      expected[k + 1].ratio) < 1.0e-5);
            } else if (mode.split > 0.0) {
                ++expectedIndex;
                const double twinRatio = mode.ratio * (1.0 + mode.split);
                ratiosMatch = ratiosMatch &&
                              std::fabs(probe.modalModeRatio(expectedIndex) - twinRatio) < 1.0e-5;
                splitFlagsMatch = splitFlagsMatch && probe.modalModeIsSide(expectedIndex);
                ++splitCount;
            }
            ++expectedIndex;
        }
        check(probe.modalModeCount() == 24 && expectedIndex == 24 && splitCount == 8 &&
                  ratiosMatch && splitFlagsMatch && radialUnsplit,
              "membrane uses Bessel-zero ratios and splits only non-radial doublets");
    }
    {
        auto correlation = [](const std::vector<float>& l, const std::vector<float>& r) {
            const size_t a = static_cast<size_t>(framesAt(48000.0, 0.03));
            double dot = 0.0, el = 0.0, er = 0.0;
            for (size_t i = a; i < l.size(); ++i) {
                dot += static_cast<double>(l[i]) * static_cast<double>(r[i]);
                el += static_cast<double>(l[i]) * static_cast<double>(l[i]);
                er += static_cast<double>(r[i]) * static_cast<double>(r[i]);
            }
            return dot / std::sqrt(std::max(el * er, 1.0e-30));
        };
        auto monoEnergy = [](const std::vector<float>& l, const std::vector<float>& r) {
            double energy = 0.0;
            for (size_t i = 0; i < l.size(); ++i) {
                const double m = 0.5 * (static_cast<double>(l[i]) + static_cast<double>(r[i]));
                energy += m * m;
            }
            return energy;
        };
        auto renderPerc = [](int lane, float spread, std::vector<float>& l, std::vector<float>& r) {
            const size_t n = static_cast<size_t>(framesAt(48000.0, 0.60));
            l.assign(n, 0.0f);
            r.assign(n, 0.0f);
            if (lane == 0) {
                MalletVoice voice;
                MalletParams params{};
                params.stereoSpread = spread;
                voice.prepare(48000.0);
                voice.start(1, 60, 0.75f, params);
                for (size_t pos = 0; pos < n; pos += 128) {
                    voice.addSamples(l.data() + pos, r.data() + pos,
                                     static_cast<int>(std::min<size_t>(128, n - pos)));
                }
            } else {
                MembraneVoice voice;
                MembraneParams params{};
                params.stereoSpread = spread;
                voice.prepare(48000.0);
                voice.start(1, 48, 0.75f, params);
                for (size_t pos = 0; pos < n; pos += 128) {
                    voice.addSamples(l.data() + pos, r.data() + pos,
                                     static_cast<int>(std::min<size_t>(128, n - pos)));
                }
            }
        };
        std::vector<float> m0l, m0r, m1l, m1r, n0l, n0r, n1l, n1r;
        renderPerc(0, 0.0f, m0l, m0r);
        renderPerc(0, 0.35f, m1l, m1r);
        renderPerc(1, 0.0f, n0l, n0r);
        renderPerc(1, 0.12f, n1l, n1r);
        const double malletMonoRatio = monoEnergy(m1l, m1r) / std::max(monoEnergy(m0l, m0r), 1.0e-30);
        const double membraneMonoRatio = monoEnergy(n1l, n1r) / std::max(monoEnergy(n0l, n0r), 1.0e-30);
        check(countNonFinite(m1l, m1r) == 0 && correlation(m0l, m0r) > 0.9999 &&
                  correlation(m1l, m1r) < 0.99 && malletMonoRatio > 0.98 && malletMonoRatio < 1.02,
              "mallet doublet routing widens the dry image with mono-neutral level");
        check(countNonFinite(n1l, n1r) == 0 && correlation(n0l, n0r) > 0.9999 &&
                  correlation(n1l, n1r) < 0.99 && membraneMonoRatio > 0.98 && membraneMonoRatio < 1.02,
              "membrane doublet routing widens the dry image with mono-neutral level");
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
        auto renderTone = [](float toneScale, std::vector<float>& l, std::vector<float>& r) {
            PluckedStringVoice voice;
            voice.prepare(48000.0);
            PluckedStringParams params{};
            params.outputLevel = 0.7f;
            params.pickToneScale = toneScale;
            voice.start(1, 60, 0.8f, params);
            const size_t n = static_cast<size_t>(framesAt(48000.0, 0.25));
            l.assign(n, 0.0f);
            r.assign(n, 0.0f);
            for (size_t pos = 0; pos < n; pos += 128) {
                voice.addSamples(l.data() + pos, r.data() + pos,
                                 static_cast<int>(std::min<size_t>(128, n - pos)));
            }
        };
        auto highFrequencyFraction = [](const std::vector<float>& l, const std::vector<float>& r) {
            const double sr = 48000.0;
            const double w0 = 2.0 * 3.14159265358979323846 * 1000.0 / sr;
            const double alpha = std::sin(w0) / (2.0 * 0.7071067811865476);
            const double c = std::cos(w0);
            const double b0 = (1.0 + c) * 0.5;
            const double b1 = -(1.0 + c);
            const double b2 = (1.0 + c) * 0.5;
            const double a0 = 1.0 + alpha;
            const double a1 = -2.0 * c;
            const double a2 = 1.0 - alpha;
            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
            double high = 0.0, total = 0.0;
            for (size_t i = 0; i < l.size(); ++i) {
                const double x = 0.5 * (static_cast<double>(l[i]) + static_cast<double>(r[i]));
                const double hp = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0;
                x2 = x1;
                x1 = x;
                y2 = y1;
                y1 = hp;
                if (i >= 480) {
                    high += hp * hp;
                    total += x * x;
                }
            }
            return high / std::max(total, 1.0e-18);
        };
        std::vector<float> tone05L, tone05R, tone25L, tone25R, tone100L, tone100R;
        renderTone(0.05f, tone05L, tone05R);
        renderTone(0.25f, tone25L, tone25R);
        renderTone(1.0f, tone100L, tone100R);
        double toneDifference = 0.0;
        for (size_t i = 0; i < tone05L.size(); ++i) {
            toneDifference += std::fabs(tone05L[i] - tone25L[i]) + std::fabs(tone05R[i] - tone25R[i]);
        }
        const double high05 = highFrequencyFraction(tone05L, tone05R);
        const double high25 = highFrequencyFraction(tone25L, tone25R);
        const double high100 = highFrequencyFraction(tone100L, tone100R);
        check(countNonFinite(tone05L, tone05R) == 0 && countNonFinite(tone100L, tone100R) == 0 &&
                  toneDifference > 1.0e-3 && high05 < high25 && high25 < high100,
              "pickToneScale 0.05/0.25/1.0 renders distinct tones with rising high-frequency share");
    }
    {
        auto renderPluck = [](const PluckedStringParams& params, std::vector<float>& l,
                               std::vector<float>& r) {
            PluckedStringVoice voice;
            voice.prepare(48000.0);
            voice.start(1, 60, 0.75f, params);
            const size_t n = static_cast<size_t>(framesAt(48000.0, 0.60));
            l.assign(n, 0.0f);
            r.assign(n, 0.0f);
            for (size_t pos = 0; pos < n; pos += 128) {
                voice.addSamples(l.data() + pos, r.data() + pos,
                                 static_cast<int>(std::min<size_t>(128, n - pos)));
            }
        };
        auto correlation = [](const std::vector<float>& l, const std::vector<float>& r) {
            const size_t a = static_cast<size_t>(framesAt(48000.0, 0.05));
            double dot = 0.0, el = 0.0, er = 0.0;
            for (size_t i = a; i < l.size(); ++i) {
                dot += static_cast<double>(l[i]) * static_cast<double>(r[i]);
                el += static_cast<double>(l[i]) * static_cast<double>(l[i]);
                er += static_cast<double>(r[i]) * static_cast<double>(r[i]);
            }
            return dot / std::sqrt(std::max(el * er, 1.0e-30));
        };
        auto monoEnergy = [](const std::vector<float>& l, const std::vector<float>& r) {
            double energy = 0.0;
            for (size_t i = 0; i < l.size(); ++i) {
                const double m = 0.5 * (static_cast<double>(l[i]) + static_cast<double>(r[i]));
                energy += m * m;
            }
            return energy;
        };
        PluckedStringParams neutral{};
        PluckedStringParams wide{};
        wide.stereoSpread = 0.30f;
        std::vector<float> nl, nr, wl, wr;
        renderPluck(neutral, nl, nr);
        renderPluck(wide, wl, wr);
        const double neutralCorr = correlation(nl, nr);
        const double wideCorr = correlation(wl, wr);
        const double monoRatio = monoEnergy(wl, wr) / std::max(monoEnergy(nl, nr), 1.0e-30);
        PluckedStringParams hall{};
        hall.stereoSpread = 0.15f;
        std::vector<float> hl, hr;
        renderPluck(hall, hl, hr);
        const double hallCorr = correlation(hl, hr);
        check(countNonFinite(wl, wr) == 0 && neutralCorr > 0.9999 && wideCorr < 0.99 &&
                  hallCorr < 0.99 && monoRatio > 0.5 && monoRatio < 2.0,
              "pluck stereoSpread adds dry radiation while mono sum stays close");
        PluckedStringVoice probe;
        probe.prepare(48000.0);
        probe.startCleanPathProbe(440.0, 0.25, 2.0, wide);
        std::vector<float> cl(4800, 0.0f), cr(4800, 0.0f);
        probe.addSamples(cl.data(), cr.data(), 4800);
        bool mono = true;
        for (int i = 0; i < 4800; ++i) {
            mono = mono && (cl[static_cast<size_t>(i)] == cr[static_cast<size_t>(i)]);
        }
        check(mono, "pluck clean-path probe ignores stereo radiation");
    }
    {
        auto renderPulse = [](float noiseMix, double pickWidth, std::vector<float>& l,
                              std::vector<float>& r) {
            PluckedStringVoice voice;
            voice.prepare(48000.0);
            PluckedStringParams params{};
            params.pickNoiseMix = noiseMix;
            params.pickWidth = pickWidth;
            voice.start(1, 60, 0.8f, params);
            const size_t n = static_cast<size_t>(framesAt(48000.0, 0.25));
            l.assign(n, 0.0f);
            r.assign(n, 0.0f);
            for (size_t pos = 0; pos < n; pos += 128) {
                voice.addSamples(l.data() + pos, r.data() + pos,
                                 static_cast<int>(std::min<size_t>(128, n - pos)));
            }
        };
        auto highShare = [](const std::vector<float>& l, const std::vector<float>& r) {
            const double sr = 48000.0;
            const double w0 = 2.0 * 3.14159265358979323846 * 1000.0 / sr;
            const double alpha = std::sin(w0) / (2.0 * 0.7071067811865476);
            const double c = std::cos(w0);
            const double b0 = (1.0 + c) * 0.5;
            const double a0 = 1.0 + alpha;
            const double a1 = -2.0 * c;
            const double a2 = 1.0 - alpha;
            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0, high = 0.0, total = 0.0;
            for (size_t i = 0; i < l.size(); ++i) {
                const double x = 0.5 * (static_cast<double>(l[i]) + static_cast<double>(r[i]));
                const double hp = (b0 * x - (1.0 + c) * x1 + b0 * x2 - a1 * y1 - a2 * y2) / a0;
                x2 = x1;
                x1 = x;
                y2 = y1;
                y1 = hp;
                if (i >= 480) {
                    high += hp * hp;
                    total += x * x;
                }
            }
            return high / std::max(total, 1.0e-18);
        };
        std::vector<float> pl0, pr0, pw0, pwr, pm0, pmr;
        renderPulse(0.0f, 0.015, pl0, pr0);
        renderPulse(0.0f, 0.060, pw0, pwr);
        renderPulse(0.4f, 0.015, pm0, pmr);
        const double highNarrow = highShare(pl0, pr0);
        const double highWide = highShare(pw0, pwr);
        double mixDifference = 0.0;
        for (size_t i = 0; i < pl0.size(); ++i) {
            mixDifference += std::fabs(pl0[i] - pm0[i]) + std::fabs(pr0[i] - pmr[i]);
        }
        check(countNonFinite(pl0, pr0) == 0 && countNonFinite(pm0, pmr) == 0 &&
                  peakBoth(pl0, pr0) > 0.01 && highNarrow > highWide && mixDifference > 1.0e-2,
              "pluck pulse excites the string and a narrower pick pulse is brighter");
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

    // Stage C: early reflections, stereo input, and distinct per-space tables.
    {
        auto isPrime = [](int value) {
            if (value < 2) {
                return false;
            }
            for (int d = 2; d * d <= value; ++d) {
                if (value % d == 0) {
                    return false;
                }
            }
            return true;
        };
        const ReverbConfig room = makeRoomConfig();
        const ReverbConfig hall = makeHallConfig();
        const ReverbConfig plate = makePlateConfig();
        bool tablesPrime = true;
        bool tablesDistinct = true;
        const ReverbConfig* sets[3] = {&room, &hall, &plate};
        for (const ReverbConfig* cfg : sets) {
            int maxDelay = 0;
            for (int delay : cfg->baseDelays) {
                tablesPrime = tablesPrime && isPrime(delay);
                maxDelay = std::max(maxDelay, delay);
            }
            tablesPrime = tablesPrime && maxDelay <= 4519;
        }
        for (int a = 0; a < 3; ++a) {
            for (int b = a + 1; b < 3; ++b) {
                tablesDistinct = tablesDistinct && !(sets[a]->baseDelays == sets[b]->baseDelays);
            }
        }
        check(tablesPrime && tablesDistinct, "Room, Hall, and Plate use distinct prime delay tables within 4519");
        check(room.earlyLevel > 0.0f && room.earlyPattern == 1 && room.stereoInput &&
                  hall.earlyLevel > 0.0f && hall.earlyPattern == 2 && hall.stereoInput &&
                  plate.earlyLevel > 0.0f && plate.earlyPattern == 3 && plate.stereoInput,
              "preset spaces configure early reflections and stereo input");

        ReverbConfig clampedEarly = makeHallConfig();
        clampedEarly.earlyLevel = 99.0f;
        clampedEarly.earlyPattern = 99;
        clampedEarly.stereoInput = false;
        const ReverbConfig clampedResult = clampReverbConfig(clampedEarly);
        check(clampedResult.earlyLevel == 2.0f && clampedResult.earlyPattern == 3 && !clampedResult.stereoInput,
              "clampReverbConfig clamps early fields and keeps stereoInput");
        ReverbConfig longStereo = room;
        longStereo.stereoInput = true;
        longStereo.preDelaySeconds = 0.12f;
        const ReverbConfig clampedLongStereo = clampReverbConfig(longStereo);
        ReverbConfig longMono = longStereo;
        longMono.stereoInput = false;
        const ReverbConfig clampedLongMono = clampReverbConfig(longMono);
        check(std::fabs(clampedLongStereo.preDelaySeconds - 0.040f) < 1.0e-7f &&
                  std::fabs(clampedLongMono.preDelaySeconds - 0.12f) < 1.0e-7f,
              "stereo input clamps pre-delay to the 40 ms side ring while mono keeps 190 ms");
        ReverbConfig diffLevel = hall;
        diffLevel.earlyLevel += 0.1f;
        ReverbConfig diffPattern = hall;
        diffPattern.earlyPattern = 1;
        ReverbConfig diffStereo = hall;
        diffStereo.stereoInput = false;
        check(!reverbConfigsEqual(hall, diffLevel) && !reverbConfigsEqual(hall, diffPattern) &&
                  !reverbConfigsEqual(hall, diffStereo),
              "reverbConfigsEqual covers earlyLevel, earlyPattern, and stereoInput");

        auto renderIr = [](const ReverbConfig& cfg, float leftImpulse, float rightImpulse,
                           std::vector<float>& outL, std::vector<float>& outR) {
            const int frames = 24000;
            std::vector<float> inL(static_cast<size_t>(frames), 0.0f);
            std::vector<float> inR(static_cast<size_t>(frames), 0.0f);
            outL.assign(static_cast<size_t>(frames), 0.0f);
            outR.assign(static_cast<size_t>(frames), 0.0f);
            inL[0] = leftImpulse;
            inR[0] = rightImpulse;
            FdnReverb16 reverb;
            reverb.prepare(48000.0);
            reverb.setConfig(cfg);
            reverb.addSamples(inL.data(), inR.data(), outL.data(), outR.data(), frames);
        };
        auto firstArrivalMs = [](const std::vector<float>& l, const std::vector<float>& r) {
            float peak = 0.0f;
            for (size_t i = 0; i < l.size(); ++i) {
                peak = std::max(peak, std::fabs(l[i]));
                peak = std::max(peak, std::fabs(r[i]));
            }
            if (!(peak > 0.0f)) {
                return 1.0e9;
            }
            for (size_t i = 0; i < l.size(); ++i) {
                if (std::fabs(l[i]) >= peak * 1.0e-3f || std::fabs(r[i]) >= peak * 1.0e-3f) {
                    return static_cast<double>(i) * 1000.0 / 48000.0;
                }
            }
            return 1.0e9;
        };
        auto earlyEnergy = [](const std::vector<float>& l, const std::vector<float>& r) {
            double energy = 0.0;
            for (size_t i = 0; i < static_cast<size_t>(framesAt(48000.0, 0.030)) && i < l.size(); ++i) {
                energy += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
            }
            return energy;
        };
        std::vector<float> roomL, roomR, plateL, plateR, hallL, hallR;
        renderIr(room, 1.0f, 1.0f, roomL, roomR);
        renderIr(plate, 1.0f, 1.0f, plateL, plateR);
        renderIr(hall, 1.0f, 1.0f, hallL, hallR);
        ReverbConfig hallLegacy = hall;
        hallLegacy.earlyLevel = 0.0f;
        std::vector<float> legacyAL, legacyAR, legacyBL, legacyBR;
        renderIr(hallLegacy, 1.0f, 1.0f, legacyAL, legacyAR);
        hallLegacy.earlyPattern = 0;
        hallLegacy.stereoInput = false;
        renderIr(hallLegacy, 1.0f, 1.0f, legacyBL, legacyBR);
        const bool legacyExact = std::memcmp(legacyAL.data(), legacyBL.data(), legacyAL.size() * sizeof(float)) == 0 &&
                                 std::memcmp(legacyAR.data(), legacyBR.data(), legacyAR.size() * sizeof(float)) == 0;
        const double roomArrival = firstArrivalMs(roomL, roomR);
        const double plateArrival = firstArrivalMs(plateL, plateR);
        const double hallArrival = firstArrivalMs(hallL, hallR);
        const double legacyArrival = firstArrivalMs(legacyAL, legacyAR);
        check(legacyExact && legacyArrival > 20.0, "earlyLevel 0 reproduces the legacy FDN path");
        check(roomArrival < 10.0 && plateArrival < 10.0 && hallArrival < legacyArrival - 5.0,
              "Room and Plate early reflections arrive in single-digit ms");
        const double roomEarly = earlyEnergy(roomL, roomR);
        const double plateEarly = earlyEnergy(plateL, plateR);
        const double hallEarly = earlyEnergy(hallL, hallR);
        check(roomEarly > plateEarly && plateEarly > hallEarly, "early energy fraction differs by space");

        ReverbConfig roomNoStereo = room;
        roomNoStereo.stereoInput = false;
        std::vector<float> leftOnlyL, leftOnlyR, rightOnlyL, rightOnlyR, monoL, monoR;
        renderIr(room, 1.0f, 0.0f, leftOnlyL, leftOnlyR);
        renderIr(room, 0.0f, 1.0f, rightOnlyL, rightOnlyR);
        double diffEnergy = 0.0;
        double refEnergy = 0.0;
        for (size_t i = 0; i < leftOnlyL.size(); ++i) {
            const double dl = static_cast<double>(leftOnlyL[i]) - rightOnlyL[i];
            const double dr = static_cast<double>(leftOnlyR[i]) - rightOnlyR[i];
            diffEnergy += dl * dl + dr * dr;
            refEnergy += static_cast<double>(leftOnlyL[i]) * leftOnlyL[i] +
                         static_cast<double>(leftOnlyR[i]) * leftOnlyR[i];
        }
        const double stereoDirectionRatio = std::sqrt(diffEnergy / std::max(refEnergy, 1.0e-30));
        renderIr(roomNoStereo, 1.0f, 0.0f, leftOnlyL, leftOnlyR);
        renderIr(roomNoStereo, 0.0f, 1.0f, rightOnlyL, rightOnlyR);
        double monoDiff = 0.0;
        for (size_t i = 0; i < leftOnlyL.size(); ++i) {
            monoDiff = std::max(monoDiff, std::fabs(static_cast<double>(leftOnlyL[i]) - rightOnlyL[i]));
            monoDiff = std::max(monoDiff, std::fabs(static_cast<double>(leftOnlyR[i]) - rightOnlyR[i]));
        }
        check(stereoDirectionRatio > 0.1 && monoDiff == 0.0,
              "stereo input keeps L-only and R-only wet fields different while mono input stays legacy");
        renderIr(hall, 1.0f, 1.0f, monoL, monoR);
        renderIr(diffStereo, 1.0f, 1.0f, leftOnlyL, leftOnlyR);
        double midDiff = 0.0;
        double midRef = 0.0;
        for (size_t i = 0; i < monoL.size(); ++i) {
            midDiff = std::max(midDiff, std::fabs(static_cast<double>(monoL[i]) - leftOnlyL[i]));
            midDiff = std::max(midDiff, std::fabs(static_cast<double>(monoR[i]) - leftOnlyR[i]));
            midRef = std::max(midRef, std::fabs(static_cast<double>(monoL[i])));
        }
        check(midDiff <= midRef * 1.0e-5 + 1.0e-7, "stereo input leaves a centred mono source unchanged");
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
    {
        ModalBank retunedSpread;
        retunedSpread.configure(&spec, 1, sr, 1.0f);
        retunedSpread.retune(5.0);
        retunedSpread.triggerWithPhaseSpread(0.75, 12345ULL, 1.0);
        const ModeSpec highSpec{2200.0, 0.5, 2.0};
        ModalBank referenceSpread;
        referenceSpread.configure(&highSpec, 1, sr, 1.0f);
        referenceSpread.triggerWithPhaseSpread(0.75, 12345ULL, 1.0);
        ModalBank untunedSpread;
        untunedSpread.configure(&spec, 1, sr, 1.0f);
        untunedSpread.triggerWithPhaseSpread(0.75, 12345ULL, 1.0);
        double referenceDifference = 0.0;
        double untunedDifference = 0.0;
        for (int i = 0; i < 8; ++i) {
            const double got = retunedSpread.processSample();
            const double expected = referenceSpread.processSample();
            const double oldBug = untunedSpread.processSample();
            referenceDifference += std::fabs(got - expected);
            untunedDifference += std::fabs(got - oldBug);
        }
        check(referenceDifference < 1.0e-9 && untunedDifference > 1.0e-5,
              "triggerWithPhaseSpread uses the retuned frequency for a retuned bank");
    }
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

bool sameFloatBits(float a, float b) {
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

bool sameDoubleBits(double a, double b) {
    return std::memcmp(&a, &b, sizeof(double)) == 0;
}

bool presetsBitEqual(const EnginePreset& a, const EnginePreset& b) {
    bool ok = a.id == b.id && a.tuning == b.tuning && a.reverbEnabled == b.reverbEnabled &&
              sameFloatBits(a.reverb.rt60, b.reverb.rt60) && sameFloatBits(a.reverb.size, b.reverb.size) &&
              sameFloatBits(a.reverb.damping, b.reverb.damping) &&
              sameFloatBits(a.reverb.preDelaySeconds, b.reverb.preDelaySeconds) &&
              sameFloatBits(a.reverb.diffusion, b.reverb.diffusion) &&
              sameFloatBits(a.reverb.modulationDepthMs, b.reverb.modulationDepthMs) &&
              sameFloatBits(a.reverb.modulationRateHz, b.reverb.modulationRateHz) &&
              sameFloatBits(a.reverb.lowCutHz, b.reverb.lowCutHz) &&
              sameFloatBits(a.reverb.inputGain, b.reverb.inputGain) &&
              sameFloatBits(a.reverb.outputGain, b.reverb.outputGain) &&
              a.reverb.baseDelays == b.reverb.baseDelays && sameFloatBits(a.reverbWet, b.reverbWet) &&
              sameFloatBits(a.outputGain, b.outputGain) && sameFloatBits(a.width, b.width) &&
              sameFloatBits(a.velocityCurve.exponent, b.velocityCurve.exponent) &&
              sameFloatBits(a.motionDepth, b.motionDepth) &&
              sameFloatBits(a.noteVariation, b.noteVariation);
    for (int i = 0; i < kLaneCount; ++i) {
        const auto idx = static_cast<size_t>(i);
        ok = ok && a.lanes[idx].enabled == b.lanes[idx].enabled &&
             sameFloatBits(a.lanes[idx].trimGain, b.lanes[idx].trimGain) &&
             sameFloatBits(a.lanes[idx].reverbSend, b.lanes[idx].reverbSend);
    }
    for (int i = 0; i < kMacroCount; ++i) {
        ok = ok && sameFloatBits(a.macros[static_cast<size_t>(i)], b.macros[static_cast<size_t>(i)]);
    }
    const FeltPianoParams& pa = a.piano;
    const FeltPianoParams& pb = b.piano;
    ok = ok && pa.modes == pb.modes && pa.hammerNoise == pb.hammerNoise && sameFloatBits(pa.felt, pb.felt) &&
         sameFloatBits(pa.hammerNoiseLevel, pb.hammerNoiseLevel) &&
         sameFloatBits(pa.outputLevel, pb.outputLevel) && sameFloatBits(pa.decayScale, pb.decayScale) &&
         sameFloatBits(pa.bodyMix, pb.bodyMix) && sameFloatBits(pa.unisonLevelScale, pb.unisonLevelScale) &&
         sameFloatBits(pa.unisonDetuneScale, pb.unisonDetuneScale) &&
         sameFloatBits(pa.twinPhaseRandom, pb.twinPhaseRandom) &&
         sameFloatBits(pa.attackScale, pb.attackScale) &&
         sameDoubleBits(pa.releaseSeconds, pb.releaseSeconds) &&
         sameFloatBits(pa.damperNoiseScale, pb.damperNoiseScale) &&
         sameFloatBits(pa.stereoSpread, pb.stereoSpread) &&
         sameFloatBits(pa.octaveStretchCents, pb.octaveStretchCents) &&
         sameFloatBits(pa.bodyScale, pb.bodyScale) &&
         sameFloatBits(pa.sympatheticLevel, pb.sympatheticLevel);
    const MalletParams& ma = a.mallet;
    const MalletParams& mb = b.mallet;
    ok = ok && sameFloatBits(ma.hardness, mb.hardness) &&
         sameFloatBits(ma.decaySeconds, mb.decaySeconds) && sameFloatBits(ma.outputLevel, mb.outputLevel) &&
         sameDoubleBits(ma.strikePosition, mb.strikePosition) &&
         sameFloatBits(ma.contactSecondsScale, mb.contactSecondsScale) &&
         sameFloatBits(ma.clickLevelScale, mb.clickLevelScale) && sameFloatBits(ma.bodyMix, mb.bodyMix) &&
         sameFloatBits(ma.bodyScale, mb.bodyScale) && sameDoubleBits(ma.releaseSeconds, mb.releaseSeconds) &&
         sameFloatBits(ma.stereoSpread, mb.stereoSpread);
    const MembraneParams& na = a.membrane;
    const MembraneParams& nb = b.membrane;
    ok = ok && sameFloatBits(na.decaySeconds, nb.decaySeconds) && sameFloatBits(na.damping, nb.damping) &&
         sameFloatBits(na.pitchDrop, nb.pitchDrop) && sameFloatBits(na.noiseLevel, nb.noiseLevel) &&
         sameFloatBits(na.outputLevel, nb.outputLevel) && sameFloatBits(na.strikePosition, nb.strikePosition) &&
         sameDoubleBits(na.contactSeconds, nb.contactSeconds) &&
         sameFloatBits(na.cavityLevelScale, nb.cavityLevelScale) &&
         sameFloatBits(na.thumpLevelScale, nb.thumpLevelScale) && sameFloatBits(na.bodyMix, nb.bodyMix) &&
         sameFloatBits(na.bodyScale, nb.bodyScale) && sameDoubleBits(na.releaseSeconds, nb.releaseSeconds) &&
         sameFloatBits(na.stereoSpread, nb.stereoSpread);
    const PluckedStringParams& la = a.pluck;
    const PluckedStringParams& lb = b.pluck;
    ok = ok && sameFloatBits(la.damping, lb.damping) && sameFloatBits(la.pluckPosition, lb.pluckPosition) &&
         sameFloatBits(la.decayScale, lb.decayScale) && sameFloatBits(la.outputLevel, lb.outputLevel) &&
         sameFloatBits(la.pickNoiseMix, lb.pickNoiseMix) &&
         sameFloatBits(la.pickToneScale, lb.pickToneScale) && sameDoubleBits(la.pickWidth, lb.pickWidth) &&
         sameFloatBits(la.bodyMix, lb.bodyMix) && sameFloatBits(la.bodyScale, lb.bodyScale) &&
         sameFloatBits(la.stereoSpread, lb.stereoSpread) &&
         sameDoubleBits(la.releaseSeconds, lb.releaseSeconds);
    ok = ok && cinematicParamsEqual(a.cinematic, b.cinematic) && masterChainConfigsEqual(a.master, b.master);
    return ok;
}

void testPresetsAndMacros() {
    std::cout << "Presets and macros\n";
    check(std::string(presetName(-5)) == "Felt Hall" && std::string(presetName(0)) == "Felt Hall" &&
              std::string(presetName(1)) == "Intimate Felt" && std::string(presetName(2)) == "Bright Meantone" &&
              std::string(presetName(3)) == "Solo Felt" && std::string(presetName(4)) == "Solo Mallet" &&
              std::string(presetName(5)) == "Solo Drum" && std::string(presetName(6)) == "Solo Pluck" &&
              std::string(presetName(7)) == "Black Tide" &&
              std::string(presetName(8)) == "Suspended Floor" &&
              std::string(presetName(9)) == "Ascent Engine" &&
              std::string(presetName(10)) == "Passing Front" &&
              std::string(presetName(11)) == "Monolith Fall" &&
              std::string(presetName(99)) == "Monolith Fall",
          "preset names and index clamping cover blended, solo and cinematic presets");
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
          "makePreset returns the built presets with neutral macros");
    check(p0.reverbWet == 0.25f && p0.outputGain == 1.00f && p0.width == 1.00f &&
              p0.velocityCurve.exponent == 1.05f && p0.piano.decayScale == 1.00f &&
              p0.mallet.decaySeconds == 1.30f && p0.lanes[0].trimGain == 1.0f &&
              p0.lanes[1].trimGain == 0.50f && p0.lanes[2].trimGain == 0.60f &&
              p0.lanes[3].trimGain == 0.36f && p0.piano.bodyScale == 1.15f &&
              p0.piano.sympatheticLevel == 1.10f && p0.piano.felt == 0.78f,
          "Felt Hall matches its designed values");
    check(p1.reverbWet == 0.105f && p1.outputGain == 0.92f && p1.width == 0.88f &&
              p1.velocityCurve.exponent == 1.12f && p1.piano.modes == 24 &&
              p1.piano.decayScale == 0.85f && p1.piano.decayScale < p0.piano.decayScale &&
              p1.mallet.decaySeconds == 0.65f && p1.pluck.decayScale == 0.60f &&
              p1.lanes[1].trimGain == 0.56f && p1.lanes[2].trimGain == 0.67f &&
              p1.lanes[3].trimGain == 0.60f,
          "Intimate Felt matches its designed values and shorter decays");
    check(p2.reverbWet == 0.24f && p2.outputGain == 1.00f && p2.width == 1.05f &&
              p2.velocityCurve.exponent == 0.85f && p2.piano.modes == 32 &&
              p2.piano.felt == 0.22f && p2.piano.bodyScale == 0.95f &&
              p2.piano.sympatheticLevel == 1.00f && p2.tuning == TuningTable::QuarterCommaMeantone &&
              p2.lanes[1].trimGain == 0.80f && p2.lanes[2].trimGain == 0.65f &&
              p2.lanes[3].trimGain == 0.80f,
          "Bright Meantone matches its designed values");
    const PresetInfo i0 = presetInfo(0);
    const PresetInfo i1 = presetInfo(1);
    const PresetInfo i2 = presetInfo(2);
    check(std::string(presetName(0)) == i0.name && std::string(presetName(1)) == i1.name &&
              std::string(presetName(2)) == i2.name && std::string(i0.space) == "Hall" &&
              std::string(i1.space) == "Room" && std::string(i2.space) == "Plate" &&
              std::string(i2.spaceSubtitle).find("Quarter-comma meantone") != std::string::npos &&
              std::string(i2.tuningCaveat).find("wolf fifth") != std::string::npos &&
              std::string(i2.tuningCaveat).find("737.64") != std::string::npos &&
              std::string(i2.keyGuidance).find("Ab/Db") != std::string::npos &&
              std::string(i1.description).find("shorter-decay") != std::string::npos &&
              presetInfo(-1).id == 0 && presetInfo(99).id == 11 &&
              std::string(presetInfo(7).name) == "Black Tide" &&
              std::string(presetInfo(8).name) == "Suspended Floor" &&
              std::string(presetInfo(9).name) == "Ascent Engine" &&
              std::string(presetInfo(10).name) == "Passing Front" &&
              std::string(presetInfo(11).name) == "Monolith Fall" &&
              std::string(presetInfo(11).family) == "Hybrid/Noise" &&
              std::string(presetInfo(11).articulation) == "One-shot, Impact",
          "preset metadata exposes honest descriptions, tuning caveat and key guidance");

    bool neutralOk = true;
    for (int idx = 0; idx < kPresetCount; ++idx) {
        const EnginePreset base = makePreset(idx);
        std::array<float, kMacroCount> neutral{};
        neutral.fill(0.5f);
        const EnginePreset same = presetWithMacros(base, neutral);
        neutralOk = neutralOk && presetsBitEqual(same, base);
    }
    check(neutralOk, "neutral 0.5 macros return every preset field bit-exactly");
    {
        const EnginePreset defaults;
        bool defaultNeutral =
            defaults.macros[0] == 0.5f && defaults.macros[static_cast<size_t>(MacroId::Weight)] == 0.5f;
        const EnginePreset same = presetWithMacros(defaults, defaults.macros);
        defaultNeutral = defaultNeutral && presetsBitEqual(same, defaults);
        check(defaultNeutral, "default-constructed EnginePreset has neutral 0.5 macros and neutral lanes");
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
              lowT.membrane.damping > p0.membrane.damping && highT.membrane.damping < p0.membrane.damping &&
              lowT.pluck.damping > p0.pluck.damping && highT.pluck.damping < p0.pluck.damping &&
              lowT.macros[static_cast<size_t>(MacroId::Timbre)] == 0.0f &&
              highT.macros[static_cast<size_t>(MacroId::Timbre)] == 1.0f,
          "Timbre macro moves felt, mallet hardness, membrane and pluck damping around the base");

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
    check(pa.velocityCurve.exponent == pb.velocityCurve.exponent && pa.reverbWet == pb.reverbWet &&
              pa.outputGain == pb.outputGain && pa.velocityCurve.exponent > p0.velocityCurve.exponent &&
              pa.reverbWet < p0.reverbWet,
          "macro mapping is order-independent and moves base-relative targets");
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
                       q.motionDepth <= 1.0f && q.velocityCurve.exponent >= kMinVelocityExponent &&
                       q.velocityCurve.exponent <= kMaxVelocityExponent && q.lanes[0].trimGain >= 0.0f &&
                       q.lanes[0].trimGain <= 2.0f;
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
                allMove = allMove && a.velocityCurve.exponent < p0.velocityCurve.exponent &&
                          b.velocityCurve.exponent > p0.velocityCurve.exponent;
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

void testVelocityCurveNoSaturation() {
    std::cout << "Velocity curve\n";
    check(applyVelocityCurve(VelocityCurve{1.0f}, 0.0f) == 0.0f &&
              applyVelocityCurve(VelocityCurve{1.0f}, 1.0f) == 1.0f &&
              applyVelocityCurve(VelocityCurve{1.0f}, 0.37f) == 0.37f,
          "velocity curve exponent 1.0 is the identity inside [0, 1]");
    bool endpoints = true;
    for (float exponent : {0.25f, 0.5f, 1.0f, 2.0f, 4.0f}) {
        const VelocityCurve curve{exponent};
        endpoints = endpoints && applyVelocityCurve(curve, 1.0f) == 1.0f &&
                    applyVelocityCurve(curve, 0.0f) == 0.0f;
    }
    check(endpoints, "raw velocity 1.0 maps to exactly 1.0 for every curve exponent");
    bool monotonic = true;
    for (float exponent : {0.25f, 0.5f, 1.0f, 1.05f, 2.0f, 4.0f}) {
        const VelocityCurve curve{exponent};
        float prev = -1.0f;
        for (int i = 0; i <= 1000; ++i) {
            const float raw = static_cast<float>(i) / 1000.0f;
            const float eff = applyVelocityCurve(curve, raw);
            monotonic = monotonic && eff >= 0.0f && eff <= 1.0f && (i == 0 || eff > prev);
            prev = eff;
        }
    }
    check(monotonic, "effective velocity is strictly increasing in raw velocity and never exceeds 1.0");
    check(applyVelocityCurve(VelocityCurve{2.0f}, 0.8f) < 0.8f &&
              applyVelocityCurve(VelocityCurve{0.5f}, 0.8f) > 0.8f,
          "exponents above 1 widen dynamics and exponents below 1 compress them");
    check(applyVelocityCurve(VelocityCurve{2.0f}, std::numeric_limits<float>::quiet_NaN()) == 0.0f &&
              applyVelocityCurve(VelocityCurve{std::numeric_limits<float>::quiet_NaN()}, 0.5f) == 0.5f &&
              normalizeVelocityCurve(VelocityCurve{99.0f}).exponent == kMaxVelocityExponent &&
              normalizeVelocityCurve(VelocityCurve{-3.0f}).exponent == kMinVelocityExponent,
          "velocity curve clamps exponents and handles non-finite input");
    const double sr = 48000.0;
    EnginePreset dry = makePreset(2);
    dry.reverbEnabled = false;
    dry.reverbWet = 0.0f;
    dry.piano.modes = 1;
    dry.piano.hammerNoise = false;
    dry.piano.outputLevel = 0.5f;
    dry.width = 1.0f;
    dry.outputGain = 1.0f;
    EngineConfig cfg;
    cfg.sampleRate = sr;
    cfg.pianoVoices = 2;
    cfg.malletVoices = 1;
    cfg.membraneVoices = 1;
    cfg.pluckVoices = 1;
    cfg.reverbEnabled = false;
    cfg.reverbWet = 0.0f;
    auto rmsForVelocity = [&](float rawVelocity) {
        PrototypeEngine engine(cfg);
        engine.applyPreset(dry, 0.0);
        engine.setMacro(MacroId::Dynamics, 1.0f);
        engine.reset();
        engine.scheduleNoteOn(0, kLanePiano, 60, rawVelocity);
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(engine, framesAt(sr, 0.35), 128, l, r);
        const size_t a = static_cast<size_t>(framesAt(sr, 0.03));
        double sum = 0.0;
        for (size_t i = a; i < l.size(); ++i) {
            sum += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
        }
        return std::sqrt(sum / (2.0 * static_cast<double>(std::max<size_t>(1, l.size() - a))));
    };
    const double r80 = rmsForVelocity(0.80f);
    const double r952 = rmsForVelocity(0.952f);
    const double r100 = rmsForVelocity(1.0f);
    check(r80 > 0.0 && r952 > r80 && r100 > r952 && std::isfinite(r100),
          "rendered dynamics at Dynamics 1 stay strictly increasing through raw velocity 1.0");
}

void testMacroBaseRelativeIdentity() {
    std::cout << "Macro base-relative identity\n";
    auto macroAt = [](const EnginePreset& base, MacroId id, float value) {
        std::array<float, kMacroCount> v{};
        v.fill(0.5f);
        v[static_cast<size_t>(id)] = value;
        return presetWithMacros(base, v);
    };
    const float values[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    auto nearValue = [](float a, float b) {
        return std::fabs(a - b) <= 1.0e-5f + 1.0e-5f * std::fabs(b);
    };

    bool dynamicsOk = true;
    bool timbreOk = true;
    bool airOk = true;
    bool motionOk = true;
    bool spaceOk = true;
    bool widthOk = true;
    bool weightOk = true;
    bool neutralOk = true;
    for (int p = 0; p < kPresetCount; ++p) {
        const EnginePreset b = makePreset(p);
        std::array<float, kMacroCount> neutral{};
        neutral.fill(0.5f);
        neutralOk = neutralOk && presetsBitEqual(presetWithMacros(b, neutral), b);

        float prevDyn = 0.0f;
        float prevFelt = 2.0f;
        float prevHard = -1.0f;
        float prevPluckDamp = 2.0f;
        float prevMembraneDamp = 2.0f;
        float prevMalletContact = 10.0f;
        float prevMembraneContact = 10.0f;
        float prevMotion = -1.0f;
        for (float t : values) {
            const EnginePreset d = macroAt(b, MacroId::Dynamics, t);
            dynamicsOk = dynamicsOk && d.velocityCurve.exponent > prevDyn &&
                         d.velocityCurve.exponent >= kMinVelocityExponent &&
                         d.velocityCurve.exponent <= kMaxVelocityExponent;
            prevDyn = d.velocityCurve.exponent;
            const EnginePreset tm = macroAt(b, MacroId::Timbre, t);
            timbreOk = timbreOk && tm.piano.felt < prevFelt && tm.mallet.hardness > prevHard &&
                       tm.pluck.damping < prevPluckDamp && tm.membrane.damping < prevMembraneDamp &&
                       tm.mallet.contactSecondsScale < prevMalletContact &&
                       tm.membrane.contactSeconds < prevMembraneContact;
            prevFelt = tm.piano.felt;
            prevHard = tm.mallet.hardness;
            prevPluckDamp = tm.pluck.damping;
            prevMembraneDamp = tm.membrane.damping;
            prevMalletContact = tm.mallet.contactSecondsScale;
            prevMembraneContact = tm.membrane.contactSeconds;
            const EnginePreset m = macroAt(b, MacroId::Motion, t);
            motionOk = motionOk && m.motionDepth >= prevMotion && m.motionDepth >= 0.0f &&
                       m.motionDepth <= 1.0f;
            prevMotion = m.motionDepth;
            spaceOk = spaceOk && reverbConfigsEqual(macroAt(b, MacroId::Space, t).reverb, b.reverb);
        }
        const EnginePreset dynLo = macroAt(b, MacroId::Dynamics, 0.0f);
        const EnginePreset dynHi = macroAt(b, MacroId::Dynamics, 1.0f);
        dynamicsOk = dynamicsOk && dynLo.velocityCurve.exponent < b.velocityCurve.exponent &&
                     dynHi.velocityCurve.exponent > b.velocityCurve.exponent;
        const EnginePreset timbreLo = macroAt(b, MacroId::Timbre, 0.0f);
        const EnginePreset timbreHi = macroAt(b, MacroId::Timbre, 1.0f);
        timbreOk = timbreOk && timbreLo.mallet.hardness < b.mallet.hardness &&
                   timbreHi.mallet.hardness > b.mallet.hardness &&
                   timbreLo.piano.felt > b.piano.felt && timbreHi.piano.felt < b.piano.felt &&
                   timbreLo.membrane.contactSeconds > b.membrane.contactSeconds &&
                   timbreHi.membrane.contactSeconds < b.membrane.contactSeconds;

        const EnginePreset airLo = macroAt(b, MacroId::Air, 0.0f);
        const EnginePreset airHi = macroAt(b, MacroId::Air, 1.0f);
        auto quarterOrDouble = [&](float low, float base, float high) {
            return base > 0.0f && nearValue(low / base, 0.25f) && nearValue(high / base, 2.0f);
        };
        airOk = airOk && quarterOrDouble(airLo.piano.hammerNoiseLevel, b.piano.hammerNoiseLevel,
                                         airHi.piano.hammerNoiseLevel) &&
                quarterOrDouble(airLo.piano.damperNoiseScale, b.piano.damperNoiseScale,
                                airHi.piano.damperNoiseScale) &&
                quarterOrDouble(airLo.mallet.clickLevelScale, b.mallet.clickLevelScale,
                                airHi.mallet.clickLevelScale) &&
                quarterOrDouble(airLo.membrane.noiseLevel, b.membrane.noiseLevel,
                                airHi.membrane.noiseLevel) &&
                quarterOrDouble(airLo.pluck.pickNoiseMix, b.pluck.pickNoiseMix, airHi.pluck.pickNoiseMix) &&
                quarterOrDouble(airLo.pluck.pickToneScale, b.pluck.pickToneScale, airHi.pluck.pickToneScale) &&
                airLo.pluck.pluckPosition == b.pluck.pluckPosition &&
                airHi.pluck.pluckPosition == b.pluck.pluckPosition;

        const EnginePreset spaceLo = macroAt(b, MacroId::Space, 0.0f);
        const EnginePreset spaceHi = macroAt(b, MacroId::Space, 1.0f);
        spaceOk = spaceOk && nearValue(spaceLo.reverbWet, b.reverbWet * 0.10f) &&
                  nearValue(spaceHi.reverbWet, b.reverbWet * 2.0f) &&
                  reverbConfigsEqual(spaceLo.reverb, b.reverb) && reverbConfigsEqual(spaceHi.reverb, b.reverb);

        widthOk = widthOk && macroAt(b, MacroId::Width, 0.0f).width == 0.0f &&
                  macroAt(b, MacroId::Width, 0.5f).width == b.width &&
                  nearValue(macroAt(b, MacroId::Width, 1.0f).width, b.width * 1.4f);

        motionOk = motionOk && macroAt(b, MacroId::Motion, 0.0f).motionDepth == 0.0f &&
                   macroAt(b, MacroId::Motion, 0.5f).motionDepth == b.motionDepth &&
                   macroAt(b, MacroId::Motion, 0.75f).motionDepth > b.motionDepth &&
                   macroAt(b, MacroId::Motion, 1.0f).motionDepth >
                       macroAt(b, MacroId::Motion, 0.75f).motionDepth;

        const EnginePreset weightLo = macroAt(b, MacroId::Weight, 0.0f);
        const EnginePreset weightHi = macroAt(b, MacroId::Weight, 1.0f);
        weightOk = weightOk && nearValue(weightLo.outputGain, b.outputGain * 0.80f) &&
                   nearValue(weightHi.outputGain, b.outputGain * 1.15f) &&
                   nearValue(weightLo.piano.bodyMix, b.piano.bodyMix * 0.75f) &&
                   nearValue(weightHi.piano.bodyMix, b.piano.bodyMix * 1.25f) &&
                   nearValue(weightLo.mallet.bodyMix, b.mallet.bodyMix * 0.75f) &&
                   nearValue(weightHi.mallet.bodyMix, b.mallet.bodyMix * 1.25f) &&
                   nearValue(weightLo.mallet.bodyScale, b.mallet.bodyScale * 0.85f) &&
                   nearValue(weightHi.mallet.bodyScale, b.mallet.bodyScale * 1.15f) &&
                   nearValue(weightLo.membrane.bodyMix, b.membrane.bodyMix * 0.75f) &&
                   nearValue(weightHi.membrane.bodyMix, b.membrane.bodyMix * 1.25f) &&
                   nearValue(weightLo.membrane.bodyScale, b.membrane.bodyScale * 0.85f) &&
                   nearValue(weightHi.membrane.bodyScale, b.membrane.bodyScale * 1.15f) &&
                   nearValue(weightLo.membrane.cavityLevelScale, b.membrane.cavityLevelScale * 0.80f) &&
                   nearValue(weightHi.membrane.cavityLevelScale, b.membrane.cavityLevelScale * 1.20f) &&
                   nearValue(weightLo.membrane.thumpLevelScale, b.membrane.thumpLevelScale * 0.80f) &&
                   nearValue(weightHi.membrane.thumpLevelScale, b.membrane.thumpLevelScale * 1.20f) &&
                   nearValue(weightLo.membrane.outputLevel, b.membrane.outputLevel * 0.85f) &&
                   nearValue(weightHi.membrane.outputLevel, b.membrane.outputLevel * 1.15f) &&
                   nearValue(weightLo.pluck.bodyMix, b.pluck.bodyMix * 0.75f) &&
                   nearValue(weightHi.pluck.bodyMix, b.pluck.bodyMix * 1.25f) &&
                   nearValue(weightLo.pluck.bodyScale, b.pluck.bodyScale * 0.85f) &&
                   nearValue(weightHi.pluck.bodyScale, b.pluck.bodyScale * 1.15f);
    }
    check(neutralOk, "0.5 macros return every field bit-exactly for all presets");
    check(dynamicsOk, "Dynamics exponent moves monotonically around each base within curve limits");
    check(timbreOk, "Timbre reaches membrane contact/damping and moves every lane monotonically");
    check(airOk, "Air scales all lane noise/pick levels by 0.25x..2x and never moves pluck position");
    check(motionOk, "Motion moves tremolo depth from 0 to 0.25 around the base");
    check(spaceOk, "Space scales wet from 0.10x to 2x around the base with no reverb config change");
    check(widthOk, "Width is 0 at 0, the base at 0.5 and 1.4x base at 1.0");
    check(weightOk, "Weight scales master gain and body/cavity mix across every lane");

    bool spaceOrder = true;
    bool routeOrder = true;
    for (float t : values) {
        const EnginePreset p0 = makePreset(0);
        const EnginePreset p1 = makePreset(1);
        const EnginePreset p2 = makePreset(2);
        const float w0 = macroAt(p0, MacroId::Space, t).reverbWet;
        const float w1 = macroAt(p1, MacroId::Space, t).reverbWet;
        const float w2 = macroAt(p2, MacroId::Space, t).reverbWet;
        spaceOrder = spaceOrder && w0 > w2 && w2 > w1;
        const EnginePreset t0 = macroAt(p0, MacroId::Timbre, t);
        const EnginePreset t1 = macroAt(p1, MacroId::Timbre, t);
        const EnginePreset t2 = macroAt(p2, MacroId::Timbre, t);
        const EnginePreset a0 = macroAt(p0, MacroId::Air, t);
        const EnginePreset a1 = macroAt(p1, MacroId::Air, t);
        const EnginePreset a2 = macroAt(p2, MacroId::Air, t);
        const EnginePreset d0 = macroAt(p0, MacroId::Dynamics, t);
        const EnginePreset d1 = macroAt(p1, MacroId::Dynamics, t);
        const EnginePreset d2 = macroAt(p2, MacroId::Dynamics, t);
        routeOrder = routeOrder && t1.piano.felt > t0.piano.felt && t0.piano.felt > t2.piano.felt &&
                     t2.mallet.hardness > t0.mallet.hardness && t0.mallet.hardness > t1.mallet.hardness &&
                     t1.pluck.damping > t0.pluck.damping && t0.pluck.damping > t2.pluck.damping &&
                     t1.membrane.damping > t2.membrane.damping && t2.membrane.damping > t0.membrane.damping &&
                     a2.pluck.pickToneScale > a0.pluck.pickToneScale &&
                     a0.pluck.pickToneScale > a1.pluck.pickToneScale &&
                     d1.velocityCurve.exponent > d0.velocityCurve.exponent &&
                     d0.velocityCurve.exponent > d2.velocityCurve.exponent;
    }
    check(spaceOrder, "Space wet ordering Hall > Bright > Intimate survives every macro value");
    check(routeOrder, "Timbre, Air and Dynamics preset ordering survives every macro value");

    std::array<EnginePreset, kPresetCount> presets{};
    for (int p = 0; p < kPresetCount; ++p) {
        presets[static_cast<size_t>(p)] = makePreset(p);
    }
    bool pairsOk = true;
    for (int i = 0; i < kPresetCount; ++i) {
        for (int j = i + 1; j < kPresetCount; ++j) {
            const EnginePreset& a = presets[static_cast<size_t>(i)];
            const EnginePreset& b = presets[static_cast<size_t>(j)];
            const bool spectrumDiff = a.piano.felt != b.piano.felt || a.mallet.hardness != b.mallet.hardness ||
                                      a.pluck.damping != b.pluck.damping ||
                                      a.membrane.damping != b.membrane.damping ||
                                      a.piano.modes != b.piano.modes || a.tuning != b.tuning ||
                                      !cinematicParamsEqual(a.cinematic, b.cinematic);
            const bool decayDiff = a.piano.decayScale != b.piano.decayScale ||
                                   a.mallet.decaySeconds != b.mallet.decaySeconds ||
                                   a.membrane.decaySeconds != b.membrane.decaySeconds ||
                                   a.pluck.decayScale != b.pluck.decayScale;
            const bool stereoDiff = a.width != b.width || a.piano.stereoSpread != b.piano.stereoSpread ||
                                    a.mallet.stereoSpread != b.mallet.stereoSpread ||
                                    a.membrane.stereoSpread != b.membrane.stereoSpread ||
                                    a.pluck.stereoSpread != b.pluck.stereoSpread;
            const bool spaceDiff = !reverbConfigsEqual(a.reverb, b.reverb) || a.reverbWet != b.reverbWet;
            const bool levelDiff = a.outputGain != b.outputGain || a.piano.outputLevel != b.piano.outputLevel ||
                                   a.mallet.outputLevel != b.mallet.outputLevel ||
                                   a.membrane.outputLevel != b.membrane.outputLevel ||
                                   a.pluck.outputLevel != b.pluck.outputLevel;
            bool laneMaskDiff = false;
            for (int lane = 0; lane < kLaneCount; ++lane) {
                const auto idx = static_cast<size_t>(lane);
                laneMaskDiff = laneMaskDiff || a.lanes[idx].enabled != b.lanes[idx].enabled;
            }
            const bool masterDiff = !masterChainConfigsEqual(a.master, b.master);
            const int dims = (spectrumDiff ? 1 : 0) + (decayDiff ? 1 : 0) + (stereoDiff ? 1 : 0) +
                             (spaceDiff ? 1 : 0) + (laneMaskDiff ? 1 : 0) + (levelDiff ? 1 : 0) +
                             (masterDiff ? 1 : 0);
            pairsOk = pairsOk && dims >= 2;
        }
    }
    check(pairsOk, "every preset pair differs in at least two identity dimensions");
}

void testLaneOptions() {
    std::cout << "Lane options\n";
    const LaneOptions defaults{};
    const EnginePreset defaultPreset;
    bool neutralDefaults = defaults.enabled && defaults.trimGain == 1.0f && defaults.reverbSend == 1.0f;
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto idx = static_cast<size_t>(lane);
        neutralDefaults = neutralDefaults && defaultPreset.lanes[idx].enabled &&
                           defaultPreset.lanes[idx].trimGain == 1.0f &&
                           defaultPreset.lanes[idx].reverbSend == 1.0f;
    }
    const EnginePreset p0 = makePreset(0);
    const EnginePreset p1 = makePreset(1);
    const EnginePreset p2 = makePreset(2);
    const float expected0[4] = {1.00f, 0.50f, 0.60f, 0.36f};
    const float expected1[4] = {1.00f, 0.56f, 0.67f, 0.60f};
    const float expected2[4] = {1.00f, 0.80f, 0.65f, 0.80f};
    bool trimsOk = true;
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto idx = static_cast<size_t>(lane);
        trimsOk = trimsOk && p0.lanes[idx].trimGain == expected0[lane] &&
                  p1.lanes[idx].trimGain == expected1[lane] &&
                  p2.lanes[idx].trimGain == expected2[lane] && p0.lanes[idx].enabled &&
                  p1.lanes[idx].enabled && p2.lanes[idx].enabled &&
                  p0.lanes[idx].reverbSend == 1.0f && p1.lanes[idx].reverbSend == 1.0f &&
                  p2.lanes[idx].reverbSend == 1.0f;
    }
    check(neutralDefaults && trimsOk,
          "LaneOptions defaults are neutral and presets use the designed piano-led trims");

    const double sr = 48000.0;
    EnginePreset dry = makePreset(0);
    dry.reverbEnabled = false;
    dry.reverbWet = 0.0f;
    dry.piano.modes = 1;
    dry.piano.hammerNoise = false;
    dry.piano.outputLevel = 0.5f;
    dry.width = 1.0f;
    dry.outputGain = 1.0f;
    dry.velocityCurve.exponent = 1.0f;
    dry.motionDepth = 0.0f;
    for (LaneOptions& lane : dry.lanes) {
        lane = LaneOptions{};
    }
    EngineConfig cfg = smallEngineConfig(sr);
    cfg.reverbEnabled = false;
    cfg.reverbWet = 0.0f;
    auto renderNote = [&](const EnginePreset& preset, bool reverbOn, std::vector<float>& l,
                          std::vector<float>& r) {
        EngineConfig local = cfg;
        local.reverbEnabled = reverbOn;
        local.reverbWet = reverbOn ? 1.0f : 0.0f;
        PrototypeEngine engine(local);
        engine.applyPreset(preset, 0.0);
        engine.reset();
        engine.scheduleNoteOn(0, kLanePiano, 60, 0.8f);
        renderEngineToVectors(engine, framesAt(sr, 0.5), 128, l, r);
    };
    std::vector<float> baseL;
    std::vector<float> baseR;
    renderNote(dry, false, baseL, baseR);
    const double basePeak = peakBoth(baseL, baseR);
    EnginePreset trimmed = dry;
    trimmed.lanes[kLanePiano].trimGain = 0.5f;
    std::vector<float> trimL;
    std::vector<float> trimR;
    renderNote(trimmed, false, trimL, trimR);
    const double trimPeak = peakBoth(trimL, trimR);
    check(basePeak > 1.0e-4 && std::fabs(trimPeak / basePeak - 0.5) < 5.0e-3,
          "lane trimGain scales a lane's dry output around unity");
    EnginePreset disabled = dry;
    disabled.lanes[kLanePiano].enabled = false;
    std::vector<float> offL;
    std::vector<float> offR;
    renderNote(disabled, false, offL, offR);
    check(peakBoth(offL, offR) == 0.0, "disabled lane contributes no dry output");

    EnginePreset wet = dry;
    wet.reverbEnabled = true;
    wet.reverbWet = 1.0f;
    wet.reverb = makeHallConfig();
    wet.lanes[kLanePiano].reverbSend = 1.0f;
    std::vector<float> wetL;
    std::vector<float> wetR;
    renderNote(wet, true, wetL, wetR);
    EnginePreset noSend = wet;
    noSend.lanes[kLanePiano].reverbSend = 0.0f;
    std::vector<float> noSendL;
    std::vector<float> noSendR;
    renderNote(noSend, true, noSendL, noSendR);
    std::vector<float> refL;
    std::vector<float> refR;
    renderNote(dry, false, refL, refR);
    double wetExtra = 0.0;
    double sendMismatch = 0.0;
    for (size_t i = 0; i < wetL.size(); ++i) {
        wetExtra += std::fabs(wetL[i] - refL[i]) + std::fabs(wetR[i] - refR[i]);
        sendMismatch = std::max(sendMismatch, static_cast<double>(std::fabs(noSendL[i] - refL[i])));
        sendMismatch = std::max(sendMismatch, static_cast<double>(std::fabs(noSendR[i] - refR[i])));
    }
    check(wetExtra > 1.0e-4 && sendMismatch < 1.0e-7,
          "lane reverbSend controls that lane's reverb input without changing dry output");

    {
        PrototypeEngine engine(cfg);
        engine.applyPreset(dry, 0.0);
        engine.reset();
        engine.scheduleNoteOn(0, kLanePiano, 60, 0.8f);
        std::vector<float> l(512, 0.0f);
        std::vector<float> r(512, 0.0f);
        engine.renderAdd(l.data(), r.data(), 512);
        const double before = peakBoth(l, r);
        EnginePreset fadeOut = dry;
        fadeOut.lanes[kLanePiano].enabled = false;
        engine.applyPreset(fadeOut, 0.010);
        std::vector<float> fadeL(700, 0.0f);
        std::vector<float> fadeR(700, 0.0f);
        engine.renderAdd(fadeL.data(), fadeR.data(), 1);
        const double firstSample = std::fabs(fadeL[0]) + std::fabs(fadeR[0]);
        engine.renderAdd(fadeL.data() + 1, fadeR.data() + 1, 699);
        double tailPeak = 0.0;
        for (int i = 480; i < 700; ++i) {
            tailPeak = std::max(tailPeak, static_cast<double>(std::fabs(fadeL[static_cast<size_t>(i)]) +
                                                               std::fabs(fadeR[static_cast<size_t>(i)])));
        }
        check(before > 1.0e-4 && firstSample > 1.0e-6 && tailPeak == 0.0,
              "disabling a lane ramps its trim smoothly to zero");
    }
    {
        PrototypeEngine engine(cfg);
        engine.applyPreset(dry, 0.0);
        std::array<LaneOptions, kLaneCount> lanes{};
        lanes[kLanePiano].trimGain = 0.25f;
        engine.setLaneOptions(lanes);
        check(engine.basePreset().lanes[kLanePiano].trimGain == 0.25f &&
                  engine.currentPreset().lanes[kLanePiano].trimGain == 0.25f,
              "setLaneOptions updates base and current preset state");
    }
    {
        PrototypeEngine smooth(cfg);
        PrototypeEngine snap(cfg);
        auto setup = [&](PrototypeEngine& engine) {
            engine.applyPreset(dry, 0.0);
            engine.reset();
            engine.scheduleNoteOn(0, kLanePiano, 60, 0.8f);
            std::vector<float> l(512, 0.0f);
            std::vector<float> r(512, 0.0f);
            engine.renderAdd(l.data(), r.data(), 512);
        };
        setup(smooth);
        setup(snap);
        std::array<LaneOptions, kLaneCount> lanes{};
        lanes[kLanePiano].trimGain = 0.25f;
        smooth.setLaneOptions(lanes);
        snap.setLaneOptions(lanes, 0.0);
        std::vector<float> smoothL(64, 0.0f);
        std::vector<float> smoothR(64, 0.0f);
        std::vector<float> snapL(64, 0.0f);
        std::vector<float> snapR(64, 0.0f);
        smooth.renderAdd(smoothL.data(), smoothR.data(), 64);
        snap.renderAdd(snapL.data(), snapR.data(), 64);
        const double smoothPeak = peakBoth(smoothL, smoothR);
        const double snapPeak = peakBoth(snapL, snapR);
        std::vector<float> smoothTailL(640, 0.0f);
        std::vector<float> smoothTailR(640, 0.0f);
        std::vector<float> snapTailL(640, 0.0f);
        std::vector<float> snapTailR(640, 0.0f);
        smooth.renderAdd(smoothTailL.data(), smoothTailR.data(), 640);
        snap.renderAdd(snapTailL.data(), snapTailR.data(), 640);
        double smoothTail = 0.0;
        double snapTail = 0.0;
        for (size_t i = 576; i < 640; ++i) {
            smoothTail = std::max(smoothTail, static_cast<double>(std::fabs(smoothTailL[i])) +
                                                     std::fabs(smoothTailR[i]));
            snapTail = std::max(snapTail, static_cast<double>(std::fabs(snapTailL[i])) +
                                                 std::fabs(snapTailR[i]));
        }
        check(smoothPeak > snapPeak * 1.8 &&
                  std::fabs(smoothTail - snapTail) <= 1.0e-5 * std::max(1.0, snapTail),
              "setLaneOptions ramps lane trim smoothly by default and settles at the target");
    }
}

void testSoloPresetsAndNoteVariation() {
    std::cout << "Solo presets and note variation\n";
    const char* expectedNames[4] = {"Solo Felt", "Solo Mallet", "Solo Drum", "Solo Pluck"};
    bool soloMetaOk = true;
    bool soloMasksOk = true;
    for (int idx = kBlendedPresetCount; idx < kLegacyPresetCount; ++idx) {
        const EnginePreset p = makePreset(idx);
        const PresetInfo info = presetInfo(idx);
        const int primary = idx - kBlendedPresetCount;
        soloMetaOk = soloMetaOk && p.id == idx && std::string(presetName(idx)) == expectedNames[primary] &&
                     std::string(info.name) == expectedNames[primary] &&
                     std::string(info.description).find("only the") != std::string::npos &&
                     p.noteVariation > 0.0f;
        int enabledCount = 0;
        bool laneOk = true;
        for (int lane = 0; lane < kLaneCount; ++lane) {
            const auto li = static_cast<size_t>(lane);
            const bool isPrimary = lane == primary;
            laneOk = laneOk && p.lanes[li].enabled == isPrimary && p.lanes[li].trimGain == 1.0f &&
                     p.lanes[li].reverbSend == 1.0f;
            enabledCount += p.lanes[li].enabled ? 1 : 0;
        }
        soloMasksOk = soloMasksOk && laneOk && enabledCount == 1;
    }
    check(soloMetaOk && soloMasksOk,
          "solo presets 3-6 have names, descriptions and exactly one enabled lane each");
    bool blendedAllLanes = true;
    for (int idx = 0; idx < kBlendedPresetCount; ++idx) {
        const EnginePreset p = makePreset(idx);
        for (int lane = 0; lane < kLaneCount; ++lane) {
            blendedAllLanes = blendedAllLanes && p.lanes[static_cast<size_t>(lane)].enabled;
        }
        blendedAllLanes = blendedAllLanes && p.noteVariation > 0.0f;
    }
    check(blendedAllLanes, "blended presets 0-2 keep all four lanes enabled with note variation");

    const double sr = 48000.0;
    EngineConfig cfg = smallEngineConfig(sr);
    cfg.reverbEnabled = false;
    cfg.reverbWet = 0.0f;
    bool audibleOk = true;
    bool silentOk = true;
    for (int idx = kBlendedPresetCount; idx < kLegacyPresetCount; ++idx) {
        const int primary = idx - kBlendedPresetCount;
        for (int lane = 0; lane < kLaneCount; ++lane) {
            for (int mode = 0; mode < 2; ++mode) {
                EnginePreset preset = makePreset(idx);
                if (mode == 0) {
                    preset.reverbEnabled = false;
                    preset.reverbWet = 0.0f;
                }
                PrototypeEngine engine(smallEngineConfig(sr));
                engine.applyPreset(preset, 0.0);
                engine.reset();
                engine.clearEvents();
                engine.scheduleNoteOn(0, lane, lane == kLaneMembrane ? 48 : 60, 0.8f);
                std::vector<float> l;
                std::vector<float> r;
                renderEngineToVectors(engine, framesAt(sr, 0.4), 128, l, r);
                if (lane == primary) {
                    audibleOk = audibleOk && peakBoth(l, r) > 1.0e-3;
                } else {
                    silentOk = silentOk && peakBoth(l, r) == 0.0;
                }
            }
        }
    }
    check(audibleOk && silentOk,
          "solo presets sound only their enabled lane; disabled lanes are silent dry and wet");

    EnginePreset p0 = makePreset(0);
    const FeltPianoParams pianoBase = p0.piano;
    const MalletParams malletBase = p0.mallet;
    const MembraneParams membraneBase = p0.membrane;
    const PluckedStringParams pluckBase = p0.pluck;
    const FeltPianoParams pv0 = varyFeltPianoParams(pianoBase, 0.0f, 11, 60);
    const MalletParams mv0 = varyMalletParams(malletBase, 0.0f, 11, 60);
    const MembraneParams nv0 = varyMembraneParams(membraneBase, 0.0f, 11, 60);
    const PluckedStringParams lv0 = varyPluckedStringParams(pluckBase, 0.0f, 11, 60);
    const bool zeroExact = pv0.felt == pianoBase.felt && pv0.unisonDetuneScale == pianoBase.unisonDetuneScale &&
                           pv0.attackScale == pianoBase.attackScale && mv0.hardness == malletBase.hardness &&
                           mv0.strikePosition == malletBase.strikePosition && nv0.damping == membraneBase.damping &&
                           nv0.contactSeconds == membraneBase.contactSeconds && lv0.damping == pluckBase.damping &&
                           lv0.pluckPosition == pluckBase.pluckPosition && lv0.pickWidth == pluckBase.pickWidth;
    check(zeroExact, "note variation amount 0 returns every lane parameter struct bit-exactly");

    const float amount = 0.5f;
    const FeltPianoParams pv = varyFeltPianoParams(pianoBase, amount, 11, 60);
    const MalletParams mv = varyMalletParams(malletBase, amount, 11, 60);
    const MembraneParams nv = varyMembraneParams(membraneBase, amount, 11, 60);
    const PluckedStringParams lv = varyPluckedStringParams(pluckBase, amount, 11, 60);
    const bool deterministic = varyFeltPianoParams(pianoBase, amount, 11, 60).felt == pv.felt &&
                               varyMalletParams(malletBase, amount, 11, 60).hardness == mv.hardness &&
                               varyMembraneParams(membraneBase, amount, 11, 60).strikePosition == nv.strikePosition &&
                               varyPluckedStringParams(pluckBase, amount, 11, 60).pickNoiseMix == lv.pickNoiseMix;
    const bool perNoteDiffers = varyFeltPianoParams(pianoBase, amount, 12, 60).felt != pv.felt ||
                                varyMalletParams(malletBase, amount, 12, 60).hardness != mv.hardness ||
                                varyMembraneParams(membraneBase, amount, 12, 60).strikePosition != nv.strikePosition ||
                                varyPluckedStringParams(pluckBase, amount, 12, 60).pickNoiseMix != lv.pickNoiseMix;
    const bool smallAndProtected =
        std::fabs(pv.felt - pianoBase.felt) <= 0.06f * amount + 1.0e-6f &&
        std::fabs(mv.hardness - malletBase.hardness) <= 0.30f * amount + 1.0e-6f &&
        std::fabs(mv.strikePosition - malletBase.strikePosition) <= 0.12 * amount + 1.0e-6 &&
        std::fabs(mv.decaySeconds - malletBase.decaySeconds) <= 0.30f * amount * malletBase.decaySeconds + 1.0e-6f &&
        std::fabs(nv.strikePosition - membraneBase.strikePosition) <= 0.35f * amount + 1.0e-6f &&
        std::fabs(nv.decaySeconds - membraneBase.decaySeconds) <= 0.35f * amount * membraneBase.decaySeconds + 1.0e-6f &&
        std::fabs(lv.pickNoiseMix - pluckBase.pickNoiseMix) <= 0.08f * amount + 1.0e-6f &&
        pv.outputLevel == pianoBase.outputLevel && pv.decayScale == pianoBase.decayScale &&
        pv.releaseSeconds == pianoBase.releaseSeconds && pv.stereoSpread == pianoBase.stereoSpread &&
        pv.modes == pianoBase.modes && pv.hammerNoise == pianoBase.hammerNoise &&
        mv.outputLevel == malletBase.outputLevel &&
        mv.releaseSeconds == malletBase.releaseSeconds && mv.stereoSpread == malletBase.stereoSpread &&
        nv.damping == membraneBase.damping && nv.pitchDrop == membraneBase.pitchDrop &&
        std::fabs(nv.outputLevel / membraneBase.outputLevel - 1.0f) <= 0.35f &&
        nv.releaseSeconds == membraneBase.releaseSeconds &&
        nv.stereoSpread == membraneBase.stereoSpread && lv.decayScale == pluckBase.decayScale &&
        lv.damping == pluckBase.damping && lv.outputLevel == pluckBase.outputLevel &&
        lv.releaseSeconds == pluckBase.releaseSeconds &&
        lv.stereoSpread == pluckBase.stereoSpread && lv.pluckPosition == pluckBase.pluckPosition;
    const MalletParams highBase = makePreset(2).mallet;
    const MalletParams highVaried = varyMalletParams(highBase, amount, 11, 120);
    const double gain44 = malletVariationLevelGain(highBase, highVaried, 120, 0.8f, 44100.0);
    const double gain48 = malletVariationLevelGain(highBase, highVaried, 120, 0.8f, 48000.0);
    const double gain96 = malletVariationLevelGain(highBase, highVaried, 120, 0.8f, 96000.0);
    const double gain192 = malletVariationLevelGain(highBase, highVaried, 120, 0.8f, 192000.0);
    const double gainDefaultRate = malletVariationLevelGain(highBase, highVaried, 120, 0.8f, 0.0);
    const bool multiRateLevelTrimOk =
        std::isfinite(gain44) && std::isfinite(gain48) && std::isfinite(gain96) && std::isfinite(gain192) &&
        gain44 > 0.25 && gain44 < 4.0 && gain48 > 0.25 && gain48 < 4.0 && gain96 > 0.25 && gain96 < 4.0 &&
        gain192 > 0.25 && gain192 < 4.0 && std::fabs(gain96 - gain48) > 1.0e-4 &&
        std::fabs(gain192 - gain96) < 1.0e-3 && std::fabs(gainDefaultRate - gain48) < 1.0e-12 &&
        std::fabs(malletVariationLevelGain(malletBase, malletBase, 60, 0.8f, 96000.0) - 1.0) < 1.0e-12;
    check(deterministic && perNoteDiffers && smallAndProtected && multiRateLevelTrimOk,
          "note variation is deterministic, per-note, small and keeps pitch, release, stereo and damping fixed; mallet gain trim is applied by the engine at any sample rate");

    auto renderRepeats = [&](const EnginePreset& preset, int buffer, std::vector<float>& l,
                             std::vector<float>& r) {
        PrototypeEngine engine(cfg);
        engine.applyPreset(preset, 0.0);
        engine.reset();
        engine.clearEvents();
        for (int i = 0; i < 3; ++i) {
            engine.scheduleNote(framesAt(sr, 0.5 * static_cast<double>(i)), kLanePiano, 60, 0.7f,
                                framesAt(sr, 0.35));
        }
        renderEngineToVectors(engine, framesAt(sr, 1.6), buffer, l, r);
    };
    std::vector<float> aL;
    std::vector<float> aR;
    std::vector<float> bL;
    std::vector<float> bR;
    std::vector<float> cL;
    std::vector<float> cR;
    renderRepeats(makePreset(0), 128, aL, aR);
    renderRepeats(makePreset(0), 37, bL, bR);
    renderRepeats(makePreset(0), 128, cL, cR);
    check(std::memcmp(aL.data(), bL.data(), aL.size() * sizeof(float)) == 0 &&
              std::memcmp(aR.data(), bR.data(), aR.size() * sizeof(float)) == 0 &&
              std::memcmp(aL.data(), cL.data(), aL.size() * sizeof(float)) == 0,
          "note variation is deterministic across buffer sizes and replays");
    const size_t noteLen = static_cast<size_t>(framesAt(sr, 0.30));
    const size_t step = static_cast<size_t>(framesAt(sr, 0.50));
    double ab = 0.0;
    double aa = 0.0;
    double bb = 0.0;
    for (size_t i = 0; i < noteLen; ++i) {
        const double x = 0.5 * (aL[i] + aR[i]);
        const double y = 0.5 * (aL[step + i] + aR[step + i]);
        ab += x * y;
        aa += x * x;
        bb += y * y;
    }
    const double corr = (aa > 1.0e-24 && bb > 1.0e-24) ? ab / std::sqrt(aa * bb) : 0.0;
    check(corr > 0.5 && corr < 0.999, "factory preset repeats vary in voicing while staying the same instrument");

    const FeltPianoParams finiteVar = varyFeltPianoParams(pianoBase, std::numeric_limits<float>::quiet_NaN(), 11, 60);
    EnginePreset raw = makePreset(0);
    raw.noteVariation = 2.5f;
    const EnginePreset normHigh = normalizePreset(raw);
    raw.noteVariation = std::numeric_limits<float>::quiet_NaN();
    const EnginePreset normNan = normalizePreset(raw);
    check(finiteVar.felt == pianoBase.felt && normHigh.noteVariation == 1.0f && normNan.noteVariation == 0.0f,
          "note variation clamps non-finite to 0 and range to 0..1");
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
        raw.velocityCurve.exponent = 99.0f;
        raw.motionDepth = -2.0f;
        raw.lanes[0].trimGain = -1.0f;
        raw.lanes[1].reverbSend = 9.0f;
        raw.lanes[2].enabled = false;
        raw.piano.modes = 1000;
        raw.piano.felt = 2.0f;
        raw.piano.bodyMix = 3.0f;
        raw.piano.releaseSeconds = -5.0;
        raw.piano.twinPhaseRandom = 4.0f;
        raw.piano.bodyScale = 0.1f;
        raw.piano.sympatheticLevel = 9.0f;
        raw.mallet.hardness = -1.0f;
        raw.mallet.strikePosition = 9.0;
        raw.mallet.clickLevelScale = -2.0f;
        raw.mallet.stereoSpread = 5.0f;
        raw.membrane.pitchDrop = 99.0f;
        raw.membrane.strikePosition = 4.0f;
        raw.membrane.contactSeconds = 9.0;
        raw.membrane.releaseSeconds = 0.0;
        raw.pluck.pluckPosition = -1.0f;
        raw.pluck.pickNoiseMix = 9.0f;
        raw.pluck.pickToneScale = 0.0f;
        raw.pluck.pickWidth = -1.0;
        raw.pluck.stereoSpread = 9.0f;
        raw.pluck.releaseSeconds = 0.0;
        raw.macros[0] = std::numeric_limits<float>::quiet_NaN();
        raw.macros[1] = 4.0f;
        const EnginePreset norm = normalizePreset(raw);
        check(norm.tuning == TuningTable::TwelveTet && norm.reverb.rt60 <= 20.0f &&
                  norm.reverb.rt60 >= 0.1f && norm.reverb.size >= 0.2f && norm.reverb.inputGain >= 0.0f &&
                  norm.reverb.baseDelays[0] >= 16 && norm.reverb.baseDelays[0] < 1000000 &&
                  norm.reverbWet == 2.0f && norm.outputGain == 0.0f && norm.width == 2.0f &&
                  norm.velocityCurve.exponent == kMaxVelocityExponent && norm.motionDepth == 0.0f &&
                  norm.lanes[0].trimGain == 0.0f && norm.lanes[1].reverbSend == 2.0f &&
                  !norm.lanes[2].enabled && norm.lanes[3].trimGain == 0.36f &&
                  norm.piano.modes == kMaxModalModes && norm.piano.felt == 1.0f &&
                  norm.piano.bodyMix == 1.0f && norm.piano.releaseSeconds == 0.005 &&
                  norm.piano.twinPhaseRandom == 1.0f && norm.piano.bodyScale == 0.5f &&
                  norm.piano.sympatheticLevel == 2.0f && norm.mallet.hardness == 0.0f &&
                  norm.mallet.strikePosition == 0.5 && norm.mallet.clickLevelScale == 0.0f &&
                  norm.mallet.stereoSpread == 1.0f && norm.membrane.pitchDrop <= 0.15f &&
                  norm.membrane.strikePosition == 1.0f && norm.membrane.contactSeconds == 0.05 &&
                  norm.membrane.releaseSeconds == 0.005 && norm.pluck.pluckPosition >= 0.05f &&
                  norm.pluck.pickNoiseMix == 1.0f && norm.pluck.pickToneScale == 0.05f &&
                  norm.pluck.pickWidth == 0.005 && norm.pluck.stereoSpread == 1.0f &&
                  norm.pluck.releaseSeconds == 0.005 && norm.macros[0] == 0.5f && norm.macros[1] == 1.0f,
              "normalizePreset clamps out-of-range values, lanes and P1 fields with non-finite fallbacks");
        const EnginePreset again = normalizePreset(norm);
        check(presetsBitEqual(again, norm), "normalizePreset is idempotent");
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
    auto renderPreset = [&](int presetIndex, bool dirtyHistory, std::vector<float>& outL,
                            std::vector<float>& outR, int buffer = 128) {
        PrototypeEngine engine(smallEngineConfig(sr));
        if (dirtyHistory) {
            engine.applyPreset(makePreset(0), 0.010);
            engine.applyPreset(makePreset(1), 0.010);
        }
        engine.applyPreset(makePreset(presetIndex), 0.010);
        engine.reset();
        scheduleSmallDenseScore(engine, sr);
        renderEngineToVectors(engine, totalFrames, buffer, outL, outR);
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
    bool bufferRecallOk = true;
    for (const int buffer : {1, 7, 37, 512}) {
        std::vector<float> bufL;
        std::vector<float> bufR;
        renderPreset(2, true, bufL, bufR, buffer);
        bufferRecallOk = bufferRecallOk && bufL.size() == aL.size() &&
                          std::memcmp(aL.data(), bufL.data(), aL.size() * sizeof(float)) == 0 &&
                          std::memcmp(aR.data(), bufR.data(), aR.size() * sizeof(float)) == 0;
    }
    check(bufferRecallOk,
          "preset 2 dirty-history recall is bit-identical across buffers 1,7,37,128,512");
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
    check(std::fabs(engine.currentPreset().width - 1.4f) < 1.0e-6f &&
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
            engine.applyPreset(makePreset(2), 0.010); // Hall -> Plate, meantone, lane trims and wider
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
        EnginePreset dryPiano = makePreset(0);
        dryPiano.reverbEnabled = false;
        dryPiano.reverbWet = 0.0f;
        dryPiano.piano.modes = 1;
        dryPiano.piano.hammerNoise = false;
        dryPiano.piano.twinPhaseRandom = 0.0f;
        auto renderSingle = [&](float dynMacro, float motionMacro, std::vector<float>& l,
                                std::vector<float>& r) {
            PrototypeEngine engine(cfg);
            engine.applyPreset(dryPiano, 0.0);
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
        check(softPeak > loudPeak * 1.20 && countNonFinite(loudL, loudR) == 0,
              "Dynamics macro widens dynamics: raw velocity 0.5 is quieter at macro 1 than at 0");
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
        check(rms0 > 0.1 && std::fabs(rms1 - 0.92 * rms0) < 0.01 * rms0,
              "dry diagnostic tone follows applyPreset gain ramp (1.0 -> 0.92)");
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
        BodyResonatorT<8> wideDirect;
        BodyResonatorT<8> wideCaptured;
        wideDirect.prepare(48000.0);
        wideCaptured.prepare(48000.0);
        const BodyResonanceSpec wideSpecs[6] = {
            {92.0, 1.8, 0.4f}, {176.0, 2.2, 0.5f}, {315.0, 1.5, 0.3f},
            {640.0, 1.0, 0.2f}, {1180.0, 1.8, 0.16f}, {2450.0, 2.2, 0.09f}};
        wideDirect.configure(wideSpecs, 6, 0.35f);
        wideCaptured.configure(wideSpecs, 6, 0.35f);
        BodyResonatorT<8>::State wideState = wideCaptured.captureState();
        bool same = true;
        for (int i = 0; i < 4096; ++i) {
            const float x = (i < 64) ? static_cast<float>((i * 37) % 23) * 0.05f - 0.5f : 0.0f;
            const float expected = direct.process(x);
            const float actual = BodyResonator::processWith(state, x);
            if (std::memcmp(&expected, &actual, sizeof(float)) != 0) {
                same = false;
            }
            const float wideExpected = wideDirect.process(x);
            const float wideActual = BodyResonatorT<8>::processWith(wideState, x);
            if (std::memcmp(&wideExpected, &wideActual, sizeof(float)) != 0) {
                same = false;
            }
        }
        captured.restoreState(state);
        wideCaptured.restoreState(wideState);
        for (int i = 0; i < 512; ++i) {
            const float expected = direct.process(0.125f);
            const float actual = captured.process(0.125f);
            if (std::memcmp(&expected, &actual, sizeof(float)) != 0) {
                same = false;
            }
            const float wideExpected = wideDirect.process(0.125f);
            const float wideActual = wideCaptured.process(0.125f);
            if (std::memcmp(&wideExpected, &wideActual, sizeof(float)) != 0) {
                same = false;
            }
        }
        check(same, "BodyResonator::processWith and restoreState are bit-identical to process for four and eight bands");
    }
}

struct RenderedStereo {
    std::vector<float> left;
    std::vector<float> right;
    bool voiceActiveAtEnd = false;
};

RenderedStereo renderCinematicVoice(const CinematicParams& params, int midi, float velocity, int frames,
                                     int chunk, int releaseFrame = -1) {
    RenderedStereo out;
    out.left.assign(static_cast<size_t>(frames), 0.0f);
    out.right.assign(static_cast<size_t>(frames), 0.0f);
    CinematicVoice voice;
    voice.prepare(48000.0);
    voice.start(77, midi, velocity, params, 1.0);
    bool released = false;
    int pos = 0;
    while (pos < frames) {
        if (releaseFrame >= 0 && !released && pos >= releaseFrame) {
            voice.release();
            released = true;
        }
        const int n = std::min(chunk, frames - pos);
        voice.addSamples(out.left.data() + pos, out.right.data() + pos, n);
        pos += n;
    }
    out.voiceActiveAtEnd = voice.isActive();
    return out;
}

double stereoRms(const std::vector<float>& left, const std::vector<float>& right, int begin, int end,
                 bool leftOnly = false, bool rightOnly = false) {
    double sum = 0.0;
    const int n = std::max(0, end - begin);
    if (n == 0) {
        return 0.0;
    }
    for (int i = begin; i < end; ++i) {
        if (leftOnly) {
            sum += static_cast<double>(left[static_cast<size_t>(i)]) * left[static_cast<size_t>(i)];
        } else if (rightOnly) {
            sum += static_cast<double>(right[static_cast<size_t>(i)]) * right[static_cast<size_t>(i)];
        } else {
            sum += static_cast<double>(left[static_cast<size_t>(i)]) * left[static_cast<size_t>(i)];
            sum += static_cast<double>(right[static_cast<size_t>(i)]) * right[static_cast<size_t>(i)];
        }
    }
    const double denom = leftOnly || rightOnly ? static_cast<double>(n) : static_cast<double>(2 * n);
    return std::sqrt(sum / denom);
}

double stereoZeroCrossHz(const std::vector<float>& left, const std::vector<float>& right, int begin, int end,
                         double sampleRate) {
    int crossings = 0;
    for (int i = begin + 1; i < end; ++i) {
        const double prev = 0.5 * (static_cast<double>(left[static_cast<size_t>(i - 1)]) +
                                   static_cast<double>(right[static_cast<size_t>(i - 1)]));
        const double cur = 0.5 * (static_cast<double>(left[static_cast<size_t>(i)]) +
                                  static_cast<double>(right[static_cast<size_t>(i)]));
        if ((prev < 0.0 && cur >= 0.0) || (prev >= 0.0 && cur < 0.0)) {
            ++crossings;
        }
    }
    const double seconds = static_cast<double>(end - begin) / sampleRate;
    return seconds > 0.0 ? static_cast<double>(crossings) / (2.0 * seconds) : 0.0;
}

void processMasterChain(MasterChain& chain, std::vector<float>& left, std::vector<float>& right, int chunk) {
    const size_t frames = left.size();
    size_t pos = 0;
    while (pos < frames) {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(chunk), frames - pos));
        chain.process(left.data() + pos, right.data() + pos, n);
        pos += static_cast<size_t>(n);
    }
}

std::vector<float> sineVector(size_t frames, double sampleRate, double hz, double amplitude) {
    std::vector<float> out(frames, 0.0f);
    for (size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * 3.14159265358979323846 * hz *
                                                        static_cast<double>(i) / sampleRate));
    }
    return out;
}

void testMasterChainStandalone() {
    {
        MasterChainConfig bad;
        bad.enabled = true;
        bad.highPassHz = -5.0f;
        bad.lowShelfHz = 0.0f;
        bad.lowShelfGainDb = std::numeric_limits<float>::quiet_NaN();
        bad.midHz = 100000.0f;
        bad.midQ = 0.0f;
        bad.midGainDb = 100.0f;
        bad.highShelfHz = 20.0f;
        bad.highShelfGainDb = -100.0f;
        bad.compressorThresholdDb = -200.0f;
        bad.compressorRatio = 0.1f;
        bad.compressorAttackMs = 0.0f;
        bad.compressorReleaseMs = -1.0f;
        bad.compressorKneeDb = 100.0f;
        bad.compressorMakeupDb = 100.0f;
        bad.monoBassHz = -10.0f;
        bad.limiterCeilingDb = 10.0f;
        bad.limiterLookaheadMs = 0.0f;
        bad.limiterReleaseMs = 0.0f;
        bad.outputTrimDb = 100.0f;
        const MasterChainConfig clean = normalizeMasterChain(bad);
        const MasterChainConfig defaults{};
        check(clean.enabled, "normalizeMasterChain keeps enabled flag");
        check(clean.highPassHz >= 10.0f && clean.highPassHz <= 80.0f, "normalizeMasterChain clamps high-pass cutoff");
        check(std::isfinite(clean.lowShelfGainDb) && clean.lowShelfGainDb >= -18.0f &&
                  clean.lowShelfGainDb <= 18.0f,
              "normalizeMasterChain sanitizes NaN shelf gain");
        check(clean.midHz >= 80.0f && clean.midHz <= 2000.0f, "normalizeMasterChain clamps mid frequency");
        check(clean.midQ >= 0.2f && clean.midQ <= 8.0f, "normalizeMasterChain clamps mid Q");
        check(clean.highShelfHz >= 2000.0f && clean.highShelfHz <= 16000.0f,
              "normalizeMasterChain clamps high shelf frequency");
        check(clean.compressorThresholdDb >= -60.0f && clean.compressorThresholdDb <= 0.0f,
              "normalizeMasterChain clamps compressor threshold");
        check(clean.compressorRatio >= 1.0f && clean.compressorRatio <= 20.0f,
              "normalizeMasterChain clamps compressor ratio");
        check(clean.compressorAttackMs >= 0.1f && clean.compressorReleaseMs >= 5.0f,
              "normalizeMasterChain clamps compressor timing");
        check(clean.monoBassHz >= 40.0f && clean.monoBassHz <= 500.0f,
              "normalizeMasterChain clamps mono-bass crossover");
        check(clean.limiterCeilingDb >= -12.0f && clean.limiterCeilingDb <= 0.0f,
              "normalizeMasterChain clamps limiter ceiling");
        check(clean.limiterLookaheadMs >= 0.2f && clean.limiterLookaheadMs <= 10.0f,
              "normalizeMasterChain clamps limiter look-ahead");
        check(clean.outputTrimDb >= -24.0f && clean.outputTrimDb <= 12.0f,
              "normalizeMasterChain clamps output trim");
        check(masterChainConfigsEqual(clean, normalizeMasterChain(clean)),
              "normalizeMasterChain is idempotent");
        check(!masterChainConfigsEqual(clean, defaults) && masterChainConfigsEqual(defaults, defaults),
              "masterChainConfigsEqual distinguishes and matches configs");
        MasterChainConfig other = defaults;
        other.lowShelfHz += 0.01f;
        check(!masterChainConfigsEqual(defaults, other), "masterChainConfigsEqual detects a one-field change");
    }

    // Disabled chain: exact identity, zero latency, and no allocation.
    {
        MasterChain chain;
        chain.prepare(48000.0);
        MasterChainConfig off{};
        chain.setConfig(off);
        check(!chain.enabled() && chain.latencySamples() == 0, "disabled master chain reports bypass and zero latency");
        std::vector<float> l(512), r(512);
        for (int i = 0; i < 512; ++i) {
            l[static_cast<size_t>(i)] = static_cast<float>(i) * 0.001f - 0.25f;
            r[static_cast<size_t>(i)] = -0.5f * l[static_cast<size_t>(i)] + 0.125f;
        }
        const std::vector<float> inL = l;
        const std::vector<float> inR = r;
        chain.process(l.data(), r.data(), 512);
        check(std::memcmp(inL.data(), l.data(), 512 * sizeof(float)) == 0 &&
                  std::memcmp(inR.data(), r.data(), 512 * sizeof(float)) == 0,
              "disabled master chain leaves buffers bit-exact");
        check(chain.memoryBytes() > 0, "prepared master chain reports its buffer memory");
    }

    // Configuration supplied before prepare() must survive prepare().
    {
        MasterChainConfig cfg;
        cfg.enabled = true;
        cfg.lowShelfGainDb = 1.5f;
        cfg.compressorEnabled = true;
        cfg.limiterEnabled = true;
        cfg.limiterCeilingDb = -1.0f;
        const MasterChainConfig normalized = normalizeMasterChain(cfg);
        MasterChain early;
        early.setConfig(cfg);
        check(early.enabled(), "setConfig before prepare reports enabled");
        early.prepare(48000.0);
        check(early.enabled() && masterChainConfigsEqual(early.config(), normalized),
              "prepare preserves a preconfigured master chain");
        check(early.latencySamples() > 0, "preconfigured master chain keeps limiter latency after prepare");
        const size_t frames = 4800;
        std::vector<float> earlyL(frames), earlyR(frames), laterL(frames), laterR(frames);
        for (size_t i = 0; i < frames; ++i) {
            const float sample = static_cast<float>(0.4 * std::sin(2.0 * 3.14159265358979323846 * 220.0 * static_cast<double>(i) / 48000.0));
            earlyL[i] = laterL[i] = sample;
            earlyR[i] = laterR[i] = 0.7f * sample;
        }
        MasterChain later;
        later.prepare(48000.0);
        later.setConfig(cfg);
        early.process(earlyL.data(), earlyR.data(), static_cast<int>(frames));
        later.process(laterL.data(), laterR.data(), static_cast<int>(frames));
        check(std::memcmp(earlyL.data(), laterL.data(), frames * sizeof(float)) == 0 &&
                  std::memcmp(earlyR.data(), laterR.data(), frames * sizeof(float)) == 0,
              "setConfig-before-prepare renders bit-identically to prepare-then-setConfig");
    }

    // Chunk invariance, determinism, reset completeness and allocation-free render.
    {
        MasterChainConfig cfg;
        cfg.enabled = true;
        cfg.lowShelfGainDb = 2.0f;
        cfg.midGainDb = -2.0f;
        cfg.highShelfGainDb = 1.5f;
        cfg.compressorEnabled = true;
        cfg.compressorThresholdDb = -18.0f;
        cfg.compressorRatio = 3.0f;
        cfg.compressorMakeupDb = 2.0f;
        cfg.monoBassEnabled = true;
        cfg.monoBassHz = 120.0f;
        cfg.limiterEnabled = true;
        cfg.limiterCeilingDb = -1.0f;
        cfg.limiterLookaheadMs = 2.5f;
        const size_t frames = 24000;
        std::vector<float> baseL(frames);
        std::vector<float> baseR(frames);
        SplitMix64 rng(0x51A7EULL);
        for (size_t i = 0; i < frames; ++i) {
            const double t = static_cast<double>(i) / 48000.0;
            const double s = 0.55 * std::sin(2.0 * 3.14159265358979323846 * 55.0 * t) +
                             0.45 * std::sin(2.0 * 3.14159265358979323846 * 440.0 * t) +
                             (rng.unipolar() - 0.5) * 0.2;
            baseL[i] = static_cast<float>(s);
            baseR[i] = static_cast<float>(0.4 * s + 0.25 * std::sin(2.0 * 3.14159265358979323846 * 190.0 * t));
        }
        MasterChain small;
        small.prepare(48000.0);
        small.setConfig(cfg);
        MasterChain large;
        large.prepare(48000.0);
        large.setConfig(cfg);
        std::vector<float> lSmall = baseL;
        std::vector<float> rSmall = baseR;
        std::vector<float> lLarge = baseL;
        std::vector<float> rLarge = baseR;
        processMasterChain(small, lSmall, rSmall, 17);
        processMasterChain(large, lLarge, rLarge, 128);
        check(std::memcmp(lSmall.data(), lLarge.data(), frames * sizeof(float)) == 0 &&
                  std::memcmp(rSmall.data(), rLarge.data(), frames * sizeof(float)) == 0,
              "master chain output is bit-identical across chunk sizes");
        check(countNonFinite(lSmall, rSmall) == 0 && countNonFinite(lLarge, rLarge) == 0,
              "master chain output is finite");
        check(small.maxLimiterReductionDb() == large.maxLimiterReductionDb() &&
                  small.maxLimiterReductionDb() > 0.2,
              "master chain limiter reduction is chunk-independent and active");
        check(small.maxCompressorReductionDb() > 0.5, "master chain compressor reduction is active");
        check(small.latencySamples() == 372 && large.latencySamples() == 372,
              "default master chain latency is 372 samples at 48 kHz");

        // Reset must reproduce identical output and clear meters.
        std::vector<float> l2 = baseL;
        std::vector<float> r2 = baseR;
        small.reset();
        check(small.maxLimiterReductionDb() == 0.0 && small.maxCompressorReductionDb() == 0.0,
              "master chain reset clears reduction meters");
        check(masterChainConfigsEqual(small.config(), cfg), "master chain reset keeps configuration");
        processMasterChain(small, l2, r2, 128);
        check(std::memcmp(lSmall.data(), l2.data(), frames * sizeof(float)) == 0 &&
                  std::memcmp(rSmall.data(), r2.data(), frames * sizeof(float)) == 0,
              "master chain reset restores bit-identical output");

        // Render path allocates nothing after prepare/setConfig.
        std::vector<float> l3 = baseL;
        std::vector<float> r3 = baseR;
        MasterChain preallocated;
        preallocated.prepare(48000.0);
        preallocated.setConfig(cfg);
        resetTrackedAllocations();
        setAllocationTracking(true);
        processMasterChain(preallocated, l3, r3, 64);
        setAllocationTracking(false);
        check(trackedAllocations() == 0, "master chain process allocates nothing");
    }

    // Tone shaping: HP blocks subsonic sine, shelves/bell boost their bands.
    {
        MasterChainConfig flat;
        flat.enabled = true;
        flat.highPassHz = 24.0f;
        MasterChainConfig shaped = flat;
        shaped.lowShelfHz = 110.0f;
        shaped.lowShelfGainDb = 6.0f;
        shaped.midHz = 350.0f;
        shaped.midQ = 0.9f;
        shaped.midGainDb = 6.0f;
        shaped.highShelfHz = 8500.0f;
        shaped.highShelfGainDb = 6.0f;
        const size_t frames = 48000;
        auto shapedGainDb = [&](double hz) {
            std::vector<float> a = sineVector(frames, 48000.0, hz, 0.25);
            std::vector<float> b = sineVector(frames, 48000.0, hz, 0.25);
            std::vector<float> ar = a;
            std::vector<float> br = b;
            MasterChain flatChain;
            flatChain.prepare(48000.0);
            flatChain.setConfig(flat);
            MasterChain shapedChain;
            shapedChain.prepare(48000.0);
            shapedChain.setConfig(shaped);
            processMasterChain(flatChain, a, ar, 128);
            processMasterChain(shapedChain, b, br, 128);
            const double flatRms = stereoRms(a, ar, 12000, 40000, true);
            const double shapedRms = stereoRms(b, br, 12000, 40000, true);
            return 20.0 * std::log10(std::max(shapedRms, 1.0e-12) / std::max(flatRms, 1.0e-12));
        };
        check(shapedGainDb(60.0) > 3.5, "master low shelf boosts 60 Hz by more than 3.5 dB");
        check(shapedGainDb(350.0) > 4.0, "master mid bell boosts 350 Hz by more than 4 dB");
        check(shapedGainDb(10000.0) > 3.5, "master high shelf boosts 10 kHz by more than 3.5 dB");

        std::vector<float> input = sineVector(frames, 48000.0, 5.0, 0.25);
        std::vector<float> l = input;
        std::vector<float> r = input;
        MasterChain chain;
        chain.prepare(48000.0);
        chain.setConfig(flat);
        processMasterChain(chain, l, r, 128);
        const double inRms = stereoRms(input, input, 12000, 40000, true);
        const double outRms = stereoRms(l, r, 12000, 40000, true);
        check(outRms < inRms * 0.1, "master high-pass attenuates a 5 Hz sine by more than 20 dB");
    }

    // Compressor, mono bass and limiter isolated checks.
    {
        const size_t frames = 96000;
        std::vector<float> inL = sineVector(frames, 48000.0, 1000.0, 0.5);
        std::vector<float> inR = inL;
        {
            MasterChainConfig cfg;
            cfg.enabled = true;
            cfg.compressorEnabled = true;
            cfg.compressorThresholdDb = -20.0f;
            cfg.compressorRatio = 4.0f;
            cfg.compressorAttackMs = 1.0f;
            cfg.compressorReleaseMs = 50.0f;
            cfg.compressorKneeDb = 0.0f;
            cfg.compressorMakeupDb = 0.0f;
            MasterChain chain;
            chain.prepare(48000.0);
            chain.setConfig(cfg);
            std::vector<float> l = inL;
            std::vector<float> r = inR;
            processMasterChain(chain, l, r, 128);
            const double inRms = stereoRms(inL, inR, 48000, 90000, true);
            const double outRms = stereoRms(l, r, 48000, 90000, true);
            const double reduction = 20.0 * std::log10(inRms / std::max(outRms, 1.0e-12));
            check(reduction > 6.0, "master compressor reduces a -6 dBFS 1 kHz sine by more than 6 dB");
            check(chain.maxCompressorReductionDb() > 8.0, "master compressor meter records the gain reduction");
            check(chain.maxLimiterReductionDb() == 0.0, "master limiter stays idle when disabled");
        }
        {
            MasterChainConfig cfg;
            cfg.enabled = true;
            cfg.compressorEnabled = true;
            cfg.compressorThresholdDb = -20.0f;
            cfg.compressorRatio = 4.0f;
            cfg.compressorAttackMs = 1.0f;
            cfg.compressorReleaseMs = 50.0f;
            cfg.compressorKneeDb = 0.0f;
            MasterChain chain;
            chain.prepare(48000.0);
            chain.setConfig(cfg);
            std::vector<float> l = inL;
            std::vector<float> r = inR;
            processMasterChain(chain, l, r, 128);
            // After the signal falls to a low level, the detector releases.
            std::vector<float> quietL = sineVector(48000, 48000.0, 1000.0, 0.01);
            std::vector<float> quietR = quietL;
            processMasterChain(chain, quietL, quietR, 128);
            const double quietRms = stereoRms(quietL, quietR, 43000, 48000, true);
            const double expected = 0.01 / std::sqrt(2.0);
            const double errorDb = 20.0 * std::log10(quietRms / expected);
            check(std::fabs(errorDb) < 0.8, "master compressor releases back to unity on a quiet sine");
        }
        {
            MasterChainConfig cfg;
            cfg.enabled = true;
            cfg.monoBassEnabled = true;
            cfg.monoBassHz = 120.0f;
            const double amp = 0.4;
            std::vector<float> low = sineVector(frames, 48000.0, 60.0, amp);
            std::vector<float> sideL = low;
            std::vector<float> sideR(frames);
            for (size_t i = 0; i < frames; ++i) {
                sideR[i] = -low[i];
            }
            MasterChain chain;
            chain.prepare(48000.0);
            chain.setConfig(cfg);
            processMasterChain(chain, sideL, sideR, 128);
            auto sideRms = [&](const std::vector<float>& l, const std::vector<float>& r, int a, int b) {
                double sum = 0.0;
                for (int i = a; i < b; ++i) {
                    const double s = 0.5 * (static_cast<double>(l[static_cast<size_t>(i)]) -
                                            static_cast<double>(r[static_cast<size_t>(i)]));
                    sum += s * s;
                }
                return std::sqrt(sum / static_cast<double>(b - a));
            };
            const double lowSideIn = sideRms(low, sideR, 48000, 90000);
            const double lowSideOut = sideRms(sideL, sideR, 48000, 90000);
            check(lowSideOut < lowSideIn * 0.2, "master mono bass attenuates 60 Hz side by more than 14 dB");

            std::vector<float> high = sineVector(frames, 48000.0, 2000.0, amp);
            std::vector<float> highL = high;
            std::vector<float> highR(frames);
            for (size_t i = 0; i < frames; ++i) {
                highR[i] = -high[i];
            }
            MasterChain chain2;
            chain2.prepare(48000.0);
            chain2.setConfig(cfg);
            processMasterChain(chain2, highL, highR, 128);
            const double highSideIn = sideRms(high, highR, 48000, 90000);
            const double highSideOut = sideRms(highL, highR, 48000, 90000);
            check(highSideOut > highSideIn * 0.9, "master mono bass leaves a 2 kHz side signal unchanged");

            std::vector<float> midL = low;
            std::vector<float> midR = low;
            MasterChain chain3;
            chain3.prepare(48000.0);
            chain3.setConfig(cfg);
            processMasterChain(chain3, midL, midR, 128);
            check(std::fabs(stereoRms(midL, midR, 48000, 90000, true) - amp / std::sqrt(2.0)) < 0.01,
                  "master mono bass keeps the 60 Hz mid signal intact");
        }
        {
            MasterChainConfig cfg;
            cfg.enabled = true;
            cfg.limiterEnabled = true;
            cfg.limiterCeilingDb = -1.0f;
            cfg.limiterLookaheadMs = 2.5f;
            cfg.limiterReleaseMs = 80.0f;
            std::vector<float> l = sineVector(96000, 48000.0, 997.0, 1.5);
            std::vector<float> r = l;
            MasterChain chain;
            chain.prepare(48000.0);
            chain.setConfig(cfg);
            processMasterChain(chain, l, r, 128);
            const double peak = peakBoth(l, r);
            const double ceilingLin = std::pow(10.0, -1.0 / 20.0);
            check(peak <= ceilingLin * 1.01, "master limiter keeps sample peak at or below the ceiling");
            check(peak > 0.7, "master limiter output stays musically loud");
            check(chain.maxLimiterReductionDb() > 3.0, "master limiter meter records gain reduction");
            check(chain.maxCompressorReductionDb() == 0.0, "master compressor stays idle when disabled");
            check(countNonFinite(l, r) == 0, "master limiter output is finite");
        }
        {
            MasterChainConfig cfg;
            cfg.enabled = true;
            cfg.outputTrimDb = -6.0f;
            std::vector<float> l = sineVector(frames, 48000.0, 1000.0, 0.25);
            std::vector<float> r = l;
            MasterChain chain;
            chain.prepare(48000.0);
            chain.setConfig(cfg);
            processMasterChain(chain, l, r, 128);
            const double ratio = stereoRms(l, r, 48000, 90000, true) / (0.25 / std::sqrt(2.0));
            check(std::fabs(ratio - 0.5) < 0.02, "master output trim applies -6 dB");
        }
    }

    // Latency scales with sample rate and limiter toggle.
    {
        for (double rate : {44100.0, 48000.0, 96000.0}) {
            MasterChainConfig cfg;
            cfg.enabled = true;
            cfg.limiterEnabled = true;
            cfg.limiterLookaheadMs = 2.5f;
            MasterChain chain;
            chain.prepare(rate);
            chain.setConfig(cfg);
            const int look = static_cast<int>(std::lround(2.5e-3 * rate));
            check(chain.latencySamples() == 3 * look + 12, "master limiter latency matches the look-ahead formula at each rate");
            std::vector<float> l(4096, 0.5f);
            std::vector<float> r = l;
            chain.process(l.data(), r.data(), 4096);
            check(countNonFinite(l, r) == 0, "master chain runs finite at each supported sample rate");
            cfg.limiterEnabled = false;
            chain.setConfig(cfg);
            check(chain.latencySamples() == 0, "master latency returns to zero when the limiter is disabled");
        }
    }
}

void testCinematicVoiceAndModes() {
    {
        CinematicParams bad;
        bad.enabled = true;
        bad.mode = static_cast<CinematicMode>(99);
        bad.outputLevel = -2.0f;
        bad.brightness = std::numeric_limits<float>::quiet_NaN();
        bad.motion = 5.0f;
        bad.noiseMix = -1.0f;
        bad.subMix = 5.0f;
        bad.metallicMix = -1.0f;
        bad.drive = 5.0f;
        bad.width = 3.0f;
        bad.attackSeconds = -1.0f;
        bad.releaseSeconds = 0.0f;
        bad.durationSeconds = 100.0f;
        bad.rateHz = 0.0f;
        bad.clusterSemitones = 50.0f;
        bad.detuneCents = 10000.0f;
        bad.pitchStartSemitones = 100.0f;
        bad.pitchEndSemitones = -100.0f;
        bad.sweepStartHz = 1.0f;
        bad.sweepEndHz = 1.0e7f;
        bad.formantHz = 1.0f;
        bad.panTravel = 5.0f;
        const CinematicParams clean = normalizeCinematicParams(bad);
        check(clean.enabled, "normalizeCinematicParams keeps enabled flag");
        check(std::isfinite(clean.brightness) && clean.brightness >= 0.0f && clean.brightness <= 1.0f,
              "normalizeCinematicParams sanitizes NaN brightness");
        check(clean.motion >= 0.0f && clean.motion <= 1.0f, "normalizeCinematicParams clamps motion");
        check(clean.noiseMix >= 0.0f && clean.noiseMix <= 1.5f, "normalizeCinematicParams clamps noise mix");
        check(clean.subMix >= 0.0f && clean.subMix <= 1.5f, "normalizeCinematicParams clamps sub mix");
        check(clean.drive >= 0.0f && clean.drive <= 1.0f, "normalizeCinematicParams clamps drive");
        check(clean.width >= 0.0f && clean.width <= 2.0f, "normalizeCinematicParams clamps width");
        check(clean.attackSeconds >= 0.0f && clean.releaseSeconds >= 0.01f && clean.durationSeconds <= 20.0f,
              "normalizeCinematicParams clamps envelope times");
        check(clean.rateHz >= 0.25f && clean.rateHz <= 8.0f, "normalizeCinematicParams clamps pulse rate");
        check(clean.clusterSemitones >= -12.0f && clean.clusterSemitones <= 12.0f,
              "normalizeCinematicParams clamps cluster spread");
        check(clean.detuneCents >= 0.0f && clean.detuneCents <= 100.0f, "normalizeCinematicParams clamps detune");
        check(clean.pitchStartSemitones >= -24.0f && clean.pitchStartSemitones <= 24.0f &&
                  clean.pitchEndSemitones >= -36.0f && clean.pitchEndSemitones <= 36.0f,
              "normalizeCinematicParams clamps pitch sweep");
        check(clean.sweepStartHz >= 20.0f && clean.sweepEndHz <= 18000.0f, "normalizeCinematicParams clamps sweep range");
        check(clean.formantHz >= 150.0f && clean.formantHz <= 4000.0f, "normalizeCinematicParams clamps formant");
        check(clean.panTravel >= 0.0f && clean.panTravel <= 1.0f, "normalizeCinematicParams clamps pan travel");
        check(clean.mode == CinematicMode::Drone, "normalizeCinematicParams repairs an invalid mode");
        check(cinematicParamsEqual(clean, normalizeCinematicParams(clean)), "normalizeCinematicParams is idempotent");
        const CinematicParams defaults{};
        check(!cinematicParamsEqual(clean, defaults), "cinematicParamsEqual detects differences");

        std::array<std::string, kCinematicModeCount> names{};
        bool namesUnique = true;
        for (int i = 0; i < kCinematicModeCount; ++i) {
            names[static_cast<size_t>(i)] = cinematicModeName(static_cast<CinematicMode>(i));
            if (names[static_cast<size_t>(i)].empty()) {
                namesUnique = false;
            }
            for (int j = 0; j < i; ++j) {
                if (names[static_cast<size_t>(i)] == names[static_cast<size_t>(j)]) {
                    namesUnique = false;
                }
            }
        }
        check(namesUnique, "every cinematic mode has a unique non-empty name");
        check(std::string(cinematicModeName(static_cast<CinematicMode>(99))) == "Drone",
              "unknown cinematic mode falls back to the safe Drone name");
    }

    // Every mode renders finite, audible audio; one-shots end and sustained
    // modes release cleanly. Modes are waveform-distinct.
    struct ModeCase {
        CinematicMode mode;
        int midi;
        bool oneShot;
    };
    const ModeCase cases[] = {{CinematicMode::Drone, 36, false},   {CinematicMode::Tension, 38, false},
                              {CinematicMode::Riser, 48, false},   {CinematicMode::Whoosh, 60, true},
                              {CinematicMode::Impact, 26, true},   {CinematicMode::Braam, 36, false}};
    const int sampleRate = 48000;
    const int frames = 2 * sampleRate;
    std::vector<std::vector<float>> modeMono(static_cast<size_t>(kCinematicModeCount));
    for (int m = 0; m < kCinematicModeCount; ++m) {
        const ModeCase& c = cases[m];
        CinematicParams p;
        p.enabled = true;
        p.mode = c.mode;
        p.outputLevel = 0.65f;
        p.noiseMix = 0.55f;
        p.subMix = 0.45f;
        p.metallicMix = 0.45f;
        p.drive = 0.20f;
        p.width = 0.85f;
        p.attackSeconds = 0.02f;
        p.releaseSeconds = 0.25f;
        p.durationSeconds = 1.5f;
        p.rateHz = 2.0f;
        p.sweepStartHz = 200.0f;
        p.sweepEndHz = 6000.0f;
        p.formantHz = 900.0f;
        p.pitchStartSemitones = c.mode == CinematicMode::Impact ? 11.0f : 0.0f;
        p.pitchEndSemitones = c.mode == CinematicMode::Impact ? -5.0f : 12.0f;
        p.panTravel = c.mode == CinematicMode::Whoosh ? 1.0f : 0.0f;
        p = normalizeCinematicParams(p);

        CinematicVoice voice;
        voice.prepare(48000.0);
        voice.start(123, c.midi, 0.9f, p, 1.0);
        std::vector<float> l(static_cast<size_t>(frames), 0.0f);
        std::vector<float> r(static_cast<size_t>(frames), 0.0f);
        const int releaseAt = c.oneShot ? -1 : sampleRate;
        bool released = false;
        int pos = 0;
        while (pos < frames) {
            if (!c.oneShot && !released && pos >= releaseAt) {
                voice.release();
                released = true;
            }
            const int n = std::min(64, frames - pos);
            voice.addSamples(l.data() + pos, r.data() + pos, n);
            pos += n;
        }
        const double peak = peakBoth(l, r);
        check(countNonFinite(l, r) == 0, std::string("cinematic mode renders finite audio: ") + cinematicModeName(c.mode));
        check(peak > 0.01 && peak < 8.0, std::string("cinematic mode is audible without runaway level: ") + cinematicModeName(c.mode));
        if (c.oneShot) {
            check(!voice.isActive(), std::string("cinematic one-shot ends by itself: ") + cinematicModeName(c.mode));
        } else {
            check(!voice.isActive(), std::string("cinematic sustained mode releases to silence: ") + cinematicModeName(c.mode));
            check(std::fabs(stereoRms(l, r, frames - sampleRate / 4, frames)) < 0.002,
                  std::string("cinematic sustained release tail is silent: ") + cinematicModeName(c.mode));
        }
        modeMono[static_cast<size_t>(m)].resize(static_cast<size_t>(sampleRate));
        for (int i = 0; i < sampleRate; ++i) {
            modeMono[static_cast<size_t>(m)][static_cast<size_t>(i)] =
                0.5f * (l[static_cast<size_t>(i)] + r[static_cast<size_t>(i)]);
        }
    }
    bool distinct = true;
    for (int a = 0; a < kCinematicModeCount; ++a) {
        for (int b = a + 1; b < kCinematicModeCount; ++b) {
            double diff = 0.0;
            double energy = 0.0;
            for (int i = 0; i < sampleRate; ++i) {
                const double x = modeMono[static_cast<size_t>(a)][static_cast<size_t>(i)];
                const double y = modeMono[static_cast<size_t>(b)][static_cast<size_t>(i)];
                diff += (x - y) * (x - y);
                energy += x * x;
            }
            if (diff < 0.05 * std::max(energy, 1.0e-9)) {
                distinct = false;
            }
        }
    }
    check(distinct, "all six cinematic modes are waveform-distinct");

    // Chunk invariance and determinism for a sustained voice.
    {
        CinematicParams p = CinematicParams{};
        p.enabled = true;
        p.mode = CinematicMode::Drone;
        p.durationSeconds = 3.0f;
        p.width = 0.8f;
        p = normalizeCinematicParams(p);
        const int smallFrames = 36000;
        const RenderedStereo a = renderCinematicVoice(p, 36, 0.85f, smallFrames, 29);
        const RenderedStereo b = renderCinematicVoice(p, 36, 0.85f, smallFrames, 256);
        const RenderedStereo c = renderCinematicVoice(p, 36, 0.85f, smallFrames, 64);
        check(std::memcmp(a.left.data(), b.left.data(), static_cast<size_t>(smallFrames) * sizeof(float)) == 0 &&
                  std::memcmp(a.right.data(), b.right.data(), static_cast<size_t>(smallFrames) * sizeof(float)) == 0,
              "cinematic voice is bit-identical across chunk sizes");
        check(std::memcmp(a.left.data(), c.left.data(), static_cast<size_t>(smallFrames) * sizeof(float)) == 0,
              "cinematic voice is deterministic across instances");
        CinematicVoice pitchVoice;
        pitchVoice.prepare(48000.0);
        CinematicParams pp = p;
        pp.mode = CinematicMode::Drone;
        pitchVoice.start(5, 48, 0.8f, pp, 1.0);
        pitchVoice.setPitchRatio(2.0);
        check(std::fabs(pitchVoice.pitchRatio() - 2.0) < 1.0e-9 && pitchVoice.progress() >= 0.0f &&
                  pitchVoice.progress() <= 1.0f && pitchVoice.memoryBytes() == 0,
              "cinematic voice exposes pitch ratio, progress and zero per-voice backing memory");
    }

    // Mode-specific motion: whoosh pan travel, impact pitch drop and decay,
    // riser growth, tension pulse.
    {
        CinematicParams p;
        p.enabled = true;
        p.mode = CinematicMode::Whoosh;
        p.durationSeconds = 2.8f;
        p.attackSeconds = 0.05f;
        p.releaseSeconds = 0.25f;
        p.outputLevel = 0.65f;
        p.noiseMix = 0.8f;
        p.panTravel = 1.0f;
        const RenderedStereo pan = renderCinematicVoice(normalizeCinematicParams(p), 60, 0.85f, 134400, 64);
        const double earlyL = stereoRms(pan.left, pan.right, 9600, 43200, true);
        const double earlyR = stereoRms(pan.left, pan.right, 9600, 43200, false, true);
        const double lateL = stereoRms(pan.left, pan.right, 91200, 124800, true);
        const double lateR = stereoRms(pan.left, pan.right, 91200, 124800, false, true);
        check(earlyL > earlyR * 1.15, "whoosh begins on the left side");
        check(lateR > lateL * 1.15, "whoosh travels to the right side");
    }
    {
        CinematicParams p;
        p.enabled = true;
        p.mode = CinematicMode::Impact;
        p.durationSeconds = 3.0f;
        p.attackSeconds = 0.002f;
        p.releaseSeconds = 0.05f;
        p.outputLevel = 0.75f;
        p.subMix = 0.75f;
        p.noiseMix = 0.5f;
        p.metallicMix = 0.6f;
        p.drive = 0.45f;
        p.pitchStartSemitones = 11.0f;
        p.pitchEndSemitones = -5.0f;
        const RenderedStereo hit = renderCinematicVoice(normalizeCinematicParams(p), 26, 0.95f, 96000, 64);
        const double earlyZc = stereoZeroCrossHz(hit.left, hit.right, 960, 5760, 48000.0);
        const double lateZc = stereoZeroCrossHz(hit.left, hit.right, 24000, 43200, 48000.0);
        const double earlyRms = stereoRms(hit.left, hit.right, 960, 9600);
        const double lateRms = stereoRms(hit.left, hit.right, 57600, 86400);
        check(earlyZc > lateZc * 1.15, "impact pitch falls across the first hit");
        check(earlyRms > lateRms * 2.0, "impact envelope decays from hit to ring tail");
    }
    {
        CinematicParams p;
        p.enabled = true;
        p.mode = CinematicMode::Riser;
        p.durationSeconds = 4.0f;
        p.attackSeconds = 0.08f;
        p.releaseSeconds = 0.30f;
        p.outputLevel = 0.6f;
        p.brightness = 0.6f;
        p.noiseMix = 0.55f;
        const RenderedStereo rise = renderCinematicVoice(normalizeCinematicParams(p), 48, 0.85f, 120000, 64);
        const double early = stereoRms(rise.left, rise.right, 4800, 19200);
        const double late = stereoRms(rise.left, rise.right, 86400, 115200);
        check(late > early * 2.0, "riser grows by at least 6 dB over its first 2.4 seconds");
        check(rise.voiceActiveAtEnd, "riser stays active while held");
    }
    {
        CinematicParams p;
        p.enabled = true;
        p.mode = CinematicMode::Tension;
        p.durationSeconds = 4.0f;
        p.attackSeconds = 0.15f;
        p.releaseSeconds = 0.25f;
        p.outputLevel = 0.65f;
        p.metallicMix = 0.72f;
        p.noiseMix = 0.45f;
        p.rateHz = 2.0f;
        const RenderedStereo bed = renderCinematicVoice(normalizeCinematicParams(p), 38, 0.85f, 144000, 64);
        std::vector<double> windows;
        for (int start = 24000; start + 1200 <= 120000; start += 1200) {
            windows.push_back(stereoRms(bed.left, bed.right, start, start + 1200));
        }
        std::vector<double> sorted = windows;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted[sorted.size() / 2];
        const double peakWindow = sorted.back();
        check(peakWindow > median * 1.25, "tension pulse creates a clear 2 Hz envelope modulation");
    }
}

void testCinematicPresetsAndMacros() {
    const std::array<float, kMacroCount> neutral = [] {
        std::array<float, kMacroCount> m{};
        m.fill(0.5f);
        return m;
    }();
    for (int index = kCinematicPresetStart; index < kPresetCount; ++index) {
        const EnginePreset base = makePreset(index);
        const std::string label = presetName(index);
        check(base.id == index && base.cinematic.enabled && base.master.enabled,
              "cinematic preset enables its voice and master chain: " + label);
        check(base.master.limiterEnabled && base.master.compressorEnabled && base.master.monoBassEnabled,
              "cinematic preset enables compression, mono bass and limiting: " + label);
        check(presetsBitEqual(base, normalizePreset(base)), "cinematic preset is normalized at the factory: " + label);
        check(presetsBitEqual(presetWithMacros(base, neutral), base),
              "neutral macros leave a cinematic preset bit-exact: " + label);
        std::array<float, kMacroCount> nans{};
        nans.fill(std::numeric_limits<float>::quiet_NaN());
        check(presetsBitEqual(presetWithMacros(base, nans), base),
              "NaN macros fall back to neutral on a cinematic preset: " + label);

        auto lowHigh = [&](MacroId id) {
            const size_t k = static_cast<size_t>(id);
            std::array<float, kMacroCount> a = neutral;
            std::array<float, kMacroCount> b = neutral;
            a[k] = 0.0f;
            b[k] = 1.0f;
            return std::pair<EnginePreset, EnginePreset>{presetWithMacros(base, a), presetWithMacros(base, b)};
        };
        {
            const auto [l, h] = lowHigh(MacroId::Dynamics);
            check(l.velocityCurve.exponent < base.velocityCurve.exponent &&
                      h.velocityCurve.exponent > base.velocityCurve.exponent,
                  "Dynamics macro moves the velocity exponent on cinematic preset: " + label);
        }
        {
            const auto [l, h] = lowHigh(MacroId::Timbre);
            check(l.cinematic.brightness < base.cinematic.brightness &&
                      h.cinematic.brightness > base.cinematic.brightness,
                  "Timbre macro moves cinematic brightness: " + label);
            check(l.cinematic.formantHz < base.cinematic.formantHz &&
                      h.cinematic.formantHz > base.cinematic.formantHz,
                  "Timbre macro moves cinematic formant: " + label);
            check(l.cinematic.metallicMix <= base.cinematic.metallicMix &&
                      h.cinematic.metallicMix >= base.cinematic.metallicMix,
                  "Timbre macro moves cinematic metallic mix without inversion: " + label);
        }
        {
            const auto [l, h] = lowHigh(MacroId::Air);
            check(l.cinematic.noiseMix < base.cinematic.noiseMix && h.cinematic.noiseMix > base.cinematic.noiseMix,
                  "Air macro moves cinematic noise mix: " + label);
        }
        {
            const auto [l, h] = lowHigh(MacroId::Motion);
            check(l.cinematic.motion < base.cinematic.motion && h.cinematic.motion > base.cinematic.motion,
                  "Motion macro moves cinematic motion: " + label);
            check(l.motionDepth <= base.motionDepth && h.motionDepth > base.motionDepth,
                  "Motion macro moves global tremolo depth: " + label);
        }
        {
            const auto [l, h] = lowHigh(MacroId::Space);
            check(l.reverbWet < base.reverbWet && h.reverbWet > base.reverbWet,
                  "Space macro moves the wet send: " + label);
        }
        {
            const auto [l, h] = lowHigh(MacroId::Width);
            check(l.width < base.width && h.width > base.width, "Width macro moves stereo width: " + label);
        }
        {
            const auto [l, h] = lowHigh(MacroId::Weight);
            check(l.cinematic.outputLevel < base.cinematic.outputLevel &&
                      h.cinematic.outputLevel > base.cinematic.outputLevel,
                  "Weight macro moves cinematic output level: " + label);
            check(l.cinematic.subMix < base.cinematic.subMix && h.cinematic.subMix > base.cinematic.subMix,
                  "Weight macro moves cinematic sub mix: " + label);
            check(l.cinematic.drive < base.cinematic.drive && h.cinematic.drive > base.cinematic.drive,
                  "Weight macro moves cinematic drive: " + label);
        }
    }

    // Factory presets 7-11 differ in name, family, mode and parameters.
    bool uniqueNames = true;
    bool uniqueModes = true;
    for (int a = kCinematicPresetStart; a < kPresetCount; ++a) {
        const PresetInfo infoA = presetInfo(a);
        const bool infoTextOk = infoA.name != nullptr && infoA.name[0] != '\0' && infoA.family != nullptr &&
                                infoA.family[0] != '\0' && infoA.articulation != nullptr && infoA.articulation[0] != '\0';
        check(infoTextOk,
              std::string("cinematic preset exposes name, family and articulation: ") + presetName(a));
        for (int b = a + 1; b < kPresetCount; ++b) {
            if (makePreset(a).cinematic.mode == makePreset(b).cinematic.mode) {
                uniqueModes = false;
            }
            if (std::string(presetName(a)) == presetName(b)) {
                uniqueNames = false;
            }
        }
    }
    check(uniqueNames && uniqueModes, "cinematic presets have unique names and unique modes");

    // Legacy presets stay outside the cinematic/master path.
    for (int index = 0; index < kLegacyPresetCount; ++index) {
        const EnginePreset p = makePreset(index);
        check(!p.cinematic.enabled && !p.master.enabled,
              "legacy preset keeps cinematic and master bypassed: " + std::string(presetName(index)));
    }

    // Normalization of raw cinematic/master fields, including ownership-safe clamping.
    {
        EnginePreset raw = makePreset(7);
        raw.cinematic.brightness = 9.0f;
        raw.cinematic.noiseMix = std::numeric_limits<float>::quiet_NaN();
        raw.cinematic.mode = static_cast<CinematicMode>(42);
        raw.master.highPassHz = 0.0f;
        raw.master.limiterCeilingDb = 5.0f;
        raw.master.outputTrimDb = -100.0f;
        raw.master.monoBassHz = 0.0f;
        const EnginePreset norm = normalizePreset(raw);
        check(norm.cinematic.brightness >= 0.0f && norm.cinematic.brightness <= 1.0f,
              "normalizePreset clamps out-of-range cinematic brightness");
        check(std::isfinite(norm.cinematic.noiseMix), "normalizePreset sanitizes NaN cinematic noise mix");
        check(norm.cinematic.mode == CinematicMode::Drone, "normalizePreset repairs an invalid cinematic mode");
        check(norm.master.highPassHz >= 10.0f, "normalizePreset clamps master high-pass");
        check(norm.master.limiterCeilingDb >= -12.0f && norm.master.limiterCeilingDb <= 0.0f,
              "normalizePreset clamps master limiter ceiling");
        check(norm.master.outputTrimDb >= -24.0f && norm.master.outputTrimDb <= 12.0f,
              "normalizePreset clamps master trim");
        check(norm.master.monoBassHz >= 40.0f, "normalizePreset clamps master mono-bass crossover");
        check(presetsBitEqual(norm, normalizePreset(norm)), "normalizePreset remains idempotent for cinematic fields");
    }
}

void testCinematicEngineIntegration() {
    const auto makeCinematicEngine = [](double sampleRate) {
        EngineConfig cfg = smallEngineConfig(sampleRate);
        return std::make_unique<PrototypeEngine>(cfg);
    };

    // Preset routing, shared master configuration and bypass on legacy presets.
    {
        auto engine = makeCinematicEngine(48000.0);
        engine->applyPreset(makePreset(7), 0.0);
        check(engine->cinematicActive() && engine->masterChain().enabled(),
              "preset 7 routes lane 0 to the cinematic voice and enables the master chain");
        check(engine->outputLatencySamples() == 372, "cinematic preset reports 372-sample master latency");
        const MasterChainConfig shared = engine->masterChain().config();
        bool sharedOk = true;
        bool latencyOk = true;
        bool activeOk = true;
        for (int index = 8; index < kPresetCount; ++index) {
            engine->applyPreset(makePreset(index), 0.0);
            sharedOk = sharedOk && masterChainConfigsEqual(shared, engine->masterChain().config());
            latencyOk = latencyOk && engine->outputLatencySamples() == 372;
            activeOk = activeOk && engine->cinematicActive() && engine->masterChain().enabled();
        }
        check(sharedOk, "all five cinematic presets share one master chain configuration");
        check(latencyOk, "all five cinematic presets keep the master latency constant");
        check(activeOk, "all five cinematic presets enable cinematic routing and master processing");
        engine->applyPreset(makePreset(0), 0.0);
        check(!engine->cinematicActive() && !engine->masterChain().enabled() && engine->outputLatencySamples() == 0,
              "legacy preset bypasses the cinematic voice and master chain");
        check(engine->cinematicInstrument() != nullptr, "engine exposes its cinematic instrument for diagnostics");
    }

    // Impact render: latency floor, audible transient, one-shot end and finite output.
    {
        auto engine = makeCinematicEngine(48000.0);
        engine->applyPreset(makePreset(11), 0.0);
        engine->scheduleNote(0, 0, 26, 0.95f, 2 * 48000);
        std::vector<float> l;
        std::vector<float> r;
        renderEngineToVectors(*engine, 8 * 48000, 128, l, r);
        check(countNonFinite(l, r) == 0, "cinematic engine render is finite");
        const double peak = peakBoth(l, r);
        check(peak > 0.05 && peak < 1.0, "mastered cinematic impact renders at a controlled level");
        bool zeroBeforeLatency = true;
        for (int i = 0; i < 360; ++i) {
            if (l[static_cast<size_t>(i)] != 0.0f || r[static_cast<size_t>(i)] != 0.0f) {
                zeroBeforeLatency = false;
            }
        }
        check(zeroBeforeLatency, "mastered output is silent before the reported latency");
        bool audibleAfterLatency = false;
        for (int i = 372; i < 4800; ++i) {
            if (std::fabs(static_cast<double>(l[static_cast<size_t>(i)])) > 1.0e-4) {
                audibleAfterLatency = true;
            }
        }
        check(audibleAfterLatency, "impact starts immediately after the latency window");
        check(engine->activeVoiceCount(0) == 0, "cinematic one-shot voice ends and leaves the voice pool");
        check(engine->cinematicInstrument()->stealCount() == 0, "single impact note needs no voice steal");
        double tailPeak = 0.0;
        for (size_t i = 7 * 48000; i < l.size(); ++i) {
            tailPeak = std::max(tailPeak, static_cast<double>(std::fabs(l[i])));
            tailPeak = std::max(tailPeak, static_cast<double>(std::fabs(r[i])));
        }
        check(tailPeak < 0.01, "cinematic impact has decayed after seven seconds");
    }

    // Buffer-size invariance, reset determinism and prefilled destination buffers.
    {
        auto engine = makeCinematicEngine(48000.0);
        engine->applyPreset(makePreset(9), 0.0);
        engine->scheduleNote(0, 0, 48, 0.85f, 2 * 48000);
        const uint64_t frames = 3 * 48000;
        std::vector<float> aL;
        std::vector<float> aR;
        renderEngineToVectors(*engine, frames, 37, aL, aR);
        engine->reset();
        std::vector<float> bL;
        std::vector<float> bR;
        renderEngineToVectors(*engine, frames, 256, bL, bR);
        check(std::memcmp(aL.data(), bL.data(), frames * sizeof(float)) == 0 &&
                  std::memcmp(aR.data(), bR.data(), frames * sizeof(float)) == 0,
              "mastered cinematic engine output is bit-identical across buffer sizes");
        check(countNonFinite(aL, aR) == 0 && peakBoth(aL, aR) > 0.01,
              "mastered cinematic riser renders finite and audible");

        engine->reset();
        std::vector<float> zL(512, 0.0f);
        std::vector<float> zR(512, 0.0f);
        engine->renderAdd(zL.data(), zR.data(), 512);
        engine->reset();
        std::vector<float> pL(512, 5.0f);
        std::vector<float> pR(512, -4.0f);
        engine->renderAdd(pL.data(), pR.data(), 512);
        bool prefilledExact = true;
        for (int i = 0; i < 512; ++i) {
            const float expectedL = zL[static_cast<size_t>(i)];
            const float actualL = pL[static_cast<size_t>(i)] - 5.0f;
            const float expectedR = zR[static_cast<size_t>(i)];
            const float actualR = pR[static_cast<size_t>(i)] + 4.0f;
            if (std::fabs(actualL - expectedL) > 2.0e-6f || std::fabs(actualR - expectedR) > 2.0e-6f) {
                prefilledExact = false;
            }
        }
        check(prefilledExact, "prefilled engine buffers are not processed by the master chain");
    }

    // Polyphony cap and stealing on the cinematic instrument.
    {
        CinematicParams p;
        p.enabled = true;
        p.mode = CinematicMode::Drone;
        CinematicInstrument instrument(48000.0, 4, p);
        std::vector<float> l(128, 0.0f);
        std::vector<float> r(128, 0.0f);
        for (int i = 0; i < 4; ++i) {
            instrument.noteOn(static_cast<uint64_t>(i + 1), 36 + i, 0.8f);
            instrument.addSamples(l.data(), r.data(), 128);
        }
        check(instrument.activeVoiceCount() == 4 && instrument.stealCount() == 0,
              "cinematic instrument fills its voice pool without stealing");
        instrument.noteOn(99, 48, 0.8f);
        instrument.addSamples(l.data(), r.data(), 128);
        check(instrument.activeVoiceCount() == 4 && instrument.stealCount() == 1,
              "cinematic instrument steals the oldest voice past its polyphony cap");
        check(countNonFinite(l, r) == 0, "cinematic voice stealing stays finite");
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
    testPianoSustainAndSympatheticBus();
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
    testVelocityCurveNoSaturation();
    testMacroBaseRelativeIdentity();
    testLaneOptions();
    testSoloPresetsAndNoteVariation();
    testPresetStateOwnership();
    testEnginePresetRecall();
    testEngineLiveRetuneBendPresets();
    testEnginePresetTransitions();
    testFdnLfoInterpolation();
    testFdnRestartFade();
    testEngineDiagnosticTonePath();
    testBitExactFastPaths();
    testMasterChainStandalone();
    testCinematicVoiceAndModes();
    testCinematicPresetsAndMacros();
    testCinematicEngineIntegration();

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
