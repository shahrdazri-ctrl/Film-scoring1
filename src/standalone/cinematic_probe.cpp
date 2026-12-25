// Cinematic probe: renders the five cinematic factory presets (7..11) through
// the real PrototypeEngine::applyPreset() + reset() path, including procedural
// reverb, lane mix and the master output chain. Output WAVs are 32-bit float
// stereo. The first `outputLatencySamples` rendered frames (master limiter
// look-ahead) are trimmed so the written audio is time-aligned with the score.
//
// Clip families:
//   perf_XX_slug.wav        representative performance clip for listening tests
//   push_XX_slug.wav        the same score with outputGain x push factor (limiter audit)
//   velocity_XX_soft/hard   soft and hard single-note playability probes
//   macro_XX_macro_lo/hi    each macro at 0.0 and 1.0 (macro response audit)

#include "harness.h"

#include "core/engine.h"
#include "core/preset.h"
#include "core/wav.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace proto;

constexpr int kSr = 48000;
constexpr int kBuffer = 128;
constexpr float kPushGainMultiplier = 4.0f;
constexpr int kPerformancePresetCount = 5;

struct EventSpec {
    double startSeconds = 0.0;
    int midi = 60;
    float velocity = 0.8f;
    double holdSeconds = 1.0;
};

struct PerfDef {
    int presetIndex = 7;
    double seconds = 10.0;
    std::vector<EventSpec> events;
};

struct ClipRecord {
    std::string file;
    std::string kind; // performance, pushed, velocity, macro
    int presetIndex = 7;
    std::string presetName;
    double seconds = 0.0;
    int frames = 0;
    double maxLimiterReductionDb = 0.0;
    double maxCompressorReductionDb = 0.0;
    int latencySamples = 0;
    std::vector<EventSpec> events;
    // Velocity probes.
    float velocity = 0.0f;
    std::string velocityKind;
    // Macro probes.
    int macroIndex = -1;
    std::string macroName;
    float macroValue = 0.5f;
    std::string macroExtreme;
};

uint64_t framesAt(double seconds) {
    return static_cast<uint64_t>(std::llround(seconds * kSr));
}

std::string presetSlug(int index) {
    switch (index) {
    case 7:
        return "black_tide";
    case 8:
        return "suspended_floor";
    case 9:
        return "ascent_engine";
    case 10:
        return "passing_front";
    default:
        return "monolith_fall";
    }
}

int representativeMidi(int presetIndex) {
    switch (presetIndex) {
    case 7:
        return 36;
    case 8:
        return 38;
    case 9:
        return 48;
    case 10:
        return 72;
    default:
        return 28;
    }
}

PerfDef performanceDef(int presetIndex) {
    PerfDef def;
    def.presetIndex = presetIndex;
    switch (presetIndex) {
    case 7: // Black Tide: low drone with an added fifth entering slowly.
        def.seconds = 14.0;
        def.events = {{0.25, 36, 0.92f, 9.0}, {2.0, 43, 0.72f, 6.0}};
        break;
    case 8: // Suspended Floor: tritone tension bed, pulse active while held.
        def.seconds = 14.0;
        def.events = {{0.25, 38, 0.92f, 9.0}, {2.0, 44, 0.72f, 6.0}};
        break;
    case 9: // Ascent Engine: one full 8 s rise, then release.
        def.seconds = 12.0;
        def.events = {{0.20, 48, 0.92f, 8.6}};
        break;
    case 10: // Passing Front: three passes at three registers.
        def.seconds = 10.5;
        def.events = {{0.20, 72, 0.88f, 3.0}, {3.40, 60, 0.90f, 3.0}, {6.60, 79, 0.88f, 3.0}};
        break;
    default: // 11: Monolith Fall: three impacts with decreasing then rising weight.
        def.seconds = 12.5;
        def.events = {{0.20, 26, 0.95f, 1.0}, {3.40, 26, 0.82f, 1.0}, {6.60, 31, 0.90f, 1.0}};
        break;
    }
    return def;
}

struct RenderStats {
    double limiterReductionDb = 0.0;
    double compressorReductionDb = 0.0;
    int latencySamples = 0;
};

