#include "harness.h"
#include "sysinfo.h"

#include "core/alloc_tracker.h"
#include "core/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace proto;
using Clock = std::chrono::steady_clock;

constexpr int kSr = 48000;

uint64_t framesAt(double sampleRate, double seconds) {
    return static_cast<uint64_t>(std::llround(seconds * sampleRate));
}

void renderToVectors(PrototypeEngine& engine, uint64_t totalFrames, int buffer,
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

uint64_t hashBuffers(const std::vector<float>& left, const std::vector<float>& right) {
    uint64_t h = 14695981039346656037ULL;
    const auto eat = [&h](const std::vector<float>& data) {
        for (float value : data) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            for (int b = 0; b < 4; ++b) {
                h ^= static_cast<uint64_t>((bits >> (8 * b)) & 0xFFu);
                h *= 1099511628211ULL;
            }
        }
    };
    eat(left);
    eat(right);
    return h;
}

std::string hex64(uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(16) << std::setfill('0') << value;
    return out.str();
}

double maxAbsDiff(const std::vector<float>& aL, const std::vector<float>& aR,
                  const std::vector<float>& bL, const std::vector<float>& bR) {
    double maxDiff = 0.0;
    const size_t n = std::min(aL.size(), bL.size());
    for (size_t i = 0; i < n; ++i) {
        maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(aL[i] - bL[i])));
        maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(aR[i] - bR[i])));
    }
    return maxDiff;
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

EngineConfig determinismConfig(double sampleRate) {
    EngineConfig cfg;
    cfg.sampleRate = sampleRate;
    cfg.pianoVoices = 64;
    cfg.malletVoices = 32;
    cfg.membraneVoices = 32;
    cfg.pluckVoices = 32;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.26f;
    cfg.reverb = makeHallConfig();
    return cfg;
}

// Dense four-lane score with overlapping same-note piano hits, used for
// determinism, buffer extremes, allocation, and instance-repeat checks.
void scheduleDenseScore(PrototypeEngine& engine, double sampleRate) {
    SplitMix64 rng(0xD37E5A17ULL);
    const uint64_t span = framesAt(sampleRate, 1.9);
    for (int i = 0; i < 36; ++i) {
        uint64_t start = 0;
        int midi = 60;
        float velocity = 0.7f;
        if (i % 6 == 0) {
            start = framesAt(sampleRate, 0.05 + 0.32 * static_cast<double>(i / 6));
            midi = 60; // repeated and overlapping same-note hits
            velocity = 0.72f;
        } else {
            start = rng.next() % span;
            midi = 36 + static_cast<int>(rng.next() % 37);
            velocity = 0.32f + 0.55f * rng.unipolar();
        }
        const double duration = 0.18 + 0.85 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, kLanePiano, midi, velocity, framesAt(sampleRate, duration));
    }
    for (int i = 0; i < 12; ++i) {
        const uint64_t start = rng.next() % span;
        const int midi = 60 + static_cast<int>(rng.next() % 24);
        const float velocity = 0.35f + 0.5f * rng.unipolar();
        const double duration = 0.25 + 0.7 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, kLaneMallet, midi, velocity, framesAt(sampleRate, duration));
    }
    for (int i = 0; i < 12; ++i) {
        const uint64_t start = rng.next() % span;
        const int midi = 36 + static_cast<int>(rng.next() % 15);
        const float velocity = 0.35f + 0.5f * rng.unipolar();
        const double duration = 0.25 + 0.7 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, kLaneMembrane, midi, velocity, framesAt(sampleRate, duration));
    }
    for (int i = 0; i < 16; ++i) {
        const uint64_t start = rng.next() % span;
        const int midi = 43 + static_cast<int>(rng.next() % 25);
        const float velocity = 0.35f + 0.5f * rng.unipolar();
        const double duration = 0.25 + 0.7 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, kLanePluck, midi, velocity, framesAt(sampleRate, duration));
    }
}

void scheduleSmallScore(PrototypeEngine& engine, double sampleRate) {
    SplitMix64 rng(0x5A11E5ULL);
    const uint64_t span = framesAt(sampleRate, 1.0);
    for (int i = 0; i < 12; ++i) {
        const uint64_t start = rng.next() % span;
        const int midi = 36 + static_cast<int>(rng.next() % 37);
        const float velocity = 0.35f + 0.5f * rng.unipolar();
        const double duration = 0.2 + 0.5 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, kLanePiano, midi, velocity, framesAt(sampleRate, duration));
    }
    for (int i = 0; i < 5; ++i) {
        const uint64_t start = rng.next() % span;
        engine.scheduleNote(start, kLaneMallet, 65 + static_cast<int>(rng.next() % 20), 0.55f,
                            framesAt(sampleRate, 0.35));
        const uint64_t start2 = rng.next() % span;
        engine.scheduleNote(start2, kLaneMembrane, 36 + static_cast<int>(rng.next() % 15), 0.6f,
                            framesAt(sampleRate, 0.35));
        const uint64_t start3 = rng.next() % span;
        engine.scheduleNote(start3, kLanePluck, 48 + static_cast<int>(rng.next() % 22), 0.55f,
                            framesAt(sampleRate, 0.45));
    }
}

struct SweepResult {
    std::vector<int> buffers;
    std::vector<double> maxAbsDiffs;
    std::vector<std::string> hashes;
    std::string referenceHash;
    double peak = 0.0;
    bool finite = true;
    bool pass = false;
};

