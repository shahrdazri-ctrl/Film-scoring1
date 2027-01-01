#include "bounce.h"
#include "strata/patch.h"

#include <charconv>
#include <iostream>
#include <stdexcept>

namespace {
using strata::bounce::Options;

constexpr auto usage = R"(Strata / offline stereo and stem renderer
  strata_bounce --list
  strata_bounce --inspect cue.mid
  strata_bounce cue.mid cue.wav [options]
  --channel N=PATCH   Pin channel 1..16 to a zero-based ID, name or .strata file
                      Repeat for other channels. Unpinned channels follow MIDI
                      program changes and start on factory patch 0.
  --rate HZ           Sample rate from 32000 to 192000 (default 48000)
  --tail SECONDS      Extra decay after the final track ends (0..180, default 6)
  --headroom DB       Sample-peak headroom (0..36, default 3), attenuation only
  --start-sample N    BWF sample timestamp overriding the MIDI SMPTE offset
  --stems DIR         Write aligned ch01.wav, ch02.wav, ... for played channels
  --report FILE       Write JSON with timing, patch assignments and measured levels
  --float-stems       Print 32-bit float stems before mix attenuation and dither
  --no-guard          Disable channel peak limiting, preserving print alignment
  --replace           Allow replacement of previous renders
  --help              Print this guide
)";

template<typename T>
T number(std::string_view text, std::string_view key, T low, T high) {
    T value{};
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || !(value >= low && value <= high))
        throw std::runtime_error("invalid " + std::string(key) + " '" + std::string(text) + "'");
    return value;
}

Options parse(int argc, char** argv) {
    if (argc < 3) throw std::runtime_error("expected input MIDI and output WAV paths");
    Options o;
    o.input = argv[1];
    o.mix = argv[2];
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--float-stems") { o.floatStems = true; continue; }
        if (arg == "--no-guard") { o.guard = false; continue; }
        if (arg == "--replace") { o.replace = true; continue; }
        if (++i == argc || !argv[i][0]) throw std::runtime_error("missing value for " + arg);
        const std::string value = argv[i];
        if (arg == "--rate") o.rate = number(value, arg, 32000, 192000);
        else if (arg == "--tail") o.tail = number(value, arg, 0., 180.);
        else if (arg == "--headroom") o.headroom = number(value, arg, 0., 36.);
        else if (arg == "--start-sample")
            o.startSample = number<uint64_t>(value, arg, 0, 192000ULL * 86400 - 1);
        else if (arg == "--stems") o.stems = value;
        else if (arg == "--report") o.report = value;
        else if (arg == "--channel") {
            auto sep = value.find('=');
            if (sep == value.npos || sep + 1 == value.size())
                throw std::runtime_error("expected --channel N=PATCH");
            auto& route = o.routes[number(value.substr(0, sep), "channel", 1, 16) - 1];
            if (!route.empty()) throw std::runtime_error("duplicate channel assignment " + value);
            route = value.substr(sep + 1);
        } else throw std::runtime_error("unknown option " + arg);
    }
    if (o.startSample && *o.startSample >= o.rate * 86400ULL)
        throw std::runtime_error("--start-sample must be within the first 24 hours at --rate");
    return o;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--list") {
        int index = 0;
        for (const auto& preset : strata::factory())
            std::cout << index++ << '\t' << preset.role << '\t' << preset.name << '\n';
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return 0;
    }
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--inspect")
            strata::bounce::inspect(argv[2]);
        else strata::bounce::bounce(parse(argc, argv));
    } catch (const std::exception& e) {
        std::cerr << "strata_bounce: " << e.what() << "\nRun strata_bounce --help for usage.\n";
        return 1;
    }
}
