// Load the built VST3 package. No processor or editor implementations are
// linked into this executable. Compare its output with direct engine calls.
#include "session.h"
#include "strata_bank.h"
#include "strata/instrument.h"

#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/vstpresetfile.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace strata::vst;
using P = strata::Param;

int checks = 0;

void check(bool condition, const char* label) {
    if (!condition) throw std::runtime_error(label);
    ++checks;
}

template<class Sample>
void exercise(IComponent& component, IEditController& controller, int rate,
              const FUID& classId, const char* scoring = nullptr, const char* output = nullptr) {
    FUnknownPtr<IAudioProcessor> processor(&component);
    FUnknownPtr<IMidiMapping> mapping(&controller);
    check(processor && mapping,"audio processor and MIDI mapping");
    constexpr int frames = 16384;
    constexpr int bits = sizeof(Sample)==4 ? kSample32 : kSample64;
    ProcessSetup setup{kRealtime,bits,frames,static_cast<double>(rate)};
    check(processor->setupProcessing(setup) == kResultOk,"prepare");
    check(processor->getLatencySamples() == std::lround(rate * .002),"latency");
    check(component.setActive(true) == kResultOk,"activate");
    check(processor->setProcessing(true) == kResultOk,"running");

    ProcessContext context{};
    context.state = ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid |
                    ProcessContext::kPlaying;
    context.tempo = 137;
    context.projectTimeMusic = 7.25;
    context.sampleRate = rate;
    std::vector<Sample> left(frames), right(frames);
    Sample* channels[] = {left.data(),right.data()};
    AudioBusBuffers bus{};
    bus.numChannels = 2;
    if constexpr (sizeof(Sample) == 4) bus.channelBuffers32 = channels;
    else bus.channelBuffers64 = channels;
    ProcessData data;
    data.numSamples = frames;
    data.symbolicSampleSize = bits;
    data.numOutputs = 1;
    data.outputs = &bus;
    data.processContext = &context;

    ParameterChanges readings(2);
    data.outputParameterChanges = &readings;
    ParameterChanges edits(24);
    data.inputParameterChanges = &edits;
    auto point = [&](ParamID tag, int frame, double value) {
        int32 index{};
        auto* queue = edits.addParameterData(tag,index);
        check(queue && queue->addPoint(frame,value,index) == kResultOk, "parameter point");
    };
    auto midi = [&](CtrlNumber number, int frame, double value) {
        ParamID tag{};
        check(mapping->getMidiControllerAssignment(0,3,number,tag) == kResultOk,"controller assignment");
        point(tag,frame,value);
    };

    // The program queue deliberately arrives after the same-frame overrides.
    const int program = lastProgram()/2;
    auto patch = strata::factory()[program].patch;
    auto adjust = [&](P p, float value) {
        point(id(p),0,value);
        patch.set(p,value);
    };
    adjust(P::Piano,.62f);
    adjust(P::Friction,.52f);
    adjust(P::Early,.36f);
    adjust(P::Section,.33f);
    adjust(P::Synth,.6f);
    adjust(P::Pulse,.9f);
    adjust(P::Bow,.03f);
    adjust(P::Rise,.015f);
    adjust(P::Sweep,.5f);
    adjust(P::Reverb,.25f);
    adjust(P::GrainMix,.56f);
    adjust(P::GrainLength,.14f);
    adjust(P::Scatter,.1f);
    adjust(P::Interval,1.f);
    point(programId,0,programValue(program));
    midi(64,192,.99);
    midi(1,581,.8);
    midi(kPitchBend,889,.25);
    midi(11,1033,.48);
    midi(74,1285,.75);
    midi(91,3603,.21);
    midi(kAfterTouch,4074,.3);
    midi(64,7211,.25);
    midi(69,8012,1.);
    midi(11,10004,.97);
    EventList notes;
    data.inputEvents = &notes;
    auto event = [&](int frame, int noteId, float velocity) {
        Event e{};
        e.sampleOffset = frame;
        if (velocity > 0) {
            e.type = Event::kNoteOnEvent;
            e.noteOn.channel = 3;
            e.noteOn.pitch = 54;
            e.noteOn.noteId = noteId;
            e.noteOn.velocity = velocity;
        } else {
            e.type = Event::kNoteOffEvent;
            e.noteOff.channel = 3;
            e.noteOff.pitch = 54;
            e.noteOff.noteId = noteId;
        }
        check(notes.addEvent(e) == kResultOk,"event");
    };
    event(371,44,.8f);
    event(1201,46,.45f);
    event(6253,46,0);
    event(11201,44,0);
    check(processor->process(data) == kResultOk,"host render");

    check(readings.getParameterCount() == 2,"left and right meter readings");
    for (int ch=0;ch<2;++ch) {
        int32 frame = -1;
        ParamValue reading = 0;
        auto* queue = readings.getParameterData(ch);
        check(queue->getParameterId()==meterBase+ch &&
              queue->getPoint(0,frame,reading)==kResultTrue && frame==frames-1,"meter address and sample");
        double maximum = 0;
        for (int i=0;i<frames;++i) maximum = std::max(maximum,std::abs(double(channels[ch][i])));
        check(std::abs(maximum-reading)<1.e-7,"meter reads post-bypass sample peak");
    }
    data.outputParameterChanges = nullptr;
    strata::Instrument ref;
    ref.prepare(rate);
    ref.setPatch(patch);
    ref.setTempo(context.tempo);
    ref.sync(context.projectTimeMusic);
    std::vector<float> l(frames),r(frames);
    int pos = 0;
    auto until = [&](int target) {
        ref.render(l.data()+pos,r.data()+pos,target-pos);
        pos = target;
    };
    // A continuous sustain value of .99 maps to MIDI 126. The
    // sympathetic string bank responds to depth even above half pedal.
    until(192); ref.cc(0,64,126);
    until(371); ref.noteOn(3,54,.8f,44);
    until(581); ref.setWheel(.8f); ref.set(P::Dynamics,.8f);
    until(889); ref.bend(3,-.5f);
    until(1033); ref.set(P::Expression,.48f);
    until(1201); ref.noteOn(3,54,.45f,46);
    until(1285); ref.set(P::Timbre,.75f);
    until(3603); ref.set(P::Space,.21f);
    until(4074); ref.pressure(.3f);
    until(6253); ref.noteOff(3,54,46);
    until(7211); ref.cc(0,64,32);
    until(8012); ref.cc(0,69,127);
    until(10004); ref.set(P::Expression,.97f);
    until(11201); ref.noteOff(3,54,44);
    until(frames);
    check(*std::max_element(left.begin(),left.end()) > .01,"audible");
    check(std::equal(l.begin(),l.end(),left.begin()) && std::equal(r.begin(),r.end(),right.begin()),
          "sample-accurate MIDI, tempo and automation");

    MemoryStream snapshot;
    check(component.getState(&snapshot) == kResultOk, "capture");
    notes.clear();
    edits.clearQueue();
    point(programId,0,0);
    point(bypassId,0,1);
    check(processor->process(data) == kResultOk,"bypass");
    check(std::all_of(left.begin()+frames/2,left.end(),[](auto v){return v==0;}),"bypass silence");

    snapshot.seek(0,IBStream::kIBSeekSet,nullptr);
    check(component.setState(&snapshot) == kResultOk,"restore");
    snapshot.seek(0,IBStream::kIBSeekSet,nullptr);
    check(controller.setComponentState(&snapshot) == kResultOk,"controller restore");
    for (int i=0; i<strata::parameterCount; ++i)
        check(std::abs(controller.getParamNormalized(id(static_cast<P>(i))) -
            ref.patch().values[i]) < 1.e-6,"restored controller value");
    check(programIndex(controller.getParamNormalized(programId))==program,"program recall");
    MemoryStream truncated(snapshot.getData(),snapshot.getSize()-1);
    check(component.setState(&truncated) != kResultOk,"truncated state rejected");
    MemoryStream actual;
    check(component.getState(&actual)==kResultOk && actual.getSize()==snapshot.getSize() &&
          std::equal(actual.getData(),actual.getData()+actual.getSize(),snapshot.getData()),
          "immediate save after restore preserves edits");
    check(processor->setProcessing(false)==kResultOk && processor->setProcessing(true)==kResultOk,"restart");
    edits.clearQueue();
    event(0,28,.86f);
    check(processor->process(data)==kResultOk,"process restored state");
    ref.reset();
    ref.sync(context.projectTimeMusic);
    ref.noteOn(3,54,.86f,28);
    ref.render(l.data(),r.data(),frames);
    check(std::equal(l.begin(),l.end(),left.begin()) && std::equal(r.begin(),r.end(),right.begin()),
          "restored audio matches engine");
    processor->setProcessing(false);
    // Version 1 used the same little-endian header followed by 96 floats.
    constexpr int headerSize = 5 * 4;
    MemoryStream legacy(snapshot.getData(), headerSize + 4 * strata::legacyCount);
    legacy.getData()[4] = 1;
    legacy.getData()[16] = static_cast<char>(strata::legacyCount);
    check(component.setState(&legacy) == kResultOk, "legacy processor state");
    legacy.seek(0,IBStream::kIBSeekSet,nullptr);
    check(controller.setComponentState(&legacy) == kResultOk, "legacy controller state");
    for (int i = 0; i < strata::parameterCount; ++i) {
        const auto expected = i < strata::legacyCount ? ref.patch().values[i] : strata::parameters[i].initial;
        check(std::abs(controller.getParamNormalized(id(static_cast<P>(i))) - expected) < 1.e-6,
              "legacy controls and default extension");
    }
    // A host with a generic editor can load a component preset even when
    // the plug-in's graphical .strata import button is unavailable.
    if (scoring) {
        for (int i = static_cast<int>(strata::factory().size()); i < strata::audit::count; ++i) {
            const auto sound = strata::audit::sound(i, scoring);
            Session session;
            session.patch = sound.patch;
            MemoryStream state, file;
            check(session.save(&state), "serialize scoring patch");
            PresetFile writer(&file);
            writer.setClassID(classId);
            check(writer.writeHeader() &&
                  writer.writeChunk(state.getData(), static_cast<int32>(state.getSize())) &&
                  writer.writeChunkList(), "write VST3 preset");
            file.seek(0, IBStream::kIBSeekSet, nullptr);
            check(PresetFile::loadPreset(&file, classId, &component, &controller), "import VST3 preset");
            for (int k = 0; k < strata::parameterCount; ++k) {
                const auto v = controller.getParamNormalized(id(static_cast<P>(k)));
                check(std::abs(v - sound.patch.values[k]) < 1.e-6, "scoring preset parameters");
            }

            notes.clear();
            event(0, 32, .77f);
            check(processor->setProcessing(true) == kResultOk, "start scoring preset");
            check(processor->process(data) == kResultOk, "play scoring preset");
            processor->setProcessing(false);
            ref.reset();
            ref.setPatch(sound.patch);
            ref.sync(context.projectTimeMusic);
            ref.noteOn(3, 54, .77f, 32);
            ref.render(l.data(), r.data(), frames);
            check(*std::max_element(l.begin(), l.end()) > .001f &&
                  std::equal(l.begin(), l.end(), left.begin()) &&
                  std::equal(r.begin(), r.end(), right.begin()), "preset audio matches .strata");

            if (output) {
                const auto path = std::filesystem::path(output) / (sound.name + ".vstpreset");
                std::ofstream out(path, std::ios::binary);
                out.write(file.getData(), file.getSize());
                out.close();
                check(out.good(), "write preset file");
            }
        }
    }
    component.setActive(false);
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 4) {
        std::fprintf(stderr, "Usage: strata_vst_tests BUNDLE [SCORING_DIR [EXPORT_DIR]]\n");
        return 2;
    }
    try {
        std::string reason;
        HostApplication host;
        PluginContextFactory::instance().setPluginContext(&host);
        auto module = VST3::Hosting::Module::create(argv[1],reason);
        if (!module) throw std::runtime_error(reason);
        const auto& factory = module->getFactory();
        factory.setHostContext(&host);
        bool ran = false;
        for (const auto& cls : factory.classInfos()) {
            if (cls.category() != kVstAudioEffectClass) continue;
            PlugProvider provider(factory,cls);
            check(provider.initialize(),"plugin initialization");
            auto component = provider.getComponentPtr();
            auto controller = provider.getControllerPtr();
            check(component && controller,"component and controller");
            const auto classId = FUID::fromTUID(cls.ID().data());
            exercise<float>(*component, *controller, 44100, classId, argc > 2 ? argv[2] : nullptr,
                            argc > 3 ? argv[3] : nullptr);
            exercise<double>(*component, *controller, 96000, classId);
            ran = true;
        }
        check(ran,"found instrument");
        PluginContextFactory::instance().setPluginContext(nullptr);
        std::printf("VST3 host: %d checks passed\n",checks);
    } catch (const std::exception& e) {
        std::fprintf(stderr,"VST3 host test failed: %s\n",e.what());
        return 1;
    }
    return 0;
}
