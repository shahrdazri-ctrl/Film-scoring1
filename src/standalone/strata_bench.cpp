// Offline host simulation. Exercise a film-scoring template serially on one
// thread, including simultaneous attacks, clock, MIDI, pedal and tail work.
#include "strata/instrument.h"
#include "core/alloc_tracker.h"

#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <memory>
#include <vector>

namespace {
using namespace strata;
constexpr std::array programs{1, 4, 7, 19, 38, 30, 9, 12, 6, 42, 43, 46, 5, 28, 21, 36, 35, 26, 16, 33};

int argument(const char* value, int lo, int hi) {
    std::string_view s(value);
    int v = 0;
    auto result = std::from_chars(s.data(), s.data() + s.size(), v);
    return result.ec == std::errc{} && result.ptr == s.data() + s.size() && v >= lo && v <= hi ? v : 0;
}

struct Part {
    Instrument inst;
    int program = 0, base = 0, chord = 1, cycle = 0;

    void prepare(int index, int rate) {
        program = programs[index % programs.size()];
        const auto& preset = factory()[program];
        base = preset.root;
        chord = program == 1 || program == 7 || program == 19 || program == 28 ? 3 : 1;
        inst.prepare(rate);
        inst.setTempo(120);
        inst.setPatch(preset.patch);
    }

    void beat(int index, int frame) {
        // Stagger most entries but also exercise the cost of an aligned tutti.
        constexpr int intervals[]{0, 7, 14};
        if (frame > 0 && (frame + index) % 4 != 0)
            return;
        if (frame > 0)
            for (int j = 0; j < chord; ++j)
                inst.noteOff(0, base + cycle + intervals[j]);
        cycle = (frame / 4) % 2 ? 3 : 0;
        inst.cc(0, 1, 60 + (frame * 5 + index) % 31);
        if (program == 1)
            inst.cc(0, 64, (frame / 4) % 2 ? 0 : 127);
        for (int j = 0; j < chord; ++j)
            inst.noteOn(0, base + cycle + intervals[j], .71f - .09f * j);
    }
};

// Separate DSP cost from wall-clock stalls on time-shared build hosts.
#if defined(CLOCK_THREAD_CPUTIME_ID)
double threadSeconds() {
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return ts.tv_sec + ts.tv_nsec * 1e-9;
    return -1.;
}
#endif

bool measure(int rate, int frames, int count, int seconds, bool enabled) {
    using Clock = std::chrono::steady_clock;
    const int buffers = rate * seconds / frames;
    const double deadline = frames / double(rate);
    std::vector<double> timing(buffers);
#if defined(CLOCK_THREAD_CPUTIME_ID)
    std::vector<double> cpu(buffers);
    double cpuSum = 0;
    int cpuLate = 0;
    bool valid = true;
#endif
    std::vector<Part> parts(count);
    std::vector<float> left(frames), right(frames);
    for (int i = 0; i < count; ++i)
        parts[i].prepare(i, rate);
    proto::resetTrackedAllocations();
    proto::setAllocationTracking(true);
    double energy = 0, sum = 0;
    int strikes = 0, late = 0;
    for (int i = 0; i < buffers; ++i) {
#if defined(CLOCK_THREAD_CPUTIME_ID)
        double before = threadSeconds();
#endif
        auto start = Clock::now();
        const double beats = i * double(frames) * 2. / rate;
        const bool strike = enabled && beats >= strikes * .5;
        for (int k = 0; k < count; ++k) {
            auto& part = parts[k];
            part.inst.sync(beats);
            if (strike)
                part.beat(k, strikes);
            part.inst.render(left.data(), right.data(), frames);
            energy += left.back() * left.back() + right.back() * right.back();
        }
        if (strike)
            ++strikes;
        double dt = std::chrono::duration<double>(Clock::now() - start).count();
#if defined(CLOCK_THREAD_CPUTIME_ID)
        cpu[i] = threadSeconds() - before;
        valid &= before >= 0 && cpu[i] >= 0;
        cpuSum += cpu[i];
        cpuLate += cpu[i] > deadline;
#endif
        sum += dt;
        timing[i] = dt;
        if (dt > deadline)
            ++late;
    }
    proto::setAllocationTracking(false);
    std::sort(timing.begin(), timing.end());
    const auto ms = [&](double p) { return 1000 * timing[static_cast<int>(p * (buffers - 1))]; };
    std::printf("  {\"active\":%s,\"instances\":%d,\"buffers\":%d,\"budget_ms\":%.4f,"
                "\"mean_budget_percent\":%.3f,\"p50_ms\":%.5f,\"p99_ms\":%.5f,"
                "\"max_ms\":%.5f,\"over_budget\":%d,\"new_calls\":",
                enabled ? "true" : "false", count, buffers, 1000 * deadline, 100 * sum / (buffers * deadline),
                ms(.50), ms(.99), ms(1.), late);
#ifdef FILM_PROTOTYPE_NO_ALLOC_HOOKS
    std::printf("null");
#else
    std::printf("%llu", static_cast<unsigned long long>(proto::trackedAllocations()));
#endif
#if defined(CLOCK_THREAD_CPUTIME_ID)
    if (valid) {
        std::sort(cpu.begin(), cpu.end());
        std::printf(",\"thread_budget_percent\":%.3f,\"thread_p99_ms\":%.5f,"
                    "\"thread_max_ms\":%.5f,\"thread_over_budget\":%d",
                    100 * cpuSum / (buffers * deadline), 1000 * cpu[static_cast<int>(.99 * (buffers - 1))],
                    1000 * cpu.back(), cpuLate);
    }
#endif
    std::printf("}");
    return std::isfinite(energy) && (enabled ? energy > 0 : energy == 0) && !proto::trackedAllocations();
}
} // namespace

int main(int argc, char** argv) {
    int instances = argc > 1 ? argument(argv[1], 1, 64) : 13;
    int frames = argc > 2 ? argument(argv[2], 16, 4096) : 256;
    int seconds = argc > 3 ? argument(argv[3], 1, 300) : 8;
    int rate = argc > 4 ? argument(argv[4], 32000, 192000) : 48000;
    if (!instances || !frames || !seconds || !rate || argc > 5) {
        std::fprintf(
            stderr,
            "usage: strata_bench [instances 1..64] [block 16..4096] [seconds 1..300] [rate 32000..192000]\n");
        return 2;
    }
    std::printf("{\"rate\":%d,\"block\":%d,\"serial_offline\":[\n", rate, frames);
    bool ok = measure(rate, frames, instances, seconds, false);
    std::printf(",\n");
    ok &= measure(rate, frames, instances, seconds, true);
    std::printf("\n]}\n");
    return ok ? 0 : 1;
}
