#include "bounce.h"
#include "midi.h"
#include "wave.h"
#include "strata/exchange.h"
#include "strata/instrument.h"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>

namespace strata::bounce {
namespace fs = std::filesystem;
namespace {

std::string read(const fs::path& path, uint64_t limit) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || in.tellg() < 0) throw std::runtime_error("cannot read " + path.string());
    const auto size = static_cast<uint64_t>(in.tellg());
    if (size > limit) throw std::runtime_error("file too large: " + path.string());
    std::string text(static_cast<size_t>(size), '\0');
    if (!in.seekg(0).read(text.data(), static_cast<std::streamsize>(size)))
        throw std::runtime_error("truncated file: " + path.string());
    return text;
}

Score loadScore(const fs::path& path, int rate) {
    const auto bytes = read(path, 64*1024*1024);
    return parseMidi({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, rate);
}

// Stage each file on its destination volume. No existing output is opened
// for writing, even while --replace is doing the two rendering passes.
class Outputs {
public:
    explicit Outputs(const Options& o) : replace(o.replace) {
        reserved.insert(fs::canonical(o.input));
    }
    void protect(const fs::path& p) { reserved.insert(fs::canonical(p)); }
    fs::path stage(const fs::path& output) {
        const auto path = fs::weakly_canonical(fs::absolute(output));
        if (!reserved.insert(path).second || fs::is_symlink(output) ||
            (fs::exists(path) && !fs::is_regular_file(path)))
            throw std::runtime_error("unsafe or duplicate destination: " + output.string());
        check(path);
        fs::create_directories(path.parent_path());
        for (int i = 0; i < 1000; ++i) {
            auto temp = path.parent_path() / (".strata-bounce-" + std::to_string(i));
            if (fs::create_directory(temp)) {
                files.emplace_back(temp / "render", path);
                return files.back().first;
            }
        }
        throw std::runtime_error("cannot stage output: " + output.string());
    }
    void commit() {
        for (const auto& [temp, path] : files) {
            check(path);
            fs::rename(temp, path);
        }
    }
    ~Outputs() {
        for (const auto& file : files) {
            std::error_code ignored;
            fs::remove(file.first, ignored);
            fs::remove(file.first.parent_path(), ignored);
        }
    }
private:
    void check(const fs::path& path) const {
        if (!replace && fs::exists(path))
            throw std::runtime_error(path.string() + " exists (use --replace to re-render)");
    }
    bool replace;
    std::set<fs::path> reserved;
    std::vector<std::pair<fs::path,fs::path>> files;
};

std::string filename(int channel) {
    return std::string(channel < 9 ? "ch0" : "ch") + std::to_string(channel + 1) + ".wav";
}

struct Route {
    Patch patch;
    std::string name;
    bool pinned = false;
    Wave stem;
    bool guard = true, floating = false;
    float reduction = 0, floatPeak = 0;
    fs::path path;
};

using Routes = std::map<int, Route>;

void select(Route& route, const std::string& spec, Outputs& outputs) {
    route.pinned = !spec.empty();
    auto bank = factory();
    size_t id = 0;
    if (route.pinned) {
        const char* end = spec.data() + spec.size();
        auto parsed = std::from_chars(spec.data(), end, id);
        if (parsed.ec != std::errc{} || parsed.ptr != end) {
            if (spec.ends_with(".strata")) {
                auto text = read(spec, 16384);
                if (!decodePatch(text, route.patch, route.name))
                    throw std::runtime_error("invalid Strata patch: " + spec);
                outputs.protect(spec);
                return;
            }
            auto pos = std::find_if(bank.begin(), bank.end(), [&](const auto& p){ return p.name == spec; });
            id = static_cast<size_t>(pos - bank.begin());
        }
    }
    if (id >= bank.size()) throw std::runtime_error("unknown patch '" + spec + "' (see --list)");
    route.patch = bank[id].patch;
    route.name = bank[id].name;
}

struct Player {
    Instrument synth;
    std::array<float, block> l{}, r{};
    uint32_t seed = 0;
    bool pinned = false;

    void start(const Route& route, int rate, int channel) {
        synth.prepare(rate);
        synth.enableGuard(route.guard);
        synth.setTempo(120);
        synth.setPatch(route.patch);
        pinned = route.pinned;
        seed = 0x1c6f0c23u + channel * 0x9e3779b9u;
    }
    void play(const Event& event) {
        const int c = event.status & 15, a = event.a, b = event.b;
        switch (event.status >> 4) {
        case 8: synth.noteOff(c, a, -1, b ? b/127.f : .5f); break;
        case 9: synth.noteOn(c, a, b/127.f); break;
        case 11:
            synth.cc(c, a, b);
            if (a == 120) synth.sync(event.beat);
            break;
        case 12:
            if (!pinned) synth.setPatch(factory()[a].patch);
            break;
        case 13: synth.pressure(a / 127.f); break;
        case 14: {
            int value = ((b << 7) + a) - 8192;
            synth.bend(c, value / (value < 0 ? 8192.f : 8191.f));
            break;
        }
        }
    }

    double uniform() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed / 4294967296.;
    }
    int quantize(float v, double scale) {
        if (v == 0) return 0;
        const double a = uniform();
        return static_cast<int>(std::round(v * scale + (a - uniform())));
    }
};

