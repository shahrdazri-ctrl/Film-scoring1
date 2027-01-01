#include "core/felt_piano.h"
#include "core/hammer_contact.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {
constexpr float kSqrtHalf = 0.7071067811865475f;

inline float velocityGain(float velocity) {
    return std::pow(std::max(velocity, 0.001f), 1.3f);
}

constexpr BodyResonanceSpec kPianoBody[] = {
    {92.0, 1.6, 0.45f},   // soundboard/case air warmth
    {176.0, 1.9, 0.70f},  // low wooden body
    {315.0, 2.1, 0.55f},  // felt-piano box colour
    {640.0, 1.5, 0.30f},  // upper soundboard presence
};
constexpr BodyResonanceSpec kPianoBodyUpper[] = {
    {1180.0, 1.8, 0.16f}, // upper soundboard/rim presence
    {2450.0, 2.2, 0.09f}, // treble hammer/soundboard edge colour
};
constexpr int kPianoBodyCount = 6;
constexpr int kPianoTwinCount = 8;

// Approximate the driving-point mobility of a ribbed board at note-on.
// Each mode sees the speaking length terminate at a different point along
// the bridge. Large conductance radiates more energy and shortens decay.
// The reactive component rotates the radiated wave. Evaluate each mode at
// the actual partial frequency, including string stiffness.
struct Soundboard {
    struct Mode { double center, width, drive, pickup; };
    static constexpr int count = 28;
    Mode modes[count];

    void prepare(double key, double scale) {
        constexpr double centers[count] = {
             68.,   93.,  128.,  151.,  186.,  227.,  254.,  301.,  344.,  396.,
            439.,  512.,  553.,  637.,  704.,  789.,  904., 1035., 1144., 1276.,
           1415., 1619., 1814., 2132., 2416., 2980., 3621., 4628.};
        const double x = clampd((key - 21.) / 87., 0., 1.);
        for (int i = 0; i < count; ++i) {
            const double f = centers[i] * scale;
            const double shape = std::sin((.17 + .71 * x) * kPi * (1 + i%7) + .63 * i);
            modes[i] = {f, 10. + .065*f, .09 + .91*shape*shape, shape * std::sin(1.78*i + .95)};
        }
    }

    struct Response { double magnitude, phase, loss; };
    Response response(double f) const {
        double radiation = .88, reactance = 0., mobility = 0.;
        for (const Mode& m : modes) {
            const double q = (f*f - m.center*m.center) / (f * m.width);
            const double a = 1. / (1. + q*q);
            mobility += m.drive * a;
            radiation += m.pickup * a;
            reactance -= m.pickup * q * a;
        }
        return {clampd(std::hypot(radiation, reactance), .42, 1.64),
                std::atan2(reactance, radiation), clampd(.70 + .52 * mobility, .77, 1.58)};
    }
};

// Fourier magnitude of a finite raised-cosine pressure pulse, normalized
// to unit impulse area. The removable singularity at one cycle is 1/2.
double hammerPressure(double cycles) {
    if (cycles < 1.e-6) return 1.;
    if (std::abs(cycles - 1.) < 1.e-5) return .5;
    return std::abs(std::sin(kPi * cycles) / (kPi * cycles * (1. - cycles*cycles)));
}
} // namespace

double FeltPianoVoice::fundamentalT60Design(int midi) {
    return clampd(7.5 * std::exp2(-(static_cast<double>(midi) - 45.0) / 24.0), 1.0, 8.0);
}

void FeltPianoVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    bank_ = ModalBank{};
    twinBank_ = ModalBank{};
    BodyResonanceSpec defaultBody[kPianoBodyCount];
    for (int i = 0; i < 4; ++i) {
        defaultBody[i] = kPianoBody[i];
    }
    for (int i = 0; i < 2; ++i) {
        defaultBody[4 + i] = kPianoBodyUpper[i];
    }
    body_.prepare(sampleRate_);
    body_.configure(defaultBody, kPianoBodyCount, 0.125f);
    twinBody_.prepare(sampleRate_);
    twinBody_.configure(defaultBody, kPianoBodyCount, 0.125f);
    active_ = false;
    releasing_ = false;
    sustained_ = false;
    hammerActive_ = false;
    twinActive_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    velocity_ = 0.0f;
    panL_ = panR_ = kSqrtHalf;
    twinPanL_ = twinPanR_ = kSqrtHalf;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    t60Fund_ = 4.0f;
    releaseNoiseLevel_ = 0.0f;
    attackRemaining_ = 0;
    attackTotal_ = 1;
    pitchRatio_ = 1.0;
    rng_ = SplitMix64{};
    noiseGain_ = 0.0f;
    noiseEnv_ = 0.0f;
    noiseDecay_ = 1.0f;
    noiseBrushGain_ = 0.72f;
    noiseThumpGain_ = 0.45f;
    noiseLp1_ = noiseLp2_ = 0.0f;
    noiseA1_ = noiseA2_ = 0.0f;
    noiseAttackRemaining_ = 0;
    noiseAttackTotal_ = 1;
    releaseNoiseActive_ = false;
    releaseNoiseGain_ = 0.0f;
    releaseNoiseEnv_ = 0.0f;
    releaseNoiseDecay_ = 1.0f;
    releaseNoiseLp1_ = releaseNoiseLp2_ = 0.0f;
    releaseNoiseA1_ = releaseNoiseA2_ = 0.0f;
    releaseNoiseAttackRemaining_ = 0;
    releaseNoiseAttackTotal_ = 1;
}

