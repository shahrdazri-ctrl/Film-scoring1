// Standalone diagnostics for the scoring audit. Link against filmcore with
// the same target flags. An optional path writes a diagnostic WAV.
#include "core/engine.h"
#include "core/voicing_variation.h"
#include <string_view>
#include "core/wav.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace proto;
namespace {
constexpr int rate = 48000;
constexpr int notes[] = {60, 60, 36, 55};

double db(double v) { return 20 * std::log10(std::max(v, 1e-12)); }

struct Audio {
    std::vector<float> l, r;
    Audio(PrototypeEngine& e, int n) : l(n), r(n) {
        e.renderAdd(l.data(), r.data(), n);
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) throw std::runtime_error("nonfinite");
    }
    double rms(const Audio* ref = nullptr) const {
        double power = 0;
        for (size_t i = 0; i < l.size(); ++i) {
            const double a = l[i] - (ref ? ref->l.at(i) : 0);
            const double b = r[i] - (ref ? ref->r.at(i) : 0);
            power += a*a + b*b;
        }
        return std::sqrt(power / (2*l.size()));
    }
    double balance() const {
        double a = 0, b = 0;
        for (size_t i = 0; i < l.size(); ++i) { a += l[i]*l[i]; b += r[i]*r[i]; }
        return db(std::sqrt(b/a));
    }
};

EnginePreset drySolo(int lane) {
    auto p = makePreset(3+lane);
    p.reverbEnabled = false;
    return p;
}

template<class Voice, class Params>
void pitch(int sr, int lane, const Params& params) {
    Voice v;
    v.prepare(sr);
    for (TuningTable table : {TuningTable::QuarterCommaMeantone, TuningTable::FiveLimitJust}) {
        int missed = 0;
        double maxErr = 0;
        for (int key = 24; key <= 96; ++key) {
            v.start(1, key, 0.7f, params);
            v.setPitchRatio(tuningRatio(table, key));
            const double error = std::abs(tuningCentsOffset(table, key) - 1200*std::log2(v.pitchRatio()));
            missed += error > 1;
            maxErr = std::max(maxErr, error);
        }
        if (!(missed == 0)) throw std::runtime_error("Scoring regression: missed == 0");
        if (missed) std::cout << sr << " " << presetName(3+lane) << " " << tuningTableName(table)
                              << "  " << missed << "/73  worst error " << maxErr << " cents\n";
    }
    for (int st : {2, 12}) {
        int misses = 0, worst = -1;
        double maxErr = 0;
        for (int key = 24; key <= 96; ++key) {
            v.start(1, key, 0.7f, params);
            v.setPitchRatio(std::exp2(st/12.0));
            double error = std::abs(st*100 - 1200*std::log2(v.pitchRatio()));
            misses += error > 1;
            if (error > maxErr) { maxErr = error; worst = key; }
        }
        if (!(misses == 0)) throw std::runtime_error("Scoring regression: misses == 0");
        std::cout << sr << " " << presetName(3+lane) << " +" << st << "  " << misses
                  << "/73  worst error " << maxErr;
        if (misses) std::cout << " cents at MIDI " << worst;
        std::cout << "\n";
    }
}

Audio strike(int lane, bool unrelated, int macro = -1, float value = 0.5f) {
    PrototypeEngine e;
    e.applyPreset(drySolo(lane), 0);
    if (unrelated) e.scheduleNote(0, (lane+1)%4, 48, 0.6f, 2400); // disabled lane
    e.scheduleNoteOn(0, lane, notes[lane], 0.7f);
    Audio prefix(e, rate/10);
    if (macro >= 0) e.setMacro(static_cast<MacroId>(macro), value);
    return Audio(e, rate/4);
}

