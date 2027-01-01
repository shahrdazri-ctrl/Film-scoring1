#include "bounce.h"
#include "midi.h"
#include "strata/exchange.h"
#include "strata/instrument.h"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace strata::bounce;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

int checks = 0;

void check(bool condition, const char* name) {
    ++checks;
    if (!condition) throw std::runtime_error(name);
}

template<typename F>
void reject(F f, const char* name) {
    try { f(); }
    catch (const std::runtime_error&) { ++checks; return; }
    throw std::runtime_error(name);
}

Bytes smf(const std::vector<Bytes>& tracks, int division = 480) {
    auto b = [](int n) { return static_cast<uint8_t>(n); };
    Bytes bytes{'M','T','h','d', 0,0,0,6, 0,b(tracks.size() > 1),0,b(tracks.size()),
                b(division>>8),b(division)};
    for (const auto& tr : tracks) {
        const auto n = static_cast<int>(tr.size());
        bytes.insert(bytes.end(), {'M','T','r','k',b(n>>24),b(n>>16),b(n>>8),b(n)});
        bytes.insert(bytes.end(), tr.begin(), tr.end());
    }
    return bytes;
}

void parser() {
    const Bytes format0{0,0x90,48,99, 0,55,86, 0x83,0x60,48,0, 0,55,0, 0,0xff,47,0};
    const Bytes conductor{0x81,0x70,0xff,0x51,3,0x0f,0x42,0x40, 0,0xff,47,0};
    auto data = smf({format0});
    auto a = parseMidi(data,44100);
    check(a.frames == 22050 && a.notes[0] == 2 && a.events.size() == 4, "format 0 running status");
    check(a.events[1].a == 55 && a.events[2].b == 0, "same-tick order, zero-velocity release");
    auto b = parseMidi(smf({conductor, format0}),48000);
    check(b.frames == 36000 && b.events[2].frame == 12000 && b.events[3].frame == 36000,
          "tempo map from conductor track");
    auto c = parseMidi(smf({conductor, format0}, 0xe728),48000);
    check(c.frames == 23040 && c.events[3].beat == .72, "SMPTE 25 fps independent of tempo");
    auto d = parseMidi(smf({format0}, 0xe310),48000);
    check(d.frames == 48048, "SMPTE 29.97");
    const Bytes offset{0,0xff,0x54,5,0x41,0,0,0,0,0,0xff,47,0};
    auto drop = parseMidi(smf({offset,format0}),48000);
    check(drop.startSample == 172799827 && drop.frames == 24000,
          "29.97 drop frame hour timestamp preserves music duration");
    const Bytes subframe{0,0xff,0x54,5,0x20,0,0,3,50,0,0xff,47,0};
    check(parseMidi(smf({subframe,format0}),48000).startSample == 6720, "fractional SMPTE frame");
    Bytes longTrack;
    for (int i = 0; i < 20000; ++i) longTrack.insert(longTrack.end(), {1,0xb0,1,64});
    longTrack.insert(longTrack.end(), {0,0xff,47,0});
    const auto length = parseMidi(smf({longTrack}, 960),44100).frames;
    check(length == 459375, "fractional frames do not drift");
    for (size_t n = 0; n < data.size(); ++n)
        reject([&]{ parseMidi(std::span(data).first(n),48000); }, "truncated MIDI file");
    auto bad = [&](Bytes tr) {
        reject([&]{ parseMidi(smf({tr}),48000); }, "malformed track accepted");
    };
    bad({0,0x90,56,99});
    bad({0,54,52,0,0xff,47,0});
    bad({0,0xff,47,0,99});
    bad({0,0xff,81,3,0,0,0,0,0xff,47,0});
    bad({0,0xff,81,2,3,4,0,0xff,47,0});
    bad({0x80,0x80,0x80,0x80,0,0xff,47,0});
    bad({0,0x90,0x90,88,0,0xff,47,0});
    bad({0,0x90,64,92,0,0xf0,1,0xf7,0,65,92,0,0xff,47,0});
    bad({0,0xff,6,0x81,0x01,99,0,0xff,47,0});
    bad({0,0xff,0x54,5,0x40,1,0,0,0,0,0xff,47,0});
    bad({0,0xff,0x54,5,0x20,1,0,25,0,0,0xff,47,0});
    bad({0xff,0xff,0xff,0x7f,0xff,47,0});
    reject([&]{ parseMidi(smf({format0},0),48000); }, "zero division");
    reject([&]{ parseMidi(smf({format0},0xe700),48000); }, "zero SMPTE resolution");
    data[9] = 2;
    reject([&]{ parseMidi(data,48000); }, "format 2");
}

