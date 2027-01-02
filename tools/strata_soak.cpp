// Continuous single-instrument sessions, one row per sound. No audio device.
// --paced follows a wall-clock schedule, without real-time thread priority.
#include "strata_bank.h"
#include "strata/instrument.h"
#include "core/alloc_tracker.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

double threadTime() {
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return ts.tv_sec + ts.tv_nsec * 1.e-9;
#endif
    return -1.;
}

struct Performance {
    int step = 0, previous = 0, sounding = 0;
    void play(strata::Instrument& inst, int root, double seconds, int length) {
        inst.sync(2 * seconds);
        if (seconds * 32 < step) return;
        const int bar = step / 64;
        const int tick = step++ % 64;
        // Controller rides and repeated attacks, with two bars to decay.
        if (seconds < length - 4) {
            const float swell = .5f - .5f * std::cos(.7853981634 * seconds);
            inst.cc(0, 1, 42 + int(62 * swell));
            inst.cc(0, 11, 114 - int(19 * swell));
            inst.pressure(.57f * swell);
        }
        if (tick != 0) return;
        constexpr int offsets[]{0, 7, 15, 22};
        for (int j = 0; j < sounding; ++j)
            inst.noteOff(0, previous + offsets[j]);
        sounding = 0;
        if (seconds >= length - 4) {
            inst.cc(0, 64, 0);
            return;
        }
        constexpr int pedal[]{0, 48, 96, 0};
        inst.cc(0, 64, pedal[bar % 4]);
        previous = root - 7 + (bar % 3 == 1 ? 5 : 0);
        sounding = 1 + bar % 4;
        for (int j = 0; j < sounding; ++j)
            inst.noteOn(0, previous + offsets[j], .6f + .09f * ((bar + j) % 4));
    }
};

bool run(int rate, int frames, int length, bool paced) {
    const int blocks = rate * length / frames;
    const double budget = double(frames) / rate;
    std::vector<float> l(frames), r(frames);
    std::vector<double> durations(blocks);
    strata::Instrument inst;
    inst.prepare(rate);
    const bool cpu = threadTime() >= 0;
    std::cout << "sound,name,rate,frames,blocks,paced,peak,guard_dB,new_calls,"
                 "wall_over,deadline_misses,cpu_over,cpu_mean_percent,cpu_p99_percent\n";
    for (int i = 0; i < strata::audit::count; ++i) {
        const auto p = strata::audit::sound(i, "artifacts/strata/Scoring");
        inst.reset();
        inst.setPatch(p.patch);
        inst.setTempo(120);
        inst.enableGuard(true);
        Performance events;
        int late = 0, over = 0, cpuOver = 0;
        double total = 0;
        float peak = 0;
        bool valid = true;
        proto::resetTrackedAllocations();
        const auto epoch = Clock::now();
        for (int n = 0; n < blocks; ++n) {
            const auto target = epoch + Seconds(n * budget);
            if (paced) std::this_thread::sleep_until(target);
            proto::setAllocationTracking(true);
            const double before = threadTime();
            const auto start = Clock::now();
            events.play(inst, p.root, n * budget, length);
            inst.render(l.data(), r.data(), frames);
            const auto end = Clock::now();
            const double elapsed = threadTime() - before;
            proto::setAllocationTracking(false);
            over += Seconds(end - start).count() > budget;
            if (paced) late += end > target + Seconds(budget);
            if (cpu) {
                valid &= elapsed >= 0 && before >= 0;
                durations[n] = elapsed;
                total += elapsed;
                cpuOver += elapsed > budget;
            }
            for (int j = 0; j < frames; ++j) {
                valid &= std::isfinite(l[j]) && std::isfinite(r[j]);
                peak = std::max({peak, std::abs(l[j]), std::abs(r[j])});
            }
        }
        const auto allocations = proto::trackedAllocations();
        std::cout << i + 1 << ',' << p.name << ',' << rate << ',' << frames << ',' << blocks
                  << ',' << paced << ',' << peak << ',' << inst.guardReductionDb() << ',';
#ifndef FILM_PROTOTYPE_NO_ALLOC_HOOKS
        std::cout << allocations;
#endif
        std::cout << ',' << over << ',';
        if (paced) std::cout << late;
        if (cpu) {
            std::sort(durations.begin(), durations.end());
            std::cout << ',' << cpuOver << ',' << 100 * total / (blocks * budget)
                      << ',' << 100 * durations[int(.99 * (blocks - 1))] / budget;
        } else std::cout << ",,,";
        std::cout << std::endl;
        if (!valid || !(peak > 1.e-6f && peak <= 1.f) || allocations) {
            std::cerr << "Invalid samples, timing or render allocation for " << p.name << '\n';
            return false;
        }
    }
    return true;
}
} // namespace

int main(int argc, char** argv) try {
    const bool paced = argc == 5 && std::string_view(argv[4]) == "--paced";
    if (argc != 4 && !paced) {
        std::cerr << "Usage: strata_soak RATE FRAMES SECONDS_PER_SOUND [--paced]\n";
        return 2;
    }
    const int rate = std::stoi(argv[1]), frames = std::stoi(argv[2]), length = std::stoi(argv[3]);
    if (rate < 32000 || rate > 192000 || frames < 32 || frames > 1024 ||
        frames * 32 > rate || length < 10 || length > 300 || length % 2) return 2;
    return run(rate, frames, length, paced) ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
