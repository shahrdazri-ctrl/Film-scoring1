// Preset-level realism probe (Suite B). Renders factory presets 0-6 through the
// real PrototypeEngine::applyPreset() + reset() path: blended presets 0-2 get
// solo-lane notes dry and wet, chords, tuning references, velocity and macro
// sweeps, sustain-pedal/shared-bus probes, repeated notes and reverb impulse
// responses; solo presets 3-6 get
// notes for their enabled lane, repeated notes on that lane and a disabled-lane
// silence probe. The legacy isolated-lane probe in realism.cpp is left
// unchanged. Output WAVs are 32-bit float stereo for low-level spectra.

#include "harness.h"

#include "core/engine.h"
#include "core/fdn16.h"
#include "core/preset.h"
#include "core/tuning.h"
#include "core/wav.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace proto;

constexpr int kSr = 48000;

uint64_t framesAt(double seconds, int sampleRate = kSr) {
    return static_cast<uint64_t>(std::llround(seconds * sampleRate));
}

std::string noteName(int midi) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int pc = ((midi % 12) + 12) % 12;
    const int octave = midi / 12 - 1;
    return std::string(names[pc]) + std::to_string(octave);
}

std::string spaceName(int presetIndex) {
    return std::string(presetInfo(presetIndex).space);
}

std::string spaceSlug(int presetIndex) {
    std::string slug = spaceName(presetIndex);
    for (char& c : slug) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return slug;
}

EngineConfig probeConfig(int sampleRate = kSr) {
    EngineConfig cfg;
    cfg.sampleRate = sampleRate;
    cfg.pianoVoices = 128;
    cfg.malletVoices = 48;
    cfg.membraneVoices = 48;
    cfg.pluckVoices = 48;
    cfg.reverbEnabled = false;
    cfg.reverbWet = 0.0f;
    return cfg;
}

EnginePreset probePreset(int presetIndex, bool wet) {
    EnginePreset preset = makePreset(presetIndex);
    if (!wet) {
        preset.reverbEnabled = false;
        preset.reverbWet = 0.0f;
    }
    return preset;
}

void appendGap(std::vector<float>& left, std::vector<float>& right, double seconds) {
    const size_t gap = static_cast<size_t>(framesAt(seconds));
    left.insert(left.end(), gap, 0.0f);
    right.insert(right.end(), gap, 0.0f);
}

void renderEngineBlocks(PrototypeEngine& engine, std::vector<float>& left, std::vector<float>& right) {
    const int total = static_cast<int>(left.size());
    int pos = 0;
    while (pos < total) {
        const int chunk = std::min(128, total - pos);
        engine.renderAdd(left.data() + pos, right.data() + pos, chunk);
        pos += chunk;
    }
}

struct NoteSpec {
    std::string name;
    std::string lane;
    int midi = 60;
    float velocity = 0.65f;
    double startSeconds = 0.0;
    double holdSeconds = 1.0;
    double tailSeconds = 0.3;
    double expectedHz = 0.0;
    double expectedCentsOffset = 0.0;
};

struct NoteProbeFile {
    std::string id;
    std::string file;
    std::string mode;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    std::vector<NoteSpec> notes;
};

void renderSingleNote(PrototypeEngine& engine, int lane, int midi, float velocity, double hold, double tail,
                      std::vector<float>& outL, std::vector<float>& outR, double& startSeconds) {
    engine.clearEvents();
    engine.reset();
    engine.scheduleNote(0, lane, midi, velocity, framesAt(hold));
    const size_t frames = static_cast<size_t>(framesAt(hold + tail));
    std::vector<float> segL(frames, 0.0f);
    std::vector<float> segR(frames, 0.0f);
    renderEngineBlocks(engine, segL, segR);
    startSeconds = static_cast<double>(outL.size()) / kSr;
    outL.insert(outL.end(), segL.begin(), segL.end());
    outR.insert(outR.end(), segR.begin(), segR.end());
    appendGap(outL, outR, 0.05);
}

void renderChord(PrototypeEngine& engine, const std::vector<int>& midis, double hold, double tail,
                 std::vector<float>& outL, std::vector<float>& outR, double& startSeconds) {
    engine.clearEvents();
    engine.reset();
    for (int midi : midis) {
        engine.scheduleNote(0, kLanePiano, midi, 0.7f, framesAt(hold));
    }
    const size_t frames = static_cast<size_t>(framesAt(hold + tail));
    std::vector<float> segL(frames, 0.0f);
    std::vector<float> segR(frames, 0.0f);
    renderEngineBlocks(engine, segL, segR);
    startSeconds = static_cast<double>(outL.size()) / kSr;
    outL.insert(outL.end(), segL.begin(), segL.end());
    outR.insert(outR.end(), segR.begin(), segR.end());
    appendGap(outL, outR, 0.05);
}

void renderMacroMix(PrototypeEngine& engine, float velocity, double hold, double tail,
                    std::vector<float>& outL, std::vector<float>& outR, double& startSeconds) {
    engine.clearEvents();
    engine.reset();
    engine.scheduleNote(0, kLanePiano, 60, velocity, framesAt(hold));
    engine.scheduleNote(0, kLaneMallet, 72, velocity, framesAt(hold));
    engine.scheduleNote(0, kLaneMembrane, 48, velocity, framesAt(hold));
    engine.scheduleNote(0, kLanePluck, 60, velocity, framesAt(hold));
    const size_t frames = static_cast<size_t>(framesAt(hold + tail));
    std::vector<float> segL(frames, 0.0f);
    std::vector<float> segR(frames, 0.0f);
    renderEngineBlocks(engine, segL, segR);
    startSeconds = static_cast<double>(outL.size()) / kSr;
    outL.insert(outL.end(), segL.begin(), segL.end());
    outR.insert(outR.end(), segR.begin(), segR.end());
    appendGap(outL, outR, 0.05);
}

