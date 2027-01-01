#include "midi.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace strata::bounce {
namespace {

using Bytes = std::span<const uint8_t>;

void require(bool ok, std::string_view message) {
    if (!ok) throw std::runtime_error(std::string(message));
}

// A bounded reader for each MTrk chunk prevents malformed lengths and
// unterminated events from consuming bytes from a subsequent track.
struct Reader {
    Bytes data;

    Bytes take(size_t size) {
        require(size <= data.size(), "truncated MIDI chunk or event");
        auto result = data.first(size);
        data = data.subspan(size);
        return result;
    }

    bool tag(std::string_view text) {
        auto b = take(text.size());
        return std::equal(b.begin(), b.end(), text.begin());
    }

    uint32_t be(int n) {
        uint32_t value = 0;
        for (auto b : take(n)) value = (value << 8) | b;
        return value;
    }

    uint32_t variable() {
        uint32_t value = 0;
        for (auto b = 0; b < 4; ++b) {
            const auto c = take(1)[0];
            value = (value << 7) | (c & 127);
            if (c < 128) return value;
        }
        throw std::runtime_error("MIDI variable integer exceeds four bytes");
    }

    uint8_t payload() {
        const auto b = take(1)[0];
        require(b < 128, "expected a 7-bit MIDI data byte");
        return b;
    }
};

// FF 54 stores hundredths of a video frame. The 29.97 drop-frame
// representation omits labels 00 and 01 except at every tenth minute.
uint64_t timestamp(Bytes bytes, int rate) {
    require(bytes.size() == 5 && bytes[0] < 128, "invalid SMPTE offset");
    const int mode = bytes[0] >> 5;
    constexpr int fps[] = {24, 25, 30, 30};
    const int hour = bytes[0] & 31, minute = bytes[1], second = bytes[2];
    const int frame = bytes[3], fraction = bytes[4];
    require(hour < 24 && minute < 60 && second < 60 && frame < fps[mode] && fraction < 100,
            "SMPTE offset outside valid range");
    const int minutes = hour * 60 + minute;
    int frames = (minutes * 60 + second) * fps[mode] + frame;
    if (mode == 2) {
        require(second != 0 || minute % 10 == 0 || frame >= 2, "invalid drop-frame label");
        frames -= 2 * (minutes - minutes / 10);
    }
    const auto numerator = (100ULL * frames + fraction) * rate * (mode == 2 ? 1001 : 1);
    const auto denominator = 100 * (mode == 2 ? 30000 : fps[mode]);
    return (numerator + denominator / 2) / denominator;
}

std::string label(Bytes bytes) {
    std::string name;
    for (auto b : bytes.first(std::min<size_t>(255, bytes.size())))
        name += b >= 32 && b <= 126 ? static_cast<char>(b) : '?';
    return name;
}

uint64_t track(Reader in, Score& out, int rate) {
    std::string trackName;
    const auto before = out.notes;
    uint8_t running = 0;
    uint64_t tick = 0;
    while (!in.data.empty()) {
        tick += in.variable();
        require(!in.data.empty(), "missing event after MIDI delta");
        uint8_t status = in.data[0];
        if (status < 128) {
            require(running != 0, "missing running status");
            status = running;
        } else {
            in.take(1);
            running = status < 0xf0 ? status : 0;
        }

        Event event{tick, 0, status, 0, 0, 0, 0.};
        if (status == 0xff) {
            event.a = in.payload();
            const auto bytes = in.take(in.variable());
            switch (event.a) {
            case 0x2f:
                require(bytes.empty() && in.data.empty(), "invalid end-of-track event");
                for (int i = 0; i < 16; ++i) {
                    if (before[i] == out.notes[i] || trackName.empty()) continue;
                    auto& names = out.trackNames[i];
                    if (!names.empty()) names += " / ";
                    names += trackName;
                }
                return tick;
            case 0x03:
                trackName = label(bytes);
                continue;
            case 0x54:
                require(!tick && !out.startSample, "SMPTE offset must appear once at tick zero");
                out.startSample = timestamp(bytes, rate);
                continue;
            case 0x51:
                require(bytes.size() == 3, "tempo must contain three bytes");
                event.value = Reader{bytes}.be(3);
                require(event.value != 0, "zero microseconds per quarter");
                break;
            case 0x06: // marker
            case 0x07: { // cue point
                require(out.markers.size() < 4096, "too many cue points");
                event.value = static_cast<uint32_t>(out.markers.size());
                out.markers.push_back(label(bytes));
                break;
            }
            default:
                continue;
            }
        } else if (status == 0xf0 || status == 0xf7) {
            in.take(in.variable()); // framed SysEx, deliberately not sent to any device
            continue;
        } else {
            require(status < 0xf0, "invalid SMF event status");
            event.a = in.payload();
            const auto kind = status >> 4;
            if (kind != 12 && kind != 13) event.b = in.payload();
            if (kind == 9 && event.b) ++out.notes[status & 15];
        }
        require(out.events.size() < 2'000'000, "too many MIDI events");
        out.events.push_back(event);
    }
    throw std::runtime_error("missing end-of-track event");
}

// Accumulate elapsed time as a rational number of seconds. Round the
// absolute frame once per event, never the delta. No non-portable int128.
void schedule(Score& score, uint64_t lastTick, uint64_t rate) {
    const auto division = score.division;
    const bool smpte = division >= 0x8000;
    uint64_t denominator = division * 1'000'000ULL;
    uint32_t tempo = 500000;
    uint32_t units = tempo;
    if (smpte) {
        const int fps = 256 - (division >> 8);
        const int tpf = division & 255;
        require((fps == 24 || fps == 25 || fps == 29 || fps == 30) && tpf > 0,
                "invalid SMPTE frame rate or ticks per frame");
        denominator = (fps == 29 ? 30000 : fps) * tpf;
        units = fps == 29 ? 1001 : 1;
    }
    require(denominator > 0, "MIDI division must not be zero");
    constexpr uint64_t maxFrames = std::numeric_limits<uint32_t>::max() / 6;
    const uint64_t maxTime = (maxFrames / rate) * denominator +
                             (maxFrames % rate) * denominator / rate;
    uint64_t previous = 0, elapsed = 0;
    double beats = 0;
    auto advance = [&](uint64_t tick) {
        const auto delta = tick - previous;
        require(delta <= (maxTime - elapsed) / units, "score exceeds 24-bit stereo RIFF size limit");
        elapsed += delta * units;
        previous = tick;
        if (smpte) beats += (delta * units * 1.e6) / (denominator * double(tempo));
        else beats = double(tick) / division;
        return static_cast<uint32_t>((elapsed / denominator) * rate +
            ((elapsed % denominator) * rate + denominator / 2) / denominator);
    };
    std::stable_sort(score.events.begin(), score.events.end(),
                     [](const auto& a, const auto& b) { return a.tick < b.tick; });
    std::array<bool, 16> played{};
    for (auto& event : score.events) {
        const int c = event.status & 15;
        if ((event.status >> 4) == 12 && !played[c]) score.firstPrograms[c] = event.a;
        if ((event.status >> 4) == 9 && event.b) played[c] = true;
        event.frame = advance(event.tick);
        event.beat = beats;
        if (event.status == 0xff && event.a == 0x51) {
            tempo = event.value;
            if (!smpte) units = tempo;
        }
    }
    score.frames = advance(lastTick);
}

} // namespace

