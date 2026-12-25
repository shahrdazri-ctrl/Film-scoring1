#include "harness.h"
#include "sysinfo.h"

#include "core/engine.h"
#include "core/preset.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace proto;
using Clock = std::chrono::steady_clock;

constexpr int kSr = 48000;

uint64_t framesAt(double sampleRate, double seconds) {
    return static_cast<uint64_t>(std::llround(seconds * sampleRate));
}

struct TimedStats {
    double busySeconds = 0.0;       // thread CPU time spent in render
    double wallBusySeconds = 0.0;   // wall time spent in render
    std::vector<double> callbackUs;     // thread CPU time per callback
    std::vector<double> wallCallbackUs; // wall time per callback
    double peak = 0.0;
    size_t nonFinite = 0;
    uint64_t callbacks = 0;
};

double threadCpuNow() {
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0) {
        return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1.0e-9;
    }
#endif
    return -1.0;
}

struct BenchResult {
    std::string name;
    std::string category;
    std::string detail;
    double sampleRate = kSr;
    int bufferSize = 128;
    double audioSeconds = 0.0;
    int voices = 0;
    int instances = 1;
    int activeVoicesAtEnd = 0;
    double cpuPercent = 0.0;
    double realtimeFactor = 0.0;
    uint64_t callbacks = 0;
    uint64_t engineCallbacks = 0;
    uint64_t deadlineMisses = 0;
    double avgCallbackUs = 0.0;
    double p999CallbackUs = 0.0;
    double maxCallbackUs = 0.0;
    double medianCallbackUs = 0.0;
    double wallAvgCallbackUs = 0.0;
    double wallMedianCallbackUs = 0.0;
    double wallP999CallbackUs = 0.0;
    double wallMaxCallbackUs = 0.0;
    double callbackBudgetUs = 0.0;
    uint64_t cpuTimeDeadlineMisses = 0;
    double peak = 0.0;
    bool finite = true;
    uint64_t steals = 0;
    bool hasCpuTarget = false;
    double cpuTargetPercent = 0.0;
};

void warmupEngine(PrototypeEngine& engine, double sampleRate, int buffer, double seconds) {
    std::vector<float> left(static_cast<size_t>(buffer), 0.0f);
    std::vector<float> right(static_cast<size_t>(buffer), 0.0f);
    const uint64_t totalFrames = framesAt(sampleRate, seconds);
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(buffer), totalFrames - pos));
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        engine.renderAdd(left.data(), right.data(), n);
        pos += static_cast<uint64_t>(n);
    }
}

// Times engine.renderAdd for each callback and records the 99.9th percentile
// callback cost. The buffers are zeroed before each callback, matching a host
// handing over an empty output block.
TimedStats timeEngine(PrototypeEngine& engine, double sampleRate, int buffer, double seconds) {
    TimedStats stats;
    std::vector<float> left(static_cast<size_t>(buffer), 0.0f);
    std::vector<float> right(static_cast<size_t>(buffer), 0.0f);
    const uint64_t totalFrames = framesAt(sampleRate, seconds);
    stats.callbackUs.reserve(static_cast<size_t>(totalFrames / static_cast<uint64_t>(buffer) + 2));
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(buffer), totalFrames - pos));
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        const double cpu0 = threadCpuNow();
        const Clock::time_point t0 = Clock::now();
        engine.renderAdd(left.data(), right.data(), n);
        const Clock::time_point t1 = Clock::now();
        const double cpu1 = threadCpuNow();
        const double wallElapsed = std::chrono::duration<double>(t1 - t0).count();
        const double cpuElapsed = (cpu0 >= 0.0 && cpu1 >= cpu0) ? (cpu1 - cpu0) : wallElapsed;
        stats.busySeconds += cpuElapsed;
        stats.wallBusySeconds += wallElapsed;
        stats.callbackUs.push_back(cpuElapsed * 1.0e6);
        stats.wallCallbackUs.push_back(wallElapsed * 1.0e6);
        ++stats.callbacks;
        for (int i = 0; i < n; ++i) {
            const float l = left[static_cast<size_t>(i)];
            const float r = right[static_cast<size_t>(i)];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                ++stats.nonFinite;
            } else {
                stats.peak = std::max(stats.peak, static_cast<double>(std::fabs(l)));
                stats.peak = std::max(stats.peak, static_cast<double>(std::fabs(r)));
            }
        }
        pos += static_cast<uint64_t>(n);
    }
    return stats;
}

void fillStats(BenchResult& result, const TimedStats& stats, double cpuDivisorSeconds) {
    result.callbacks = stats.callbacks;
    result.engineCallbacks = stats.callbacks;
    result.cpuPercent = stats.busySeconds / std::max(1.0e-9, cpuDivisorSeconds) * 100.0;
    result.realtimeFactor = stats.busySeconds / std::max(1.0e-9, cpuDivisorSeconds);
    result.callbackBudgetUs = static_cast<double>(result.bufferSize) / result.sampleRate * 1.0e6;

    const auto summarize = [&](const std::vector<double>& values, double& avg, double& median, double& p999,
                               double& maxUs, uint64_t& misses) {
        double sum = 0.0;
        maxUs = 0.0;
        misses = 0;
        for (double us : values) {
            sum += us;
            maxUs = std::max(maxUs, us);
            if (us > result.callbackBudgetUs) {
                ++misses;
            }
        }
        avg = values.empty() ? 0.0 : sum / static_cast<double>(values.size());
        median = 0.0;
        p999 = 0.0;
        if (!values.empty()) {
            std::vector<double> sorted = values;
            std::sort(sorted.begin(), sorted.end());
            median = sorted[sorted.size() / 2];
            const size_t index = std::min(sorted.size() - 1,
                                          static_cast<size_t>(std::floor(0.999 * static_cast<double>(sorted.size() - 1))));
            p999 = sorted[index];
        }
    };

    summarize(stats.callbackUs, result.avgCallbackUs, result.medianCallbackUs, result.p999CallbackUs,
              result.maxCallbackUs, result.cpuTimeDeadlineMisses);
    summarize(stats.wallCallbackUs, result.wallAvgCallbackUs, result.wallMedianCallbackUs,
              result.wallP999CallbackUs, result.wallMaxCallbackUs, result.deadlineMisses);
    result.peak = stats.peak;
    result.finite = stats.nonFinite == 0;
}

EngineConfig pianoBenchConfig(double sampleRate, int voices, int modes) {
    EngineConfig cfg;
    cfg.sampleRate = sampleRate;
    cfg.pianoVoices = voices;
    cfg.malletVoices = 1;
    cfg.membraneVoices = 1;
    cfg.pluckVoices = 1;
    cfg.reverbEnabled = false;
    cfg.piano.modes = modes;
    cfg.piano.outputLevel = 0.3f;
    return cfg;
}

