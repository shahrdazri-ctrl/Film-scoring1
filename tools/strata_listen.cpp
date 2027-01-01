// Rebuild against either release. The MIDI-like performance depends only on the
// program number. Keep the program order, timing and velocities fixed for A/B.
#include "strata/instrument.h"
#include "strata_bank.h"
#include "core/wav.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
namespace {
using namespace strata;
using namespace strata::audit;
enum Kind { Key, Wheel, Pressure, Damper, Expression, Bend };
struct Event {
    int ms;
    Kind kind;
    int key, value;
};
std::vector<Event> gesture(int program, int root) {
    std::vector<Event> events;
    auto note = [&](int start, int interval, int velocity, int length) {
        events.push_back({start, Key, root+interval, velocity});
        events.push_back({start+length, Key, root+interval, 0});
    };
    auto line = [&](Kind k, int start, int end, int from, int to) {
        for (int t = start; t < end; t += 20)
            events.push_back({t,k,0,from+(to-from)*(t-start)/(end-start)});
        events.push_back({end,k,0,to});
    };
    auto swell = [&](int begin, int crest, int end) {
        line(Wheel,begin,crest,32,105);
        line(Wheel,crest,end,105,45);
        line(Pressure,begin,crest,0,83);
        line(Pressure,crest,end,83,9);
        line(Expression,begin,crest,98,123);
        line(Expression,crest,end,123,85);
    };
    if (program < 6 || (program >= 48 && program < 52)) {
        const bool pedal = program <= 2 || program == 48 || program == 49;
        if (pedal) {
            line(Damper,70,90,0,110);
            line(Damper,1900,2000,110,26);
            line(Damper,2450,2520,26,0);
        }
        note(100,0,60,960);
        note(663,7,69,1200);
        note(1150,14,75,780);
        note(1725,15,53,690);
        for (int i = 0; i < 5; ++i) note(2660+i*249,7,78,170);
        note(4090,-12,89,2050);
        note(4124,3,78,1700);
        note(4170,10,72,2290);
        note(4640,14,72,1580);
        note(5280,7,62,1180);
    } else if (program < 12) {
        swell(80,3200,6800);
        note(100,0,78,1480);
        note(1510,2,65,850);
        note(2280,7,86,1640);
        note(3840,5,76,960);
        note(4840,3,69,850);
        note(5560,-5,65,1310);
        note(5570,2,59,1270);
    } else if (program < 18) {
        note(100,0,56,530);
        note(1000,0,83,320);
        note(1540,7,91,520);
        swell(2230,4500,6560);
        note(2280,-5,79,3900);
        note(2320,2,68,4020);
        note(3220,10,71,2850);
        note(5150,7,72,1170);
    } else if (program < 30 || program == 53) {
        swell(90,3840,6680);
        note(100,0,66,6360);
        note(1320,7,71,2890);
        note(1840,14,59,2820);
        note(4280,3,62,1970);
        note(4330,10,69,2060);
    } else if (program < 42) {
        line(Wheel,50,6150,45,99);
        line(Pressure,2650,5800,0,75);
        note(100,0,81,1700);
        note(1930,7,66,410);
        note(2500,3,88,900);
        note(3700,5,69,220);
        note(4000,5,77,230);
        note(4300,5,84,210);
        note(4880,-2,88,1550);
    } else if (program == 42 || program == 44 || program == 52) {
        note(100,0,75,910);
        note(1490,7,60,430);
        note(2010,0,97,700);
        for (int i = 0; i < 12; ++i) note(3060+i*129,5,40+4*i,270);
        note(4890,-5,111,1630);
    } else {
        line(Pressure,100,4650,4,96);
        if (program == 45) line(Bend,1200,4300,0,-48);
        if (program == 46 || program == 47) {
            line(Wheel,100,4900,42,110);
            note(100,0,80,program == 46 ? 2400 : 4800);
        } else {
            note(100,0,85,2700);
            note(3650,-5,103,3050);
        }
    }
    std::stable_sort(events.begin(),events.end(),[](auto a, auto b){return a.ms < b.ms;});
    return events;
}

void perform(Instrument& instrument, Event event) {
    const int v = event.value;
    switch (event.kind) {
    case Key:
        if (v) instrument.noteOn(0,event.key,v/127.f);
        else instrument.noteOff(0,event.key);
        break;
    case Wheel: instrument.cc(0,1,v); break;
    case Expression: instrument.cc(0,11,v); break;
    case Pressure: instrument.pressure(v/127.f); break;
    case Damper: instrument.cc(0,64,v); break;
    case Bend: instrument.bend(0,v/127.f); break;
    }
}

void print(int number, const Sound& patch, const fs::path& dir, int rate) {
    Instrument inst;
    inst.prepare(rate);
    inst.setTempo(100);
    inst.setPatch(patch.patch);
    std::vector<float> l(rate*10), r(l.size());
    int pos=0;
    auto advance = [&](int ms) {
        const int end = int(std::lround(ms * .001 * rate));
        if (end < pos || end > int(l.size())) throw std::logic_error("Invalid gesture length");
        while (pos < end) {
            int n=std::min(end-pos, 257);
            inst.render(l.data()+pos, r.data()+pos, n);
            pos+=n;
        }
    };
    for (const auto& event : gesture(number,patch.root)) {
        advance(event.ms);
        perform(inst,event);
    }
    advance(10000);
    float peak = 0;
    for (size_t i=0;i<l.size();++i) {
        if (!std::isfinite(l[i]) || !std::isfinite(r[i])) throw std::runtime_error("Invalid sample");
        peak=std::max({peak,std::abs(l[i]),std::abs(r[i])});
    }
    std::string file=std::to_string(101+number).substr(1)+"-"+patch.name+".wav";
    if (peak<.00001f || !proto::writeWavFloat32((dir/file).string(),l,r,rate))
        throw std::runtime_error("Missing print for "+patch.name);
    std::cout<<number<<','<<patch.name<<','<<peak<<','<<inst.guardReductionDb()<<std::endl;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 6) {
        std::cerr << "Usage: strata_listen OUTPUT [FIRST [END [RATE [SCORING_DIR]]]]\n";
        return 2;
    }
    const int begin=argc>=3?std::stoi(argv[2]):0, end=argc>=4?std::stoi(argv[3]):audit::count;
    const int rate=argc>=5?std::stoi(argv[4]):48000;
    if (begin<0 || end>audit::count || end<=begin || rate<32000 || rate>192000) return 2;
    const fs::path patches = argc>=6 ? argv[5] : "artifacts/strata/Scoring";
    fs::create_directories(argv[1]);
    for (int i=begin;i<end;++i) print(i,sound(i,patches),argv[1],rate);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
