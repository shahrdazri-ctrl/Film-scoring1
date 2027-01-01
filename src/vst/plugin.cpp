#include "session.h"
#include "strata/instrument.h"

#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <cstring>
#include <string>

namespace strata::vst {
using namespace Steinberg;
using namespace Steinberg::Vst;

const FUID processorUid(0xDCC91494,0xA4564783,0xA690E452,0xCFA2311F);
const FUID controllerUid(0x02C79D30,0x3C50476D,0x8090F602,0x88164042);

// Hosts supply one sorted queue per parameter. Maintain a cursor into each,
// and merge with the sorted note stream without buffering the whole block.
struct Cursor {
    IParamValueQueue* queue;
    ParamID tag;
    int32 count;
    int32 next = 0;
    int32 frame = 0;
    double value = 0;

    bool advance() {
        while (next < count)
            if (queue->getPoint(next++, frame, value) == kResultTrue && std::isfinite(value))
                return true;
        return false;
    }
};

class Processor final : public AudioEffect {
    Instrument synth;
    bool prepared = false, firstBlock = true;
    float gain = 1;
    float fadeStep = .005f;
    Session active, visible;
    Mailbox<Session> toAudio, toHost;
    bool changed = false;
    std::atomic<bool> audition{false};
    static_assert(std::atomic<bool>::is_always_lock_free);
    double tempo = 100.;
    std::array<float,2> peak{}, meter{};
    int previewLeft = 0;
    int previewNote = 0;
    static constexpr int previewId = 0x7fffffff;

    void stopPreview() {
        if (previewLeft) synth.noteOff(15,previewNote,previewId);
        previewLeft = 0;
    }

    void change(ParamID tag, double value) {
        float v = static_cast<float>(std::clamp(value,0.,1.));
        if (tag == programId) {
            stopPreview();
            active.program = programIndex(v);
            active.patch = factory()[active.program].patch;
            synth.setPatch(active.patch);
            changed = true;
        } else if (tag == bypassId) {
            active.bypass = v >= .5f;
            if (active.bypass) {
                stopPreview();
                synth.allNotesOff();
            }
            changed = true;
        } else if (tag >= id(Param::Dynamics) && tag < id(Param::Count)) {
            Param p = static_cast<Param>(tag - id(Param::Dynamics));
            active.patch.set(p, v);
            // CC1 is mapped directly onto the Dynamics control for host
            // automation and UI feedback. Mirror it to the wheel source.
            if (p == Param::Dynamics) synth.setWheel(v);
            synth.set(p, active.patch[p]);
            changed = true;
        } else if (tag >= pitchBase && tag < pitchBase + 16) {
            synth.bend(tag - pitchBase, 2.f*v - 1.f);
        } else if (tag == sustainId) synth.cc(0,64,static_cast<int>(std::round(v * 127)));
        else if (tag == pressureId) synth.pressure(v);
        else if (tag == releaseId) {
            stopPreview();
            synth.allNotesOff();
        } else if (tag == panicId) {
            previewLeft = 0;
            synth.reset();
        }
    }

    void note(const Event& e) {
        if (e.busIndex != 0) return;
        if (e.type == Event::kNoteOnEvent && !active.bypass)
            synth.noteOn(e.noteOn.channel, e.noteOn.pitch, e.noteOn.velocity, e.noteOn.noteId);
        else if (e.type == Event::kNoteOffEvent)
            synth.noteOff(e.noteOff.channel, e.noteOff.pitch, e.noteOff.noteId,
                          e.noteOff.velocity > 0 ? e.noteOff.velocity : .5f);
    }