BenchResult runPianoCase(const std::string& name, double sampleRate, int buffer, int voices, int modes,
                         double timedSeconds, bool hasTarget, double targetPercent) {
    EngineConfig cfg = pianoBenchConfig(sampleRate, voices, modes);
    PrototypeEngine engine(cfg);
    const int span = modes >= 48 ? 37 : 43; // keep all requested modes below Nyquist
    for (int i = 0; i < voices; ++i) {
        engine.scheduleNoteOn(0, kLanePiano, 24 + (i % span), 0.8f);
    }
    warmupEngine(engine, sampleRate, buffer, 0.25);
    const TimedStats stats = timeEngine(engine, sampleRate, buffer, timedSeconds);

    BenchResult result;
    result.name = name;
    result.category = "piano";
    result.sampleRate = sampleRate;
    result.bufferSize = buffer;
    result.audioSeconds = timedSeconds;
    result.voices = voices;
    result.instances = 1;
    result.activeVoicesAtEnd = engine.activeVoiceCount(kLanePiano);
    result.steals = engine.stealCount(kLanePiano);
    result.hasCpuTarget = hasTarget;
    result.cpuTargetPercent = targetPercent;
    fillStats(result, stats, timedSeconds);
    return result;
}

BenchResult runLaneCase(const std::string& name, const std::string& category, int lane, int voices, int buffer,
                        double timedSeconds, double warmupSeconds, int midiStart, int midiSpan) {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 1;
    cfg.malletVoices = 1;
    cfg.membraneVoices = 1;
    cfg.pluckVoices = 1;
    if (lane == kLaneMallet) {
        cfg.malletVoices = voices;
        cfg.mallet = MalletParams{0.62f, 1.2f, 0.42f};
    } else if (lane == kLaneMembrane) {
        cfg.membraneVoices = voices;
        cfg.membrane = MembraneParams{0.9f, 0.6f, 0.03f, 0.45f, 0.6f};
    } else if (lane == kLanePluck) {
        cfg.pluckVoices = voices;
        cfg.pluck = PluckedStringParams{0.55f, 0.21f, 1.0f, 0.42f};
    }
    cfg.reverbEnabled = false;
    PrototypeEngine engine(cfg);
    for (int i = 0; i < voices; ++i) {
        engine.scheduleNoteOn(0, lane, midiStart + (i % midiSpan), 0.8f);
    }
    warmupEngine(engine, kSr, buffer, warmupSeconds);
    const TimedStats stats = timeEngine(engine, kSr, buffer, timedSeconds);

    BenchResult result;
    result.name = name;
    result.category = category;
    result.sampleRate = kSr;
    result.bufferSize = buffer;
    result.audioSeconds = timedSeconds;
    result.voices = voices;
    result.instances = 1;
    result.activeVoicesAtEnd = engine.activeVoiceCount(lane);
    result.steals = engine.stealCount(lane);
    fillStats(result, stats, timedSeconds);
    return result;
}

BenchResult runWholeInstanceCase(const std::string& name, int pianoVoices, int percVoices, int buffer,
                                 double timedSeconds, bool hasTarget, double targetPercent) {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = pianoVoices;
    cfg.malletVoices = percVoices;
    cfg.membraneVoices = percVoices;
    cfg.pluckVoices = percVoices;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.26f;
    cfg.reverb = makeHallConfig();
    PrototypeEngine engine(cfg);
    for (int i = 0; i < pianoVoices; ++i) {
        engine.scheduleNoteOn(0, kLanePiano, 24 + (i % 43), 0.8f);
    }
    for (int i = 0; i < percVoices; ++i) {
        engine.scheduleNoteOn(0, kLaneMallet, 48 + (i % 16), 0.75f);
        engine.scheduleNoteOn(0, kLaneMembrane, 36 + (i % 16), 0.8f);
        engine.scheduleNoteOn(0, kLanePluck, 43 + (i % 16), 0.75f);
    }
    warmupEngine(engine, kSr, buffer, 0.15);
    const TimedStats stats = timeEngine(engine, kSr, buffer, timedSeconds);

    BenchResult result;
    result.name = name;
    result.category = "whole";
    result.sampleRate = kSr;
    result.bufferSize = buffer;
    result.audioSeconds = timedSeconds;
    result.voices = pianoVoices + 3 * percVoices;
    result.instances = 1;
    result.activeVoicesAtEnd = engine.activeVoiceCount(kLanePiano) + engine.activeVoiceCount(kLaneMallet) +
                               engine.activeVoiceCount(kLaneMembrane) + engine.activeVoiceCount(kLanePluck);
    result.steals = engine.stealCount(kLanePiano) + engine.stealCount(kLaneMallet) +
                    engine.stealCount(kLaneMembrane) + engine.stealCount(kLanePluck);
    result.hasCpuTarget = hasTarget;
    result.cpuTargetPercent = targetPercent;
    fillStats(result, stats, timedSeconds);
    return result;
}

BenchResult runCinematicCase(const std::string& name, int presetIndex, int voices, int buffer,
                             double timedSeconds) {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    PrototypeEngine engine(cfg);
    engine.applyPreset(makePreset(presetIndex));
    for (int i = 0; i < voices; ++i) {
        engine.scheduleNoteOn(0, kLanePiano, 36 + (i % 24), 0.8f);
    }
    warmupEngine(engine, kSr, buffer, 0.15);
    const TimedStats stats = timeEngine(engine, kSr, buffer, timedSeconds);

    BenchResult result;
    result.name = name;
    result.category = "cinematic";
    result.detail = std::string("1 x preset ") + std::to_string(presetIndex) + " " + presetName(presetIndex) +
                    "; cinematic voice + shared master chain";
    result.sampleRate = kSr;
    result.bufferSize = buffer;
    result.audioSeconds = timedSeconds;
    result.voices = voices;
    result.instances = 1;
    result.activeVoicesAtEnd = engine.activeVoiceCount(kLanePiano) + engine.activeVoiceCount(kLaneMallet) +
                               engine.activeVoiceCount(kLaneMembrane) + engine.activeVoiceCount(kLanePluck);
    result.steals = engine.stealCount(kLanePiano) + engine.stealCount(kLaneMallet) +
                    engine.stealCount(kLaneMembrane) + engine.stealCount(kLanePluck);
    result.hasCpuTarget = false;
    result.cpuTargetPercent = 0.0;
    fillStats(result, stats, timedSeconds);
    return result;
}