SweepResult runBufferSweep(const std::vector<int>& buffers, int referenceBuffer, double totalSeconds,
                           bool denseScore) {
    EngineConfig cfg = determinismConfig(kSr);
    PrototypeEngine engine(cfg);
    if (denseScore) {
        scheduleDenseScore(engine, kSr);
    } else {
        scheduleSmallScore(engine, kSr);
    }
    const uint64_t totalFrames = framesAt(kSr, totalSeconds);
    std::vector<float> refL;
    std::vector<float> refR;
    renderToVectors(engine, totalFrames, referenceBuffer, refL, refR);

    SweepResult result;
    result.referenceHash = hex64(hashBuffers(refL, refR));
    result.peak = peakBoth(refL, refR);
    result.finite = countNonFinite(refL, refR) == 0;
    bool allEqual = true;

    for (int buffer : buffers) {
        engine.reset();
        std::vector<float> left;
        std::vector<float> right;
        renderToVectors(engine, totalFrames, buffer, left, right);
        const double diff = maxAbsDiff(left, right, refL, refR);
        allEqual = allEqual && (diff == 0.0);
        result.finite = result.finite && (countNonFinite(left, right) == 0);
        result.buffers.push_back(buffer);
        result.maxAbsDiffs.push_back(diff);
        result.hashes.push_back(hex64(hashBuffers(left, right)));
    }
    result.pass = allEqual && result.finite;
    return result;
}

struct InstanceResult {
    bool pass = false;
    std::string hashA;
    std::string hashB;
    double maxAbsDiff = 0.0;
    bool finite = true;
};

InstanceResult runInstanceCheck() {
    EngineConfig cfg = determinismConfig(kSr);
    PrototypeEngine engineA(cfg);
    PrototypeEngine engineB(cfg);
    scheduleDenseScore(engineA, kSr);
    scheduleDenseScore(engineB, kSr);
    const uint64_t totalFrames = framesAt(kSr, 4.0);
    std::vector<float> aL;
    std::vector<float> aR;
    std::vector<float> bL;
    std::vector<float> bR;
    renderToVectors(engineA, totalFrames, 128, aL, aR);
    renderToVectors(engineB, totalFrames, 128, bL, bR);
    InstanceResult result;
    result.hashA = hex64(hashBuffers(aL, aR));
    result.hashB = hex64(hashBuffers(bL, bR));
    result.maxAbsDiff = maxAbsDiff(aL, aR, bL, bR);
    result.finite = countNonFinite(aL, aR) == 0 && countNonFinite(bL, bR) == 0;
    result.pass = (result.maxAbsDiff == 0.0) && (result.hashA == result.hashB) && result.finite;
    return result;
}

struct StealSweepResult {
    bool pass = false;
    uint64_t steals = 0;
    std::vector<int> buffers;
    std::vector<double> maxAbsDiffs;
    std::vector<std::string> hashes;
    std::string referenceHash;
    double peak = 0.0;
    bool finite = true;
};

// Buffer-size determinism on a deliberately undersized engine so stealing,
// ghost copies and ghost expiry all happen during the render.
StealSweepResult runStealHeavyCheck() {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 8;
    cfg.malletVoices = 4;
    cfg.membraneVoices = 4;
    cfg.pluckVoices = 4;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.26f;
    cfg.reverb = makeHallConfig();
    PrototypeEngine engine(cfg);
    SplitMix64 rng(0x57EA1E55ULL);
    const uint64_t span = framesAt(kSr, 0.75);
    for (int i = 0; i < 20; ++i) {
        engine.scheduleNote(rng.next() % span, kLanePiano, 36 + static_cast<int>(rng.next() % 30), 0.75f,
                            framesAt(kSr, 0.50));
    }
    for (int i = 0; i < 6; ++i) {
        engine.scheduleNote(rng.next() % span, kLaneMallet, 60 + static_cast<int>(rng.next() % 20), 0.70f,
                            framesAt(kSr, 0.45));
        engine.scheduleNote(rng.next() % span, kLaneMembrane, 36 + static_cast<int>(rng.next() % 14), 0.75f,
                            framesAt(kSr, 0.45));
        engine.scheduleNote(rng.next() % span, kLanePluck, 43 + static_cast<int>(rng.next() % 20), 0.70f,
                            framesAt(kSr, 0.50));
    }
    const uint64_t totalFrames = framesAt(kSr, 1.5);
    std::vector<float> refL;
    std::vector<float> refR;
    renderToVectors(engine, totalFrames, 128, refL, refR);

    StealSweepResult result;
    result.referenceHash = hex64(hashBuffers(refL, refR));
    result.peak = peakBoth(refL, refR);
    result.finite = countNonFinite(refL, refR) == 0;
    result.steals = engine.stealCount(kLanePiano) + engine.stealCount(kLaneMallet) +
                    engine.stealCount(kLaneMembrane) + engine.stealCount(kLanePluck);
    bool allEqual = true;
    for (int buffer : {1, 7, 64, 128, 256, 512, 1024}) {
        engine.reset();
        std::vector<float> left;
        std::vector<float> right;
        renderToVectors(engine, totalFrames, buffer, left, right);
        const double diff = maxAbsDiff(left, right, refL, refR);
        allEqual = allEqual && (diff == 0.0);
        result.finite = result.finite && (countNonFinite(left, right) == 0);
        result.buffers.push_back(buffer);
        result.maxAbsDiffs.push_back(diff);
        result.hashes.push_back(hex64(hashBuffers(left, right)));
    }
    result.pass = allEqual && result.finite && result.steals > 0;
    return result;
}

struct RateResult {
    double sampleRate = 0.0;
    bool pass = false;
    size_t nonFinite = 0;
    double peak = 0.0;
    double rms = 0.0;
    bool reverbFinite = false;
    bool reverbSilent = false;
};

