// Compile against both trees. Same events, sample offsets, factory programs
// and release tails, with no dependency on parameters added after 0.2.0.
#include "core/wav.h"
#include "strata/instrument.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <vector>

using namespace strata;
namespace {
constexpr int rate = 48000;
struct Event {
    int at, key, value; // negative keys encode controllers
};
void example(const std::filesystem::path& path, int program, const char* file) {
    Instrument synth;
    synth.prepare(rate);
    synth.setPatch(factory()[program].patch);
    synth.setTempo(100);
    std::vector<Event> events;
    auto note = [&](int ms, int key, int v, int length) {
        events.push_back({ms, key, v});
        events.push_back({ms + length, key, 0});
    };
    auto cc = [&](int ms, int n, int v) { events.push_back({ms, -n, v}); };
    if (program == 1) {
        cc(50, 64, 112);
        note(100, 38, 57, 1050);
        note(140, 57, 63, 780);
        note(620, 65, 77, 1050);
        note(1225, 76, 55, 450);
        cc(1730, 64, 46);
        for (int i = 0; i < 7; ++i) note(2000 + i * 360, 72, 83, 212);
        cc(4390, 64, 0);
        cc(4500, 64, 124);
        note(4540, 34, 75, 900);
        note(4580, 53, 73, 1220);
        note(4640, 62, 87, 990);
        note(5170, 69, 61, 1250);
        note(5810, 64, 52, 1090);
        cc(6960, 64, 37);
        cc(7230, 64, 0);
    } else if (program == 3 || program == 4) {
        constexpr int pitches[] = {50,57,64,69,72,69,64,57,46,53,60,64,67,64,60,53};
        for (int i = 0; i < 16; ++i)
            note(100 + i * 195, pitches[i], 63 + 10 * (i % 4), program == 3 ? 245 : 850);
        for (int i = 0; i < 8; ++i) note(3340 + 201 * i, 67, 89, 175);
        int ms = 5200;
        for (int k : {43,50,58,64,69,74}) {
            note(ms, k, 89 - (k - 43), 1840);
            ms += 81;
        }
    } else if (program == 42) {
        for (int ms : {100, 1270, 1940, 2480}) note(ms, 38, 107, 465);
        note(1190, 45, 46, 105);
        for (int i = 0; i < 18; ++i) note(3040 + i * 126, 43, 31 + 5*i, 182);
        note(5530, 43, 70, 330);
        note(5600, 34, 121, 1730);
    } else {
        for (int k : {38,57,62,65,76}) note(100 + (k - 38) * 8, k, 61, 6860);
        for (int i = 0; i <= 320; ++i) {
            cc(20 * i, 1, 18 + std::min(i, 320 - i) * 88 / 160);
            cc(20 * i, 11, 81 + std::min(i, 320 - i) * 39 / 160);
        }
    }
    std::stable_sort(events.begin(), events.end(), [](Event a, Event b) { return a.at < b.at; });
    std::vector<float> l(rate * 10), r(l.size());
    int frame = 0;
    auto advance = [&](int to) {
        while (frame < to) {
            const int n = std::min(257, to - frame);
            synth.render(l.data()+frame, r.data()+frame, n);
            frame += n;
        }
    };
    for (const auto& e : events) {
        advance(e.at * (rate / 1000));
        if (e.key < 0) synth.cc(0, -e.key, e.value);
        else if (e.value) synth.noteOn(0, e.key, e.value / 127.f);
        else synth.noteOff(0, e.key);
    }
    advance(static_cast<int>(l.size()));
    std::cout << factory()[program].name << '\n';
    if (!proto::writeWavFloat32((path / file).string(), l, r, rate))
        throw std::runtime_error("WAV write failed");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::filesystem::create_directories(argv[1]);
    example(argv[1], 1, "01-Blackwood-Felt.wav");
    example(argv[1], 4, "02-Salt-Harp.wav");
    example(argv[1], 3, "03-Bone-Marimba.wav");
    example(argv[1], 42, "04-Hide-and-Ash.wav");
    example(argv[1], 0, "05-Glass-Meridian.wav");
}