BenchResult runReverbCase(const std::string& name, const ReverbConfig& reverbConfig, double sampleRate,
                          int buffer, double timedSeconds, bool hasTarget, double targetPercent) {
    std::vector<float> inputL(1024, 0.0f);
    std::vector<float> inputR(1024, 0.0f);
    SplitMix64 rng(0xFD1166ULL);
    for (int i = 0; i < 1024; ++i) {
        inputL[static_cast<size_t>(i)] = 0.2f * rng.bipolar();
        inputR[static_cast<size_t>(i)] = 0.2f * rng.bipolar();
    }

    FdnReverb16 reverb;
    reverb.prepare(sampleRate);
    reverb.setConfig(reverbConfig);

    std::vector<float> wetL(static_cast<size_t>(buffer), 0.0f);
    std::vector<float> wetR(static_cast<size_t>(buffer), 0.0f);

    auto process = [&](int n, size_t offset, double& wallElapsed) -> double {
        std::fill(wetL.begin(), wetL.end(), 0.0f);
        std::fill(wetR.begin(), wetR.end(), 0.0f);
        const double cpu0 = threadCpuNow();
        const Clock::time_point t0 = Clock::now();
        reverb.addSamples(inputL.data() + offset, inputR.data() + offset, wetL.data(), wetR.data(), n);
        const Clock::time_point t1 = Clock::now();
        const double cpu1 = threadCpuNow();
        wallElapsed = std::chrono::duration<double>(t1 - t0).count();
        return (cpu0 >= 0.0 && cpu1 >= cpu0) ? (cpu1 - cpu0) : wallElapsed;
    };

    // Warm-up.
    uint64_t warmFrames = framesAt(sampleRate, 1.0);
    for (uint64_t pos = 0; pos < warmFrames; pos += static_cast<uint64_t>(buffer)) {
        const int n = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(buffer), warmFrames - pos));
        const size_t offset = static_cast<size_t>((pos / static_cast<uint64_t>(buffer)) * 128ULL) % 768ULL;
        double warmWall = 0.0;
        process(n, offset, warmWall);
    }
    reverb.reset();

    TimedStats stats;
    const uint64_t totalFrames = framesAt(sampleRate, timedSeconds);
    uint64_t pos = 0;
    uint64_t blockIndex = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(buffer), totalFrames - pos));
        const size_t offset = static_cast<size_t>((blockIndex * 128ULL) % 768ULL);
        double wallElapsed = 0.0;
        const double cpuElapsed = process(n, offset, wallElapsed);
        ++blockIndex;
        stats.busySeconds += cpuElapsed;
        stats.wallBusySeconds += wallElapsed;
        stats.callbackUs.push_back(cpuElapsed * 1.0e6);
        stats.wallCallbackUs.push_back(wallElapsed * 1.0e6);
        ++stats.callbacks;
        for (int i = 0; i < n; ++i) {
            const float l = wetL[static_cast<size_t>(i)];
            const float r = wetR[static_cast<size_t>(i)];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                ++stats.nonFinite;
            } else {
                stats.peak = std::max(stats.peak, static_cast<double>(std::fabs(l)));
                stats.peak = std::max(stats.peak, static_cast<double>(std::fabs(r)));
            }
        }
        pos += static_cast<uint64_t>(n);
    }

    BenchResult result;
    result.name = name;
    result.category = "reverb";
    result.sampleRate = sampleRate;
    result.bufferSize = buffer;
    result.audioSeconds = timedSeconds;
    result.voices = 16; // conceptual delay lines
    result.instances = 1;
    result.hasCpuTarget = hasTarget;
    result.cpuTargetPercent = targetPercent;
    fillStats(result, stats, timedSeconds);
    result.finite = result.finite && reverb.isStateFinite();
    return result;
}

struct TwentyConfig {
    std::string name;
    int pianoVoices = 24;
    int percVoices = 6;
    int pianoModes = 24;
    bool hasCpuTarget = true;
    std::string detail;
    int cinematicPreset = -1; // >= 7 selects a cinematic preset on lane 0
};

// One 20-instance scenario: all 20 engines process the same 0.8 s audio window
// inside each simulated 256-frame host callback. Output buffers are pre-zeroed
// per engine once before timing; renderAdd sums its contribution into existing
// destination contents without depending on them, so host-buffer clearing is
// not billed as plugin CPU time.
BenchResult runTwentyInstancesCase(const TwentyConfig& c) {
    constexpr int kInstances = 20;
    const int pianoVoices = c.pianoVoices;
    const int percVoices = c.percVoices;
    constexpr int kBuffer = 256;
    constexpr double kTimedSeconds = 0.8;
    constexpr double kWarmupSeconds = 0.15;

    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = pianoVoices;
    cfg.malletVoices = percVoices;
    cfg.membraneVoices = percVoices;
    cfg.pluckVoices = percVoices;
    cfg.piano.modes = c.pianoModes;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.24f;
    cfg.reverb = makeHallConfig();

    std::vector<std::unique_ptr<PrototypeEngine>> engines;
    engines.reserve(kInstances);
    for (int n = 0; n < kInstances; ++n) {
        if (c.cinematicPreset >= 0) {
            EngineConfig cinematicCfg;
            cinematicCfg.sampleRate = kSr;
            engines.push_back(std::make_unique<PrototypeEngine>(cinematicCfg));
            PrototypeEngine& engine = *engines.back();
            engine.applyPreset(makePreset(c.cinematicPreset));
            for (int i = 0; i < pianoVoices; ++i) {
                engine.scheduleNoteOn(0, kLanePiano, 36 + (i % 24), 0.8f);
            }
            warmupEngine(engine, kSr, kBuffer, kWarmupSeconds);
            continue;
        }
        engines.push_back(std::make_unique<PrototypeEngine>(cfg));
        PrototypeEngine& engine = *engines.back();
        for (int i = 0; i < pianoVoices; ++i) {
            engine.scheduleNoteOn(0, kLanePiano, 24 + (i % 32), 0.8f);
        }
        for (int i = 0; i < percVoices; ++i) {
            engine.scheduleNoteOn(0, kLaneMallet, 52 + (i % 8), 0.75f);
            engine.scheduleNoteOn(0, kLaneMembrane, 36 + (i % 8), 0.8f);
            engine.scheduleNoteOn(0, kLanePluck, 43 + (i % 8), 0.75f);
        }
        warmupEngine(engine, kSr, kBuffer, kWarmupSeconds);
    }

    TimedStats total;
    std::vector<std::vector<float>> outL(static_cast<size_t>(kInstances), std::vector<float>(kBuffer, 0.0f));
    std::vector<std::vector<float>> outR(static_cast<size_t>(kInstances), std::vector<float>(kBuffer, 0.0f));
    const uint64_t totalFrames = framesAt(kSr, kTimedSeconds);
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(std::max<uint64_t>(0, totalFrames - pos),
                                                          static_cast<uint64_t>(kBuffer)));
        const double cpu0 = threadCpuNow();
        const Clock::time_point t0 = Clock::now();
        for (size_t idx = 0; idx < engines.size(); ++idx) {
            engines[idx]->renderAdd(outL[idx].data(), outR[idx].data(), n);
        }
        const Clock::time_point t1 = Clock::now();
        const double cpu1 = threadCpuNow();
        const double wallElapsed = std::chrono::duration<double>(t1 - t0).count();
        const double cpuElapsed = (cpu0 >= 0.0 && cpu1 >= cpu0) ? (cpu1 - cpu0) : wallElapsed;
        total.busySeconds += cpuElapsed;
        total.wallBusySeconds += wallElapsed;
        total.callbackUs.push_back(cpuElapsed * 1.0e6);
        total.wallCallbackUs.push_back(wallElapsed * 1.0e6);
        ++total.callbacks;
        pos += static_cast<uint64_t>(n);
    }
    // Scan finite output and peak with one extra block per engine after the
    // timed loop, so the scan does not inflate the measured host-block cost.
    std::vector<float> l(static_cast<size_t>(kBuffer), 0.0f);
    std::vector<float> r(static_cast<size_t>(kBuffer), 0.0f);
    for (auto& enginePtr : engines) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        enginePtr->renderAdd(l.data(), r.data(), kBuffer);
        for (int i = 0; i < kBuffer; ++i) {
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
                ++total.nonFinite;
            } else {
                total.peak = std::max(total.peak, static_cast<double>(std::max(std::fabs(l[i]), std::fabs(r[i]))));
            }
        }
    }
    for (int idx = 0; idx < kInstances; ++idx) {
        for (int i = 0; i < kBuffer; ++i) {
            if (!std::isfinite(outL[static_cast<size_t>(idx)][static_cast<size_t>(i)]) ||
                !std::isfinite(outR[static_cast<size_t>(idx)][static_cast<size_t>(i)])) {
                ++total.nonFinite;
            }
        }
    }

    BenchResult result;
    result.name = c.name;
    result.category = "instances";
    result.detail = c.detail;
    result.sampleRate = kSr;
    result.bufferSize = kBuffer;
    result.audioSeconds = kTimedSeconds;
    result.voices = pianoVoices + 3 * percVoices; // per instance
    result.instances = kInstances;
    result.steals = 0;
    result.hasCpuTarget = c.hasCpuTarget;
    result.cpuTargetPercent = c.hasCpuTarget ? 100.0 : 0.0; // one core in real time: RTF <= 1.0
    for (const auto& enginePtr : engines) {
        result.activeVoicesAtEnd += enginePtr->activeVoiceCount(kLanePiano) + enginePtr->activeVoiceCount(kLaneMallet) +
                                    enginePtr->activeVoiceCount(kLaneMembrane) + enginePtr->activeVoiceCount(kLanePluck);
        result.steals += enginePtr->stealCount(kLanePiano) + enginePtr->stealCount(kLaneMallet) +
                         enginePtr->stealCount(kLaneMembrane) + enginePtr->stealCount(kLanePluck);
    }
    // All 20 engines process the same timed audio window concurrently in a
    // real session, so CPU% of one core = total busy time / window * 100.
    fillStats(result, total, kTimedSeconds);
    result.engineCallbacks = total.callbacks * kInstances;
    return result;
}