RenderStats renderAligned(PrototypeEngine& engine, const EnginePreset& preset,
                          const std::vector<EventSpec>& events, int totalFrames,
                          std::vector<float>& outL, std::vector<float>& outR) {
    engine.applyPreset(preset, 0.0);
    engine.reset();
    engine.clearEvents();
    for (const EventSpec& event : events) {
        engine.scheduleNote(framesAt(event.startSeconds), kLanePiano, event.midi, event.velocity,
                            framesAt(event.holdSeconds));
    }
    const int latency = std::max(0, engine.outputLatencySamples());
    const size_t rawFrames = static_cast<size_t>(totalFrames) + static_cast<size_t>(latency);
    std::vector<float> rawL(rawFrames, 0.0f);
    std::vector<float> rawR(rawFrames, 0.0f);
    size_t pos = 0;
    while (pos < rawFrames) {
        const int chunk = static_cast<int>(std::min<size_t>(kBuffer, rawFrames - pos));
        engine.renderAdd(rawL.data() + pos, rawR.data() + pos, chunk);
        pos += static_cast<size_t>(chunk);
    }
    outL.assign(rawL.begin() + latency, rawL.begin() + latency + totalFrames);
    outR.assign(rawR.begin() + latency, rawR.begin() + latency + totalFrames);
    RenderStats stats;
    stats.limiterReductionDb = engine.masterChain().maxLimiterReductionDb();
    stats.compressorReductionDb = engine.masterChain().maxCompressorReductionDb();
    stats.latencySamples = latency;
    return stats;
}

void writeEventsJson(std::ostream& out, const std::vector<EventSpec>& events) {
    out << "[";
    for (size_t i = 0; i < events.size(); ++i) {
        const EventSpec& e = events[i];
        out << (i ? ", " : "") << "{\"startSeconds\": " << harness::jsonNumber(e.startSeconds)
            << ", \"midi\": " << e.midi << ", \"velocity\": " << harness::jsonNumber(e.velocity)
            << ", \"holdSeconds\": " << harness::jsonNumber(e.holdSeconds) << "}";
    }
    out << "]";
}

void writeClipRecord(std::ostream& out, const ClipRecord& c) {
    out << "{\"file\": " << harness::jsonString(c.file) << ", \"kind\": " << harness::jsonString(c.kind)
        << ", \"presetIndex\": " << c.presetIndex << ", \"presetName\": " << harness::jsonString(c.presetName)
        << ", \"seconds\": " << harness::jsonNumber(c.seconds) << ", \"frames\": " << c.frames
        << ", \"latencySamples\": " << c.latencySamples
        << ", \"maxLimiterReductionDb\": " << harness::jsonNumber(c.maxLimiterReductionDb, 4)
        << ", \"maxCompressorReductionDb\": " << harness::jsonNumber(c.maxCompressorReductionDb, 4)
        << ", \"events\": ";
    writeEventsJson(out, c.events);
    if (c.kind == "velocity") {
        out << ", \"velocityKind\": " << harness::jsonString(c.velocityKind)
            << ", \"velocity\": " << harness::jsonNumber(c.velocity);
    }
    if (c.kind == "macro") {
        out << ", \"macroIndex\": " << c.macroIndex << ", \"macroName\": " << harness::jsonString(c.macroName)
            << ", \"macroExtreme\": " << harness::jsonString(c.macroExtreme)
            << ", \"macroValue\": " << harness::jsonNumber(c.macroValue);
    }
    out << "}";
}

