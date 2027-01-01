#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace proto {

// Fixed-capacity polyphonic instrument wrapper.
//
// Voices must provide:
//   prepare(double), start(noteId, midi, velocity, params, pitchRatio), release(),
//   setPitchRatio(double), beginFadeOut(int), isActive(), isReleasing(), noteId(),
//   midi(), ageSamples(), stealScore(), addSamples(float* left, float* right, int frames)
//
// Voice stealing is deterministic: released voices go first, then the quietest
// voice. A stolen voice is copied into a short ghost slot and faded over about
// 5 ms while the slot starts the new note, so a steal never creates a hard step.
template <typename Voice, typename Params, int GhostCount = 8>
class PolyInstrument {
public:
    explicit PolyInstrument(double sampleRate = 48000.0, int maxVoices = 128, Params params = Params{})
        : sampleRate_(sampleRate),
          maxVoices_(std::max(1, maxVoices)),
          params_(params),
          voices_(static_cast<size_t>(maxVoices_)),
          ghosts_(static_cast<size_t>(GhostCount)) {
        prepare(sampleRate_);
    }

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
        fadeSamples_ = std::max(1, static_cast<int>(std::lround(0.005 * sampleRate_)));
        for (auto& voice : voices_) {
            voice.prepare(sampleRate_);
        }
        for (auto& ghost : ghosts_) {
            ghost.prepare(sampleRate_);
        }
        stealCount_ = 0;
        ghostOverwriteCount_ = 0;
        nextGhost_ = 0;
        lastStolenSlot_ = -1;
    }

    void reset() {
        for (auto& voice : voices_) {
            voice.prepare(sampleRate_);
        }
        for (auto& ghost : ghosts_) {
            ghost.prepare(sampleRate_);
        }
        stealCount_ = 0;
        ghostOverwriteCount_ = 0;
        nextGhost_ = 0;
        lastStolenSlot_ = -1;
    }

    void setParams(const Params& params) { params_ = params; }
    const Params& params() const { return params_; }
    double sampleRate() const { return sampleRate_; }
    int maxVoices() const { return maxVoices_; }

    // Returns the voice slot that started the note. pitchRatio is an absolute
    // frequency multiplier on top of midiToHz(midi) (microtuning table ratio
    // times any per-note bend); 1.0 keeps the plain 12-TET pitch. Throws no
    // exceptions and allocates nothing.
    int noteOn(uint64_t noteId, int midi, float velocity, double pitchRatio = 1.0) {
        return noteOnWithParams(noteId, midi, velocity, pitchRatio, params_);
    }

    // Starts a note with per-note parameter overrides (for deterministic
    // voicing variation). The instrument's stored params_ stay unchanged.
    int noteOnWithParams(uint64_t noteId, int midi, float velocity, double pitchRatio, const Params& params) {
        const int clampedMidi = std::clamp(midi, 0, 127);
        const float clampedVelocity = std::clamp(velocity, 0.001f, 1.0f);

        int slot = findFreeVoice();
        if (slot < 0) {
            slot = findStealVictim();
            if (slot < 0) {
                slot = 0; // unreachable with maxVoices >= 1, kept as a guard
            } else {
                preserveStolenVoice(slot);
            }
        }

        voices_[static_cast<size_t>(slot)].start(noteId, clampedMidi, clampedVelocity, params, pitchRatio);
        return slot;
    }

    // Releases every active non-ghost voice carrying this noteId. Returns the
    // number of voices released.
    int noteOff(uint64_t noteId) {
        int released = 0;
        for (auto& voice : voices_) {
            if (voice.isActive() && voice.noteId() == noteId && !voice.isReleasing()) {
                voice.release();
                ++released;
            }
        }
        return released;
    }

    void allNotesOff(bool immediate = false) {
        for (auto& voice : voices_) {
            if (!voice.isActive()) {
                continue;
            }
            if (immediate) {
                voice.prepare(sampleRate_);
            } else {
                voice.release();
            }
        }
        if (immediate) {
            for (auto& ghost : ghosts_) {
                ghost.prepare(sampleRate_);
            }
        }
    }

    // Updates the absolute pitch multiplier of every held (non-releasing)
    // voice playing `midi` (live microtuning changes and per-note pitch bends).
    // Release tails keep the pitch they were released at, so a retune after
    // note-off cannot snap a bent tail back to bend 0. Allocates nothing.
    void setPitchRatioForMidi(int midi, double pitchRatio) {
        for (auto& voice : voices_) {
            if (voice.isActive() && !voice.isReleasing() && voice.midi() == midi) {
                voice.setPitchRatio(pitchRatio);
            }
        }
    }

    // Channel-aware hosts may bend one of several overlapping unisons.
    void setPitchRatioForNote(uint64_t noteId, double pitchRatio) {
        for (auto& voice : voices_) {
            if (voice.isActive() && !voice.isReleasing() && voice.noteId() == noteId) {
                voice.setPitchRatio(pitchRatio);
            }
        }
    }

    // Fades every active voice and ghost out over fadeSamples through the
    // voice's raised-cosine fade path. Returns how many were faded. This is the
    // fade-based mute primitive used by the transitions probe.
    int fadeOutAll(int fadeSamples) {
        const int fade = std::max(1, fadeSamples);
        int count = 0;
        for (auto& voice : voices_) {
            if (voice.isActive()) {
                voice.beginFadeOut(fade);
                ++count;
            }
        }
        for (auto& ghost : ghosts_) {
            if (ghost.isActive()) {
                ghost.beginFadeOut(fade);
                ++count;
            }
        }
        return count;
    }

    void addSamples(float* left, float* right, int frames) {
        for (auto& voice : voices_) {
            if (voice.isActive()) {
                voice.addSamples(left, right, frames);
            }
        }
        for (auto& ghost : ghosts_) {
            if (ghost.isActive()) {
                ghost.addSamples(left, right, frames);
            }
        }
    }

    int activeVoiceCount() const {
        int count = 0;
        for (const auto& voice : voices_) {
            if (voice.isActive()) {
                ++count;
            }
        }
        return count;
    }

    int activeGhostCount() const {
        int count = 0;
        for (const auto& ghost : ghosts_) {
            if (ghost.isActive()) {
                ++count;
            }
        }
        return count;
    }

    // Committed storage for this instrument: wrapper, inline voice/ghost
    // objects and any heap buffers owned by the voices (for footprint profiling).
    std::size_t memoryBytes() const {
        std::size_t bytes = sizeof(*this) + voices_.capacity() * sizeof(Voice) +
                            ghosts_.capacity() * sizeof(Voice);
        for (const auto& voice : voices_) {
            bytes += voice.memoryBytes();
        }
        for (const auto& ghost : ghosts_) {
            bytes += ghost.memoryBytes();
        }
        return bytes;
    }

    uint64_t stealCount() const { return stealCount_; }
    uint64_t ghostOverwriteCount() const { return ghostOverwriteCount_; }
    // Slot index of the most recent steal victim, or -1 if no steal happened.
    int lastStolenSlot() const { return lastStolenSlot_; }

    // Test helper: sum of estimated levels of active voices, useful for checking
    // that stealing picked the quietest candidate.
    double totalEstimatedLevel() const {
        double total = 0.0;
        for (const auto& voice : voices_) {
            if (voice.isActive()) {
                total += static_cast<double>(voice.stealScore());
            }
        }
        return total;
    }