    void publishMeters(ProcessData& data) {
        if (data.numSamples<=0) return;
        if (data.outputs && data.numOutputs>0 && !peak[0] && !peak[1])
            data.outputs[0].silenceFlags = 3;
        auto* changes = data.outputParameterChanges;
        if (!changes) return;
        // Peak hold with an exponential fallback. Only the host transfers
        // readings to the controller. No UI callback on the processing thread.
        const float decay = std::exp(-data.numSamples / (.28 * processSetup.sampleRate));
        for (int ch = 0; ch < 2; ++ch) {
            float value = std::max(peak[ch],meter[ch]*decay);
            if (value < 1.e-5f) value = 0;
            if (value == meter[ch]) continue;
            int32 index{};
            const ParamID tag = meterBase+ch;
            if (auto* q = changes->addParameterData(tag,index)) {
                if (q->addPoint(data.numSamples-1,value,index) == kResultOk)
                    meter[ch] = value;
            }
        }
    }

    void render(ProcessData& data, int start, int frames) {
        auto* bus = data.outputs && data.numOutputs > 0 ? &data.outputs[0] : nullptr;
        float l[256], r[256];
        while (frames > 0) {
            int n = std::min(frames,256);
            if (previewLeft) n = std::min(n,previewLeft);
            synth.render(l,r,n);
            if (previewLeft && previewLeft == n) stopPreview();
            else if (previewLeft) previewLeft -= n;
            const float target = active.bypass ? 0.f : 1.f;
            if (gain != 1.f || target == 0.f) {
                for (int i = 0; i < n; ++i) {
                    gain += std::clamp(target - gain, -fadeStep, fadeStep);
                    l[i] *= gain;
                    r[i] *= gain;
                }
            }
            for (int i = 0; i < n; ++i) {
                peak[0] = std::max(peak[0],std::abs(l[i]));
                peak[1] = std::max(peak[1],std::abs(r[i]));
            }
            if (bus && bus->numChannels == 2) {
                if (data.symbolicSampleSize == kSample32 && bus->channelBuffers32) {
                    if (bus->channelBuffers32[0]) std::copy_n(l,n,bus->channelBuffers32[0]+start);
                    if (bus->channelBuffers32[1]) std::copy_n(r,n,bus->channelBuffers32[1]+start);
                } else if (data.symbolicSampleSize == kSample64 && bus->channelBuffers64) {
                    if (bus->channelBuffers64[0]) std::copy_n(l,n,bus->channelBuffers64[0]+start);
                    if (bus->channelBuffers64[1]) std::copy_n(r,n,bus->channelBuffers64[1]+start);
                }
            }
            start += n;
            frames -= n;
        }
    }

public:
    Processor() {
        setControllerClass(controllerUid);
        processContextRequirements.needTempo().needProjectTimeMusic().needTransportState();
    }
    static FUnknown* create(void*) { return static_cast<IAudioProcessor*>(new Processor); }

    tresult PLUGIN_API initialize(FUnknown* context) override {
        auto result = AudioEffect::initialize(context);
        if (result != kResultOk) return result;
        addEventInput(STR16("Performance"),16);
        addAudioOutput(STR16("Stereo"), SpeakerArr::kStereo);
        return kResultOk;
    }

    tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32 ins,
                                           SpeakerArrangement* out, int32 outs) override {
        return ins == 0 && outs == 1 && out && *out == SpeakerArr::kStereo
            ? kResultTrue : kResultFalse;
    }

