#include "strata/grains.h"
#include "core/dsp_util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace strata {
namespace {

struct Stereo {
    float l = 0, r = 0;
};

float unit(float x) {
    return std::isfinite(x) ? std::clamp(x, 0.f, 1.f) : 0.f;
}

float square(float x) {
    return x * x;
}

// Precomputed, DC-normalized fractional delays. Resampling up a fifth or
// octave needs a narrower passband to suppress high partials folding down.
constexpr int taps = 24;
constexpr unsigned phases = 1024;
using Kernel = std::array<float, taps>;
using Bank = std::array<Kernel, phases>;
struct Filters {
    std::array<Bank, 4> banks{};
    Filters() {
        constexpr double bandwidth[]{.907, .644, .559, .405};
        for (int b = 0; b < 4; ++b) {
            for (unsigned i = 0; i < phases; ++i) {
                auto& k = banks[b][i];
                double dc = 0;
                for (int j = 0; j < taps; ++j) {
                    double x = j - (taps / 2 - 1) - i / double(phases);
                    double a = proto::kPi * x * bandwidth[b];
                    double w = proto::kTwoPi * x / taps;
                    double window = .42 + .50 * std::cos(w) + .08 * std::cos(2 * w);
                    k[j] = static_cast<float>(window * (a == 0 ? 1. : std::sin(a) / a));
                    dc += k[j];
                }
                for (float& value : k)
                    value /= static_cast<float>(dc);
            }
        }
    }
};

const Filters& kernels() {
    static const Filters table;
    return table;
}

struct Grain {
    const Bank* bank = nullptr;
    double head = 0, speed = 1;
    double cosine = 1, sine = 0, cosStep = 1, sinStep = 0;
    float left = 0, right = 0;
    int remaining = 0;
    int wait = 0;
    double phase = 0;

    // Rotate the Hann oscillator rather than evaluating trig at audio rate.
    float window() {
        const float gain = static_cast<float>(.5 - .5 * cosine);
        const double x = cosine;
        cosine = x * cosStep - sine * sinStep;
        sine = sine * cosStep + x * sinStep;
        --remaining;
        return gain;
    }
};

constexpr int overlap = 6;

} // namespace

struct Grains::State {
    explicit State(double rate)
        : sr(rate), capacity(static_cast<int>(std::ceil(rate * 4.))), tape(capacity + taps),
          smooth(1. - std::exp(-1. / (.009 * sr))) {
        (void)kernels();
    }

    const double sr;
    const int capacity;
    std::vector<Stereo> tape;
    const float smooth;
    std::array<Grain, overlap> grains{};
    proto::SplitMix64 random;
    int cursor = 0;
    uint64_t written = 0;
    int64_t firstSignal = -1, lastSignal = -1;
    double blend = 0, clock = 0;
    bool initial = true, active = false, frozen = false;
    unsigned serial = 0;

    void clear() noexcept {
        // Invalidating the absolute read positions clears every sample in O(1).
        cursor = 0;
        written = 0;
        firstSignal = lastSignal = -1;
        serial = 0;
        random = proto::SplitMix64{};
        grains.fill({});
        initial = true;
        active = frozen = false;
        blend = 0;
    }

    void append(Stereo x, bool hold) {
        if (!hold)
            frozen = false;
        if (frozen)
            return;
        const auto frame = static_cast<int64_t>(written);
        // A held patch restored into an empty session arms on its first sound.
        // Avoid freezing a blank tape on the first sample or after a long rest.
        if (lastSignal >= 0 && frame - lastSignal > 2.1 * sr)
            firstSignal = -1;
        if (hold && firstSignal >= 0 && frame - firstSignal >= .55 * sr) {
            frozen = true;
            return;
        }
        if (std::max(std::abs(x.l), std::abs(x.r)) > 1.e-5f) {
            if (firstSignal < 0)
                firstSignal = frame;
            lastSignal = frame;
        }
        tape[cursor] = x;
        // Duplicate the first taps after the wrap for contiguous FIR reads.
        if (cursor < taps)
            tape[cursor + capacity] = x;
        if (++cursor == capacity)
            cursor = 0;
        ++written;
    }