RateResult runRateCheck(double sampleRate) {
    EngineConfig cfg;
    cfg.sampleRate = sampleRate;
    cfg.pianoVoices = 64;
    cfg.malletVoices = 24;
    cfg.membraneVoices = 24;
    cfg.pluckVoices = 24;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.26f;
    cfg.reverb = makeHallConfig();
    PrototypeEngine engine(cfg);
    scheduleSmallScore(engine, sampleRate);
    const uint64_t totalFrames = framesAt(sampleRate, 2.0);
    std::vector<float> left;
    std::vector<float> right;
    renderToVectors(engine, totalFrames, 128, left, right);
    RateResult result;
    result.sampleRate = sampleRate;
    result.nonFinite = countNonFinite(left, right);
    result.peak = peakBoth(left, right);
    double sumSq = 0.0;
    for (size_t i = 0; i < left.size(); ++i) {
        sumSq += static_cast<double>(left[i]) * left[i] + static_cast<double>(right[i]) * right[i];
    }
    result.rms = std::sqrt(sumSq / static_cast<double>(std::max<size_t>(1, left.size() * 2)));
    result.reverbFinite = engine.reverb().isStateFinite();

    // Feed silence after reset and check the reverb settles to zero state.
    engine.reverb().reset();
    std::vector<float> zero(static_cast<size_t>(framesAt(sampleRate, 0.25)), 0.0f);
    std::vector<float> wetL(zero.size(), 0.0f);
    std::vector<float> wetR(zero.size(), 0.0f);
    engine.reverb().addSamples(zero.data(), zero.data(), wetL.data(), wetR.data(), static_cast<int>(zero.size()));
    result.reverbSilent = peakBoth(wetL, wetR) == 0.0;
    result.pass = result.nonFinite == 0 && std::isfinite(result.peak) && result.peak < 50.0 &&
                  result.rms > 1.0e-5 && result.reverbFinite && result.reverbSilent;
    return result;
}

struct AllocResult {
    bool pass = false;
    uint64_t allocations = 0;
    double renderedSeconds = 3.0;
};

AllocResult runAllocationCheck() {
    EngineConfig cfg = determinismConfig(kSr);
    cfg.pianoVoices = 8;
    cfg.malletVoices = 8;
    cfg.membraneVoices = 8;
    cfg.pluckVoices = 8;
    PrototypeEngine engine(cfg);
    scheduleDenseScore(engine, kSr);

    // Warm up: sort events and touch any lazily initialised state outside the
    // measured window, then reset the audio state.
    std::vector<float> warmL;
    std::vector<float> warmR;
    renderToVectors(engine, framesAt(kSr, 0.4), 128, warmL, warmR);
    engine.reset();

    std::vector<float> blockL(128, 0.0f);
    std::vector<float> blockR(128, 0.0f);
    const uint64_t totalFrames = framesAt(kSr, 3.0);
    resetTrackedAllocations();
    setAllocationTracking(true);
    for (uint64_t pos = 0; pos < totalFrames; pos += 128) {
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), 128);
    }
    setAllocationTracking(false);

    AllocResult result;
    result.allocations = trackedAllocations();
    result.pass = result.allocations == 0;
    return result;
}

struct StealResult {
    bool pass = false;
    bool quietestStolen = false;
    bool releasedStolenFirst = false;
    uint64_t steals = 0;
    int activeAfter = 0;
    int ghostsAfterFade = 0;
    bool finite = true;
};

StealResult runStealPolicyCheck() {
    FeltPianoInstrument inst(kSr, 4, FeltPianoParams{});
    const int s0 = inst.noteOn(1, 60, 0.9f);
    const int s1 = inst.noteOn(2, 62, 0.3f);
    const int s2 = inst.noteOn(3, 64, 0.7f);
    const int s3 = inst.noteOn(4, 65, 0.5f);
    (void)s0;
    (void)s3;

    std::vector<float> left(4096, 0.0f);
    std::vector<float> right(4096, 0.0f);
    inst.addSamples(left.data(), right.data(), 2048);

    // All four voices are held: the quietest one (velocity 0.3) must be stolen.
    const int s4 = inst.noteOn(5, 67, 0.8f);
    const bool quietestStolen = (s4 == s1) && (inst.lastStolenSlot() == s1) && (inst.stealCount() == 1);

    // Release the voice in slot s2, render a little, then steal again: the
    // released voice must go before any held voice.
    const int releasedCount = inst.noteOff(3);
    inst.addSamples(left.data(), right.data(), 256);
    const int s5 = inst.noteOn(6, 69, 0.4f);
    const bool releasedStolenFirst =
        (releasedCount == 1) && (s5 == s2) && (inst.lastStolenSlot() == s2) && (inst.stealCount() == 2);

    // Let ghosts finish (5 ms fade) and verify no non-finite output.
    std::fill(left.begin(), left.end(), 0.0f);
    std::fill(right.begin(), right.end(), 0.0f);
    for (int i = 0; i < 10; ++i) {
        inst.addSamples(left.data(), right.data(), 2048);
    }
    const bool finite = countNonFinite(left, right) == 0 && std::isfinite(inst.totalEstimatedLevel());

    StealResult result;
    result.quietestStolen = quietestStolen;
    result.releasedStolenFirst = releasedStolenFirst;
    result.steals = inst.stealCount();
    result.activeAfter = inst.activeVoiceCount();
    result.ghostsAfterFade = inst.activeGhostCount();
    result.finite = finite;
    result.pass = quietestStolen && releasedStolenFirst && finite && result.activeAfter == 4 &&
                  result.ghostsAfterFade == 0;
    return result;
}

