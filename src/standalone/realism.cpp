// Isolated-note realism probe: renders soft/loud single notes for each built
// instrument, dry and without reverb, for before/after spectral and temporal
// analysis by tools/audit_realism.py. It is a measurement harness only; the
// engine never reads these WAV files.

#include "harness.h"

#include "core/felt_piano.h"
#include "core/percussion.h"
#include "core/plucked_string.h"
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

struct ProbeNote {
    std::string name;
    int midi = 60;
    float velocity = 0.7f;
    double start = 0.0;
    double hold = 2.0;
    double tail = 0.6;
};

struct ProbeResult {
    std::string instrument;
    std::string file;
    std::string paramsJson;
    double durationSeconds = 0.0;
    double peakBeforeScale = 0.0;
    double outputScale = 1.0;
    std::vector<ProbeNote> notes;
};

void addSegment(std::vector<float>& dst, const std::vector<float>& src, uint64_t startFrame) {
    const uint64_t n = std::min<uint64_t>(src.size(), dst.size() > startFrame ? dst.size() - startFrame : 0);
    for (uint64_t i = 0; i < n; ++i) {
        dst[static_cast<size_t>(startFrame + i)] += src[static_cast<size_t>(i)];
    }
}

template <typename Voice, typename Params>
void renderVoiceNote(const ProbeNote& note, const Params& params, std::vector<float>& segL,
                     std::vector<float>& segR) {
    const uint64_t holdFrames = framesAt(note.hold);
    const uint64_t tailFrames = framesAt(note.tail);
    segL.assign(static_cast<size_t>(holdFrames + tailFrames), 0.0f);
    segR.assign(static_cast<size_t>(holdFrames + tailFrames), 0.0f);
    Voice voice;
    voice.prepare(kSr);
    const uint64_t id = static_cast<uint64_t>(note.midi) * 1000ULL +
                        static_cast<uint64_t>(std::lround(note.velocity * 100.0f));
    voice.start(id, note.midi, note.velocity, params);
    voice.addSamples(segL.data(), segR.data(), static_cast<int>(holdFrames));
    voice.release();
    voice.addSamples(segL.data() + holdFrames, segR.data() + holdFrames, static_cast<int>(tailFrames));
}

