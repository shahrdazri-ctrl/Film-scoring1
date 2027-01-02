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
          .618, {{Material,"Glass"},{Friction,.17},{Piano,.84},{Mallet,.083},{Section,.39},{Felt,.77},{Sympathy,.83},
          {Hardness,.41},{Strike,.49},{Ring,.64},{Variation,.35},{Strings,.79},{Choir,.48},
          {Vowel,.47},{Spread,.66},{Vibrato,.32},{Bow,.54},{Tail,.58},{Width,.65},
          {Air,.33},{Weight,.55},{Reverb,.42},{Predelay,.3},{Decay,.63},{Size,.72},
          {Absorb,.42},{Echo,.085},{Division,"1/8 dotted"},{Curve,.42},
          {Early,.43},{Late,.445}},
          {"Sine","Vowel",.24,"2 bars"},{"Pressure","Vibrato",.38}),

    sound("Blackwood Felt", "Keys", 57,
          "Muted hammer and close soundboard. Pedal down to hear the other strings answer.",
          .606, {{Piano,.97},{Felt,.9},{Sympathy,.94},{Timbre,.42},{Air,.31},
          {Motion,.19},{Width,.47},{Weight,.56},{Variation,.41},{Ring,.51},{Curve,.54},
          {Reverb,.28},{Space,.51},{Size,.32},{Predelay,.084},{Absorb,.56},{Decay,.4},
          {Soft,.18},{Early,.57},{Late,.295}},
          {"Velocity","Timbre",.14}),

    sound("Wire Lanterns", "Keys", 55,
          "Hard hammers over a bright pluck. Leave room for dotted echoes.",
          .658, {{Touch,"Nail"},{Piano,.76},{Pluck,.36},{Felt,.32},{Pick,.19},{Damping,.33},
          {Sympathy,.39},{Ring,.57},{Air,.44},{Weight,.41},{Timbre,.57},{Width,.64},
          {Echo,.34},{Feedback,.48},{Division,"1/8 dotted"},{Reverb,.23},{Decay,.51},
          {PickClick,.39},{Variation,.31},{Predelay,.18},{Early,.46},{Late,.47}},
          {"Triangle","Pan",.1,"2 bars"},{"Pressure","Echo",.25}),

    sound("Bone Marimba", "Keys", 55,
          "A soft bar with a woody knock. Alternate velocities to change the strike.",
          .619, {{Material,"Rosewood"},{Roll,"Alternating"},{Mallet,.69},{Hardness,.34},{Strike,.705},{Variation,.42},
          {Timbre,.38},{Ring,.335},{Air,.34},{Curve,.48},{Width,.46},{Weight,.56},
          {Reverb,.2},{Size,.32},{Predelay,.1},{Decay,.28},{Absorb,.63},
          {Early,.61},{Late,.29}},
          {"Velocity","Timbre",.21}),

    sound("Salt Harp", "Keys", 62,
          "Bare plucked wire. Roll chords slowly and let the high room ring.",
          .729, {{Pluck,.96},{Damping,.43},{Pick,.39},{Ring,.8},{Variation,.46},
          {Timbre,.51},{Air,.36},{Weight,.54},{Curve,.4},{Width,.49},{Pan,.49},
          {Reverb,.3},{Size,.76},{Decay,.69},{Predelay,.29},{Absorb,.35},
          {PickClick,.44},{Early,.46},{Late,.55}},
          {"Velocity","Air",.33}),

    sound("Tin Constellation", "Keys", 60,
          "An octave-high music box. Short runs scatter into a long silver trail.",
          .808, {{Mallet,.3},{Pluck,.45},{Synth,.135},{BodyOctave,"+1"},{SynthOctave,"+1"},
          {Edge,.91},{Sub,0},{Unison,.16},{Rise,.015},{Fall,.12},{Sweep,.5},{Length,.48},
          {Hardness,.71},{Strike,.47},{Damping,.58},{Pick,.33},{Variation,.37},{Ring,.64},
          {Width,.578},{Weight,.36},{Air,.31},{Echo,.29},{Division,"1/4"},{Feedback,.46},
          {Reverb,.4},{Absorb,.33},{Size,.57},{Decay,.72},{Cutoff,.9},{Curve,.42},
          {PickClick,.36},{Early,.39},{Late,.52}},
          {"Hold","Pan",.21,"1/8"}),

    sound("First Desks", "Strings", 55,
          "Close chamber strings. Lean on pressure for more vibrato at phrase endings.",
          .599, {{Section,.95},{Bow,.225},{Tail,.29},{Spread,.345},{Vibrato,.277},
          {Air,.33},{Timbre,.463},{Motion,.39},{Width,.515},{Reverb,.23},{Size,.39},
          {Decay,.44},{Predelay,.126},{Curve,.46},
          {Early,.57},{Late,.33},{Weight,.53}},
          {"Pressure","Vibrato",.52},{"Wheel","Air",.17}),

    sound("Velvet Arc", "Strings", 48,
          "Wide muted bows rise slowly. Overlap notes and open the dynamics into the cut.",
          .66, {{Section,.92},{Bow,.595},{Tail,.625},{Spread,.755},{Vibrato,.395},
          {Air,.215},{Timbre,.3},{Motion,.455},{Weight,.595},{Width,.615},{Dynamics,.43},
          {Cutoff,.83},{Reverb,.43},{Decay,.64},{Absorb,.66},{Size,.715},{Predelay,.39},
          {Early,.47},{Late,.445}},
          {"Wheel","Cutoff",.16},{"Pressure","Motion",.22}),

    sound("Cinder Tremolo", "Strings", 62,
          "Uneven retakes on a high desk. Pull Motion down to settle the bow.",
          .691, {{Section,.9},{Bow,.185},{Tail,.34},{Spread,.71},{Vibrato,.27},
          {Motion,.953},{Width,.64},{Timbre,.56},{Weight,.485},{Air,.48},{Curve,.4},
          {Reverb,.308},{Predelay,.11},{Decay,.48},{Absorb,.35},
          {Early,.555},{Late,.435}},
          {"Triangle","Air",.18,"1 bar"},{"Pressure","Timbre",.23}),

    sound("Threadbare", "Strings", 50,
          "A picked onset and short bow. Play detached eighths for a chamber ostinato.",
          .731, {{Legato,"Ensemble"},{Glide,0.15},{Section,.65},{Pluck,.535},{Bow,.15},{Tail,.12},{Spread,.305},
          {Vibrato,.09},{Pick,.39},{Damping,.77},{Ring,.31},{Variation,.5},{Motion,.26},
          {Reverb,.184},{Size,.28},{Decay,.36},{Predelay,.08},{Absorb,.66},
          {PickClick,.28},{Air,.417},{Early,.615},{Late,.285}},
          {"Velocity","Air",.17}),

    sound("Rope Bridge", "Strings", 43,
          "Heavy low strings with a grain of brass. Hold fifths and shape the downbeat.",
          .63, {{Section,.88},{Brass,.183},{Bow,.125},{Tail,.347},{Spread,.59},
          {Vibrato,.23},{Motion,.48},{Air,.472},{Weight,.655},{Timbre,.505},{Width,.59},
          {Reverb,.265},{Size,.68},{Decay,.45},{Drive,.055},{Predelay,.214},
          {Early,.57}},
          {"Wheel","Timbre",.21},{"Pressure","Drive",.16}),

    sound("North Window", "Strings", 55,
          "A fingered line under high harmonics. Add pressure to widen the horizon.",
          .67, {{Piano,.233},{Section,.83},{Synth,.117},{Felt,.766},{Ring,.66},
          {SectionOctave,"+1"},{Rise,.45},{Fall,.52},{Edge,.614},{Sub,.12},{Unison,.62},
          {Bow,.396},{Tail,.654},{Spread,.56},{Vibrato,.47},{Air,.325},{Timbre,.4},
          {Width,.55},{Reverb,.49},{Size,.86},{Decay,.71},{Absorb,.52},{Predelay,.328},
          {Sympathy,.6},{Soft,.27},{Early,.387},{Late,.434}},
          {"Sine","Vibrato",.19,"2 bars"},{"Pressure","Width",.33}),

    sound("Distant Signal", "Brass", 50,
          "Rounded horns from the back wall. Open the filter with the wheel.",
          .607, {{Section,.92},{Strings,0},{Brass,1},{Spread,.675},{Bow,.39},{Tail,.55},
          {Timbre,.335},{Air,.226},{Motion,.31},{Vibrato,.158},{Cutoff,.72},{Reverb,.58},
          {Size,.849},{Predelay,.39},{Absorb,.588},{Decay,.65},{Width,.538},
          {Weight,.595},{Direct,.445},{Early,.494},{Late,.413}},
          {"Wheel","Cutoff",.24},{"Pressure","Timbre",.18}),

    sound("Copper Tongue", "Brass", 55,
          "A dry, quick lip attack. Repeat short notes or let the pitch settle.",
          .579, {{Section,.81},{Strings,0},{Brass,1},{Spread,.26},{Bow,.077},{Tail,.164},
          {Air,.458},{Motion,.215},{Vibrato,.17},{Timbre,.63},{Dynamics,.58},{Weight,.47},
          {Reverb,.145},{Size,.34},{Decay,.29},{Predelay,.072},{Curve,.53},
          {Width,.422},{Early,.551},{Late,.288}},
          {"Velocity","Timbre",.15},{"Pressure","Vibrato",.44}),

    sound("Vaulted Stone", "Brass", 46,
          "Brass and low vowels in a tall hall. Swell into widely spaced chords.",
          .566, {{Section,.9},{Strings,.17},{Brass,.918},{Choir,.384},{Vowel,.528},
          {Bow,.492},{Tail,.56},{Vibrato,.214},{Spread,.7},{Timbre,.48},{Width,.65},
          {Weight,.62},{Reverb,.48},{Size,.83},{Predelay,.365},{Decay,.69},{Absorb,.445},
          {Air,.324},{Motion,.38},{Early,.407},{Late,.448}},
          {"Wheel","Vowel",.39},{"Pressure","Air",.26}),

    sound("Steel Horizon", "Brass", 38,
          "Low horn mass with an octave shadow. Strike once and push into saturation.",
          .579, {{Section,.85},{Strings,.13},{Brass,1},{Bow,.215},{Tail,.55},{Spread,.75},
          {Synth,.414},{SynthOctave,"-1"},{Sub,.134},{Unison,.647},{Edge,.387},{Sweep,.41},
          {Length,.47},{Rise,.12},{Fall,.55},{Timbre,.545},{Weight,.588},{Air,.354},
          {Motion,.455},{Reverb,.35},{Size,.75},{Decay,.62},{Drive,.145},{Width,.607},
          {Early,.559},{Late,.43}},
          {"Pressure","Drive",.28},{"Wheel","Edge",.26}),

    sound("Alarm Buoys", "Brass", 48,
          "Brass stabs and gated oscillators. Let the late echoes cross the beat.",
          .631, {{Section,.53},{Strings,0},{Brass,.941},{Spread,.523},{Bow,.116},{Tail,.252},
          {Synth,.67},{Pulse,.93},{Rate,"1/4 dotted"},{Edge,.192},{Unison,.377},{Sub,.12},
          {Focus,.389},{Rise,.072},{Fall,.31},{Motion,.63},{Timbre,.63},{Cutoff,.77},{Echo,.34},
          {Division,"1/4"},{Feedback,.468},{Reverb,.28},{Decay,.46},{Width,.582},
          {Air,.412},{Vibrato,.154},{Early,.453}},
          {"Steps","Cutoff",.23,"1/8"},{"Pressure","Echo",.25},
          {100,70,22,83,53,9,97,42,36,90,62,11,100,42,68,15}),

    sound("High Pass", "Brass", 60,
          "A bright crest of strings and horns. Gradually brighten the attack with CC1.",
          .606, {{Section,.91},{Strings,.493},{Brass,.77},{Spread,.654},{Bow,.332},{Tail,.4},
          {Motion,.462},{Timbre,.6},{Air,.362},{Vibrato,.26},{Width,.609},{Weight,.487},
          {Dynamics,.59},{Reverb,.37},{Size,.67},{Predelay,.33},{Absorb,.379},{Decay,.52},
          {Early,.523},{Late,.476}},
          {"Wheel","Timbre",.29},{"Pressure","Vibrato",.28}),

    sound("Chapel Hum", "Voices", 50,
          "Close-mouthed singers in a small room. Use pressure to open the vowel.",
          .581, {{Section,.95},{Strings,0},{Choir,1},{Vowel,.068},{Vibrato,.244},{Spread,.43},
          {Bow,.309},{Tail,.38},{Motion,.335},{Weight,.58},{Timbre,.4},{Air,.353},{Width,.526},
          {Size,.32},{Decay,.36},{Reverb,.245},{Absorb,.553},{Predelay,.123},
          {Early,.588},{Late,.33}},
          {"Pressure","Vowel",.53},{"Sine","Air",.11,"2 bars"}),

    sound("Night Choir", "Voices", 57,
          "Breathy oo vowels, a wide arc and a long release. Let high notes overlap.",
          .641, {{Section,.91},{Strings,0},{Choir,1},{Vowel,.307},{Vibrato,.452},{Spread,.734},
          {Bow,.551},{Tail,.719},{Motion,.478},{Weight,.44},{Timbre,.394},{Air,.584},{Width,.657},
          {Reverb,.53},{Size,.79},{Predelay,.31},{Decay,.71},{Absorb,.49},
          {Early,.423},{Late,.457}},
          {"Sine","Vowel",.12,"2 bars"},{"Pressure","Vibrato",.28}),

    sound("Open Canticle", "Voices", 60,
          "Try a C major triad in just tuning. CC1 brings the singers forward.",
          .624, {{Section,.95},{Strings,0},{Choir,1},{Vowel,.964},{Vibrato,.346},{Spread,.511},
          {Bow,.266},{Tail,.519},{Dynamics,.61},{Timbre,.606},{Air,.369},{Motion,.411},
          {Tuning,"Five-limit just"},{Reverb,.4},{Space,.58},{Predelay,.395},{Size,.78},{Decay,.65},
          {Early,.519},{Late,.486},{Absorb,.413}},
          {"Wheel","Reverb",-.19},{"Pressure","Vibrato",.28}),

    sound("Hollow Vespers", "Voices", 45,
          "Low oh and a soft bell in meantone. Try a slow A minor cadence.",
          .69, {{Section,.85},{Strings,0},{Choir,1},{Vowel,.633},{Spread,.47},{Bow,.462},
          {Tail,.59},{Vibrato,.312},{Mallet,.124},{Hardness,.372},{Strike,.616},
          {BodyOctave,"+1"},{Ring,.679},{Weight,.62},{Timbre,.32},{Air,.302},{Width,.63},
          {Tuning,"Meantone"},{Reverb,.49},{Size,.88},{Predelay,.462},{Decay,.73},{Absorb,.67},
          {Material,"Glass"},{Motion,.376},{Late,.496}},
          {"Triangle","Vowel",.18,"4 bars"},{"Pressure","Space",.2}),

    sound("Tidal Mouths", "Voices", 53,
          "A two-bar breath from hum to ah. Sustain a chord through the returning wave.",
          .659, {{Section,.87},{Strings,.096},{Choir,1},{Vowel,.5},{Spread,.722},{Bow,.41},
          {Tail,.535},{Vibrato,.419},{Timbre,.52},{Air,.57},{Motion,.514},{Width,.615},
          {Reverb,.47},{Size,.73},{Predelay,.32},{Decay,.68},{Absorb,.523},
          {Early,.441},{Late,.528}},
          {"Sine","Vowel",.45,"2 bars"},{"Sine","Dynamics",.17,"2 bars"}),

    sound("Ash Dialect", "Voices", 48,
          "A clocked vowel phrase with a metallic double. Hold one note for two bars.",
          .71, {{Section,.69},{Strings,0},{Choir,1},{Vowel,.5},{Spread,.48},{Bow,.168},
          {Tail,.268},{Vibrato,.228},{Synth,.23},{Edge,.792},{Sub,.06},{Rise,.074},{Fall,.292},
          {Pulse,.81},{Rate,"1/8"},{Air,.503},{Timbre,.49},{Motion,.559},{Width,.6},
          {Echo,.18},{Feedback,.257},{Division,"1/8 dotted"},{Reverb,.32},{Decay,.48},
          {Unison,.239},{Early,.531},{Late,.403}},
          {"Steps","Vowel",.49,"1/8"},{"Triangle","Dynamics",.22,"1/8"},
          {20,38,93,68,14,36,97,66,24,42,95,61,12,84,51,9}),

    sound("Rain on Glass", "Textures", 60,
          "Bell dust above a soft oscillator bed. Use pressure to catch more reflections.",
          .927, {{Mallet,.313},{Hardness,.524},{Strike,.39},{Ring,.847},{Variation,.397},
          {Synth,.414},{Rise,.53},{Fall,.781},{Edge,.684},{Unison,.833},{Sub,.084},{Motion,.66},
          {GrainMix,.529},{GrainLength,.427},{Scatter,.618},{Interval,"+12 st"},{Reverse,.608},{Drift,.356},
          {Air,.425},{Timbre,.381},{Width,.651},{Echo,.41},{Division,"1/8 triplet"},
          {Feedback,.559},{Reverb,.498},{Size,.8},{Decay,.68},{Predelay,.25},{Absorb,.32},
          {Material,"Glass"},{Early,.346},{Late,.419},{Lookback,.167},{Weight,.373}},
          {"Hold","Pan",.12,"1/8"},{"Pressure","Echo",.33}),

    sound("Heliosphere", "Textures", 50,
          "A wide, slow pulse-width pad. Push the wheel to spread the upper voices.",
          .67, {{Synth,.858},{Unison,.748},{Edge,.199},{Sub,.253},{Rise,.58},{Fall,.676},
          {Motion,.787},{Weight,.51},{Air,.386},{Timbre,.461},{Width,.691},{Cutoff,.73},
          {Resonance,.177},{Reverb,.42},{Size,.9},{Decay,.74},{Absorb,.49},{Predelay,.285},
          {Early,.438},{Late,.458}},
          {"Sine","Cutoff",.15,"4 bars"},{"Wheel","Unison",.29}),

    sound("Low Cloud", "Textures", 43,
          "A dark oscillator moves below muted strings. Try close intervals in the middle.",
          .708, {{Section,.613},{Strings,.8},{Choir,.328},{Vowel,.18},{Bow,.64},{Tail,.828},
          {Spread,.716},{Vibrato,.293},{Synth,.6},{SynthOctave,"-1"},{Rise,.35},{Fall,.66},
          {Unison,.546},{Sub,.07},{Edge,.31},{Timbre,.313},{Weight,.527},{Motion,.49},
          {GrainMix,.406},{GrainLength,.83},{Scatter,.49},{Interval,"-12 st"},{Reverse,.49},{Drift,.345},
          {Width,.544},{Air,.274},{Cutoff,.64},{Resonance,.128},{Reverb,.38},{Size,.75},
          {Decay,.7},{Absorb,.75},{Predelay,.18},
          {Lookback,.207},{Early,.457},{Late,.376}},
          {"Triangle","Timbre",.14,"4 bars"},{"Pressure","Vowel",.51}),

    sound("Porcelain Ice", "Textures", 59,
          "A brittle strike grows a bowed rim. Bend a whole octave into the tail.",
          .80, {{Pluck,.474},{Pick,.202},{Damping,.295},{Ring,.71},{Variation,.31},
          {Section,.442},{Spread,.6},{Bow,.537},{Tail,.74},{Vibrato,.382},{Synth,.307},
          {Edge,.937},{Unison,.71},{Sub,.07},{Rise,.57},{Fall,.69},{Focus,.452},{Air,.493},
          {GrainMix,.489},{GrainLength,.481},{Lookback,.26},{Scatter,.594},{Interval,"Fifths"},{Reverse,1},
          {Motion,.65},{Weight,.3},{Width,.643},{Timbre,.576},{Bend,"12 st"},
          {Echo,.17},{Division,"1/4 dotted"},{Reverb,.458},{Decay,.79},{Absorb,.349},
          {Touch,"Nail"},{PickClick,.394},{Drift,.275},{Late,.415},{Early,.4}},
          {"Sine","Edge",.18,"1 bar"},{"Pressure","Motion",.3}),

    sound("Lantern Wake", "Textures", 50,
          "Soft piano leaves an octave trail. Try Hold under Grains after the first chord.",
          .737, {{Piano,.789},{Felt,.88},{Sympathy,.89},{Ring,.77},{Variation,.3},
          {GrainMix,.589},{GrainLength,.761},{Lookback,.223},{Scatter,.612},{Interval,"Octaves"},{Drift,.31},
          {Synth,.294},{SynthOctave,"+1"},{Rise,.72},{Fall,.815},{Unison,.681},{Sub,.054},
          {Edge,.674},{Air,.329},{Timbre,.345},{Motion,.534},{Width,.621},{Echo,.23},
          {Division,"1/4 dotted"},{Feedback,.433},{Size,.85},{Decay,.77},{Reverb,.468},
          {Absorb,.64},{Predelay,.46},{Curve,.38},
          {Soft,.35},{Early,.414},{Late,.515},{Reverse,.601}},
          {"Sine","Pan",.1,"2 bars"},{"Pressure","Edge",.33}),

    sound("Violet Static", "Textures", 48,
          "Short grains race through a resonant filter. Use slow bends and try Freeze.",
          .78, {{Synth,.88},{Rise,.24},{Fall,.61},{Edge,.877},{Unison,.693},{Sub,.28},
          {Focus,.606},{Pulse,.605},{Rate,"1/32"},{Bend,"7 st"},{Timbre,.49},{Air,.679},
          {GrainMix,.628},{GrainLength,.188},{Lookback,.046},{Scatter,.443},{Interval,"+7 st"},{Reverse,.685},{Drift,.677},
          {Motion,.836},{Weight,.45},{Width,.612},{Cutoff,.68},{Resonance,.433},
          {Echo,.26},{Feedback,.395},{Division,"1/8"},{Reverb,.386},{Decay,.62},{Absorb,.454},
          {Late,.434}},
          {"Hold","Cutoff",.18,"1/8 triplet"},{"Triangle","Scatter",-.3,"1 bar"}),

    sound("Relay Runner", "Pulses", 45,
          "Clean sixteenths with a 3+3+2 accent. Hold a low root to start the grid.",
          .692, {{Synth,.92},{Pulse,.893},{Rate,"1/16"},{Rise,.02},{Fall,.155},{Edge,.224},
          {Sub,.33},{Unison,.315},{Focus,.314},{Motion,.59},{Timbre,.59},{Cutoff,.74},
          {Resonance,.38},{Reverb,.156},{Size,.39},{Decay,.35},{Echo,.128},{Division,"1/8 dotted"},
          {Air,.284},{Early,.545},{Late,.267}},
          {"Steps","Dynamics",.27,"1/16"},{"Steps","Cutoff",.21,"1/16"},
          {100,32,42,90,28,38,79,24,94,32,38,82,41,38,78,18}),

    sound("Suture", "Pulses", 55,
          "Tight pluck and a dotted echo. Keep the fingers moving between the pulses.",
          .714, {{Pluck,.595},{Pick,.248},{Damping,.68},{Ring,.33},{Variation,.372},
          {Synth,.58},{Pulse,.834},{Rate,"1/8"},{Edge,.598},{Unison,.13},{Sub,.16},
          {Rise,.037},{Fall,.16},{Air,.382},{Motion,.37},{Width,.576},{Echo,.422},
          {Division,"1/8 dotted"},{Feedback,.253},{Reverb,.22},{Predelay,.11},{Decay,.42},
          {PickClick,.328},{Early,.467},{Late,.344}},
          {"Velocity","Edge",.21},{"Pressure","Echo",.27}),

    sound("Three Against Two", "Pulses", 48,
          "Triplets against a straight eighth delay. Turn up Motion for more bite.",
          .791, {{Synth,.85},{Pulse,.872},{Rate,"1/8 triplet"},{Rise,.096},{Fall,.287},
          {Edge,.436},{Unison,.539},{Sub,.288},{Focus,.318},{Motion,.56},{Timbre,.59},
          {Width,.621},{Echo,.421},{Division,"1/8"},{Feedback,.497},{Reverb,.241},{Decay,.49},
          {Air,.336},{Late,.366}},
          {"Triangle","Edge",.27,"1/2"},{"Sine","Pan",.2,"1 bar"}),

    sound("Switchyard", "Pulses", 43,
          "An irregular train of metal attacks. Add pressure for a clipped edge.",
          .762, {{Synth,.84},{Pulse,.803},{Rate,"1/16 triplet"},{Rise,.042},{Fall,.22},
          {Edge,.808},{Unison,.272},{Sub,.334},{Focus,.536},{Motion,.77},{Air,.434},
          {Weight,.55},{Cutoff,.74},{Resonance,.49},{Drive,.15},{Reverb,.23},{Decay,.32},
          {Early,.543},{Late,.352}},
          {"Steps","Cutoff",.23,"1/8 triplet"},{"Pressure","Drive",.3},
          {88,27,51,77,30,95,24,67,94,27,46,84,32,92,35,48}),

    sound("Pressure Lock", "Pulses", 38,
          "A quarter-note engine under low brass. Ride the wheel for extra pulse depth.",
          .81, {{Section,.438},{Strings,.14},{Brass,.86},{Bow,.284},{Tail,.402},
          {Spread,.554},{Synth,.631},{Pulse,.637},{Rate,"1/4"},{Sub,.423},{Edge,.362},
          {Rise,.055},{Fall,.4},{Motion,.53},{Timbre,.52},{Weight,.58},{Width,.558},
          {Echo,.229},{Division,"1/8"},{Feedback,.29},{Reverb,.32},{Size,.75},{Decay,.46},
          {Vibrato,.215},{Air,.323},{Unison,.334},{Early,.519},{Late,.428}},
          {"Triangle","Dynamics",.24,"1/4"},{"Wheel","Pulse",.44}),

    sound("Signal Flags", "Pulses", 57,
          "An alternating stereo figure. Hold a chord and follow the sixteen-step pan.",
          .797, {{Mallet,.188},{Ring,.435},{Hardness,.587},{Strike,.517},{Synth,.704},
          {Edge,.781},{Unison,.191},{Sub,.105},{Rise,.036},{Fall,.25},{Pulse,.841},{Rate,"1/8"},
          {Width,.648},{Expression,.94},{Motion,.598},{Timbre,.58},{Echo,.322},{Division,"1/16"},
          {Feedback,.45},{Reverb,.204},{Absorb,.28},{Decay,.43},
          {Variation,.32},{Air,.354},{Late,.353},{Material,"Glass"}},
          {"Steps","Pan",.33,"1/8"},{"Steps","Level",-.14,"1/8"},
          {50,18,73,29,55,91,39,77,54,92,27,65,41,5,67,26}),

    sound("Sinew", "Bass", 40,
          "A centred, sine-heavy foundation. Play single notes around E2 for a clean sub.",
          .634, {{Legato,"Kinetic"},{Glide,0.27},{Synth,.85},{Rise,.071},{Fall,.163},{Edge,.055},{Sub,.795},{Unison,0},
          {Focus,.064},{Motion,.1},{Timbre,.15},{Weight,.63},{Air,.009},{Width,.115},
          {Curve,.38},{Cutoff,.46},{Resonance,.04},{Reverb,0},{Echo,0}},
          {"Wheel","Cutoff",.19},{"Pressure","Drive",.24}),

    sound("Red Earth", "Bass", 38,
          "A palm-muted string on a drum head. Dig into the attack with short low notes.",
          .708, {{Pluck,.692},{Drum,.368},{Damping,.613},{Pick,.222},{Drop,.254},{Shell,.531},
          {Variation,.367},{Ring,.571},{Synth,.383},{Sub,.489},{Unison,.078},{Edge,.17},
          {Rise,.025},{Fall,.19},{Sweep,.353},{Length,.088},{Air,.29},{Weight,.61},
          {Timbre,.315},{Width,.297},{Drive,.126},{Reverb,.11},{Size,.16},{Decay,.25},
          {Touch,"Muted"},{PickClick,.564},{DrumPoint,.29},{Roll,"Alternating"},{Early,.544},{Late,.245},
          {Focus,.218},{Motion,.264},{Cutoff,.684}},
          {"Velocity","Timbre",.19},{"Pressure","Cutoff",-.27}),

    sound("Bowed Current", "Bass", 45,
          "A bowed line floats above an octave-down foundation. Sustain into a swell.",
          .68, {{Legato,"Both"},{Glide,0.25},{Section,.687},{Bow,.357},{Tail,.51},{Vibrato,.34},{Spread,.465},
          {Synth,.53},{SynthOctave,"-1"},{Sub,.113},{Rise,.198},{Fall,.41},{Edge,.243},
          {Unison,.155},{Timbre,.43},{Motion,.58},{Weight,.58},{Air,.371},{Width,.478},
          {Reverb,.24},{Decay,.53},{Absorb,.64},{Predelay,.33},
          {Early,.511},{Late,.416}},
          {"Sine","Vibrato",.13,"1 bar"},{"Pressure","Motion",.26}),

    sound("Glass Jaw", "Bass", 41,
          "A growling metallic edge and a solid sub. Snap the wheel up between notes.",
          .67, {{Legato,"Kinetic"},{Glide,.16},{Synth,.83},{Edge,.748},{Sub,.637},{Focus,.668},{Unison,.322},{Sweep,.428},
          {Rise,.015},{Fall,.2},{Length,.19},{Timbre,.522},{Motion,.618},{Air,.327},
          {Weight,.559},{Width,.449},{Cutoff,.652},{Resonance,.39},{Drive,.307},
          {Reverb,.12},{Size,.21},{Decay,.24},{Curve,.43},
          {Early,.493},{Late,.222}},
          {"Wheel","Cutoff",.24},{"Pressure","Edge",.22}),

    sound("Inductor", "Bass", 36,
          "Narrow detuned bass with heavy drive. Turn up pressure for a wider grind.",
          .68, {{Synth,.85},{Edge,.301},{Sub,.397},{Unison,.369},{Rise,.084},{Fall,.36},
          {Timbre,.67},{Motion,.71},{Air,.25},{Weight,.577},{Width,.373},{Drive,.73},
          {Cutoff,.612},{Resonance,.37},{Reverb,.139},{Absorb,.7},{Size,.27},{Decay,.33},
          {Focus,.465},{Early,.516},{Late,.237}},
          {"Sine","Cutoff",.09,"1/2"},{"Pressure","Unison",.57}),

    sound("Stone Organ", "Bass", 38,
          "Wide brass and a low steady reed. Stack fifths over a long pedal point.",
          .65, {{Section,.483},{Strings,0},{Brass,.68},{Choir,.687},{Vowel,.168},
          {Bow,.422},{Tail,.59},{Spread,.59},{Vibrato,.083},{Synth,.665},{Rise,.161},
          {Fall,.398},{Edge,.067},{Sub,.341},{Unison,.231},{Timbre,.393},{Air,.271},
          {Weight,.586},{Motion,.173},{Width,.595},{Reverb,.417},{Size,.92},{Decay,.67},
          {Early,.451},{Late,.522},{Predelay,.328},{Focus,.472}},
          {"Triangle","Width",.13,"2 bars"},{"Wheel","Vowel",.56}),

    sound("Hide and Ash", "Effects", 43,
          "A slack drum with a deep cavity. Alternate soft taps and open strokes.",
          .574, {{Roll,"Alternating"},{Drum,.86},{Drop,.389},{Shell,.683},{Ring,.715},{Variation,.413},
          {Timbre,.469},{Air,.449},{Weight,.554},{Width,.451},{Curve,.51},{Reverb,.305},
          {Size,.64},{Predelay,.254},{Decay,.47},{Absorb,.59},
          {DrumPoint,.357},{Early,.575},{Late,.442}},
          {"Velocity","Timbre",.19},{"Pressure","Space",.16}),

    sound("Sinkhole", "Effects", 36,
          "A plunging sub hit and a wide room. Hold the key through the aftershock.",
          .635, {{Drum,.684},{Drop,.57},{Shell,.803},{Ring,.93},{Variation,.364},{Synth,.78},
          {Sweep,0},{Length,.661},{Edge,.224},{Sub,.388},{Unison,.525},{Rise,0},{Fall,.58},
          {Air,.54},{Weight,.602},{Width,.598},{Motion,.803},{Drive,.14},{Reverb,.47},
          {Size,.92},{Decay,.689},{Predelay,.48},{Absorb,.617},{Curve,.36},
          {DrumPoint,.16},{Early,.44},{Late,.584},
          {SynthOctave,"-1"},{GrainMix,.193},{Interval,"-12 st"},{Scatter,.247},{Reverse,.651}},
          {"Velocity","Drive",.16}),

    sound("Alloy Knock", "Effects", 50,
          "A tuned metal strike over a hollow shell. Repeat in pairs and let it ring.",
          .689, {{Mallet,.366},{Hardness,.81},{Strike,.27},{Drum,.466},{Drop,.122},
          {Shell,.397},{Variation,.34},{Ring,.622},{Synth,.237},{Sweep,.286},{Length,.184},
          {Rise,.02},{Fall,.25},{Edge,1},{Sub,.07},{Unison,.37},{Air,.456},{Timbre,.65},
          {Width,.557},{Echo,.21},{Division,"1/16 triplet"},{Feedback,.42},
          {Reverb,.347},{Size,.58},{Decay,.64},{Absorb,.27},
          {Roll,"Alternating"},{DrumPoint,.602},{Early,.557},{Late,.39},
          {Motion,.707},{Drive,.176}},
          {"Hold","Pan",.12,"1/4"},{"Pressure","Echo",.37}),

    sound("Fall Line", "Effects", 43,
          "A descending hit bends into a horn tail. Pitch down by up to two octaves.",
          .72, {{Synth,.666},{Edge,.759},{Sweep,.09},{Length,.956},{Rise,.094},{Fall,.69},
          {Sub,.477},{Unison,.721},{Focus,.55},{Section,.503},{Strings,.11},{Brass,1},
          {Spread,.717},{Bow,.291},{Tail,.77},{Vibrato,.263},{Bend,"24 st"},{Air,.639},
          {Weight,.59},{Motion,.692},{Width,.637},{Cutoff,.76},{Drive,.224},{Echo,.219},{Division,"1/4 dotted"},
          {Feedback,.59},{Reverb,.411},{Size,.89},{Decay,.74},{Predelay,.61},
          {Absorb,.524},{Early,.419},
          {Drum,.293},{Drop,.445},{Shell,.783},{SynthOctave,"-1"},{GrainMix,.308},{GrainLength,.47},{Reverse,.67},{Interval,"-12 st"}},
          {"Saw","Cutoff",-.24,"4 bars"},{"Pressure","Drive",.21}),

    sound("Updraft", "Effects", 60,
          "A two-octave lift lands on the played note in four beats. Release at the cut.",
          .669, {{Synth,.91},{Sweep,1},{Length,.5},{Rise,.278},{Fall,.29},{Edge,.728},
          {Unison,.898},{Sub,.119},{Focus,.506},{Air,.757},{Timbre,.523},{Motion,.792},
          {Width,.647},{Weight,.417},{Reverb,.302},{Size,.76},{Decay,.52},{Absorb,.32},
          {Early,.46},{Late,.426},{Predelay,.277},
          {GrainMix,.431},{GrainLength,.386},{Reverse,.747},{Lookback,.047},{Scatter,.218},{Interval,"Fifths"},{Drift,.512}},
          {"Pressure","Width",.24},{"Wheel","Edge",.24}),

    sound("Airlock", "Effects", 55,
          "An eight-beat pressure rise under high voices. Pitch up for a longer escape.",
          .694, {{Synth,.79},{Sweep,1},{Length,.75},{Rise,.29},{Fall,.63},{Edge,.585},
          {Unison,.835},{Sub,.199},{Focus,.58},{Pulse,.228},{Rate,"1/16"},{Section,.336},
          {Strings,.29},{Choir,.928},{SectionOctave,"+1"},{Vowel,.43},{Bow,.897},{Tail,.747},
          {Spread,.715},{Vibrato,.431},{Motion,.81},{Air,.592},{Width,.626},{Bend,"48 st"},
          {Echo,.239},{Division,"1/8 dotted"},{Feedback,.373},{Reverb,.41},{Size,.88},
          {Decay,.73},{Predelay,.38},{Absorb,.31},
          {Early,.405},{Late,.552},
          {Timbre,.443},{GrainMix,.34},{Interval,"Octaves"},{Reverse,.72},{Scatter,.333},{GrainLength,.421}},
          {"Triangle","Vowel",.41,"4 bars"},{"Pressure","Pulse",.52}),
};
} // namespace

std::span<const Preset> factory() { return bank; }

} // namespace strata