void FeltPianoVoice::start(uint64_t noteId, int midi, float velocity, const FeltPianoParams& params,
                           double pitchRatio) {
    active_ = true;
    releasing_ = false;
    sustained_ = false;
    hammerActive_ = false;
    twinActive_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    velocity_ = std::clamp(velocity, 0.001f, 1.0f);
    releaseGain_ = 1.0f;
    const float bodyMix = clampf(params.bodyMix, 0.0f, 1.0f);
    const double bodyScale = clampd(
        std::isfinite(params.bodyScale) ? static_cast<double>(params.bodyScale) : 1.0, 0.5, 1.5);
    const double registerPos = clampd((static_cast<double>(midi_) - 36.0) / 60.0, 0.0, 1.0);
    BodyResonanceSpec bodySpecs[kPianoBodyCount];
    BodyResonanceSpec twinBodySpecs[kPianoBodyCount];
    const double lowBodyShift = 0.95 + 0.10 * registerPos;
    for (int i = 0; i < 4; ++i) {
        bodySpecs[i].frequencyHz = kPianoBody[i].frequencyHz * lowBodyShift * bodyScale;
        bodySpecs[i].q = kPianoBody[i].q;
        bodySpecs[i].gain = kPianoBody[i].gain;
        twinBodySpecs[i] = bodySpecs[i];
        twinBodySpecs[i].frequencyHz *= 1.03;
    }
    for (int i = 0; i < 2; ++i) {
        bodySpecs[4 + i].frequencyHz = kPianoBodyUpper[i].frequencyHz * bodyScale;
        bodySpecs[4 + i].q = kPianoBodyUpper[i].q;
        bodySpecs[4 + i].gain = kPianoBodyUpper[i].gain * static_cast<float>(0.55 + 0.45 * registerPos);
        twinBodySpecs[4 + i] = bodySpecs[4 + i];
        twinBodySpecs[4 + i].frequencyHz *= 1.03;
    }
    body_.configure(bodySpecs, kPianoBodyCount, bodyMix);
    twinBody_.configure(twinBodySpecs, kPianoBodyCount, bodyMix);

    const double sr = sampleRate_;
    const double octaveStretchCents = clampd(static_cast<double>(params.octaveStretchCents), -50.0, 50.0);
    const double stretchRatio =
        std::exp2(octaveStretchCents * ((static_cast<double>(midi_) - 69.0) / 12.0) / 1200.0);
    const double f0 = midiToHz(static_cast<double>(midi_)) * stretchRatio;
    const double appliedPitchRatio = (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0;
    const double vel = static_cast<double>(velocity_);
    const double velGain = std::pow(vel, 1.3);
    const double felt = clampd(static_cast<double>(params.felt), 0.0, 1.0);

    const double hardness = 1. - felt;
    const double tuningSpread = 1.42 - .49 * hardness;
    const double action = 1.65 - .95 * hardness;

    // Stiffer strings in the treble: B grows with pitch, giving realistic
    // stretched upper partials. Mode 1 stays at exactly f0.
    const double stiffness = params.coupledHammer ?
        (1.77 - .38 * hardness) * (.00019 + .00044 * std::pow(f0 / 440., 1.23) +
                                  .00006 * std::pow(clampd((41. - midi_) / 20., 0., 1.), 2.)) :
        .00008 + .00030 * std::pow(f0 / 440., 1.3);
    // Felt compacts under force. A smaller treble hammer stays on the
    // string for less time. Preserve a stable contact point for each key.
    const double pad = clampd(params.attackScale, .25, 4.);
    const double contact = (.000065 + (.00021 + .00093 * felt) * (1.18 - .58 * vel) /
                            (1. + f0 / 255.)) * std::sqrt(pad);
    const double hammerPosition = params.coupledHammer ?
        .122 - .043 * registerPos + .0024 * std::sin(.68 * midi_) : .118;
    // Felt lowers the hammer spectrum's corner; velocity opens it again.
    // A faster, stiffer strike also tilts the spectrum brighter at high velocity.
    const double hammerCornerHz = params.coupledHammer
        ? 750.0 + 1.05 * f0 + 6100.0 * std::pow(vel, 1.55) * (1.0 - 0.78 * felt)
        : 380.0 + 5600.0 * std::pow(vel, 1.45) * (1.0 - 0.86 * felt);
    const double partialTilt = params.coupledHammer
        ? .292 + .385 * felt + .193 * (1. - vel)
        : .80 + .40 * felt + .24 * (1. - vel);
    const double ring = params.coupledHammer ? 1.68 - .064 * hardness : 1.;
    const double decay = clampd(static_cast<double>(params.decayScale), .25, 4.);
    t60Fund_ = clampd(ring * fundamentalT60Design(midi_) * decay, .25, 40.);
    const double outputLevel = clampd(static_cast<double>(params.outputLevel), 0.0, 2.0);

    const int capacity = params.coupledHammer ? HammerContact::observed : kMaxModalModes;
    const int requested = std::clamp(params.modes, 1, capacity);
    static_assert(HammerContact::observed + 12 + 4 + 12 <= kMaxModalModes);
    // In coupled mode leave room for 12 prompt partials, four extra string
    // modes and 12 body modes within the 48-mode bank.
    // Full 32+ mode voices carry 8 unison twins; reduced-mode voices carry up
    // to 6 twins (the 6-mode bank takes ModalBank's fast path) so the low-mode
    // 20-instance patch keeps its CPU budget without losing audible beating.
    // Sympathetic strings are shared in FeltPianoInstrument's bus.
    const int twinCap = (requested >= 32 || params.coupledHammer) ? kPianoTwinCount : std::min(6, kPianoTwinCount);
    const int twinCount = requested >= 2 ? std::min(twinCap, requested) : 0;
    Soundboard board;
    HammerContact hammer;
    if (params.coupledHammer) {
        board.prepare(midi_, bodyScale);
        hammer.strike(midi_, f0, stiffness, hammerPosition, vel, felt, pad);
    }
    std::array<double, kMaxModalModes> phases{};
    ModeSpec specs[kMaxModalModes];
    double weights[kMaxModalModes];
    ModeSpec twinSpecs[kPianoTwinCount];
    double twinWeights[kPianoTwinCount];
    int n = 0;
    int tn = 0;
    double sumAbs = 0.0;

    auto modeT60 = [this](int partialIndex, double fn) {
        return std::max(0.04, t60Fund_ /
                                 (1.0 + 0.14 * static_cast<double>(partialIndex) +
                                  0.45 * (fn / 4000.0) * (fn / 4000.0)));
    };
    // Unison detune grows from bass to treble, and with partial number: a
    // fraction of a hertz at the fundamental, up to a few hertz in the upper
    // partials. This is what gives a real piano its slow chorus and double decay.
    const double unisonLevelScale = clampd(static_cast<double>(params.unisonLevelScale), 0.0, 4.0);
    const double unisonDetuneScale = clampd(static_cast<double>(params.unisonDetuneScale), 0.0, 4.0);

    for (int k = 1; k <= requested && n < kMaxModalModes; ++k) {
        const double dk = static_cast<double>(k);
        // Anchor mode 1 exactly at f0, then stretch upper partials relative to it.
        const double fn = dk * f0 * std::sqrt((1.0 + stiffness * dk * dk) / (1.0 + stiffness));
        if (fn >= 0.45 * sr) {
            break;
        }
        const double comb = std::sin(kPi * dk * hammerPosition);
        const double ratio = fn / hammerCornerHz;
        const double hammerSpectrum = 1.0 / (1.0 + ratio * ratio);
        double weight = comb * hammerSpectrum / std::pow(dk, partialTilt);
        double bridgeLoss = 1.;
        if (params.coupledHammer) {
            const auto response = board.response(fn);
            const double highPass = fn / std::sqrt(fn * fn + 74. * 74.);
            const double treble = clampd((f0 - 115.) / 560., 0., 1.);
            // A small amount of direct attack reaches the bridge before
            // reflected pulses have modulated the pressure spectrum.
            const double direct = (.186 + .104 * hardness) * (.48 + .62 * vel + .33 * hardness);
            const double pressure = .079 + .921 * ((1. - direct) * hammer.magnitude[n] +
                                                   direct * hammerPressure(fn * contact * .41));
            weight *= highPass * response.magnitude * pressure /
                      (1. + (.012 + treble * .103) * (k-1));
            // Over the upper bridge passband more radiation comes from
            // transverse motion. Let the treble bloom on forceful strikes
            // without sharpening the body of very soft bass notes.
            const double bass = 1. - clampd((f0 - 90.) / 220., 0., 1.);
            const double presence = std::exp(-.85 * std::pow(std::log(fn / 2450.), 2.));
            const double edge = (.19 + .24 * hardness + .87 * vel * vel) * (1. - .55 * felt);
            const double bright = .46 * edge * (1. + bass) * presence;
            weight += bright * comb * std::sqrt(pressure) / std::pow(dk, .69);
            if (k == 1)
                weight *= 1. + (.38 + .29 * hardness) * (1. - .63 * bass);
            else
                weight *= 1. + .16 * (fn / (fn + 1100.) - .35);
            phases[n] = response.phase + hammer.phase[n] + .63 * std::sin(k * .963 + midi_ * .174);
            bridgeLoss = .16 + .84 * response.loss;
        }
        if (std::fabs(weight) < 1.0e-10) {
            weight = 0.0;
        }
        const double loss = params.coupledHammer ? bridgeLoss * (1. + (.022 + .021 * felt) * (k-1)) : 1.;
        const double mainT60 = modeT60(k - 1, fn) / loss;
        specs[n].frequencyHz = fn;
        specs[n].t60Seconds = mainT60;
        specs[n].amplitude = 0.0;
        weights[n] = weight;
        ++n;

        // A paired unison string: slightly sharp, slightly faster damping,
        // lower amplitude. Only the first eight partials get a twin, keeping
        // the extra modal work bounded (8 extra resonators at the default 32).
        if (k <= twinCount && tn < kPianoTwinCount) {
            const double detuneCents =
                (0.85 + 1.35 * registerPos) * (0.90 + 0.05 * dk) * unisonDetuneScale *
                (params.coupledHammer ? tuningSpread * (1.31 + .29 * std::sin(midi_ * .41)) : 1.);
            const double twinFn = fn * std::exp2(detuneCents / 1200.0);
            if (twinFn < 0.45 * sr) {
                // Wound bass strings approach a single course gradually.
                const double course = params.coupledHammer ? clampd((midi_ - 25.) / 23., .1, 1.) : 1.;
                weights[n - 1] = (1. - .36 * course) * weight;
                twinSpecs[tn].frequencyHz = twinFn;
                twinSpecs[tn].t60Seconds = std::max(0.035, mainT60 * 0.84);
                twinSpecs[tn].amplitude = 0.0;
                // Small deterministic imbalance between the two strings.
                const double imbalance = 0.92 + 0.16 * std::fabs(std::sin(static_cast<double>(midi_) * 0.37 + dk));
                twinWeights[tn] = 0.42 * weight * imbalance * unisonLevelScale * course;
                ++tn;
            }
        }
    }

    if (n == 0) {
        specs[0].frequencyHz = std::min(f0, 0.44 * sr);
        specs[0].t60Seconds = t60Fund_;
        weights[0] = 1.0;
        n = 1;
    }
    for (int i = 0; i < n; ++i) {
        sumAbs += std::fabs(weights[i]);
    }
    for (int i = 0; i < tn; ++i) {
        sumAbs += std::fabs(twinWeights[i]);
    }
    if (params.coupledHammer) {
        // Hold the tail up through the middle register. Energy and velocity
        // remain separate so playing quietly still changes the spectrum.
        double energy = 0;
        for (int i = 0; i < n; ++i) {
            const double pair = weights[i] + (i < tn ? twinWeights[i] : 0.);
            energy += pair * pair;
        }
        sumAbs = .23 * sumAbs + 1.86 * std::sqrt(energy);
    }
    if (sumAbs < 1.0e-12) {
        sumAbs = 1.0;
    }
    for (int i = 0; i < n; ++i) {
        specs[i].amplitude = weights[i] / sumAbs * outputLevel * velGain;
    }
    for (int i = 0; i < tn; ++i) {
        twinSpecs[i].amplitude = twinWeights[i] / sumAbs * outputLevel * velGain;
    }

    if (params.coupledHammer && requested >= 16) {
        // Vertical string motion transfers energy to the board quickly.
        // A slightly different stiffness and much shorter lifetime let the
        // bright impact yield to the longer-lived, nearly horizontal pair.
        // Fit in the existing modal storage, keeping the original tail level.
        const double level = outputLevel * velGain;
        const double energy = (.68 - .13 * hardness) * (.279 + .355 * vel) * (1. - .33 * felt);
        const int limit = std::min(12, n);
        for (int i = 0; i < limit && n < kMaxModalModes; ++i) {
            const double harmonic = i + 1;
            const double f = specs[i].frequencyHz * (1. + .00092 + stiffness * harmonic * harmonic * .085);
            if (f >= .445 * sr) break;
            const double load = std::sin(hammerPosition * kPi * harmonic);
            const double brightness = 1. / (1. + std::pow(f / (1.65 * hammerCornerHz), 2.));
            const double kick = i == 0 ? 1.13 + .17 * hardness : 1.;
            const double compression = .23 * hammerPressure(.64 * contact * f) +
                                       .77 * std::sqrt(hammer.magnitude[i]);
            const double amp = energy * load * brightness * compression * kick /
                               std::pow(harmonic, .52 + felt * .15);
            phases[n] = phases[i] + .97 * std::sin(2.6 * harmonic) + .53;
            specs[n++] = {f, amp * level, (.54 + .11 * felt) / (1. + .00029 * f)};
        }
        // A third, slightly flatter bridge polarization pulls against
        // the original pair. Damping differs between the two directions.
        for (int i = 0; i < std::min(4, limit); ++i) {
            const double shift = 1. - tuningSpread * .00115 * (1. + .08 * i);
            const double f = specs[i].frequencyHz * shift;
            const double amp = specs[i].amplitude * (.39 + .18 * registerPos) * clampd((midi_ - 38.) / 22., 0., 1.);
            phases[n] = phases[i] - .36;
            specs[n++] = {f, amp, .66 * specs[i].t60Seconds};
        }
        // The frame receives a dispersed impact with a much shorter decay
        // than the string. Contact location sets each mode's polarity.
        constexpr double wood[] = {78., 117., 149., 191., 264., 329., 421., 553.};
        const double impact = .09 * (1.43 - .2 * hardness);
        for (int i = 0; i < 8; ++i) {
            const double coupling = impact * std::cos(.092 * midi_ * (1 + i)) / (1. + .09 * i);
            const double freq = wood[i] * bodyScale;
            phases[n] = std::sin(2.93 * i + .5);
            specs[n++] = {freq, level * coupling, .39 / (1. + .0015 * freq)};
        }
        // Short string segments beyond the bridge ring briefly, especially
        // with less felt. Their lengths change more slowly than the scale of
        // the speaking strings. They stay fixed together with the frame.
        const double duplex = std::pow(f0 / 220., .37);
        const double edge = (.047 + .063 * hardness) * (.23 + .89 * vel) * (1. - .55 * felt);
        for (int i = 0; i < 4; ++i) {
            const double hz = (1520. + 710. * i) * duplex * (1. + .04 * std::sin(.74 * midi_ + 2.13 * i));
            const double amplitude = edge * clampd((.44 - hz / sr) * 20., 0., 1.) / (1. + .51 * i);
            phases[n] = .4 * i;
            specs[n++] = {std::min(.44 * sr, hz), level * amplitude, .28 + .185 * std::sin(midi_ * .32 + i)};
        }
    }
    bank_.configure(specs, n, sr, 1.0f);
    if (params.coupledHammer && requested >= 16) bank_.setFixedTail(12);
    if (tn > 0) {
        twinBank_.configure(twinSpecs, tn, sr, 1.0f);
    } else {
        // ModalBank::reset() keeps coefficients; clear the twin bank completely
        // so single-mode probes and mode-count diagnostics see zero twins.
        twinBank_.configure(nullptr, 0, sr, 1.0f);
    }
    if (appliedPitchRatio != 1.0) {
        pitchRatio_ = bank_.retune(appliedPitchRatio);
        if (tn > 0) {
            twinBank_.retune(pitchRatio_);
        }
    } else {
        pitchRatio_ = 1.0;
    }
    const uint64_t seed = mixSeed(params.strikeSeed ? params.strikeSeed : noteId,
                                  static_cast<uint64_t>(midi_) * 2654435761ULL);
    if (params.coupledHammer)
        bank_.triggerWithPhaseSpread(.129, mixSeed(0xe4f2ac76, static_cast<uint64_t>(midi_)), 1., phases);
    else
        bank_.trigger(1.0);
    if (tn > 0) {
        twinBank_.triggerWithPhaseSpread(
            clampd(static_cast<double>(params.twinPhaseRandom), 0.0, 1.0), seed, 1.0,
            params.coupledHammer ? std::span<const double>(phases) : std::span<const double>());
    }
    twinActive_ = tn > 0;

    // Soft hammer-contact rise: real felt hammers compress the string over a
    // few milliseconds; an instant modal step sounds synthetic and clicky.
    // Felt is compressed more at low velocity and springs back faster at high
    // velocity, so contact time and brightness open up together with dynamics.
    const double attackSeconds = params.coupledHammer ? (.00156 + .0058 * hammer.centroid) :
        (0.0008 + 0.0038 * std::pow(felt, 1.6) + 0.0007 * felt) * (1.32 - 0.62 * vel) *
        clampd(static_cast<double>(params.attackScale), 0.25, 4.0);
    attackTotal_ = std::max(1, static_cast<int>(std::lround(clampd(attackSeconds, 0.00035, 0.008) * sr)));
    attackRemaining_ = attackTotal_;

    // Slight constant-power pan based on register: low notes left, high notes
    // right. The detuned twin string is offset to the other side, so its
    // beating is heard as natural stereo movement instead of a mono wobble.
    const double spread = clampd(static_cast<double>(params.stereoSpread), 0.0, 4.0);
    const double pan = clampd((static_cast<double>(midi_) - 60.0) / 42.0, -1.0, 1.0) * 0.22 * spread;
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));
    // A continuous soundboard perspective replaces alternate-key panning.
    const double spreadSign = .90 + .10 * std::cos(.19 * midi_);
    const double twinPan = clampd(pan + spreadSign * 0.24 * spread, -0.65, 0.65);
    const double twinAngle = (twinPan + 1.0) * kPi * 0.25;
    twinPanL_ = static_cast<float>(std::cos(twinAngle));
    twinPanR_ = static_cast<float>(std::sin(twinAngle));

    // The last dampers become lighter toward the treble break. The open
    // top courses decay at the string rate even after the key is lifted.
    damperContact_ = params.coupledHammer ? clampf((92.f - midi_) / 6.f, 0.f, 1.f) : 1.f;
    releaseTime_ = clampd(params.releaseSeconds, 0.005, 2.0);
    lift_ = .5f;
    releaseCoeff_ = static_cast<float>(std::exp(-damperContact_ / (releaseTime_ * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (t60Fund_ * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);
    const bool noiseEnabled = params.hammerNoise && params.outputLevel > 0.0f;
    const double damperNoiseScale = clampd(static_cast<double>(params.damperNoiseScale), 0.0, 4.0);
    releaseNoiseLevel_ = noiseEnabled
        ? static_cast<float>((params.coupledHammer ? action * .018 * std::sqrt(sr / 48000.) : .050) *
                             velGain * (.45 + .55 * felt) * damperNoiseScale * damperContact_)
        : 0.0f;
    releaseNoiseActive_ = false;

    // Hammer/damper RNG is always seeded so either noise layer is deterministic.
    rng_ = SplitMix64(seed);
    keyBedDelay_ = 0;
    if (noiseEnabled && params.coupledHammer) {
        // The key bottoms out after escapement. Travelling faster shortens
        // the delay and compresses the felt stop. The two case resonances
        // are fixed to the action, independent of later pitch bends.
        keyBedDelay_ = std::max(1, static_cast<int>(sr * (.006 + .019 * (1. - vel))));
        const double energy = (1.31 + .4 * hardness) * velGain * outputLevel * params.hammerNoiseLevel;
        keyBed_[0].strike(sr, 126. + 19. * registerPos, .015, .418 * energy);
        keyBed_[1].strike(sr, 308. + 35. * registerPos, .009, .257 * energy);
    }
    if (noiseEnabled) {
        hammerActive_ = true;
        noiseEnv_ = 1.0f;
        const double noiseDecaySeconds = params.coupledHammer ? .017 + .009 * felt : 0.0045 + 0.0030 * felt + 0.0020 * (1.0 - vel);
        noiseDecay_ = static_cast<float>(std::exp(-1.0 / (noiseDecaySeconds * sr)));
        noiseGain_ = params.hammerNoiseLevel * static_cast<float>(velGain *
            (params.coupledHammer ? action * outputLevel * 1.43 * std::sqrt(sr/48000.) : 1.));
        noiseLp1_ = 0.0f;
        noiseLp2_ = 0.0f;
        const double noiseCut1 = (params.coupledHammer ? 1150. : 900.) + 2600.0 * vel * (1.0 - 0.55 * felt);
        const double noiseCut2 = 180.0 + 220.0 * (1.0 - 0.40 * felt);
        noiseA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * noiseCut1 / sr));
        noiseA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * noiseCut2 / sr));
        noiseBrushGain_ = static_cast<float>((params.coupledHammer ? .59 : .72) - .22 * felt);
        noiseThumpGain_ = static_cast<float>((params.coupledHammer ? .59 : .45) + .35 * felt);
        noiseAttackTotal_ = std::max(1, static_cast<int>(std::lround(0.0008 * sr)));
        noiseAttackRemaining_ = noiseAttackTotal_;
    } else {
        hammerActive_ = false;
        noiseEnv_ = 0.0f;
    }
}

