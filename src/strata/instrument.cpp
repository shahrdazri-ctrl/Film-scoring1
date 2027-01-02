#include "strata/instrument.h"
#include "strata/cabinet.h"
#include "strata/ensemble.h"
#include "strata/friction.h"
#include "strata/kinetic.h"
#include "strata/pedal_strings.h"
#include "strata/grains.h"
#include "strata/space.h"

#include "core/voicing_variation.h"
#include "core/tuning.h"

namespace strata {
namespace {
using P = Param;
constexpr int quantum = 32;
constexpr std::array<P, 6> lanes{P::Piano, P::Mallet, P::Drum, P::Pluck, P::Section, P::Synth};
constexpr std::array<P, 21> destinations{
    P::Cutoff, P::Dynamics, P::Timbre,     P::Air,  P::Motion,   P::Space,   P::Width,
    P::Weight, P::Vowel,    P::Vibrato,    P::Edge, P::Unison,   P::Pulse,   P::Drive,
    P::Echo,   P::Reverb,   P::Expression, P::Pan,  P::GrainMix, P::Scatter, P::Lookback};
constexpr double periods[] = {16, 8, 4, 2, 1, .5, 1.0 / 3, .25, .125};
constexpr int ranges[] = {2, 7, 12, 24, 48};

float unit(float value) {
    return std::clamp(value, 0.f, 1.f);
}

// MIDI 1.0 non-registered parameter page 83. Explicit selection and a
// per-channel data latch prevent RPN or interleaved channel traffic from
// altering the patch. Both coarse-only devices and 14-bit takes are valid.
struct ParameterEntry {
    int page = -1, key = -1, coarse = -1;
    int receive(int number, int value) {
        switch (number) {
        case 99:
            page = value;
            key = coarse = -1;
            break;
        case 98:
            key = value;
            coarse = -1;
            break;
        case 100:
        case 101:
        case 121:
            *this = {};
            break;
        case 6:
            if (page == 83 && key >= 0 && key < parameterCount) {
                coarse = value;
                return value * 129;
            }
            break;
        case 38:
            if (page == 83 && coarse >= 0)
                return (coarse << 7) | value;
            break;
        }
        return -1;
    }
};

struct Note {
    uint32_t id = 0;
    int channel = 0, key = 0;
    int body = 0, section = 0, synth = 0;
    bool down = false;
    int external = -1;
    int linked = 0;
    float velocity = 0, lift = .5f;
    uint64_t take = 0, desks = 0;
    uint64_t seating() const { return proto::mixSeed(1, 128 * channel + 60); }
};

// An overlapping line keeps the oscillator and envelope of its first note.
// The current target can change without transferring ownership of that voice
// to another key. Each MIDI channel has independent pitch and finger order.
struct Line {
    uint32_t voice = 0, target = 0;
    double from = 0, to = 0;
    uint64_t start = 0;
    int duration = 0;

    double position(uint64_t frame) const {
        if (frame - start >= static_cast<uint64_t>(duration))
            return to;
        const double u = static_cast<double>(frame - start) / duration;
        const double eased = u * u * (3. - 2. * u);
        return from + (to - from) * eased;
    }
};

int transposed(int key, const Patch& p, Param octave) {
    return std::clamp(key + (p.index(octave) - 2) * 12, 0, 127);
}

// Each slew has the same time constant at every host buffer size.
struct Slew {
    float value = 0;
    float tick(float target, float coefficient) {
        value += (target - value) * coefficient;
        if (std::abs(target - value) < 1e-6f)
            value = target;
        return value;
    }
};

} // namespace

struct Instrument::State {
    explicit State(double sr)
        : rate(sr), smooth(1.0 - std::exp(-1.0 / (.004 * rate))), piano(rate, 48), mallet(rate, 24),
          drum(rate, 20), pluck(rate, 24) {
        cabinet.prepare(sr);
        pedalStrings.prepare(sr);
        ensemble.prepare(sr);
        kinetic.prepare(sr);
        grains.prepare(sr);
        rack.prepare(sr);
    }