    tresult PLUGIN_API canProcessSampleSize(int32 type) override {
        return type == kSample32 || type == kSample64 ? kResultTrue : kResultFalse;
    }

    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
        if (!(setup.sampleRate >= 32000 && setup.sampleRate <= 192000)) return kResultFalse;
        auto result = AudioEffect::setupProcessing(setup);
        if (result != kResultOk) return result;
        tempo = 100.;
        synth.prepare(setup.sampleRate);
        previewLeft = 0;
        synth.setPatch(active.patch);
        gain = active.bypass ? 0.f : 1.f;
        fadeStep = static_cast<float>(1. / (.005 * setup.sampleRate));
        prepared = firstBlock = true;
        return kResultOk;
    }

    uint32 PLUGIN_API getLatencySamples() override {
        return prepared ? static_cast<uint32>(synth.latencySamples()) : 0;
    }

    uint32 PLUGIN_API getTailSamples() override {
        // Longest layer release followed by echo feedback and room decay.
        return static_cast<uint32>(45 * (prepared ? processSetup.sampleRate : 48000.));
    }

    tresult PLUGIN_API setProcessing(TBool running) override {
        if (running) firstBlock = true;
        if (prepared && !running) {
            audition.store(false);
            previewLeft = 0;
            synth.reset();
            gain = active.bypass ? 0.f : 1.f;
        }
        return kResultOk;
    }

    tresult PLUGIN_API notify(IMessage* m) override {
        if (m && m->getMessageID() && !std::strcmp(m->getMessageID(),"strata.audition")) {
            audition.store(true, std::memory_order_release);
            return kResultOk;
        }
        return AudioEffect::notify(m);
    }

    tresult PLUGIN_API setState(IBStream* stream) override {
        if (!visible.load(stream)) return kResultFalse;
        toAudio.post(visible);
        return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream* stream) override {
        Session latest;
        if (toHost.take(latest) && latest.generation == visible.generation) visible = latest;
        return visible.save(stream) ? kResultOk : kResultFalse;
    }

    tresult PLUGIN_API process(ProcessData& data) override {
        if (!prepared || data.numSamples < 0) return kResultFalse;
        peak.fill(0);
        if (toAudio.take(active)) {
            stopPreview();
            synth.reset();
            synth.setPatch(active.patch);
        }
        if (auto* ctx = data.processContext) {
            if ((ctx->state & ProcessContext::kTempoValid) && std::isfinite(ctx->tempo)) {
                tempo = std::clamp(ctx->tempo,30.,300.);
                synth.setTempo(tempo);
            }
            if ((ctx->state & ProcessContext::kProjectTimeMusicValid) &&
                (ctx->state & ProcessContext::kPlaying)) synth.sync(ctx->projectTimeMusic);
        }
        if (data.numOutputs > 0 && data.outputs) data.outputs[0].silenceFlags = 0;
        Cursor inputs[parameterCount + 32];
        int size = 0;
        if (auto* changes = data.inputParameterChanges) {
            for (int i = 0; i < changes->getParameterCount() && size < parameterCount + 32; ++i) {
                auto* queue = changes->getParameterData(i);
                if (!queue) continue;
                Cursor c{queue, queue->getParameterId(), queue->getPointCount()};
                if (!c.advance()) continue;
                inputs[size++] = c;
                // A program change is the base. Override it with any parameter
                // edits at the very same sample, independently of queue order.
                if (c.tag == programId) std::swap(inputs[0],inputs[size-1]);
            }
        }

        auto* list = data.inputEvents;
        const int notes = list ? list->getEventCount() : 0;
        int next = 0;
        Event event{};
        auto advance = [&] {
            while (next < notes)
                if (list->getEvent(next++,event) == kResultTrue) return true;
            return false;
        };
        bool queued = advance();
        int frame = 0;
        for (;;) {
            int end = data.numSamples;
            for (int i = 0; i < size; ++i) {
                auto& c = inputs[i];
                while (c.queue && c.frame <= frame) {
                    change(c.tag,c.value);
                    if (!c.advance()) c.queue = nullptr;
                }
                if (c.queue) end = std::min(end,c.frame);
            }
            if (frame == 0 && data.numSamples > 0 &&
                audition.exchange(false,std::memory_order_acq_rel) && !active.bypass) {
                if (previewLeft) stopPreview();
                else {
                    // Let tempo-locked lifts reach their pitch before release.
                    const auto& p = active.patch;
                    double seconds = 1.8;
                    if (p[Param::Synth] > 0 && p[Param::Sweep] > .55f)
                        seconds = std::max(seconds, .15 + std::exp2(4 * p[Param::Length]) * 60. / tempo);
                    previewNote = factory()[active.program].root;
                    previewLeft = static_cast<int>(processSetup.sampleRate * seconds);
                    synth.noteOn(15, previewNote, .8f, previewId);
                }
            }
            while (queued && event.sampleOffset <= frame) {
                note(event);
                queued = advance();
            }
            if (frame == data.numSamples) break;
            if (queued) end = std::min(end,event.sampleOffset);
            if (firstBlock) {
                gain = active.bypass ? 0.f : 1.f;
                firstBlock = false;
            }
            render(data,frame,end-frame);
            frame = end;
        }
        publishMeters(data);
        if (changed) {
            toHost.post(active);
            changed = false;
        }
        return kResultOk;
    }
};