void FeltPianoVoice::markSustained() {
    if (active_ && ghostFadeRemaining_ == 0 && !releasing_) {
        sustained_ = true;
    }
}

// Re-pedalling catches the remaining energy without resetting the envelope.
void FeltPianoVoice::damper(float depth, float lift) {
    // The dampers lose contact continuously as the rail rises. Match
    // both the value and the slope at the sustain switch (CC64 = 64).
    const double travel = clampd(2. * depth, 0., 1.);
    const double area = 1. - travel * travel * (3. - 2. * travel);
    const double load = area / (1. + 1.35 * travel * travel);
    if (!releasing_) {
        lift_ = lift;
        releaseNoiseLevel_ *= (.5f + lift) * static_cast<float>(std::sqrt(load));
        release();
    }
    const double time = releaseTime_ * (1.35 - .7 * lift_);
    releaseCoeff_ = static_cast<float>(std::exp(-damperContact_ * load / (time * sampleRate_)));
}

void FeltPianoVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0 && !releasing_) {
        sustained_ = false;
        releasing_ = true;
        if (releaseNoiseLevel_ > 0.0f) {
            releaseNoiseActive_ = true;
            releaseNoiseEnv_ = 1.0f;
            releaseNoiseGain_ = releaseNoiseLevel_;
            releaseNoiseDecay_ = static_cast<float>(std::exp(-1.0 / (0.018 * sampleRate_)));
            releaseNoiseLp1_ = 0.0f;
            releaseNoiseLp2_ = 0.0f;
            releaseNoiseA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 1400.0 / sampleRate_));
            releaseNoiseA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 220.0 / sampleRate_));
            releaseNoiseAttackTotal_ =
                std::max(1, static_cast<int>(std::lround(0.0007 * sampleRate_)));
            releaseNoiseAttackRemaining_ = releaseNoiseAttackTotal_;
        }
    }
}

void FeltPianoVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    sustained_ = false;
    active_ = true;
}

void FeltPianoVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    pitchRatio_ = bank_.retune(pitchRatio);
    if (twinActive_) {
        twinBank_.retune(pitchRatio_);
    }
}

float FeltPianoVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void FeltPianoVoice::addSamples(float* left, float* right, int frames) {
    if (!active_ || frames <= 0) {
        return;
    }

    // Steady state (no attack, hammer/release noise, ghost fade or release):
    // render in small blocks so the modal and body state stay in registers and
    // the mix loop does not reload voice state per sample. The arithmetic
    // matches the general path below, so the output stays bit-identical.
    if (attackRemaining_ == 0 && !hammerActive_ && !releaseNoiseActive_ &&
        ghostFadeRemaining_ == 0 && !releasing_) {
        constexpr int kChunk = 256;
        alignas(32) float mainTmp[kChunk];
        alignas(32) float twinTmp[kChunk];
        const bool twin = twinActive_;
        const float panL = panL_;
        const float panR = panR_;
        const float twinPanL = twinPanL_;
        const float twinPanR = twinPanR_;
        const float releaseGain = releaseGain_;
        const float levelDecay = levelDecay_;
        float level = levelEstimate_;
        uint64_t age = ageSamples_;
        int offset = 0;
        while (offset < frames) {
            const int n = std::min(kChunk, frames - offset);
            bank_.renderBlock(mainTmp, n);
            for (int i = 0; i < n; ++i) {
                mainTmp[i] = body_.process(mainTmp[i]);
            }
            if (twin) {
                twinBank_.renderBlock(twinTmp, n);
                for (int i = 0; i < n; ++i) {
                    twinTmp[i] = twinBody_.process(twinTmp[i]);
                }
            }
            for (int i = 0; i < n; ++i) {
                // The explicit +0.0f keeps the general path's signed-zero
                // behaviour for mainTmp; the whole chunk is rendered before
                // the level/non-finite check, matching the block semantics.
                const float zeroNoise = 0.0f;
                const float sample = (mainTmp[i] + zeroNoise) * releaseGain;
                const float twinOut = (twin ? twinTmp[i] : 0.0f) * releaseGain;
                if (!std::isfinite(sample) || !std::isfinite(twinOut)) {
                    active_ = false;
                    levelEstimate_ = level;
                    ageSamples_ = age;
                    return;
                }
                left[offset + i] += sample * panL + twinOut * twinPanL;
                right[offset + i] += sample * panR + twinOut * twinPanR;
                ++age;
                level *= levelDecay;
                if (level < 1.0e-7f) {
                    active_ = false;
                    levelEstimate_ = level;
                    ageSamples_ = age;
                    return;
                }
            }
            offset += n;
        }
        levelEstimate_ = level;
        ageSamples_ = age;
        return;
    }

    for (int i = 0; i < frames; ++i) {
            // Main string group first, through the driven soundboard resonances.
            float mainSample = body_.process(bank_.processSample());
            float twinSample = twinActive_ ? twinBody_.process(twinBank_.processSample()) : 0.0f;

            float attackGain = 1.0f;
            if (attackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(attackRemaining_) /
                                          static_cast<float>(attackTotal_);
                attackGain = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                --attackRemaining_;
            }
            mainSample *= attackGain;
            twinSample *= attackGain;

            float noise = 0.0f;
            if (hammerActive_) {
                const float white = rng_.bipolar();
                noiseLp1_ += noiseA1_ * (white - noiseLp1_);
                noiseLp2_ += noiseA2_ * (noiseLp1_ - noiseLp2_);
                float attack = 1.0f;
                if (noiseAttackRemaining_ > 0) {
                    const float p = 1.0f - static_cast<float>(noiseAttackRemaining_) /
                                              static_cast<float>(noiseAttackTotal_);
                    attack = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                    --noiseAttackRemaining_;
                }
                // Felt is a soft low thud plus a little surface brush, not a hiss.
                noise += (noiseBrushGain_ * (noiseLp1_ - noiseLp2_) + noiseThumpGain_ * noiseLp2_) *
                         noiseEnv_ * noiseGain_ * 1.6f * attack;
                if (keyBedDelay_ > 0) {
                    if (ageSamples_ >= static_cast<uint64_t>(keyBedDelay_))
                        noise += keyBed_[0].tick() + keyBed_[1].tick();
                }
                noiseEnv_ *= noiseDecay_;
                if (noiseEnv_ < 1.0e-5f) {
                    hammerActive_ = false;
                }
            }
            if (releaseNoiseActive_) {
                const float white = rng_.bipolar();
                releaseNoiseLp1_ += releaseNoiseA1_ * (white - releaseNoiseLp1_);
                releaseNoiseLp2_ += releaseNoiseA2_ * (releaseNoiseLp1_ - releaseNoiseLp2_);
                float attack = 1.0f;
                if (releaseNoiseAttackRemaining_ > 0) {
                    const float p = 1.0f - static_cast<float>(releaseNoiseAttackRemaining_) /
                                              static_cast<float>(releaseNoiseAttackTotal_);
                    attack = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                    --releaseNoiseAttackRemaining_;
                }
                noise += (0.68f * (releaseNoiseLp1_ - releaseNoiseLp2_) + 0.52f * releaseNoiseLp2_) *
                         releaseNoiseEnv_ * releaseNoiseGain_ * 1.4f * attack;
                releaseNoiseEnv_ *= releaseNoiseDecay_;
                if (releaseNoiseEnv_ < 1.0e-4f) {
                    releaseNoiseActive_ = false;
                }
            }

            float sample = (mainSample + noise) * releaseGain_;
            float twinOut = twinSample * releaseGain_;

            bool ghostDone = false;
            if (ghostFadeRemaining_ > 0) {
                const float g = ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
                sample *= g;
                twinOut *= g;
                --ghostFadeRemaining_;
                ghostDone = (ghostFadeRemaining_ == 0);
            }

            if (!std::isfinite(sample) || !std::isfinite(twinOut)) {
                active_ = false;
                return;
            }

            left[i] += sample * panL_ + twinOut * twinPanL_;
            right[i] += sample * panR_ + twinOut * twinPanR_;
            if (ghostDone) {
                active_ = false;
                return;
            }

            if (releasing_) {
                releaseGain_ *= releaseCoeff_;
                if (releaseGain_ < 1.0e-5f) {
                    active_ = false;
                    return;
                }
            }
            ++ageSamples_;
            levelEstimate_ *= levelDecay_;
            if (levelEstimate_ < 1.0e-7f && ghostFadeRemaining_ == 0) {
                active_ = false;
                return;
            }
    }
}