void controls(int lane) {
    auto a = strike(lane, false);
    auto b = strike(lane, true);
    if (!(a.rms(&b) == 0)) throw std::runtime_error("Scoring regression: a.rms(&b) == 0");
    std::cout << presetName(3+lane) << "  disabled note residual "
              << db(a.rms(&b)/a.rms()) << " dB relative. Held note changes";
    for (int m = 0; m < kMacroCount; ++m) {
        auto lo = strike(lane, false, m, 0);
        auto hi = strike(lane, false, m, 1);
        if (lo.rms(&hi) > 0) std::cout << " " << macroName(static_cast<MacroId>(m));
    }
    std::cout << "\n";
}

void keyboard(int lane, int sr) {
    EngineConfig cfg;
    cfg.sampleRate = sr;
    cfg.pianoVoices = cfg.malletVoices = cfg.membraneVoices = cfg.pluckVoices = 1;
    PrototypeEngine e(cfg);
    auto p = drySolo(lane);
    p.noteVariation = 0;
    e.applyPreset(p, 0);
    std::vector<double> levels, pans;
    for (int midi = 24; midi <= 96; ++midi) {
        e.clearEvents();
        e.reset();
        e.scheduleNoteOn(0, lane, midi, 0.7f);
        Audio a(e, sr/4);
        levels.push_back(db(a.rms()));
        pans.push_back(a.balance());
    }
    auto report = [](const auto& data) {
        double change = 0;
        int key = 0;
        for (size_t i = 1; i < data.size(); ++i) {
            double d = std::abs(data[i] - data[i-1]);
            if (d > change) { change = d; key = 24+i; }
        }
        std::cout << change << " dB at " << key-1 << "-" << key;
    };
    std::cout << sr << " " << presetName(3+lane) << "  max adjacent RMS ";
    report(levels);
    std::cout << "  max adjacent R/L ";
    report(pans);
    std::cout << "\n";
}

void singleKeys(int lane, float velocity) {
    EngineConfig cfg;
    cfg.pianoVoices = cfg.malletVoices = cfg.membraneVoices = cfg.pluckVoices = 1;
    PrototypeEngine e(cfg);
    e.applyPreset(makePreset(3+lane), 0);
    double worst = -240;
    int key = 0, overs = 0;
    for (int midi = 24; midi <= 96; ++midi) {
        e.clearEvents();
        e.reset();
        e.scheduleNoteOn(0, lane, midi, velocity);
        Audio a(e, rate/4);
        double peak = 0;
        for (const auto* ch : {&a.l, &a.r}) for (float s : *ch)
            peak = std::max(peak, std::abs(double(s)));
        if (db(peak) > worst) { worst = db(peak); key = midi; }
        overs += peak > 1;
    }
    if (!(overs == 0)) throw std::runtime_error("Scoring regression: overs == 0");
    std::cout << presetName(3+lane) << " velocity " << velocity << "  "
              << overs << "/73 over unity  max " << worst << " dBFS at " << key << "\n";
}

void repeats(int lane, int key, int variant) {
    auto p = drySolo(lane);
    if (variant == 1) p.noteVariation = 0;
    if (variant == 2) p.piano.twinPhaseRandom = 0;
    if (variant == 3) p.pluck.pickNoiseMix = 0;
    if (variant == 4) p.pluck.pickWidth = 0.05;
    if (variant == 5) p.piano.twinPhaseRandom = 0.06f;
    if (variant == 6) p.pluck.pickNoiseMix = 0.10f;
    EngineConfig cfg;
    cfg.pianoVoices = cfg.malletVoices = cfg.membraneVoices = cfg.pluckVoices = 1;
    std::vector<double> levels;
    for (int id = 1; id <= 32; ++id) {
        // Explicit offset, since a muted event no longer perturbs another lane.
        cfg.variationSeed = id - 1;
        PrototypeEngine e(cfg);
        e.applyPreset(p, 0);
        e.scheduleNoteOn(0, lane, key, 0.7f);
        Audio a(e, rate/4);
        levels.push_back(db(a.rms()));
    }
    std::sort(levels.begin(), levels.end());
    constexpr const char* labels[] = {"stock", "variation off", "base twin phase zero",
                                      "base pick noise mix zero", "width 0.05", "base twin phase 0.06", "base noise mix 0.10"};
    if (!(variant || levels.back()-levels.front() <= 3.0)) throw std::runtime_error("Scoring regression: variant || levels.back()-levels.front() <= 3.0");
    std::cout << presetName(3+lane) << " MIDI " << key << " " << labels[variant]
              << "  min " << levels.front() << " max " << levels.back()
              << " range " << levels.back()-levels.front() << " dB\n";
}