    double rate;
    float smooth;
    proto::FeltPianoInstrument piano;
    proto::MalletInstrument mallet;
    proto::MembraneInstrument drum;
    proto::PluckedStringInstrument pluck;
    Ensemble ensemble;
    Kinetic kinetic;
    Grains grains;
    Space rack;
    Friction friction;
    Cabinet cabinet;
    PedalStrings pedalStrings;
    std::array<std::array<uint64_t, 128>, 16> strikes{};
    float pedalDepth = 0;
    Patch base, mod;
    Performance performance;
    EnsembleParams section;
    KineticParams synth;
    GrainParams grain;
    SpaceParams fx;
    std::array<Note, 128> notes{};
    std::array<Line, 32> lines{};
    uint64_t frame = 0;
    uint32_t serial = 0;
    std::array<float, 16> bends{};
    std::array<ParameterEntry, 16> entries{};
    float aftertouch = 0, velocity = 0, wheel = 0;
    // Keep channel volume independent of patch edits, program recall and
    // CC11 expression. The output control has a quadratic taper.
    float volumeTrim = 1.f;
    bool pedal = false;
    double anchor = 0, bpm = 100;
    uint64_t elapsed = 0;
    double position() const { return anchor + elapsed * bpm / (60. * rate); }
    int remaining = 0;
    bool first = true, idle = true;
    std::array<Slew, 6> gain{};
    Slew expression, balance;
    proto::TuningTable tuning = proto::TuningTable::TwelveTet;

    double pitch(int channel) const { return std::exp2(bends[channel] * ranges[base.index(P::Bend)] / 12.0); }

    void linePitch(int index) {
        const auto& line = lines[index];
        const float hz = std::exp2(line.position(frame)) * pitch(index / 2);
        if (index % 2)
            kinetic.retune(line.voice, hz);
        else
            ensemble.retune(line.voice, hz);
    }

    void selectLine(int index) {
        const int bit = 1 << (index % 2);
        auto& line = lines[index];
        const Note* next = nullptr;
        const int priority = base.index(P::Priority);
        for (const Note& n : notes) {
            if (n.channel != index / 2 || !(n.linked & bit))
                continue;
            // Physically held keys have priority over keys on the pedal.
            if (next && n.down != next->down) {
                if (n.down)
                    next = &n;
            } else if (!next || (priority == 1   ? n.key > next->key
                                 : priority == 2 ? n.key < next->key
                                                 : serial - n.id < serial - next->id)) {
                next = &n;
            }
        }
        if (!next) {
            if (line.voice) {
                if (index % 2)
                    kinetic.noteOff(line.voice);
                else
                    ensemble.noteOff(line.voice);
            }
            line = {};
            return;
        }
        const auto hz = proto::tuningFrequencyHz(tuning, index % 2 ? next->synth : next->section);
        const double logHz = std::log2(hz);
        if (!line.voice) {
            line.voice = line.target = next->id;
            line.from = line.to = logHz;
            const auto f = hz * pitch(next->channel);
            if (index % 2)
                kinetic.noteOn(line.voice, f, next->velocity, next->take);
            else
                ensemble.noteOn(line.voice, f, next->velocity, next->desks, next->seating());
        } else if (line.target != next->id || line.to != logHz) {
            // Finger changes reconnect pressure. Tuning edits, wheels and
            // the intermediate points of a glide must not rearticulate.
            if (line.target != next->id) {
                if (index % 2)
                    kinetic.connect(line.voice, next->velocity);
                else
                    ensemble.connect(line.voice, next->velocity, 12. * (logHz - line.to));
            }
            line.from = line.position(frame);
            line.to = logHz;
            line.target = next->id;
            line.start = frame;
            line.duration = static_cast<int>(rate * .9 * base[P::Glide] * base[P::Glide]);
            linePitch(index);
            remaining = 0;
        }
    }