    void spawn(Grain& g, const GrainParams& p, double length) {
        constexpr int intervals[]{-12, -7, 0, 5, 7, 12};
        int n = std::clamp(p.interval, 0, 7);
        if (n == 6)
            n = std::array{0, 2, 5}[serial % 3];
        if (n == 7)
            n = std::array{2, 4, 2, 5}[serial % 4];
        ++serial;
        const float drift = unit(p.drift);
        const double speed = std::exp2((intervals[n] + .21 * random.bipolar() * drift) / 12.);
        const bool backwards = random.unipolar() < unit(p.reverse);
        // Jitter each launch around its own lane. Six independent random
        // walks eventually put all the windows on top of each other, then
        // leave holes in an otherwise continuous bed. Correct spacing at
        // the *next* boundary without touching any sounding read head.
        const double phase = g.phase - clock;
        const double correction = phase - std::round(phase) + .046 * random.bipolar();
        const int frames = static_cast<int>(length * (1. + std::clamp(correction, -.1, .1)));
        const double margin = .005 * sr; // the FIR always has history on both sides
        const double base = sr * 1.25 * square(unit(p.lookback));
        const double scatter = sr * .86 * square(unit(p.scatter));
        double scan = base + scatter * random.unipolar();
        if (frozen) {
            // Preserve the scan range when a short capture can't fit the
            // requested delay. Clipping every read to the same start point
            // turns the first few milliseconds into a repeating transient.
            const double room = double(written) - firstSignal - speed * frames - margin;
            if (room < base + scatter)
                scan *= room / (base + scatter);
        }
        const double lag = margin + scan;
        // The entire read path lies behind the write head even if recording
        // stops halfway through this grain. At maximum settings a reverse read
        // ages by < 2.116 + .539 * (1 + 2.025) seconds, inside the 4 s buffer.
        g.head = double(written) - lag - (backwards ? 0. : speed * frames);
        g.speed = backwards ? -speed : speed;
        g.bank = &kernels().banks[std::max(n - 2, 0)];
        g.remaining = frames;
        g.cosine = 1;
        g.sine = 0;
        const double step = proto::kTwoPi / (frames - 1);
        g.cosStep = std::cos(step);
        g.sinStep = std::sin(step);
        const float pan = .85f * drift * random.bipolar();
        g.left = .59f * std::sqrt(1.f - pan);
        g.right = .59f * std::sqrt(1.f + pan);
    }

    Stereo read(const Grain& g) const {
        if (g.head < taps / 2)
            return {};
        const auto frame = static_cast<uint64_t>(g.head);
        int start = cursor - static_cast<int>(written - frame) - (taps / 2 - 1);
        if (start < 0)
            start += capacity;
        const auto& filter = (*g.bank)[static_cast<unsigned>((g.head - frame) * phases)];
        const Stereo* input = tape.data() + start;
        Stereo sum;
        for (int j = 0; j < taps; ++j) {
            sum.l += filter[j] * input[j].l;
            sum.r += filter[j] * input[j].r;
        }
        // Fade across the beginning of the performance when a read spans it.
        const float edge = std::min(1., (g.head - taps / 2) / (.002 * sr));
        return {sum.l * edge, sum.r * edge};
    }

    Stereo tick(Stereo x, const GrainParams& p, double length, float target) {
        append(x, p.freeze);
        if (initial) {
            initial = false;
            blend = target;
        }
        blend += smooth * (target - blend);
        if (std::abs(target - blend) < 1.e-5f)
            blend = target;
        if (blend == 0) {
            active = false;
            return x;
        }
        // A restored Hold patch may have only 550 ms of audio. Fit even
        // the fastest reader in the pattern, with room for drift, timing
        // jitter and the resampling kernel at both ends of the window.
        if (frozen) {
            constexpr double fastest[]{.5, .668, 1., 1.335, 1.499, 2., 2., 2.};
            const double available = double(written) - firstSignal;
            length = std::min(length, .84 * available / fastest[std::clamp(p.interval, 0, 7)]);
        }
        if (!active) {
            clock = 0;
            grains.fill({});
            for (int i = 0; i < overlap; ++i) {
                grains[i].phase = i / double(overlap);
                grains[i].wait = static_cast<int>(length * grains[i].phase);
            }
            active = true;
        }
        Stereo wet;
        for (auto& g : grains) {
            if (g.wait > 0) {
                --g.wait;
                continue;
            }
            if (!g.remaining)
                spawn(g, p, length);
            const Stereo y = read(g);
            const float w = g.window();
            g.head += g.speed;
            wet.l += y.l * w * g.left;
            wet.r += y.r * w * g.right;
        }
        clock += 1. / length;
        if (clock >= 1.)
            clock -= 1.;
        const float direct = std::sqrt(std::max(0., 1. - blend * blend));
        const float mix = static_cast<float>(blend);
        return {x.l * direct + wet.l * mix, x.r * direct + wet.r * mix};
    }
};

Grains::Grains() = default;
Grains::~Grains() = default;

void Grains::prepare(double rate) {
    state_ = std::make_unique<State>(std::isfinite(rate) ? std::clamp(rate, 32000., 192000.) : 48000.);
}

void Grains::reset() noexcept {
    if (state_)
        state_->clear();
}

void Grains::process(float* left, float* right, int frames, const GrainParams& p) noexcept {
    if (!state_)
        return;
    const double length = state_->sr * (.035 + .455 * square(unit(p.length)));
    const float target = unit(p.mix);
    for (int i = 0; i < frames; ++i) {
        Stereo in{std::isfinite(left[i]) ? left[i] : 0.f, std::isfinite(right[i]) ? right[i] : 0.f};
        auto out = state_->tick(in, p, length, target);
        left[i] = out.l;
        right[i] = out.r;
    }
}

} // namespace strata