// ---------------------------------------------------------------------------
// Profile command: lane breakdown, interleaved-vs-pooled comparison and
// committed-footprint measurement for the 20-instance case.
// ---------------------------------------------------------------------------

struct ProfileStats {
    double cpuPercent = 0.0;
    double realtimeFactor = 0.0;
    double medianCallbackUs = 0.0;
    double p999CallbackUs = 0.0;
    double maxCallbackUs = 0.0;
    double callbackBudgetUs = 0.0;
    uint64_t cpuTimeDeadlineMisses = 0;
    uint64_t callbacks = 0;
    uint64_t engineCallbacks = 0;
    uint64_t steals = 0;
    int activeVoicesAtEnd = 0;
    double peak = 0.0;
    bool finite = true;
};

void summarizeProfile(ProfileStats& result, const std::vector<double>& callbackUs, double timedSeconds,
                      uint64_t engineCallbacks) {
    result.callbackBudgetUs = 256.0 / kSr * 1.0e6;
    result.engineCallbacks = engineCallbacks;
    result.callbacks = callbackUs.size();
    double busySeconds = 0.0;
    result.maxCallbackUs = 0.0;
    for (double us : callbackUs) {
        busySeconds += us * 1.0e-6;
        result.maxCallbackUs = std::max(result.maxCallbackUs, us);
        if (us > result.callbackBudgetUs) {
            ++result.cpuTimeDeadlineMisses;
        }
    }
    result.realtimeFactor = busySeconds / std::max(1.0e-9, timedSeconds);
    result.cpuPercent = result.realtimeFactor * 100.0;
    if (!callbackUs.empty()) {
        std::vector<double> sorted = callbackUs;
        std::sort(sorted.begin(), sorted.end());
        result.medianCallbackUs = sorted[sorted.size() / 2];
        const size_t index = std::min(sorted.size() - 1,
                                      static_cast<size_t>(std::floor(0.999 * static_cast<double>(sorted.size() - 1))));
        result.p999CallbackUs = sorted[index];
    }
}

// activeLane: -1 = all lanes + Hall, 0..3 = one lane only (dry),
// 4 = Hall reverb only with silent lanes.
std::vector<std::unique_ptr<PrototypeEngine>> makeProfileEngines(const TwentyConfig& c, int activeLane) {
    constexpr int kInstances = 20;
    constexpr int kBuffer = 256;
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = c.pianoVoices;
    cfg.malletVoices = c.percVoices;
    cfg.membraneVoices = c.percVoices;
    cfg.pluckVoices = c.percVoices;
    cfg.piano.modes = c.pianoModes;
    cfg.reverbEnabled = activeLane == -1 || activeLane == 4;
    cfg.reverbWet = 0.24f;
    cfg.reverb = makeHallConfig();

    std::vector<std::unique_ptr<PrototypeEngine>> engines;
    engines.reserve(kInstances);
    for (int n = 0; n < kInstances; ++n) {
        if (c.cinematicPreset >= 0) {
            EngineConfig cinematicCfg;
            cinematicCfg.sampleRate = kSr;
            engines.push_back(std::make_unique<PrototypeEngine>(cinematicCfg));
            PrototypeEngine& engine = *engines.back();
            engine.applyPreset(makePreset(c.cinematicPreset));
            for (int i = 0; i < c.pianoVoices; ++i) {
                engine.scheduleNoteOn(0, kLanePiano, 36 + (i % 24), 0.8f);
            }
            warmupEngine(engine, kSr, kBuffer, 0.15);
            continue;
        }
        engines.push_back(std::make_unique<PrototypeEngine>(cfg));
        PrototypeEngine& engine = *engines.back();
        if (activeLane == -1 || activeLane == 0) {
            for (int i = 0; i < c.pianoVoices; ++i) {
                engine.scheduleNoteOn(0, kLanePiano, 24 + (i % 32), 0.8f);
            }
        }
        if (activeLane == -1 || activeLane == 1) {
            for (int i = 0; i < c.percVoices; ++i) {
                engine.scheduleNoteOn(0, kLaneMallet, 52 + (i % 8), 0.75f);
            }
        }
        if (activeLane == -1 || activeLane == 2) {
            for (int i = 0; i < c.percVoices; ++i) {
                engine.scheduleNoteOn(0, kLaneMembrane, 36 + (i % 8), 0.8f);
            }
        }
        if (activeLane == -1 || activeLane == 3) {
            for (int i = 0; i < c.percVoices; ++i) {
                engine.scheduleNoteOn(0, kLanePluck, 43 + (i % 8), 0.75f);
            }
        }
        warmupEngine(engine, kSr, kBuffer, 0.15);
    }
    return engines;
}