    void retune(int channel = -1) {
        for (const Note& n : notes) {
            if (!n.id || (channel >= 0 && n.channel != channel))
                continue;
            const auto bend = pitch(n.channel);
            const auto ratio = bend * proto::tuningRatio(tuning, n.body);
            friction.retune(n.id, bend * proto::tuningFrequencyHz(tuning, n.body), rate);
            piano.setPitchRatioForNote(n.id, ratio);
            mallet.setPitchRatioForNote(n.id, ratio);
            drum.setPitchRatioForNote(n.id, ratio);
            pluck.setPitchRatioForNote(n.id, ratio);
            if (!(n.linked & 1))
                ensemble.retune(n.id, bend * proto::tuningFrequencyHz(tuning, n.section));
            if (!(n.linked & 2))
                kinetic.retune(n.id, bend * proto::tuningFrequencyHz(tuning, n.synth));
        }
        for (int i = 0; i < 32; ++i) {
            if (lines[i].voice && (channel < 0 || channel == i / 2)) {
                selectLine(i);
                linePitch(i);
            }
        }
    }

    void changed() {
        tuning = static_cast<proto::TuningTable>(base.index(P::Tuning));
        piano.setBusTuningTable(tuning);
        pedalStrings.tune(tuning);
        retune();
    }

    void modulate(P source, P target, P depth, P speed) {
        const float amount = 2.f * base[depth] - 1.f;
        if (amount == 0)
            return;
        const double pos = position() / periods[base.index(speed)];
        const auto step = static_cast<int64_t>(std::floor(pos));
        const float phase = static_cast<float>(pos - std::floor(pos));
        float v = 0;
        switch (base.index(source)) {
        case 0:
            v = std::sin(proto::kTwoPi * phase);
            break;
        case 1:
            v = 1.f - 4.f * std::abs(phase - .5f);
            break;
        case 2:
            v = 2.f * phase - 1.f;
            break;
        case 3:
            v = proto::SplitMix64(static_cast<uint64_t>(step)).bipolar();
            break;
        case 4:
            v = 2.f * base.values[static_cast<int>(P::Step1) + (step & 15)] - 1.f;
            break;
        case 5:
            v = aftertouch;
            break;
        case 6:
            v = velocity;
            break;
        case 7:
            v = wheel;
            break;
        }
        mod[destinations[base.index(target)]] += v * amount;
    }

    void update() {
        for (int i = 0; i < 32; ++i) {
            auto& line = lines[i];
            if (line.duration > 0) {
                linePitch(i);
                if (frame - line.start >= static_cast<uint64_t>(line.duration))
                    line.duration = 0;
            }
        }
        mod = base;
        modulate(P::SourceA, P::TargetA, P::DepthA, P::SpeedA);
        modulate(P::SourceB, P::TargetB, P::DepthB, P::SpeedB);
        for (P id : destinations)
            mod[id] = unit(mod[id]);
        performance = {mod[P::Dynamics], mod[P::Timbre], mod[P::Air],    mod[P::Motion],
                       mod[P::Space],    mod[P::Width],  mod[P::Weight], static_cast<float>(bpm)};
        section = {mod[P::Strings], mod[P::Brass],   mod[P::Choir],  mod[P::Bow],
                   mod[P::Tail],    mod[P::Vibrato], mod[P::Spread], mod[P::Vowel]};
        synth = {mod[P::Edge],  mod[P::Unison], mod[P::Sub],   mod[P::Pulse], mod[P::Rate],
                 mod[P::Sweep], mod[P::Length], mod[P::Focus], mod[P::Rise],  mod[P::Fall]};
        grain = {mod[P::GrainMix],       mod[P::GrainLength], mod[P::Lookback], mod[P::Scatter],
                 mod.index(P::Interval), mod[P::Reverse],     mod[P::Drift],    mod.index(P::Freeze) == 1};
        fx = {mod[P::Drive],    mod[P::Cutoff],   mod[P::Resonance], mod[P::Echo],
              mod[P::Division], mod[P::Feedback], mod[P::Reverb],    mod[P::Size],
              mod[P::Decay],    mod[P::Absorb],   mod[P::Predelay],
              mod[P::Direct],   mod[P::Early],      mod[P::Late]};
    }