struct TailLaneResult {
    int lane = 0;
    bool pass = false;
    bool freed = false;
    double freedAtSeconds = 0.0;
    double preFreeTailPeak = 0.0;
    double endTailPeak = 0.0;
    int activeAtEnd = 0;
};

TailLaneResult runLaneTailCheck(int lane) {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 8;
    cfg.malletVoices = 8;
    cfg.membraneVoices = 8;
    cfg.pluckVoices = 8;
    cfg.reverbEnabled = false;
    PrototypeEngine engine(cfg);
    engine.scheduleNote(0, lane, 60, 0.9f, framesAt(kSr, 0.5));

    const uint64_t totalFrames = framesAt(kSr, 3.0);
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> blockL(128, 0.0f);
    std::vector<float> blockR(128, 0.0f);
    uint64_t pos = 0;
    uint64_t freedFrame = totalFrames;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(128, totalFrames - pos));
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), n);
        std::copy_n(blockL.data(), n, left.data() + static_cast<size_t>(pos));
        std::copy_n(blockR.data(), n, right.data() + static_cast<size_t>(pos));
        pos += static_cast<uint64_t>(n);
        if (freedFrame == totalFrames && engine.activeVoiceCount(lane) == 0) {
            freedFrame = pos;
        }
    }

    TailLaneResult result;
    result.lane = lane;
    result.freed = freedFrame < totalFrames;
    result.freedAtSeconds = static_cast<double>(freedFrame) / kSr;
    result.activeAtEnd = engine.activeVoiceCount(lane);
    const uint64_t windowStart = freedFrame > framesAt(kSr, 0.1) ? freedFrame - framesAt(kSr, 0.1) : 0;
    float prePeak = 0.0f;
    for (uint64_t i = windowStart; i < freedFrame; ++i) {
        prePeak = std::max(prePeak, std::fabs(left[static_cast<size_t>(i)]));
        prePeak = std::max(prePeak, std::fabs(right[static_cast<size_t>(i)]));
    }
    result.preFreeTailPeak = static_cast<double>(prePeak);
    const uint64_t endStart = totalFrames - framesAt(kSr, 0.25);
    float endPeak = 0.0f;
    for (uint64_t i = endStart; i < totalFrames; ++i) {
        endPeak = std::max(endPeak, std::fabs(left[static_cast<size_t>(i)]));
        endPeak = std::max(endPeak, std::fabs(right[static_cast<size_t>(i)]));
    }
    result.endTailPeak = static_cast<double>(endPeak);
    result.pass = result.freed && freedFrame < framesAt(kSr, 1.5) && result.activeAtEnd == 0 &&
                  result.preFreeTailPeak < 1.0e-5 && result.endTailPeak < 1.0e-5;
    return result;
}

struct HeldTailResult {
    bool pass = false;
    bool freed = false;
    double freedAtSeconds = 0.0;
    double preFreeTailPeak = 0.0;
    double endTailPeak = 0.0;
};

HeldTailResult runHeldPianoTailCheck() {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 8;
    cfg.reverbEnabled = false;
    PrototypeEngine engine(cfg);
    engine.scheduleNoteOn(0, kLanePiano, 96, 0.9f); // C7 held forever
    const uint64_t totalFrames = framesAt(kSr, 7.0);
    std::vector<float> left(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> blockL(128, 0.0f);
    std::vector<float> blockR(128, 0.0f);
    uint64_t pos = 0;
    uint64_t freedFrame = totalFrames;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(128, totalFrames - pos));
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), n);
        std::copy_n(blockL.data(), n, left.data() + static_cast<size_t>(pos));
        std::copy_n(blockR.data(), n, right.data() + static_cast<size_t>(pos));
        pos += static_cast<uint64_t>(n);
        if (freedFrame == totalFrames && engine.activeVoiceCount(kLanePiano) == 0) {
            freedFrame = pos;
        }
    }
    HeldTailResult result;
    result.freed = freedFrame < totalFrames;
    result.freedAtSeconds = static_cast<double>(freedFrame) / kSr;
    const uint64_t windowStart = freedFrame > framesAt(kSr, 0.1) ? freedFrame - framesAt(kSr, 0.1) : 0;
    float prePeak = 0.0f;
    for (uint64_t i = windowStart; i < freedFrame; ++i) {
        prePeak = std::max(prePeak, std::fabs(left[static_cast<size_t>(i)]));
        prePeak = std::max(prePeak, std::fabs(right[static_cast<size_t>(i)]));
    }
    result.preFreeTailPeak = static_cast<double>(prePeak);
    const uint64_t endStart = totalFrames - framesAt(kSr, 0.25);
    float endPeak = 0.0f;
    for (uint64_t i = endStart; i < totalFrames; ++i) {
        endPeak = std::max(endPeak, std::fabs(left[static_cast<size_t>(i)]));
        endPeak = std::max(endPeak, std::fabs(right[static_cast<size_t>(i)]));
    }
    result.endTailPeak = static_cast<double>(endPeak);
    result.pass = result.freed && result.freedAtSeconds < 6.5 && result.preFreeTailPeak < 1.0e-5 &&
                  result.endTailPeak < 1.0e-5;
    return result;
}

struct ReverbTailResult {
    std::string name;
    bool pass = false;
    double rt60Config = 0.0;
    double lastAboveMinus100Seconds = 0.0;
    double endTailPeak = 0.0;
    double statePeak = 0.0;
    bool finite = false;
};