void bentNote() {
    PrototypeEngine e;
    e.applyPreset(drySolo(0), 0);
    e.scheduleNoteOn(0, 0, 85, 0.7f);
    e.schedulePitchBend(rate/10, 0, 85, 2.0f);
    Audio attack(e, rate/10);
    Audio sustain(e, rate/5);
    // Hann-windowed mono power scan bracketing the expected fundamental.
    double best = 0, hz = 0;
    const int size = static_cast<int>(sustain.l.size());
    for (int f = 1000; f <= 1320; ++f) {
        double x = 0, y = 0;
        for (int i = 0; i < size; ++i) {
            double s = (sustain.l[i]+sustain.r[i])*(1-std::cos(kTwoPi*i/(size-1)));
            x += s * std::cos(kTwoPi*i*f/rate);
            y += s * std::sin(kTwoPi*i*f/rate);
        }
        if (x*x+y*y > best) { best = x*x+y*y; hz = f; }
    }
    if (!(std::abs(hz - midiToHz(87)) < 2)) throw std::runtime_error("Scoring regression: std::abs(hz - midiToHz(87)) < 2");
    std::cout << "Solo Felt MIDI 85 +2 rendered peak " << hz
              << " Hz, expected " << midiToHz(87) << " Hz\n";
}

void ramp() {
    for (int block : {1, 16, 64, 128, 512}) {
        PrototypeEngine e;
        auto p = drySolo(0);
        p.width = 1;
        e.applyPreset(p, 0);
        e.scheduleNoteOn(0, 0, 60, 0.7f);
        int elapsed = 0;
        while (elapsed < 4800) {
            e.setMacro(MacroId::Width, 0);
            const int count = std::min(4800-elapsed, block);
            Audio a(e, count);
            elapsed += count;
        }
        Audio out(e, 1);
        if (!(out.l[0] == out.r[0])) throw std::runtime_error("Scoring regression: out.l[0] == out.r[0]");
        std::cout << "Repeated mono request every " << block
                  << " frames after 100 ms, absolute L-R " << std::scientific
                  << std::abs(out.l[0]-out.r[0]) << std::fixed << "\n";
    }
}

void chord(int id, int count, float velocity = 1.0f, bool middle = false) {
    PrototypeEngine e;
    const auto p = makePreset(id);
    e.applyPreset(p, 0);
    constexpr int keys[] = {36, 43, 48, 55, 60, 64, 67, 72, 76, 79};
    for (int lane = 0; lane < 4; ++lane)
        if (p.lanes[lane].enabled)
            for (int i = 0; i < count; ++i) e.scheduleNoteOn(0, lane, keys[i + (middle ? 4 : 0)], velocity);
    Audio a(e, rate/2);
    double peak = 0;
    int overs = 0;
    for (const auto* ch : {&a.l, &a.r}) for (float s : *ch) {
        peak = std::max(peak, std::abs(double(s)));
        overs += std::abs(s) > 1;
    }
    if (!(overs == 0 && (velocity > 0.7f || db(peak) <= -6))) throw std::runtime_error("Scoring regression: overs == 0 && (velocity > 0.7f || db(peak) <= -6)");
    std::cout << presetName(id) << " " << count << (middle ? " middle keys velocity " : " keys velocity ") << velocity << "  " << db(peak)
              << " dBFS  " << overs << " channel samples over unity\n";
}