FeltPianoInstrument::FeltPianoInstrument(double sampleRate, int maxVoices, FeltPianoParams params)
    : Base(sampleRate, maxVoices, params) {
    bus_.prepare(this->sampleRate());
    bus_.setTuningTable(TuningTable::TwelveTet);
    bus_.setLevel(this->params().sympatheticLevel);
    bus_.setPedal(false);
}

void FeltPianoInstrument::prepare(double sampleRate) {
    Base::prepare(sampleRate);
    bus_.prepare(this->sampleRate());
    bus_.setLevel(this->params().sympatheticLevel);
    bus_.setPedal(false);
    sustainDown_ = false;
}

void FeltPianoInstrument::reset() {
    Base::reset();
    bus_.reset();
    bus_.setPedal(false);
    sustainDown_ = false;
}

void FeltPianoInstrument::setParams(const FeltPianoParams& params) {
    Base::setParams(params);
    bus_.setLevel(this->params().sympatheticLevel);
}

void FeltPianoInstrument::setBusTuningTable(TuningTable table) {
    bus_.setTuningTable(table);
}

void FeltPianoInstrument::setSustainPedal(bool down) {
    if (sustainDown_ == down) {
        return;
    }
    sustainDown_ = down;
    bus_.setPedal(down);
    if (!down) {
        for (auto& voice : voices_) {
            if (voice.isActive() && voice.isSustained()) {
                voice.release();
            }
        }
    }
}

