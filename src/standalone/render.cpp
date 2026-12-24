#include "harness.h"

#include "core/engine.h"
#include "core/preset.h"
#include "core/test_tone_voice.h"
#include "core/tuning.h"
#include "core/wav.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace proto;

constexpr int kSr = 48000;

uint64_t framesAt(double seconds) {
    return static_cast<uint64_t>(std::llround(seconds * kSr));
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

float peakOf(const std::vector<float>& left, const std::vector<float>& right) {
    float peak = 0.0f;
    for (size_t i = 0; i < left.size(); ++i) {
        peak = std::max(peak, std::fabs(left[i]));
        peak = std::max(peak, std::fabs(right[i]));
    }
    return peak;
}

EngineConfig makeBaseConfig() {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 128;
    cfg.malletVoices = 48;
    cfg.membraneVoices = 48;
    cfg.pluckVoices = 48;
    cfg.reverbEnabled = false;
    cfg.reverbWet = 0.0f;
    return cfg;
}

// ---------------------------------------------------------------------------
// Demos
// ---------------------------------------------------------------------------

struct RenderReport {
    double durationSeconds = 0.0;
    double peak = 0.0;
    double rms = 0.0;
    int notes = 0;
};

RenderReport analyzeBuffer(const std::vector<float>& left, const std::vector<float>& right, int notes) {
    RenderReport r;
    r.notes = notes;
    r.durationSeconds = static_cast<double>(left.size()) / kSr;
    double sumSq = 0.0;
    float peak = 0.0f;
    for (size_t i = 0; i < left.size(); ++i) {
        peak = std::max(peak, std::fabs(left[i]));
        peak = std::max(peak, std::fabs(right[i]));
        sumSq += static_cast<double>(left[i]) * left[i] + static_cast<double>(right[i]) * right[i];
    }
    r.peak = static_cast<double>(peak);
    r.rms = std::sqrt(sumSq / static_cast<double>(std::max<size_t>(1, left.size() * 2)));
    return r;
}

RenderReport renderFeltPianoDemo(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.piano = FeltPianoParams{};
    cfg.piano.modes = 32;
    cfg.piano.felt = 0.78f;
    cfg.piano.hammerNoise = true;
    cfg.piano.hammerNoiseLevel = 0.32f;
    cfg.piano.outputLevel = 0.50f;
    cfg.reverb = makeHallConfig();
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.24f;
    PrototypeEngine engine(cfg);

    // 72 BPM at 48 kHz: 40,000 frames per beat. Four bars of D minor colour.
    const double beatFrames = 60.0 / 72.0 * kSr;
    int notes = 0;
    const auto add = [&](double beat, int midi, double durBeats, float vel) {
        engine.scheduleNote(static_cast<uint64_t>(std::llround(beat * beatFrames)), kLanePiano, midi, vel,
                            static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        ++notes;
    };

    // Bar 1: Dm(add9)
    add(0.0, 38, 4.0, 0.62f); add(0.0, 45, 4.0, 0.46f); add(0.5, 53, 3.5, 0.50f);
    add(1.0, 57, 3.0, 0.42f); add(1.5, 64, 2.25, 0.52f);
    add(0.0, 62, 0.9, 0.56f); add(1.0, 65, 0.9, 0.62f); add(2.0, 69, 1.4, 0.68f); add(3.5, 67, 0.5, 0.50f);
    // Bar 2: Bb(maj7)
    add(4.0, 46, 4.0, 0.58f); add(4.0, 53, 4.0, 0.44f); add(4.5, 50, 3.5, 0.42f);
    add(5.0, 57, 3.0, 0.40f);
    add(4.0, 67, 0.9, 0.55f); add(5.0, 65, 0.9, 0.50f); add(6.0, 62, 1.4, 0.58f); add(7.5, 60, 0.5, 0.45f);
    // Bar 3: F(add9)
    add(8.0, 41, 4.0, 0.60f); add(8.0, 48, 4.0, 0.45f); add(8.5, 57, 3.5, 0.50f);
    add(9.0, 60, 3.0, 0.40f);
    add(8.0, 69, 0.9, 0.62f); add(9.0, 72, 1.4, 0.68f); add(10.5, 69, 0.9, 0.55f); add(11.5, 67, 0.5, 0.48f);
    // Bar 4: C(add9)
    add(12.0, 36, 4.0, 0.55f); add(12.0, 43, 4.0, 0.45f); add(12.5, 52, 3.5, 0.48f);
    add(13.0, 62, 3.0, 0.40f);
    add(12.0, 67, 0.9, 0.58f); add(13.0, 64, 0.9, 0.55f); add(14.0, 60, 1.4, 0.50f); add(15.5, 62, 0.5, 0.44f);

    const uint64_t totalFrames = static_cast<uint64_t>(std::llround(16.0 * beatFrames)) + framesAt(5.0);
    std::vector<float> left;
    std::vector<float> right;
    renderEngineToVectors(engine, totalFrames, 128, left, right);
    const RenderReport report = analyzeBuffer(left, right, notes);
    writeWavPcm16(path, left, right, kSr);
    return report;
}

RenderReport renderModalPluckDemo(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.mallet = MalletParams{0.62f, 1.2f, 0.42f};
    cfg.membrane = MembraneParams{0.9f, 0.6f, 0.03f, 0.45f, 0.5f};
    cfg.pluck = PluckedStringParams{0.55f, 0.21f, 1.0f, 0.42f};
    cfg.reverb = makePlateConfig();
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.22f;
    PrototypeEngine engine(cfg);

    // 96 BPM at 48 kHz: 30,000 frames per beat.
    const double beatFrames = 60.0 / 96.0 * kSr;
    int notes = 0;
    const auto addPluck = [&](double beat, int midi, double durBeats, float vel) {
        engine.scheduleNote(static_cast<uint64_t>(std::llround(beat * beatFrames)), kLanePluck, midi, vel,
                            static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        ++notes;
    };
    const auto addMallet = [&](double beat, int midi, double durBeats, float vel) {
        engine.scheduleNote(static_cast<uint64_t>(std::llround(beat * beatFrames)), kLaneMallet, midi, vel,
                            static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        ++notes;
    };
    const auto addMembrane = [&](double beat, int midi, double durBeats, float vel) {
        engine.scheduleNote(static_cast<uint64_t>(std::llround(beat * beatFrames)), kLaneMembrane, midi, vel,
                            static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        ++notes;
    };

    const int chordBars[4][8] = {
        {50, 57, 62, 65, 69, 65, 62, 57}, // Dm
        {46, 53, 58, 62, 65, 62, 58, 53}, // Bb
        {53, 60, 65, 69, 72, 69, 65, 60}, // F
        {48, 55, 60, 64, 67, 64, 60, 55}, // C
    };
    const float arpVelocity[8] = {0.68f, 0.52f, 0.60f, 0.58f, 0.70f, 0.52f, 0.58f, 0.50f};
    for (int bar = 0; bar < 4; ++bar) {
        for (int i = 0; i < 8; ++i) {
            const double beat = static_cast<double>(bar * 4) + static_cast<double>(i) * 0.5;
            const float vel = arpVelocity[i] * (0.96f + 0.015f * static_cast<float>(bar));
            addPluck(beat, chordBars[bar][i], 2.25, vel);
        }
    }

    const double malletBeat[8] = {0.75, 2.75, 4.75, 6.75, 8.75, 10.75, 12.75, 14.75};
    const int malletNote[8] = {74, 81, 77, 74, 81, 84, 79, 76};
    const float malletVel[8] = {0.52f, 0.44f, 0.50f, 0.42f, 0.50f, 0.40f, 0.48f, 0.40f};
    for (int i = 0; i < 8; ++i) {
        addMallet(malletBeat[i], malletNote[i], 1.5, malletVel[i]);
    }

    const int lowDrum[4] = {38, 34, 41, 36};
    const double drumOffset[8] = {0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5};
    const int drumMidiOffset[8] = {0, 1, 2, 1, 0, 1, 2, 1}; // 0 = low, 1 = 50, 2 = 45
    const float drumVel[8] = {0.86f, 0.42f, 0.50f, 0.40f, 0.72f, 0.42f, 0.50f, 0.42f};
    for (int bar = 0; bar < 4; ++bar) {
        for (int i = 0; i < 8; ++i) {
            const int midi = drumMidiOffset[i] == 0 ? lowDrum[bar] : (drumMidiOffset[i] == 1 ? 50 : 45);
            addMembrane(static_cast<double>(bar * 4) + drumOffset[i], midi, 0.48, drumVel[i]);
        }
    }

    const uint64_t totalFrames = static_cast<uint64_t>(std::llround(16.0 * beatFrames)) + framesAt(3.8);
    std::vector<float> left;
    std::vector<float> right;
    renderEngineToVectors(engine, totalFrames, 128, left, right);
    const RenderReport report = analyzeBuffer(left, right, notes);
    writeWavPcm16(path, left, right, kSr);
    return report;
}

// ---------------------------------------------------------------------------
// Full 60-90 s blueprint cue proof demos for composer review (engine-only renders)
// ---------------------------------------------------------------------------

struct CueReport {
    std::string key;
    std::string file;
    std::string title;
    std::string description;
    std::string instruments;
    double tempoBpm = 0.0;
    std::string reverb;
    double reverbWet = 0.0;
    RenderReport render;
};

// Renders the cue, fades the master gain to zero with a real applyPreset ramp,
// then appends 200 ms of silence so the file starts and ends cleanly.
RenderReport renderCueWithEndFade(PrototypeEngine& engine, const std::string& path,
                                  double fadeStartSeconds, double fadeSeconds, int notes) {
    const uint64_t fadeStartFrame = framesAt(fadeStartSeconds);
    const uint64_t fadeFrames = framesAt(fadeSeconds);
    const uint64_t silenceFrames = framesAt(0.20);
    const uint64_t totalFrames = fadeStartFrame + fadeFrames + silenceFrames;
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> blockL(128, 0.0f);
    std::vector<float> blockR(128, 0.0f);
    auto renderRange = [&](uint64_t start, uint64_t end) {
        uint64_t pos = start;
        while (pos < end) {
            const int n = static_cast<int>(std::min<uint64_t>(128, end - pos));
            std::fill(blockL.begin(), blockL.end(), 0.0f);
            std::fill(blockR.begin(), blockR.end(), 0.0f);
            engine.renderAdd(blockL.data(), blockR.data(), n);
            std::copy_n(blockL.data(), n, left.data() + static_cast<size_t>(pos));
            std::copy_n(blockR.data(), n, right.data() + static_cast<size_t>(pos));
            pos += static_cast<uint64_t>(n);
        }
    };
    renderRange(0, fadeStartFrame);
    EnginePreset endPreset = engine.basePreset();
    endPreset.outputGain = 0.0f;
    engine.applyPreset(endPreset, fadeSeconds);
    renderRange(fadeStartFrame, totalFrames);
    const RenderReport report = analyzeBuffer(left, right, notes);
    writeWavPcm16(path, left, right, kSr);
    return report;
}

CueReport renderIntimateCue(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.piano = FeltPianoParams{};
    cfg.piano.modes = 32;
    cfg.piano.felt = 0.84f;
    cfg.piano.hammerNoise = true;
    cfg.piano.hammerNoiseLevel = 0.26f;
    cfg.piano.outputLevel = 0.55f;
    cfg.piano.decayScale = 1.08f;
    cfg.reverb = makeRoomConfig();
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.18f;
    cfg.width = 0.96f;
    cfg.outputGain = 1.032f;
    PrototypeEngine engine(cfg);

    const double bpm = 72.0;
    const double beatSeconds = 60.0 / bpm;
    const double beatFrames = beatSeconds * kSr;
    const double leadSeconds = 0.05;
    int notes = 0;
    const auto add = [&](double beat, int midi, double durBeats, float vel) {
        const uint64_t start = static_cast<uint64_t>(std::llround(leadSeconds * kSr + beat * beatFrames));
        const uint64_t dur = std::max<uint64_t>(1, static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        engine.scheduleNote(start, kLanePiano, midi, vel, dur);
        ++notes;
    };

    // Eight bars in D-flat major at 72 BPM: D-flat add9, B-flat minor 9,
    // G-flat add9, A-flat sus4, then a D-flat add9 resolution.
    // Bar 1: D-flat add9 (sparse opening).
    add(0.0, 37, 3.9, 0.46f); add(0.5, 53, 2.4, 0.32f); add(1.0, 56, 2.2, 0.36f);
    add(1.5, 61, 2.0, 0.38f); add(2.5, 56, 1.4, 0.34f); add(3.0, 63, 1.4, 0.32f);
    // Bar 2: D-flat add9 with the melody entering late.
    add(4.0, 37, 3.8, 0.42f); add(4.5, 53, 2.0, 0.30f); add(5.0, 56, 1.8, 0.32f);
    add(5.5, 61, 1.6, 0.35f); add(6.5, 63, 1.4, 0.33f);
    add(6.0, 65, 1.6, 0.48f); add(7.25, 68, 0.75, 0.43f);
    // Bar 3: B-flat minor 9.
    add(8.0, 46, 3.8, 0.48f); add(8.5, 53, 2.2, 0.32f); add(9.0, 56, 2.0, 0.34f);
    add(9.5, 61, 1.9, 0.37f); add(10.5, 65, 1.5, 0.36f); add(11.0, 68, 1.2, 0.33f);
    add(8.0, 70, 1.1, 0.50f); add(9.0, 68, 0.6, 0.42f); add(9.65, 65, 1.25, 0.46f);
    add(11.0, 68, 0.5, 0.38f); add(11.5, 70, 0.5, 0.42f);
    // Bar 4: B-flat minor 9, falling answer.
    add(12.0, 46, 3.8, 0.44f); add(12.5, 53, 2.0, 0.30f); add(13.0, 56, 1.8, 0.32f);
    add(13.5, 61, 1.6, 0.34f); add(14.5, 65, 1.2, 0.32f);
    add(12.0, 73, 1.5, 0.54f); add(13.5, 72, 0.5, 0.44f); add(14.0, 70, 1.4, 0.46f);
    add(15.5, 68, 0.5, 0.38f);
    // Bar 5: G-flat add9.
    add(16.0, 42, 3.8, 0.48f); add(16.5, 49, 2.2, 0.32f); add(17.0, 54, 2.0, 0.34f);
    add(17.5, 58, 1.8, 0.38f); add(18.5, 61, 1.5, 0.34f);
    add(16.0, 66, 1.0, 0.48f); add(17.0, 70, 1.5, 0.52f); add(18.5, 68, 0.5, 0.42f);
    add(19.0, 66, 1.0, 0.44f);
    // Bar 6: G-flat add9, softer turn.
    add(20.0, 42, 3.8, 0.42f); add(20.5, 49, 2.0, 0.30f); add(21.0, 54, 1.8, 0.32f);
    add(21.5, 58, 1.6, 0.34f); add(22.0, 65, 1.4, 0.36f);
    add(20.0, 65, 1.0, 0.46f); add(21.0, 63, 0.9, 0.42f); add(22.0, 61, 1.0, 0.40f);
    add(23.0, 63, 1.0, 0.44f);
    // Bar 7: A-flat sus4 resolving to A-flat.
    add(24.0, 44, 3.8, 0.50f); add(24.5, 51, 2.2, 0.34f); add(25.0, 56, 2.0, 0.36f);
    add(25.5, 61, 0.95f, 0.39f); add(26.6, 60, 1.2, 0.35f); add(27.0, 63, 1.0, 0.37f);
    add(24.0, 68, 1.5, 0.52f); add(25.5, 75, 1.0, 0.52f); add(26.6, 72, 1.1, 0.50f);
    // Bar 8: D-flat add9 resolution.
    add(28.0, 37, 3.9, 0.50f); add(28.0, 49, 3.0, 0.34f); add(28.5, 53, 2.2, 0.32f);
    add(29.0, 56, 2.0, 0.34f); add(29.5, 61, 1.6, 0.34f); add(30.2, 63, 1.4, 0.32f);
    add(28.0, 73, 2.8, 0.54f); add(28.5, 77, 2.2, 0.40f); add(30.0, 68, 1.4, 0.38f);
    add(30.5, 65, 1.2, 0.34f);

    // Bars 9-16: development. G-flat major 9, F minor 9, E-flat minor 9
    // and A-flat, with a flowing broken-chord left hand.
    struct IntimateLeftHand {
        int bass;
        int arp[7];
    };
    static const IntimateLeftHand kDevelopment[8] = {
        {42, {49, 53, 58, 61, 65, 61, 58}}, {42, {49, 53, 58, 61, 65, 61, 58}},
        {41, {48, 53, 56, 60, 63, 60, 56}}, {41, {48, 53, 56, 60, 63, 60, 56}},
        {39, {46, 51, 55, 58, 61, 58, 55}}, {39, {46, 51, 55, 58, 61, 58, 55}},
        {44, {51, 56, 61, 63, 68, 63, 61}}, {44, {51, 56, 60, 63, 68, 63, 60}}};
    // Bars 17-24: return. D-flat, B-flat minor, G-flat, A-flat and the
    // final D-flat chord, with bass octaves and soft lower melody harmony.
    static const IntimateLeftHand kReturn[8] = {
        {37, {49, 56, 53, 61, 56, 63, 61}}, {37, {49, 56, 53, 61, 56, 63, 61}},
        {46, {53, 58, 56, 61, 58, 65, 61}}, {46, {53, 58, 56, 61, 58, 65, 61}},
        {42, {49, 53, 58, 61, 65, 61, 58}}, {42, {49, 53, 58, 61, 65, 61, 58}},
        {44, {51, 56, 61, 63, 68, 63, 61}}, {37, {49, 56, 53, 61, 56, 63, 61}}};
    static const double kArpBeat[7] = {0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5};
    static const double kArpDur[7] = {1.85, 1.65, 1.45, 1.35, 1.25, 1.15, 1.05};
    static const float kArpVel[7] = {0.34f, 0.30f, 0.32f, 0.34f, 0.32f, 0.34f, 0.30f};
    static const float kDevDyn[8] = {0.95f, 0.97f, 0.98f, 1.00f, 0.98f, 1.00f, 1.04f, 1.08f};
    static const float kRetDyn[8] = {1.04f, 1.06f, 1.08f, 1.08f, 1.06f, 1.05f, 1.04f, 0.98f};
    for (int bar = 0; bar < 8; ++bar) {
        const double base = 32.0 + 4.0 * bar;
        const IntimateLeftHand& lh = kDevelopment[bar];
        const float dyn = kDevDyn[bar];
        add(base, lh.bass, 3.85, 0.47f * dyn);
        for (int i = 0; i < 7; ++i) {
            add(base + kArpBeat[i], lh.arp[i], kArpDur[i], kArpVel[i] * dyn);
        }
    }
    for (int bar = 0; bar < 8; ++bar) {
        const double base = 64.0 + 4.0 * bar;
        const IntimateLeftHand& lh = kReturn[bar];
        const float dyn = kRetDyn[bar];
        add(base, lh.bass, 3.85, 0.51f * dyn);
        add(base, lh.bass + 12, 3.5, 0.29f * dyn);
        for (int i = 0; i < 7; ++i) {
            add(base + kArpBeat[i], lh.arp[i], kArpDur[i], (kArpVel[i] + 0.035f) * dyn);
        }
    }
    // Development melody (bars 9-16).
    add(32.0, 70, 1.5, 0.50f); add(33.5, 73, 0.5, 0.44f); add(34.0, 77, 1.1, 0.54f); add(35.25, 75, 0.6, 0.46f);
    add(36.0, 73, 1.2, 0.50f); add(37.25, 75, 0.75, 0.46f); add(38.0, 70, 1.2, 0.48f); add(39.25, 68, 0.75, 0.42f);
    add(40.0, 68, 1.0, 0.48f); add(41.0, 72, 1.0, 0.54f); add(42.0, 75, 1.5, 0.56f); add(43.5, 72, 0.5, 0.46f);
    add(44.0, 70, 1.0, 0.50f); add(45.0, 72, 0.5, 0.46f); add(46.0, 68, 1.2, 0.48f); add(47.0, 65, 1.0, 0.44f);
    add(48.0, 70, 1.5, 0.48f); add(49.5, 73, 0.5, 0.44f); add(50.0, 68, 1.0, 0.46f); add(51.0, 66, 1.0, 0.44f);
    add(52.0, 65, 1.0, 0.44f); add(53.0, 68, 1.0, 0.46f); add(54.0, 70, 1.5, 0.50f); add(55.5, 73, 0.5, 0.44f);
    add(56.0, 70, 1.0, 0.50f); add(57.0, 72, 0.5, 0.46f); add(57.5, 75, 1.5, 0.56f); add(59.0, 72, 1.0, 0.48f);
    add(60.0, 68, 1.0, 0.50f); add(61.0, 72, 1.0, 0.52f); add(62.0, 75, 1.5, 0.54f); add(63.5, 72, 0.5, 0.46f);
    // Return melody (bars 17-24), higher and fuller.
    add(64.0, 77, 1.5, 0.58f); add(65.5, 75, 0.5, 0.50f); add(66.0, 73, 1.5, 0.56f); add(67.5, 72, 0.5, 0.48f);
    add(68.0, 73, 1.0, 0.56f); add(69.0, 75, 1.0, 0.54f); add(70.0, 77, 1.5, 0.60f); add(71.5, 73, 0.5, 0.50f);
    add(72.0, 70, 1.0, 0.56f); add(73.0, 73, 1.0, 0.58f); add(74.0, 72, 1.0, 0.52f); add(75.0, 70, 1.0, 0.50f);
    add(76.0, 73, 1.5, 0.56f); add(77.5, 72, 0.5, 0.48f); add(78.0, 70, 1.2, 0.52f); add(79.25, 68, 0.75, 0.48f);
    add(80.0, 70, 1.0, 0.54f); add(81.0, 73, 1.0, 0.56f); add(82.0, 77, 1.5, 0.60f); add(83.5, 75, 0.5, 0.50f);
    add(84.0, 73, 1.5, 0.56f); add(85.5, 70, 0.5, 0.48f); add(86.0, 68, 1.5, 0.52f); add(87.5, 65, 0.5, 0.44f);
    add(88.0, 75, 1.5, 0.58f); add(89.5, 73, 0.5, 0.50f); add(90.0, 72, 1.5, 0.56f); add(91.5, 70, 0.5, 0.48f);
    add(92.0, 73, 2.8, 0.56f); add(92.0, 77, 2.0, 0.44f); add(93.5, 68, 1.2, 0.40f); add(94.5, 65, 1.2, 0.38f); add(95.0, 63, 1.0, 0.34f);
    // Soft lower harmony under the return melody.
    add(64.0, 73, 1.4, 0.34f); add(66.0, 68, 1.3, 0.32f); add(68.0, 68, 0.9, 0.32f); add(70.0, 73, 1.3, 0.34f);
    add(72.0, 65, 0.9, 0.34f); add(73.0, 68, 0.9, 0.34f); add(74.0, 65, 0.9, 0.30f); add(75.0, 65, 0.9, 0.32f);
    add(76.0, 68, 1.3, 0.34f); add(78.0, 65, 1.0, 0.30f); add(79.25, 65, 0.7, 0.30f); add(80.0, 65, 0.9, 0.34f);
    add(82.0, 73, 1.3, 0.32f); add(83.5, 70, 0.45, 0.30f); add(84.0, 68, 1.3, 0.32f); add(86.0, 65, 1.3, 0.30f);
    add(87.5, 61, 0.45, 0.28f); add(88.0, 68, 1.3, 0.34f); add(90.0, 68, 1.3, 0.34f); add(92.0, 68, 1.6, 0.34f);

    // Start the 0.8 s master fade 0.6 s before bar 24 ends, while the final
    // chord and reverb tail are still audible, then append 200 ms of silence.
    const double fadeStart = leadSeconds + 96.0 * beatSeconds - 0.60;
    CueReport cue;
    cue.key = "intimate";
    cue.file = "cue_intimate.wav";
    cue.title = "Intimate";
    cue.description = "Twenty-four-bar felt-piano nocturne in D-flat major: sparse broken chords and melody open, develop through F minor and E-flat minor, and return to a close Room reverb.";
    cue.instruments = "felt piano, FDN Room reverb";
    cue.tempoBpm = bpm;
    cue.reverb = "room";
    cue.reverbWet = cfg.reverbWet;
    cue.render = renderCueWithEndFade(engine, path, fadeStart, 0.80, notes);
    return cue;
}

CueReport renderTensionCue(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.piano.modes = 32;
    cfg.piano.felt = 0.72f;
    cfg.piano.hammerNoise = true;
    cfg.piano.hammerNoiseLevel = 0.30f;
    cfg.piano.outputLevel = 0.52f;
    cfg.piano.decayScale = 0.95f;
    cfg.mallet = MalletParams{0.55f, 0.42f, 0.32f};
    cfg.membrane = MembraneParams{0.75f, 0.62f, 0.035f, 0.38f, 0.50f};
    cfg.pluck = PluckedStringParams{0.38f, 0.17f, 0.80f, 0.40f};
    cfg.reverb = makeRoomConfig();
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.15f;
    cfg.width = 1.0f;
    cfg.outputGain = 1.019f;
    PrototypeEngine engine(cfg);

    const double bpm = 104.0;
    const double beatSeconds = 60.0 / bpm;
    const double beatFrames = beatSeconds * kSr;
    const double leadSeconds = 0.05;
    int notes = 0;
    const auto add = [&](int lane, double beat, int midi, double durBeats, float vel) {
        const uint64_t start = static_cast<uint64_t>(std::llround(leadSeconds * kSr + beat * beatFrames));
        const uint64_t dur = std::max<uint64_t>(1, static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        engine.scheduleNote(start, lane, midi, vel, dur);
        ++notes;
    };

    // 104 BPM, thirty-two bars in D minor with an E-flat colour. Plucked
    // ostinato, clock-like mallets and a membrane heartbeat build through
    // three eight-bar sections, peak in section three, and thin out to an
    // open fifth.
    static const int kChordType[32] = {
        0, 0, 1, 1, 2, 2, 3, 3, 2, 2, 4, 4, 5, 5, 0, 0,
        2, 2, 1, 1, 4, 4, 5, 5, 0, 0, 1, 1, 2, 2, 0, 6};
    static const int kPluckChord[7][4] = {
        {50, 57, 62, 65}, {46, 53, 58, 62}, {50, 57, 63, 69}, {48, 55, 60, 63},
        {43, 50, 55, 58}, {45, 52, 58, 61}, {50, 57, 62, 69}};
    static const int kRoot[7] = {38, 34, 38, 36, 31, 33, 38};
    static const int kSteps[10] = {0, 2, 4, 6, 7, 8, 10, 12, 14, 15};
    static const int kIdx[10] = {0, 1, 2, 1, 3, 0, 1, 2, 3, 1};
    static const float kVel[10] = {0.62f, 0.46f, 0.55f, 0.44f, 0.34f, 0.58f, 0.44f, 0.52f, 0.46f, 0.34f};
    static const int kPeakSteps[12] = {0, 2, 3, 4, 6, 7, 8, 10, 11, 12, 14, 15};
    static const int kPeakIdx[12] = {0, 1, 1, 2, 1, 3, 0, 1, 1, 2, 3, 1};
    static const float kPeakVel[12] = {0.64f, 0.46f, 0.30f, 0.55f, 0.44f, 0.34f,
                                       0.60f, 0.44f, 0.30f, 0.54f, 0.48f, 0.34f};
    static const float kPluckDyn[32] = {
        0.82f, 0.85f, 0.88f, 0.90f, 0.94f, 0.96f, 0.92f, 0.94f,
        0.96f, 0.98f, 0.98f, 1.00f, 1.02f, 1.04f, 1.04f, 1.06f,
        1.08f, 1.10f, 1.08f, 1.08f, 1.10f, 1.08f, 1.06f, 1.04f,
        0.96f, 0.94f, 0.90f, 0.88f, 0.82f, 0.78f, 0.72f, 0.68f};
    for (int bar = 0; bar < 32; ++bar) {
        const double base = 4.0 * bar;
        const int type = kChordType[bar];
        const float dyn = kPluckDyn[bar];
        if (bar >= 16 && bar < 24) {
            for (int i = 0; i < 12; ++i) {
                const double dur = (kPeakSteps[i] == 0 || kPeakSteps[i] == 8) ? 0.13 : 0.09;
                add(kLanePluck, base + kPeakSteps[i] * 0.25, kPluckChord[type][kPeakIdx[i]], dur,
                    std::min(0.95f, kPeakVel[i] * dyn));
            }
        } else if (bar == 30) {
            static const int kS[6] = {0, 2, 4, 8, 10, 14};
            static const int kI[6] = {0, 1, 2, 1, 3, 1};
            static const float kV[6] = {0.56f, 0.42f, 0.46f, 0.44f, 0.38f, 0.34f};
            for (int i = 0; i < 6; ++i) {
                add(kLanePluck, base + kS[i] * 0.25, kPluckChord[type][kI[i]], 0.11, kV[i]);
            }
        } else if (bar == 31) {
            static const int kS[4] = {0, 2, 8, 10};
            static const int kI[4] = {0, 1, 2, 3};
            static const float kV[4] = {0.50f, 0.38f, 0.40f, 0.32f};
            for (int i = 0; i < 4; ++i) {
                add(kLanePluck, base + kS[i] * 0.25, kPluckChord[type][kI[i]], 0.11, kV[i]);
            }
        } else {
            for (int i = 0; i < 10; ++i) {
                const double dur = (kSteps[i] == 0 || kSteps[i] == 8) ? 0.13 : 0.09;
                add(kLanePluck, base + kSteps[i] * 0.25, kPluckChord[type][kIdx[i]], dur,
                    std::min(0.95f, kVel[i] * dyn));
            }
        }
    }

    // Low membrane heartbeat with tom pickups in the middle and peak bars.
    static const float kHeartDyn[32] = {
        0.90f, 0.92f, 0.94f, 0.96f, 0.96f, 0.98f, 0.96f, 0.98f,
        0.98f, 1.00f, 1.00f, 1.02f, 1.02f, 1.04f, 1.04f, 1.06f,
        1.08f, 1.08f, 1.10f, 1.10f, 1.10f, 1.08f, 1.08f, 1.06f,
        1.00f, 0.98f, 0.94f, 0.92f, 0.86f, 0.82f, 0.72f, 0.68f};
    for (int bar = 0; bar < 32; ++bar) {
        const double base = 4.0 * bar;
        const int root = kRoot[kChordType[bar]];
        const float dyn = kHeartDyn[bar];
        const auto hit = [&](double beat, int midi, double dur, float vel) {
            add(kLaneMembrane, base + beat, midi, dur, std::min(0.95f, vel * dyn));
        };
        if (bar < 8) {
            hit(0.0, root, 0.48, 0.66f); hit(0.5, root, 0.40, 0.36f);
            hit(2.0, root, 0.48, 0.54f); hit(2.5, root, 0.40, 0.32f);
        } else if (bar < 16) {
            hit(0.0, root, 0.50, 0.74f); hit(0.5, root, 0.40, 0.38f);
            hit(2.0, root, 0.50, 0.62f); hit(2.5, root, 0.40, 0.36f); hit(3.5, 45, 0.32, 0.30f);
        } else if (bar < 24) {
            hit(0.0, root, 0.52, 0.88f); hit(0.5, root, 0.40, 0.40f); hit(1.0, 45, 0.34, 0.34f);
            hit(2.0, root, 0.50, 0.78f); hit(2.5, root, 0.40, 0.40f); hit(3.0, root, 0.42, 0.46f);
            hit(3.5, 45, 0.34, 0.38f); hit(3.75, 45, 0.28, 0.28f);
        } else if (bar < 28) {
            hit(0.0, root, 0.50, 0.68f); hit(0.5, root, 0.40, 0.36f);
            hit(2.0, root, 0.48, 0.54f); hit(2.5, root, 0.40, 0.34f); hit(3.5, 45, 0.32, 0.28f);
        } else if (bar < 30) {
            hit(0.0, root, 0.50, 0.60f); hit(0.5, root, 0.40, 0.34f);
            hit(2.0, root, 0.48, 0.48f); hit(2.5, root, 0.40, 0.30f);
        } else if (bar == 30) {
            hit(0.0, root, 0.50, 0.78f); hit(2.0, root, 0.48, 0.58f); hit(3.0, 45, 0.34, 0.40f);
        } else {
            hit(0.0, root, 0.50, 0.70f); hit(2.0, root, 0.46, 0.46f);
        }
    }

    // Clock-like mallet ticks on the offbeat eighths.
    static const int kTickNote[7][4] = {
        {81, 74, 81, 77}, {82, 77, 82, 74}, {81, 75, 81, 77}, {84, 79, 84, 75},
        {82, 79, 82, 74}, {81, 76, 81, 73}, {81, 74, 81, 77}};
    static const double kTickBeat[4] = {0.5, 1.5, 2.5, 3.5};
    static const float kTickVel[4] = {0.34f, 0.24f, 0.31f, 0.24f};
    static const float kTickDyn[32] = {
        0.78f, 0.80f, 0.82f, 0.84f, 0.86f, 0.88f, 0.86f, 0.88f,
        0.90f, 0.92f, 0.92f, 0.94f, 0.96f, 0.98f, 0.98f, 1.00f,
        1.04f, 1.06f, 1.08f, 1.08f, 1.10f, 1.08f, 1.06f, 1.04f,
        0.94f, 0.90f, 0.86f, 0.82f, 0.74f, 0.70f, 0.62f, 0.50f};
    for (int bar = 0; bar < 32; ++bar) {
        const int type = kChordType[bar];
        const int count = bar >= 30 ? 2 : 4;
        const float dyn = kTickDyn[bar];
        for (int i = 0; i < count; ++i) {
            add(kLaneMallet, 4.0 * bar + kTickBeat[i], kTickNote[type][i], 0.14,
                std::min(0.95f, kTickVel[i] * dyn));
        }
    }

    // Felt piano: sparse low pedal notes, then chords and a motif, peaking
    // in bars 17-24 and thinning to an open fifth.
    add(kLanePiano, 0.0, 38, 3.8, 0.40f); add(kLanePiano, 0.0, 45, 3.6, 0.27f);
    add(kLanePiano, 4.0, 38, 3.8, 0.36f); add(kLanePiano, 4.5, 50, 2.6, 0.25f);
    add(kLanePiano, 8.0, 46, 3.8, 0.42f); add(kLanePiano, 8.0, 53, 3.6, 0.27f);
    add(kLanePiano, 12.0, 46, 3.8, 0.38f); add(kLanePiano, 12.5, 53, 2.8, 0.25f);
    add(kLanePiano, 16.0, 38, 3.8, 0.52f); add(kLanePiano, 16.0, 45, 3.6, 0.32f);
    add(kLanePiano, 16.5, 50, 2.8, 0.34f); add(kLanePiano, 18.0, 63, 1.2, 0.46f);
    add(kLanePiano, 19.0, 62, 1.0, 0.40f);
    add(kLanePiano, 20.0, 38, 3.8, 0.50f); add(kLanePiano, 20.2, 50, 2.8, 0.32f);
    add(kLanePiano, 20.5, 53, 1.0, 0.34f); add(kLanePiano, 21.5, 57, 1.0, 0.36f);
    add(kLanePiano, 22.0, 63, 1.2, 0.44f); add(kLanePiano, 23.0, 62, 1.0, 0.40f);
    add(kLanePiano, 24.0, 36, 3.8, 0.46f); add(kLanePiano, 24.5, 43, 2.2, 0.30f);
    add(kLanePiano, 25.0, 48, 2.0, 0.32f); add(kLanePiano, 25.5, 51, 1.8, 0.34f);
    add(kLanePiano, 26.0, 67, 1.2, 0.42f); add(kLanePiano, 26.5, 55, 1.5, 0.34f);
    add(kLanePiano, 27.5, 63, 0.8, 0.38f);
    add(kLanePiano, 28.0, 36, 3.8, 0.42f); add(kLanePiano, 28.5, 43, 2.2, 0.28f);
    add(kLanePiano, 29.0, 48, 1.8, 0.30f); add(kLanePiano, 29.5, 55, 1.6, 0.32f);
    add(kLanePiano, 30.0, 72, 1.2, 0.42f); add(kLanePiano, 30.0, 60, 1.2, 0.36f);
    add(kLanePiano, 31.0, 63, 1.0, 0.36f);

    static const int kPianoBass[7] = {38, 46, 38, 36, 31, 33, 38};
    static const int kPianoVoicing[7][6] = {
        {45, 50, 53, 57, 62, 65}, {53, 58, 62, 65, 70, 74}, {45, 50, 53, 57, 63, 69},
        {43, 48, 55, 60, 63, 67}, {43, 50, 55, 58, 62, 67}, {45, 52, 57, 58, 61, 67},
        {45, 50, 57, 62, 69, 74}};
    static const float kBuildDyn[8] = {0.94f, 0.96f, 0.98f, 1.00f, 1.02f, 1.04f, 1.06f, 1.08f};
    static const float kPeakDyn[8] = {1.04f, 1.06f, 1.08f, 1.08f, 1.08f, 1.06f, 1.06f, 1.04f};
    static const float kRecedeDyn[8] = {0.98f, 0.96f, 0.92f, 0.90f, 0.86f, 0.82f, 0.74f, 0.68f};
    for (int bar = 8; bar < 16; ++bar) {
        const double base = 4.0 * bar;
        const int type = kChordType[bar];
        const float dyn = kBuildDyn[bar - 8];
        add(kLanePiano, base, kPianoBass[type], 3.8, std::min(0.85f, 0.50f * dyn));
        add(kLanePiano, base + 0.5, kPianoBass[type] + 12, 2.8, 0.28f * dyn);
        add(kLanePiano, base + 2.0, kPianoVoicing[type][2], 1.6, 0.33f * dyn);
        add(kLanePiano, base + 2.0, kPianoVoicing[type][4], 1.6, 0.36f * dyn);
        if (bar >= 12) {
            add(kLanePiano, base, kPianoVoicing[type][1], 1.8, 0.32f * dyn);
            add(kLanePiano, base + 1.0, kPianoVoicing[type][3], 1.2, 0.34f * dyn);
        }
    }
    for (int bar = 16; bar < 24; ++bar) {
        const double base = 4.0 * bar;
        const int type = kChordType[bar];
        const float dyn = kPeakDyn[bar - 16];
        add(kLanePiano, base, kPianoBass[type], 1.8, std::min(0.85f, 0.54f * dyn));
        add(kLanePiano, base, kPianoVoicing[type][1], 1.6, 0.38f * dyn);
        add(kLanePiano, base, kPianoVoicing[type][2], 1.6, 0.40f * dyn);
        add(kLanePiano, base, kPianoVoicing[type][4], 1.6, 0.42f * dyn);
        add(kLanePiano, base + 2.0, kPianoBass[type], 1.7, 0.46f * dyn);
        add(kLanePiano, base + 2.0, kPianoVoicing[type][0], 1.4, 0.34f * dyn);
        add(kLanePiano, base + 2.0, kPianoVoicing[type][3], 1.4, 0.38f * dyn);
        add(kLanePiano, base + 2.0, kPianoVoicing[type][5], 1.4, 0.42f * dyn);
    }
    for (int bar = 24; bar < 30; ++bar) {
        const double base = 4.0 * bar;
        const int type = kChordType[bar];
        const float dyn = kRecedeDyn[bar - 24];
        if (bar < 28) {
            add(kLanePiano, base, kPianoBass[type], 3.6, 0.48f * dyn);
            add(kLanePiano, base, kPianoVoicing[type][1], 1.4, 0.36f * dyn);
            add(kLanePiano, base, kPianoVoicing[type][3], 1.4, 0.38f * dyn);
            add(kLanePiano, base, kPianoVoicing[type][5], 1.4, 0.40f * dyn);
            add(kLanePiano, base + 2.0, kPianoBass[type], 1.6, 0.40f * dyn);
            add(kLanePiano, base + 2.0, kPianoVoicing[type][2], 1.4, 0.34f * dyn);
            add(kLanePiano, base + 2.0, kPianoVoicing[type][4], 1.4, 0.36f * dyn);
        } else {
            add(kLanePiano, base, kPianoBass[type], 3.7, 0.44f * dyn);
            add(kLanePiano, base, kPianoVoicing[type][2], 1.6, 0.34f * dyn);
            add(kLanePiano, base, kPianoVoicing[type][4], 1.6, 0.36f * dyn);
            add(kLanePiano, base + 2.0, kPianoVoicing[type][3], 1.2, 0.32f * dyn);
        }
    }
    // Felt-piano melodies for the build, peak and receding sections.
    add(kLanePiano, 32.0, 69, 1.5, 0.46f); add(kLanePiano, 33.5, 72, 0.5, 0.42f); add(kLanePiano, 34.0, 74, 1.0, 0.46f); add(kLanePiano, 35.0, 75, 1.0, 0.48f);
    add(kLanePiano, 36.0, 74, 1.0, 0.46f); add(kLanePiano, 37.0, 72, 1.0, 0.44f); add(kLanePiano, 38.0, 69, 1.5, 0.44f); add(kLanePiano, 39.5, 65, 0.5, 0.40f);
    add(kLanePiano, 40.0, 70, 1.5, 0.48f); add(kLanePiano, 41.5, 74, 0.5, 0.44f); add(kLanePiano, 42.0, 79, 1.0, 0.52f); add(kLanePiano, 43.0, 77, 1.0, 0.46f);
    add(kLanePiano, 44.0, 74, 1.0, 0.46f); add(kLanePiano, 45.0, 72, 0.5, 0.42f); add(kLanePiano, 45.5, 70, 1.0, 0.44f); add(kLanePiano, 46.5, 69, 1.0, 0.42f); add(kLanePiano, 47.5, 67, 0.5, 0.40f);
    add(kLanePiano, 48.0, 73, 1.5, 0.50f); add(kLanePiano, 49.5, 76, 0.5, 0.46f); add(kLanePiano, 50.0, 79, 1.0, 0.52f); add(kLanePiano, 51.0, 76, 1.0, 0.46f);
    add(kLanePiano, 52.0, 73, 1.0, 0.50f); add(kLanePiano, 53.0, 70, 1.0, 0.46f); add(kLanePiano, 54.0, 67, 1.0, 0.44f); add(kLanePiano, 55.0, 64, 1.0, 0.42f);
    add(kLanePiano, 56.0, 74, 1.5, 0.50f); add(kLanePiano, 57.5, 72, 0.5, 0.44f); add(kLanePiano, 58.0, 69, 1.5, 0.46f); add(kLanePiano, 59.5, 65, 0.5, 0.42f);
    add(kLanePiano, 60.0, 69, 1.0, 0.46f); add(kLanePiano, 61.0, 72, 1.0, 0.48f); add(kLanePiano, 62.0, 74, 1.0, 0.52f); add(kLanePiano, 63.0, 75, 1.0, 0.52f);
    add(kLanePiano, 64.0, 77, 1.5, 0.58f); add(kLanePiano, 65.5, 75, 0.5, 0.52f); add(kLanePiano, 66.0, 74, 1.0, 0.54f); add(kLanePiano, 67.0, 72, 0.5, 0.48f); add(kLanePiano, 67.5, 74, 0.5, 0.50f);
    add(kLanePiano, 68.0, 75, 1.0, 0.56f); add(kLanePiano, 69.0, 74, 0.5, 0.50f); add(kLanePiano, 69.5, 72, 0.5, 0.48f); add(kLanePiano, 70.0, 69, 1.5, 0.52f); add(kLanePiano, 71.5, 72, 0.5, 0.50f);
    add(kLanePiano, 72.0, 74, 1.5, 0.56f); add(kLanePiano, 73.5, 77, 0.5, 0.52f); add(kLanePiano, 74.0, 79, 1.0, 0.58f); add(kLanePiano, 75.0, 77, 0.5, 0.50f); add(kLanePiano, 75.5, 74, 0.5, 0.50f);
    add(kLanePiano, 76.0, 77, 1.5, 0.58f); add(kLanePiano, 77.5, 74, 0.5, 0.50f); add(kLanePiano, 78.0, 70, 1.0, 0.50f); add(kLanePiano, 79.0, 72, 0.5, 0.48f); add(kLanePiano, 79.5, 74, 0.5, 0.52f);
    add(kLanePiano, 80.0, 79, 1.5, 0.60f); add(kLanePiano, 81.5, 77, 0.5, 0.52f); add(kLanePiano, 82.0, 74, 1.0, 0.54f); add(kLanePiano, 83.0, 70, 0.5, 0.48f); add(kLanePiano, 83.5, 74, 0.5, 0.52f);
    add(kLanePiano, 84.0, 77, 1.0, 0.56f); add(kLanePiano, 85.0, 79, 1.0, 0.58f); add(kLanePiano, 86.0, 82, 1.5, 0.62f); add(kLanePiano, 87.5, 79, 0.5, 0.52f);
    add(kLanePiano, 88.0, 76, 1.5, 0.58f); add(kLanePiano, 89.5, 79, 0.5, 0.52f); add(kLanePiano, 90.0, 82, 1.0, 0.60f); add(kLanePiano, 91.0, 81, 1.0, 0.56f);
    add(kLanePiano, 92.0, 79, 1.0, 0.56f); add(kLanePiano, 93.0, 76, 1.0, 0.52f); add(kLanePiano, 94.0, 73, 1.0, 0.52f); add(kLanePiano, 95.0, 76, 1.0, 0.54f);
    add(kLanePiano, 96.0, 74, 1.5, 0.52f); add(kLanePiano, 97.5, 72, 0.5, 0.46f); add(kLanePiano, 98.0, 69, 1.5, 0.48f); add(kLanePiano, 99.5, 65, 0.5, 0.42f);
    add(kLanePiano, 100.0, 72, 1.0, 0.48f); add(kLanePiano, 101.0, 74, 1.0, 0.50f); add(kLanePiano, 102.0, 69, 1.5, 0.46f); add(kLanePiano, 103.5, 65, 0.5, 0.40f);
    add(kLanePiano, 104.0, 70, 1.5, 0.48f); add(kLanePiano, 105.5, 74, 0.5, 0.44f); add(kLanePiano, 106.0, 77, 1.0, 0.50f); add(kLanePiano, 107.0, 74, 1.0, 0.44f);
    add(kLanePiano, 108.0, 77, 1.0, 0.48f); add(kLanePiano, 109.0, 74, 1.0, 0.44f); add(kLanePiano, 110.0, 70, 1.5, 0.44f); add(kLanePiano, 111.5, 69, 0.5, 0.40f);
    add(kLanePiano, 112.0, 69, 1.5, 0.46f); add(kLanePiano, 113.5, 75, 0.5, 0.42f); add(kLanePiano, 114.0, 74, 1.5, 0.46f); add(kLanePiano, 115.5, 72, 0.5, 0.40f);
    add(kLanePiano, 116.0, 69, 1.0, 0.44f); add(kLanePiano, 117.0, 65, 1.0, 0.40f); add(kLanePiano, 118.0, 63, 1.5, 0.42f); add(kLanePiano, 119.5, 62, 0.5, 0.38f);
    // Bars 31-32: quiet D minor arrival and open fifth.
    add(kLanePiano, 120.0, 38, 3.8, 0.44f); add(kLanePiano, 120.5, 50, 2.4, 0.28f); add(kLanePiano, 121.0, 57, 1.8, 0.30f); add(kLanePiano, 122.5, 65, 1.2, 0.32f);
    add(kLanePiano, 124.0, 38, 3.6, 0.46f); add(kLanePiano, 124.2, 45, 3.2, 0.28f); add(kLanePiano, 124.5, 50, 2.4, 0.30f); add(kLanePiano, 125.0, 57, 2.0, 0.30f); add(kLanePiano, 126.0, 69, 1.2, 0.34f);

    // Start the 0.8 s master fade 0.6 s before bar 32 ends, while the open
    // fifth and reverb tail are still audible, then append 200 ms of silence.
    const double fadeStart = leadSeconds + 128.0 * beatSeconds - 0.60;
    CueReport cue;
    cue.key = "tension";
    cue.file = "cue_tension.wav";
    cue.title = "Tension";
    cue.description = "Thirty-two-bar tension cue in D minor with an E-flat colour: low membrane heartbeat and ticking mallets under a muted plucked ostinato, joined by felt-piano chords that build, peak and recede to an open fifth.";
    cue.instruments = "plucked waveguide, membrane, mallet, felt piano, FDN Room reverb";
    cue.tempoBpm = bpm;
    cue.reverb = "room";
    cue.reverbWet = cfg.reverbWet;
    cue.render = renderCueWithEndFade(engine, path, fadeStart, 0.80, notes);
    return cue;
}

CueReport renderActionCue(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.piano = FeltPianoParams{32, 0.48f, true, 0.38f, 0.52f, 1.0f};
    cfg.mallet = MalletParams{0.68f, 0.55f, 0.34f};
    cfg.membrane = MembraneParams{0.60f, 0.52f, 0.035f, 0.45f, 0.50f};
    cfg.pluck = PluckedStringParams{0.42f, 0.16f, 0.85f, 0.40f};
    cfg.reverb = makePlateConfig();
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.16f;
    cfg.width = 1.04f;
    cfg.outputGain = 0.708f;
    PrototypeEngine engine(cfg);

    const double bpm = 120.0;
    const double beatSeconds = 60.0 / bpm;
    const double beatFrames = beatSeconds * kSr;
    const double leadSeconds = 0.05;
    int notes = 0;
    const auto add = [&](int lane, double beat, int midi, double durBeats, float vel) {
        const uint64_t start = static_cast<uint64_t>(std::llround(leadSeconds * kSr + beat * beatFrames));
        const uint64_t dur = std::max<uint64_t>(1, static_cast<uint64_t>(std::llround(durBeats * beatFrames)));
        engine.scheduleNote(start, lane, midi, vel, dur);
        ++notes;
    };

    // 120 BPM, thirty-six bars: D minor (build and theme), B-flat, F, C,
    // D minor, then extended development through B-flat, G minor, A7 and
    // D minor, and a B-flat - C - D minor coda. All four built lanes play:
    // plucked pulse, membrane groove, mallet accents, felt-piano chords and melody.
    static const int kChordType[36] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 0, 0, 1, 1, 3, 3, 0, 0,
        2, 2, 3, 3, 0, 0, 1, 1, 4, 4, 5, 5, 0, 0, 1, 1, 3, 0};
    static const int kPluckChord[6][4] = {
        {50, 57, 62, 65}, {46, 53, 58, 62}, {53, 60, 65, 69},
        {48, 55, 60, 64}, {43, 50, 55, 58}, {45, 52, 57, 61}};
    static const int kPluckIdx[16] = {0, 1, 2, 1, 0, 1, 2, 3, 0, 1, 2, 1, 0, 2, 3, 2};
    static const float kPluckVel[16] = {0.66f, 0.40f, 0.46f, 0.40f, 0.58f, 0.40f, 0.46f, 0.50f,
                                        0.62f, 0.40f, 0.46f, 0.40f, 0.58f, 0.44f, 0.52f, 0.42f};
    static const int kPulseSteps[8] = {0, 2, 4, 6, 8, 10, 12, 14};
    static const int kPulseIdx[8] = {0, 1, 2, 1, 0, 1, 2, 3};
    static const float kPulseVel[8] = {0.52f, 0.36f, 0.42f, 0.36f, 0.50f, 0.36f, 0.42f, 0.38f};
    static const float kDyn[36] = {
        0.82f, 0.88f, 0.92f, 0.94f, 0.96f, 0.98f, 0.98f, 1.00f,
        1.00f, 1.00f, 1.02f, 1.02f, 1.04f, 1.04f, 1.06f, 1.06f,
        1.06f, 1.06f, 1.08f, 1.08f, 1.08f, 1.08f, 1.06f, 1.06f,
        1.04f, 1.04f, 1.04f, 1.04f, 1.06f, 1.06f, 1.10f, 1.10f,
        1.06f, 1.06f, 1.08f, 1.00f};
    for (int bar = 0; bar < 36; ++bar) {
        const double base = 4.0 * bar;
        const int type = kChordType[bar];
        const float dyn = kDyn[bar];
        if (bar == 35) {
            static const int kS[4] = {0, 2, 8, 10};
            static const int kI[4] = {0, 1, 2, 3};
            static const float kV[4] = {0.66f, 0.44f, 0.42f, 0.40f};
            for (int i = 0; i < 4; ++i) {
                add(kLanePluck, base + kS[i] * 0.25, kPluckChord[type][kI[i]], 0.12, kV[i] * dyn);
            }
        } else if (bar < 2 || bar == 11) {
            for (int i = 0; i < 8; ++i) {
                const double dur = (kPulseSteps[i] % 4 == 0) ? 0.14 : 0.10;
                add(kLanePluck, base + kPulseSteps[i] * 0.25, kPluckChord[type][kPulseIdx[i]], dur,
                    std::min(0.95f, kPulseVel[i] * dyn));
            }
        } else {
            for (int step = 0; step < 16; ++step) {
                const double dur = (step % 4 == 0) ? 0.12 : 0.09;
                add(kLanePluck, base + step * 0.25, kPluckChord[type][kPluckIdx[step]], dur,
                    std::min(0.95f, kPluckVel[step] * dyn));
            }
        }
    }

    static const int kRoot[6] = {38, 34, 41, 36, 31, 33};
    auto addDrumBar = [&](int bar, const int* steps, const int* kinds, const float* vels, int count) {
        const double base = static_cast<double>(bar * 4);
        const int root = kRoot[kChordType[bar]];
        const float dyn = kDyn[bar];
        for (int i = 0; i < count; ++i) {
            const bool kick = kinds[i] == 0;
            const int midi = kick ? root : 45;
            add(kLaneMembrane, base + static_cast<double>(steps[i]) * 0.25, midi, kick ? 0.42 : 0.34,
                std::min(0.95f, vels[i] * dyn));
        }
    };
    static const int kBuildSteps[5] = {0, 6, 8, 11, 14};
    static const int kBuildKinds[5] = {0, 0, 0, 1, 0};
    static const float kBuildVel[5] = {0.72f, 0.50f, 0.66f, 0.34f, 0.42f};
    static const int kFullSteps[7] = {0, 3, 6, 8, 11, 14, 15};
    static const int kFullKinds[7] = {0, 1, 0, 0, 1, 0, 1};
    static const float kFullVel[7] = {0.88f, 0.40f, 0.64f, 0.82f, 0.40f, 0.62f, 0.34f};
    static const int kPeakSteps[8] = {0, 3, 6, 8, 10, 12, 14, 15};
    static const int kPeakKinds[8] = {0, 1, 0, 0, 1, 0, 0, 1};
    static const float kPeakVel[8] = {0.94f, 0.42f, 0.68f, 0.86f, 0.42f, 0.60f, 0.66f, 0.36f};
    static const int kEndSteps[3] = {0, 6, 8};
    static const int kEndKinds[3] = {0, 1, 0};
    static const float kEndVel[3] = {0.92f, 0.36f, 0.68f};
    addDrumBar(0, kBuildSteps, kBuildKinds, kBuildVel, 5);
    addDrumBar(1, kBuildSteps, kBuildKinds, kBuildVel, 5);
    for (int bar = 2; bar <= 15; ++bar) {
        addDrumBar(bar, kFullSteps, kFullKinds, kFullVel, 7);
    }
    for (int bar = 16; bar <= 34; ++bar) {
        addDrumBar(bar, kPeakSteps, kPeakKinds, kPeakVel, 8);
    }
    addDrumBar(35, kEndSteps, kEndKinds, kEndVel, 3);

    // Mallet accents on offbeat eighths, following each bar's harmony.
    static const int kMalletNote[6][4] = {
        {81, 74, 81, 77}, {82, 77, 82, 74}, {84, 77, 84, 72},
        {84, 79, 84, 76}, {82, 79, 82, 74}, {81, 76, 81, 73}};
    static const double kMalletBeat[4] = {0.5, 1.5, 2.5, 3.5};
    static const float kMalletVel[4] = {0.40f, 0.31f, 0.37f, 0.31f};
    for (int bar = 0; bar < 36; ++bar) {
        const int type = kChordType[bar];
        const int count = bar == 35 ? 2 : 4;
        const float dyn = kDyn[bar];
        for (int i = 0; i < count; ++i) {
            add(kLaneMallet, 4.0 * bar + kMalletBeat[i], kMalletNote[type][i], 0.14,
                std::min(0.95f, kMalletVel[i] * dyn));
        }
    }

    // Felt piano: sparse low D minor opening, then rhythmic chords with a
    // rising melody through D minor, B-flat, F and C into the final D minor hit.
    // Bars 1-2 (build).
    add(kLanePiano, 0.0, 38, 3.6, 0.66f); add(kLanePiano, 0.0, 50, 3.4, 0.40f);
    add(kLanePiano, 0.5, 57, 2.8, 0.34f); add(kLanePiano, 2.5, 62, 1.4, 0.38f);
    add(kLanePiano, 4.0, 38, 3.4, 0.58f); add(kLanePiano, 5.0, 53, 0.8, 0.38f);
    add(kLanePiano, 5.5, 57, 0.7, 0.40f); add(kLanePiano, 6.0, 62, 0.8, 0.44f);
    add(kLanePiano, 4.5, 69, 0.7, 0.46f); add(kLanePiano, 5.5, 65, 0.6, 0.42f);
    add(kLanePiano, 6.5, 67, 0.6, 0.44f); add(kLanePiano, 7.5, 69, 0.4, 0.48f);
    // Bar 3 (Dm theme).
    add(kLanePiano, 8.0, 38, 1.6, 0.68f); add(kLanePiano, 9.75, 38, 1.4, 0.58f);
    add(kLanePiano, 8.0, 53, 0.5, 0.42f); add(kLanePiano, 8.0, 57, 0.5, 0.38f); add(kLanePiano, 8.0, 62, 0.5, 0.42f);
    add(kLanePiano, 9.5, 53, 0.4, 0.36f); add(kLanePiano, 9.5, 57, 0.4, 0.34f);
    add(kLanePiano, 10.0, 53, 0.5, 0.40f); add(kLanePiano, 10.0, 62, 0.5, 0.42f); add(kLanePiano, 10.0, 65, 0.5, 0.38f);
    add(kLanePiano, 11.5, 57, 0.4, 0.36f); add(kLanePiano, 11.5, 62, 0.4, 0.40f);
    add(kLanePiano, 8.75, 74, 0.7, 0.62f); add(kLanePiano, 9.5, 72, 0.45, 0.52f); add(kLanePiano, 9.95, 69, 0.7, 0.56f);
    add(kLanePiano, 10.75, 65, 0.45, 0.46f); add(kLanePiano, 11.25, 67, 0.45, 0.48f); add(kLanePiano, 11.75, 69, 0.5, 0.52f);
    // Bar 4 (Dm reply).
    add(kLanePiano, 12.0, 38, 1.5, 0.66f); add(kLanePiano, 13.75, 38, 1.4, 0.56f);
    add(kLanePiano, 12.0, 53, 0.5, 0.40f); add(kLanePiano, 12.0, 57, 0.5, 0.38f); add(kLanePiano, 12.0, 62, 0.5, 0.42f);
    add(kLanePiano, 13.5, 53, 0.4, 0.36f); add(kLanePiano, 13.5, 57, 0.4, 0.34f);
    add(kLanePiano, 14.5, 53, 0.5, 0.40f); add(kLanePiano, 14.5, 62, 0.5, 0.42f); add(kLanePiano, 14.5, 65, 0.5, 0.38f);
    add(kLanePiano, 15.5, 57, 0.4, 0.36f); add(kLanePiano, 15.5, 62, 0.4, 0.40f);
    add(kLanePiano, 12.75, 74, 0.7, 0.60f); add(kLanePiano, 13.5, 77, 0.45, 0.58f); add(kLanePiano, 14.0, 76, 0.45, 0.54f);
    add(kLanePiano, 14.5, 72, 0.5, 0.50f); add(kLanePiano, 15.0, 69, 0.5, 0.52f); add(kLanePiano, 15.5, 72, 0.5, 0.50f);
    // Bar 5 (Bb).
    add(kLanePiano, 16.0, 46, 1.6, 0.66f); add(kLanePiano, 17.75, 46, 1.4, 0.56f);
    add(kLanePiano, 16.0, 53, 0.5, 0.40f); add(kLanePiano, 16.0, 58, 0.5, 0.38f); add(kLanePiano, 16.0, 62, 0.5, 0.42f);
    add(kLanePiano, 17.5, 53, 0.4, 0.36f); add(kLanePiano, 17.5, 58, 0.4, 0.34f);
    add(kLanePiano, 18.5, 53, 0.5, 0.40f); add(kLanePiano, 18.5, 62, 0.5, 0.42f); add(kLanePiano, 18.5, 65, 0.5, 0.38f);
    add(kLanePiano, 19.5, 58, 0.4, 0.36f); add(kLanePiano, 19.5, 62, 0.4, 0.40f);
    add(kLanePiano, 16.75, 74, 0.7, 0.60f); add(kLanePiano, 17.5, 72, 0.45, 0.50f); add(kLanePiano, 17.95, 70, 0.7, 0.54f);
    add(kLanePiano, 18.75, 65, 0.45, 0.46f); add(kLanePiano, 19.25, 67, 0.45, 0.46f); add(kLanePiano, 19.75, 69, 0.5, 0.50f);
    // Bar 6 (Bb).
    add(kLanePiano, 20.0, 46, 1.5, 0.64f); add(kLanePiano, 21.75, 46, 1.4, 0.54f);
    add(kLanePiano, 20.0, 53, 0.5, 0.40f); add(kLanePiano, 20.0, 58, 0.5, 0.38f); add(kLanePiano, 20.0, 62, 0.5, 0.42f);
    add(kLanePiano, 21.5, 53, 0.4, 0.36f); add(kLanePiano, 21.5, 58, 0.4, 0.34f);
    add(kLanePiano, 22.5, 53, 0.5, 0.40f); add(kLanePiano, 22.5, 62, 0.5, 0.42f); add(kLanePiano, 22.5, 65, 0.5, 0.38f);
    add(kLanePiano, 23.5, 58, 0.4, 0.36f); add(kLanePiano, 23.5, 62, 0.4, 0.40f);
    add(kLanePiano, 20.75, 74, 0.7, 0.60f); add(kLanePiano, 21.5, 77, 0.45, 0.58f); add(kLanePiano, 22.0, 74, 0.5, 0.52f);
    add(kLanePiano, 22.5, 70, 0.5, 0.50f); add(kLanePiano, 23.0, 72, 0.45, 0.50f); add(kLanePiano, 23.5, 74, 0.45, 0.54f);
    // Bar 7 (F).
    add(kLanePiano, 24.0, 41, 1.6, 0.66f); add(kLanePiano, 25.75, 41, 1.4, 0.56f);
    add(kLanePiano, 24.0, 53, 0.5, 0.40f); add(kLanePiano, 24.0, 57, 0.5, 0.38f); add(kLanePiano, 24.0, 60, 0.5, 0.42f);
    add(kLanePiano, 25.5, 53, 0.4, 0.36f); add(kLanePiano, 25.5, 57, 0.4, 0.34f);
    add(kLanePiano, 26.5, 53, 0.5, 0.40f); add(kLanePiano, 26.5, 60, 0.5, 0.42f); add(kLanePiano, 26.5, 65, 0.5, 0.38f);
    add(kLanePiano, 27.5, 57, 0.4, 0.36f); add(kLanePiano, 27.5, 60, 0.4, 0.40f);
    add(kLanePiano, 24.75, 72, 0.7, 0.60f); add(kLanePiano, 25.5, 69, 0.45, 0.50f); add(kLanePiano, 26.0, 72, 0.5, 0.54f);
    add(kLanePiano, 26.5, 77, 0.6, 0.58f); add(kLanePiano, 27.25, 76, 0.45, 0.50f); add(kLanePiano, 27.75, 74, 0.5, 0.52f);
    // Bar 8 (F).
    add(kLanePiano, 28.0, 41, 1.5, 0.64f); add(kLanePiano, 29.75, 41, 1.4, 0.54f);
    add(kLanePiano, 28.0, 53, 0.5, 0.40f); add(kLanePiano, 28.0, 57, 0.5, 0.38f); add(kLanePiano, 28.0, 60, 0.5, 0.42f);
    add(kLanePiano, 29.5, 53, 0.4, 0.36f); add(kLanePiano, 29.5, 57, 0.4, 0.34f);
    add(kLanePiano, 30.5, 53, 0.5, 0.40f); add(kLanePiano, 30.5, 60, 0.5, 0.42f); add(kLanePiano, 30.5, 65, 0.5, 0.38f);
    add(kLanePiano, 31.5, 57, 0.4, 0.36f); add(kLanePiano, 31.5, 60, 0.4, 0.40f);
    add(kLanePiano, 28.75, 72, 0.7, 0.60f); add(kLanePiano, 29.5, 69, 0.45, 0.50f); add(kLanePiano, 30.0, 65, 0.5, 0.50f);
    add(kLanePiano, 30.5, 67, 0.45, 0.48f); add(kLanePiano, 31.0, 69, 0.5, 0.52f); add(kLanePiano, 31.5, 72, 0.45, 0.54f);
    // Bar 9 (C).
    add(kLanePiano, 32.0, 36, 1.6, 0.68f); add(kLanePiano, 33.75, 36, 1.4, 0.58f);
    add(kLanePiano, 32.0, 55, 0.5, 0.40f); add(kLanePiano, 32.0, 60, 0.5, 0.38f); add(kLanePiano, 32.0, 64, 0.5, 0.42f);
    add(kLanePiano, 33.5, 55, 0.4, 0.36f); add(kLanePiano, 33.5, 60, 0.4, 0.34f);
    add(kLanePiano, 34.5, 55, 0.5, 0.40f); add(kLanePiano, 34.5, 60, 0.5, 0.42f); add(kLanePiano, 34.5, 64, 0.5, 0.38f);
    add(kLanePiano, 35.5, 55, 0.4, 0.36f); add(kLanePiano, 35.5, 60, 0.4, 0.40f);
    add(kLanePiano, 32.75, 76, 0.7, 0.64f); add(kLanePiano, 33.5, 74, 0.45, 0.54f); add(kLanePiano, 34.0, 72, 0.5, 0.56f);
    add(kLanePiano, 34.5, 67, 0.5, 0.50f); add(kLanePiano, 35.0, 69, 0.5, 0.52f); add(kLanePiano, 35.5, 72, 0.5, 0.56f);
    // Bar 10 (C).
    add(kLanePiano, 36.0, 36, 1.5, 0.68f); add(kLanePiano, 37.75, 36, 1.4, 0.58f);
    add(kLanePiano, 36.0, 55, 0.5, 0.40f); add(kLanePiano, 36.0, 60, 0.5, 0.38f); add(kLanePiano, 36.0, 64, 0.5, 0.42f);
    add(kLanePiano, 37.5, 55, 0.4, 0.36f); add(kLanePiano, 37.5, 60, 0.4, 0.34f);
    add(kLanePiano, 38.5, 55, 0.5, 0.40f); add(kLanePiano, 38.5, 60, 0.5, 0.42f); add(kLanePiano, 38.5, 64, 0.5, 0.38f);
    add(kLanePiano, 39.5, 55, 0.4, 0.36f); add(kLanePiano, 39.5, 60, 0.4, 0.40f);
    add(kLanePiano, 36.75, 79, 0.7, 0.66f); add(kLanePiano, 37.5, 76, 0.45, 0.56f); add(kLanePiano, 38.0, 74, 0.5, 0.56f);
    add(kLanePiano, 38.5, 72, 0.5, 0.54f); add(kLanePiano, 39.0, 74, 0.5, 0.56f); add(kLanePiano, 39.5, 76, 0.5, 0.62f);
    // Bar 11 (Dm climax).
    add(kLanePiano, 40.0, 38, 1.6, 0.72f); add(kLanePiano, 41.75, 38, 1.4, 0.62f);
    add(kLanePiano, 40.0, 53, 0.5, 0.42f); add(kLanePiano, 40.0, 57, 0.5, 0.40f); add(kLanePiano, 40.0, 62, 0.5, 0.44f);
    add(kLanePiano, 41.5, 53, 0.4, 0.38f); add(kLanePiano, 41.5, 57, 0.4, 0.36f);
    add(kLanePiano, 42.5, 53, 0.5, 0.42f); add(kLanePiano, 42.5, 62, 0.5, 0.44f); add(kLanePiano, 42.5, 65, 0.5, 0.40f);
    add(kLanePiano, 43.5, 57, 0.4, 0.38f); add(kLanePiano, 43.5, 62, 0.4, 0.42f);
    add(kLanePiano, 40.75, 74, 0.8, 0.66f); add(kLanePiano, 41.5, 77, 0.5, 0.62f); add(kLanePiano, 42.0, 76, 0.5, 0.58f);
    add(kLanePiano, 42.5, 74, 0.5, 0.58f); add(kLanePiano, 43.0, 72, 0.5, 0.54f); add(kLanePiano, 43.5, 69, 0.5, 0.56f);
    // Bar 12 (final Dm chord and echo).
    add(kLanePiano, 44.0, 38, 3.2, 0.72f); add(kLanePiano, 44.0, 50, 3.0, 0.46f);
    add(kLanePiano, 44.0, 57, 3.0, 0.42f); add(kLanePiano, 44.0, 62, 3.0, 0.46f);
    add(kLanePiano, 44.0, 65, 3.0, 0.46f); add(kLanePiano, 44.0, 74, 2.4, 0.62f);
    add(kLanePiano, 44.0, 69, 2.6, 0.44f); add(kLanePiano, 46.0, 69, 1.2, 0.38f);

    // Bars 13-35: extended development and coda. Rhythmic felt-piano comping
    // follows the chord changes; the melody repeats the theme, climbs through
    // F, C, B-flat, G minor and A7, and resolves over the final D minor hit.
    static const int kPianoBass[6] = {38, 46, 41, 36, 43, 33};
    static const int kPianoVoicing[6][6] = {
        {50, 57, 62, 65, 69, 74}, {53, 58, 62, 65, 70, 74}, {53, 57, 60, 65, 69, 72},
        {55, 60, 64, 67, 72, 76}, {50, 55, 58, 62, 67, 70}, {45, 52, 57, 61, 64, 69}};
    for (int bar = 12; bar <= 34; ++bar) {
        const double base = 4.0 * bar;
        const int type = kChordType[bar];
        const float dyn = kDyn[bar];
        const bool peak = bar >= 16;
        add(kLanePiano, base, kPianoBass[type], 1.5, 0.62f * dyn);
        add(kLanePiano, base, kPianoVoicing[type][0], 0.52, 0.40f * dyn);
        add(kLanePiano, base, kPianoVoicing[type][2], 0.52, 0.42f * dyn);
        add(kLanePiano, base, kPianoVoicing[type][4], 0.55, 0.40f * dyn);
        if (peak) add(kLanePiano, base, kPianoVoicing[type][5], 0.55, 0.38f * dyn);
        add(kLanePiano, base + 1.5, kPianoVoicing[type][1], 0.40, 0.34f * dyn);
        add(kLanePiano, base + 1.5, kPianoVoicing[type][3], 0.40, 0.36f * dyn);
        add(kLanePiano, base + 2.5, kPianoVoicing[type][0], 0.45, 0.36f * dyn);
        add(kLanePiano, base + 2.5, kPianoVoicing[type][2], 0.45, 0.38f * dyn);
        add(kLanePiano, base + 2.5, kPianoVoicing[type][4], 0.45, 0.38f * dyn);
        if (peak) add(kLanePiano, base + 2.5, kPianoVoicing[type][5], 0.45, 0.34f * dyn);
        add(kLanePiano, base + 3.5, kPianoVoicing[type][1], 0.36, 0.32f * dyn);
        add(kLanePiano, base + 3.5, kPianoVoicing[type][3], 0.36, 0.34f * dyn);
        add(kLanePiano, base + 3.5, kPianoVoicing[type][5], 0.36, 0.34f * dyn);
    }
    // Bars 13-24 melody: B-flat, C, D minor, F, C, D minor.
    add(kLanePiano, 48.0, 74, 0.75, 0.62f); add(kLanePiano, 48.75, 72, 0.45, 0.52f); add(kLanePiano, 49.5, 70, 0.7, 0.56f); add(kLanePiano, 50.75, 65, 0.45, 0.46f); add(kLanePiano, 51.25, 67, 0.45, 0.48f); add(kLanePiano, 51.75, 69, 0.5, 0.52f);
    add(kLanePiano, 52.0, 74, 0.7, 0.60f); add(kLanePiano, 52.75, 77, 0.45, 0.60f); add(kLanePiano, 53.5, 74, 0.45, 0.54f); add(kLanePiano, 54.0, 70, 0.5, 0.50f); add(kLanePiano, 54.5, 72, 0.45, 0.50f); add(kLanePiano, 55.0, 74, 0.45, 0.54f); add(kLanePiano, 55.5, 77, 0.45, 0.56f);
    add(kLanePiano, 56.0, 76, 0.75, 0.64f); add(kLanePiano, 56.75, 79, 0.45, 0.62f); add(kLanePiano, 57.5, 76, 0.7, 0.56f); add(kLanePiano, 58.75, 72, 0.45, 0.48f); add(kLanePiano, 59.25, 74, 0.45, 0.50f); add(kLanePiano, 59.75, 76, 0.5, 0.54f);
    add(kLanePiano, 60.0, 79, 0.7, 0.64f); add(kLanePiano, 60.75, 76, 0.45, 0.56f); add(kLanePiano, 61.5, 74, 0.45, 0.52f); add(kLanePiano, 62.0, 72, 0.5, 0.50f); add(kLanePiano, 62.5, 74, 0.45, 0.52f); add(kLanePiano, 63.0, 76, 0.5, 0.56f); add(kLanePiano, 63.5, 79, 0.5, 0.60f);
    add(kLanePiano, 64.0, 77, 0.75, 0.66f); add(kLanePiano, 64.75, 74, 0.45, 0.56f); add(kLanePiano, 65.5, 72, 0.45, 0.52f); add(kLanePiano, 66.0, 74, 0.7, 0.58f); add(kLanePiano, 67.0, 69, 0.5, 0.48f); add(kLanePiano, 67.5, 72, 0.5, 0.50f);
    add(kLanePiano, 68.0, 74, 0.7, 0.62f); add(kLanePiano, 68.75, 77, 0.45, 0.62f); add(kLanePiano, 69.5, 81, 0.7, 0.66f); add(kLanePiano, 70.5, 79, 0.45, 0.56f); add(kLanePiano, 71.0, 77, 0.45, 0.56f); add(kLanePiano, 71.5, 74, 0.5, 0.54f);
    add(kLanePiano, 72.0, 81, 0.75, 0.66f); add(kLanePiano, 72.75, 79, 0.45, 0.56f); add(kLanePiano, 73.5, 77, 0.7, 0.60f); add(kLanePiano, 74.75, 72, 0.45, 0.48f); add(kLanePiano, 75.25, 74, 0.45, 0.50f); add(kLanePiano, 75.75, 77, 0.5, 0.54f);
    add(kLanePiano, 76.0, 77, 0.7, 0.62f); add(kLanePiano, 76.75, 81, 0.45, 0.64f); add(kLanePiano, 77.5, 84, 0.7, 0.68f); add(kLanePiano, 78.5, 81, 0.45, 0.58f); add(kLanePiano, 79.0, 79, 0.45, 0.56f); add(kLanePiano, 79.5, 77, 0.5, 0.56f);
    add(kLanePiano, 80.0, 79, 0.75, 0.66f); add(kLanePiano, 80.75, 76, 0.45, 0.56f); add(kLanePiano, 81.5, 72, 0.7, 0.58f); add(kLanePiano, 82.75, 76, 0.45, 0.52f); add(kLanePiano, 83.25, 79, 0.45, 0.56f); add(kLanePiano, 83.75, 76, 0.5, 0.54f);
    add(kLanePiano, 84.0, 79, 0.7, 0.64f); add(kLanePiano, 84.75, 84, 0.45, 0.68f); add(kLanePiano, 85.5, 82, 0.45, 0.60f); add(kLanePiano, 86.0, 79, 0.5, 0.56f); add(kLanePiano, 86.5, 76, 0.5, 0.54f); add(kLanePiano, 87.0, 79, 0.5, 0.56f); add(kLanePiano, 87.5, 84, 0.5, 0.62f);
    add(kLanePiano, 88.0, 81, 0.75, 0.66f); add(kLanePiano, 88.75, 79, 0.45, 0.56f); add(kLanePiano, 89.5, 77, 0.7, 0.58f); add(kLanePiano, 90.75, 74, 0.45, 0.50f); add(kLanePiano, 91.25, 72, 0.45, 0.50f); add(kLanePiano, 91.75, 74, 0.5, 0.54f);
    add(kLanePiano, 92.0, 74, 0.7, 0.62f); add(kLanePiano, 92.75, 77, 0.45, 0.62f); add(kLanePiano, 93.5, 81, 0.7, 0.66f); add(kLanePiano, 94.5, 79, 0.45, 0.56f); add(kLanePiano, 95.0, 77, 0.45, 0.56f); add(kLanePiano, 95.5, 74, 0.5, 0.54f);
    // Bars 25-34 melody: B-flat, G minor, A7, D minor, B-flat, C.
    add(kLanePiano, 96.0, 82, 0.75, 0.68f); add(kLanePiano, 96.75, 77, 0.45, 0.58f); add(kLanePiano, 97.5, 74, 0.7, 0.60f); add(kLanePiano, 98.75, 70, 0.45, 0.48f); add(kLanePiano, 99.25, 72, 0.45, 0.50f); add(kLanePiano, 99.75, 74, 0.5, 0.54f);
    add(kLanePiano, 100.0, 74, 0.7, 0.62f); add(kLanePiano, 100.75, 77, 0.45, 0.62f); add(kLanePiano, 101.5, 82, 0.7, 0.68f); add(kLanePiano, 102.5, 79, 0.45, 0.58f); add(kLanePiano, 103.0, 77, 0.45, 0.56f); add(kLanePiano, 103.5, 74, 0.5, 0.54f);
    add(kLanePiano, 104.0, 79, 0.75, 0.66f); add(kLanePiano, 104.75, 82, 0.45, 0.66f); add(kLanePiano, 105.5, 79, 0.7, 0.60f); add(kLanePiano, 106.75, 74, 0.45, 0.50f); add(kLanePiano, 107.25, 77, 0.45, 0.54f); add(kLanePiano, 107.75, 79, 0.5, 0.58f);
    add(kLanePiano, 108.0, 82, 0.7, 0.68f); add(kLanePiano, 108.75, 79, 0.45, 0.58f); add(kLanePiano, 109.5, 77, 0.7, 0.58f); add(kLanePiano, 110.5, 74, 0.5, 0.54f); add(kLanePiano, 111.0, 72, 0.45, 0.50f); add(kLanePiano, 111.5, 70, 0.5, 0.52f);
    add(kLanePiano, 112.0, 76, 0.75, 0.64f); add(kLanePiano, 112.75, 73, 0.45, 0.56f); add(kLanePiano, 113.5, 76, 0.7, 0.60f); add(kLanePiano, 114.75, 79, 0.45, 0.58f); add(kLanePiano, 115.25, 76, 0.45, 0.54f); add(kLanePiano, 115.75, 73, 0.5, 0.54f);
    add(kLanePiano, 116.0, 76, 0.7, 0.62f); add(kLanePiano, 116.75, 79, 0.45, 0.62f); add(kLanePiano, 117.5, 81, 0.7, 0.66f); add(kLanePiano, 118.5, 79, 0.45, 0.58f); add(kLanePiano, 119.0, 76, 0.45, 0.56f); add(kLanePiano, 119.5, 73, 0.5, 0.56f);
    add(kLanePiano, 120.0, 74, 0.75, 0.68f); add(kLanePiano, 120.75, 77, 0.45, 0.64f); add(kLanePiano, 121.5, 81, 0.7, 0.68f); add(kLanePiano, 122.5, 79, 0.45, 0.58f); add(kLanePiano, 123.0, 77, 0.45, 0.56f); add(kLanePiano, 123.5, 74, 0.5, 0.56f);
    add(kLanePiano, 124.0, 74, 0.7, 0.66f); add(kLanePiano, 124.75, 77, 0.45, 0.64f); add(kLanePiano, 125.5, 81, 0.7, 0.68f); add(kLanePiano, 126.0, 84, 1.0, 0.62f); add(kLanePiano, 127.0, 77, 0.6, 0.56f); add(kLanePiano, 127.5, 74, 0.5, 0.56f);
    add(kLanePiano, 128.0, 82, 0.7, 0.68f); add(kLanePiano, 128.75, 79, 0.45, 0.58f); add(kLanePiano, 129.5, 77, 0.7, 0.60f); add(kLanePiano, 130.75, 74, 0.45, 0.52f); add(kLanePiano, 131.25, 72, 0.45, 0.52f); add(kLanePiano, 131.75, 70, 0.5, 0.54f);
    add(kLanePiano, 132.0, 74, 0.7, 0.62f); add(kLanePiano, 132.75, 77, 0.45, 0.62f); add(kLanePiano, 133.5, 82, 0.7, 0.68f); add(kLanePiano, 134.5, 79, 0.45, 0.58f); add(kLanePiano, 135.0, 77, 0.45, 0.56f); add(kLanePiano, 135.5, 74, 0.5, 0.54f);
    add(kLanePiano, 136.0, 79, 0.75, 0.68f); add(kLanePiano, 136.75, 76, 0.45, 0.58f); add(kLanePiano, 137.5, 72, 0.7, 0.60f); add(kLanePiano, 138.5, 74, 0.5, 0.58f); add(kLanePiano, 139.0, 76, 0.5, 0.62f); add(kLanePiano, 139.5, 79, 0.5, 0.66f);
    // Bar 36: final D minor chord and echo.
    add(kLanePiano, 140.0, 38, 2.9, 0.68f); add(kLanePiano, 140.0, 50, 2.6, 0.46f);
    add(kLanePiano, 140.0, 57, 2.6, 0.42f); add(kLanePiano, 140.0, 62, 2.6, 0.46f);
    add(kLanePiano, 140.0, 65, 2.4, 0.44f); add(kLanePiano, 140.0, 74, 2.2, 0.60f);
    add(kLanePiano, 140.0, 77, 1.8, 0.62f); add(kLanePiano, 142.0, 69, 0.9, 0.42f);
    add(kLanePiano, 142.0, 62, 0.9, 0.38f);

    // Start the 0.8 s master fade 0.6 s before bar 36 ends, while the final
    // chord and reverb tail are still audible, then append 200 ms of silence.
    const double fadeStart = leadSeconds + 144.0 * beatSeconds - 0.60;
    CueReport cue;
    cue.key = "action";
    cue.file = "cue_action.wav";
    cue.title = "Action";
    cue.description = "Thirty-six-bar action cue in D minor: plucked sixteenth-note pulse, membrane groove, mallet accents and rhythmic felt-piano chords and melody that build through B-flat, F, C, G minor and A7 to a final D minor hit.";
    cue.instruments = "felt piano, mallet, membrane, plucked waveguide, FDN Plate reverb";
    cue.tempoBpm = bpm;
    cue.reverb = "plate";
    cue.reverbWet = cfg.reverbWet;
    cue.render = renderCueWithEndFade(engine, path, fadeStart, 0.80, notes);
    return cue;
}

// ---------------------------------------------------------------------------
// Reverb impulse responses (render outputs, never engine inputs)
// ---------------------------------------------------------------------------

struct IrReport {
    std::string name;
    double rt60Config = 0.0;
    double durationSeconds = 0.0;
    double peak = 0.0;
    double tailPeak = 0.0;
};

IrReport renderReverbIr(const std::string& path, const std::string& name, const ReverbConfig& cfg,
                        double seconds) {
    const size_t frames = static_cast<size_t>(framesAt(seconds));
    std::vector<float> inL(frames, 0.0f);
    std::vector<float> inR(frames, 0.0f);
    std::vector<float> wetL(frames, 0.0f);
    std::vector<float> wetR(frames, 0.0f);
    inL[0] = 1.0f;
    inR[0] = 1.0f;

    FdnReverb16 reverb;
    reverb.prepare(kSr);
    reverb.setConfig(cfg);
    reverb.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), static_cast<int>(frames));
    writeWavFloat32(path, wetL, wetR, kSr);

    IrReport report;
    report.name = name;
    report.rt60Config = cfg.rt60;
    report.durationSeconds = seconds;
    report.peak = static_cast<double>(peakOf(wetL, wetR));
    const size_t tailStart = frames > framesAt(1.0) ? frames - static_cast<size_t>(framesAt(1.0)) : 0;
    float tailPeak = 0.0f;
    for (size_t i = tailStart; i < frames; ++i) {
        tailPeak = std::max(tailPeak, std::fabs(wetL[i]));
        tailPeak = std::max(tailPeak, std::fabs(wetR[i]));
    }
    report.tailPeak = static_cast<double>(tailPeak);
    return report;
}

// ---------------------------------------------------------------------------
// Analysis probes
// ---------------------------------------------------------------------------

struct TuneNoteMeta {
    std::string name;
    int midi = 0;
    double expectedHz = 0.0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
    double peaks = 0.0;
};

std::vector<TuneNoteMeta> renderPianoTuningProbe(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.pianoVoices = 8;
    cfg.piano.modes = 1; // isolated fundamental: calibration probe only
    cfg.piano.hammerNoise = false;
    cfg.piano.outputLevel = 0.5f;
    PrototypeEngine engine(cfg);

    const std::string names[8] = {"C1", "C2", "C3", "C4", "A4", "C5", "C6", "C7"};
    const int midis[8] = {24, 36, 48, 60, 69, 72, 84, 96};
    const double lengthSeconds = 1.5;
    const double stride = 1.8;
    std::vector<TuneNoteMeta> metas;
    double lastStart = 0.0;
    for (int i = 0; i < 8; ++i) {
        const double start = 0.05 + static_cast<double>(i) * stride;
        const uint64_t startFrame = framesAt(start);
        engine.scheduleNote(startFrame, kLanePiano, midis[i], 0.85f, framesAt(lengthSeconds));
        TuneNoteMeta m;
        m.name = names[i];
        m.midi = midis[i];
        m.expectedHz = midiToHz(static_cast<double>(midis[i]));
        m.startSeconds = start;
        m.lengthSeconds = lengthSeconds;
        metas.push_back(m);
        lastStart = start;
    }
    const uint64_t totalFrames = framesAt(lastStart + lengthSeconds + 0.35);
    std::vector<float> left;
    std::vector<float> right;
    renderEngineToVectors(engine, totalFrames, 128, left, right);
    const double peak = static_cast<double>(peakOf(left, right));
    for (auto& m : metas) {
        m.peaks = peak;
    }
    writeWavPcm16(path, left, right, kSr);
    return metas;
}

std::vector<TuneNoteMeta> renderPluckTuningProbe(const std::string& path) {
    EngineConfig cfg = makeBaseConfig();
    cfg.pluckVoices = 8;
    cfg.pluck = PluckedStringParams{0.55f, 0.21f, 1.0f, 0.5f};
    PrototypeEngine engine(cfg);

    const std::string names[7] = {"C1", "C2", "C3", "C4", "C5", "C6", "C7"};
    const int midis[7] = {24, 36, 48, 60, 72, 84, 96};
    const double lengthSeconds = 2.6;
    const double stride = 2.85;
    std::vector<TuneNoteMeta> metas;
    double lastStart = 0.0;
    for (int i = 0; i < 7; ++i) {
        const double start = 0.05 + static_cast<double>(i) * stride;
        const uint64_t startFrame = framesAt(start);
        engine.scheduleNote(startFrame, kLanePluck, midis[i], 0.85f, framesAt(lengthSeconds));
        TuneNoteMeta m;
        m.name = names[i];
        m.midi = midis[i];
        m.expectedHz = midiToHz(static_cast<double>(midis[i]));
        m.startSeconds = start;
        m.lengthSeconds = lengthSeconds;
        metas.push_back(m);
        lastStart = start;
    }
    const uint64_t totalFrames = framesAt(lastStart + lengthSeconds + 0.35);
    std::vector<float> left;
    std::vector<float> right;
    renderEngineToVectors(engine, totalFrames, 128, left, right);
    const double peak = static_cast<double>(peakOf(left, right));
    for (auto& m : metas) {
        m.peaks = peak;
    }
    writeWavPcm16(path, left, right, kSr);
    return metas;
}

// Microtuning probe: renders C4, E4, G4, A4, C5 through single-mode felt piano
// voices using the quarter-comma meantone and five-limit just tables, so the
// analyzer can verify both the rendered pitch and the table intervals.
struct MicrotuneNoteMeta {
    std::string name;
    int midi = 0;
    double expectedHz = 0.0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
};

struct MicrotuneTableMeta {
    std::string tableKey;
    std::string displayName;
    std::vector<MicrotuneNoteMeta> notes;
};

struct MicrotuneMeta {
    std::vector<MicrotuneTableMeta> tables;
};

MicrotuneMeta renderMicrotuningProbe(const std::string& path) {
    const TuningTable tables[2] = {TuningTable::QuarterCommaMeantone, TuningTable::FiveLimitJust};
    const char* keys[2] = {"QuarterCommaMeantone", "FiveLimitJust"};
    const char* names[5] = {"C4", "E4", "G4", "A4", "C5"};
    const int midis[5] = {60, 64, 67, 69, 72};
    const double lengthSeconds = 1.2;
    const double stride = 1.35;
    const double firstStart = 0.05;
    const int noteCount = 10;
    const uint64_t totalFrames =
        framesAt(firstStart + static_cast<double>(noteCount - 1) * stride + lengthSeconds + 0.25);
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);

    FeltPianoParams params;
    params.modes = 1; // isolated fundamental: tuning probe only
    params.hammerNoise = false;
    params.outputLevel = 0.55f;
    params.decayScale = 1.0f;

    MicrotuneMeta meta;
    int index = 0;
    for (int t = 0; t < 2; ++t) {
        MicrotuneTableMeta table;
        table.tableKey = keys[t];
        table.displayName = tuningTableName(tables[t]);
        for (int i = 0; i < 5; ++i, ++index) {
            const double start = firstStart + static_cast<double>(index) * stride;
            const uint64_t startFrame = framesAt(start);
            const int lengthFrames = static_cast<int>(framesAt(lengthSeconds));
            FeltPianoVoice voice;
            voice.prepare(kSr);
            voice.start(1, midis[i], 1.0f, params, tuningRatio(tables[t], midis[i]));
            voice.addSamples(left.data() + static_cast<size_t>(startFrame),
                             right.data() + static_cast<size_t>(startFrame), lengthFrames);

            MicrotuneNoteMeta n;
            n.name = names[i];
            n.midi = midis[i];
            n.expectedHz = tuningFrequencyHz(tables[t], midis[i]);
            n.startSeconds = start;
            n.lengthSeconds = lengthSeconds;
            table.notes.push_back(n);
        }
        meta.tables.push_back(table);
    }
    writeWavPcm16(path, left, right, kSr);
    return meta;
}

struct ModalT60Meta {
    double frequencyHz = 0.0;
    double expectedT60 = 0.0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
};

std::vector<ModalT60Meta> renderModalT60Probe(const std::string& path) {
    const double freqs[8] = {55.0, 110.0, 220.0, 440.0, 880.0, 1760.0, 3520.0, 7040.0};
    const double expectedT60 = 1.5;
    const double amplitude = 0.35;
    const double lengthSeconds = 2.0;
    const double stride = 2.15;
    const double firstStart = 0.05;
    const uint64_t totalFrames = framesAt(firstStart + 7.0 * stride + lengthSeconds + 0.25);
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<ModalT60Meta> metas;

    for (int i = 0; i < 8; ++i) {
        const double start = firstStart + static_cast<double>(i) * stride;
        const uint64_t startFrame = framesAt(start);
        const uint64_t lengthFrames = framesAt(lengthSeconds);
        ModalBank bank;
        ModeSpec spec{freqs[i], amplitude, expectedT60};
        bank.configure(&spec, 1, kSr, 1.0f);
        bank.trigger(1.0);
        for (uint64_t n = 0; n < lengthFrames; ++n) {
            const float s = bank.processSample();
            left[static_cast<size_t>(startFrame + n)] += s;
            right[static_cast<size_t>(startFrame + n)] += s;
        }
        ModalT60Meta m;
        m.frequencyHz = freqs[i];
        m.expectedT60 = expectedT60;
        m.startSeconds = start;
        m.lengthSeconds = lengthSeconds;
        metas.push_back(m);
    }
    writeWavPcm16(path, left, right, kSr);
    return metas;
}

struct CleanPathMeta {
    double frequencyHz = 0.0;
    double amplitudeDbfs = 0.0;
    double expectedT60 = 0.0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
};

std::vector<CleanPathMeta> renderCleanPathProbe(const std::string& path) {
    const double freqs[5] = {30.0, 100.0, 1000.0, 5000.0, 12000.0};
    const double amplitude = 0.25; // -12.04 dBFS
    const double t60 = 6.0;
    const double lengthSeconds = 1.5;
    const double stride = 1.7;
    const double firstStart = 0.05;
    const uint64_t totalFrames = framesAt(firstStart + 4.0 * stride + lengthSeconds + 0.25);
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<CleanPathMeta> metas;

    for (int i = 0; i < 5; ++i) {
        const double start = firstStart + static_cast<double>(i) * stride;
        const uint64_t startFrame = framesAt(start);
        const uint64_t lengthFrames = framesAt(lengthSeconds);
        ModalBank bank;
        ModeSpec spec{freqs[i], amplitude, t60};
        bank.configure(&spec, 1, kSr, 1.0f);
        bank.trigger(1.0);
        for (uint64_t n = 0; n < lengthFrames; ++n) {
            const float s = bank.processSample();
            left[static_cast<size_t>(startFrame + n)] += s;
            right[static_cast<size_t>(startFrame + n)] += s;
        }
        CleanPathMeta m;
        m.frequencyHz = freqs[i];
        m.amplitudeDbfs = -12.0411998;
        m.expectedT60 = t60;
        m.startSeconds = start;
        m.lengthSeconds = lengthSeconds;
        metas.push_back(m);
    }
    writeWavPcm16(path, left, right, kSr);
    return metas;
}

struct WaveguideCleanPathMeta {
    double frequencyHz = 0.0;
    double amplitudeDbfs = 0.0;
    double expectedT60 = 0.0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
    double analysisStartSeconds = 0.0;
    double analysisLengthSeconds = 0.0;
};

// Diagnostic steady-sine probe through the real plucked-string loop DSP:
// integer delay, all-pass fractional delay, damping filter and loop gain. The
// noise/comb excitation and stereo pan are bypassed. Each segment is driven
// for 2.3 s (20 ms attack ramp) and released for 0.5 s; analysis uses the
// 1.8-2.2 s plateau after the initial loop transient has settled.
std::vector<WaveguideCleanPathMeta> renderWaveguideCleanPathProbe(const std::string& path) {
    const double freqs[5] = {30.0, 100.0, 1000.0, 5000.0, 12000.0};
    const double amplitude = 0.25; // -12.04 dBFS per channel
    const double expectedT60 = 1.0;
    const double driveSeconds = 2.3;
    const double tailSeconds = 0.5;
    const double stride = 2.9;
    const double firstStart = 0.05;
    const double analysisStartOffset = 1.8;
    const double analysisLength = 0.4;
    const double lengthSeconds = driveSeconds + tailSeconds;
    const uint64_t totalFrames = framesAt(firstStart + 4.0 * stride + lengthSeconds + 0.05);
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<WaveguideCleanPathMeta> metas;
    const PluckedStringParams params{0.55f, 0.21f, 1.0f, 0.55f};

    for (int i = 0; i < 5; ++i) {
        const double start = firstStart + static_cast<double>(i) * stride;
        const uint64_t startFrame = framesAt(start);
        const uint64_t driveFrames = framesAt(driveSeconds);
        const uint64_t tailFrames = framesAt(tailSeconds);
        PluckedStringVoice voice;
        voice.prepare(kSr);
        voice.startCleanPathProbe(freqs[i], amplitude, expectedT60, params);
        voice.addSamples(left.data() + static_cast<size_t>(startFrame),
                         right.data() + static_cast<size_t>(startFrame), static_cast<int>(driveFrames));
        voice.release();
        voice.addSamples(left.data() + static_cast<size_t>(startFrame + driveFrames),
                         right.data() + static_cast<size_t>(startFrame + driveFrames), static_cast<int>(tailFrames));

        WaveguideCleanPathMeta m;
        m.frequencyHz = freqs[i];
        m.amplitudeDbfs = -12.0411998;
        m.expectedT60 = expectedT60;
        m.startSeconds = start;
        m.lengthSeconds = lengthSeconds;
        m.analysisStartSeconds = start + analysisStartOffset;
        m.analysisLengthSeconds = analysisLength;
        metas.push_back(m);
    }
    writeWavPcm16(path, left, right, kSr);
    return metas;
}

struct TransitionsStreamMeta {
    std::string file = "";
    bool reverbEnabled = false;
    int presetGainChanges = 0;
    int presetConfigSwaps = 0;
    double peakSample = 0.0;
    double lengthSeconds = 0.0;
};

struct TransitionsStreamResult {
    TransitionsStreamMeta meta;
    int steals = 0;
    int ghostOverwrites = 0;
    int mutes = 0;
    int articulationSwitches = 0;
    int presetLoads = 0;
};

struct TransitionsMeta {
    int steals = 0;
    int ghostOverwrites = 0;
    int mutes = 0;
    int articulationSwitches = 0;
    int presetLoads = 0;
    int totalEvents = 0;
    double frequencyHz = 1000.0;
    double amplitudeDbfs = -12.04;
    double fadeMs = 5.0;
    double muteFadeMs = 8.0;
    double articulationFadeMs = 8.0;
    double presetFadeMs = 10.0;
    double toneEndFadeMs = 20.0;
    double endSilenceFadeMs = 50.0;
    double tailAfterLastEventMs = 100.0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
    TransitionsStreamMeta dry;
    TransitionsStreamMeta wet;
};

// 1,000 randomized transitions applied to the real engine preset path.
// A phase-continuous 1 kHz diagnostic tone plays through PrototypeEngine's
// diagnostic tone lane (same PolyInstrument allocator, dry bus, master ramps
// and FDN reverb as instrument audio) while the same action schedule runs in
// two renders:
//   dry: applyPreset loads built presets with reverb disabled (no config swaps)
//   wet: applyPreset loads the built presets unmodified; each load cycles
//        Room -> Plate -> Hall and swaps the reverb config while wet fades to
//        zero for 5 ms and back in for 5 ms
// Each render gets 250 voice steals (5 ms complementary ghost fade), 250 mute
// cycles (8 ms raised-cosine fade out, 2 ms hold, 8 ms fade in), 250
// articulation switches (8 ms between 1.0 and 0.6) and 250 preset loads (10 ms
// gain/width/wet/config ramps cycling presets 1 -> 2 -> 0). The tone is hard
// left (rightGain 0) so width ramps act on it; its mono sum is a -12.04 dBFS
// sine, matching the diagnostic amplitude convention. Events are spaced at
// least 20 ms apart so transitions never overlap. The probe then waits 100 ms
// after the last event; after that wait the articulation fades to zero over
// 20 ms, the reverb tail rings for 200 ms, a final silent preset (same reverb
// config, outputGain 0) fades the master gain over 50 ms, and 100 ms of
// silence closes the WAV.
TransitionsStreamResult renderTransitionsStream(const std::string& path, bool wet,
                                                const std::vector<int>& types) {
    const int muteFadeSamples = static_cast<int>(std::lround(0.008 * kSr));
    const int muteHoldSamples = static_cast<int>(std::lround(0.002 * kSr));
    const int articulationFadeSamples = static_cast<int>(std::lround(0.008 * kSr));
    const float toneLevelHigh = 1.0f;
    const float toneLevelSoft = 0.6f;
    const int kTotalEvents = static_cast<int>(types.size());

    enum ActionKind : int {
        kStealAction = 0,
        kMuteOutAction = 1,
        kMuteInAction = 2,
        kArticulationAction = 3,
        kPresetAction = 4,
        kEndFadeAction = 5,
        kSilencePresetAction = 6,
    };
    struct Action {
        uint64_t frame = 0;
        int order = 0;
        int kind = 0;
        float level = 1.0f;
        int presetIndex = 0;
    };
    std::vector<Action> actions;
    actions.reserve(static_cast<size_t>(kTotalEvents + 16));
    // Event timing matches the original probe RNG sequence so the schedule is
    // reproducible across the two renders and across builds.
    SplitMix64 rng(0x5EED1234ULL);
    int order = 0;
    int articulationCode = 1; // 1 = high, 0 = soft
    int presetCursor = 0;
    uint64_t cursor = framesAt(0.030);
    for (int ev = 0; ev < kTotalEvents; ++ev) {
        const uint64_t frame = cursor;
        const int type = types[static_cast<size_t>(ev)];
        if (type == 0) {
            actions.push_back(Action{frame, order++, kStealAction, 0.0f, 0});
        } else if (type == 1) {
            actions.push_back(Action{frame, order++, kMuteOutAction, 0.0f, 0});
            actions.push_back(Action{frame + static_cast<uint64_t>(muteFadeSamples + muteHoldSamples), order++,
                                     kMuteInAction, articulationCode == 1 ? toneLevelHigh : toneLevelSoft, 0});
        } else if (type == 2) {
            articulationCode = 1 - articulationCode;
            actions.push_back(Action{frame, order++, kArticulationAction,
                                     articulationCode == 1 ? toneLevelHigh : toneLevelSoft, 0});
        } else {
            // Keep the original three-preset cycle (1 -> 2 -> 0) so the splatter
            // schedule and its documented gain/width/wet sequence stay valid.
            presetCursor = (presetCursor + 1) % kBlendedPresetCount;
            actions.push_back(Action{frame, order++, kPresetAction, 0.0f, presetCursor});
        }
        const double gap = 0.020 + 0.014 * static_cast<double>(rng.unipolar());
        cursor += framesAt(gap);
    }
    uint64_t lastActionFrame = 0;
    for (const auto& action : actions) {
        lastActionFrame = std::max(lastActionFrame, action.frame);
    }
    const uint64_t endFadeFrame = lastActionFrame + framesAt(0.10);
    const uint64_t silencePresetFrame = endFadeFrame + framesAt(0.200);
    actions.push_back(Action{endFadeFrame, order++, kEndFadeAction, 0.0f, 0});
    actions.push_back(Action{silencePresetFrame, order++, kSilencePresetAction, 0.0f, 0});
    std::stable_sort(actions.begin(), actions.end(), [](const Action& a, const Action& b) {
        if (a.frame != b.frame) {
            return a.frame < b.frame;
        }
        return a.order < b.order;
    });
    const uint64_t totalFrames = silencePresetFrame + framesAt(0.050) + framesAt(0.100);

    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 1;
    cfg.malletVoices = 1;
    cfg.membraneVoices = 1;
    cfg.pluckVoices = 1;
    cfg.reverb = makeHallConfig();
    cfg.reverbEnabled = wet;
    cfg.reverbWet = wet ? 0.26f : 0.0f;
    cfg.outputGain = 1.0f;
    cfg.width = 1.0f;
    cfg.diagnosticTone.enabled = true;
    cfg.diagnosticTone.frequencyHz = 1000.0f;
    cfg.diagnosticTone.amplitude = 0.5f; // hard left: mono sum amplitude 0.25 (-12.04 dBFS)
    cfg.diagnosticTone.attackSeconds = 0.005f;
    cfg.diagnosticTone.releaseSeconds = 0.035f;
    cfg.diagnosticTone.rightGain = 0.0f;
    cfg.diagnosticTone.voices = 1;
    PrototypeEngine engine(cfg);

    float artLevel = toneLevelHigh;
    engine.diagnosticToneNoteOn(0.0, artLevel); // lead-in tone from frame 0 (5 ms attack)
    float previousGainTarget = engine.currentPreset().outputGain;

    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> blockL(128, 0.0f);
    std::vector<float> blockR(128, 0.0f);

    int mutesApplied = 0;
    int articulationsApplied = 0;
    int presetsApplied = 0;
    int presetGainChangesApplied = 0;
    size_t actionIndex = 0;
    uint64_t pos = 0;
    while (pos < totalFrames) {
        while (actionIndex < actions.size() && actions[actionIndex].frame <= pos) {
            const Action& action = actions[actionIndex];
            switch (action.kind) {
            case kStealAction: {
                // Phase-continuous replacement so the steal crossfade is tested,
                // not an artificial phase jump.
                const double phase = std::fmod(kTwoPi * 1000.0 * static_cast<double>(pos) / kSr, kTwoPi);
                engine.diagnosticToneNoteOn(phase, artLevel);
                break;
            }
            case kMuteOutAction:
                engine.diagnosticToneSetArticulation(0.0f, muteFadeSamples);
                ++mutesApplied;
                break;
            case kMuteInAction:
                engine.diagnosticToneSetArticulation(action.level, muteFadeSamples);
                artLevel = action.level;
                break;
            case kArticulationAction:
                artLevel = action.level;
                engine.diagnosticToneSetArticulation(action.level, articulationFadeSamples);
                ++articulationsApplied;
                break;
            case kPresetAction: {
                EnginePreset p = makePreset(action.presetIndex);
                if (!wet) {
                    p.reverb = makeHallConfig();
                    p.reverbEnabled = false;
                    p.reverbWet = 0.0f;
                }
                if (std::fabs(p.outputGain - previousGainTarget) > 1.0e-6f) {
                    ++presetGainChangesApplied;
                }
                previousGainTarget = p.outputGain;
                engine.applyPreset(p, 0.010);
                ++presetsApplied;
                break;
            }
            case kEndFadeAction:
                engine.diagnosticToneSetArticulation(0.0f, static_cast<int>(framesAt(0.020)));
                artLevel = 0.0f;
                break;
            case kSilencePresetAction: {
                // Same reverb config as the current preset, master gain to zero:
                // fades any remaining dry/reverb tail out without another swap.
                EnginePreset endPreset = engine.basePreset();
                endPreset.outputGain = 0.0f;
                engine.applyPreset(endPreset, 0.050);
                break;
            }
            default:
                break;
            }
            ++actionIndex;
        }

        uint64_t next = totalFrames;
        if (actionIndex < actions.size()) {
            next = std::min(next, actions[actionIndex].frame);
        }
        if (next <= pos) {
            next = pos + 1;
        }
        const int chunk = static_cast<int>(std::min<uint64_t>(128, next - pos));
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), chunk);
        std::copy_n(blockL.data(), chunk, left.data() + static_cast<size_t>(pos));
        std::copy_n(blockR.data(), chunk, right.data() + static_cast<size_t>(pos));
        pos += static_cast<uint64_t>(chunk);
    }

    writeWavPcm16(path, left, right, kSr);
    float peak = 0.0f;
    for (size_t i = 0; i < left.size(); ++i) {
        peak = std::max(peak, std::fabs(left[i]));
        peak = std::max(peak, std::fabs(right[i]));
    }

    TransitionsStreamResult result;
    result.meta.file = std::filesystem::path(path).filename().string();
    result.meta.reverbEnabled = wet;
    result.meta.presetGainChanges = presetGainChangesApplied;
    result.meta.presetConfigSwaps = static_cast<int>(engine.reverbConfigSwaps());
    result.meta.peakSample = static_cast<double>(peak);
    result.meta.lengthSeconds = static_cast<double>(totalFrames) / kSr;
    result.steals = static_cast<int>(engine.diagnosticToneStealCount());
    result.ghostOverwrites = static_cast<int>(engine.diagnosticToneGhostOverwriteCount());
    result.mutes = mutesApplied;
    result.articulationSwitches = articulationsApplied;
    result.presetLoads = presetsApplied;
    return result;
}

TransitionsMeta renderTransitionsProbe(const std::string& outDir) {
    const int kPerType = 250;
    const int kTotalEvents = 4 * kPerType;
    SplitMix64 rng(0x5EED1234ULL);

    // Event types: 0 = steal, 1 = mute, 2 = articulation switch, 3 = preset load.
    std::vector<int> types;
    types.reserve(static_cast<size_t>(kTotalEvents));
    for (int t = 0; t < 4; ++t) {
        for (int i = 0; i < kPerType; ++i) {
            types.push_back(t);
        }
    }
    for (int i = kTotalEvents - 1; i > 0; --i) {
        const int j = static_cast<int>(rng.next() % static_cast<uint64_t>(i + 1));
        std::swap(types[static_cast<size_t>(i)], types[static_cast<size_t>(j)]);
    }

    const TransitionsStreamResult dry =
        renderTransitionsStream(outDir + "/probe_transitions_dry.wav", false, types);
    const TransitionsStreamResult wet =
        renderTransitionsStream(outDir + "/probe_transitions_wet.wav", true, types);

    TransitionsMeta meta;
    meta.steals = dry.steals;
    meta.ghostOverwrites = dry.ghostOverwrites;
    meta.mutes = dry.mutes;
    meta.articulationSwitches = dry.articulationSwitches;
    meta.presetLoads = dry.presetLoads;
    meta.totalEvents = meta.steals + meta.mutes + meta.articulationSwitches + meta.presetLoads;
    meta.frequencyHz = 1000.0;
    meta.amplitudeDbfs = -12.0411998;
    meta.fadeMs = 1000.0 * 0.005;
    meta.muteFadeMs = 1000.0 * 0.008;
    meta.articulationFadeMs = 1000.0 * 0.008;
    meta.presetFadeMs = 1000.0 * 0.010;
    meta.toneEndFadeMs = 1000.0 * 0.020;
    meta.endSilenceFadeMs = 1000.0 * 0.050;
    meta.tailAfterLastEventMs = 100.0 + 200.0;
    meta.startSeconds = 0.0;
    meta.lengthSeconds = dry.meta.lengthSeconds;
    meta.dry = dry.meta;
    meta.wet = wet.meta;
    return meta;
}

void writeMetaJson(const std::string& path,
                   const RenderReport& pianoDemo,
                   const RenderReport& modalDemo,
                   const std::vector<CueReport>& cues,
                   const std::vector<IrReport>& irs,
                   const std::vector<TuneNoteMeta>& pianoTune,
                   const std::vector<TuneNoteMeta>& pluckTune,
                   const std::vector<ModalT60Meta>& modalT60,
                   const std::vector<CleanPathMeta>& cleanPath,
                   const std::vector<WaveguideCleanPathMeta>& cleanPathWaveguide,
                   const MicrotuneMeta& microtuning,
                   const TransitionsMeta& transitions) {
    std::ofstream out(path);
    out << "{\n";
    out << "  \"sampleRate\": " << kSr << ",\n";
    out << "  \"demos\": {\n";
    out << "    \"felt_piano_demo.wav\": {\"durationSeconds\": " << harness::jsonNumber(pianoDemo.durationSeconds)
        << ", \"peak\": " << harness::jsonNumber(pianoDemo.peak)
        << ", \"rms\": " << harness::jsonNumber(pianoDemo.rms)
        << ", \"notes\": " << pianoDemo.notes << ", \"reverb\": \"hall\", \"reverbWet\": 0.24},\n";
    out << "    \"modal_pluck_demo.wav\": {\"durationSeconds\": " << harness::jsonNumber(modalDemo.durationSeconds)
        << ", \"peak\": " << harness::jsonNumber(modalDemo.peak)
        << ", \"rms\": " << harness::jsonNumber(modalDemo.rms)
        << ", \"notes\": " << modalDemo.notes << ", \"reverb\": \"plate\", \"reverbWet\": 0.22},\n";
    for (size_t i = 0; i < cues.size(); ++i) {
        const CueReport& cue = cues[i];
        out << "    " << harness::jsonString(cue.file) << ": {\"durationSeconds\": "
            << harness::jsonNumber(cue.render.durationSeconds)
            << ", \"peak\": " << harness::jsonNumber(cue.render.peak)
            << ", \"rms\": " << harness::jsonNumber(cue.render.rms)
            << ", \"notes\": " << cue.render.notes
            << ", \"reverb\": " << harness::jsonString(cue.reverb)
            << ", \"reverbWet\": " << harness::jsonNumber(cue.reverbWet)
            << ", \"kind\": \"cue\", \"cueKey\": " << harness::jsonString(cue.key)
            << "}" << (i + 1 < cues.size() ? "," : "") << "\n";
    }
    out << "  },\n";

    out << "  \"cues\": [\n";
    for (size_t i = 0; i < cues.size(); ++i) {
        const CueReport& cue = cues[i];
        out << "    {\"key\": " << harness::jsonString(cue.key)
            << ", \"title\": " << harness::jsonString(cue.title)
            << ", \"file\": " << harness::jsonString(cue.file)
            << ", \"description\": " << harness::jsonString(cue.description)
            << ", \"instruments\": " << harness::jsonString(cue.instruments)
            << ", \"durationSeconds\": " << harness::jsonNumber(cue.render.durationSeconds)
            << ", \"peak\": " << harness::jsonNumber(cue.render.peak)
            << ", \"rms\": " << harness::jsonNumber(cue.render.rms)
            << ", \"notes\": " << cue.render.notes
            << ", \"tempoBpm\": " << harness::jsonNumber(cue.tempoBpm)
            << ", \"reverb\": " << harness::jsonString(cue.reverb)
            << ", \"reverbWet\": " << harness::jsonNumber(cue.reverbWet) << "}"
            << (i + 1 < cues.size() ? "," : "") << "\n";
    }
    out << "  ],\n";

    out << "  \"reverbIRs\": [\n";
    for (size_t i = 0; i < irs.size(); ++i) {
        const auto& ir = irs[i];
        out << "    {\"name\": " << harness::jsonString(ir.name)
            << ", \"file\": " << harness::jsonString("reverb_" + ir.name + "_ir.wav")
            << ", \"rt60Config\": " << harness::jsonNumber(ir.rt60Config)
            << ", \"durationSeconds\": " << harness::jsonNumber(ir.durationSeconds)
            << ", \"peak\": " << harness::jsonNumber(ir.peak)
            << ", \"tailPeakLastSecond\": " << harness::jsonNumber(ir.tailPeak) << "}"
            << (i + 1 < irs.size() ? "," : "") << "\n";
    }
    out << "  ],\n";

    out << "  \"tuningPiano\": {\"file\": \"probe_piano_tuning.wav\", \"notes\": [\n";
    for (size_t i = 0; i < pianoTune.size(); ++i) {
        const auto& m = pianoTune[i];
        out << "    {\"name\": " << harness::jsonString(m.name) << ", \"midi\": " << m.midi
            << ", \"expectedHz\": " << harness::jsonNumber(m.expectedHz, 6)
            << ", \"start\": " << harness::jsonNumber(m.startSeconds)
            << ", \"length\": " << harness::jsonNumber(m.lengthSeconds) << "}"
            << (i + 1 < pianoTune.size() ? "," : "") << "\n";
    }
    out << "  ]},\n";

    out << "  \"tuningPluck\": {\"file\": \"probe_pluck_tuning.wav\", \"notes\": [\n";
    for (size_t i = 0; i < pluckTune.size(); ++i) {
        const auto& m = pluckTune[i];
        out << "    {\"name\": " << harness::jsonString(m.name) << ", \"midi\": " << m.midi
            << ", \"expectedHz\": " << harness::jsonNumber(m.expectedHz, 6)
            << ", \"start\": " << harness::jsonNumber(m.startSeconds)
            << ", \"length\": " << harness::jsonNumber(m.lengthSeconds) << "}"
            << (i + 1 < pluckTune.size() ? "," : "") << "\n";
    }
    out << "  ]},\n";

    out << "  \"modalT60\": {\"file\": \"probe_modal_t60.wav\", \"modes\": [\n";
    for (size_t i = 0; i < modalT60.size(); ++i) {
        const auto& m = modalT60[i];
        out << "    {\"frequencyHz\": " << harness::jsonNumber(m.frequencyHz)
            << ", \"expectedT60\": " << harness::jsonNumber(m.expectedT60)
            << ", \"start\": " << harness::jsonNumber(m.startSeconds)
            << ", \"length\": " << harness::jsonNumber(m.lengthSeconds) << "}"
            << (i + 1 < modalT60.size() ? "," : "") << "\n";
    }
    out << "  ]},\n";

    out << "  \"cleanPath\": {\"file\": \"probe_clean_path.wav\", \"segments\": [\n";
    for (size_t i = 0; i < cleanPath.size(); ++i) {
        const auto& m = cleanPath[i];
        out << "    {\"frequencyHz\": " << harness::jsonNumber(m.frequencyHz)
            << ", \"amplitudeDbfs\": " << harness::jsonNumber(m.amplitudeDbfs)
            << ", \"expectedT60\": " << harness::jsonNumber(m.expectedT60)
            << ", \"start\": " << harness::jsonNumber(m.startSeconds)
            << ", \"length\": " << harness::jsonNumber(m.lengthSeconds) << "}"
            << (i + 1 < cleanPath.size() ? "," : "") << "\n";
    }
    out << "  ]},\n";

    out << "  \"cleanPathWaveguide\": {\"file\": \"probe_clean_path_waveguide.wav\", "
        << "\"method\": \"steady sine driven through the plucked-string loop (integer delay, all-pass fractional delay, damping filter, loop gain); 20 ms drive ramp; analysis on the 1.8-2.2 s plateau after segment start\", "
        << "\"segments\": [\n";
    for (size_t i = 0; i < cleanPathWaveguide.size(); ++i) {
        const auto& m = cleanPathWaveguide[i];
        out << "    {\"frequencyHz\": " << harness::jsonNumber(m.frequencyHz)
            << ", \"amplitudeDbfs\": " << harness::jsonNumber(m.amplitudeDbfs)
            << ", \"expectedT60\": " << harness::jsonNumber(m.expectedT60)
            << ", \"start\": " << harness::jsonNumber(m.startSeconds)
            << ", \"length\": " << harness::jsonNumber(m.lengthSeconds)
            << ", \"analysisStart\": " << harness::jsonNumber(m.analysisStartSeconds)
            << ", \"analysisLength\": " << harness::jsonNumber(m.analysisLengthSeconds) << "}"
            << (i + 1 < cleanPathWaveguide.size() ? "," : "") << "\n";
    }
    out << "  ]},\n";

    out << "  \"microtuning\": {\"file\": \"probe_microtuning.wav\", \"tables\": [\n";
    for (size_t t = 0; t < microtuning.tables.size(); ++t) {
        const auto& table = microtuning.tables[t];
        out << "    {\"table\": " << harness::jsonString(table.tableKey)
            << ", \"name\": " << harness::jsonString(table.displayName) << ", \"notes\": [\n";
        for (size_t i = 0; i < table.notes.size(); ++i) {
            const auto& n = table.notes[i];
            out << "      {\"name\": " << harness::jsonString(n.name) << ", \"midi\": " << n.midi
                << ", \"expectedHz\": " << harness::jsonNumber(n.expectedHz, 6)
                << ", \"start\": " << harness::jsonNumber(n.startSeconds)
                << ", \"length\": " << harness::jsonNumber(n.lengthSeconds) << "}"
                << (i + 1 < table.notes.size() ? "," : "") << "\n";
        }
        out << "    ]}" << (t + 1 < microtuning.tables.size() ? "," : "") << "\n";
    }
    out << "  ]},\n";

    auto writeStream = [&out](const char* name, const TransitionsStreamMeta& s) {
        out << "    \"" << name << "\": {\"file\": " << harness::jsonString(s.file)
            << ", \"reverbEnabled\": " << (s.reverbEnabled ? "true" : "false")
            << ", \"presetGainChanges\": " << s.presetGainChanges
            << ", \"presetConfigSwaps\": " << s.presetConfigSwaps
            << ", \"peakSample\": " << harness::jsonNumber(s.peakSample, 6)
            << ", \"length\": " << harness::jsonNumber(s.lengthSeconds) << "}";
    };
    out << "  \"transitions\": {\n";
    out << "    \"enginePath\": \"PrototypeEngine::applyPreset\",\n";
    out << "    \"method\": \"dual real-engine renders of a phase-continuous 1 kHz diagnostic tone lane (48 kHz PCM16, hard left so width ramps act on it; mono sum amplitude 0.25 = -12.04 dBFS). Same 1,000-event schedule in both: 250 steals via the PolyInstrument allocator with 5 ms complementary ghost fades, 250 mute/unmute cycles (8 ms raised-cosine attenuation, 2 ms hold, 8 ms back in), 250 articulation switches (8 ms ramp between 1.0 and 0.6) and 250 preset loads through PrototypeEngine::applyPreset (10 ms raised-cosine gain/width/wet ramps cycling presets 1 -> 2 -> 0: gains 0.92/1.00/1.00, widths 0.88/1.05/1.00, wets 0.105/0.24/0.25; 167 of the 250 loads change master gain while every load changes width and wet). Dry render: preset copies with reverb disabled (Hall config, wet 0), no config swap. Wet render: unmodified built presets (Room/Plate/Hall), each load swaps the FDN reverb config behind a 5 ms wet fade-out and 5 ms fade-in. End: 100 ms wait after the last event, then 20 ms tone articulation fade, 200 ms tail, silent preset (same reverb config, gain 0) fading 50 ms, then 100 ms silence. Splatter analysis excludes the first 10 ms lead-in.\",\n";
    out << "    \"frequencyHz\": " << harness::jsonNumber(transitions.frequencyHz) << ",\n";
    out << "    \"amplitudeDbfs\": " << harness::jsonNumber(transitions.amplitudeDbfs) << ",\n";
    out << "    \"leadInExcludedMs\": 10.0,\n";
    out << "    \"steals\": " << transitions.steals
        << ", \"ghostOverwrites\": " << transitions.ghostOverwrites
        << ", \"mutes\": " << transitions.mutes
        << ", \"articulationSwitches\": " << transitions.articulationSwitches
        << ", \"presetLoads\": " << transitions.presetLoads
        << ", \"totalEvents\": " << transitions.totalEvents << ",\n";
    out << "    \"fadeMs\": " << harness::jsonNumber(transitions.fadeMs)
        << ", \"fadeMsByType\": {\"steal\": " << harness::jsonNumber(transitions.fadeMs)
        << ", \"mute\": " << harness::jsonNumber(transitions.muteFadeMs)
        << ", \"articulation\": " << harness::jsonNumber(transitions.articulationFadeMs)
        << ", \"presetLoad\": " << harness::jsonNumber(transitions.presetFadeMs) << "}"
        << ", \"toneEndFadeMs\": " << harness::jsonNumber(transitions.toneEndFadeMs)
        << ", \"endSilenceFadeMs\": " << harness::jsonNumber(transitions.endSilenceFadeMs)
        << ", \"tailAfterLastEventMs\": " << harness::jsonNumber(transitions.tailAfterLastEventMs) << ",\n";
    out << "    \"start\": " << harness::jsonNumber(transitions.startSeconds)
        << ", \"length\": " << harness::jsonNumber(transitions.lengthSeconds) << ",\n";
    out << "    \"streams\": {\n";
    writeStream("dry", transitions.dry);
    out << ",\n";
    writeStream("wet", transitions.wet);
    out << "\n    }\n";
    out << "  }\n";
    out << "}\n";
}

} // namespace