void writeCinematicJson(std::ostream& out, const CinematicParams& c) {
    out << "{\"enabled\": " << (c.enabled ? "true" : "false")
        << ", \"mode\": " << harness::jsonString(cinematicModeName(c.mode))
        << ", \"outputLevel\": " << harness::jsonNumber(c.outputLevel)
        << ", \"brightness\": " << harness::jsonNumber(c.brightness)
        << ", \"motion\": " << harness::jsonNumber(c.motion)
        << ", \"noiseMix\": " << harness::jsonNumber(c.noiseMix)
        << ", \"subMix\": " << harness::jsonNumber(c.subMix)
        << ", \"metallicMix\": " << harness::jsonNumber(c.metallicMix)
        << ", \"drive\": " << harness::jsonNumber(c.drive)
        << ", \"width\": " << harness::jsonNumber(c.width)
        << ", \"attackSeconds\": " << harness::jsonNumber(c.attackSeconds)
        << ", \"releaseSeconds\": " << harness::jsonNumber(c.releaseSeconds)
        << ", \"durationSeconds\": " << harness::jsonNumber(c.durationSeconds)
        << ", \"rateHz\": " << harness::jsonNumber(c.rateHz)
        << ", \"clusterSemitones\": " << harness::jsonNumber(c.clusterSemitones)
        << ", \"detuneCents\": " << harness::jsonNumber(c.detuneCents)
        << ", \"pitchStartSemitones\": " << harness::jsonNumber(c.pitchStartSemitones)
        << ", \"pitchEndSemitones\": " << harness::jsonNumber(c.pitchEndSemitones)
        << ", \"sweepStartHz\": " << harness::jsonNumber(c.sweepStartHz)
        << ", \"sweepEndHz\": " << harness::jsonNumber(c.sweepEndHz)
        << ", \"formantHz\": " << harness::jsonNumber(c.formantHz)
        << ", \"panTravel\": " << harness::jsonNumber(c.panTravel) << "}";
}

void writeMasterJson(std::ostream& out, const MasterChainConfig& m) {
    out << "{\"enabled\": " << (m.enabled ? "true" : "false")
        << ", \"highPassHz\": " << harness::jsonNumber(m.highPassHz)
        << ", \"lowShelfHz\": " << harness::jsonNumber(m.lowShelfHz)
        << ", \"lowShelfGainDb\": " << harness::jsonNumber(m.lowShelfGainDb)
        << ", \"midHz\": " << harness::jsonNumber(m.midHz)
        << ", \"midQ\": " << harness::jsonNumber(m.midQ)
        << ", \"midGainDb\": " << harness::jsonNumber(m.midGainDb)
        << ", \"highShelfHz\": " << harness::jsonNumber(m.highShelfHz)
        << ", \"highShelfGainDb\": " << harness::jsonNumber(m.highShelfGainDb)
        << ", \"compressorEnabled\": " << (m.compressorEnabled ? "true" : "false")
        << ", \"compressorThresholdDb\": " << harness::jsonNumber(m.compressorThresholdDb)
        << ", \"compressorRatio\": " << harness::jsonNumber(m.compressorRatio)
        << ", \"compressorAttackMs\": " << harness::jsonNumber(m.compressorAttackMs)
        << ", \"compressorReleaseMs\": " << harness::jsonNumber(m.compressorReleaseMs)
        << ", \"compressorKneeDb\": " << harness::jsonNumber(m.compressorKneeDb)
        << ", \"compressorMakeupDb\": " << harness::jsonNumber(m.compressorMakeupDb)
        << ", \"monoBassEnabled\": " << (m.monoBassEnabled ? "true" : "false")
        << ", \"monoBassHz\": " << harness::jsonNumber(m.monoBassHz)
        << ", \"limiterEnabled\": " << (m.limiterEnabled ? "true" : "false")
        << ", \"limiterCeilingDb\": " << harness::jsonNumber(m.limiterCeilingDb)
        << ", \"limiterLookaheadMs\": " << harness::jsonNumber(m.limiterLookaheadMs)
        << ", \"limiterReleaseMs\": " << harness::jsonNumber(m.limiterReleaseMs)
        << ", \"outputTrimDb\": " << harness::jsonNumber(m.outputTrimDb) << "}";
}

} // namespace