private:
    int findFreeVoice() const {
        for (int i = 0; i < maxVoices_; ++i) {
            if (!voices_[static_cast<size_t>(i)].isActive()) {
                return i;
            }
        }
        return -1;
    }

    int findStealVictim() const {
        int best = -1;
        double bestScore = std::numeric_limits<double>::infinity();
        for (int i = 0; i < maxVoices_; ++i) {
            const Voice& voice = voices_[static_cast<size_t>(i)];
            if (!voice.isActive()) {
                continue;
            }
            const double score = static_cast<double>(voice.stealScore());
            const bool releasing = voice.isReleasing();
            const double priority = releasing ? score : (1.0e6 + score);
            if (best < 0 || priority < bestScore) {
                best = i;
                bestScore = priority;
            }
        }
        return best;
    }

    void preserveStolenVoice(int slot) {
        int ghostSlot = -1;
        for (int g = 0; g < GhostCount; ++g) {
            if (!ghosts_[static_cast<size_t>(g)].isActive()) {
                ghostSlot = g;
                break;
            }
        }
        if (ghostSlot < 0) {
            ghostSlot = nextGhost_ % GhostCount;
            nextGhost_ = (nextGhost_ + 1) % GhostCount;
            ++ghostOverwriteCount_;
        }
        lastStolenSlot_ = slot;
        ghosts_[static_cast<size_t>(ghostSlot)] = voices_[static_cast<size_t>(slot)];
        ghosts_[static_cast<size_t>(ghostSlot)].beginFadeOut(fadeSamples_);
        ++stealCount_;
    }

    double sampleRate_ = 48000.0;
    int maxVoices_ = 128;
    Params params_{};
protected:
    std::vector<Voice> voices_;
    std::vector<Voice> ghosts_;
private:
    int fadeSamples_ = 240;
    uint64_t stealCount_ = 0;
    uint64_t ghostOverwriteCount_ = 0;
    int nextGhost_ = 0;
    int lastStolenSlot_ = -1;
};

} // namespace proto