ReverbTailResult runReverbTailCheck(const std::string& name, const ReverbConfig& cfg) {
    const uint64_t totalFrames = framesAt(kSr, 20.0);
    std::vector<float> inL(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> inR(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> wetL(static_cast<size_t>(totalFrames), 0.0f);
    std::vector<float> wetR(static_cast<size_t>(totalFrames), 0.0f);
    inL[0] = 1.0f;
    inR[0] = 1.0f;

    FdnReverb16 reverb;
    reverb.prepare(kSr);
    reverb.setConfig(cfg);
    reverb.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), static_cast<int>(totalFrames));

    uint64_t lastAbove = 0;
    for (uint64_t i = 0; i < totalFrames; ++i) {
        if (std::fabs(wetL[static_cast<size_t>(i)]) >= 1.0e-5f ||
            std::fabs(wetR[static_cast<size_t>(i)]) >= 1.0e-5f) {
            lastAbove = i;
        }
    }
    const uint64_t endStart = totalFrames - framesAt(kSr, 2.0);
    float endPeak = 0.0f;
    for (uint64_t i = endStart; i < totalFrames; ++i) {
        endPeak = std::max(endPeak, std::fabs(wetL[static_cast<size_t>(i)]));
        endPeak = std::max(endPeak, std::fabs(wetR[static_cast<size_t>(i)]));
    }

    ReverbTailResult result;
    result.name = name;
    result.rt60Config = cfg.rt60;
    result.lastAboveMinus100Seconds = static_cast<double>(lastAbove) / kSr;
    result.endTailPeak = static_cast<double>(endPeak);
    result.statePeak = static_cast<double>(reverb.statePeak());
    result.finite = reverb.isStateFinite() && countNonFinite(wetL, wetR) == 0;
    result.pass = result.finite && lastAbove < endStart && result.endTailPeak < 1.0e-5;
    return result;
}

struct DcResult {
    int lane = 0;
    bool pass = false;
    double meanDb = 0.0;
    double mean = 0.0;
};

DcResult runDcCheck(int lane) {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 8;
    cfg.malletVoices = 8;
    cfg.membraneVoices = 8;
    cfg.pluckVoices = 8;
    cfg.reverbEnabled = false;
    PrototypeEngine engine(cfg);
    engine.scheduleNote(0, lane, 72, 0.8f, framesAt(kSr, 2.5)); // C5, 1308 cycles
    std::vector<float> left;
    std::vector<float> right;
    renderToVectors(engine, framesAt(kSr, 2.5), 128, left, right);
    double sum = 0.0;
    for (size_t i = 0; i < left.size(); ++i) {
        sum += static_cast<double>(left[i]) + static_cast<double>(right[i]);
    }
    DcResult result;
    result.lane = lane;
    result.mean = sum / static_cast<double>(left.size() * 2);
    result.meanDb = linToDb(std::fabs(result.mean));
    result.pass = std::isfinite(result.mean) && std::fabs(result.mean) < 1.0e-4;
    return result;
}

struct StressResult {
    bool pass = false;
    int notes = 0;
    double durationSeconds = 0.0;
    double peak = 0.0;
    size_t nonFinite = 0;
    bool allEventsApplied = false;
    int activeVoices = 0;
    uint64_t steals = 0;
};

StressResult runStress200Nps() {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 16;
    cfg.malletVoices = 12;
    cfg.membraneVoices = 12;
    cfg.pluckVoices = 12;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.24f;
    cfg.reverb = makeHallConfig();
    PrototypeEngine engine(cfg);

    SplitMix64 rng(0x57E5500DULL);
    const int kNotes = 1600; // 8 s at 200 notes/s
    const double stepSeconds = 0.005;
    const int scalePiano[8] = {48, 53, 55, 57, 60, 62, 64, 67};
    for (int k = 0; k < kNotes; ++k) {
        const double t = static_cast<double>(k) * stepSeconds + 0.0004 * static_cast<double>(rng.unipolar());
        const uint64_t start = framesAt(kSr, t);
        const int lane = k % 4;
        int midi = 60;
        if (lane == 0) {
            midi = ((k / 4) % 5 == 0) ? 60 : scalePiano[rng.next() % 8];
        } else if (lane == 1) {
            midi = 60 + static_cast<int>(rng.next() % 25);
        } else if (lane == 2) {
            midi = 34 + static_cast<int>(rng.next() % 24);
        } else {
            midi = 40 + static_cast<int>(rng.next() % 30);
        }
        const float velocity = 0.25f + 0.65f * rng.unipolar();
        const double duration = 0.04 + 0.8 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, lane, midi, velocity, framesAt(kSr, duration));
    }

    const uint64_t totalFrames = framesAt(kSr, 10.0);
    std::vector<float> blockL(128, 0.0f);
    std::vector<float> blockR(128, 0.0f);
    double peak = 0.0;
    size_t nonFinite = 0;
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(128, totalFrames - pos));
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), n);
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(blockL[static_cast<size_t>(i)]) || !std::isfinite(blockR[static_cast<size_t>(i)])) {
                ++nonFinite;
            } else {
                peak = std::max(peak, static_cast<double>(std::fabs(blockL[static_cast<size_t>(i)])));
                peak = std::max(peak, static_cast<double>(std::fabs(blockR[static_cast<size_t>(i)])));
            }
        }
        pos += static_cast<uint64_t>(n);
    }

    StressResult result;
    result.notes = kNotes;
    result.durationSeconds = static_cast<double>(totalFrames) / kSr;
    result.peak = peak;
    result.nonFinite = nonFinite + (engine.reverb().isStateFinite() ? 0 : 1);
    result.allEventsApplied = engine.pendingEventCount() == 0;
    result.activeVoices = engine.activeVoiceCount(kLanePiano) + engine.activeVoiceCount(kLaneMallet) +
                          engine.activeVoiceCount(kLaneMembrane) + engine.activeVoiceCount(kLanePluck);
    result.steals = engine.stealCount(kLanePiano) + engine.stealCount(kLaneMallet) +
                    engine.stealCount(kLaneMembrane) + engine.stealCount(kLanePluck);
    result.pass = result.nonFinite == 0 && std::isfinite(result.peak) && result.peak < 50.0 &&
                  result.allEventsApplied;
    return result;
}

