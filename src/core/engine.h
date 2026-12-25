#pragma once

#include "core/fdn16.h"
#include "core/felt_piano.h"
#include "core/cinematic.h"
#include "core/lane.h"
#include "core/master_chain.h"
#include "core/percussion.h"
#include "core/plucked_string.h"
#include "core/preset.h"
#include "core/test_tone_voice.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace proto {

// Optional diagnostic tone lane for harness probes. Disabled by default so
// normal engine renders, hashes and footprints are unaffected. When enabled the
// engine renders the tone into its dry bus, so it passes through the same
// preset gain/width/wet ramps and reverb config swaps as instrument audio.
struct DiagnosticToneConfig {
    bool enabled = false;
    float frequencyHz = 1000.0f;
    float amplitude = 0.25f;
    float attackSeconds = 0.005f;
    float releaseSeconds = 0.035f;
    float rightGain = 1.0f; // 1 = centred mono; 0 = hard left
    int voices = 1;
};

struct EngineConfig {
    double sampleRate = 48000.0;
    int pianoVoices = 128;
    int malletVoices = 48;
    int membraneVoices = 48;
    int pluckVoices = 48;
    bool reverbEnabled = true;
    float reverbWet = 0.26f;
    ReverbConfig reverb = makeHallConfig();
    FeltPianoParams piano{};
    MalletParams mallet{};
    MembraneParams membrane{};
    PluckedStringParams pluck{};
    TuningTable tuning = TuningTable::TwelveTet;
    float outputGain = 1.0f;
    float width = 1.0f;
    VelocityCurve velocityCurve{};
    float motionDepth = 0.0f;
    float noteVariation = 0.0f;
    std::array<LaneOptions, kLaneCount> lanes{};
    // Initial cinematic voice and master chain state. Both are disabled by
    // default so the legacy engine path is unchanged.
    CinematicParams cinematic{};
    MasterChainConfig master{};
    int cinematicVoices = 16;
    DiagnosticToneConfig diagnosticTone{};
};

// Offline / standalone prototype engine. Events are scheduled in absolute
// frames before rendering. Rendering is split at event boundaries, fixed
// 256-frame chunks and internal ramp/reverb-swap boundaries, and every DSP
// module is sample-by-sample, so output does not depend on the caller's buffer size.
class PrototypeEngine {
public:
    explicit PrototypeEngine(const EngineConfig& config = EngineConfig{});

    // Rebuilds instruments and clears all audio and scheduled state.
    void prepare(const EngineConfig& config);

    // Resets instruments, note stacks and playback cursor. Scheduled events stay
    // in place, so the same score can be rendered again bit-identically.
    void reset();

    // Control-thread parameter update for timbre / reverb without rebuilding.
    void setTimbres(const FeltPianoParams& piano, const MalletParams& mallet,
                    const MembraneParams& membrane, const PluckedStringParams& pluck);
    // Control-thread lane trim/send/enable update. With fadeSeconds > 0 (default
    // 10 ms) the lane trim and send targets move with raised-cosine ramps;
    // fadeSeconds = 0 snaps them.
    void setLaneOptions(const std::array<LaneOptions, kLaneCount>& lanes, double fadeSeconds = 0.010);
    void setReverb(const ReverbConfig& reverb, bool enabled, float wet);
    void setReverbWet(float wet, bool enabled = true);

    // Minimal preset and macro control (control thread). A preset load updates
    // tuning (retuning active voices), timbres (future notes), reverb/mix
    // targets and master controls; with fadeSeconds > 0, gain, wet, width and
    // motion move with per-sample raised-cosine ramps, and a reverb config
    // change fades wet to zero before swapping config and fades back in.
    void applyPreset(const EnginePreset& preset, double fadeSeconds = 0.010);
    void setMacro(MacroId id, float value);
    const EnginePreset& currentPreset() const { return activePreset_; }
    // Normalized preset before macro expansion. Edit and reapply this state
    // when callers must not turn derived macro values into a new base preset.
    const EnginePreset& basePreset() const { return basePreset_; }