void tail(bool bypass) {
    PrototypeEngine e;
    auto p = makePreset(3);
    e.applyPreset(p, 0);
    e.scheduleNote(0, 0, 60, 1, 4800);
    Audio attack(e, rate/2);
    if (bypass) e.setReverbWet(0, false);
    Audio wait(e, rate*6);
    e.setReverbWet(p.reverbWet, true);
    Audio out(e, rate/4);
    if (!(db(out.rms()) < -100)) throw std::runtime_error("Scoring regression: db(out.rms()) < -100");
    std::cout << (bypass ? "Disabled" : "Running") << " Hall, RMS on return "
              << db(out.rms()) << " dBFS\n";
}

void automation(int block) {
    PrototypeEngine e;
    e.applyPreset(makePreset(3), 0);
    e.scheduleNoteOn(0, 0, 60, 0.7f);
    Audio attack(e, rate/10);
    const auto before = e.reverbConfigSwaps();
    e.applyPreset(makePreset(1), 0.010);
    for (int pos = 0; pos < rate/2; pos += block) {
        e.setMacro(MacroId::Width, float(pos)/(rate/2));
        Audio chunk(e, std::min(block, rate/2-pos));
    }
    if (!(e.reverbConfigSwaps() == before + 1)) throw std::runtime_error("Scoring regression: e.reverbConfigSwaps() == before + 1");
    std::cout << "Width every " << block << " frames, Hall -> Room swaps in 500 ms "
              << e.reverbConfigSwaps() - before << "\n";
}
// Four equal-duration, section-RMS-matched examples. No per-note gain
// adjustment. Each section starts from a fresh engine with the same IDs.
void comparison(const char* file) {
    std::vector<float> left, right;
    for (int lane : {0, 3}) {
        for (bool changed : {false, true}) {
            auto p = drySolo(lane);
            if (!changed && lane == 0) p.piano.twinPhaseRandom = 0.40f;
            if (!changed && lane == 3) p.pluck.pickNoiseMix = 0.35f;
            PrototypeEngine e;
            e.applyPreset(p, 0);
            for (int i = 0; i < 12; ++i)
                e.scheduleNote(i * rate/2, lane, notes[lane]+12, 0.7f, rate/4);
            Audio a(e, 7*rate);
            const double gain = std::pow(10., -34./20.) / a.rms();
            for (size_t i = 0; i < a.l.size(); ++i) {
                const double fade = std::min(1., double(a.l.size()-i-1)/(rate*0.02));
                left.push_back(a.l[i]*gain*fade);
                right.push_back(a.r[i]*gain*fade);
                if (std::max(std::abs(left.back()), std::abs(right.back())) >= 1)
                    throw std::runtime_error("Comparison exceeds PCM range");
            }
        }
    }
    if (!writeWavPcm16(file, left, right, rate))
        throw std::runtime_error("Cannot write comparison");
}

// A deliberately longer offline screen, measured at the voice outputs before
// room, bus or mix gain. Report both short attacks and early decay separately.
template<class Voice, class Vary>
void matrix(int lane, Vary vary) {
    const auto p = drySolo(lane);
    Voice voice;
    voice.prepare(rate);
    constexpr int frames = rate/4;
    constexpr int split = 30*rate/1000;
    std::vector<float> l(frames), r(frames);
    for (int key = 24; key <= 96; ++key) {
        for (float velocity : {.2f,.35f,.5f,.7f,.9f}) {
            double levels[2][32]{};
            for (int i = 0; i < 32; ++i) {
                const auto params = vary(p, i+1, key, velocity);
                voice.start(i+1, key, velocity, params);
                std::fill(l.begin(), l.end(), 0.f);
                std::fill(r.begin(), r.end(), 0.f);
                voice.addSamples(l.data(), r.data(), frames);
                for (int j = 0; j < frames; ++j)
                    levels[j >= split][i] += double(l[j])*l[j] + double(r[j])*r[j];
            }
            std::cout << presetName(3+lane) << ',' << key << ',' << velocity;
            for (auto& a : levels) {
                std::sort(std::begin(a), std::end(a));
                if (!(a[0] > 0 && std::isfinite(a[31]))) throw std::runtime_error("Invalid strike energy");
                // Linear interpolation on sorted levels in dB, rank q*(n-1).
                auto q = [&](double fraction) {
                    const double x = fraction * 31;
                    const int n = static_cast<int>(x);
                    return std::lerp(10*std::log10(a[n]),10*std::log10(a[n+1]),x-n);
                };
                std::cout << ',' << q(.95)-q(.05) << ',' << 10*std::log10(a[31]/a[0]);
            }
            std::cout << '\n';
        }
    }
}