struct SoakResult {
    bool pass = false;
    int notes = 10000;
    double audioSeconds = 0.0;
    double wallSeconds = 0.0;
    double rssBeforeMb = 0.0;
    double rssAfterMb = 0.0;
    double rssGrowthMb = 0.0;
    size_t nonFinite = 0;
    double peak = 0.0;
    uint64_t steals = 0;
    bool allEventsApplied = false;
};

SoakResult runNoteSoak() {
    EngineConfig cfg;
    cfg.sampleRate = kSr;
    cfg.pianoVoices = 64;
    cfg.malletVoices = 24;
    cfg.membraneVoices = 24;
    cfg.pluckVoices = 24;
    cfg.reverbEnabled = true;
    cfg.reverbWet = 0.22f;
    cfg.reverb = makeHallConfig();
    PrototypeEngine engine(cfg);

    SplitMix64 rng(0x500A1000ULL);
    const int kNotes = 10000;
    const double stepSeconds = 0.005; // 50 s of notes at 200 notes/s
    for (int k = 0; k < kNotes; ++k) {
        const double t = static_cast<double>(k) * stepSeconds + 0.0004 * static_cast<double>(rng.unipolar());
        const uint64_t start = framesAt(kSr, t);
        const int lane = k % 4;
        int midi = 60;
        if (lane == 0) {
            midi = 36 + static_cast<int>(rng.next() % 49);
        } else if (lane == 1) {
            midi = 60 + static_cast<int>(rng.next() % 37);
        } else if (lane == 2) {
            midi = 34 + static_cast<int>(rng.next() % 24);
        } else {
            midi = 36 + static_cast<int>(rng.next() % 41);
        }
        const float velocity = 0.30f + 0.60f * rng.unipolar();
        const double duration = 0.25 + 0.9 * static_cast<double>(rng.unipolar());
        engine.scheduleNote(start, lane, midi, velocity, framesAt(kSr, duration));
    }

    SoakResult result;
    result.notes = kNotes;
    result.audioSeconds = 52.0;
    result.rssBeforeMb = harness::currentRssMb();
    const uint64_t totalFrames = framesAt(kSr, result.audioSeconds);
    std::vector<float> blockL(512, 0.0f);
    std::vector<float> blockR(512, 0.0f);
    const Clock::time_point t0 = Clock::now();
    uint64_t pos = 0;
    while (pos < totalFrames) {
        const int n = static_cast<int>(std::min<uint64_t>(512, totalFrames - pos));
        std::fill(blockL.begin(), blockL.end(), 0.0f);
        std::fill(blockR.begin(), blockR.end(), 0.0f);
        engine.renderAdd(blockL.data(), blockR.data(), n);
        for (int i = 0; i < n; ++i) {
            const float l = blockL[static_cast<size_t>(i)];
            const float r = blockR[static_cast<size_t>(i)];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                ++result.nonFinite;
            } else {
                result.peak = std::max(result.peak, static_cast<double>(std::fabs(l)));
                result.peak = std::max(result.peak, static_cast<double>(std::fabs(r)));
            }
        }
        pos += static_cast<uint64_t>(n);
    }
    result.wallSeconds = std::chrono::duration<double>(Clock::now() - t0).count();
    result.rssAfterMb = harness::currentRssMb();
    result.rssGrowthMb = result.rssAfterMb - result.rssBeforeMb;
    result.steals = engine.stealCount(kLanePiano) + engine.stealCount(kLaneMallet) +
                    engine.stealCount(kLaneMembrane) + engine.stealCount(kLanePluck);
    result.allEventsApplied = engine.pendingEventCount() == 0;
    result.nonFinite += engine.reverb().isStateFinite() ? 0 : 1;
    result.pass = result.nonFinite == 0 && std::isfinite(result.peak) && result.peak < 100.0 &&
                  result.allEventsApplied && result.rssGrowthMb < 5.0;
    return result;
}

} // namespace

