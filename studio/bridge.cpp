// One WebAssembly instance per AudioWorklet. The engine needs no files or network.
// JS copies only events, patch data and stereo PCM.
#include "strata/instrument.h"

namespace {
strata::Instrument instrument;
strata::Patch parameters;
float l[2048], r[2048];
} // namespace

#define API(name) extern "C" __attribute__((export_name(#name)))
API(prepare) int prepare(double rate) {
    instrument.prepare(rate);
    return instrument.latencySamples();
}
API(left) float* left() {
    return l;
}
API(right) float* right() {
    return r;
}
API(values) float* values() {
    return parameters.values.data();
}
API(load) void load() {
    instrument.setPatch(parameters);
}
API(set) void set(int index, float value) {
    if (index < 0 || index >= strata::parameterCount)
        return;
    auto id = static_cast<strata::Param>(index);
    parameters.set(id, value);
    instrument.set(id, value);
}
API(render) void render(int n) {
    if (n > 0 && n <= 2048)
        instrument.render(l, r, n);
}
API(tempo) void tempo(double bpm) {
    instrument.setTempo(bpm);
}
API(sync) void sync(double position) {
    instrument.sync(position);
}
API(reset) void reset() {
    instrument.reset();
}
API(release) void release() {
    instrument.allNotesOff();
}
API(midi) void midi(int status, int a, int b) {
    const int channel = status & 15;
    switch (status & 240) {
    case 128:
        instrument.noteOff(channel, a, -1, b ? b / 127.f : .5f);
        break;
    case 144:
        instrument.noteOn(channel, a, b / 127.f);
        break;
    case 176:
        instrument.cc(channel, a, b);
        break;
    case 208:
        instrument.pressure(a / 127.f);
        break;
    case 224: {
        int delta = (b << 7) + a - 8192;
        instrument.bend(channel, delta / (delta < 0 ? 8192.f : 8191.f));
        break;
    }
    }
}