struct Sandbox {
    fs::path root;
    Sandbox() {
        for (int i = 0; i < 1000; ++i) {
            root = fs::temp_directory_path() / ("strata_bounce_tests_" + std::to_string(i));
            if (fs::create_directory(root)) return;
        }
        throw std::runtime_error("cannot create test directory");
    }
    ~Sandbox() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

void saveMidi(const fs::path& path, const Bytes& data) {
    std::ofstream f(path,std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}
std::string read(const fs::path& path) {
    std::ifstream f(path,std::ios::binary);
    if (!f) throw std::runtime_error("missing output " + path.string());
    return {std::istreambuf_iterator<char>(f), {}};
}

std::vector<int> samples(const fs::path& path) {
    const auto wav = read(path);
    auto u = [&](size_t at, int n) {
        int result = 0;
        for (int i = n-1; i >= 0; --i)
            result = result * 256 + static_cast<unsigned char>(wav.at(at+i));
        return result;
    };
    check(wav.starts_with("RIFF") && wav.substr(8,8) == "WAVEfmt " &&
          u(4,4) + 8 == int(wav.size()), "valid RIFF length");
    check(u(20,2) == 1 && u(22,2) == 2 && u(24,4) == 48000 && u(34,2) == 24,
          "24-bit stereo PCM metadata");
    size_t pos = 12;
    while (wav.substr(pos,4) != "data") pos += 8 + u(pos+4,4);
    check(pos+8+u(pos+4,4) == wav.size(), "valid WAV data size");
    std::vector<int> pcm;
    for (pos += 8; pos < wav.size(); pos += 3) {
        auto v = u(pos,3);
        pcm.push_back((v & 0x800000) ? v - 0x1000000 : v);
    }
    return pcm;
}

void files() {
    const Sandbox dir;
    Options o;
    o.input = dir.root / "test.mid";
    o.mix = dir.root / "test.wav";
    o.stems = dir.root / "stems";
    o.report = dir.root / "report.json";
    o.tail = .1;
    o.headroom = 33.;
    o.startSample = 172800000;
    const auto custom = dir.root / "custom.strata";
    std::ofstream(custom,std::ios::binary) << strata::encodePatch(strata::factory()[0].patch, "Test patch");
    o.routes[0] = custom.string();
    o.routes[1] = "Velvet Arc";
    const Bytes tempo{0,0xff,6,2,'A','1', 0,0xff,81,3,7,0xa1,0x20, 0,0xff,47,0};
    const Bytes piano{0,0xc0,126, 0,0x90,55,125, 1,0xb0,64,127, 14,0xb0,7,97,
                      1,10,46, 5,0x80,55,64, 0x81,0x5b,0xb0,64,0, 0,0xff,47,0};
    const Bytes synth{0,0xc1,4, 0,0x91,50,120, 24,0xe1,0,75, 48,0xd1,77,
                      0,0xb1,1,99, 0,11,104, 0,74,81, 0,91,60, 120,0x81,50,0, 0,0xff,47,0};
    const Bytes change{0,0xff,3,3,'S','F','X',0,0xcf,5, 0,0x9f,62,101, 120,0x8f,62,0, 0,0xff,47,0};
    saveMidi(o.input,smf({tempo,piano,synth,change}));
    bounce(o);
    auto report = read(o.report);
    check(report.find("Test patch") != report.npos && report.find("Velvet Arc") != report.npos &&
          report.find("\"id\": 5") != report.npos && report.find("\"id\": 126") == report.npos,
          "patch, named preset and program-change routing");
    check(report.find("\"tracks\": \"SFX\"") != report.npos &&
          report.find("\"first_note_patch\": \"Tin Constellation\"") != report.npos,
          "source track and effective first sound");
    check(read(o.mix).find("cue ") != std::string::npos && read(o.mix).find("A1") != std::string::npos,
          "cue points embedded");
    auto stamped = read(o.mix);
    const auto bext = stamped.find("bext");
    check(bext != std::string::npos && stamped.size() > bext + 610, "BWF header length");
    uint64_t time = 0;
    for (int i = 7; i >= 0; --i)
        time = time*256 + static_cast<unsigned char>(stamped.at(bext + 8 + 338 + i));
    check(time == *o.startSample && report.find("\"start_sample\": 172800000") != report.npos,
          "spotting time matches JSON and BWF");
    auto x = samples(o.mix);
    auto a = samples(o.stems / "ch01.wav");
    auto b = samples(o.stems / "ch02.wav");
    auto c = samples(o.stems / "ch16.wav");
    check(x.size() == 33600 && a.size() == x.size() && b.size() == x.size() && c.size() == x.size(),
          "stems have identical duration including tail");
    check(!fs::exists(o.stems / "ch03.wav"), "empty channels omitted");
    int peak = 0;
    bool sums = true;
    for (size_t i = 0; i < x.size(); ++i) {
        sums &= x[i] == a[i] + b[i] + c[i];
        peak = std::max(peak,std::abs(x[i]));
    }
    check(sums, "stems sum exactly");
    check(peak > 1000 && peak <= std::pow(10.,-33./20) * 8388608, "headroom applied");
    reject([&]{ bounce(o); }, "overwrite protection");
    o.replace = true;
    o.floatStems = true;
    o.guard = false;
    bounce(o);
    const auto floating = read(o.stems / "ch01.wav");
    const auto data = floating.size() - 8 - 4 * x.size();
    check(floating.at(20) == 3 && floating.at(34) == 32 && floating.find("fact") < data &&
          floating.substr(data, 4) == "data", "aligned float stems with sample count");
    const auto level = o.headroom;
    o.headroom = 0.;
    bounce(o);
    check(read(o.stems / "ch01.wav") == floating, "mix attenuation leaves float stems untouched");
    o.stems.clear();
    reject([&]{ bounce(o); }, "float stems require directory");
    o.headroom = level;
    o.guard = true;
    o.floatStems = false;
    bounce(o);
    check(samples(o.mix) == x, "repeatability without stem export");
    o.routes[0].clear();
    reject([&]{ bounce(o); }, "out of range program");
    o.routes[0] = "0";
    o.report = o.mix;
    reject([&]{ bounce(o); }, "duplicate output");
    check(samples(o.mix) == x, "failed bounce preserves old mix");
    o.report.clear();
    o.mix = o.input;
    reject([&]{ bounce(o); }, "input collision");
}

void alignment() {
    const Sandbox dir;
    Options o;
    o.input = dir.root / "sync.mid";
    o.mix = dir.root / "sync.wav";
    o.tail = .1;
    o.headroom = 0;
    // Compare with direct playback, including non-block-aligned events.
    saveMidi(o.input,smf({{17,0x90,48,75, 69,0x80,48,0, 0,0xff,47,0}}));
    bounce(o);
    auto x = samples(o.mix);
    strata::Instrument synth;
    synth.prepare(o.rate);
    synth.setTempo(120);
    synth.setPatch(strata::factory()[0].patch);
    int latency = synth.latencySamples();
    std::vector<float> l(9100+latency), r(l.size());
    synth.render(l.data(),r.data(),850);
    synth.noteOn(0,48,75/127.f);
    synth.render(l.data()+850,r.data()+850,3450);
    synth.noteOff(0,48);
    synth.allNotesOff();
    synth.render(l.data()+4300,r.data()+4300,4800+latency);
    check(x.size() == 18200 && latency > 0, "latency compensation length");
    double maxError = 0;
    for (int i = 0; i < 9100; ++i) {
        maxError = std::max({maxError, std::abs(x[2*i] - 8388608. * l[i+latency]),
                            std::abs(x[2*i+1] - 8388608. * r[i+latency])});
    }
    check(maxError <= 1.5, "exact timing against direct render within TPDF quantization error");
}

} // namespace

int main() {
    try {
        parser();
        files();
        alignment();
        std::cout << "Strata MIDI bounce: " << checks << " checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Bounce test failed: " << e.what() << '\n';
        return 1;
    }
}
