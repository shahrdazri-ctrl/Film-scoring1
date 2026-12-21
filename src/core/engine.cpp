#include "core/engine.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace proto {

namespace {
constexpr int kMaxChunk = 256;
}

PrototypeEngine::PrototypeEngine(const EngineConfig& config) {
    prepare(config);
}

void PrototypeEngine::prepare(const EngineConfig& config) {
    config_ = config;
    if (!(config_.sampleRate > 0.0)) {
        config_.sampleRate = 48000.0;
    }
    config_.sampleRate = std::clamp(config_.sampleRate, 8000.0, 384000.0);
    config_.pianoVoices = std::clamp(config_.pianoVoices, 1, 256);
    config_.malletVoices = std::clamp(config_.malletVoices, 1, 128);
    config_.membraneVoices = std::clamp(config_.membraneVoices, 1, 128);
    config_.pluckVoices = std::clamp(config_.pluckVoices, 1, 128);
    config_.reverbWet = static_cast<float>(clampd(config_.reverbWet, 0.0, 2.0));

    const double sr = config_.sampleRate;
    piano_ = std::make_unique<FeltPianoInstrument>(sr, config_.pianoVoices, config_.piano);
    mallet_ = std::make_unique<MalletInstrument>(sr, config_.malletVoices, config_.mallet);
    membrane_ = std::make_unique<MembraneInstrument>(sr, config_.membraneVoices, config_.membrane);
    pluck_ = std::make_unique<PluckedStringInstrument>(sr, config_.pluckVoices, config_.pluck);

    reverb_.prepare(sr);
    reverb_.setConfig(config_.reverb);

    dryL_.fill(0.0f);
    dryR_.fill(0.0f);
    wetL_.fill(0.0f);
    wetR_.fill(0.0f);
    events_.clear();
    eventsSorted_ = true;
    nextOrder_ = 0;
    clearEvents();
}

void PrototypeEngine::reset() {
    piano_->reset();
    mallet_->reset();
    membrane_->reset();
    pluck_->reset();
    reverb_.reset();
    for (auto& laneStacks : noteStacks_) {
        for (auto& stack : laneStacks) {
            stack.clear();
        }
    }
    eventIndex_ = 0;
    frame_ = 0;
    nextNoteId_ = 0;
    dryL_.fill(0.0f);
    dryR_.fill(0.0f);
    wetL_.fill(0.0f);
    wetR_.fill(0.0f);
}

void PrototypeEngine::clearEvents() {
    events_.clear();
    eventsSorted_ = true;
    nextOrder_ = 0;
    eventIndex_ = 0;
    frame_ = 0;
    nextNoteId_ = 0;
    for (auto& laneStacks : noteStacks_) {
        for (auto& stack : laneStacks) {
            stack.clear();
        }
    }
}

void PrototypeEngine::setTimbres(const FeltPianoParams& piano, const MalletParams& mallet,
                                 const MembraneParams& membrane, const PluckedStringParams& pluck) {
    config_.piano = piano;
    config_.mallet = mallet;
    config_.membrane = membrane;
    config_.pluck = pluck;
    piano_->setParams(piano);
    mallet_->setParams(mallet);
    membrane_->setParams(membrane);
    pluck_->setParams(pluck);
}

void PrototypeEngine::setReverb(const ReverbConfig& reverb, bool enabled, float wet) {
    config_.reverb = reverb;
    config_.reverbEnabled = enabled;
    config_.reverbWet = static_cast<float>(clampd(wet, 0.0, 2.0));
    reverb_.setConfig(reverb);
}

void PrototypeEngine::setReverbWet(float wet, bool enabled) {
    config_.reverbWet = static_cast<float>(clampd(wet, 0.0, 2.0));
    config_.reverbEnabled = enabled;
}

void PrototypeEngine::scheduleNoteOn(uint64_t frame, int lane, int midi, float velocity) {
    Event event;
    event.frame = frame;
    event.order = nextOrder_++;
    event.type = 0;
    event.lane = static_cast<uint8_t>(std::clamp(lane, 0, kLaneCount - 1));
    event.midi = static_cast<uint8_t>(std::clamp(midi, 0, 127));
    event.velocity = velocity;
    events_.push_back(event);
    eventsSorted_ = false;
}

void PrototypeEngine::scheduleNoteOff(uint64_t frame, int lane, int midi) {
    Event event;
    event.frame = frame;
    event.order = nextOrder_++;
    event.type = 1;
    event.lane = static_cast<uint8_t>(std::clamp(lane, 0, kLaneCount - 1));
    event.midi = static_cast<uint8_t>(std::clamp(midi, 0, 127));
    event.velocity = 0.0f;
    events_.push_back(event);
    eventsSorted_ = false;
}

void PrototypeEngine::scheduleNote(uint64_t startFrame, int lane, int midi, float velocity, uint64_t durationFrames) {
    scheduleNoteOn(startFrame, lane, midi, velocity);
    scheduleNoteOff(startFrame + durationFrames, lane, midi);
}

void PrototypeEngine::ensureEventsSorted() {
    if (eventsSorted_) {
        return;
    }
    std::sort(events_.begin(), events_.end(), [](const Event& a, const Event& b) {
        if (a.frame != b.frame) {
            return a.frame < b.frame;
        }
        return a.order < b.order;
    });
    eventsSorted_ = true;
}