namespace harness {

int runRender(const std::string& outDir) {
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec) {
        std::cerr << "Cannot create output directory " << outDir << ": " << ec.message() << "\n";
        return 1;
    }

    const RenderReport pianoDemo = renderFeltPianoDemo(outDir + "/felt_piano_demo.wav");
    std::cout << "felt_piano_demo.wav  " << jsonNumber(pianoDemo.durationSeconds, 4) << " s  peak "
              << jsonNumber(pianoDemo.peak, 4) << "  rms " << jsonNumber(pianoDemo.rms, 4) << "\n";
    const RenderReport modalDemo = renderModalPluckDemo(outDir + "/modal_pluck_demo.wav");
    std::cout << "modal_pluck_demo.wav " << jsonNumber(modalDemo.durationSeconds, 4) << " s  peak "
              << jsonNumber(modalDemo.peak, 4) << "  rms " << jsonNumber(modalDemo.rms, 4) << "\n";

    std::vector<CueReport> cues;
    cues.push_back(renderIntimateCue(outDir + "/cue_intimate.wav"));
    cues.push_back(renderTensionCue(outDir + "/cue_tension.wav"));
    cues.push_back(renderActionCue(outDir + "/cue_action.wav"));
    for (const auto& cue : cues) {
        std::cout << cue.file << "  " << jsonNumber(cue.render.durationSeconds, 4) << " s  peak "
                  << jsonNumber(cue.render.peak, 4) << "  rms " << jsonNumber(cue.render.rms, 4)
                  << "  notes " << cue.render.notes << "\n";
    }