int main(int argc, char** argv) {
    std::string outDir = "artifacts/prototype/cinematic";
    std::string metaPath = "artifacts/prototype/cinematic_probe.json";
    std::string gainOverrides;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--outdir" && i + 1 < argc) {
            outDir = argv[++i];
        } else if (arg == "--meta" && i + 1 < argc) {
            metaPath = argv[++i];
        } else if (arg == "--gains" && i + 1 < argc) {
            // Calibration helper: "7=0.5,8=0.6,..." overrides preset outputGain.
            gainOverrides = argv[++i];
        } else {
            std::cerr << "Usage: film_cinematic_probe [--outdir DIR] [--meta FILE] [--gains 7=x,...]\n";
            return 2;
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (!std::filesystem::exists(outDir)) {
        std::cerr << "Cannot create output directory " << outDir << "\n";
        return 1;
    }
    if (std::filesystem::path(metaPath).has_parent_path()) {
        std::filesystem::create_directories(std::filesystem::path(metaPath).parent_path(), ec);
    }

    float gainOverride[12] = {0.0f};
    bool hasGainOverride[12] = {false};
    if (!gainOverrides.empty()) {
        size_t pos = 0;
        while (pos < gainOverrides.size()) {
            size_t comma = gainOverrides.find(',', pos);
            if (comma == std::string::npos) {
                comma = gainOverrides.size();
            }
            const std::string item = gainOverrides.substr(pos, comma - pos);
            const size_t eq = item.find('=');
            if (eq != std::string::npos) {
                const int index = std::atoi(item.substr(0, eq).c_str());
                const float value = static_cast<float>(std::atof(item.substr(eq + 1).c_str()));
                if (index >= kCinematicPresetStart && index < kPresetCount && std::isfinite(value) && value > 0.0f) {
                    gainOverride[index] = value;
                    hasGainOverride[index] = true;
                }
            }
            pos = comma + 1;
        }
    }

    auto makeCalibratedPreset = [&](int index) {
        EnginePreset preset = makePreset(index);
        if (hasGainOverride[index]) {
            preset.outputGain = std::clamp(gainOverride[index], 0.0f, 4.0f);
        }
        return preset;
    };

    std::vector<ClipRecord> clips;
    std::vector<PerfDef> perfDefs;
    for (int index = kCinematicPresetStart; index < kPresetCount; ++index) {
        perfDefs.push_back(performanceDef(index));
    }

    // Performance and pushed clips.
    for (const PerfDef& def : perfDefs) {
        const int totalFrames = static_cast<int>(framesAt(def.seconds));
        {
            EngineConfig cfg;
            cfg.sampleRate = kSr;
            PrototypeEngine engine(cfg);
            std::vector<float> l;
            std::vector<float> r;
            const RenderStats stats = renderAligned(engine, makeCalibratedPreset(def.presetIndex),
                                                    def.events, totalFrames, l, r);
            ClipRecord clip;
            clip.file = "perf_" + std::to_string(def.presetIndex) + "_" + presetSlug(def.presetIndex) + ".wav";
            clip.kind = "performance";
            clip.presetIndex = def.presetIndex;
            clip.presetName = presetName(def.presetIndex);
            clip.seconds = def.seconds;
            clip.frames = totalFrames;
            clip.maxLimiterReductionDb = stats.limiterReductionDb;
            clip.maxCompressorReductionDb = stats.compressorReductionDb;
            clip.latencySamples = stats.latencySamples;
            clip.events = def.events;
            if (!writeWavFloat32(outDir + "/" + clip.file, l, r, kSr)) {
                std::cerr << "Cannot write " << clip.file << "\n";
                return 1;
            }
            clips.push_back(clip);
        }
        {
            EnginePreset pushed = makeCalibratedPreset(def.presetIndex);
            pushed.outputGain = std::clamp(pushed.outputGain * kPushGainMultiplier, 0.0f, 4.0f);
            std::vector<EventSpec> hotEvents = def.events;
            for (EventSpec& e : hotEvents) {
                e.velocity = 1.0f;
            }
            EngineConfig cfg;
            cfg.sampleRate = kSr;
            PrototypeEngine engine(cfg);
            std::vector<float> l;
            std::vector<float> r;
            const RenderStats stats = renderAligned(engine, pushed, hotEvents, totalFrames, l, r);
            ClipRecord clip;
            clip.file = "push_" + std::to_string(def.presetIndex) + "_" + presetSlug(def.presetIndex) + ".wav";
            clip.kind = "pushed";
            clip.presetIndex = def.presetIndex;
            clip.presetName = presetName(def.presetIndex);
            clip.seconds = def.seconds;
            clip.frames = totalFrames;
            clip.maxLimiterReductionDb = stats.limiterReductionDb;
            clip.maxCompressorReductionDb = stats.compressorReductionDb;
            clip.latencySamples = stats.latencySamples;
            clip.events = hotEvents;
            if (!writeWavFloat32(outDir + "/" + clip.file, l, r, kSr)) {
                std::cerr << "Cannot write " << clip.file << "\n";
                return 1;
            }
            clips.push_back(clip);
        }
    }

    // Velocity playability probes.
    for (int index = kCinematicPresetStart; index < kPresetCount; ++index) {
        const int midi = representativeMidi(index);
        const double clipSeconds = 5.0;
        const int totalFrames = static_cast<int>(framesAt(clipSeconds));
        const std::vector<EventSpec> events = {{0.05, midi, 0.0f, 4.0}};
        struct VelocityDef {
            const char* kind;
            float velocity;
        };
        const VelocityDef velocities[] = {{"soft", 0.25f}, {"hard", 0.95f}};
        for (const VelocityDef& v : velocities) {
            std::vector<EventSpec> velocityEvents = events;
            velocityEvents[0].velocity = v.velocity;
            EngineConfig cfg;
            cfg.sampleRate = kSr;
            PrototypeEngine engine(cfg);
            std::vector<float> l;
            std::vector<float> r;
            const RenderStats stats = renderAligned(engine, makeCalibratedPreset(index), velocityEvents,
                                                    totalFrames, l, r);
            ClipRecord clip;
            clip.file = "velocity_" + std::to_string(index) + "_" + presetSlug(index) + "_" + v.kind + ".wav";
            clip.kind = "velocity";
            clip.presetIndex = index;
            clip.presetName = presetName(index);
            clip.seconds = clipSeconds;
            clip.frames = totalFrames;
            clip.maxLimiterReductionDb = stats.limiterReductionDb;
            clip.maxCompressorReductionDb = stats.compressorReductionDb;
            clip.latencySamples = stats.latencySamples;
            clip.events = velocityEvents;
            clip.velocity = v.velocity;
            clip.velocityKind = v.kind;
            if (!writeWavFloat32(outDir + "/" + clip.file, l, r, kSr)) {
                std::cerr << "Cannot write " << clip.file << "\n";
                return 1;
            }
            clips.push_back(clip);
        }
    }

    // Macro response probes: every macro at 0.0 and 1.0 for every preset.
    for (int index = kCinematicPresetStart; index < kPresetCount; ++index) {
        const int midi = representativeMidi(index);
        const double clipSeconds = 2.4;
        const int totalFrames = static_cast<int>(framesAt(clipSeconds));
        const std::vector<EventSpec> events = {{0.05, midi, 0.50f, 2.6}};
        for (int macroIndex = 0; macroIndex < kMacroCount; ++macroIndex) {
            for (int extreme = 0; extreme < 2; ++extreme) {
                const float value = extreme == 0 ? 0.0f : 1.0f;
                std::array<float, kMacroCount> macros{};
                macros.fill(0.5f);
                macros[static_cast<size_t>(macroIndex)] = value;
                EnginePreset preset = makeCalibratedPreset(index);
                preset = presetWithMacros(preset, macros);
                EngineConfig cfg;
                cfg.sampleRate = kSr;
                PrototypeEngine engine(cfg);
                std::vector<float> l;
                std::vector<float> r;
                const RenderStats stats = renderAligned(engine, preset, events, totalFrames, l, r);
                const std::string macroSlug = [&]() {
                    std::string s = macroName(static_cast<MacroId>(macroIndex));
                    for (char& c : s) {
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    }
                    return s;
                }();
                ClipRecord clip;
                clip.file = "macro_" + std::to_string(index) + "_" + presetSlug(index) + "_" + macroSlug +
                            (extreme == 0 ? "_lo.wav" : "_hi.wav");
                clip.kind = "macro";
                clip.presetIndex = index;
                clip.presetName = presetName(index);
                clip.seconds = clipSeconds;
                clip.frames = totalFrames;
                clip.maxLimiterReductionDb = stats.limiterReductionDb;
                clip.maxCompressorReductionDb = stats.compressorReductionDb;
                clip.latencySamples = stats.latencySamples;
                clip.events = events;
                clip.macroIndex = macroIndex;
                clip.macroName = macroName(static_cast<MacroId>(macroIndex));
                clip.macroValue = value;
                clip.macroExtreme = extreme == 0 ? "low" : "high";
                if (!writeWavFloat32(outDir + "/" + clip.file, l, r, kSr)) {
                    std::cerr << "Cannot write " << clip.file << "\n";
                    return 1;
                }
                clips.push_back(clip);
            }
        }
    }

    std::ofstream meta(metaPath);
    if (!meta) {
        std::cerr << "Cannot write " << metaPath << "\n";
        return 1;
    }
    meta << "{\n";
    meta << "  \"sampleRate\": " << kSr << ",\n";
    meta << "  \"generatedBy\": \"film_cinematic_probe\",\n";
    meta << "  \"enginePath\": \"PrototypeEngine::applyPreset\",\n";
    meta << "  \"bufferSize\": " << kBuffer << ",\n";
    meta << "  \"pushGainMultiplier\": " << harness::jsonNumber(kPushGainMultiplier) << ",\n";
    meta << "  \"latencyTrimmed\": true,\n";
    meta << "  \"method\": \"Cinematic presets 7-11 rendered through PrototypeEngine::applyPreset() with procedural FDN reverb, lane mix and the master output chain. Each performance clip is time-aligned by trimming the limiter look-ahead latency. Pushed clips replay the same score with outputGain multiplied by pushGainMultiplier and velocity 1.0. Velocity clips are soft (0.25) and hard (0.95) single notes held for 4.0 s. Macro clips set one macro to 0.0 or 1.0 from a neutral base and play a note at velocity 0.50 held past the 2.4 s clip so one-shot modes complete naturally. 32-bit float stereo. No samples, recorded impulse responses or sample-derived tables are used.\",\n";
    meta << "  \"presets\": [\n";
    for (int index = kCinematicPresetStart; index < kPresetCount; ++index) {
        const EnginePreset preset = makeCalibratedPreset(index);
        const PresetInfo info = presetInfo(index);
        meta << "    {\"index\": " << index << ", \"name\": " << harness::jsonString(presetName(index))
             << ", \"slug\": " << harness::jsonString(presetSlug(index))
             << ", \"role\": " << harness::jsonString(info.role)
             << ", \"description\": " << harness::jsonString(info.description)
             << ", \"space\": " << harness::jsonString(info.space)
             << ", \"keyGuidance\": " << harness::jsonString(info.keyGuidance)
             << ", \"family\": " << harness::jsonString(info.family)
             << ", \"articulation\": " << harness::jsonString(info.articulation)
             << ", \"outputGain\": " << harness::jsonNumber(preset.outputGain)
             << ", \"reverbWet\": " << harness::jsonNumber(preset.reverbWet)
             << ", \"width\": " << harness::jsonNumber(preset.width)
             << ", \"velocityExponent\": " << harness::jsonNumber(preset.velocityCurve.exponent)
             << ", \"cinematic\": ";
        writeCinematicJson(meta, preset.cinematic);
        meta << ", \"master\": ";
        writeMasterJson(meta, preset.master);
        meta << "}" << (index + 1 < kPresetCount ? "," : "") << "\n";
    }
    meta << "  ],\n";
    meta << "  \"clips\": [\n";
    for (size_t i = 0; i < clips.size(); ++i) {
        meta << "    ";
        writeClipRecord(meta, clips[i]);
        meta << (i + 1 < clips.size() ? "," : "") << "\n";
    }
    meta << "  ]\n";
    meta << "}\n";
    if (!meta) {
        std::cerr << "Failed while writing " << metaPath << "\n";
        return 1;
    }
    std::cout << "film_cinematic_probe: wrote " << clips.size() << " clips and " << metaPath << "\n";
    return 0;
}