    void release(Note& n) {
        // Pedal lifetime is managed here. Bypass the piano wrapper's sustain
        // logic for steals and panic so the registry cannot lose a held note.
        piano.releaseKey(n.id, pedalDepth, n.lift);
        friction.release(n.id, n.lift);
        mallet.noteOff(n.id);
        drum.noteOff(n.id);
        pluck.noteOff(n.id);
        const int linked = n.linked;
        const int firstLine = n.channel * 2;
        if (!(linked & 1))
            ensemble.noteOff(n.id);
        if (!(linked & 2))
            kinetic.noteOff(n.id);
        n = {};
        if (linked & 1)
            selectLine(firstLine);
        if (linked & 2)
            selectLine(firstLine + 1);
    }

    void sustain(float depth) {
        pedalDepth = depth;
        piano.setPedalDepth(depth);
        ensemble.setDamperLoad(base[P::Piano] > 0.f ? static_cast<float>(proto::pianoDamperLoad(depth)) : 1.f);
        pedal = depth >= .5f;
        if (!pedal)
            for (auto& n : notes)
                if (n.id && !n.down)
                    release(n);
    }

    void strike(Note& n, float vel) {
        const int key = n.body;
        const auto id = n.id;
        // Ownership is global, but take variation is local to this key.
        const auto count = ++strikes[n.channel][n.key];
        const uint64_t seed = count + (uint64_t(std::lround(mod[P::Sequence] * 65535)) << 32);
        n.take = proto::mixSeed(seed, 128 * n.channel + n.key);
        // Use the same seating plan as middle C across the keyboard.
        // A new take still advances independently on each key.
        n.desks = proto::mixSeed(seed, 128 * n.channel + 60);
        const int stroke = mod.index(P::Roll);
        const float hand = (stroke & 1) ? (count % 2 ? -1.f : 1.f) : 0.f;
        const float openness = stroke >= 2 ? .30f : 1.f;
        const int layout = mod.index(P::Layout);
        const bool bass = layout == 1 && n.key < 48;
        const float cross = unit((vel - .32f) / .46f);
        const float soft = layout == 2 ? vel * std::sqrt(1.f - cross) : vel;
        const float hard = layout == 2 ? vel * std::sqrt(cross) : vel;
        const float color = mod[P::Timbre] - .5f;
        const float air = mod[P::Air];
        const float ring = std::exp2(3.f * (mod[P::Ring] - .5f));
        const float var = mod[P::Variation];
        const double ratio = proto::tuningRatio(tuning, key) * pitch(n.channel);
        if (mod[P::Piano] > 0 && !bass && soft > 0) {
            proto::FeltPianoParams p;
            p.strikeSeed = seed;
            p.felt = unit(mod[P::Felt] - .52f * color);
            p.felt += .68f * mod[P::Soft] * (1.f - p.felt);
            p.coupledHammer = true;
            p.hammerNoiseLevel = (.22f + .64f * air) * (1.f - .57f * mod[P::Soft]);
            p.outputLevel = .37f * (1.f - .19f * mod[P::Soft]);
            p.bodyMix = .32f;
            p.decayScale = 1.19f * ring;
            p.sympatheticLevel = 2.f * mod[P::Sympathy];
            p.twinPhaseRandom = .06f;
            p.unisonDetuneScale = .85f;
            p.unisonLevelScale = .9f - .36f * mod[P::Soft];
            p.stereoSpread = 1.08f;
            p.attackScale = 1.095f;
            p.releaseSeconds = .063 * ring * std::exp2((57 - key) / 84.);
            p.damperNoiseScale = unit((92 - key) / 14.f);
            piano.setParams(p);
            piano.noteOnWithParams(id, key, soft, ratio, proto::varyFeltPianoParams(p, var, seed, key));
            if (mod[P::Friction] > 0)
                friction.start(id, seed, key, ratio * proto::midiToHz(key), rate, soft);
        }
        if (mod[P::Mallet] > 0 && !bass && hard > 0) {
            proto::MalletParams m;
            m.strikeSeed = seed;
            m.material = static_cast<proto::BarMaterial>(mod.index(P::Material));
            m.hardness = unit(mod[P::Hardness] + .55f * color + hand * .03f);
            m.strikePosition = .02 + .48 * unit(mod[P::Strike] + hand * .028f);
            m.clickLevelScale = .2f + .86f * air;
            m.stereoSpread = .38f;
            m.bodyMix = m.material == proto::BarMaterial::Wood ? .37f : .22f;
            m.decaySeconds = openness * ring * (m.material == proto::BarMaterial::Wood ? .95f :
                                     m.material == proto::BarMaterial::Glass ? 2.1f : 1.35f);
            m.releaseSeconds = .11 * ring;
            auto varied = proto::varyMalletParams(m, var, seed, key);
            // The player can change touch and strike point between hits,
            // but the resonating tube and frame stay on the instrument.
            varied.bodyMix = m.bodyMix;
            varied.bodyScale = m.bodyScale;
            varied.outputLevel *= proto::malletVariationLevelGain(m, varied, key, hard, rate);
            mallet.noteOnWithParams(id, key, hard, ratio, varied);
        }
        if (mod[P::Drum] > 0 && (layout != 1 || bass) && hard > 0) {
            proto::MembraneParams d;
            d.pitchDrop = .16f * mod[P::Drop];
            d.damping = .58f - .56f * color;
            d.noiseLevel = .74f * air;
            d.contactSeconds = .0016 * (1.f - color);
            d.strikeSeed = seed;
            d.radialModes = true;
            d.azimuth = .57f + hand * .18f;
            d.strikePosition = .90f * unit(mod[P::DrumPoint] + hand * .036f);
            d.stereoSpread = .15f;
            d.thumpLevelScale = .25f + 1.65f * mod[P::Shell];
            d.cavityLevelScale = 2.f * mod[P::Shell];
            d.decaySeconds = 1.15f * ring * openness;
            d.releaseSeconds = .14 * ring;
            drum.noteOnWithParams(id, key, hard, ratio, proto::varyMembraneParams(d, var, seed, key));
        }
        if (mod[P::Pluck] > 0 && !bass && soft > 0) {
            proto::PluckedStringParams p;
            p.damping = unit(mod[P::Damping] - .45f * color);
            p.pluckPosition = .05f + .45f * mod[P::Pick];
            p.strikeSeed = seed;
            p.pickTransient = unit(2.f * mod[P::PickClick] * (.16f + .55f * air));
            p.displacement = true;
            p.touch = static_cast<proto::PluckTouch>(mod.index(P::Touch));
            p.bodyMix = .44f;
            p.pickNoiseMix = .045f + .065f * air;
            p.pickToneScale = 1.f + color;
            p.stereoSpread = .5f;
            p.decayScale = ring;
            p.releaseSeconds = .095 * ring;
            if (p.touch == proto::PluckTouch::Nail) {
                p.pickWidth = .009;
                p.pickToneScale *= 1.28f;
                p.damping *= .76f;
            } else if (p.touch == proto::PluckTouch::Muted) {
                p.damping = unit(p.damping + .34f);
                p.decayScale *= .21f;
                p.pickTransient *= .83f;
            }
            auto varied = proto::varyPluckedStringParams(p, var, seed, key);
            // Move the finger between repeats, never the body itself.
            proto::SplitMix64 point(proto::mixSeed(n.take, 0x4265));
            varied.pluckPosition = std::clamp(p.pluckPosition + .045f * var * point.bipolar(), .05f, .5f);
            varied.bodyMix = p.bodyMix;
            pluck.noteOnWithParams(id, key, soft, ratio, varied);
        }
    }