struct ChordInterval {
    std::string name;
    int lowMidi = 0;
    int highMidi = 0;
    double expectedCents = 0.0;
};

struct ChordSpec {
    std::string name;
    double startSeconds = 0.0;
    double holdSeconds = 1.8;
    double tailSeconds = 0.3;
    std::vector<int> midis;
    std::vector<double> expectedHz;
    std::vector<ChordInterval> intervals;
};

struct ChordProbeFile {
    std::string file;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    std::vector<ChordSpec> chords;
};

struct TuningProbe {
    std::string file;
    std::string fullFile;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    int midi = 69;
    float velocity = 0.7f;
    double startSeconds = 0.0;
    double holdSeconds = 2.0;
    double tailSeconds = 0.2;
    double expectedHz = 440.0;
    double expectedCentsOffset = 0.0;
};

struct VelocityNote {
    float velocity = 0.2f;
    double startSeconds = 0.0;
};

struct VelocitySweep {
    std::string file;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    double dynamics = 0.5;
    double holdSeconds = 0.9;
    double tailSeconds = 0.2;
    int midi = 60;
    double expectedHz = 0.0;
    std::vector<VelocityNote> notes;
};

struct MacroNote {
    int macroIndex = 0;
    std::string macro;
    double value = 0.5;
    double startSeconds = 0.0;
    double holdSeconds = 0.8;
    double tailSeconds = 0.15;
    float velocity = 0.65f;
    int midi = 60;
    double expectedHz = 0.0;
};

struct MacroSweepFile {
    std::string file;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    std::vector<MacroNote> notes;
};

struct RepeatProbe {
    std::string probeId = "base";
    int sampleRate = kSr;
    std::string file;
    std::string referenceFile;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    int lane = kLaneMallet;
    std::string laneName;
    int midi = 72;
    float velocity = 0.65f;
    double holdSeconds = 0.8;
    double tailSeconds = 0.7;
    std::vector<double> startSeconds;
};

struct SilenceProbe {
    std::string file;
    std::string presetName;
    int presetIndex = 0;
    std::string lane;
    int midi = 60;
    float velocity = 0.8f;
    double holdSeconds = 0.3;
    double tailSeconds = 0.1;
};

struct SustainBusProbe {
    std::string upFile;
    std::string downFile;
    std::string busOffFile;
    std::string busOnFile;
    std::string presetName;
    std::string tuning;
    int presetIndex = 0;
    int midi = 60;
    float velocity = 0.70f;
    double holdSeconds = 0.5;
    double pedalUpSeconds = 1.0;
    double durationSeconds = 1.8;
};

struct IrProbe {
    std::string space;
    std::string file;
    std::string injection;
    int presetIndex = 0;
    ReverbConfig config;
};

void writeNoteJson(std::ostream& out, const NoteSpec& note) {
    out << "{\"name\": " << harness::jsonString(note.name) << ", \"lane\": " << harness::jsonString(note.lane)
        << ", \"midi\": " << note.midi << ", \"velocity\": " << harness::jsonNumber(note.velocity)
        << ", \"startSeconds\": " << harness::jsonNumber(note.startSeconds)
        << ", \"holdSeconds\": " << harness::jsonNumber(note.holdSeconds)
        << ", \"tailSeconds\": " << harness::jsonNumber(note.tailSeconds)
        << ", \"expectedHz\": " << harness::jsonNumber(note.expectedHz, 6)
        << ", \"expectedCentsOffset\": " << harness::jsonNumber(note.expectedCentsOffset, 6) << "}";
}

void writeReverbJson(std::ostream& out, const ReverbConfig& config) {
    out << "{\"rt60\": " << harness::jsonNumber(config.rt60)
        << ", \"size\": " << harness::jsonNumber(config.size)
        << ", \"damping\": " << harness::jsonNumber(config.damping)
        << ", \"preDelaySeconds\": " << harness::jsonNumber(config.preDelaySeconds)
        << ", \"diffusion\": " << harness::jsonNumber(config.diffusion)
        << ", \"modulationDepthMs\": " << harness::jsonNumber(config.modulationDepthMs)
        << ", \"modulationRateHz\": " << harness::jsonNumber(config.modulationRateHz)
        << ", \"lowCutHz\": " << harness::jsonNumber(config.lowCutHz)
        << ", \"inputGain\": " << harness::jsonNumber(config.inputGain)
        << ", \"outputGain\": " << harness::jsonNumber(config.outputGain)
        << ", \"earlyLevel\": " << harness::jsonNumber(config.earlyLevel)
        << ", \"earlyPattern\": " << config.earlyPattern
        << ", \"stereoInput\": " << (config.stereoInput ? "true" : "false")
        << ", \"baseDelays\": [";
    for (size_t i = 0; i < config.baseDelays.size(); ++i) {
        out << (i ? ", " : "") << config.baseDelays[i];
    }
    out << "]}";
}

} // namespace

