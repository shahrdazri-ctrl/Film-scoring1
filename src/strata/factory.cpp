#include "strata/patch.h"

#include <cstdlib>
#include <initializer_list>

namespace strata {
namespace {
using enum Param;

// Author with the same discrete labels the performer sees. A typo or
// out-of-range value makes the constexpr factory table fail compilation.
constexpr float choice(Param id, std::string_view label) {
    const auto& menu = info(id);
    const int steps = menu.steps();
    for (int i = 0; i <= steps && steps; ++i)
        if (label == menu.choice(i)) return static_cast<float>(i) / steps;
    std::abort();
}

struct Setting {
    Param id;
    float value;
    constexpr Setting(Param p, double amount) : id(p), value(static_cast<float>(amount)) {
        if (!(amount >= 0 && amount <= 1) || info(p).steps()) std::abort();
    }
    constexpr Setting(Param p, std::string_view label) : id(p), value(choice(p, label)) {}
};

struct Route {
    std::string_view source, target;
    double depth; // bipolar, -1..1
    std::string_view period = "1/4";
};

constexpr Preset sound(const char* name, const char* role, int root, const char* description,
                       double level, std::initializer_list<Setting> settings,
                       Route a = {"Sine","Cutoff",0,"1 bar"},
                       Route b = {"Pressure","Timbre",.2},
                       std::initializer_list<int> steps = {}) {
    Patch p;
    // Every layer is opt-in. The edit buffer's default piano and strings
    // must never leak into a solo patch.
    p[Piano] = p[Section] = 0;
    p[Master] = Setting{Master, level}.value;
    for (auto s : settings) p[s.id] = s.value;
    auto route = [&](Route r, Param source, Param target, Param depth, Param period) {
        p[source] = choice(source, r.source);
        p[target] = choice(target, r.target);
        p[depth] = Setting{depth, .5 + .5 * r.depth}.value;
        p[period] = choice(period, r.period);
    };
    route(a,SourceA,TargetA,DepthA,SpeedA);
    route(b,SourceB,TargetB,DepthB,SpeedB);
    if (steps.size() && steps.size() != 16) std::abort();
    int i = static_cast<int>(Step1);
    for (int value : steps) {
        if (value < 0 || value > 100) std::abort();
        p.values[i++] = value / 100.f;
    }
    return {name, role, description, root, p};
}

// Append only. Program order must survive session recall and MIDI mappings.
constexpr Preset bank[] = {
    sound("Glass Meridian", "Keys", 50,
          "Felt and glass bloom into bowed voices. Hold an open chord and ride the wheel.",
          .72, {{Material,"Glass"},{Friction,.28},{Piano,.84},{Mallet,.078},{Section,.39},{Felt,.8},{Sympathy,.76},
          {Hardness,.28},{Strike,.69},{Ring,.64},{Variation,.35},{Strings,.79},{Choir,.48},
          {Vowel,.47},{Spread,.62},{Vibrato,.32},{Bow,.48},{Tail,.61},{Width,.65},
          {Air,.4},{Weight,.55},{Reverb,.42},{Predelay,.36},{Decay,.63},{Size,.72},
          {Absorb,.42},{Echo,.085},{Division,"1/8 dotted"},{Curve,.42}},
          {"Sine","Vowel",.24,"2 bars"},{"Pressure","Vibrato",.38}),

    sound("Blackwood Felt", "Keys", 57,
          "Muted hammer and close soundboard. Pedal down to hear the other strings answer.",
          .72, {{Piano,.97},{Felt,.94},{Sympathy,.89},{Timbre,.39},{Air,.29},
          {Motion,.19},{Width,.43},{Weight,.56},{Variation,.46},{Ring,.45},{Curve,.55},
          {Reverb,.32},{Space,.51},{Size,.24},{Predelay,.084},{Absorb,.56},{Decay,.4}},
          {"Velocity","Timbre",.14}),

    sound("Wire Lanterns", "Keys", 55,
          "Hard hammers over a bright pluck. Leave room for dotted echoes.",
          .708, {{Touch,"Nail"},{Piano,.79},{Pluck,.29},{Felt,.32},{Pick,.21},{Damping,.37},
          {Sympathy,.26},{Ring,.57},{Air,.57},{Weight,.41},{Timbre,.57},{Width,.64},
          {Echo,.34},{Feedback,.56},{Division,"1/8 dotted"},{Reverb,.26},{Decay,.51}},
          {"Triangle","Pan",.1,"2 bars"},{"Pressure","Echo",.25}),

    sound("Bone Marimba", "Keys", 55,
          "A soft bar with a woody knock. Alternate velocities to change the strike.",
          .66, {{Material,"Rosewood"},{Roll,"Alternating"},{Mallet,.69},{Hardness,.34},{Strike,.69},{Variation,.61},
          {Timbre,.38},{Ring,.29},{Air,.4},{Curve,.48},{Width,.53},{Weight,.62},
          {Reverb,.2},{Size,.27},{Predelay,.1},{Decay,.28},{Absorb,.63}},
          {"Velocity","Timbre",.21}),

    sound("Salt Harp", "Keys", 62,
          "Bare plucked wire. Roll chords slowly and let the high room ring.",
          .82, {{Pluck,.96},{Damping,.55},{Pick,.51},{Ring,.85},{Variation,.38},
          {Timbre,.51},{Air,.32},{Weight,.54},{Curve,.4},{Width,.47},{Pan,.46},
          {Reverb,.33},{Size,.76},{Decay,.69},{Predelay,.21},{Absorb,.23}},
          {"Velocity","Air",.33}),

    sound("Tin Constellation", "Keys", 60,
          "An octave-high music box. Short runs scatter into a long silver trail.",
          .88, {{Mallet,.32},{Pluck,.45},{Synth,.135},{BodyOctave,"+1"},{SynthOctave,"+1"},
          {Edge,.98},{Sub,0},{Unison,.1},{Rise,.015},{Fall,.12},{Sweep,.5},{Length,.48},
          {Hardness,.76},{Strike,.36},{Damping,.49},{Pick,.28},{Variation,.56},{Ring,.64},
          {Width,.69},{Weight,.36},{Air,.36},{Echo,.29},{Division,"1/4"},{Feedback,.53},
          {Reverb,.45},{Absorb,.26},{Size,.57},{Decay,.72},{Cutoff,.9},{Curve,.42}},
          {"Hold","Pan",.21,"1/8"}),

    sound("First Desks", "Strings", 55,
          "Close chamber strings. Lean on pressure for more vibrato at phrase endings.",
          .62, {{Section,.95},{Bow,.2},{Tail,.33},{Spread,.29},{Vibrato,.24},
          {Air,.37},{Timbre,.51},{Motion,.31},{Width,.56},{Reverb,.23},{Size,.39},
          {Decay,.44},{Predelay,.19},{Curve,.46}},
          {"Pressure","Vibrato",.52},{"Wheel","Air",.17}),

    sound("Velvet Arc", "Strings", 48,
          "Wide muted bows rise slowly. Overlap notes and open the dynamics into the cut.",
          .67, {{Section,.92},{Bow,.54},{Tail,.66},{Spread,.79},{Vibrato,.44},
          {Air,.24},{Timbre,.3},{Motion,.4},{Weight,.57},{Width,.67},{Dynamics,.43},
          {Cutoff,.83},{Reverb,.43},{Decay,.64},{Absorb,.63},{Size,.77},{Predelay,.51}},
          {"Wheel","Cutoff",.16},{"Pressure","Motion",.22}),

    sound("Cinder Tremolo", "Strings", 62,
          "Uneven retakes on a high desk. Pull Motion down to settle the bow.",
          .75, {{Section,.9},{Bow,.16},{Tail,.34},{Spread,.68},{Vibrato,.36},
          {Motion,.97},{Width,.69},{Timbre,.58},{Weight,.41},{Air,.63},{Curve,.4},
          {Reverb,.34},{Predelay,.11},{Decay,.48},{Absorb,.35}},
          {"Triangle","Air",.18,"1 bar"},{"Pressure","Timbre",.23}),

    sound("Threadbare", "Strings", 50,
          "A picked onset and short bow. Play detached eighths for a chamber ostinato.",
          .765, {{Legato,"Ensemble"},{Glide,0.15},{Section,.55},{Pluck,.68},{Bow,.12},{Tail,.12},{Spread,.49},
          {Vibrato,.11},{Pick,.56},{Damping,.73},{Ring,.31},{Variation,.5},{Motion,.26},
          {Reverb,.16},{Size,.28},{Decay,.36},{Predelay,.08},{Absorb,.66}},
          {"Velocity","Air",.17}),

    sound("Rope Bridge", "Strings", 43,
          "Heavy low strings with a grain of brass. Hold fifths and shape the downbeat.",
          .65, {{Section,.88},{Brass,.25},{Bow,.095},{Tail,.29},{Spread,.66},
          {Vibrato,.23},{Motion,.59},{Air,.55},{Weight,.63},{Timbre,.54},{Width,.59},
          {Reverb,.29},{Size,.68},{Decay,.45},{Drive,.07},{Predelay,.32}},
          {"Wheel","Timbre",.21},{"Pressure","Drive",.16}),

    sound("North Window", "Strings", 55,
          "A fingered line under high harmonics. Add pressure to widen the horizon.",
          .67, {{Piano,.28},{Section,.83},{Synth,.14},{Felt,.89},{Ring,.66},
          {SectionOctave,"+1"},{Rise,.45},{Fall,.52},{Edge,.68},{Sub,.12},{Unison,.62},
          {Bow,.44},{Tail,.72},{Spread,.58},{Vibrato,.53},{Air,.31},{Timbre,.4},
          {Width,.55},{Reverb,.49},{Size,.86},{Decay,.71},{Absorb,.52},{Predelay,.27}},
          {"Sine","Vibrato",.19,"2 bars"},{"Pressure","Width",.33}),

    sound("Distant Signal", "Brass", 50,
          "Rounded horns from the back wall. Open the filter with the wheel.",
          .71, {{Section,.92},{Strings,0},{Brass,1},{Spread,.59},{Bow,.35},{Tail,.52},
          {Timbre,.38},{Air,.28},{Motion,.31},{Vibrato,.2},{Cutoff,.72},{Reverb,.58},
          {Size,.83},{Predelay,.59},{Absorb,.53},{Decay,.65},{Width,.61}},
          {"Wheel","Cutoff",.24},{"Pressure","Timbre",.18}),

    sound("Copper Tongue", "Brass", 55,
          "A dry, quick lip attack. Repeat short notes or let the pitch settle.",
          .66, {{Section,.81},{Strings,0},{Brass,1},{Spread,.23},{Bow,.06},{Tail,.19},
          {Air,.65},{Motion,.29},{Vibrato,.26},{Timbre,.65},{Dynamics,.58},{Weight,.47},
          {Reverb,.19},{Size,.34},{Decay,.29},{Predelay,.11},{Curve,.53}},
          {"Velocity","Timbre",.15},{"Pressure","Vibrato",.44}),

    sound("Vaulted Stone", "Brass", 46,
          "Brass and low vowels in a tall hall. Swell into widely spaced chords.",
          .67, {{Section,.9},{Strings,.17},{Brass,.88},{Choir,.42},{Vowel,.57},
          {Bow,.47},{Tail,.56},{Vibrato,.25},{Spread,.74},{Timbre,.48},{Width,.65},
          {Weight,.59},{Reverb,.48},{Size,.83},{Predelay,.39},{Decay,.69},{Absorb,.36}},
          {"Wheel","Vowel",.39},{"Pressure","Air",.26}),

    sound("Steel Horizon", "Brass", 38,
          "Low horn mass with an octave shadow. Strike once and push into saturation.",
          .62, {{Section,.85},{Strings,.13},{Brass,1},{Bow,.24},{Tail,.55},{Spread,.81},
          {Synth,.49},{SynthOctave,"-1"},{Sub,.17},{Unison,.72},{Edge,.48},{Sweep,.41},
          {Length,.47},{Rise,.12},{Fall,.55},{Timbre,.57},{Weight,.61},{Air,.38},
          {Motion,.52},{Reverb,.35},{Size,.75},{Decay,.62},{Drive,.18},{Width,.66}},
          {"Pressure","Drive",.28},{"Wheel","Edge",.26}),

    sound("Alarm Buoys", "Brass", 48,
          "Brass stabs and gated oscillators. Let the late echoes cross the beat.",
          .74, {{Section,.53},{Strings,0},{Brass,.88},{Spread,.46},{Bow,.16},{Tail,.29},
          {Synth,.67},{Pulse,.93},{Rate,"1/4 dotted"},{Edge,.14},{Unison,.46},{Sub,.12},
          {Focus,.43},{Rise,.12},{Fall,.31},{Motion,.63},{Timbre,.63},{Cutoff,.77},{Echo,.34},
          {Division,"1/4"},{Feedback,.49},{Reverb,.28},{Decay,.46},{Width,.64}},
          {"Steps","Cutoff",.23,"1/8"},{"Pressure","Echo",.25},
          {100,70,22,83,53,9,97,42,36,90,62,11,100,42,68,15}),

    sound("High Pass", "Brass", 60,
          "A bright crest of strings and horns. Gradually brighten the attack with CC1.",
          .65, {{Section,.91},{Strings,.46},{Brass,.82},{Spread,.7},{Bow,.28},{Tail,.4},
          {Motion,.44},{Timbre,.6},{Air,.42},{Vibrato,.29},{Width,.67},{Weight,.44},
          {Dynamics,.59},{Reverb,.37},{Size,.67},{Predelay,.33},{Absorb,.29},{Decay,.52}},
          {"Wheel","Timbre",.29},{"Pressure","Vibrato",.28}),

    sound("Chapel Hum", "Voices", 50,
          "Close-mouthed singers in a small room. Use pressure to open the vowel.",
          .62, {{Section,.95},{Strings,0},{Choir,1},{Vowel,.04},{Vibrato,.19},{Spread,.34},
          {Bow,.27},{Tail,.41},{Motion,.27},{Weight,.58},{Timbre,.4},{Air,.48},{Width,.55},
          {Size,.32},{Decay,.36},{Reverb,.28},{Absorb,.61},{Predelay,.08}},
          {"Pressure","Vowel",.53},{"Sine","Air",.11,"2 bars"}),

    sound("Night Choir", "Voices", 57,
          "Breathy oo vowels, a wide arc and a long release. Let high notes overlap.",
          .69, {{Section,.91},{Strings,0},{Choir,1},{Vowel,.34},{Vibrato,.41},{Spread,.71},
          {Bow,.49},{Tail,.78},{Motion,.55},{Weight,.44},{Timbre,.44},{Air,.68},{Width,.7},
          {Reverb,.53},{Size,.79},{Predelay,.31},{Decay,.71},{Absorb,.45}},
          {"Sine","Vowel",.12,"2 bars"},{"Pressure","Vibrato",.28}),

    sound("Open Canticle", "Voices", 60,
          "Try a C major triad in just tuning. CC1 brings the singers forward.",
          .65, {{Section,.95},{Strings,0},{Choir,1},{Vowel,1},{Vibrato,.31},{Spread,.46},
          {Bow,.23},{Tail,.48},{Dynamics,.61},{Timbre,.67},{Air,.42},{Motion,.38},
          {Tuning,"Five-limit just"},{Reverb,.4},{Space,.58},{Predelay,.54},{Size,.78},{Decay,.65}},
          {"Wheel","Reverb",-.19},{"Pressure","Vibrato",.28}),

    sound("Hollow Vespers", "Voices", 45,
          "Low oh and a soft bell in meantone. Try a slow A minor cadence.",
          .69, {{Section,.85},{Strings,0},{Choir,1},{Vowel,.65},{Spread,.39},{Bow,.43},
          {Tail,.59},{Vibrato,.28},{Mallet,.15},{Hardness,.33},{Strike,.79},
          {BodyOctave,"+1"},{Ring,.72},{Weight,.62},{Timbre,.32},{Air,.37},{Width,.63},
          {Tuning,"Meantone"},{Reverb,.49},{Size,.88},{Predelay,.56},{Decay,.73},{Absorb,.67}},
          {"Triangle","Vowel",.18,"4 bars"},{"Pressure","Space",.2}),

    sound("Tidal Mouths", "Voices", 53,
          "A two-bar breath from hum to ah. Sustain a chord through the returning wave.",
          .68, {{Section,.87},{Strings,.14},{Choir,1},{Vowel,.54},{Spread,.77},{Bow,.38},
          {Tail,.59},{Vibrato,.5},{Timbre,.52},{Air,.72},{Motion,.58},{Width,.65},
          {Reverb,.47},{Size,.73},{Predelay,.32},{Decay,.68},{Absorb,.44}},
          {"Sine","Vowel",.45,"2 bars"},{"Sine","Dynamics",.17,"2 bars"}),

    sound("Ash Dialect", "Voices", 48,
          "A clocked vowel phrase with a metallic double. Hold one note for two bars.",
          .71, {{Section,.69},{Strings,0},{Choir,1},{Vowel,.5},{Spread,.51},{Bow,.14},
          {Tail,.31},{Vibrato,.19},{Synth,.23},{Edge,.85},{Sub,.1},{Rise,.13},{Fall,.32},
          {Pulse,.81},{Rate,"1/8"},{Air,.62},{Timbre,.49},{Motion,.61},{Width,.6},
          {Echo,.18},{Feedback,.31},{Division,"1/8 dotted"},{Reverb,.32},{Decay,.48}},
          {"Steps","Vowel",.49,"1/8"},{"Triangle","Dynamics",.22,"1/8"},
          {20,38,93,68,14,36,97,66,24,42,95,61,12,84,51,9}),

    sound("Rain on Glass", "Textures", 60,
          "Bell dust above a soft oscillator bed. Use pressure to catch more reflections.",
          .81, {{Mallet,.19},{Hardness,.63},{Strike,.47},{Ring,.85},{Variation,.54},
          {Synth,.59},{Rise,.35},{Fall,.68},{Edge,.72},{Unison,.7},{Sub,.1},{Motion,.66},
          {GrainMix,.36},{GrainLength,.29},{Scatter,.64},{Interval,"+12 st"},{Reverse,.68},{Drift,.57},
          {Air,.53},{Timbre,.49},{Width,.69},{Echo,.41},{Division,"1/8 triplet"},
          {Feedback,.66},{Reverb,.48},{Size,.8},{Decay,.68},{Predelay,.25},{Absorb,.32}},
          {"Hold","Pan",.12,"1/8"},{"Pressure","Echo",.33}),

    sound("Heliosphere", "Textures", 50,
          "A wide, slow pulse-width pad. Push the wheel to spread the upper voices.",
          .73, {{Synth,.91},{Unison,.7},{Edge,.14},{Sub,.32},{Rise,.57},{Fall,.76},
          {Motion,.79},{Weight,.47},{Air,.43},{Timbre,.48},{Width,.78},{Cutoff,.73},
          {Resonance,.21},{Reverb,.42},{Size,.9},{Decay,.74},{Absorb,.49},{Predelay,.2}},
          {"Sine","Cutoff",.15,"4 bars"},{"Wheel","Unison",.29}),

    sound("Low Cloud", "Textures", 43,
          "A dark oscillator moves below muted strings. Try close intervals in the middle.",
          .75, {{Section,.54},{Strings,.8},{Choir,.4},{Vowel,.18},{Bow,.64},{Tail,.79},
          {Spread,.83},{Vibrato,.23},{Synth,.6},{SynthOctave,"-1"},{Rise,.35},{Fall,.66},
          {Unison,.65},{Sub,.14},{Edge,.26},{Timbre,.28},{Weight,.59},{Motion,.49},
          {GrainMix,.43},{GrainLength,.83},{Scatter,.49},{Interval,"-12 st"},{Reverse,.49},{Drift,.38},
          {Width,.58},{Air,.32},{Cutoff,.64},{Resonance,.17},{Reverb,.38},{Size,.75},
          {Decay,.7},{Absorb,.75},{Predelay,.18}},
          {"Triangle","Timbre",.14,"4 bars"},{"Pressure","Vowel",.51}),

    sound("Porcelain Ice", "Textures", 59,
          "A brittle strike grows a bowed rim. Bend a whole octave into the tail.",
          .8, {{Pluck,.56},{Pick,.18},{Damping,.2},{Ring,.71},{Variation,.31},
          {Section,.18},{Spread,.58},{Bow,.41},{Tail,.62},{Vibrato,.45},{Synth,.51},
          {Edge,.97},{Unison,.39},{Sub,.07},{Rise,.42},{Fall,.69},{Focus,.54},{Air,.46},
          {GrainMix,.39},{GrainLength,.52},{Lookback,.26},{Scatter,.68},{Interval,"Fifths"},{Reverse,1},
          {Motion,.65},{Weight,.3},{Width,.7},{Timbre,.62},{Bend,"12 st"},
          {Echo,.17},{Division,"1/4 dotted"},{Reverb,.51},{Decay,.79},{Absorb,.23}},
          {"Sine","Edge",.18,"1 bar"},{"Pressure","Motion",.3}),

    sound("Lantern Wake", "Textures", 50,
          "Soft piano leaves an octave trail. Try Hold under Grains after the first chord.",
          .74, {{Piano,.66},{Felt,.98},{Sympathy,.84},{Ring,.77},{Variation,.3},
          {GrainMix,.59},{GrainLength,.65},{Lookback,.32},{Scatter,.8},{Interval,"Octaves"},{Drift,.31},
          {Synth,.51},{SynthOctave,"+1"},{Rise,.68},{Fall,.74},{Unison,.63},{Sub,.35},
          {Edge,.56},{Air,.28},{Timbre,.42},{Motion,.45},{Width,.74},{Echo,.23},
          {Division,"1/4 dotted"},{Feedback,.54},{Size,.85},{Decay,.77},{Reverb,.55},
          {Absorb,.64},{Predelay,.46},{Curve,.38}},
          {"Sine","Pan",.1,"2 bars"},{"Pressure","Edge",.33}),

    sound("Violet Static", "Textures", 48,
          "Short grains race through a resonant filter. Use slow bends and try Freeze.",
          .78, {{Synth,.88},{Rise,.24},{Fall,.61},{Edge,.88},{Unison,.84},{Sub,.28},
          {Focus,.74},{Pulse,.65},{Rate,"1/32"},{Bend,"7 st"},{Timbre,.49},{Air,.87},
          {GrainMix,.68},{GrainLength,.11},{Lookback,.03},{Scatter,.38},{Interval,"+7 st"},{Reverse,.75},{Drift,.82},
          {Motion,.84},{Weight,.45},{Width,.68},{Cutoff,.68},{Resonance,.56},
          {Echo,.26},{Feedback,.45},{Division,"1/8"},{Reverb,.43},{Decay,.62},{Absorb,.38}},
          {"Hold","Cutoff",.18,"1/8 triplet"},{"Triangle","Scatter",-.3,"1 bar"}),

    sound("Relay Runner", "Pulses", 45,
          "Clean sixteenths with a 3+3+2 accent. Hold a low root to start the grid.",
          .805, {{Synth,.92},{Pulse,.89},{Rate,"1/16"},{Rise,.02},{Fall,.13},{Edge,.21},
          {Sub,.44},{Unison,.33},{Focus,.39},{Motion,.59},{Timbre,.59},{Cutoff,.71},
          {Resonance,.38},{Reverb,.18},{Size,.39},{Decay,.35},{Echo,.14},{Division,"1/8 dotted"}},
          {"Steps","Dynamics",.27,"1/16"},{"Steps","Cutoff",.21,"1/16"},
          {100,32,42,90,28,38,79,24,94,32,38,82,41,38,78,18}),

    sound("Suture", "Pulses", 55,
          "Tight pluck and a dotted echo. Keep the fingers moving between the pulses.",
          .81, {{Pluck,.68},{Pick,.27},{Damping,.43},{Ring,.33},{Variation,.48},
          {Synth,.58},{Pulse,.81},{Rate,"1/8"},{Edge,.64},{Unison,.13},{Sub,.16},
          {Rise,.02},{Fall,.16},{Air,.51},{Motion,.37},{Width,.64},{Echo,.47},
          {Division,"1/8 dotted"},{Feedback,.29},{Reverb,.22},{Predelay,.11},{Decay,.42}},
          {"Velocity","Edge",.21},{"Pressure","Echo",.27}),

    sound("Three Against Two", "Pulses", 48,
          "Triplets against a straight eighth delay. Turn up Motion for more bite.",
          .86, {{Synth,.85},{Pulse,.84},{Rate,"1/8 triplet"},{Rise,.14},{Fall,.37},
          {Edge,.49},{Unison,.59},{Sub,.35},{Focus,.34},{Motion,.56},{Timbre,.59},
          {Width,.71},{Echo,.49},{Division,"1/8"},{Feedback,.63},{Reverb,.27},{Decay,.49}},
          {"Triangle","Edge",.27,"1/2"},{"Sine","Pan",.2,"1 bar"}),

    sound("Switchyard", "Pulses", 43,
          "An irregular train of metal attacks. Add pressure for a clipped edge.",
          .85, {{Synth,.84},{Pulse,.77},{Rate,"1/16 triplet"},{Rise,.065},{Fall,.22},
          {Edge,.84},{Unison,.31},{Sub,.49},{Focus,.61},{Motion,.77},{Air,.53},
          {Weight,.55},{Cutoff,.76},{Resonance,.49},{Drive,.15},{Reverb,.23},{Decay,.32}},
          {"Steps","Cutoff",.23,"1/8 triplet"},{"Pressure","Drive",.3},
          {88,27,51,77,30,95,24,67,94,27,46,84,32,92,35,48}),

    sound("Pressure Lock", "Pulses", 38,
          "A quarter-note engine under low brass. Ride the wheel for extra pulse depth.",
          .81, {{Section,.46},{Strings,.14},{Brass,.86},{Bow,.35},{Tail,.44},
          {Spread,.53},{Synth,.65},{Pulse,.56},{Rate,"1/4"},{Sub,.51},{Edge,.33},
          {Rise,.09},{Fall,.4},{Motion,.53},{Timbre,.52},{Weight,.58},{Width,.61},
          {Echo,.27},{Division,"1/8"},{Feedback,.29},{Reverb,.32},{Size,.75},{Decay,.46}},
          {"Triangle","Dynamics",.24,"1/4"},{"Wheel","Pulse",.44}),

    sound("Signal Flags", "Pulses", 57,
          "An alternating stereo figure. Hold a chord and follow the sixteen-step pan.",
          .835, {{Mallet,.13},{Ring,.31},{Hardness,.51},{Strike,.34},{Synth,.72},
          {Edge,.77},{Unison,.21},{Sub,.17},{Rise,.042},{Fall,.25},{Pulse,.81},{Rate,"1/8"},
          {Width,.64},{Expression,.94},{Motion,.48},{Timbre,.58},{Echo,.37},{Division,"1/16"},
          {Feedback,.45},{Reverb,.26},{Absorb,.28},{Decay,.43}},
          {"Steps","Pan",.33,"1/8"},{"Steps","Level",-.14,"1/8"},
          {50,18,73,29,55,91,39,77,54,92,27,65,41,5,67,26}),

    sound("Sinew", "Bass", 40,
          "A centred, sine-heavy foundation. Play single notes around E2 for a clean sub.",
          .61, {{Legato,"Kinetic"},{Glide,0.27},{Synth,.85},{Rise,.08},{Fall,.24},{Edge,.03},{Sub,.94},{Unison,0},
          {Focus,.08},{Motion,.1},{Timbre,.15},{Weight,.59},{Air,.03},{Width,.17},
          {Curve,.38},{Cutoff,.41},{Resonance,.04},{Reverb,0},{Echo,0}},
          {"Wheel","Cutoff",.19},{"Pressure","Drive",.24}),

    sound("Red Earth", "Bass", 38,
          "A palm-muted string on a drum head. Dig into the attack with short low notes.",
          .78, {{Pluck,.72},{Drum,.32},{Damping,.78},{Pick,.31},{Drop,.23},{Shell,.67},
          {Variation,.46},{Ring,.34},{Synth,.4},{Sub,.33},{Unison,.12},{Edge,.28},
          {Rise,.025},{Fall,.19},{Sweep,.39},{Length,.1},{Air,.42},{Weight,.61},
          {Timbre,.42},{Width,.39},{Drive,.15},{Reverb,.11},{Size,.16},{Decay,.25}},
          {"Velocity","Timbre",.19},{"Pressure","Cutoff",-.27}),

    sound("Bowed Current", "Bass", 45,
          "A bowed line floats above an octave-down foundation. Sustain into a swell.",
          .68, {{Legato,"Both"},{Glide,0.25},{Section,.69},{Bow,.32},{Tail,.51},{Vibrato,.27},{Spread,.58},
          {Synth,.53},{SynthOctave,"-1"},{Sub,.17},{Rise,.14},{Fall,.41},{Edge,.22},
          {Unison,.17},{Timbre,.43},{Motion,.58},{Weight,.58},{Air,.42},{Width,.54},
          {Reverb,.24},{Decay,.53},{Absorb,.64},{Predelay,.33}},
          {"Sine","Vibrato",.13,"1 bar"},{"Pressure","Motion",.26}),

    sound("Glass Jaw", "Bass", 41,
          "A growling metallic edge and a solid sub. Snap the wheel up between notes.",
          .67, {{Legato,"Kinetic"},{Glide,0.16},{Synth,.83},{Edge,.78},{Sub,.79},{Focus,.72},{Unison,.37},{Sweep,.42},
          {Rise,.015},{Fall,.2},{Length,.19},{Timbre,.49},{Motion,.68},{Air,.49},
          {Weight,.56},{Width,.56},{Cutoff,.65},{Resonance,.39},{Drive,.26},
          {Reverb,.12},{Size,.21},{Decay,.24},{Curve,.43}},
          {"Wheel","Cutoff",.24},{"Pressure","Edge",.22}),

    sound("Inductor", "Bass", 36,
          "Narrow detuned bass with heavy drive. Turn up pressure for a wider grind.",
          .68, {{Synth,.85},{Edge,.26},{Sub,.44},{Unison,.39},{Rise,.1},{Fall,.36},
          {Timbre,.67},{Motion,.71},{Air,.31},{Weight,.52},{Width,.43},{Drive,.73},
          {Cutoff,.62},{Resonance,.37},{Reverb,.17},{Absorb,.7},{Size,.27},{Decay,.33}},
          {"Sine","Cutoff",.09,"1/2"},{"Pressure","Unison",.57}),

    sound("Stone Organ", "Bass", 38,
          "Wide brass and a low steady reed. Stack fifths over a long pedal point.",
          .65, {{Section,.51},{Strings,0},{Brass,.87},{Choir,.39},{Vowel,.23},
          {Bow,.28},{Tail,.46},{Spread,.53},{Vibrato,.11},{Synth,.62},{Rise,.21},
          {Fall,.47},{Edge,.09},{Sub,.32},{Unison,.54},{Timbre,.48},{Air,.24},
          {Weight,.59},{Motion,.24},{Width,.59},{Reverb,.38},{Size,.92},{Decay,.62}},
          {"Triangle","Width",.13,"2 bars"},{"Wheel","Vowel",.56}),

    sound("Hide and Ash", "Effects", 43,
          "A slack drum with a deep cavity. Alternate soft taps and open strokes.",
          .71, {{Roll,"Alternating"},{Drum,.86},{Drop,.46},{Shell,.77},{Ring,.77},{Variation,.57},
          {Timbre,.43},{Air,.38},{Weight,.62},{Width,.5},{Curve,.51},{Reverb,.33},
          {Size,.64},{Predelay,.32},{Decay,.47},{Absorb,.59}},
          {"Velocity","Timbre",.19},{"Pressure","Space",.16}),

    sound("Sinkhole", "Effects", 36,
          "A plunging sub hit and a wide room. Hold the key through the aftershock.",
          .67, {{Drum,.56},{Drop,.89},{Shell,.85},{Ring,.93},{Variation,.27},{Synth,.97},
          {Sweep,0},{Length,.7},{Edge,.3},{Sub,.66},{Unison,.63},{Rise,0},{Fall,.58},
          {Air,.47},{Weight,.67},{Width,.69},{Motion,.53},{Drive,.14},{Reverb,.47},
          {Size,.92},{Decay,.73},{Predelay,.48},{Absorb,.53},{Curve,.36}},
          {"Velocity","Drive",.16}),

    sound("Alloy Knock", "Effects", 50,
          "A tuned metal strike over a hollow shell. Repeat in pairs and let it ring.",
          .77, {{Mallet,.28},{Hardness,.82},{Strike,.27},{Drum,.54},{Drop,.26},
          {Shell,.37},{Variation,.44},{Ring,.71},{Synth,.35},{Sweep,.08},{Length,.32},
          {Rise,.02},{Fall,.25},{Edge,1},{Sub,.07},{Unison,.37},{Air,.62},{Timbre,.65},
          {Width,.64},{Echo,.21},{Division,"1/16 triplet"},{Feedback,.42},
          {Reverb,.38},{Size,.58},{Decay,.64},{Absorb,.27}},
          {"Hold","Pan",.12,"1/4"},{"Pressure","Echo",.37}),

    sound("Fall Line", "Effects", 43,
          "A descending hit bends into a horn tail. Pitch down by up to two octaves.",
          .72, {{Synth,.89},{Edge,.64},{Sweep,.06},{Length,1},{Rise,.045},{Fall,.69},
          {Sub,.45},{Unison,.84},{Focus,.62},{Section,.32},{Strings,.11},{Brass,1},
          {Spread,.83},{Bow,.31},{Tail,.77},{Vibrato,.18},{Bend,"24 st"},{Air,.61},
          {Weight,.59},{Motion,.7},{Width,.74},{Cutoff,.76},{Drive,.34},{Echo,.25},{Division,"1/4 dotted"},
          {Feedback,.59},{Reverb,.47},{Size,.89},{Decay,.74},{Predelay,.61}},
          {"Saw","Cutoff",-.24,"4 bars"},{"Pressure","Drive",.21}),

    sound("Updraft", "Effects", 60,
          "A two-octave lift lands on the played note in four beats. Release at the cut.",
          .63, {{Synth,.91},{Sweep,1},{Length,.5},{Rise,.12},{Fall,.29},{Edge,.73},
          {Unison,.81},{Sub,.16},{Focus,.57},{Air,.75},{Timbre,.61},{Motion,.64},
          {Width,.71},{Weight,.44},{Reverb,.36},{Size,.76},{Decay,.52},{Absorb,.32}},
          {"Pressure","Width",.24},{"Wheel","Edge",.24}),

    sound("Airlock", "Effects", 55,
          "An eight-beat pressure rise under high voices. Pitch up for a longer escape.",
          .65, {{Synth,.79},{Sweep,1},{Length,.75},{Rise,.29},{Fall,.63},{Edge,.4},
          {Unison,.76},{Sub,.24},{Focus,.65},{Pulse,.31},{Rate,"1/16"},{Section,.28},
          {Strings,.29},{Choir,.81},{SectionOctave,"+1"},{Vowel,.43},{Bow,.91},{Tail,.74},
          {Spread,.78},{Vibrato,.31},{Motion,.79},{Air,.89},{Width,.69},{Bend,"48 st"},
          {Echo,.31},{Division,"1/8 dotted"},{Feedback,.51},{Reverb,.46},{Size,.88},
          {Decay,.73},{Predelay,.38},{Absorb,.31}},
          {"Triangle","Vowel",.41,"4 bars"},{"Pressure","Pulse",.52}),
};
} // namespace

std::span<const Preset> factory() { return bank; }

} // namespace strata
