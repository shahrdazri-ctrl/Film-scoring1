#include "core/engine.h"

#include "core/voicing_variation.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace proto {

namespace {
constexpr int kMaxChunk = 256;
constexpr float kMotionRateHz = 4.5f;

float sanitizeUnit(float value, float fallback) {
    return std::isfinite(value) ? clampf(value, 0.0f, 1.0f) : fallback;
}

TuningTable sanitizeTuning(TuningTable table) {
    const int value = static_cast<int>(table);
    return (value >= 0 && value < kTuningTableCount) ? table : TuningTable::TwelveTet;
}

bool laneOptionsNeutral(const std::array<LaneOptions, kLaneCount>& lanes) {
    for (const LaneOptions& lane : lanes) {
        if (!lane.enabled || lane.trimGain != 1.0f || lane.reverbSend != 1.0f) {
            return false;
        }
    }
    return true;
}

std::array<LaneOptions, kLaneCount> normalizeLaneSet(const std::array<LaneOptions, kLaneCount>& lanes) {
    std::array<LaneOptions, kLaneCount> out{};
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        const LaneOptions& input = lanes[index];
        out[index].enabled = input.enabled;
        out[index].trimGain = std::isfinite(input.trimGain) ? clampf(input.trimGain, 0.0f, 2.0f) : 1.0f;
        out[index].reverbSend = std::isfinite(input.reverbSend) ? clampf(input.reverbSend, 0.0f, 2.0f) : 1.0f;
    }
    return out;
}
} // namespace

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
    config_.cinematicVoices = std::clamp(config_.cinematicVoices, 1, 64);
    config_.reverbWet = static_cast<float>(
        clampd(std::isfinite(config_.reverbWet) ? static_cast<double>(config_.reverbWet) : 0.0, 0.0, 2.0));
    config_.outputGain = std::isfinite(config_.outputGain) ? clampf(config_.outputGain, 0.0f, 4.0f) : 1.0f;
    config_.width = std::isfinite(config_.width) ? clampf(config_.width, 0.0f, 2.0f) : 1.0f;
    config_.motionDepth = std::isfinite(config_.motionDepth) ? clampf(config_.motionDepth, 0.0f, 1.0f) : 0.0f;
    config_.tuning = sanitizeTuning(config_.tuning);

    const double sr = config_.sampleRate;

    // The reverb is prepared first so its stride is known when the initial
    // preset is normalized. The preset snapshot is normalized into one state
    // owner before any instrument, ramp or reverb uses it.
    reverb_.prepare(sr);
    EnginePreset initial;
    initial.id = 0;
    initial.tuning = config_.tuning;
    initial.reverbEnabled = config_.reverbEnabled;
    initial.reverb = config_.reverb;
    initial.reverbWet = config_.reverbWet;
    initial.outputGain = config_.outputGain;
    initial.width = config_.width;
    initial.velocityCurve = config_.velocityCurve;
    initial.motionDepth = config_.motionDepth;
    initial.noteVariation = config_.noteVariation;
    initial.lanes = config_.lanes;
    initial.piano = config_.piano;
    initial.mallet = config_.mallet;
    initial.membrane = config_.membrane;
    initial.pluck = config_.pluck;
    initial.cinematic = config_.cinematic;
    initial.master = config_.master;
    initial.macros.fill(0.5f);
    initial = normalizeEnginePreset(initial);
    config_.tuning = initial.tuning;
    config_.reverbEnabled = initial.reverbEnabled;
    config_.reverb = initial.reverb;
    config_.reverbWet = initial.reverbWet;
    config_.outputGain = initial.outputGain;
    config_.width = initial.width;
    config_.velocityCurve = initial.velocityCurve;
    config_.motionDepth = initial.motionDepth;
    config_.noteVariation = initial.noteVariation;
    config_.lanes = initial.lanes;
    config_.piano = initial.piano;
    config_.mallet = initial.mallet;
    config_.membrane = initial.membrane;
    config_.pluck = initial.pluck;
    config_.cinematic = initial.cinematic;
    config_.master = initial.master;

    piano_ = std::make_unique<FeltPianoInstrument>(sr, config_.pianoVoices, config_.piano);
    piano_->setBusTuningTable(config_.tuning);
    mallet_ = std::make_unique<MalletInstrument>(sr, config_.malletVoices, config_.mallet);
    membrane_ = std::make_unique<MembraneInstrument>(sr, config_.membraneVoices, config_.membrane);
    pluck_ = std::make_unique<PluckedStringInstrument>(sr, config_.pluckVoices, config_.pluck);
    cinematic_ = std::make_unique<CinematicInstrument>(sr, config_.cinematicVoices, config_.cinematic);
    master_.prepare(sr);
    master_.setConfig(initial.master);

    DiagnosticToneConfig& toneCfg = config_.diagnosticTone;
    toneCfg.frequencyHz = (std::isfinite(toneCfg.frequencyHz) && toneCfg.frequencyHz > 0.0f)
        ? clampf(toneCfg.frequencyHz, 20.0f, static_cast<float>(sr * 0.45)) : 1000.0f;
    toneCfg.amplitude = std::isfinite(toneCfg.amplitude) ? clampf(toneCfg.amplitude, 0.0f, 1.0f) : 0.25f;
    toneCfg.attackSeconds = std::isfinite(toneCfg.attackSeconds) ? clampf(toneCfg.attackSeconds, 0.0f, 1.0f) : 0.005f;
    toneCfg.releaseSeconds = std::isfinite(toneCfg.releaseSeconds)
        ? std::clamp(toneCfg.releaseSeconds, 0.001f, 5.0f) : 0.035f;
    toneCfg.rightGain = std::isfinite(toneCfg.rightGain) ? clampf(toneCfg.rightGain, 0.0f, 1.0f) : 1.0f;
    toneCfg.voices = std::clamp(toneCfg.voices, 1, 8);
    if (toneCfg.enabled) {
        TestToneParams params;
        params.frequencyHz = toneCfg.frequencyHz;
        params.amplitude = toneCfg.amplitude;
        params.attackSeconds = toneCfg.attackSeconds;
        params.releaseSeconds = toneCfg.releaseSeconds;
        params.rightGain = toneCfg.rightGain;
        tone_ = std::make_unique<TestToneInstrument>(sr, toneCfg.voices, params);
    } else {
        tone_.reset();
    }
    toneNoteId_ = 0;
    reverbConfigSwaps_ = 0;

    reverb_.setConfig(initial.reverb);
    basePreset_ = initial;
    activePreset_ = initial;
    cinematicActive_ = initial.cinematic.enabled;

    gainRamp_.snap(initial.outputGain);
    wetRamp_.snap(initial.reverbEnabled ? initial.reverbWet : 0.0f);
    widthRamp_.snap(initial.width);
    motionRamp_.snap(initial.motionDepth);
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        const LaneOptions& opt = initial.lanes[index];
        laneTrimRamps_[index].snap(opt.enabled ? opt.trimGain : 0.0f);
        laneSendRamps_[index].snap(opt.enabled ? opt.reverbSend : 0.0f);
    }
    lanesNeutral_ = laneOptionsNeutral(initial.lanes);
    swapPending_ = false;
    swapConfig_ = initial.reverb;
    postSwapWetTarget_ = 0.0f;
    swapInSamples_ = 1;
    motionPhase_ = 0.0;

    dryL_.fill(0.0f);
    dryR_.fill(0.0f);
    wetL_.fill(0.0f);
    wetR_.fill(0.0f);
    laneL_.fill(0.0f);
    laneR_.fill(0.0f);
    sendL_.fill(0.0f);
    sendR_.fill(0.0f);
    events_.clear();
    eventsSorted_ = true;
    nextOrder_ = 0;
    clearEvents();
}