// Both passes share every note, controller, tempo and end-of-score boundary.
// Build fresh engines so all oscillators and reverberators start identically.
// Pass one measures all buses. Pass two quantizes each stem once and sums
// those exact integers, giving bit-exact recombination at unity gain.
double render(const Score& score, Routes& routes, int rate, uint32_t frames,
              int& latency, Wave* mix = nullptr, double gain = 1.) {
    std::map<int, Player> players;
    for (auto& [c, route] : routes) {
        players[c].start(route, rate, c);
        latency = players[c].synth.latencySamples();
    }
    uint32_t pos = 0;
    double peak = 0;
    const uint32_t trim = static_cast<uint32_t>(latency);
    auto runTo = [&](uint32_t end) {
        while (pos < end) {
            const auto stop = pos < trim ? std::min(trim, end) : end;
            const int n = static_cast<int>(std::min<uint32_t>(block, stop - pos));
            std::array<double, 2*block> sum{};
            Samples pcm{};
            for (auto& [c, player] : players) {
                player.synth.render(player.l.data(), player.r.data(), n);
                if (pos < trim) continue;
                Samples stem{};
                for (int i = 0; i < n; ++i) {
                    const float l = player.l[i], r = player.r[i];
                    if (!std::isfinite(l) || !std::isfinite(r))
                        throw std::runtime_error("non-finite sample in channel " + std::to_string(c+1));
                    if (!mix) {
                        peak = std::max({peak, std::abs(double(l)), std::abs(double(r))});
                        sum[2*i] += l;
                        sum[2*i+1] += r;
                    } else {
                        pcm[2*i] += stem[2*i] = player.quantize(l, fullScale * gain);
                        pcm[2*i+1] += stem[2*i+1] = player.quantize(r, fullScale * gain);
                    }
                }
                if (mix) {
                    auto& route = routes.at(c);
                    if (route.floating) {
                        for (int i = 0; i < n; ++i)
                            route.floatPeak = std::max({route.floatPeak, std::abs(player.l[i]), std::abs(player.r[i])});
                        route.stem.writeFloat(player.l.data(), player.r.data(), n);
                    } else route.stem.write(stem, n);
                }
            }
            if (pos >= trim) {
                if (mix) mix->write(pcm, n);
                else for (int i = 0; i < 2*n; ++i) peak = std::max(peak, std::abs(sum[i]));
            }
            pos += n;
        }
    };
    for (const auto& e : score.events) {
        runTo(e.frame);
        if (e.status == 0xff) {
            if (e.a == 0x51) {
                for (auto& entry : players) {
                    auto& synth = entry.second.synth;
                    synth.sync(e.beat);
                    synth.setTempo(60'000'000. / e.value);
                }
            }
        } else if (auto it = players.find(e.status & 15); it != players.end()) {
            it->second.play(e);
        }
    }
    runTo(score.frames);
    for (auto& entry : players) entry.second.synth.allNotesOff();
    runTo(frames + trim);
    for (auto& [c, player] : players)
        routes.at(c).reduction = player.synth.guardReductionDb();
    return peak;
}

