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
            presetCursor = (presetCursor + 1) % kPresetCount;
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
                EnginePreset endPreset = engine.currentPreset();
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
        << ", \"notes\": " << modalDemo.notes << ", \"reverb\": \"plate\", \"reverbWet\": 0.22}\n";
    out << "  },\n";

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
    out << "    \"method\": \"dual real-engine renders of a phase-continuous 1 kHz diagnostic tone lane (48 kHz PCM16, hard left so width ramps act on it; mono sum amplitude 0.25 = -12.04 dBFS). Same 1,000-event schedule in both: 250 steals via the PolyInstrument allocator with 5 ms complementary ghost fades, 250 mute/unmute cycles (8 ms raised-cosine attenuation, 2 ms hold, 8 ms back in), 250 articulation switches (8 ms ramp between 1.0 and 0.6) and 250 preset loads through PrototypeEngine::applyPreset (10 ms raised-cosine gain/width/wet ramps cycling presets 1 -> 2 -> 0: gains 0.85/1.10/1.00, widths 0.9/1.1/1.0). Dry render: preset copies with reverb disabled (Hall config, wet 0), no config swap. Wet render: unmodified built presets (Room/Plate/Hall, wet 0.16/0.22/0.26), each load swaps the FDN reverb config behind a 5 ms wet fade-out and 5 ms fade-in. End: 100 ms wait after the last event, then 20 ms tone articulation fade, 200 ms tail, silent preset (same reverb config, gain 0) fading 50 ms, then 100 ms silence. Splatter analysis excludes the first 10 ms lead-in.\",\n";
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

    writeMetaJson(outDir + "/render_meta.json", pianoDemo, modalDemo, irs, pianoTune, pluckTune, modalT60,
                  cleanPath, cleanPathWaveguide, microtuning, transitions);
    std::cout << "wrote " << outDir << "/render_meta.json\n";
    return 0;
}

} // namespace harness