template <typename Voice, typename Params>
void runProbe(std::vector<ProbeResult>& results, const std::string& instrument, const std::string& file,
              const std::string& paramsJson, const Params& params, const std::vector<ProbeNote>& notes,
              const std::string& outDir) {
    double end = 0.0;
    for (const ProbeNote& n : notes) {
        end = std::max(end, n.start + n.hold + n.tail);
    }
    const uint64_t total = framesAt(end + 0.10);
    std::vector<float> left(static_cast<size_t>(total), 0.0f);
    std::vector<float> right(static_cast<size_t>(total), 0.0f);
    for (const ProbeNote& n : notes) {
        std::vector<float> segL;
        std::vector<float> segR;
        renderVoiceNote<Voice>(n, params, segL, segR);
        addSegment(left, segL, framesAt(n.start));
        addSegment(right, segR, framesAt(n.start));
    }
    double peak = 0.0;
    for (size_t i = 0; i < left.size(); ++i) {
        peak = std::max(peak, static_cast<double>(std::fabs(left[i])));
        peak = std::max(peak, static_cast<double>(std::fabs(right[i])));
    }
    double scale = 1.0;
    if (peak > 0.92) {
        scale = 0.92 / peak;
        for (size_t i = 0; i < left.size(); ++i) {
            left[i] = static_cast<float>(left[i] * scale);
            right[i] = static_cast<float>(right[i] * scale);
        }
    }
    writeWavPcm16(outDir + "/" + file, left, right, kSr);
    ProbeResult r;
    r.instrument = instrument;
    r.file = file;
    r.paramsJson = paramsJson;
    r.durationSeconds = static_cast<double>(total) / kSr;
    r.peakBeforeScale = peak;
    r.outputScale = scale;
    r.notes = notes;
    results.push_back(r);
    std::cout << file << "  " << r.durationSeconds << " s  peak " << peak << "  scale " << scale << "\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string outDir = "artifacts/prototype/realism";
    for (int i = 1; i < argc; ++i) {
        if ((std::string(argv[i]) == "--outdir" || std::string(argv[i]) == "--out") && i + 1 < argc) {
            outDir = argv[++i];
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec) {
        std::cerr << "Cannot create output directory " << outDir << ": " << ec.message() << "\n";
        return 1;
    }

    std::vector<ProbeResult> results;

    FeltPianoParams piano;
    piano.modes = 32;
    piano.felt = 0.65f;
    piano.hammerNoise = true;
    piano.hammerNoiseLevel = 0.32f;
    piano.outputLevel = 0.50f;
    piano.decayScale = 1.0f;
    runProbe<FeltPianoVoice>(
        results, "feltPiano", "realism_felt_piano.wav",
        "{\"modes\": 32, \"felt\": 0.65, \"hammerNoise\": true, \"hammerNoiseLevel\": 0.32, "
        "\"outputLevel\": 0.50, \"decayScale\": 1.0}",
        piano,
        {
            {"C4_soft", 60, 0.30f, 0.05, 2.2, 0.6},
            {"C4_hard", 60, 0.90f, 2.95, 2.2, 0.6},
            {"C4_medium", 60, 0.65f, 5.85, 2.2, 0.6},
            {"C5_medium", 72, 0.72f, 8.75, 2.0, 0.5},
        },
        outDir);

    MalletParams mallet;
    mallet.hardness = 0.55f;
    mallet.decaySeconds = 1.25f;
    mallet.outputLevel = 0.50f;
    runProbe<MalletVoice>(
        results, "mallet", "realism_mallet.wav",
        "{\"hardness\": 0.55, \"decaySeconds\": 1.25, \"outputLevel\": 0.50}",
        mallet,
        {
            {"C4_soft", 60, 0.30f, 0.05, 2.0, 0.5},
            {"C4_hard", 60, 0.90f, 2.65, 2.0, 0.5},
            {"C5_medium", 72, 0.70f, 5.25, 1.8, 0.5},
            {"G4_medium", 67, 0.60f, 7.65, 1.6, 0.5},
        },
        outDir);

    MembraneParams membrane;
    membrane.decaySeconds = 0.9f;
    membrane.damping = 0.6f;
    membrane.pitchDrop = 0.03f;
    membrane.noiseLevel = 0.45f;
    membrane.outputLevel = 0.50f;
    runProbe<MembraneVoice>(
        results, "membrane", "realism_membrane.wav",
        "{\"decaySeconds\": 0.9, \"damping\": 0.6, \"pitchDrop\": 0.03, \"noiseLevel\": 0.45, "
        "\"outputLevel\": 0.50}",
        membrane,
        {
            {"C2_soft", 36, 0.30f, 0.05, 1.8, 0.5},
            {"C2_hard", 36, 0.90f, 2.40, 1.8, 0.5},
            {"G2_medium", 43, 0.70f, 4.75, 1.5, 0.5},
            {"C3_medium", 48, 0.60f, 6.80, 1.3, 0.4},
        },
        outDir);

    PluckedStringParams pluck;
    pluck.damping = 0.50f;
    pluck.pluckPosition = 0.21f;
    pluck.decayScale = 1.0f;
    pluck.outputLevel = 0.55f;
    runProbe<PluckedStringVoice>(
        results, "pluckedString", "realism_plucked_string.wav",
        "{\"damping\": 0.50, \"pluckPosition\": 0.21, \"decayScale\": 1.0, \"outputLevel\": 0.55}",
        pluck,
        {
            {"C3_soft", 48, 0.35f, 0.05, 2.2, 0.5},
            {"C3_hard", 48, 0.90f, 2.80, 2.2, 0.5},
            {"C4_medium", 60, 0.70f, 5.55, 2.0, 0.5},
            {"C5_medium", 72, 0.75f, 8.05, 1.6, 0.4},
        },
        outDir);

    std::ofstream meta(outDir + "/realism_probe.json");
    meta << "{\n  \"sampleRate\": " << kSr << ",\n  \"probes\": [\n";
    for (size_t i = 0; i < results.size(); ++i) {
        const ProbeResult& r = results[i];
        meta << "    {\n";
        meta << "      \"instrument\": " << harness::jsonString(r.instrument) << ",\n";
        meta << "      \"file\": " << harness::jsonString(r.file) << ",\n";
        meta << "      \"params\": " << r.paramsJson << ",\n";
        meta << "      \"durationSeconds\": " << harness::jsonNumber(r.durationSeconds) << ",\n";
        meta << "      \"peakBeforeScale\": " << harness::jsonNumber(r.peakBeforeScale) << ",\n";
        meta << "      \"outputScale\": " << harness::jsonNumber(r.outputScale) << ",\n";
        meta << "      \"notes\": [\n";
        for (size_t j = 0; j < r.notes.size(); ++j) {
            const ProbeNote& n = r.notes[j];
            meta << "        {\"name\": " << harness::jsonString(n.name) << ", \"midi\": " << n.midi
                 << ", \"velocity\": " << harness::jsonNumber(n.velocity)
                 << ", \"start\": " << harness::jsonNumber(n.start)
                 << ", \"hold\": " << harness::jsonNumber(n.hold)
                 << ", \"tail\": " << harness::jsonNumber(n.tail)
                 << ", \"expectedHz\": " << harness::jsonNumber(midiToHz(n.midi), 6) << "}"
                 << (j + 1 < r.notes.size() ? "," : "") << "\n";
        }
        meta << "      ]\n";
        meta << "    }" << (i + 1 < results.size() ? "," : "") << "\n";
    }
    meta << "  ]\n}\n";
    std::cout << "wrote " << outDir << "/realism_probe.json\n";
    return 0;
}