void repeatMatrix() {
    std::cout << "instrument,midi,velocity,attack90,attackRange,decay90,decayRange\n";
    matrix<FeltPianoVoice>(0, [](const auto& p, int i, int key, float) {
        return varyFeltPianoParams(p.piano, p.noteVariation, i, key);
    });
    matrix<MalletVoice>(1, [](const auto& p, int i, int key, float velocity) {
        auto m = varyMalletParams(p.mallet, p.noteVariation, i, key);
        m.outputLevel *= malletVariationLevelGain(p.mallet, m, key, velocity, rate);
        return m;
    });
    matrix<MembraneVoice>(2, [](const auto& p, int i, int key, float) {
        return varyMembraneParams(p.membrane, p.noteVariation, i, key);
    });
    matrix<PluckedStringVoice>(3, [](const auto& p, int i, int key, float) {
        return varyPluckedStringParams(p.pluck, p.noteVariation, i, key);
    });
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "Usage: scoring_audit [comparison.wav | --matrix]\n";
        return 2;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--matrix") {
        repeatMatrix();
        return 0;
    }
    if (argc == 2) comparison(argv[1]);
    std::cout << std::fixed << std::setprecision(3);
    std::cout << "Live ratio deviations >1 cent (base voices, MIDI 24..96, tuning tables shown only on misses)\n";
    for (int sr : {44100, 48000, 96000}) {
        pitch<FeltPianoVoice>(sr, 0, makePreset(3).piano);
        pitch<MalletVoice>(sr, 1, makePreset(4).mallet);
        pitch<MembraneVoice>(sr, 2, makePreset(5).membrane);
        pitch<PluckedStringVoice>(sr, 3, makePreset(6).pluck);
    }
    bentNote();
    std::cout << "\nDry keyboard, first 250 ms, velocity 0.7, variation off\n";
    for (int sr : {44100, 48000, 96000})
        for (int lane = 0; lane < 4; ++lane) keyboard(lane, sr);
    std::cout << "\nControls, dry, 48 kHz, 100..350 ms\n";
    for (int lane = 0; lane < 4; ++lane) controls(lane);
    std::cout << "\nIsolated keys, stock solos, MIDI 24..96, first 250 ms\n";
    for (int lane = 0; lane < 4; ++lane)
        for (float v : {0.7f, 0.9f, 1.0f}) singleKeys(lane, v);
    std::cout << "\nIsolated repeats, dry RMS, 32 IDs, first 250 ms, velocity 0.7\n";
    for (int lane = 0; lane < 4; ++lane) {
        for (int key : {notes[lane], notes[lane]+12}) {
            for (int variant : {0, 1}) repeats(lane, key, variant);
            if (lane == 0) for (int variant : {2, 5}) repeats(lane, key, variant);
            if (lane == 3) for (int variant : {3, 4, 6}) repeats(lane, key, variant);
        }
    }
    std::cout << "\nSynchronous chord stress, all enabled lanes, 500 ms\n";
    for (int id = 0; id < kPresetCount; ++id) {
        chord(id, 3, 0.7f);
        chord(id, 3, 0.7f, true);
        chord(id, 3, 0.9f, true);
    }
    for (int id = 0; id < kPresetCount; ++id)
        for (int count : {3, 6, 10}) chord(id, count);
    std::cout << "\nFX state, 48 kHz\n";
    ramp();
    tail(false);
    tail(true);
    for (int n : {64, 128, 256, 512}) automation(n);
}