void PrototypeEngine::reset() {
    // A preset load may still be waiting to swap the reverb configuration
    // behind a wet fade. snap to the final targets so a recalled preset starts
    // from the same state regardless of the previous history.
    const float finalWet = swapPending_ ? postSwapWetTarget_ : wetRamp_.target;
    if (swapPending_) {
        reverb_.setConfig(swapConfig_);
        swapPending_ = false;
    }
    gainRamp_.snap(gainRamp_.target);
    wetRamp_.snap(finalWet);
    widthRamp_.snap(widthRamp_.target);
    motionRamp_.snap(motionRamp_.target);
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        laneTrimRamps_[index].snap(laneTrimRamps_[index].target);
        laneSendRamps_[index].snap(laneSendRamps_[index].target);
    }
    motionPhase_ = 0.0;
    for (auto& laneBends : bendSemitones_) {
        laneBends.fill(0.0f);
    }

    piano_->reset();
    mallet_->reset();
    membrane_->reset();
    pluck_->reset();
    cinematic_->reset();
    master_.reset();
    if (tone_) {
        tone_->reset();
    }
    toneNoteId_ = 0;
    reverbConfigSwaps_ = 0;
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
    laneL_.fill(0.0f);
    laneR_.fill(0.0f);
    sendL_.fill(0.0f);
    sendR_.fill(0.0f);
}