class Controller final : public EditControllerEx1, public IMidiMapping {
    void reflect(const Patch& patch) {
        for (int i = 0; i < parameterCount; ++i)
            EditControllerEx1::setParamNormalized(id(static_cast<Param>(i)),patch.values[i]);
    }

public:
    static FUnknown* create(void*) { return static_cast<IEditController*>(new Controller); }
    OBJ_METHODS(Controller, EditControllerEx1)
    DEFINE_INTERFACES
        DEF_INTERFACE(IMidiMapping)
    END_DEFINE_INTERFACES(EditControllerEx1)
    REFCOUNT_METHODS(EditControllerEx1)

    tresult PLUGIN_API initialize(FUnknown* context) override {
        const auto result = EditControllerEx1::initialize(context);
        if (result != kResultOk) return result;
        addUnit(new Unit(STR16("Root"), kRootUnitId, kNoParentUnitId, programId));
        auto* bank = new ProgramList(STR16("Strata"),programId,kRootUnitId);
        addProgramList(bank);
        for (const auto& preset : factory())
            bank->addProgram(Vst::StringConvert::convert(std::string(preset.name)).c_str());
        auto* selector = bank->getParameter();
        selector->getInfo().flags &= ~ParameterInfo::kCanAutomate;
        parameters.addParameter(selector);
        parameters.addParameter(STR16("Bypass"),nullptr,1,0,
                                ParameterInfo::kCanAutomate | ParameterInfo::kIsBypass,bypassId);

        for (int i = 0; i < parameterCount; ++i) {
            const auto p = static_cast<Param>(i);
            const auto& d = strata::info(p);
            std::string text = std::string(d.group) + " / " + d.name;
            auto title = Vst::StringConvert::convert(text);
            auto name = Vst::StringConvert::convert(std::string(d.name));
            const double initial = factory().front().patch[p];
            if (d.steps()) {
                auto* list = new StringListParameter(title.c_str(),id(p),nullptr,
                    ParameterInfo::kCanAutomate | ParameterInfo::kIsList,kRootUnitId,name.c_str());
                for (int n = 0; n <= d.steps(); ++n) {
                    auto item = Vst::StringConvert::convert(std::string(d.choice(n)));
                    list->appendString(item.c_str());
                }
                list->getInfo().defaultNormalizedValue = initial;
                list->setNormalized(initial);
                parameters.addParameter(list);
            } else {
                const bool bipolar = p == Param::DepthA || p == Param::DepthB ||
                                      p == Param::Pan || p == Param::Sweep || (p >= Param::Step1 && p <= Param::Step16);
                const double low = bipolar ? -100. : 0.;
                auto* value = new RangeParameter(title.c_str(),id(p),STR16("%"),
                    low,100.,low + initial * (100.-low),0,ParameterInfo::kCanAutomate,
                    kRootUnitId,name.c_str());
                value->setPrecision(1);
                parameters.addParameter(value);
            }
        }
        constexpr int meterFlags = ParameterInfo::kIsReadOnly | ParameterInfo::kIsHidden;
        parameters.addParameter(STR16("Peak L"),nullptr,0,0,meterFlags,meterBase);
        parameters.addParameter(STR16("Peak R"),nullptr,0,0,meterFlags,meterBase+1);
        parameters.addParameter(STR16("Sustain"),nullptr,0,0,ParameterInfo::kCanAutomate,sustainId);
        parameters.addParameter(STR16("Pressure"),nullptr,0,0,ParameterInfo::kCanAutomate,pressureId);
        parameters.addParameter(STR16("All notes off"),nullptr,1,0,ParameterInfo::kIsHidden,releaseId);
        parameters.addParameter(STR16("All sound off"),nullptr,1,0,ParameterInfo::kIsHidden,panicId);
        for (int c = 0; c < 16; ++c) {
            auto name = Vst::StringConvert::convert("Pitch bend Ch " + std::to_string(c+1));
            parameters.addParameter(new RangeParameter(name.c_str(),pitchBase+c,STR16("%"),-100.,100.,0.));
        }
        return kResultOk;
    }