void writePeak(std::ostream& out, Peak peak) {
    if (peak.value) out << peak.db();
    else out << "null";
}

void report(std::ostream& out, const Options& o, const Score& score, const Routes& routes,
            uint32_t frames, int latency, double gain, Peak peak) {
    out << std::setprecision(12)
        << "{\n  \"format\": " << score.format << ", \"tracks\": " << score.tracks
        << ", \"division\": " << score.division << ",\n  \"sample_rate\": " << o.rate
        << ", \"bits\": 24, \"frames\": " << frames << ", \"music_frames\": " << score.frames
        << ", \"tail_frames\": " << frames - score.frames << ",\n  \"latency_trimmed\": " << latency
        << ", \"gain_db\": " << 20 * std::log10(gain) << ", \"peak_dbfs\": ";
    writePeak(out, peak);
    if (score.startSample) out << ", \"start_sample\": " << *score.startSample;
    out << ",\n  \"channels\": [";
    bool first = true;
    for (const auto& [c, route] : routes) {
        if (!first) out << ',';
        first = false;
        out << "\n    {\"channel\": " << c+1 << ", \"notes\": " << score.notes[c]
            << ", \"tracks\": " << std::quoted(score.trackNames[c])
            << ", \"initial_patch\": " << std::quoted(route.name)
            << ", \"first_note_patch\": "
            << std::quoted(route.pinned ? route.name : factory()[score.firstPrograms[c]].name)
            << ", \"pinned\": " << (route.pinned ? "true" : "false")
            << ", \"peak_dbfs\": ";
        if (!route.floating) writePeak(out, route.stem.peak);
        else if (route.floatPeak > 0) out << 20 * std::log10(route.floatPeak);
        else out << "null";
        out << ", \"guard_enabled\": " << (route.guard ? "true" : "false")
            << ", \"max_reduction_db\": " << route.reduction
            << ", \"stem_bits\": " << (route.floating ? 32 : 24);
        if (!o.stems.empty()) out << ", \"stem\": " << std::quoted(filename(c));
        out << '}';
    }
    out << "\n  ],\n  \"tempo_map\": [";
    first = true;
    for (const auto& e : score.events) if (e.status == 0xff && e.a == 0x51) {
        if (!first) out << ',';
        first = false;
        out << "{\"frame\": " << e.frame << ", \"us_per_quarter\": " << e.value << '}';
    }
    out << "],\n  \"markers\": [";
    first = true;
    for (const auto& e : score.events) if (e.status == 0xff && e.a != 0x51) {
        if (!first) out << ',';
        first = false;
        out << "{\"frame\": " << e.frame << ", \"label\": " << std::quoted(score.markers[e.value]) << '}';
    }
    out << "],\n  \"program_changes\": [";
    first = true;
    for (const auto& e : score.events) if ((e.status >> 4) == 12) {
        int c = e.status & 15;
        if (!routes.contains(c) || routes.at(c).pinned) continue;
        if (!first) out << ',';
        first = false;
        out << "{\"frame\": " << e.frame << ", \"channel\": " << c + 1
            << ", \"id\": " << int(e.a) << ", \"name\": " << std::quoted(factory()[e.a].name) << '}';
    }
    out << "]\n}\n";
}

} // namespace