namespace harness {

int runVerify(const std::string& outFile) {
    std::cout << "Running core checks...\n";

    const SweepResult sweep = runBufferSweep({64, 128, 256, 512}, 128, 4.0, true);
    std::cout << "  repeatability buffers: " << (sweep.pass ? "PASS" : "FAIL") << "\n";
    const SweepResult extremes = runBufferSweep({1, 7, 17, 1024, 4096}, 128, 2.0, false);
    std::cout << "  buffer extremes:       " << (extremes.pass ? "PASS" : "FAIL") << "\n";
    const InstanceResult instances = runInstanceCheck();
    std::cout << "  repeat instances:      " << (instances.pass ? "PASS" : "FAIL")
              << "  hash " << instances.hashA << "\n";
    const StealSweepResult stealSweep = runStealHeavyCheck();
    std::cout << "  steals repeatability:  " << (stealSweep.pass ? "PASS" : "FAIL")
              << "  steals " << stealSweep.steals << "  hash " << stealSweep.referenceHash << "\n";

    std::vector<RateResult> rates;
    bool ratesPass = true;
    for (double sr : {44100.0, 48000.0, 96000.0, 192000.0}) {
        rates.push_back(runRateCheck(sr));
        ratesPass = ratesPass && rates.back().pass;
    }
    std::cout << "  sample rates:          " << (ratesPass ? "PASS" : "FAIL") << "\n";

    const AllocResult allocs = runAllocationCheck();
    std::cout << "  zero render allocs:    " << (allocs.pass ? "PASS" : "FAIL")
              << "  (" << allocs.allocations << " allocations)\n";

    const StealResult steals = runStealPolicyCheck();
    std::cout << "  steal policy:          " << (steals.pass ? "PASS" : "FAIL") << "\n";

    std::vector<TailLaneResult> laneTails;
    bool tailsPass = true;
    for (int lane = 0; lane < kLaneCount; ++lane) {
        laneTails.push_back(runLaneTailCheck(lane));
        tailsPass = tailsPass && laneTails.back().pass;
    }
    const HeldTailResult heldTail = runHeldPianoTailCheck();
    tailsPass = tailsPass && heldTail.pass;
    std::vector<ReverbTailResult> reverbTails;
    reverbTails.push_back(runReverbTailCheck("room", makeRoomConfig()));
    reverbTails.push_back(runReverbTailCheck("plate", makePlateConfig()));
    reverbTails.push_back(runReverbTailCheck("hall", makeHallConfig()));
    for (const auto& rv : reverbTails) {
        tailsPass = tailsPass && rv.pass;
    }
    std::cout << "  tails & flushing:      " << (tailsPass ? "PASS" : "FAIL") << "\n";

    std::vector<DcResult> dcs;
    bool dcPass = true;
    for (int lane = 0; lane < kLaneCount; ++lane) {
        dcs.push_back(runDcCheck(lane));
        dcPass = dcPass && dcs.back().pass;
    }
    std::cout << "  DC offset:             " << (dcPass ? "PASS" : "FAIL") << "\n";

    const StressResult stress = runStress200Nps();
    std::cout << "  200 notes/s stress:    " << (stress.pass ? "PASS" : "FAIL")
              << "  peak " << jsonNumber(stress.peak, 4) << "  steals " << stress.steals << "\n";

    const SoakResult soak = runNoteSoak();
    std::cout << "  10,000-note soak:      " << (soak.pass ? "PASS" : "FAIL")
              << "  " << jsonNumber(soak.audioSeconds, 1) << " s audio in "
              << jsonNumber(soak.wallSeconds, 2) << " s wall, RSS growth "
              << jsonNumber(soak.rssGrowthMb, 3) << " MB\n";

    const bool allPass = sweep.pass && extremes.pass && instances.pass && stealSweep.pass && ratesPass &&
                         allocs.pass && steals.pass && tailsPass && dcPass && stress.pass && soak.pass;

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
    out << "  \"sampleRate\": " << kSr << ",\n";
    out << "  \"allCoreChecksPass\": " << jsonBool(allPass) << ",\n";
    out << "  \"canonicalHash\": " << jsonString(instances.hashA) << ",\n";

    out << "  \"repeatabilityBuffers\": {\"pass\": " << jsonBool(sweep.pass)
        << ", \"referenceBuffer\": 128, \"renderSeconds\": 4.0, \"referenceHash\": "
        << jsonString(sweep.referenceHash) << ", \"peak\": " << jsonNumber(sweep.peak)
        << ", \"finite\": " << jsonBool(sweep.finite) << ", \"samples\": [";
    for (size_t i = 0; i < sweep.buffers.size(); ++i) {
        out << (i ? ", " : "") << "{\"buffer\": " << sweep.buffers[i]
            << ", \"maxAbsDiff\": " << jsonNumber(sweep.maxAbsDiffs[i])
            << ", \"hash\": " << jsonString(sweep.hashes[i]) << "}";
    }
    out << "]},\n";

    out << "  \"bufferExtremes\": {\"pass\": " << jsonBool(extremes.pass)
        << ", \"referenceBuffer\": 128, \"renderSeconds\": 2.0, \"referenceHash\": "
        << jsonString(extremes.referenceHash) << ", \"peak\": " << jsonNumber(extremes.peak)
        << ", \"finite\": " << jsonBool(extremes.finite) << ", \"samples\": [";
    for (size_t i = 0; i < extremes.buffers.size(); ++i) {
        out << (i ? ", " : "") << "{\"buffer\": " << extremes.buffers[i]
            << ", \"maxAbsDiff\": " << jsonNumber(extremes.maxAbsDiffs[i])
            << ", \"hash\": " << jsonString(extremes.hashes[i]) << "}";
    }
    out << "]},\n";

    out << "  \"repeatabilityInstances\": {\"pass\": " << jsonBool(instances.pass)
        << ", \"hashA\": " << jsonString(instances.hashA) << ", \"hashB\": "
        << jsonString(instances.hashB) << ", \"maxAbsDiff\": " << jsonNumber(instances.maxAbsDiff)
        << ", \"finite\": " << jsonBool(instances.finite) << "},\n";

    out << "  \"repeatabilityWithSteals\": {\"pass\": " << jsonBool(stealSweep.pass)
        << ", \"referenceBuffer\": 128, \"renderSeconds\": 1.5, \"steals\": " << stealSweep.steals
        << ", \"referenceHash\": " << jsonString(stealSweep.referenceHash)
        << ", \"peak\": " << jsonNumber(stealSweep.peak)
        << ", \"finite\": " << jsonBool(stealSweep.finite) << ", \"samples\": [";
    for (size_t i = 0; i < stealSweep.buffers.size(); ++i) {
        out << (i ? ", " : "") << "{\"buffer\": " << stealSweep.buffers[i]
            << ", \"maxAbsDiff\": " << jsonNumber(stealSweep.maxAbsDiffs[i])
            << ", \"hash\": " << jsonString(stealSweep.hashes[i]) << "}";
    }
    out << "]},\n";

    out << "  \"sampleRates\": {\"pass\": " << jsonBool(ratesPass) << ", \"rates\": [";
    for (size_t i = 0; i < rates.size(); ++i) {
        const auto& r = rates[i];
        out << (i ? ", " : "") << "{\"sampleRate\": " << jsonNumber(r.sampleRate)
            << ", \"pass\": " << jsonBool(r.pass) << ", \"nonFinite\": " << r.nonFinite
            << ", \"peak\": " << jsonNumber(r.peak) << ", \"rms\": " << jsonNumber(r.rms)
            << ", \"reverbFinite\": " << jsonBool(r.reverbFinite)
            << ", \"reverbSilentAfterReset\": " << jsonBool(r.reverbSilent) << "}";
    }
    out << "]},\n";

    out << "  \"zeroRenderAllocations\": {\"pass\": " << jsonBool(allocs.pass)
        << ", \"allocations\": " << allocs.allocations
        << ", \"renderedSeconds\": " << jsonNumber(allocs.renderedSeconds) << "},\n";

    out << "  \"stealPolicy\": {\"pass\": " << jsonBool(steals.pass)
        << ", \"quietestStolen\": " << jsonBool(steals.quietestStolen)
        << ", \"releasedStolenFirst\": " << jsonBool(steals.releasedStolenFirst)
        << ", \"steals\": " << steals.steals << ", \"activeAfter\": " << steals.activeAfter
        << ", \"ghostsAfterFade\": " << steals.ghostsAfterFade
        << ", \"finite\": " << jsonBool(steals.finite) << "},\n";

    out << "  \"tailFlushing\": {\"pass\": " << jsonBool(tailsPass) << ", \"lanes\": [";
    for (size_t i = 0; i < laneTails.size(); ++i) {
        const auto& t = laneTails[i];
        out << (i ? ", " : "") << "{\"lane\": " << t.lane << ", \"pass\": " << jsonBool(t.pass)
            << ", \"freed\": " << jsonBool(t.freed) << ", \"freedAtSeconds\": " << jsonNumber(t.freedAtSeconds)
            << ", \"preFreeTailPeak\": " << jsonNumber(t.preFreeTailPeak)
            << ", \"endTailPeak\": " << jsonNumber(t.endTailPeak) << "}";
    }
    out << "], \"heldPianoC7\": {\"pass\": " << jsonBool(heldTail.pass) << ", \"freed\": "
        << jsonBool(heldTail.freed) << ", \"freedAtSeconds\": " << jsonNumber(heldTail.freedAtSeconds)
        << ", \"preFreeTailPeak\": " << jsonNumber(heldTail.preFreeTailPeak)
        << ", \"endTailPeak\": " << jsonNumber(heldTail.endTailPeak) << "}, \"reverb\": [";
    for (size_t i = 0; i < reverbTails.size(); ++i) {
        const auto& t = reverbTails[i];
        out << (i ? ", " : "") << "{\"name\": " << jsonString(t.name)
            << ", \"pass\": " << jsonBool(t.pass) << ", \"rt60Config\": " << jsonNumber(t.rt60Config)
            << ", \"lastAboveMinus100Seconds\": " << jsonNumber(t.lastAboveMinus100Seconds)
            << ", \"endTailPeak\": " << jsonNumber(t.endTailPeak)
            << ", \"statePeak\": " << jsonNumber(t.statePeak)
            << ", \"finite\": " << jsonBool(t.finite) << "}";
    }
    out << "]},\n";

    out << "  \"dcOffset\": {\"pass\": " << jsonBool(dcPass) << ", \"lanes\": [";
    for (size_t i = 0; i < dcs.size(); ++i) {
        const auto& d = dcs[i];
        out << (i ? ", " : "") << "{\"lane\": " << d.lane << ", \"pass\": " << jsonBool(d.pass)
            << ", \"mean\": " << jsonNumber(d.mean) << ", \"meanDb\": " << jsonNumber(d.meanDb) << "}";
    }
    out << "]},\n";

    out << "  \"stress200NotesPerSecond\": {\"pass\": " << jsonBool(stress.pass)
        << ", \"notes\": " << stress.notes << ", \"durationSeconds\": " << jsonNumber(stress.durationSeconds)
        << ", \"peak\": " << jsonNumber(stress.peak) << ", \"nonFinite\": " << stress.nonFinite
        << ", \"allEventsApplied\": " << jsonBool(stress.allEventsApplied)
        << ", \"activeVoices\": " << stress.activeVoices << ", \"steals\": " << stress.steals << "},\n";

    out << "  \"noteSoak10000\": {\"pass\": " << jsonBool(soak.pass)
        << ", \"notes\": " << soak.notes << ", \"audioSeconds\": " << jsonNumber(soak.audioSeconds)
        << ", \"wallSeconds\": " << jsonNumber(soak.wallSeconds)
        << ", \"rssBeforeMb\": " << jsonNumber(soak.rssBeforeMb, 6)
        << ", \"rssAfterMb\": " << jsonNumber(soak.rssAfterMb, 6)
        << ", \"rssGrowthMb\": " << jsonNumber(soak.rssGrowthMb, 6)
        << ", \"nonFinite\": " << soak.nonFinite << ", \"peak\": " << jsonNumber(soak.peak)
        << ", \"steals\": " << soak.steals << ", \"allEventsApplied\": " << jsonBool(soak.allEventsApplied)
        << "}\n";
    out << "}\n";
    out.close();

    std::cout << "Core checks " << (allPass ? "PASS" : "FAIL") << "; wrote " << outFile << "\n";
    return allPass ? 0 : 1;
}

} // namespace harness