    // Live microtuning table selection; active voices in every lane are retuned
    // in place (polyphonic retuning).
    void setTuningTable(TuningTable table);
    TuningTable tuningTable() const { return config_.tuning; }

    // Diagnostic tone lane control (active only when EngineConfig::diagnosticTone.enabled).
    // Note-on starts a new tone (stealing per the PolyInstrument allocator); the
    // articulation level crossfades all active tone voices and ghosts.
    bool diagnosticToneEnabled() const { return tone_ != nullptr; }
    void diagnosticToneNoteOn(double startPhaseRadians, float articulationLevel = 1.0f);
    void diagnosticToneSetArticulation(float level, int fadeSamples);
    uint64_t diagnosticToneStealCount() const;
    uint64_t diagnosticToneGhostOverwriteCount() const;
    // Number of audible reverb config swaps applied by preset loads (fade-wet-
    // to-zero swaps, immediate swaps and superseded pending swaps).
    uint64_t reverbConfigSwaps() const { return reverbConfigSwaps_; }

    // True when the active preset routes the primary lane to the cinematic
    // voice instead of the felt piano.
    bool cinematicActive() const { return cinematicActive_; }
    // Output latency in samples introduced by the master limiter (0 when the
    // master chain is bypassed). Mastered renders are delayed by this amount.
    int outputLatencySamples() const { return master_.latencySamples(); }
    const MasterChain& masterChain() const { return master_; }
    const CinematicInstrument* cinematicInstrument() const { return cinematic_.get(); }

    void clearEvents();

    // Scheduling. Frames are absolute from the start of the render.
    void scheduleNoteOn(uint64_t frame, int lane, int midi, float velocity);
    void scheduleNoteOff(uint64_t frame, int lane, int midi);
    // Schedules note-on at startFrame and note-off at startFrame + durationFrames.
    void scheduleNote(uint64_t startFrame, int lane, int midi, float velocity, uint64_t durationFrames);
    // Per-note pitch bend in semitones ("MPE-style" per-note bend event),
    // clamped to [-48, 48]. Applies to active voices of that lane+midi and to
    // new notes on that lane+midi until the note is released.
    void schedulePitchBend(uint64_t frame, int lane, int midi, float semitones);
    // Piano-only CC64-style sustain pedal event (type 3). While down, piano
    // note-offs hold the matching voices and the shared sympathetic bus stays
    // undamped; pedal-up releases all sustained voices and re-engages the bus
    // damper. Events at the same frame apply in scheduling order.
    void scheduleSustainPedal(uint64_t frame, bool down);
    bool sustainPedalDown() const;
    // Tuning table currently held by the piano instrument's shared bus.
    TuningTable pianoTuningTable() const;

    // Adds rendered stereo audio into outL/outR (which must be zeroed by the
    // caller or hold audio to sum into). Allocates nothing.
    void renderAdd(float* outL, float* outR, int frames);

    uint64_t currentFrame() const { return frame_; }
    size_t eventCount() const { return events_.size(); }
    size_t pendingEventCount() const { return events_.size() - eventIndex_; }
    int activeVoiceCount(int lane) const;
    int activeGhostCount(int lane) const;
    uint64_t stealCount(int lane) const;
    const FdnReverb16& reverb() const { return reverb_; }
    FdnReverb16& reverb() { return reverb_; }
    const EngineConfig& config() const { return config_; }

    // Committed storage of this engine, its instruments, reverb and events.
    // Used by the profile command to report per-instance footprint.
    std::size_t memoryBytes() const;
    std::size_t laneMemoryBytes(int lane) const;

private:
    struct Event {
        uint64_t frame = 0;
        uint64_t order = 0;
        uint8_t type = 0; // 0 = note-on, 1 = note-off, 2 = pitch bend, 3 = sustain pedal
        uint8_t lane = 0;
        uint8_t midi = 0;
        float velocity = 0.0f; // note velocity; pitch-bend semitones when type == 2
    };

    struct NoteStack {
        static constexpr int kCapacity = 64;
        std::array<uint64_t, kCapacity> ids{};
        int head = 0;
        int count = 0;