void inspect(const fs::path& file) {
    const auto score = loadScore(file, 48000);
    const auto bank = factory();
    std::cout << "MIDI format " << score.format << "  " << score.tracks << " track(s)  "
              << std::fixed << std::setprecision(3) << score.frames / 48000. << " s\n"
              << "Channel\tNotes\tProgram on first note\tSource tracks\n";
    for (int c = 0; c < 16; ++c) {
        if (!score.notes[c]) continue;
        const size_t id = score.firstPrograms[c];
        std::cout << c+1 << '\t' << score.notes[c] << '\t' << id << "  "
                  << (id < bank.size() ? bank[id].name : "assign --channel")
                  << '\t' << score.trackNames[c] << '\n';
    }
    for (const auto& e : score.events)
        if (e.status == 0xff && e.a != 0x51)
            std::cout << e.frame / 48000. << " s\t" << score.markers[e.value] << '\n';
}

void bounce(const Options& o) {
    auto score = loadScore(o.input, o.rate);
    if (o.startSample) score.startSample = o.startSample;
    const auto frames = score.frames + static_cast<uint32_t>(std::round(o.tail * o.rate));
    if (!frames) throw std::runtime_error("zero-duration bounce");
    const auto header = waveHeader(score, o.rate, frames);
    if (o.floatStems && o.stems.empty()) throw std::runtime_error("--float-stems requires --stems");
    const auto stemHeader = o.floatStems ? waveHeader(score, o.rate, frames, true) : header;
    Outputs outputs(o);
    Routes routes;
    for (int c = 0; c < 16; ++c) {
        if (score.notes[c]) select(routes[c], o.routes[c], outputs);
        else if (!o.routes[c].empty())
            throw std::runtime_error("assigned channel " + std::to_string(c+1) + " has no note-ons");
    }
    if (routes.empty()) throw std::runtime_error("MIDI contains no playable notes");
    bool tempoLimit = false;
    for (const auto& e : score.events) {
        int c = e.status & 15;
        if (e.status == 0xff && e.a == 0x51 && (e.value < 200000 || e.value > 2000000))
            tempoLimit = true;
        if ((e.status >> 4) == 12 && routes.contains(c) && !routes.at(c).pinned && e.a >= factory().size())
            throw std::runtime_error("unknown program " + std::to_string(e.a) + " on channel " +
                std::to_string(c+1) + " (use --channel to pin a patch)");
    }
    if (tempoLimit)
        std::cerr << "Tempo outside 30..300 BPM. Note timing preserved. Synced effects use the nearest limit.\n";

    const auto mixPath = outputs.stage(o.mix);
    fs::path reportPath;
    if (!o.report.empty()) reportPath = outputs.stage(o.report);
    if (!o.stems.empty()) {
        for (auto& [c, route] : routes) route.path = outputs.stage(o.stems / filename(c));
    }

    for (auto& [c, route] : routes) {
        route.guard = o.guard;
        route.floating = o.floatStems;
    }
    int latency = 0;
    const double peak = render(score, routes, o.rate, frames, latency);
    const double ceiling = std::pow(10., -.05 * o.headroom);
    // Reserve each stem's worst-case TPDF dither and rounding error.
    const double room = ceiling - 2. * routes.size() / fullScale;
    const double gain = peak > room ? room / peak : 1.;
    Wave mix;
    mix.open(mixPath, header);
    for (auto& entry : routes) {
        Route& route = entry.second;
        if (!route.path.empty()) route.stem.open(route.path, stemHeader);
    }
    render(score, routes, o.rate, frames, latency, &mix, gain);
    mix.close();
    for (auto& entry : routes) entry.second.stem.close();
    if (!reportPath.empty()) {
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(reportPath, std::ios::binary);
        report(file, o, score, routes, frames, latency, gain, mix.peak);
        file.close();
    }
    outputs.commit();
    std::cout << o.mix.string() << "  " << o.rate << " Hz / 24-bit stereo  " << frames
              << " frames  " << routes.size() << " MIDI channel(s)  "
              << std::fixed << std::setprecision(2) << 20 * std::log10(gain) << " dB gain  "
              << mix.peak.db() << " dBFS peak\n";
}

} // namespace strata::bounce