    void start(int channel, int key, float v, int noteId) {
        idle = false;
        velocity = v;
        update();
        Note* slot = &notes.front();
        for (Note& n : notes) {
            if (!n.id) {
                slot = &n;
                break;
            }
            if (serial - n.id > serial - slot->id)
                slot = &n;
        }
        if (slot->id)
            release(*slot);
        if (++serial == 0)
            ++serial;
        *slot = {serial,
                 channel,
                 key,
                 transposed(key, base, P::BodyOctave),
                 transposed(key, base, P::SectionOctave),
                 transposed(key, base, P::SynthOctave),
                 true,
                 noteId};
        const float vel = std::pow(v, std::exp2(2.f * base[P::Curve] - 1.f));
        strike(*slot, vel);
        slot->velocity = vel;
        const auto bend = pitch(channel);
        const auto legato = base.index(P::Legato);
        if (base[P::Section] > 0) {
            slot->linked |= legato & 1;
            if (legato & 1)
                selectLine(2 * channel);
            else
                ensemble.noteOn(serial, bend * proto::tuningFrequencyHz(tuning, slot->section),
                                vel, slot->desks, slot->seating());
        }
        if (base[P::Synth] > 0) {
            slot->linked |= legato & 2;
            if (legato & 2)
                selectLine(2 * channel + 1);
            else
                kinetic.noteOn(serial, bend * proto::tuningFrequencyHz(tuning, slot->synth), vel, slot->take);
        }
        remaining = 0;
    }