        void clear() {
            ids.fill(0);
            head = 0;
            count = 0;
        }
        void push(uint64_t id) {
            if (count < kCapacity) {
                ids[static_cast<size_t>((head + count) % kCapacity)] = id;
                ++count;
            } else {
                ids[static_cast<size_t>(head)] = id;
                head = (head + 1) % kCapacity;
            }
        }
        uint64_t pop() {
            if (count == 0) {
                return 0;
            }
            const uint64_t id = ids[static_cast<size_t>(head)];
            head = (head + 1) % kCapacity;
            --count;
            return id;
        }
    };

    // Per-sample raised-cosine parameter ramp. When inactive, value == target.
    struct Ramp {
        float value = 0.0f;
        float start = 0.0f;
        float target = 0.0f;
        int remaining = 0;
        int total = 1;

        void snap(float v) {
            value = v;
            start = v;
            target = v;
            remaining = 0;
            total = 1;
        }
        bool active() const { return remaining > 0; }
        void begin(float newTarget, int samples) {
            if (samples <= 1) {
                snap(newTarget);
                return;
            }
            start = value;
            target = newTarget;
            total = samples;
            remaining = samples;
        }
        float next() {
            if (remaining <= 0) {
                value = target;
                return target;
            }
            const float w = ghostFadeGain(remaining, total);
            value = target + (start - target) * w;
            --remaining;
            if (remaining == 0) {
                value = target;
            }
            return value;
        }
    };

    void ensureEventsSorted();
    void applyEvent(const Event& event);
    // Renders dry + wet + width/gain/motion into outL/outR (summing into any
    // existing content). The master chain is applied by renderChunk.
    void renderDryWetChunk(int frames, float* outL, float* outR);
    void renderChunk(int frames, float* outL, float* outR);
    EnginePreset normalizeEnginePreset(const EnginePreset& preset) const;
    void applyBasePreset(double fadeSeconds);
    void applyResolvedPreset(const EnginePreset& preset, double fadeSeconds);
    void retuneActiveVoices();
    bool laneRampsActive() const;

    EngineConfig config_{};
    EnginePreset basePreset_{};
    EnginePreset activePreset_{};
    std::array<std::array<float, 128>, kLaneCount> bendSemitones_{};
    std::unique_ptr<FeltPianoInstrument> piano_{};
    std::unique_ptr<MalletInstrument> mallet_{};
    std::unique_ptr<MembraneInstrument> membrane_{};
    std::unique_ptr<PluckedStringInstrument> pluck_{};
    std::unique_ptr<CinematicInstrument> cinematic_{};
    std::unique_ptr<TestToneInstrument> tone_{};
    FdnReverb16 reverb_{};
    MasterChain master_{};
    bool cinematicActive_ = false;
    uint64_t toneNoteId_ = 0;
    uint64_t reverbConfigSwaps_ = 0;

    std::vector<Event> events_{};
    bool eventsSorted_ = true;
    uint64_t nextOrder_ = 0;
    uint64_t eventIndex_ = 0;
    uint64_t frame_ = 0;
    uint64_t nextNoteId_ = 0;

    std::array<std::array<NoteStack, 128>, kLaneCount> noteStacks_{};

    Ramp gainRamp_{};
    Ramp wetRamp_{};
    Ramp widthRamp_{};
    Ramp motionRamp_{};
    std::array<Ramp, kLaneCount> laneTrimRamps_{};
    std::array<Ramp, kLaneCount> laneSendRamps_{};
    bool lanesNeutral_ = true;
    bool swapPending_ = false;
    ReverbConfig swapConfig_{};
    float postSwapWetTarget_ = 0.0f;
    int swapInSamples_ = 1;
    double motionPhase_ = 0.0;

    std::array<float, 256> dryL_{};
    std::array<float, 256> dryR_{};
    std::array<float, 256> wetL_{};
    std::array<float, 256> wetR_{};
    std::array<float, 256> laneL_{};
    std::array<float, 256> laneR_{};
    std::array<float, 256> sendL_{};
    std::array<float, 256> sendR_{};
    std::array<float, 256> mixL_{};
    std::array<float, 256> mixR_{};
};

} // namespace proto