void PrototypeEngine::clearEvents() {
    events_.clear();
    eventsSorted_ = true;
    nextOrder_ = 0;
    eventIndex_ = 0;
    frame_ = 0;
    nextNoteId_ = 0;
    for (auto& laneBends : bendSemitones_) {
        laneBends.fill(0.0f);
    }
    for (auto& laneStacks : noteStacks_) {
        for (auto& stack : laneStacks) {
            stack.clear();
        }
    }
    if (piano_) {
        piano_->setSustainPedal(false);
        piano_->allNotesOff(false);
    }
    if (cinematic_) {
        cinematic_->reset();
    }
}

bool PrototypeEngine::sustainPedalDown() const {
    return piano_ && piano_->sustainPedalDown();
}

TuningTable PrototypeEngine::pianoTuningTable() const {
    return piano_ ? piano_->tuningTable() : config_.tuning;
}

EnginePreset PrototypeEngine::normalizeEnginePreset(const EnginePreset& preset) const {
    EnginePreset out = normalizePreset(preset);
    // Re-clamp the original reverb against the prepared stride; the pure
    // normalizer's default-stride clamp can be narrower at high sample rates.
    out.reverb = reverb_.normalizedConfig(preset.reverb);
    return out;
}

void PrototypeEngine::applyBasePreset(double fadeSeconds) {
    basePreset_ = normalizeEnginePreset(basePreset_);
    const EnginePreset derived = presetWithMacros(basePreset_, basePreset_.macros);
    activePreset_ = derived;
    applyResolvedPreset(derived, fadeSeconds);
}

void PrototypeEngine::setTimbres(const FeltPianoParams& piano, const MalletParams& mallet,
                                 const MembraneParams& membrane, const PluckedStringParams& pluck) {
    basePreset_.piano = piano;
    basePreset_.mallet = mallet;
    basePreset_.membrane = membrane;
    basePreset_.pluck = pluck;
    applyBasePreset(0.0);
}

void PrototypeEngine::setLaneOptions(const std::array<LaneOptions, kLaneCount>& lanes, double fadeSeconds) {
    basePreset_.lanes = lanes;
    applyBasePreset(fadeSeconds);
}

void PrototypeEngine::setReverb(const ReverbConfig& reverb, bool enabled, float wet) {
    basePreset_.reverb = reverb;
    basePreset_.reverbEnabled = enabled;
    basePreset_.reverbWet = std::isfinite(wet) ? clampf(wet, 0.0f, 2.0f) : 0.0f;
    applyBasePreset(0.0);
}

void PrototypeEngine::setReverbWet(float wet, bool enabled) {
    if (swapPending_) {
        // An explicit wet change supersedes a pending preset reverb swap:
        // load the pending config now with the same input restart fade so the
        // swap cannot inject a broadband transient under a live wet signal.
        reverb_.setConfig(swapConfig_, static_cast<float>(swapInSamples_) / config_.sampleRate);
        swapPending_ = false;
        ++reverbConfigSwaps_;
    }
    basePreset_.reverbEnabled = enabled;
    basePreset_.reverbWet = std::isfinite(wet) ? clampf(wet, 0.0f, 2.0f) : 0.0f;
    applyBasePreset(0.0);
}

void PrototypeEngine::applyPreset(const EnginePreset& preset, double fadeSeconds) {
    basePreset_ = normalizeEnginePreset(preset);
    applyBasePreset(fadeSeconds);
}

void PrototypeEngine::setMacro(MacroId id, float value) {
    const int index = static_cast<int>(id);
    if (index < 0 || index >= kMacroCount) {
        return;
    }
    basePreset_.macros[static_cast<size_t>(index)] = sanitizeUnit(value, 0.5f);
    applyBasePreset(0.010);
}

void PrototypeEngine::retuneActiveVoices() {
    for (int lane = 0; lane < kLaneCount; ++lane) {
        for (int midi = 0; midi < 128; ++midi) {
            const double bend = static_cast<double>(
                bendSemitones_[static_cast<size_t>(lane)][static_cast<size_t>(midi)]);
            const double ratio = tuningRatio(config_.tuning, midi) * std::exp2(bend / 12.0);
            switch (lane) {
            case kLanePiano:
                if (cinematicActive_) {
                    cinematic_->setPitchRatioForMidi(midi, ratio);
                } else {
                    piano_->setPitchRatioForMidi(midi, ratio);
                }
                break;
            case kLaneMallet:
                mallet_->setPitchRatioForMidi(midi, ratio);
                break;
            case kLaneMembrane:
                membrane_->setPitchRatioForMidi(midi, ratio);
                break;
            default:
                pluck_->setPitchRatioForMidi(midi, ratio);
                break;
            }
        }
    }
}

void PrototypeEngine::setTuningTable(TuningTable table) {
    config_.tuning = sanitizeTuning(table);
    basePreset_.tuning = config_.tuning;
    activePreset_.tuning = config_.tuning;
    retuneActiveVoices();
    piano_->setBusTuningTable(config_.tuning);
}