ProfileStats profileInterleaved(std::vector<std::unique_ptr<PrototypeEngine>>& engines, double timedSeconds) {
    constexpr int kBuffer = 256;
    const size_t instanceCount = engines.size();
    std::vector<std::vector<float>> outL(instanceCount, std::vector<float>(kBuffer, 0.0f));
    std::vector<std::vector<float>> outR(instanceCount, std::vector<float>(kBuffer, 0.0f));
    std::vector<double> callbackUs;
    callbackUs.reserve(static_cast<size_t>(framesAt(kSr, timedSeconds) / kBuffer + 2));
    const uint64_t totalFrames = framesAt(kSr, timedSeconds);
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(totalFrames - pos, static_cast<uint64_t>(kBuffer)));
        const double cpu0 = threadCpuNow();
        const Clock::time_point t0 = Clock::now();
        for (size_t idx = 0; idx < engines.size(); ++idx) {
            engines[idx]->renderAdd(outL[idx].data(), outR[idx].data(), n);
        }
        const Clock::time_point t1 = Clock::now();
        const double cpu1 = threadCpuNow();
        const double wallElapsed = std::chrono::duration<double>(t1 - t0).count();
        callbackUs.push_back(((cpu0 >= 0.0 && cpu1 >= cpu0) ? (cpu1 - cpu0) : wallElapsed) * 1.0e6);
        pos += static_cast<uint64_t>(n);
    }

    ProfileStats stats;
    std::vector<float> l(static_cast<size_t>(kBuffer), 0.0f);
    std::vector<float> r(static_cast<size_t>(kBuffer), 0.0f);
    for (auto& engine : engines) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine->renderAdd(l.data(), r.data(), kBuffer);
        for (int i = 0; i < kBuffer; ++i) {
            if (!std::isfinite(l[static_cast<size_t>(i)]) || !std::isfinite(r[static_cast<size_t>(i)])) {
                stats.finite = false;
            } else {
                stats.peak = std::max(stats.peak, static_cast<double>(std::max(std::fabs(l[static_cast<size_t>(i)]),
                                                                              std::fabs(r[static_cast<size_t>(i)]))));
            }
        }
        stats.activeVoicesAtEnd += engine->activeVoiceCount(kLanePiano) + engine->activeVoiceCount(kLaneMallet) +
                                   engine->activeVoiceCount(kLaneMembrane) + engine->activeVoiceCount(kLanePluck);
        stats.steals += engine->stealCount(kLanePiano) + engine->stealCount(kLaneMallet) +
                        engine->stealCount(kLaneMembrane) + engine->stealCount(kLanePluck);
    }
    for (size_t idx = 0; idx < instanceCount; ++idx) {
        for (int i = 0; i < kBuffer; ++i) {
            if (!std::isfinite(outL[idx][static_cast<size_t>(i)]) || !std::isfinite(outR[idx][static_cast<size_t>(i)])) {
                stats.finite = false;
            }
        }
    }
    summarizeProfile(stats, callbackUs, timedSeconds, static_cast<uint64_t>(callbackUs.size()) * instanceCount);
    return stats;
}

// Pooled comparison: each engine renders its own 0.8 s window back-to-back,
// like the older pooled per-instance timing. CPU% uses the same 0.8 s session
// denominator so it compares directly with the interleaved result.
ProfileStats profilePooled(std::vector<std::unique_ptr<PrototypeEngine>>& engines, double timedSeconds) {
    constexpr int kBuffer = 256;
    std::vector<float> l(static_cast<size_t>(kBuffer), 0.0f);
    std::vector<float> r(static_cast<size_t>(kBuffer), 0.0f);
    std::vector<double> callbackUs;
    const uint64_t totalFrames = framesAt(kSr, timedSeconds);
    ProfileStats stats;
    uint64_t engineCallbacks = 0;
    for (auto& engine : engines) {
        uint64_t pos = 0;
        while (pos < totalFrames) {
            const int n = static_cast<int>(std::min<uint64_t>(totalFrames - pos, static_cast<uint64_t>(kBuffer)));
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            const double cpu0 = threadCpuNow();
            const Clock::time_point t0 = Clock::now();
            engine->renderAdd(l.data(), r.data(), n);
            const Clock::time_point t1 = Clock::now();
            const double cpu1 = threadCpuNow();
            const double wallElapsed = std::chrono::duration<double>(t1 - t0).count();
            callbackUs.push_back(((cpu0 >= 0.0 && cpu1 >= cpu0) ? (cpu1 - cpu0) : wallElapsed) * 1.0e6);
            for (int i = 0; i < n; ++i) {
                if (!std::isfinite(l[static_cast<size_t>(i)]) || !std::isfinite(r[static_cast<size_t>(i)])) {
                    stats.finite = false;
                } else {
                    stats.peak = std::max(stats.peak, static_cast<double>(std::max(std::fabs(l[static_cast<size_t>(i)]),
                                                                                  std::fabs(r[static_cast<size_t>(i)]))));
                }
            }
            ++engineCallbacks;
            pos += static_cast<uint64_t>(n);
        }
        stats.activeVoicesAtEnd += engine->activeVoiceCount(kLanePiano) + engine->activeVoiceCount(kLaneMallet) +
                                   engine->activeVoiceCount(kLaneMembrane) + engine->activeVoiceCount(kLanePluck);
        stats.steals += engine->stealCount(kLanePiano) + engine->stealCount(kLaneMallet) +
                        engine->stealCount(kLaneMembrane) + engine->stealCount(kLanePluck);
    }
    summarizeProfile(stats, callbackUs, timedSeconds, engineCallbacks);
    return stats;
}

} // namespace