int main(int argc, char** argv) {
    std::string outDir = "artifacts/prototype/preset_realism";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--outdir" || arg == "--out") && i + 1 < argc) {
            outDir = argv[++i];
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec) {
        std::cerr << "Cannot create output directory " << outDir << ": " << ec.message() << "\n";
        return 1;
    }

    bool writeOk = true;
    auto writeFileAt = [&](const std::string& name, const std::vector<float>& left,
                           const std::vector<float>& right, int sampleRate) {
        const std::string path = outDir + "/" + name;
        if (!writeWavFloat32(path, left, right, sampleRate)) {
            std::cerr << "Cannot write " << path << "\n";
            writeOk = false;
        } else {
            std::cout << name << "  " << static_cast<double>(left.size()) / sampleRate << " s\n";
        }
    };
    auto writeFile = [&](const std::string& name, const std::vector<float>& left,
                         const std::vector<float>& right) {
        writeFileAt(name, left, right, kSr);
    };
    auto tuningNameFor = [](int presetIndex) {
        return std::string(tuningTableName(makePreset(presetIndex).tuning));
    };

    PrototypeEngine engine(probeConfig());

    std::vector<NoteProbeFile> noteProbes;
    struct LaneProbe {
        const char* name;
        int lane;
        int midiLow;
        int midiHigh;
        double hold;
        double tail;
    };
    const LaneProbe lanes[] = {
        {"piano", kLanePiano, 60, 72, 1.6, 0.4},
        {"mallet", kLaneMallet, 60, 72, 1.1, 0.35},
        {"membrane", kLaneMembrane, 36, 48, 0.9, 0.30},
        {"pluck", kLanePluck, 48, 60, 1.3, 0.35},
    };
    const char* velocityNames[3] = {"soft", "medium", "hard"};
    const float velocities[3] = {0.30f, 0.65f, 0.90f};

    for (int presetIndex = 0; presetIndex < kPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        for (int modeIndex = 0; modeIndex < 2; ++modeIndex) {
            const bool wet = modeIndex == 1;
            const std::string mode = wet ? "wet" : "dry";
            const std::string file = "preset" + std::to_string(presetIndex) + "_" + spaceSlug(presetIndex) +
                                     "_notes_" + mode + ".wav";
            engine.applyPreset(probePreset(presetIndex, wet), 0.0);
            engine.reset();
            std::vector<float> outL;
            std::vector<float> outR;
            std::vector<NoteSpec> notes;
            for (const LaneProbe& lane : lanes) {
                if (!preset.lanes[static_cast<size_t>(lane.lane)].enabled) {
                    continue; // solo presets render only their enabled lane
                }
                for (int reg = 0; reg < 2; ++reg) {
                    const int midi = reg == 0 ? lane.midiLow : lane.midiHigh;
                    for (int v = 0; v < 3; ++v) {
                        NoteSpec note;
                        note.name = std::string(lane.name) + "_" + noteName(midi) + "_" + velocityNames[v];
                        note.lane = lane.name;
                        note.midi = midi;
                        note.velocity = velocities[v];
                        note.holdSeconds = lane.hold;
                        note.tailSeconds = lane.tail;
                        note.expectedHz = tuningFrequencyHz(preset.tuning, midi);
                        note.expectedCentsOffset = tuningCentsOffset(preset.tuning, midi);
                        renderSingleNote(engine, lane.lane, midi, note.velocity, note.holdSeconds,
                                         note.tailSeconds, outL, outR, note.startSeconds);
                        notes.push_back(note);
                    }
                }
            }
            writeFile(file, outL, outR);
            noteProbes.push_back(NoteProbeFile{
                "preset" + std::to_string(presetIndex) + "_" + mode, file, mode, presetName(presetIndex),
                tuningNameFor(presetIndex), presetIndex, notes});
        }
    }

    std::vector<ChordProbeFile> chordProbes;
    struct ChordDef {
        const char* name;
        int midis[3];
    };
    const ChordDef chordDefs[] = {
        {"C_major", {60, 64, 67}},
        {"A_major", {69, 73, 76}},
        {"A_flat_major", {68, 72, 75}},
    };
    for (int presetIndex = 0; presetIndex < kBlendedPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        const std::string file = "preset" + std::to_string(presetIndex) + "_chords_dry.wav";
        engine.applyPreset(probePreset(presetIndex, false), 0.0);
        engine.reset();
        std::vector<float> outL;
        std::vector<float> outR;
        ChordProbeFile probe;
        probe.file = file;
        probe.presetName = presetName(presetIndex);
        probe.tuning = tuningNameFor(presetIndex);
        probe.presetIndex = presetIndex;
        for (const ChordDef& def : chordDefs) {
            ChordSpec chord;
            chord.name = def.name;
            chord.midis = {def.midis[0], def.midis[1], def.midis[2]};
            chord.holdSeconds = 1.8;
            chord.tailSeconds = 0.3;
            for (int midi : chord.midis) {
                chord.expectedHz.push_back(tuningFrequencyHz(preset.tuning, midi));
            }
            for (size_t a = 0; a < chord.midis.size(); ++a) {
                for (size_t b = a + 1; b < chord.midis.size(); ++b) {
                    ChordInterval interval;
                    interval.name = noteName(chord.midis[a]) + "-" + noteName(chord.midis[b]);
                    interval.lowMidi = chord.midis[a];
                    interval.highMidi = chord.midis[b];
                    const double lowHz = tuningFrequencyHz(preset.tuning, chord.midis[a]);
                    const double highHz = tuningFrequencyHz(preset.tuning, chord.midis[b]);
                    interval.expectedCents = 1200.0 * std::log2(highHz / lowHz);
                    chord.intervals.push_back(interval);
                }
            }
            renderChord(engine, chord.midis, chord.holdSeconds, chord.tailSeconds, outL, outR,
                        chord.startSeconds);
            probe.chords.push_back(chord);
        }
        writeFile(file, outL, outR);
        chordProbes.push_back(probe);
    }

    std::vector<TuningProbe> tuningProbes;
    for (int presetIndex = 0; presetIndex < kBlendedPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        TuningProbe probe;
        probe.file = "preset" + std::to_string(presetIndex) + "_tuning_ref.wav";
        probe.presetName = presetName(presetIndex);
        probe.tuning = tuningNameFor(presetIndex);
        probe.presetIndex = presetIndex;
        probe.midi = 69;
        probe.velocity = 0.70f;
        probe.holdSeconds = 2.0;
        probe.tailSeconds = 0.2;
        probe.expectedHz = tuningFrequencyHz(preset.tuning, 69);
        probe.expectedCentsOffset = tuningCentsOffset(preset.tuning, 69);
        // Calibration probe isolates the tuned fundamental: unison twins and
        // hammer noise are disabled so beating cannot bias the pitch estimate.
        EnginePreset tuningPreset = probePreset(presetIndex, false);
        tuningPreset.piano.unisonLevelScale = 0.0f;
        tuningPreset.piano.hammerNoise = false;
        tuningPreset.piano.twinPhaseRandom = 0.0f;
        engine.applyPreset(tuningPreset, 0.0);
        engine.reset();
        std::vector<float> outL;
        std::vector<float> outR;
        renderSingleNote(engine, kLanePiano, probe.midi, probe.velocity, probe.holdSeconds,
                         probe.tailSeconds, outL, outR, probe.startSeconds);
        writeFile(probe.file, outL, outR);

        // Diagnostic only: the full shipped preset sound (twins and hammer
        // noise enabled) so the analyzer can report beating-induced bias
        // separately from the isolated calibration probe above.
        probe.fullFile = "preset" + std::to_string(presetIndex) + "_tuning_full.wav";
        engine.applyPreset(probePreset(presetIndex, false), 0.0);
        engine.reset();
        std::vector<float> fullL;
        std::vector<float> fullR;
        double fullStart = 0.0;
        renderSingleNote(engine, kLanePiano, probe.midi, probe.velocity, probe.holdSeconds,
                         probe.tailSeconds, fullL, fullR, fullStart);
        writeFile(probe.fullFile, fullL, fullR);
        tuningProbes.push_back(probe);
    }

    std::vector<SustainBusProbe> sustainBusProbes;
    for (int presetIndex = 0; presetIndex < kBlendedPresetCount; ++presetIndex) {
        SustainBusProbe probe;
        const std::string base = "preset" + std::to_string(presetIndex);
        probe.upFile = base + "_pedal_up.wav";
        probe.downFile = base + "_pedal_down.wav";
        probe.busOffFile = base + "_bus_off.wav";
        // The bus-on render is the same preset/events as the pedal-down render.
        probe.busOnFile = probe.downFile;
        probe.presetName = presetName(presetIndex);
        probe.tuning = tuningNameFor(presetIndex);
        probe.presetIndex = presetIndex;
        EnginePreset dryPreset = probePreset(presetIndex, false);
        EnginePreset busOffPreset = dryPreset;
        busOffPreset.piano.sympatheticLevel = 0.0f;
        auto renderPedalProbe = [&](const EnginePreset& preset, bool pedalDown,
                                    std::vector<float>& outL, std::vector<float>& outR) {
            engine.applyPreset(preset, 0.0);
            engine.clearEvents();
            engine.reset();
            if (pedalDown) {
                engine.scheduleSustainPedal(0, true);
                engine.scheduleSustainPedal(framesAt(probe.pedalUpSeconds), false);
            }
            engine.scheduleNote(0, kLanePiano, probe.midi, probe.velocity, framesAt(probe.holdSeconds));
            const int total = static_cast<int>(framesAt(probe.durationSeconds));
            outL.assign(static_cast<size_t>(total), 0.0f);
            outR.assign(static_cast<size_t>(total), 0.0f);
            renderEngineBlocks(engine, outL, outR);
        };
        std::vector<float> upL, upR, downL, downR, offL, offR;
        renderPedalProbe(dryPreset, false, upL, upR);
        writeFile(probe.upFile, upL, upR);
        renderPedalProbe(dryPreset, true, downL, downR);
        writeFile(probe.downFile, downL, downR);
        renderPedalProbe(busOffPreset, true, offL, offR);
        writeFile(probe.busOffFile, offL, offR);
        sustainBusProbes.push_back(probe);
    }

    std::vector<VelocitySweep> velocitySweeps;
    const double dynamicsValues[3] = {0.0, 0.5, 1.0};
    const int dynamicsCodes[3] = {0, 50, 100};
    const float sweepVelocities[5] = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
    for (int presetIndex = 0; presetIndex < kBlendedPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        for (int d = 0; d < 3; ++d) {
            VelocitySweep sweep;
            char suffix[32];
            std::snprintf(suffix, sizeof(suffix), "_dyn_%03d.wav", dynamicsCodes[d]);
            sweep.file = "preset" + std::to_string(presetIndex) + "_velocity" + suffix;
            sweep.presetName = presetName(presetIndex);
            sweep.tuning = tuningNameFor(presetIndex);
            sweep.presetIndex = presetIndex;
            sweep.dynamics = dynamicsValues[d];
            sweep.holdSeconds = 0.9;
            sweep.tailSeconds = 0.2;
            sweep.midi = 60;
            sweep.expectedHz = tuningFrequencyHz(preset.tuning, 60);
            engine.applyPreset(probePreset(presetIndex, false), 0.0);
            engine.setMacro(MacroId::Dynamics, static_cast<float>(sweep.dynamics));
            engine.reset();
            std::vector<float> outL;
            std::vector<float> outR;
            for (float velocity : sweepVelocities) {
                VelocityNote note;
                note.velocity = velocity;
                renderSingleNote(engine, kLanePiano, sweep.midi, velocity, sweep.holdSeconds,
                                 sweep.tailSeconds, outL, outR, note.startSeconds);
                sweep.notes.push_back(note);
            }
            writeFile(sweep.file, outL, outR);
            velocitySweeps.push_back(sweep);
        }
    }

    std::vector<MacroSweepFile> macroSweeps;
    const double macroValues[5] = {0.0, 0.25, 0.5, 0.75, 1.0};
    for (int presetIndex = 0; presetIndex < kBlendedPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        MacroSweepFile sweep;
        sweep.file = "preset" + std::to_string(presetIndex) + "_macro_sweeps.wav";
        sweep.presetName = presetName(presetIndex);
        sweep.tuning = tuningNameFor(presetIndex);
        sweep.presetIndex = presetIndex;
        std::vector<float> outL;
        std::vector<float> outR;
        for (int m = 0; m < kMacroCount; ++m) {
            for (double value : macroValues) {
                // Wet presets so Space/Width macro moves are visible.
                engine.applyPreset(probePreset(presetIndex, true), 0.0);
                engine.setMacro(static_cast<MacroId>(m), static_cast<float>(value));
                engine.reset();
                MacroNote note;
                note.macroIndex = m;
                note.macro = macroName(static_cast<MacroId>(m));
                note.value = value;
                note.holdSeconds = 0.8;
                note.tailSeconds = 0.15;
                note.velocity = 0.65f;
                note.midi = 60;
                note.expectedHz = tuningFrequencyHz(preset.tuning, 60);
                // All four lanes so Air/Timbre/Weight effects beyond piano appear.
                renderMacroMix(engine, note.velocity, note.holdSeconds, note.tailSeconds, outL, outR,
                               note.startSeconds);
                sweep.notes.push_back(note);
            }
        }
        writeFile(sweep.file, outL, outR);
        macroSweeps.push_back(sweep);
    }

    const char* laneNames[kLaneCount] = {"piano", "mallet", "membrane", "pluck"};
    const int repeatMidi[kLaneCount] = {72, 72, 48, 60};
    const int repeatHighMidi[kLaneCount] = {84, 84, 60, 72}; // C6, C6, C4, C5: one octave higher
    struct RepeatVariant {
        const char* id;
        const char* suffix;
        int sampleRate;
        int midi;
    };
    std::vector<RepeatProbe> repeatProbes;
    auto renderRepeat = [&](const EnginePreset& renderPreset, int sampleRate, int lane, int midi,
                            float velocity, double holdSeconds, const std::vector<double>& starts,
                            std::vector<float>& outL, std::vector<float>& outR) {
        PrototypeEngine localEngine(probeConfig(sampleRate));
        localEngine.applyPreset(renderPreset, 0.0);
        localEngine.reset();
        localEngine.clearEvents();
        for (double start : starts) {
            localEngine.scheduleNote(framesAt(start, sampleRate), lane, midi, velocity,
                                     framesAt(holdSeconds, sampleRate));
        }
        renderEngineBlocks(localEngine, outL, outR);
    };
    for (int presetIndex = 0; presetIndex < kPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        int primaryLane = kLanePiano;
        for (int lane = 0; lane < kLaneCount; ++lane) {
            if (preset.lanes[static_cast<size_t>(lane)].enabled) {
                primaryLane = lane;
                break;
            }
        }
        const RepeatVariant variants[3] = {
            {"base", "", kSr, repeatMidi[primaryLane]},
            {"96k", "_96k", 96000, repeatMidi[primaryLane]},
            {"high", "_high", kSr, repeatHighMidi[primaryLane]},
        };
        for (const RepeatVariant& variant : variants) {
            RepeatProbe probe;
            probe.probeId = variant.id;
            probe.sampleRate = variant.sampleRate;
            probe.file = "preset" + std::to_string(presetIndex) + "_repeat_notes" + variant.suffix + ".wav";
            probe.presetName = presetName(presetIndex);
            probe.tuning = tuningNameFor(presetIndex);
            probe.presetIndex = presetIndex;
            probe.lane = primaryLane;
            probe.laneName = laneNames[primaryLane];
            probe.midi = variant.midi;
            probe.velocity = 0.65f;
            probe.holdSeconds = 0.8;
            probe.tailSeconds = 0.7;
            const double spacing = 1.5;
            const int count = 3;
            const size_t totalFrames = static_cast<size_t>(framesAt(
                spacing * (count - 1) + probe.holdSeconds + probe.tailSeconds, variant.sampleRate));
            std::vector<float> outL(totalFrames, 0.0f);
            std::vector<float> outR(totalFrames, 0.0f);
            for (int i = 0; i < count; ++i) {
                probe.startSeconds.push_back(spacing * static_cast<double>(i));
            }
            renderRepeat(probePreset(presetIndex, false), variant.sampleRate, probe.lane, probe.midi,
                         probe.velocity, probe.holdSeconds, probe.startSeconds, outL, outR);
            writeFileAt(probe.file, outL, outR, variant.sampleRate);

            // Same events and note ids with per-note variation disabled. The
            // difference between the two files isolates the variation effect
            // from the voices' own note-id driven randomness.
            probe.referenceFile =
                "preset" + std::to_string(presetIndex) + "_repeat_notes" + variant.suffix + "_base.wav";
            EnginePreset referencePreset = probePreset(presetIndex, false);
            referencePreset.noteVariation = 0.0f;
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            renderRepeat(referencePreset, variant.sampleRate, probe.lane, probe.midi, probe.velocity,
                         probe.holdSeconds, probe.startSeconds, outL, outR);
            writeFileAt(probe.referenceFile, outL, outR, variant.sampleRate);
            repeatProbes.push_back(std::move(probe));
        }
    }

    // Solo presets: a note on a disabled lane must be exactly silent through
    // the built preset path, including its reverb.
    std::vector<SilenceProbe> silenceProbes;
    for (int presetIndex = kBlendedPresetCount; presetIndex < kPresetCount; ++presetIndex) {
        const EnginePreset preset = makePreset(presetIndex);
        int disabledLane = -1;
        for (int lane = 0; lane < kLaneCount; ++lane) {
            if (!preset.lanes[static_cast<size_t>(lane)].enabled) {
                disabledLane = lane;
                break;
            }
        }
        if (disabledLane < 0) {
            continue;
        }
        SilenceProbe probe;
        probe.file = "preset" + std::to_string(presetIndex) + "_disabled_lane.wav";
        probe.presetName = presetName(presetIndex);
        probe.presetIndex = presetIndex;
        probe.lane = laneNames[disabledLane];
        probe.midi = 60;
        probe.velocity = 0.8f;
        probe.holdSeconds = 0.3;
        probe.tailSeconds = 0.1;
        engine.applyPreset(probePreset(presetIndex, true), 0.0);
        engine.reset();
        std::vector<float> outL;
        std::vector<float> outR;
        double startSeconds = 0.0;
        renderSingleNote(engine, disabledLane, probe.midi, probe.velocity, probe.holdSeconds,
                         probe.tailSeconds, outL, outR, startSeconds);
        writeFile(probe.file, outL, outR);
        silenceProbes.push_back(probe);
    }

    std::vector<IrProbe> irProbes;
    struct SpaceDef {
        const char* name;
        const char* slug;
        int presetIndex;
        ReverbConfig config;
    };
    const SpaceDef spaces[] = {
        {"Room", "room", 1, makeRoomConfig()},
        {"Plate", "plate", 2, makePlateConfig()},
        {"Hall", "hall", 0, makeHallConfig()},
    };
    const char* injections[3] = {"both", "left", "right"};
    for (const SpaceDef& space : spaces) {
        for (const char* injection : injections) {
            const std::string inj = injection;
            const size_t totalFrames = static_cast<size_t>(framesAt(4.0));
            std::vector<float> inL(totalFrames, 0.0f);
            std::vector<float> inR(totalFrames, 0.0f);
            if (inj == "both" || inj == "left") {
                inL[0] = 1.0f;
            }
            if (inj == "both" || inj == "right") {
                inR[0] = 1.0f;
            }
            std::vector<float> wetL(totalFrames, 0.0f);
            std::vector<float> wetR(totalFrames, 0.0f);
            FdnReverb16 reverb;
            reverb.prepare(kSr);
            reverb.setConfig(space.config);
            reverb.addSamples(inL.data(), inR.data(), wetL.data(), wetR.data(), static_cast<int>(totalFrames));
            IrProbe probe;
            probe.space = space.name;
            probe.injection = inj;
            probe.presetIndex = space.presetIndex;
            probe.config = reverb.config();
            probe.file = std::string("preset_ir_") + space.slug + "_" + inj + ".wav";
            writeFile(probe.file, wetL, wetR);
            irProbes.push_back(probe);
        }
    }

    std::ofstream meta(outDir + "/preset_realism_probe.json");
    if (!meta) {
        std::cerr << "Cannot write preset probe metadata\n";
        return 1;
    }
    meta << "{\n";
    meta << "  \"sampleRate\": " << kSr << ",\n";
    meta << "  \"generatedBy\": \"film_preset_probe\",\n";
    meta << "  \"enginePath\": \"PrototypeEngine::applyPreset\",\n";
    meta << "  \"method\": \"Suite B preset probes rendered through PrototypeEngine::applyPreset() and reset(); presets 0-2 are the blended presets (chords, tuning, velocity and macro sweeps on the piano lane) and presets 3-6 are solo presets (enabled-lane notes and repeats plus a disabled-lane silence probe through the built preset with reverb); each preset has base (48 kHz), 96 kHz and high-register (one octave above base) repeat probes, each with a reference render of the same events and note ids with noteVariation set to 0 so variation can be measured apart from note-id-driven voice randomness; dry uses reverb-disabled preset copies, wet uses unmodified built presets; macro sweeps trigger a four-lane mix; 32-bit float stereo.\",\n";
    meta << "  \"presets\": [\n";
    for (int i = 0; i < kPresetCount; ++i) {
        const EnginePreset p = makePreset(i);
        const PresetInfo info = presetInfo(i);
        meta << "    {\"index\": " << i << ", \"name\": " << harness::jsonString(presetName(i))
             << ", \"slug\": " << harness::jsonString(spaceSlug(i))
             << ", \"role\": " << harness::jsonString(info.role)
             << ", \"description\": " << harness::jsonString(info.description)
             << ", \"spaceSubtitle\": " << harness::jsonString(info.spaceSubtitle)
             << ", \"tuningCaveat\": " << harness::jsonString(info.tuningCaveat)
             << ", \"keyGuidance\": " << harness::jsonString(info.keyGuidance)
             << ", \"tuning\": " << harness::jsonString(tuningTableName(p.tuning))
             << ", \"space\": " << harness::jsonString(spaceName(i))
             << ", \"reverbWet\": " << harness::jsonNumber(p.reverbWet)
             << ", \"outputGain\": " << harness::jsonNumber(p.outputGain)
             << ", \"performanceTrim\": " << harness::jsonNumber(p.performanceTrim)
             << ", \"width\": " << harness::jsonNumber(p.width)
             << ", \"velocityCurve\": {\"exponent\": " << harness::jsonNumber(p.velocityCurve.exponent)
             << "}, \"noteVariation\": " << harness::jsonNumber(p.noteVariation)
             << ", \"lanes\": [";
        for (int lane = 0; lane < kLaneCount; ++lane) {
            const LaneOptions& opt = p.lanes[static_cast<size_t>(lane)];
            meta << (lane ? ", " : "") << "{\"enabled\": " << (opt.enabled ? "true" : "false")
                 << ", \"trimGain\": " << harness::jsonNumber(opt.trimGain)
                 << ", \"reverbSend\": " << harness::jsonNumber(opt.reverbSend) << "}";
        }
        meta << "], \"reverb\": ";
        writeReverbJson(meta, p.reverb);
        meta << "}" << (i + 1 < kPresetCount ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"noteProbes\": [\n";
    for (size_t i = 0; i < noteProbes.size(); ++i) {
        const NoteProbeFile& probe = noteProbes[i];
        meta << "    {\"id\": " << harness::jsonString(probe.id)
             << ", \"file\": " << harness::jsonString(probe.file)
             << ", \"mode\": " << harness::jsonString(probe.mode)
             << ", \"presetIndex\": " << probe.presetIndex
             << ", \"presetName\": " << harness::jsonString(probe.presetName)
             << ", \"tuning\": " << harness::jsonString(probe.tuning) << ", \"notes\": [\n";
        for (size_t j = 0; j < probe.notes.size(); ++j) {
            meta << "      ";
            writeNoteJson(meta, probe.notes[j]);
            meta << (j + 1 < probe.notes.size() ? "," : "") << "\n";
        }
        meta << "    ]}" << (i + 1 < noteProbes.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"chordProbes\": [\n";
    for (size_t i = 0; i < chordProbes.size(); ++i) {
        const ChordProbeFile& probe = chordProbes[i];
        meta << "    {\"file\": " << harness::jsonString(probe.file)
             << ", \"presetIndex\": " << probe.presetIndex
             << ", \"presetName\": " << harness::jsonString(probe.presetName)
             << ", \"tuning\": " << harness::jsonString(probe.tuning) << ", \"chords\": [\n";
        for (size_t c = 0; c < probe.chords.size(); ++c) {
            const ChordSpec& chord = probe.chords[c];
            meta << "      {\"name\": " << harness::jsonString(chord.name)
                 << ", \"startSeconds\": " << harness::jsonNumber(chord.startSeconds)
                 << ", \"holdSeconds\": " << harness::jsonNumber(chord.holdSeconds)
                 << ", \"tailSeconds\": " << harness::jsonNumber(chord.tailSeconds)
                 << ", \"midis\": [";
            for (size_t m = 0; m < chord.midis.size(); ++m) {
                meta << (m ? ", " : "") << chord.midis[m];
            }
            meta << "], \"expectedHz\": [";
            for (size_t m = 0; m < chord.expectedHz.size(); ++m) {
                meta << (m ? ", " : "") << harness::jsonNumber(chord.expectedHz[m], 6);
            }
            meta << "], \"intervals\": [";
            for (size_t k = 0; k < chord.intervals.size(); ++k) {
                const ChordInterval& interval = chord.intervals[k];
                meta << (k ? ", " : "") << "{\"name\": " << harness::jsonString(interval.name)
                     << ", \"lowMidi\": " << interval.lowMidi << ", \"highMidi\": " << interval.highMidi
                     << ", \"expectedCents\": " << harness::jsonNumber(interval.expectedCents, 6) << "}";
            }
            meta << "]}" << (c + 1 < probe.chords.size() ? "," : "") << "\n";
        }
        meta << "    ]}" << (i + 1 < chordProbes.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"tuningProbes\": [\n";
    for (size_t i = 0; i < tuningProbes.size(); ++i) {
        const TuningProbe& p = tuningProbes[i];
        meta << "    {\"file\": " << harness::jsonString(p.file)
             << ", \"fullFile\": " << harness::jsonString(p.fullFile)
             << ", \"presetIndex\": " << p.presetIndex
             << ", \"presetName\": " << harness::jsonString(p.presetName)
             << ", \"tuning\": " << harness::jsonString(p.tuning) << ", \"lane\": \"piano\""
             << ", \"midi\": " << p.midi << ", \"velocity\": " << harness::jsonNumber(p.velocity)
             << ", \"startSeconds\": " << harness::jsonNumber(p.startSeconds)
             << ", \"holdSeconds\": " << harness::jsonNumber(p.holdSeconds)
             << ", \"tailSeconds\": " << harness::jsonNumber(p.tailSeconds)
             << ", \"expectedHz\": " << harness::jsonNumber(p.expectedHz, 6)
             << ", \"expectedCentsOffset\": " << harness::jsonNumber(p.expectedCentsOffset, 6) << "}"
             << (i + 1 < tuningProbes.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"velocitySweeps\": [\n";
    for (size_t i = 0; i < velocitySweeps.size(); ++i) {
        const VelocitySweep& s = velocitySweeps[i];
        meta << "    {\"file\": " << harness::jsonString(s.file)
             << ", \"presetIndex\": " << s.presetIndex
             << ", \"presetName\": " << harness::jsonString(s.presetName)
             << ", \"tuning\": " << harness::jsonString(s.tuning)
             << ", \"dynamics\": " << harness::jsonNumber(s.dynamics) << ", \"lane\": \"piano\""
             << ", \"midi\": " << s.midi << ", \"expectedHz\": " << harness::jsonNumber(s.expectedHz, 6)
             << ", \"holdSeconds\": " << harness::jsonNumber(s.holdSeconds)
             << ", \"tailSeconds\": " << harness::jsonNumber(s.tailSeconds) << ", \"notes\": [";
        for (size_t n = 0; n < s.notes.size(); ++n) {
            meta << (n ? ", " : "") << "{\"velocity\": " << harness::jsonNumber(s.notes[n].velocity)
                 << ", \"startSeconds\": " << harness::jsonNumber(s.notes[n].startSeconds) << "}";
        }
        meta << "]}" << (i + 1 < velocitySweeps.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"macroSweeps\": [\n";
    for (size_t i = 0; i < macroSweeps.size(); ++i) {
        const MacroSweepFile& s = macroSweeps[i];
        meta << "    {\"file\": " << harness::jsonString(s.file)
             << ", \"presetIndex\": " << s.presetIndex
             << ", \"presetName\": " << harness::jsonString(s.presetName)
             << ", \"tuning\": " << harness::jsonString(s.tuning) << ", \"lane\": \"piano\", \"notes\": [\n";
        for (size_t n = 0; n < s.notes.size(); ++n) {
            const MacroNote& note = s.notes[n];
            meta << "      {\"macroIndex\": " << note.macroIndex
                 << ", \"macro\": " << harness::jsonString(note.macro)
                 << ", \"value\": " << harness::jsonNumber(note.value)
                 << ", \"startSeconds\": " << harness::jsonNumber(note.startSeconds)
                 << ", \"holdSeconds\": " << harness::jsonNumber(note.holdSeconds)
                 << ", \"tailSeconds\": " << harness::jsonNumber(note.tailSeconds)
                 << ", \"velocity\": " << harness::jsonNumber(note.velocity)
                 << ", \"midi\": " << note.midi
                 << ", \"expectedHz\": " << harness::jsonNumber(note.expectedHz, 6) << "}"
                 << (n + 1 < s.notes.size() ? "," : "") << "\n";
        }
        meta << "    ]}" << (i + 1 < macroSweeps.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"sustainBusProbes\": [\n";
    for (size_t i = 0; i < sustainBusProbes.size(); ++i) {
        const SustainBusProbe& p = sustainBusProbes[i];
        meta << "    {\"presetIndex\": " << p.presetIndex
             << ", \"presetName\": " << harness::jsonString(p.presetName)
             << ", \"tuning\": " << harness::jsonString(p.tuning)
             << ", \"upFile\": " << harness::jsonString(p.upFile)
             << ", \"downFile\": " << harness::jsonString(p.downFile)
             << ", \"busOffFile\": " << harness::jsonString(p.busOffFile)
             << ", \"busOnFile\": " << harness::jsonString(p.busOnFile)
             << ", \"midi\": " << p.midi
             << ", \"velocity\": " << harness::jsonNumber(p.velocity)
             << ", \"holdSeconds\": " << harness::jsonNumber(p.holdSeconds)
             << ", \"pedalUpSeconds\": " << harness::jsonNumber(p.pedalUpSeconds)
             << ", \"durationSeconds\": " << harness::jsonNumber(p.durationSeconds)
             << ", \"sustainWindowStart\": 0.70, \"sustainWindowEnd\": 0.95"
             << ", \"busWindowStart\": 0.10, \"busWindowEnd\": 1.40"
             << "}" << (i + 1 < sustainBusProbes.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"repeatProbes\": [\n";
    for (size_t i = 0; i < repeatProbes.size(); ++i) {
        const RepeatProbe& p = repeatProbes[i];
        meta << "    {\"probeId\": " << harness::jsonString(p.probeId)
             << ", \"sampleRate\": " << p.sampleRate
             << ", \"file\": " << harness::jsonString(p.file)
             << ", \"referenceFile\": " << harness::jsonString(p.referenceFile)
             << ", \"referenceNoteVariation\": 0.0"
             << ", \"presetIndex\": " << p.presetIndex
             << ", \"presetName\": " << harness::jsonString(p.presetName)
             << ", \"tuning\": " << harness::jsonString(p.tuning)
             << ", \"lane\": " << harness::jsonString(p.laneName)
             << ", \"midi\": " << p.midi << ", \"velocity\": " << harness::jsonNumber(p.velocity)
             << ", \"holdSeconds\": " << harness::jsonNumber(p.holdSeconds)
             << ", \"tailSeconds\": " << harness::jsonNumber(p.tailSeconds) << ", \"startSeconds\": [";
        for (size_t n = 0; n < p.startSeconds.size(); ++n) {
            meta << (n ? ", " : "") << harness::jsonNumber(p.startSeconds[n]);
        }
        meta << "]}" << (i + 1 < repeatProbes.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"silenceProbes\": [\n";
    for (size_t i = 0; i < silenceProbes.size(); ++i) {
        const SilenceProbe& p = silenceProbes[i];
        meta << "    {\"file\": " << harness::jsonString(p.file)
             << ", \"presetIndex\": " << p.presetIndex
             << ", \"presetName\": " << harness::jsonString(p.presetName)
             << ", \"lane\": " << harness::jsonString(p.lane)
             << ", \"midi\": " << p.midi << ", \"velocity\": " << harness::jsonNumber(p.velocity)
             << ", \"holdSeconds\": " << harness::jsonNumber(p.holdSeconds)
             << ", \"tailSeconds\": " << harness::jsonNumber(p.tailSeconds) << "}"
             << (i + 1 < silenceProbes.size() ? "," : "") << "\n";
    }
    meta << "  ],\n";

    meta << "  \"irProbes\": [\n";
    for (size_t i = 0; i < irProbes.size(); ++i) {
        const IrProbe& p = irProbes[i];
        meta << "    {\"space\": " << harness::jsonString(p.space)
             << ", \"file\": " << harness::jsonString(p.file)
             << ", \"injection\": " << harness::jsonString(p.injection)
             << ", \"presetIndex\": " << p.presetIndex << ", \"config\": ";
        writeReverbJson(meta, p.config);
        meta << "}" << (i + 1 < irProbes.size() ? "," : "") << "\n";
    }
    meta << "  ]\n";
    meta << "}\n";
    meta.close();
    std::cout << "wrote " << outDir << "/preset_realism_probe.json\n";
    return writeOk ? 0 : 1;
}