    std::vector<IrReport> irs;
    irs.push_back(renderReverbIr(outDir + "/reverb_room_ir.wav", "room", makeRoomConfig(), 4.0));
    irs.push_back(renderReverbIr(outDir + "/reverb_plate_ir.wav", "plate", makePlateConfig(), 6.5));
    irs.push_back(renderReverbIr(outDir + "/reverb_hall_ir.wav", "hall", makeHallConfig(), 9.0));
    for (const auto& ir : irs) {
        std::cout << "reverb_" << ir.name << "_ir.wav  peak " << jsonNumber(ir.peak, 4)
                  << "  tail(last 1s) " << jsonNumber(ir.tailPeak, 4) << "\n";
    }

    const auto pianoTune = renderPianoTuningProbe(outDir + "/probe_piano_tuning.wav");
    const auto pluckTune = renderPluckTuningProbe(outDir + "/probe_pluck_tuning.wav");
    const auto modalT60 = renderModalT60Probe(outDir + "/probe_modal_t60.wav");
    const auto cleanPath = renderCleanPathProbe(outDir + "/probe_clean_path.wav");
    const auto cleanPathWaveguide = renderWaveguideCleanPathProbe(outDir + "/probe_clean_path_waveguide.wav");
    const auto microtuning = renderMicrotuningProbe(outDir + "/probe_microtuning.wav");
    const TransitionsMeta transitions = renderTransitionsProbe(outDir);
    std::cout << "probes: piano tuning (" << pianoTune.size() << " notes), pluck tuning (" << pluckTune.size()
              << " notes), microtuning (" << microtuning.tables.size() << " tables x "
              << (microtuning.tables.empty() ? 0 : microtuning.tables[0].notes.size())
              << " notes), modal T60 (" << modalT60.size() << " modes), clean path modal (" << cleanPath.size()
              << " frequencies), clean path waveguide (" << cleanPathWaveguide.size()
              << " frequencies), transitions (" << transitions.totalEvents << " events: " << transitions.steals
              << " steals, " << transitions.mutes << " mutes, " << transitions.articulationSwitches
              << " articulation switches, " << transitions.presetLoads << " preset loads; dry/wet engine renders; wet swaps "
              << transitions.wet.presetConfigSwaps << ")\n";

    writeMetaJson(outDir + "/render_meta.json", pianoDemo, modalDemo, cues, irs, pianoTune, pluckTune,
                  modalT60, cleanPath, cleanPathWaveguide, microtuning, transitions);
    std::cout << "wrote " << outDir << "/render_meta.json\n";
    return 0;
}

} // namespace harness