Score parseMidi(std::span<const uint8_t> bytes, int sampleRate) {
    require(sampleRate >= 32000 && sampleRate <= 192000, "sample rate outside 32000..192000");
    Reader in{bytes};
    require(in.tag("MThd"), "expected a Standard MIDI file (MThd)");
    Reader header{in.take(in.be(4))};
    Score score;
    score.format = static_cast<int>(header.be(2));
    score.tracks = static_cast<int>(header.be(2));
    score.division = static_cast<uint16_t>(header.be(2));
    require(score.format <= 1, "supported MIDI formats are 0 and 1");
    require(score.tracks >= 1 && score.tracks <= 1024 && (score.format == 1 || score.tracks == 1),
            "invalid track count for MIDI format");
    uint64_t lastTick = 0;
    for (int n = 1; n <= score.tracks; ++n) {
        try {
            require(in.tag("MTrk"), "expected MTrk");
            const auto bytes = in.take(in.be(4));
            lastTick = std::max(lastTick, track({bytes}, score, sampleRate));
        } catch (const std::runtime_error& e) {
            throw std::runtime_error("track " + std::to_string(n) + ": " + e.what());
        }
    }
    require(in.data.empty(), "unexpected data after final MIDI track");
    schedule(score, lastTick, sampleRate);
    return score;
}

} // namespace strata::bounce