    tresult PLUGIN_API getUnitByBus(MediaType type, BusDirection dir, int32 bus,
                                    int32 channel, UnitID& unit) override {
        if (type != kEvent || dir != kInput || bus != 0 || channel < 0 || channel >= 16)
            return kResultFalse;
        unit = kRootUnitId;
        return kResultTrue;
    }

    tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16 channel, CtrlNumber cc,
                                                   ParamID& tag) override {
        if (bus != 0 || channel < 0 || channel >= 16) return kResultFalse;
        switch (cc) {
            case 1: tag = id(Param::Dynamics); break;
            case 11: tag = id(Param::Expression); break;
            case 64: tag = sustainId; break;
            case 69: tag = id(Param::Freeze); break;
            case 74: tag = id(Param::Timbre); break;
            case 91: tag = id(Param::Space); break;
            case 120: tag = panicId; break;
            case 123: tag = releaseId; break;
            case kAfterTouch: tag = pressureId; break;
            case kPitchBend: tag = pitchBase + channel; break;
            default: return kResultFalse;
        }
        return kResultTrue;
    }

    tresult PLUGIN_API getParamValueByString(ParamID tag, TChar* text, ParamValue& value) override {
        if (text && (tag == bypassId || tag == releaseId || tag == panicId)) {
            const auto label = Vst::StringConvert::convert(text);
            if (label == "Off" || label == "On") {
                value = label == "On";
                return kResultOk;
            }
        }
        return EditControllerEx1::getParamValueByString(tag,text,value);
    }

    tresult PLUGIN_API setComponentState(IBStream* stream) override {
        Session state;
        if (!state.load(stream)) return kResultFalse;
        EditControllerEx1::setParamNormalized(programId, programValue(state.program));
        EditControllerEx1::setParamNormalized(bypassId, state.bypass);
        reflect(state.patch);
        return kResultOk;
    }

    tresult PLUGIN_API setParamNormalized(ParamID tag, ParamValue value) override {
        if (!std::isfinite(value)) return kInvalidArgument;
        value = std::clamp(value,0.,1.);
        if (tag == programId) value = programValue(programIndex(value));
        if (tag >= id(Param::Dynamics) && tag < id(Param::Count)) {
            const int steps = strata::parameters[tag-id(Param::Dynamics)].steps();
            if (steps) value = std::round(value*steps)/steps;
        }
        auto result = EditControllerEx1::setParamNormalized(tag,value);
        if (result == kResultOk && tag == programId) {
            reflect(factory()[programIndex(value)].patch);
            if (componentHandler) componentHandler->restartComponent(kParamValuesChanged);
        }
        return result;
    }

#ifdef STRATA_EDITOR
    IPlugView* PLUGIN_API createView(FIDString name) override {
        return name && !std::strcmp(name,ViewType::kEditor) ? makeEditor(*this) : nullptr;
    }
#endif
};
} // namespace strata::vst

using namespace Steinberg;
using namespace Steinberg::Vst;
BEGIN_FACTORY_DEF("Film Scoring", "https://github.com/shahrdazri-ctrl/Film-scoring1", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(strata::vst::processorUid), PClassInfo::kManyInstances,
           kVstAudioEffectClass, "Strata", Vst::kDistributable, "Instrument|Synth",
           STRATA_VERSION, kVstVersionString, strata::vst::Processor::create)
DEF_CLASS2(INLINE_UID_FROM_FUID(strata::vst::controllerUid), PClassInfo::kManyInstances,
           kVstComponentControllerClass, "Strata Controller", 0, "",
           STRATA_VERSION, kVstVersionString, strata::vst::Controller::create)
END_FACTORY