void PrototypeEngine::diagnosticToneNoteOn(double startPhaseRadians, float articulationLevel) {
    if (!tone_) {
        return;
    }
    TestToneParams params = tone_->params();
    params.startPhaseRadians = startPhaseRadians;
    tone_->setParams(params);
    tone_->noteOn(++toneNoteId_, 69, 1.0f);
    // Match the replacement tone to the ghost's articulation level so the 5 ms
    // steal crossfade is exact even while the probe is at the soft level.
    tone_->setArticulationLevel(articulationLevel, 0);
}

void PrototypeEngine::diagnosticToneSetArticulation(float level, int fadeSamples) {
    if (!tone_) {
        return;
    }
    tone_->setArticulationLevel(level, fadeSamples);
}

uint64_t PrototypeEngine::diagnosticToneStealCount() const {
    return tone_ ? tone_->stealCount() : 0;
}

uint64_t PrototypeEngine::diagnosticToneGhostOverwriteCount() const {
    return tone_ ? tone_->ghostOverwriteCount() : 0;
}

void PrototypeEngine::applyResolvedPreset(const EnginePreset& preset, double fadeSeconds) {
    const TuningTable newTuning = sanitizeTuning(preset.tuning);
    const float wetTarget = preset.reverbEnabled
        ? (std::isfinite(preset.reverbWet) ? clampf(preset.reverbWet, 0.0f, 2.0f) : 0.0f)
        : 0.0f;
    const float gainTarget = std::isfinite(preset.outputGain) ? clampf(preset.outputGain, 0.0f, 4.0f) : 1.0f;
    const float widthTarget = std::isfinite(preset.width) ? clampf(preset.width, 0.0f, 2.0f) : 1.0f;
    const float motionTarget = std::isfinite(preset.motionDepth) ? clampf(preset.motionDepth, 0.0f, 1.0f) : 0.0f;
    const float variation = clampNoteVariation(preset.noteVariation);
    const VelocityCurve velocityCurve = normalizeVelocityCurve(preset.velocityCurve);
    const std::array<LaneOptions, kLaneCount> lanes = normalizeLaneSet(preset.lanes);
    std::array<float, kLaneCount> trimTargets{};
    std::array<float, kLaneCount> sendTargets{};
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        trimTargets[index] = lanes[index].enabled ? lanes[index].trimGain : 0.0f;
        sendTargets[index] = lanes[index].enabled ? lanes[index].reverbSend : 0.0f;
    }
    const bool neutralLanesTarget = laneOptionsNeutral(lanes);

    const TuningTable oldTuning = config_.tuning;
    config_.tuning = newTuning;
    if (newTuning != oldTuning) {
        retuneActiveVoices();
        piano_->setBusTuningTable(newTuning);
    }

    // Push the derived timbres to the instruments without touching basePreset_;
    // basePreset_ holds the un-macroed preset that setMacro() re-anchors from.
    config_.piano = preset.piano;
    config_.mallet = preset.mallet;
    config_.membrane = preset.membrane;
    config_.pluck = preset.pluck;
    piano_->setParams(preset.piano);
    mallet_->setParams(preset.mallet);
    membrane_->setParams(preset.membrane);
    pluck_->setParams(preset.pluck);
    activePreset_.piano = preset.piano;
    activePreset_.mallet = preset.mallet;
    activePreset_.membrane = preset.membrane;
    activePreset_.pluck = preset.pluck;
    const ReverbConfig reverbConfig = reverb_.normalizedConfig(preset.reverb);
    config_.reverbEnabled = preset.reverbEnabled;
    config_.reverbWet = wetTarget;
    config_.reverb = reverbConfig;
    config_.outputGain = gainTarget;
    config_.width = widthTarget;
    config_.velocityCurve = velocityCurve;
    config_.motionDepth = motionTarget;
    config_.noteVariation = variation;
    config_.lanes = lanes;
    activePreset_.tuning = newTuning;
    activePreset_.reverbEnabled = preset.reverbEnabled;
    activePreset_.reverb = reverbConfig;
    activePreset_.reverbWet = wetTarget;
    activePreset_.outputGain = gainTarget;
    activePreset_.width = widthTarget;
    activePreset_.velocityCurve = velocityCurve;
    activePreset_.motionDepth = motionTarget;
    activePreset_.noteVariation = variation;
    activePreset_.lanes = lanes;

    // Cinematic lane and master chain state. Switching the cinematic lane on
    // or off clears leftover cinematic voices. The master config resets the
    // chain only when a field actually differs; the five cinematic presets
    // share one config, so switching between them is seamless.
    const CinematicParams cinematic = normalizeCinematicParams(preset.cinematic);
    const MasterChainConfig master = normalizeMasterChain(preset.master);
    const bool newCinematicActive = cinematic.enabled;
    if (newCinematicActive != cinematicActive_) {
        cinematic_->reset();
        cinematicActive_ = newCinematicActive;
    }
    cinematic_->setParams(cinematic);
    if (!masterChainConfigsEqual(master, master_.config())) {
        master_.setConfig(master);
    }
    config_.cinematic = cinematic;
    config_.master = master;
    activePreset_.cinematic = cinematic;
    activePreset_.master = master;

    const double sr = config_.sampleRate;
    int fadeSamples = 0;
    if (fadeSeconds > 0.0 && sr > 0.0) {
        const double samples = fadeSeconds * sr;
        fadeSamples = samples >= 1.0e9 ? 1000000000 : static_cast<int>(std::lround(samples));
    }

    if (fadeSamples <= 1) {
        swapPending_ = false;
        if (!reverbConfigsEqual(reverbConfig, reverb_.config())) {
            reverb_.setConfig(reverbConfig);
            ++reverbConfigSwaps_;
        }
        gainRamp_.snap(gainTarget);
        wetRamp_.snap(wetTarget);
        widthRamp_.snap(widthTarget);
        motionRamp_.snap(motionTarget);
        for (int lane = 0; lane < kLaneCount; ++lane) {
            const auto index = static_cast<size_t>(lane);
            laneTrimRamps_[index].snap(trimTargets[index]);
            laneSendRamps_[index].snap(sendTargets[index]);
        }
        lanesNeutral_ = neutralLanesTarget;
        return;
    }

    gainRamp_.begin(gainTarget, fadeSamples);
    widthRamp_.begin(widthTarget, fadeSamples);
    motionRamp_.begin(motionTarget, fadeSamples);
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        laneTrimRamps_[index].begin(trimTargets[index], fadeSamples);
        laneSendRamps_[index].begin(sendTargets[index], fadeSamples);
    }
    lanesNeutral_ = neutralLanesTarget;

    const bool configDiffers = !reverbConfigsEqual(reverbConfig, reverb_.config());
    if (configDiffers) {
        if (wetRamp_.value == 0.0f && wetRamp_.remaining == 0 && wetTarget == 0.0f) {
            // Nothing audible depends on the reverb config, so swap now; the
            // input fade-in keeps any restart smooth if wet returns soon.
            reverb_.setConfig(reverbConfig, static_cast<float>(fadeSamples) / config_.sampleRate);
            ++reverbConfigSwaps_;
            swapPending_ = false;
            wetRamp_.snap(0.0f);
        } else {
            // Fade wet to zero, swap config at the zero point, fade back in.
            swapPending_ = true;
            swapConfig_ = reverbConfig;
            postSwapWetTarget_ = wetTarget;
            const int half = std::max(1, fadeSamples / 2);
            swapInSamples_ = std::max(1, fadeSamples - half);
            wetRamp_.begin(0.0f, half);
        }
    } else {
        // The loaded reverb already matches (cancel any pending swap and move
        // the wet mix directly to the new target).
        swapPending_ = false;
        wetRamp_.begin(wetTarget, fadeSamples);
    }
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