void PrototypeEngine::applyEvent(const Event& event) {
    const int lane = std::clamp(static_cast<int>(event.lane), 0, kLaneCount - 1);
    const int midi = std::clamp(static_cast<int>(event.midi), 0, 127);
    NoteStack& stack = noteStacks_[static_cast<size_t>(lane)][static_cast<size_t>(midi)];

    if (event.type == 0) {
        const uint64_t noteId = ++nextNoteId_;
        stack.push(noteId);
        switch (lane) {
        case kLanePiano:
            piano_->noteOn(noteId, midi, event.velocity);
            break;
        case kLaneMallet:
            mallet_->noteOn(noteId, midi, event.velocity);
            break;
        case kLaneMembrane:
            membrane_->noteOn(noteId, midi, event.velocity);
            break;
        default:
            pluck_->noteOn(noteId, midi, event.velocity);
            break;
        }
    } else {
        const uint64_t noteId = stack.pop();
        if (noteId == 0) {
            return;
        }
        switch (lane) {
        case kLanePiano:
            piano_->noteOff(noteId);
            break;
        case kLaneMallet:
            mallet_->noteOff(noteId);
            break;
        case kLaneMembrane:
            membrane_->noteOff(noteId);
            break;
        default:
            pluck_->noteOff(noteId);
            break;
        }
    }
}

void PrototypeEngine::renderChunk(int frames, float* outL, float* outR) {
    // Render the dry lane sum into internal scratch so audio already present
    // in the caller's destination buffers is never fed through the reverb.
    for (int i = 0; i < frames; ++i) {
        dryL_[static_cast<size_t>(i)] = 0.0f;
        dryR_[static_cast<size_t>(i)] = 0.0f;
    }
    piano_->addSamples(dryL_.data(), dryR_.data(), frames);
    mallet_->addSamples(dryL_.data(), dryR_.data(), frames);
    membrane_->addSamples(dryL_.data(), dryR_.data(), frames);
    pluck_->addSamples(dryL_.data(), dryR_.data(), frames);

    if (config_.reverbEnabled && config_.reverbWet > 0.0f) {
        for (int i = 0; i < frames; ++i) {
            wetL_[static_cast<size_t>(i)] = 0.0f;
            wetR_[static_cast<size_t>(i)] = 0.0f;
        }
        reverb_.addSamples(dryL_.data(), dryR_.data(), wetL_.data(), wetR_.data(), frames);
        const float wet = config_.reverbWet;
        for (int i = 0; i < frames; ++i) {
            outL[i] += dryL_[static_cast<size_t>(i)] + wetL_[static_cast<size_t>(i)] * wet;
            outR[i] += dryR_[static_cast<size_t>(i)] + wetR_[static_cast<size_t>(i)] * wet;
        }
    } else {
        for (int i = 0; i < frames; ++i) {
            outL[i] += dryL_[static_cast<size_t>(i)];
            outR[i] += dryR_[static_cast<size_t>(i)];
        }
    }
}

void PrototypeEngine::renderAdd(float* outL, float* outR, int frames) {
    if (outL == nullptr || outR == nullptr || frames <= 0) {
        return;
    }
    ensureEventsSorted();

    int remaining = frames;
    int offset = 0;
    while (remaining > 0) {
        while (eventIndex_ < events_.size() && events_[eventIndex_].frame <= frame_) {
            applyEvent(events_[eventIndex_]);
            ++eventIndex_;
        }

        uint64_t limit = static_cast<uint64_t>(remaining);
        if (eventIndex_ < events_.size()) {
            const uint64_t nextFrame = events_[eventIndex_].frame;
            if (nextFrame > frame_) {
                limit = std::min<uint64_t>(limit, nextFrame - frame_);
            }
        }
        const int chunk = static_cast<int>(std::min<uint64_t>(limit, static_cast<uint64_t>(kMaxChunk)));
        if (chunk <= 0) {
            continue; // defensive; events at current frame are handled above
        }

        renderChunk(chunk, outL + offset, outR + offset);
        offset += chunk;
        remaining -= chunk;
        frame_ += static_cast<uint64_t>(chunk);
    }
}

int PrototypeEngine::activeVoiceCount(int lane) const {
    switch (lane) {
    case kLanePiano:
        return piano_->activeVoiceCount();
    case kLaneMallet:
        return mallet_->activeVoiceCount();
    case kLaneMembrane:
        return membrane_->activeVoiceCount();
    case kLanePluck:
        return pluck_->activeVoiceCount();
    default:
        return 0;
    }
}

int PrototypeEngine::activeGhostCount(int lane) const {
    switch (lane) {
    case kLanePiano:
        return piano_->activeGhostCount();
    case kLaneMallet:
        return mallet_->activeGhostCount();
    case kLaneMembrane:
        return membrane_->activeGhostCount();
    case kLanePluck:
        return pluck_->activeGhostCount();
    default:
        return 0;
    }
}

uint64_t PrototypeEngine::stealCount(int lane) const {
    switch (lane) {
    case kLanePiano:
        return piano_->stealCount();
    case kLaneMallet:
        return mallet_->stealCount();
    case kLaneMembrane:
        return membrane_->stealCount();
    case kLanePluck:
        return pluck_->stealCount();
    default:
        return 0;
    }
}

std::size_t PrototypeEngine::memoryBytes() const {
    return sizeof(*this) + laneMemoryBytes(kLanePiano) + laneMemoryBytes(kLaneMallet) +
           laneMemoryBytes(kLaneMembrane) + laneMemoryBytes(kLanePluck) + reverb_.memoryBytes() +
           events_.capacity() * sizeof(Event);
}

std::size_t PrototypeEngine::laneMemoryBytes(int lane) const {
    switch (lane) {
    case kLanePiano:
        return piano_->memoryBytes();
    case kLaneMallet:
        return mallet_->memoryBytes();
    case kLaneMembrane:
        return membrane_->memoryBytes();
    case kLanePluck:
        return pluck_->memoryBytes();
    default:
        return 0;
    }
}

} // namespace proto