void FeltPianoInstrument::setPedalDepth(float depth) {
    depth = std::clamp(depth, 0.f, 1.f);
    setSustainPedal(depth >= .5f);
    bus_.setDepth(depth);
    for (auto& v : voices_)
        if (v.isActive() && v.isReleasing()) v.damper(depth, .5f);
}

void FeltPianoInstrument::releaseKey(uint64_t id, float depth, float lift) {
    for (auto& v : voices_)
        if (v.isActive() && v.noteId() == id) v.damper(depth, lift);
}

int FeltPianoInstrument::sustainedVoiceCount() const {
    int count = 0;
    for (const auto& voice : voices_) {
        if (voice.isActive() && voice.isSustained()) {
            ++count;
        }
    }
    return count;
}

int FeltPianoInstrument::noteOff(uint64_t noteId) {
    if (!sustainDown_) {
        return Base::noteOff(noteId);
    }
    int held = 0;
    for (auto& voice : voices_) {
        if (voice.isActive() && voice.noteId() == noteId && !voice.isReleasing()) {
            voice.markSustained();
            ++held;
        }
    }
    return held;
}

void FeltPianoInstrument::allNotesOff(bool immediate) {
    Base::allNotesOff(immediate);
    if (immediate) {
        bus_.reset();
    }
}

void FeltPianoInstrument::addSamples(float* left, float* right, int frames) {
    if (frames <= 0) {
        return;
    }
    if (activeVoiceCount() == 0 && activeGhostCount() == 0 && !bus_.isActive()) {
        return;
    }
    if (!bus_.enabled()) {
        Base::addSamples(left, right, frames);
        return;
    }
    constexpr int kChunk = 256;
    alignas(32) float dryL[kChunk];
    alignas(32) float dryR[kChunk];
    int offset = 0;
    while (offset < frames) {
        const int n = std::min(kChunk, frames - offset);
        for (int i = 0; i < n; ++i) {
            dryL[i] = 0.0f;
            dryR[i] = 0.0f;
        }
        Base::addSamples(dryL, dryR, n);
        if (bus_.enabled()) {
            bus_.addSamples(dryL, dryR, n);
        }
        for (int i = 0; i < n; ++i) {
            left[offset + i] += dryL[i];
            right[offset + i] += dryR[i];
        }
        offset += n;
    }
}

std::size_t FeltPianoInstrument::memoryBytes() const {
    return Base::memoryBytes() + (sizeof(FeltPianoInstrument) - sizeof(Base));
}

} // namespace proto