void PrototypeEngine::schedulePitchBend(uint64_t frame, int lane, int midi, float semitones) {
    Event event;
    event.frame = frame;
    event.order = nextOrder_++;
    event.type = 2;
    event.lane = static_cast<uint8_t>(std::clamp(lane, 0, kLaneCount - 1));
    event.midi = static_cast<uint8_t>(std::clamp(midi, 0, 127));
    event.velocity = std::isfinite(semitones) ? clampf(semitones, -48.0f, 48.0f) : 0.0f;
    events_.push_back(event);
    eventsSorted_ = false;
}

void PrototypeEngine::scheduleSustainPedal(uint64_t frame, bool down) {
    Event event;
    event.frame = frame;
    event.order = nextOrder_++;
    event.type = 3;
    event.lane = static_cast<uint8_t>(kLanePiano);
    event.midi = 0;
    event.velocity = down ? 1.0f : 0.0f;
    events_.push_back(event);
    eventsSorted_ = false;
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

    if (event.type == 3) {
        piano_->setSustainPedal(event.velocity > 0.5f);
        return;
    }

    if (event.type == 2) {
        const float semitones = std::isfinite(event.velocity) ? clampf(event.velocity, -48.0f, 48.0f) : 0.0f;
        bendSemitones_[static_cast<size_t>(lane)][static_cast<size_t>(midi)] = semitones;
        const double ratio = tuningRatio(config_.tuning, midi) *
                             std::exp2(static_cast<double>(semitones) / 12.0);
        switch (lane) {
        case kLanePiano:
            if (cinematicActive_) {
                cinematic_->setPitchRatioForMidi(midi, ratio);
            } else {
                piano_->setPitchRatioForMidi(midi, ratio);
            }
            break;
        case kLaneMallet:
            mallet_->setPitchRatioForMidi(midi, ratio);
            break;
        case kLaneMembrane:
            membrane_->setPitchRatioForMidi(midi, ratio);
            break;
        default:
            pluck_->setPitchRatioForMidi(midi, ratio);
            break;
        }
        return;
    }

    if (event.type == 0) {
        const uint64_t noteId = ++nextNoteId_;
        stack.push(noteId);
        if (!config_.lanes[static_cast<size_t>(lane)].enabled) {
            // Disabled lanes stay silent and do not allocate or synthesize a
            // voice. Keep the note id on the stack so the matching note-off
            // still pops in order; its noteOff call is a harmless no-op.
            return;
        }
        const float velocity = clampf(applyVelocityCurve(config_.velocityCurve, event.velocity), 0.001f, 1.0f);
        const double bend = static_cast<double>(
            bendSemitones_[static_cast<size_t>(lane)][static_cast<size_t>(midi)]);
        const double ratio = tuningRatio(config_.tuning, midi) * std::exp2(bend / 12.0);
        const float variation = clampNoteVariation(config_.noteVariation);
        switch (lane) {
        case kLanePiano:
            if (cinematicActive_) {
                cinematic_->noteOn(noteId, midi, velocity, ratio);
            } else if (variation > 0.0f) {
                piano_->noteOnWithParams(noteId, midi, velocity, ratio,
                                         varyFeltPianoParams(config_.piano, variation, noteId, midi));
            } else {
                piano_->noteOn(noteId, midi, velocity, ratio);
            }
            break;
        case kLaneMallet:
            if (variation > 0.0f) {
                MalletParams varied = varyMalletParams(config_.mallet, variation, noteId, midi);
                const double levelGain =
                    malletVariationLevelGain(config_.mallet, varied, midi, velocity, config_.sampleRate);
                varied.outputLevel = clampf(static_cast<float>(varied.outputLevel * levelGain), 0.0f, 2.0f);
                mallet_->noteOnWithParams(noteId, midi, velocity, ratio, varied);
            } else {
                mallet_->noteOn(noteId, midi, velocity, ratio);
            }
            break;
        case kLaneMembrane:
            if (variation > 0.0f) {
                membrane_->noteOnWithParams(noteId, midi, velocity, ratio,
                                            varyMembraneParams(config_.membrane, variation, noteId, midi));
            } else {
                membrane_->noteOn(noteId, midi, velocity, ratio);
            }
            break;
        default:
            if (variation > 0.0f) {
                pluck_->noteOnWithParams(noteId, midi, velocity, ratio,
                                         varyPluckedStringParams(config_.pluck, variation, noteId, midi));
            } else {
                pluck_->noteOn(noteId, midi, velocity, ratio);
            }
            break;
        }
    } else {
        const uint64_t noteId = stack.pop();
        if (noteId == 0) {
            return;
        }
        switch (lane) {
        case kLanePiano:
            if (cinematicActive_) {
                cinematic_->noteOff(noteId);
            } else {
                piano_->noteOff(noteId);
            }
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
        if (stack.count == 0) {
            bendSemitones_[static_cast<size_t>(lane)][static_cast<size_t>(midi)] = 0.0f;
        }
    }
}

bool PrototypeEngine::laneRampsActive() const {
    for (int lane = 0; lane < kLaneCount; ++lane) {
        const auto index = static_cast<size_t>(lane);
        if (laneTrimRamps_[index].active() || laneSendRamps_[index].active()) {
            return true;
        }
    }
    return false;
}

void PrototypeEngine::renderDryWetChunk(int frames, float* outL, float* outR) {
    if (frames <= 0) {
        return;
    }
    // Render the dry lane sum into internal scratch so audio already present
    // in the caller's destination buffers is never fed through the reverb.
    // Neutral lanes take the original single-accumulator path bit-exactly;
    // non-neutral lanes get per-lane trim/send taps and a separate reverb send
    // bus. The diagnostic tone lane bypasses the per-lane trims (send = 1).
    const bool neutralLanes = !laneRampsActive() && lanesNeutral_;
    const float* reverbInL = dryL_.data();
    const float* reverbInR = dryR_.data();
    if (neutralLanes) {
        for (int i = 0; i < frames; ++i) {
            dryL_[static_cast<size_t>(i)] = 0.0f;
            dryR_[static_cast<size_t>(i)] = 0.0f;
        }
        if (cinematicActive_) {
            cinematic_->addSamples(dryL_.data(), dryR_.data(), frames);
        } else {
            piano_->addSamples(dryL_.data(), dryR_.data(), frames);
        }
        mallet_->addSamples(dryL_.data(), dryR_.data(), frames);
        membrane_->addSamples(dryL_.data(), dryR_.data(), frames);
        pluck_->addSamples(dryL_.data(), dryR_.data(), frames);
        if (tone_) {
            tone_->addSamples(dryL_.data(), dryR_.data(), frames);
        }
    } else {
        for (int i = 0; i < frames; ++i) {
            const auto ui = static_cast<size_t>(i);
            dryL_[ui] = 0.0f;
            dryR_[ui] = 0.0f;
            sendL_[ui] = 0.0f;
            sendR_[ui] = 0.0f;
        }
        auto mixLane = [&](size_t laneIndex, auto& instrument) {
            for (int i = 0; i < frames; ++i) {
                laneL_[static_cast<size_t>(i)] = 0.0f;
                laneR_[static_cast<size_t>(i)] = 0.0f;
            }
            instrument.addSamples(laneL_.data(), laneR_.data(), frames);
            Ramp& trim = laneTrimRamps_[laneIndex];
            Ramp& send = laneSendRamps_[laneIndex];
            for (int i = 0; i < frames; ++i) {
                const auto ui = static_cast<size_t>(i);
                const float g = trim.next();
                const float s = send.next();
                const float l = laneL_[ui] * g;
                const float r = laneR_[ui] * g;
                dryL_[ui] += l;
                dryR_[ui] += r;
                sendL_[ui] += l * s;
                sendR_[ui] += r * s;
            }
        };
        if (cinematicActive_) {
            mixLane(static_cast<size_t>(kLanePiano), *cinematic_);
        } else {
            mixLane(static_cast<size_t>(kLanePiano), *piano_);
        }
        mixLane(static_cast<size_t>(kLaneMallet), *mallet_);
        mixLane(static_cast<size_t>(kLaneMembrane), *membrane_);
        mixLane(static_cast<size_t>(kLanePluck), *pluck_);
        if (tone_) {
            for (int i = 0; i < frames; ++i) {
                laneL_[static_cast<size_t>(i)] = 0.0f;
                laneR_[static_cast<size_t>(i)] = 0.0f;
            }
            tone_->addSamples(laneL_.data(), laneR_.data(), frames);
            for (int i = 0; i < frames; ++i) {
                const auto ui = static_cast<size_t>(i);
                dryL_[ui] += laneL_[ui];
                dryR_[ui] += laneR_[ui];
                sendL_[ui] += laneL_[ui];
                sendR_[ui] += laneR_[ui];
            }
        }
        reverbInL = sendL_.data();
        reverbInR = sendR_.data();
    }

    const bool steady = !gainRamp_.active() && !wetRamp_.active() && !widthRamp_.active() &&
                        !motionRamp_.active() && !swapPending_;
    if (steady) {
        // Steady state: no ramps or pending swaps. When all master controls are
        // at their neutral values (and wet is unchanged) this path is exactly
        // the original dry+wet sum, so default renders stay bit-identical.
        const float wet = wetRamp_.value;
        const float gain = gainRamp_.value;
        const float width = widthRamp_.value;
        const float depth = motionRamp_.value;
        const bool runReverb = config_.reverbEnabled || wet != 0.0f;
        if (runReverb) {
            for (int i = 0; i < frames; ++i) {
                wetL_[static_cast<size_t>(i)] = 0.0f;
                wetR_[static_cast<size_t>(i)] = 0.0f;
            }
            reverb_.addSamples(reverbInL, reverbInR, wetL_.data(), wetR_.data(), frames);
        }
        if (gain == 1.0f && width == 1.0f && depth == 0.0f) {
            if (runReverb && wet != 0.0f) {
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
            return;
        }
        const double motionInc = kTwoPi * static_cast<double>(kMotionRateHz) / config_.sampleRate;
        for (int i = 0; i < frames; ++i) {
            const auto ui = static_cast<size_t>(i);
            float cL = dryL_[ui];
            float cR = dryR_[ui];
            if (runReverb && wet != 0.0f) {
                cL += wetL_[ui] * wet;
                cR += wetR_[ui] * wet;
            }
            if (width != 1.0f) {
                const float mid = 0.5f * (cL + cR);
                const float side = 0.5f * (cL - cR);
                cL = mid + width * side;
                cR = mid - width * side;
            }
            if (gain != 1.0f) {
                cL *= gain;
                cR *= gain;
            }
            if (depth != 0.0f) {
                const float mod = 1.0f - depth * (0.5f - 0.5f * static_cast<float>(std::cos(motionPhase_)));
                motionPhase_ += motionInc;
                if (motionPhase_ >= kTwoPi) {
                    motionPhase_ -= kTwoPi;
                }
                cL *= mod;
                cR *= mod;
            }
            outL[i] += cL;
            outR[i] += cR;
        }
        return;
    }

    // Transition path: per-sample ramps. Segments end at wet-ramp ends and at
    // reverb config swaps so FDN processing and output are independent of the
    // caller's buffer size.
    const double motionInc = kTwoPi * static_cast<double>(kMotionRateHz) / config_.sampleRate;
    int offset = 0;
    while (offset < frames) {
        if (swapPending_ && wetRamp_.remaining == 0 && wetRamp_.value == 0.0f) {
            reverb_.setConfig(swapConfig_, static_cast<float>(swapInSamples_) / config_.sampleRate);
            ++reverbConfigSwaps_;
            swapPending_ = false;
            wetRamp_.begin(postSwapWetTarget_, swapInSamples_);
        }
        int seg = frames - offset;
        if (wetRamp_.active()) {
            seg = std::min(seg, wetRamp_.remaining);
        }
        const bool runReverb = wetRamp_.active() || wetRamp_.value != 0.0f ||
                               wetRamp_.target != 0.0f || swapPending_ || config_.reverbEnabled;
        if (runReverb) {
            for (int i = 0; i < seg; ++i) {
                wetL_[static_cast<size_t>(i)] = 0.0f;
                wetR_[static_cast<size_t>(i)] = 0.0f;
            }
            reverb_.addSamples(reverbInL + offset, reverbInR + offset, wetL_.data(), wetR_.data(), seg);
        }
        for (int i = 0; i < seg; ++i) {
            const int idx = offset + i;
            const float wet = wetRamp_.next();
            const float gain = gainRamp_.next();
            const float width = widthRamp_.next();
            const float depth = motionRamp_.next();
            float cL = dryL_[static_cast<size_t>(idx)];
            float cR = dryR_[static_cast<size_t>(idx)];
            if (runReverb && wet != 0.0f) {
                cL += wetL_[static_cast<size_t>(i)] * wet;
                cR += wetR_[static_cast<size_t>(i)] * wet;
            }
            if (width != 1.0f) {
                const float mid = 0.5f * (cL + cR);
                const float side = 0.5f * (cL - cR);
                cL = mid + width * side;
                cR = mid - width * side;
            }
            if (gain != 1.0f) {
                cL *= gain;
                cR *= gain;
            }
            if (depth != 0.0f) {
                const float mod = 1.0f - depth * (0.5f - 0.5f * static_cast<float>(std::cos(motionPhase_)));
                motionPhase_ += motionInc;
                if (motionPhase_ >= kTwoPi) {
                    motionPhase_ -= kTwoPi;
                }
                cL *= mod;
                cR *= mod;
            }
            outL[idx] += cL;
            outR[idx] += cR;
        }
        offset += seg;
    }
}

void PrototypeEngine::renderChunk(int frames, float* outL, float* outR) {
    if (frames <= 0) {
        return;
    }
    if (!master_.enabled()) {
        renderDryWetChunk(frames, outL, outR);
        return;
    }
    // Render the dry + wet + master-control mix into scratch first, then run the
    // master chain and add the mastered audio into the caller's buffers. Audio
    // already present in the caller's buffers never enters the master chain.
    for (int i = 0; i < frames; ++i) {
        const auto ui = static_cast<size_t>(i);
        mixL_[ui] = 0.0f;
        mixR_[ui] = 0.0f;
    }
    renderDryWetChunk(frames, mixL_.data(), mixR_.data());
    master_.process(mixL_.data(), mixR_.data(), frames);
    for (int i = 0; i < frames; ++i) {
        const auto ui = static_cast<size_t>(i);
        outL[i] += mixL_[ui];
        outR[i] += mixR_[ui];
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
        return cinematicActive_ ? cinematic_->activeVoiceCount() : piano_->activeVoiceCount();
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
        return cinematicActive_ ? cinematic_->activeGhostCount() : piano_->activeGhostCount();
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
        return cinematicActive_ ? cinematic_->stealCount() : piano_->stealCount();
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
           laneMemoryBytes(kLaneMembrane) + laneMemoryBytes(kLanePluck) +
           (tone_ ? tone_->memoryBytes() : 0) + reverb_.memoryBytes() + master_.memoryBytes() +
           events_.capacity() * sizeof(Event);
}

std::size_t PrototypeEngine::laneMemoryBytes(int lane) const {
    switch (lane) {
    case kLanePiano:
        return piano_->memoryBytes() + (cinematic_ ? cinematic_->memoryBytes() : 0);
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
