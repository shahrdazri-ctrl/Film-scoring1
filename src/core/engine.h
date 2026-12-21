#pragma once

#include "core/fdn16.h"
#include "core/felt_piano.h"
#include "core/percussion.h"
#include "core/plucked_string.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace proto {

enum Lane : int {
    kLanePiano = 0,
    kLaneMallet = 1,
    kLaneMembrane = 2,
    kLanePluck = 3,
    kLaneCount = 4,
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
};

// Offline / standalone prototype engine. Events are scheduled in absolute
// frames before rendering. Rendering is split only at event boundaries and
// fixed 256-frame chunks, and every DSP module is sample-by-sample, so output
// does not depend on the caller's buffer size.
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
    void setReverb(const ReverbConfig& reverb, bool enabled, float wet);
    void setReverbWet(float wet, bool enabled = true);

    void clearEvents();

    // Scheduling. Frames are absolute from the start of the render.
    void scheduleNoteOn(uint64_t frame, int lane, int midi, float velocity);
    void scheduleNoteOff(uint64_t frame, int lane, int midi);
    // Schedules note-on at startFrame and note-off at startFrame + durationFrames.
    void scheduleNote(uint64_t startFrame, int lane, int midi, float velocity, uint64_t durationFrames);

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
        uint8_t type = 0; // 0 = note-on, 1 = note-off
        uint8_t lane = 0;
        uint8_t midi = 0;
        float velocity = 0.0f;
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

    void ensureEventsSorted();
    void applyEvent(const Event& event);
    void renderChunk(int frames, float* outL, float* outR);

    EngineConfig config_{};
    std::unique_ptr<FeltPianoInstrument> piano_{};
    std::unique_ptr<MalletInstrument> mallet_{};
    std::unique_ptr<MembraneInstrument> membrane_{};
    std::unique_ptr<PluckedStringInstrument> pluck_{};
    FdnReverb16 reverb_{};

    std::vector<Event> events_{};
    bool eventsSorted_ = true;
    uint64_t nextOrder_ = 0;
    uint64_t eventIndex_ = 0;
    uint64_t frame_ = 0;
    uint64_t nextNoteId_ = 0;

    std::array<std::array<NoteStack, 128>, kLaneCount> noteStacks_{};

    std::array<float, 256> dryL_{};
    std::array<float, 256> dryR_{};
    std::array<float, 256> wetL_{};
    std::array<float, 256> wetR_{};
};

} // namespace proto