    void checkIdle() {
        if (!rack.quiet() || friction.playing() || pedal || grain.freeze || ensemble.playing() || kinetic.playing())
            return;
        for (const Note& n : notes)
            if (n.id)
                return;
        const auto busy = [](const auto& layer) {
            return layer.activeVoiceCount() || layer.activeGhostCount();
        };
        if (busy(piano) || cabinet.playing() || pedalStrings.playing() || piano.sympatheticBusActive() ||
            busy(mallet) || busy(drum) || busy(pluck))
            return;
        // No key, grain, pedal or effect can produce another audible sample.
        // Retain the musical clock, controllers and per-strike variation seed.
        kinetic.reset();
        grains.reset();
        rack.reset();
        first = idle = true;
    }

    void mix(float* l, float* r, int frames) {
        std::fill_n(l, frames, 0.f);
        std::fill_n(r, frames, 0.f);
        float left[quantum], right[quantum];
        for (int j = 0; j < 6; ++j) {
            std::fill_n(left, frames, 0.f);
            std::fill_n(right, frames, 0.f);
            switch (j) {
            case 0:
                piano.addSamples(left, right, frames);
                friction.add(left, right, frames, mod[P::Friction],
                             unit(performance.dynamics + .4f * aftertouch), smooth * .035f,
                             static_cast<float>(proto::pianoDamperLoad(pedalDepth)));
                pedalStrings.add(left, right, frames, pedalDepth, mod[P::Sympathy]);
                cabinet.add(left, right, frames);
                break;
            case 1:
                mallet.addSamples(left, right, frames);
                break;
            case 2:
                drum.addSamples(left, right, frames);
                break;
            case 3:
                pluck.addSamples(left, right, frames);
                break;
            case 4:
                ensemble.renderAdd(left, right, frames, performance, section);
                break;
            case 5:
                kinetic.sync(position());
                kinetic.renderAdd(left, right, frames, performance, synth);
                break;
            }
            float target = mod[lanes[j]];
            if (j < 4)
                target *= .22f + 1.56f * performance.dynamics;
            if (first)
                gain[j].value = target;
            for (int i = 0; i < frames; ++i) {
                const float volume = gain[j].tick(target, smooth);
                l[i] += volume * left[i];
                r[i] += volume * right[i];
            }
        }
        grains.process(l, r, frames, grain);
        if (first) {
            expression.value = mod[P::Expression];
            balance.value = mod[P::Pan];
            first = false;
        }
        for (int i = 0; i < frames; ++i) {
            const float level = expression.tick(mod[P::Expression], smooth);
            const float pan = balance.tick(mod[P::Pan], smooth) * 2.f - 1.f;
            l[i] *= level * (1.f - std::max(0.f, pan));
            r[i] *= level * (1.f + std::min(0.f, pan));
        }
        const float master = mod[P::Master] * volumeTrim;
        rack.process(l, r, frames, performance, fx, 2.f * master * master);
    }
};

Instrument::Instrument() = default;
Instrument::~Instrument() = default;
void Instrument::prepare(double rate) {
    s_ = std::make_unique<State>(std::isfinite(rate) ? std::clamp(rate, 32000., 192000.) : 48000.);
}

void Instrument::reset() {
    auto& s = *s_;
    s.piano.reset();
    s.cabinet.reset();
    s.pedalStrings.reset();
    s.mallet.reset();
    s.drum.reset();
    s.pluck.reset();
    s.ensemble.reset();
    s.kinetic.reset();
    s.grains.reset();
    s.rack.reset();
    s.notes.fill({});
    s.strikes = {};
    s.friction = Friction();
    s.pedalDepth = 0;
    s.lines.fill({});
    s.frame = 0;
    s.serial = 0;
    s.bends.fill(0);
    s.entries.fill({});
    s.aftertouch = s.velocity = s.wheel = 0;
    s.pedal = false;
    s.anchor = 0;
    s.elapsed = 0;
    s.remaining = 0;
    s.first = s.idle = true;
}

void Instrument::setPatch(const Patch& patch) {
    const Patch previous = s_->base;
    s_->base = patch;
    s_->base.normalize();
    if (previous[P::Tuning] != s_->base[P::Tuning] || previous[P::Bend] != s_->base[P::Bend] ||
        previous[P::Priority] != s_->base[P::Priority])
        s_->changed();
    s_->remaining = 0;
}

const Patch& Instrument::patch() const {
    return s_->base;
}

void Instrument::set(Param id, float value) {
    if (id < P::Dynamics || id >= P::Count)
        return;
    s_->base.set(id, value);
    if (id == P::Tuning || id == P::Bend)
        s_->changed();
    if (id == P::Priority)
        for (int i = 0; i < 32; ++i)
            if (s_->lines[i].voice)
                s_->selectLine(i);
    s_->remaining = 0;
}

void Instrument::setTempo(double bpm) {
    if (!std::isfinite(bpm) || bpm == s_->bpm)
        return;
    s_->anchor = s_->position();
    s_->elapsed = 0;
    s_->bpm = std::clamp(bpm, 30., 300.);
    s_->remaining = 0;
}

void Instrument::sync(double beats) {
    if (!std::isfinite(beats) || std::abs(beats) > 1.e12)
        return;
    if (std::abs(beats - s_->position()) > 1.e-7) {
        s_->anchor = beats;
        s_->elapsed = 0;
        s_->kinetic.sync(beats);
        s_->remaining = 0;
    }
}

void Instrument::noteOn(int channel, int key, float velocity, int noteId) {
    if (channel < 0 || channel > 15 || key < 0 || key > 127 || !std::isfinite(velocity))
        return;
    if (velocity <= 0)
        noteOff(channel, key, noteId);
    else
        s_->start(channel, key, unit(velocity), noteId);
}

void Instrument::noteOff(int channel, int key, int noteId, float lift) {
    Note* oldest = nullptr;
    for (auto& n : s_->notes) {
        if (n.down && n.channel == channel && n.key == key && (noteId < 0 || n.external == noteId) &&
            (!oldest || s_->serial - n.id > s_->serial - oldest->id))
            oldest = &n;
    }
    if (oldest) {
        oldest->down = false;
        oldest->lift = std::isfinite(lift) ? unit(lift) : .5f;
        if (!s_->pedal)
            s_->release(*oldest);
        else {
            // The pedal lifts dampers, but a released key still lifts the bow.
            s_->friction.release(oldest->id, oldest->lift);
            if (oldest->linked & 1)
                s_->selectLine(channel * 2);
            if (oldest->linked & 2)
                s_->selectLine(channel * 2 + 1);
        }
    }
}

void Instrument::bend(int channel, float bipolar) {
    if (channel < 0 || channel > 15 || !std::isfinite(bipolar))
        return;
    s_->bends[channel] = std::clamp(bipolar, -1.f, 1.f);
    s_->retune(channel);
}

void Instrument::setWheel(float normalized) {
    s_->wheel = std::isfinite(normalized) ? unit(normalized) : 0;
    s_->remaining = 0;
}

void Instrument::pressure(float amount) {
    s_->aftertouch = std::isfinite(amount) ? unit(amount) : 0;
    s_->remaining = 0;
}

void Instrument::cc(int channel, int number, int value) {
    if (channel < 0 || channel > 15)
        return;
    auto& entry = s_->entries[channel];
    int data = entry.receive(number, std::clamp(value, 0, 127));
    if (data >= 0) {
        set(static_cast<P>(entry.key), data / 16383.f);
        return;
    }
    value = std::clamp(value, 0, 127);
    const float v = value / 127.f;
    switch (number) {
    case 1:
        s_->wheel = v;
        set(P::Dynamics, v);
        break;
    case 7:
        s_->volumeTrim = std::sqrt(v);
        break;
    case 10:
        set(P::Pan, value < 64 ? value / 128.f : .5f + (value - 64) / 126.f);
        break;
    case 11:
        set(P::Expression, v);
        break;
    case 64:
        s_->sustain(v);
        break;
    case 69:
        set(P::Freeze, value >= 64 ? 1.f : 0.f);
        break;
    case 74:
        set(P::Timbre, v);
        break;
    case 91:
        set(P::Space, v);
        break;
    case 120:
        reset();
        break;
    case 121:
        bend(channel, 0);
        pressure(0);
        s_->wheel = 0;
        set(P::Expression, 1);
        s_->sustain(false);
        break;
    case 123:
        allNotesOff();
        break;
    }
}

void Instrument::allNotesOff() {
    s_->sustain(false);
    for (auto& n : s_->notes)
        if (n.id)
            s_->release(n);
}

void Instrument::render(float* left, float* right, int frames) {
    State& s = *s_;
    while (frames > 0) {
        if (s.idle) {
            std::fill_n(left, frames, 0.f);
            std::fill_n(right, frames, 0.f);
            s.elapsed += frames;
            s.frame += frames;
            return;
        }
        if (!s.remaining) {
            s.update();
            s.remaining = quantum;
        }
        int n = std::min(frames, s.remaining);
        s.mix(left, right, n);
        s.elapsed += n;
        s.frame += n;
        s.remaining -= n;
        if (!s.remaining)
            s.checkIdle();
        left += n;
        right += n;
        frames -= n;
    }
}

bool Instrument::idle() const {
    return s_->idle;
}

void Instrument::enableGuard(bool enabled) { s_->rack.enableGuard(enabled); }
float Instrument::guardReductionDb() const { return s_->rack.guardReductionDb(); }

int Instrument::latencySamples() const {
    return s_->rack.latencySamples();
}

} // namespace strata