namespace harness {

int runBench(const std::string& outFile) {
    std::cout << "Running CPU benchmarks...\n";

    const double rssBefore = currentRssMb();
    double rssAfterIdle = 0.0;
    double configSwitchMs = 0.0;
    double presetLoadMeanMs = 0.0;
    double presetLoadMaxMs = 0.0;
    int presetLoadCount = 0;
    const double presetLoadLimitMs = 100.0;
    {
        EngineConfig idleCfg; // default full prototype configuration
        PrototypeEngine idle(idleCfg);
        rssAfterIdle = currentRssMb();

        // Informational: time a direct reverb config + timbre swap (no preset
        // ramps). Real preset loads are timed separately below.
        const ReverbConfig configs[3] = {makeRoomConfig(), makePlateConfig(), makeHallConfig()};
        const Clock::time_point t0 = Clock::now();
        const int kSwitches = 90;
        for (int i = 0; i < kSwitches; ++i) {
            idle.setReverb(configs[static_cast<size_t>(i % 3)], true, 0.25f);
        }
        const Clock::time_point t1 = Clock::now();
        configSwitchMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / kSwitches;

        // Real preset loads: time the control-thread applyPreset call across
        // all factory presets. The audible gain/wet/reverb crossfade
        // completes over about 10 ms of rendering after the call returns.
        constexpr int kPresetLoads = 300;
        double totalMs = 0.0;
        for (int i = 0; i < kPresetLoads; ++i) {
            const EnginePreset preset = makePreset(i % kPresetCount);
            const Clock::time_point p0 = Clock::now();
            idle.applyPreset(preset);
            const Clock::time_point p1 = Clock::now();
            const double ms = std::chrono::duration<double, std::milli>(p1 - p0).count();
            totalMs += ms;
            presetLoadMaxMs = std::max(presetLoadMaxMs, ms);
        }
        presetLoadCount = kPresetLoads;
        presetLoadMeanMs = totalMs / static_cast<double>(kPresetLoads);
    }

    std::vector<BenchResult> results;
    // Felt piano (dry) — primary CPU gate scenarios.
    results.push_back(runPianoCase("piano64_32m_48k_b128", 48000.0, 128, 64, 32, 2.0, true, 35.0));
    results.push_back(runPianoCase("piano96_32m_48k_b128", 48000.0, 128, 96, 32, 2.0, true, 45.0));
    results.push_back(runPianoCase("piano64_48m_48k_b128", 48000.0, 128, 64, 48, 2.0, true, 45.0));
    // Buffer sweep at 48 kHz.
    results.push_back(runPianoCase("piano64_32m_48k_b64", 48000.0, 64, 64, 32, 2.0, false, 0.0));
    results.push_back(runPianoCase("piano64_32m_48k_b256", 48000.0, 256, 64, 32, 2.0, false, 0.0));
    results.push_back(runPianoCase("piano64_32m_48k_b512", 48000.0, 512, 64, 32, 2.0, false, 0.0));
    // Sample-rate sweep at 128 samples.
    results.push_back(runPianoCase("piano64_32m_44k1_b128", 44100.0, 128, 64, 32, 1.5, false, 0.0));
    results.push_back(runPianoCase("piano64_32m_96k_b128", 96000.0, 128, 64, 32, 1.5, false, 0.0));
    results.push_back(runPianoCase("piano64_32m_192k_b128", 192000.0, 128, 64, 32, 1.5, false, 0.0));

    // Reverb bus (wet only, pure FDN).
    results.push_back(runReverbCase("reverb_hall_48k_b128", makeHallConfig(), 48000.0, 128, 6.0, true, 10.0));
    results.push_back(runReverbCase("reverb_room_48k_b128", makeRoomConfig(), 48000.0, 128, 6.0, false, 0.0));
    results.push_back(runReverbCase("reverb_plate_48k_b128", makePlateConfig(), 48000.0, 128, 6.0, false, 0.0));
    results.push_back(runReverbCase("reverb_hall_96k_b128", makeHallConfig(), 96000.0, 128, 4.0, false, 0.0));

    // Modal percussion / plucked core.
    results.push_back(runLaneCase("mallet32_48k_b128", "mallet", kLaneMallet, 32, 128, 1.0, 0.15, 43, 24));
    results.push_back(runLaneCase("membrane32_48k_b128", "membrane", kLaneMembrane, 32, 128, 0.9, 0.12, 36, 24));
    results.push_back(runLaneCase("pluck24_48k_b128", "pluck", kLanePluck, 24, 128, 2.0, 0.2, 36, 24));
    results.back().hasCpuTarget = true;
    results.back().cpuTargetPercent = 30.0;
    results.push_back(runLaneCase("pluck32_48k_b128", "pluck", kLanePluck, 32, 128, 2.0, 0.2, 36, 24));

    // Whole-instance prototype subset (all built lanes + Hall reverb).
    results.push_back(runWholeInstanceCase("whole_subset_64p16p_b128", 64, 16, 128, 1.5, true, 60.0));
    results.push_back(runWholeInstanceCase("whole_subset_96p16p_b128", 96, 16, 128, 1.5, true, 60.0));

    // Cinematic presets 7-11: procedural voice + shared master chain. The
    // sustained Drone preset carries the 16-voice single-instance row and the
    // 20-instance host-block row; all five presets get an 8-voice row.
    const char* cinematicSlugs[5] = {"black_tide", "suspended_floor", "ascent_engine", "passing_front", "monolith_fall"};
    for (int offset = 0; offset < 5; ++offset) {
        const int presetIndex = 7 + offset;
        results.push_back(runCinematicCase(std::string("cinematic_") + cinematicSlugs[offset] + "_8v_b128",
                                           presetIndex, 8, 128, 2.0));
    }
    results.push_back(runCinematicCase("cinematic_black_tide_16v_b128", 7, 16, 128, 2.0));

    // 20 instances at 256 samples: a realistic dense-cue preset per instance
    // (42 voices) is the target; the former 56-voice fleet stays as a stress
    // comparison row (informational).
    const TwentyConfig targetTwenty{
        "twenty_instances_b256", 24, 6, 24, true,
        "20 x (24 piano @ 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall); 42 voices/instance, 840 active voices"};
    const TwentyConfig stressTwenty{
        "twenty_instances_56v_stress_b256", 32, 8, 32, false,
        "Stress comparison: 20 x (32 piano @ 32 modes + 8 mallet + 8 membrane + 8 pluck + Hall); 56 voices/instance, 1120 active voices"};
    const TwentyConfig cinematicTwenty{
        "cinematic_twenty_instances_b256", 16, 0, 24, false,
        "20 x preset 7 Black Tide (Drone), 16 held voices/instance through the cinematic voice and shared master chain; 320 active voices", 7};
    results.push_back(runTwentyInstancesCase(targetTwenty));
    results.push_back(runTwentyInstancesCase(stressTwenty));
    results.push_back(runTwentyInstancesCase(cinematicTwenty));

    std::error_code ec;
    const std::filesystem::path path(outFile);
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(outFile);
    if (!out) {
        std::cerr << "Cannot write " << outFile << "\n";
        return 1;
    }
    out << "{\n";
    out << "  \"environment\": {\"hardwareThreads\": " << std::thread::hardware_concurrency()
#ifdef FILM_PROTOTYPE_NATIVE_BUILD
        << ", \"nativeMarch\": true"
#else
        << ", \"nativeMarch\": false"
#endif
#ifdef NDEBUG
        << ", \"buildType\": \"Release\""
#else
        << ", \"buildType\": \"NonRelease\""
#endif
        << "},\n";
    out << "  \"memoryAndConfig\": {\"rssBeforeEngineMb\": " << jsonNumber(rssBefore, 6)
        << ", \"rssAfterIdleEngineMb\": " << jsonNumber(rssAfterIdle, 6)
        << ", \"idleEngineDeltaMb\": " << jsonNumber(rssAfterIdle - rssBefore, 6)
        << ", \"configSwitchMeanMs\": " << jsonNumber(configSwitchMs, 6)
        << ", \"presetLoadMeanMs\": " << jsonNumber(presetLoadMeanMs, 6)
        << ", \"presetLoadMaxMs\": " << jsonNumber(presetLoadMaxMs, 6)
        << ", \"presetLoadCount\": " << presetLoadCount
        << ", \"presetLoadLimitMs\": " << jsonNumber(presetLoadLimitMs, 1) << "},\n";

    out << "  \"benchmarks\": [\n";
    for (size_t i = 0; i < results.size(); ++i) {
        const BenchResult& r = results[i];
        out << "    {\"name\": " << jsonString(r.name) << ", \"category\": " << jsonString(r.category)
            << ", \"detail\": " << jsonString(r.detail)
            << ", \"sampleRate\": " << jsonNumber(r.sampleRate)
            << ", \"bufferSize\": " << r.bufferSize
            << ", \"audioSeconds\": " << jsonNumber(r.audioSeconds)
            << ", \"voices\": " << r.voices
            << ", \"instances\": " << r.instances
            << ", \"activeVoicesAtEnd\": " << r.activeVoicesAtEnd
            << ", \"cpuPercent\": " << jsonNumber(r.cpuPercent, 4)
            << ", \"realtimeFactor\": " << jsonNumber(r.realtimeFactor, 5)
            << ", \"callbacks\": " << r.callbacks
            << ", \"engineCallbacks\": " << r.engineCallbacks
            << ", \"deadlineMisses\": " << r.deadlineMisses
            << ", \"avgCallbackUs\": " << jsonNumber(r.avgCallbackUs, 4)
            << ", \"medianCallbackUs\": " << jsonNumber(r.medianCallbackUs, 4)
            << ", \"p999CallbackUs\": " << jsonNumber(r.p999CallbackUs, 4)
            << ", \"maxCallbackUs\": " << jsonNumber(r.maxCallbackUs, 4)
            << ", \"wallAvgCallbackUs\": " << jsonNumber(r.wallAvgCallbackUs, 4)
            << ", \"wallMedianCallbackUs\": " << jsonNumber(r.wallMedianCallbackUs, 4)
            << ", \"wallP999CallbackUs\": " << jsonNumber(r.wallP999CallbackUs, 4)
            << ", \"wallMaxCallbackUs\": " << jsonNumber(r.wallMaxCallbackUs, 4)
            << ", \"cpuTimeDeadlineMisses\": " << r.cpuTimeDeadlineMisses
            << ", \"callbackBudgetUs\": " << jsonNumber(r.callbackBudgetUs, 4)
            << ", \"peak\": " << jsonNumber(r.peak, 5)
            << ", \"finite\": " << jsonBool(r.finite)
            << ", \"steals\": " << r.steals
            << ", \"hasCpuTarget\": " << jsonBool(r.hasCpuTarget)
            << ", \"cpuTargetPercent\": " << jsonNumber(r.cpuTargetPercent, 4) << "}"
            << (i + 1 < results.size() ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    out.close();

    for (const auto& r : results) {
        std::cout << "  " << r.name << ": cpu " << jsonNumber(r.cpuPercent, 2) << "%  cpu-median "
                  << jsonNumber(r.medianCallbackUs, 1) << " us  cpu-p99.9 "
                  << jsonNumber(r.p999CallbackUs, 1) << " us  wall-p99.9 " << jsonNumber(r.wallP999CallbackUs, 1)
                  << " us (budget " << jsonNumber(r.callbackBudgetUs, 1) << " us)  cpu-misses "
                  << r.cpuTimeDeadlineMisses << "  wall-misses " << r.deadlineMisses << "  rtf "
                  << jsonNumber(r.realtimeFactor, 3) << "  active " << r.activeVoicesAtEnd << "\n";
    }
    std::cout << "Idle process RSS after engine: " << jsonNumber(rssAfterIdle, 2) << " MB (engine delta "
              << jsonNumber(rssAfterIdle - rssBefore, 2) << " MB)\n";
    std::cout << "Preset load: mean " << jsonNumber(presetLoadMeanMs, 4) << " ms, max "
              << jsonNumber(presetLoadMaxMs, 4) << " ms (" << presetLoadCount << " loads, limit "
              << jsonNumber(presetLoadLimitMs, 1) << " ms)\n";
    std::cout << "Wrote " << outFile << "\n";
    return 0;
}

int runProfile(const std::string& outFile) {
    std::cout << "Profiling 20-instance host-block workload...\n";
    const TwentyConfig target{
        "twenty_instances_b256", 24, 6, 24, true,
        "20 x (24 piano @ 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall); 42 voices/instance, 840 active voices"};
    const TwentyConfig stress{
        "twenty_instances_56v_stress_b256", 32, 8, 32, false,
        "Stress comparison: 20 x (32 piano @ 32 modes + 8 mallet + 8 membrane + 8 pluck + Hall); 56 voices/instance, 1120 active voices"};
    constexpr double kTimedSeconds = 0.8;

    struct Scenario {
        std::string name;
        std::string mode;
        TwentyConfig config;
        int activeLane = -1;
        ProfileStats stats;
        std::vector<double> cpuPercentRuns;
    };
    std::vector<Scenario> scenarios;
    auto addScenario = [&](const std::string& name, const std::string& mode, const TwentyConfig& cfg, int activeLane) {
        // Three fresh repetitions reduce shared-VM jitter; the middle-CPU run
        // supplies the callback statistics, and all three CPU values are kept.
        std::vector<ProfileStats> runs;
        for (int rep = 0; rep < 3; ++rep) {
            auto engines = makeProfileEngines(cfg, activeLane);
            runs.push_back(mode == "pooled" ? profilePooled(engines, kTimedSeconds)
                                             : profileInterleaved(engines, kTimedSeconds));
        }
        std::vector<double> cpuRuns;
        for (const auto& r : runs) {
            cpuRuns.push_back(r.cpuPercent);
        }
        std::sort(runs.begin(), runs.end(), [](const ProfileStats& a, const ProfileStats& b) {
            return a.cpuPercent < b.cpuPercent;
        });
        std::sort(cpuRuns.begin(), cpuRuns.end());
        const ProfileStats& stats = runs[1];
        Scenario s;
        s.name = name;
        s.mode = mode;
        s.config = cfg;
        s.activeLane = activeLane;
        s.stats = stats;
        s.cpuPercentRuns = cpuRuns;
        scenarios.push_back(s);
        std::cout << "  " << name << ": cpu " << jsonNumber(stats.cpuPercent, 2) << "% (runs "
                  << jsonNumber(cpuRuns[0], 2) << "/" << jsonNumber(cpuRuns[1], 2) << "/" << jsonNumber(cpuRuns[2], 2)
                  << ")  median " << jsonNumber(stats.medianCallbackUs, 1) << " us  p99.9 "
                  << jsonNumber(stats.p999CallbackUs, 1) << " us  misses " << stats.cpuTimeDeadlineMisses << "/"
                  << stats.callbacks << "  rtf " << jsonNumber(stats.realtimeFactor, 3) << "\n";
    };
    const TwentyConfig cinematic{
        "cinematic_twenty_instances_b256", 16, 0, 24, false,
        "20 x preset 7 Black Tide (Drone), 16 held voices/instance through the cinematic voice and shared master chain; 320 active voices", 7};
    addScenario("interleaved_cinematic_black_tide_16v", "interleaved", cinematic, -1);
    addScenario("interleaved_target_42v_24m_hall", "interleaved", target, -1);
    addScenario("pooled_target_42v_24m_hall", "pooled", target, -1);
    addScenario("interleaved_stress_56v_32m_hall", "interleaved", stress, -1);
    addScenario("pooled_stress_56v_32m_hall", "pooled", stress, -1);
    addScenario("lane_piano_32v_32m_dry", "interleaved", stress, 0);
    addScenario("lane_mallet_8v_dry", "interleaved", stress, 1);
    addScenario("lane_membrane_8v_dry", "interleaved", stress, 2);
    addScenario("lane_pluck_8v_dry", "interleaved", stress, 3);
    addScenario("lane_hall_reverb_only", "interleaved", stress, 4);

    const auto makeConfig = [](const TwentyConfig& c) {
        EngineConfig cfg;
        cfg.sampleRate = kSr;
        cfg.pianoVoices = c.pianoVoices;
        cfg.malletVoices = c.percVoices;
        cfg.membraneVoices = c.percVoices;
        cfg.pluckVoices = c.percVoices;
        cfg.piano.modes = c.pianoModes;
        cfg.reverbEnabled = true;
        cfg.reverbWet = 0.24f;
        cfg.reverb = makeHallConfig();
        return cfg;
    };
    PrototypeEngine targetEngine(makeConfig(target));
    const std::size_t engineBytes = targetEngine.memoryBytes();
    const std::size_t pianoBytes = targetEngine.laneMemoryBytes(kLanePiano);
    const std::size_t malletBytes = targetEngine.laneMemoryBytes(kLaneMallet);
    const std::size_t membraneBytes = targetEngine.laneMemoryBytes(kLaneMembrane);
    const std::size_t pluckBytes = targetEngine.laneMemoryBytes(kLanePluck);
    const std::size_t reverbBytes = targetEngine.reverb().memoryBytes();
    const std::size_t laneSum = pianoBytes + malletBytes + membraneBytes + pluckBytes + reverbBytes;
    const std::size_t otherBytes = engineBytes > laneSum ? engineBytes - laneSum : 0;
    PrototypeEngine stressEngine(makeConfig(stress));
    const std::size_t stressEngineBytes = stressEngine.memoryBytes();

    std::error_code ec;
    const std::filesystem::path path(outFile);
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(outFile);
    if (!out) {
        std::cerr << "Cannot write " << outFile << "\n";
        return 1;
    }
    out << "{\n";
    out << "  \"generatedBy\": \"film_prototype profile\",\n";
    out << "  \"method\": \"Thread CPU time for 20 engines per 256-frame host callback (each engine renders into a pre-zeroed buffer; renderAdd sums its contribution into existing destination contents without depending on them, and host-buffer clearing is outside the timed loop). Pooled comparison renders each engine's 0.8 s window back-to-back and divides by the same 0.8 s session window. Lane cases isolate one lane per engine (dry) or Hall with silent lanes; lanes sum to the mixed workload minus cross-lane cache effects.\",\n";
    out << "  \"environment\": {\"hardwareThreads\": " << std::thread::hardware_concurrency()
#ifdef FILM_PROTOTYPE_NATIVE_BUILD
        << ", \"nativeMarch\": true"
#else
        << ", \"nativeMarch\": false"
#endif
#ifdef NDEBUG
        << ", \"buildType\": \"Release\""
#else
        << ", \"buildType\": \"NonRelease\""
#endif
        << "},\n";
    out << "  \"baselineGprofFlatProfile\": {\"note\": \"Pre-optimisation GCC 13 -pg build, full bench command sampled with gprof; two runs shown as ranges. Includes all bench scenarios, so the mix differs from the 20-instance target.\", "
        << "\"FeltPianoVoice_addSamples_percent\": [78.86, 83.26], "
        << "\"FdnReverb16_addSamples_percent\": [6.28, 10.98], "
        << "\"MembraneVoice_addSamples_percent\": [4.18, 4.47], "
        << "\"PluckedStringVoice_addSamples_percent\": [2.09, 3.66], "
        << "\"MalletVoice_addSamples_percent\": [2.03, 2.93]},\n";
    out << "  \"footprintBytes\": {\"target42v24m\": {\"engineTotal\": " << engineBytes
        << ", \"piano\": " << pianoBytes << ", \"mallet\": " << malletBytes
        << ", \"membrane\": " << membraneBytes << ", \"pluck\": " << pluckBytes
        << ", \"reverb\": " << reverbBytes << ", \"noteStacksAndScratch\": " << otherBytes
        << "}, \"stress56v32m\": {\"engineTotal\": " << stressEngineBytes
        << "}, \"fleet20TargetMiB\": " << jsonNumber(static_cast<double>(engineBytes) * 20.0 / (1024.0 * 1024.0), 4) << "},\n";
    out << "  \"scenarios\": [\n";
    for (size_t i = 0; i < scenarios.size(); ++i) {
        const Scenario& s = scenarios[i];
        const int voices = s.config.pianoVoices + 3 * s.config.percVoices;
        const char* laneName = s.activeLane == -1 ? "all" : s.activeLane == 0 ? "piano" :
                               s.activeLane == 1 ? "mallet" : s.activeLane == 2 ? "membrane" :
                               s.activeLane == 3 ? "pluck" : "reverbOnly";
        std::string detail = s.config.detail;
        if (s.activeLane >= 0 && s.activeLane <= 3) {
            const int laneVoices = s.activeLane == 0 ? s.config.pianoVoices : s.config.percVoices;
            detail = "20 x isolated lane " + std::string(laneName) + " (" + std::to_string(laneVoices) +
                     " voices/instance, dry; other lanes idle)";
        } else if (s.activeLane == 4) {
            detail = "20 x Hall reverb bus only (silent lanes)";
        }
        out << "    {\"name\": " << jsonString(s.name)
            << ", \"mode\": " << jsonString(s.mode)
            << ", \"activeLane\": " << jsonString(laneName)
            << ", \"detail\": " << jsonString(detail)
            << ", \"instances\": 20"
            << ", \"voicesPerInstance\": " << voices
            << ", \"cinematicPreset\": " << s.config.cinematicPreset
            << ", \"pianoVoices\": " << s.config.pianoVoices
            << ", \"pianoModes\": " << s.config.pianoModes
            << ", \"percVoicesEach\": " << s.config.percVoices
            << ", \"reverb\": " << jsonBool(s.activeLane == -1 || s.activeLane == 4)
            << ", \"audioSeconds\": " << jsonNumber(kTimedSeconds)
            << ", \"sampleRate\": " << kSr
            << ", \"bufferSize\": 256"
            << ", \"cpuPercent\": " << jsonNumber(s.stats.cpuPercent, 4)
            << ", \"cpuPercentRuns\": [" << jsonNumber(s.cpuPercentRuns[0], 4) << ", "
            << jsonNumber(s.cpuPercentRuns[1], 4) << ", " << jsonNumber(s.cpuPercentRuns[2], 4) << "]"
            << ", \"realtimeFactor\": " << jsonNumber(s.stats.realtimeFactor, 5)
            << ", \"medianCallbackUs\": " << jsonNumber(s.stats.medianCallbackUs, 4)
            << ", \"p999CallbackUs\": " << jsonNumber(s.stats.p999CallbackUs, 4)
            << ", \"maxCallbackUs\": " << jsonNumber(s.stats.maxCallbackUs, 4)
            << ", \"callbackBudgetUs\": " << jsonNumber(s.stats.callbackBudgetUs, 4)
            << ", \"cpuTimeDeadlineMisses\": " << s.stats.cpuTimeDeadlineMisses
            << ", \"callbacks\": " << s.stats.callbacks
            << ", \"engineCallbacks\": " << s.stats.engineCallbacks
            << ", \"activeVoicesAtEnd\": " << s.stats.activeVoicesAtEnd
            << ", \"steals\": " << s.stats.steals
            << ", \"peak\": " << jsonNumber(s.stats.peak, 5)
            << ", \"finite\": " << jsonBool(s.stats.finite) << "}"
            << (i + 1 < scenarios.size() ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    out.close();
    std::cout << "Wrote " << outFile << "\n";
    return 0;
}

} // namespace harness
