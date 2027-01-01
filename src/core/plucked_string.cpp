#include "core/plucked_string.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace proto {

namespace {
constexpr float kSqrtHalf = 0.7071067811865475f;

constexpr BodyResonanceSpec kPluckBody[] = {
    {105.0, 2.1, 0.50f}, // harp/guitar body air/wood low
    {215.0, 1.8, 0.46f},
    {430.0, 1.6, 0.42f},
    {900.0, 1.3, 0.28f},
};

double pluckT60Design(int midi, double decayScale) {
    const double base = 4.5 * std::exp2(-((static_cast<double>(midi) - 45.0) / 24.0));
    return std::clamp(base, 1.0, 6.5) * std::clamp(decayScale, 0.25, 2.0);
}

// Keeps the plucked-string pitch inside what the prepared ring can hold: the
// period must stay at or below maxBufferSize - 8 samples so the calibrated
// loop delay fits, and the fundamental must stay below 0.4 * sampleRate.
// Normal 12-TET notes (ratio 1.0) always pass through unchanged.
double clampPluckPitchRatio(double ratio, int midi, int maxBufferSize, double sampleRate) {
    const double baseHz = midiToHz(static_cast<double>(midi));
    if (!(baseHz > 0.0) || !(sampleRate > 0.0)) {
        return 1.0;
    }
    const double minRatio = sampleRate /
                            (static_cast<double>(std::max(16, maxBufferSize - 8)) * baseHz);
    const double maxRatio = std::max(minRatio, 0.4 * sampleRate / baseHz);
    double r = (std::isfinite(ratio) && ratio > 0.0) ? ratio : 1.0;
    r = std::max(r, minRatio);
    r = std::min(r, maxRatio);
    return r;
}
} // namespace

int PluckedStringVoice::nextPowerOfTwo(int value) {
    int p = 1;
    while (p < value) {
        p <<= 1;
    }
    return p;
}

void PluckedStringVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double fMin = midiToHz(0.0); // MIDI 0, ~8.176 Hz
    const int neededBuffer = static_cast<int>(std::ceil(sampleRate_ / fMin)) + 16;
    maxBufferSize_ = nextPowerOfTwo(std::max(1024, neededBuffer));
    // Keep the maximum ring capacity committed once so a later high-note
    // start() never allocates or page-faults inside the render path. start()
    // shrinks the logical ring to the active note's pitch, so an active voice
    // touches only a small part of this buffer during interleaved rendering.
    if (buffer_.capacity() < static_cast<size_t>(maxBufferSize_) ||
        buffer_.size() != static_cast<size_t>(maxBufferSize_)) {
        buffer_.assign(static_cast<size_t>(maxBufferSize_), 0.0f);
    } else {
        std::fill(buffer_.begin(), buffer_.end(), 0.0f);
    }
    bufferSize_ = maxBufferSize_;
    bufferMask_ = bufferSize_ - 1;

    // The excitation delay line only needs half the lowest period plus margin;
    // allocating the full ring size here wasted ~20 KB per voice and ghost.
    const int neededRing = static_cast<int>(std::ceil(0.5 * sampleRate_ / fMin)) + 8;
    if (excBuffer_.size() != static_cast<size_t>(neededRing)) {
        excBuffer_.assign(static_cast<size_t>(neededRing), 0.0f);
    } else {
        std::fill(excBuffer_.begin(), excBuffer_.end(), 0.0f);
    }

    body_.prepare(sampleRate_);
    body_.configure(kPluckBody, static_cast<int>(sizeof(kPluckBody) / sizeof(kPluckBody[0])), 0.17f);

    active_ = false;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    writePos_ = 0;
    loopGain_ = 0.99f;
    delaySamples_ = 100.0;
    delayInt_ = 100;
    delayFrac_ = 0.0f;
    allpassCoeff_ = 0.0f;
    prevApY_ = 0.0f;
    dampingCoeff_ = 0.2f;
    prevRaw_ = 0.0f;
    excGain_ = 0.0f;
    excNoiseLpState_ = 0.0f;
    excNoiseLpCoeff_ = 1.0f;
    excNoiseMix_ = 1.0f;
    excPulseSamples_ = 1;
    t60_ = 4.0;
    pitchRatio_ = 1.0;
    targetPitchRatio_ = 1.0;
    dampingParam_ = 0.55;
    baseFrequencyHz_ = 0.0;
    baseDampingCoeff_ = 0.2;
    pitchGlideDrop_ = 0.0;
    pitchGlideElapsed_ = 0;
    pitchGlideTotal_ = 1;
    pickNoiseActive_ = false;
    pickGain_ = pickEnv_ = 0.0f;
    pickDecay_ = 1.0f;
    pickLp1_ = pickLp2_ = 0.0f;
    pickA1_ = pickA2_ = 0.0f;
    pickAttackRemaining_ = 0;
    pickAttackTotal_ = 1;
    panL_ = panR_ = kSqrtHalf;
    radSideGain_ = 0.0f;
    radHpCoeff_ = 1.0f;
    radHpState_ = 0.0f;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    rng_ = SplitMix64{};
    excRingLength_ = 1;
    excNear_ = 0;
    excFar_ = 1;
    excPos_ = 0;
    excNoiseSamples_ = 0;
    excTotalSamples_ = 0;
    cleanProbe_ = false;
    displacement_ = false;
    probeFrequencyHz_ = 1000.0;
    probeDriveAmp_ = 0.0;
    probePhase_ = 0.0;
    probeRampGain_ = 0.0f;
    probeRampInc_ = 0.0f;
}

void PluckedStringVoice::calibrateLoop(double f0, double dampingCoeff, double t60Target) {
    const double sr = sampleRate_;
    const double w = kTwoPi * f0 / sr;
    const double period = sr / f0; // samples per period
    const double d = dampingCoeff;

    using cd = std::complex<double>;
    const cd z(std::cos(w), -std::sin(w)); // e^{-jw}
    cd loopFilter = d + (1.0 - d) * 0.5 * (1.0 + z);
    if (displacement_) {
        // A stiff wire returns short waves earlier than the fundamental.
        // Match the first-order allpass's small-frequency phase curvature
        // to f_n/f_1 = n (1 + B(n^2 - 1)/2). For DC delay D this gives
        // D^3 - D = 6 B period / w^2. Re-tune the full loop below.
        const double b = clampd(.000059 * std::sqrt(f0 / 260.), .000024, .00021);
        const double target = 6. * b * period / (w*w);
        double delay = 1. + std::cbrt(target);
        for (int i = 0; i < 5; ++i)
            delay -= (delay*delay*delay - delay - target) / (3.*delay*delay - 1.);
        dispersion_ = static_cast<float>((1. - delay) / (1. + delay));
        const double a = dispersion_;
        loopFilter = ((1. - d) / (1. - d*z)) * ((a + z) / (1. + a*z));
    }

    // Solve the phase condition directly. After the damping filter's
    // phase delay, the remaining fractional phase is 2 atan(f tan(w/2))
    // for an allpass with coefficient (1-f)/(1+f). Inverting it avoids
    // dozens of complex divisions for each sample-rate or pitch update.
    const double total = clampd(period + std::arg(loopFilter)/w, 1., bufferSize_ - 4.);
    // A fractional delay just above zero puts the allpass pole near
    // -1. A moving read head can then leave a long Nyquist whistle.
    // Borrow one whole sample around the boundary so the allpass always
    // has room to settle. Stay below its pi-radian phase limit at the top.
    const double margin = displacement_ ? std::min(.39, .43 * period - 1.) : 0.;
    const double i0 = std::max(1., std::floor(total - margin));
    const double frac = std::tan(.5*w*(total-i0)) / std::tan(.5*w);
    const double q = i0 + frac;
    const double a = (1. - frac) / (1. + frac);
    const double magProduct = std::max(1.0e-3, std::abs(loopFilter)); // all-pass magnitude is 1
    const double targetGain = std::pow(10.0, -3.0 / (f0 * t60Target));
    loopGain_ = static_cast<float>(std::min(0.99995, targetGain / magProduct));
    delaySamples_ = q;
    delayInt_ = static_cast<int>(i0);
    delayFrac_ = static_cast<float>(frac);
    allpassCoeff_ = static_cast<float>(a);
}

double PluckedStringVoice::dampingForLoop(double f0, double dampingParam, double t60Target) const {
    if (displacement_) {
        // One physical loss curve at every render rate. A pole b has
        // |H|^-2 = 1 + 4 b sin²(w/2) / (1-b)². Scale that coefficient
        // with rate² so that the loss at a given frequency stays put.
        const double d = dampingParam, d2 = d*d;
        const double rate = sampleRate_ / 48000.;
        const double strength = .024 + .255*d2 + .82*d2*d2*d2;
        const double loss = strength * std::sqrt(210. / f0) * rate * rate;
        const double gain = std::pow(10., -3. / (f0 * t60Target));
        const double w = kPi * f0 / sampleRate_;
        // Keep the fundamental attainable without amplifying DC.
        const double limit = std::max(0., (.9999 / (gain*gain) - 1.) / (4.*std::sin(w)*std::sin(w)));
        const double root = std::sqrt(1. + 4. * std::min(loss, limit));
        return (root - 1.) / (root + 1.);
    }
    // The loop filter is d*raw + (1-d)*average(raw[n], raw[n-1]); its loss at
    // the fundamental falls as d approaches 1. Scale the averaging weight down
    // for high notes so a short high-string period does not lose the
    // fundamental to the low-pass on every round trip.
    const double w = kTwoPi * f0 / sampleRate_;
    const double pitchDamping = clampd(440.0 / std::max(f0, 1.0), 0.05, 2.0);
    double avgWeight = clampd(0.5 * dampingParam * pitchDamping, 0.0, 0.5);
    // The filter magnitude at f0 must stay above the designed per-period loop
    // gain, otherwise loopGain clamps and the string decays faster than
    // designed (the old high-register failure). Reduce the averaging weight
    // just enough when a short high-pitch period needs it.
    const double targetGain = std::pow(10.0, -3.0 / (f0 * t60Target));
    // |(1-m)+m z^-1|^2 = 1 - 4m(1-m) sin^2(w/2), 0 <= m <= .25.
    const double required = std::min(1., targetGain / .9995);
    const double sinHalf = std::sin(.5*w);
    const double discriminant = 1. - (1. - required*required) / (sinHalf*sinHalf);
    if (discriminant > 0.)
        avgWeight = std::min(avgWeight, 1. - std::sqrt(discriminant));
    return 1.0 - avgWeight;
}

// The bridge cannot radiate an alternating-sample vibration. Roll off
// the last octave at the pickup, outside the pitch-defining feedback
// path. Symmetric FIR with response 1 - sin^6(omega/2) and unity DC.
float PluckedStringVoice::bridgeForce(float current) {
    if (!displacement_) return current;
    const auto& h = bridge_;
    const float sample = ((current + h[5]) - 6.f*(h[0] + h[4]) +
                          15.f*(h[1] + h[3]) + 44.f*h[2]) * (1.f / 64.f);
    for (int i = 5; i > 0; --i) bridge_[i] = bridge_[i-1];
    bridge_[0] = current;
    return sample;
}

float PluckedStringVoice::filterReturn(float raw, float& history) {
    if (!displacement_) {
        const float avg = .5f * (raw + history);
        history = raw;
        return dampingCoeff_ * raw + (1.f - dampingCoeff_) * avg;
    }
    history = raw + dampingCoeff_ * (history - raw);
    const float wave = dispersion_ * history + dispersionState_;
    dispersionState_ = history - dispersion_ * wave;
    return wave;
}

void PluckedStringVoice::tuneCross(double hz) {
    for (size_t i = 0; i < cross_.size(); ++i) {
        const double k = i + 1.;
        const double ratio = 1. - .00165 + .00012 * k * k;
        const double frequency = hz * k * ratio;
        const double radius = std::exp(-std::log(1000.) * (.91 + .31*i) / (sampleRate_ * t60_));
        const double omega = kTwoPi * std::min(.45, frequency / sampleRate_);
        auto& m = cross_[i];
        m.c = radius * std::cos(omega);
        m.s = radius * std::sin(omega);
        m.weight = static_cast<float>(clampd((.45 - frequency/sampleRate_)/.05, 0., 1.));
    }
}

float PluckedStringVoice::radiation(float& main, float hp, float amount) {
    if (!displacement_) return hp * amount;
    const float polar = cross_[0].tick() + cross_[1].tick() + cross_[2].tick();
    // Both planes radiate into the plate. The more weakly coupled
    // string plane outlasts the first, including in a mono fold.
    main += .29f * polar;
    return (polar + .11f * hp) * amount;
}

void PluckedStringVoice::start(uint64_t noteId, int midi, float velocity, const PluckedStringParams& params,
                               double pitchRatio) {
    active_ = true;
    releasing_ = false;
    cleanProbe_ = false;
    displacement_ = params.displacement;
    bridge_.fill(0.f);
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    releaseGain_ = 1.0f;
    BodyResonanceSpec bodySpecs[8];
    const float bodyMix = std::isfinite(params.bodyMix) ? clampf(params.bodyMix, 0.0f, 1.0f) : 0.17f;
    const float bodyScale = std::isfinite(params.bodyScale) ? clampf(params.bodyScale, 0.25f, 4.0f) : 1.0f;
    for (int i = 0; i < 4; ++i) {
        bodySpecs[i] = kPluckBody[i];
        bodySpecs[i].gain *= bodyScale;
    }
    if (displacement_) {
        // A small set of asymmetric plate and bridge resonances. Keep
        // these fixed when the player bends or damps a string.
        bodySpecs[4] = {296., 8.4, .43f * bodyScale};
        bodySpecs[5] = {739., 11.7, .61f * bodyScale};
        bodySpecs[6] = {1413., 8.9, .89f * bodyScale};
        bodySpecs[7] = {2146., 7.3, 1.13f * bodyScale};
    }
    body_.configure(bodySpecs, displacement_ ? 8 : 4, bodyMix);

    const double sr = sampleRate_;
    const double baseHz = midiToHz(static_cast<double>(midi_));
    pitchRatio_ = clampPluckPitchRatio(pitchRatio, midi_, maxBufferSize_, sr);
    targetPitchRatio_ = pitchRatio_;
    const double f0 = baseHz * pitchRatio_;
    baseFrequencyHz_ = f0;
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double velGain = std::pow(vel, 1.25);
    const double out = clampd(static_cast<double>(params.outputLevel), 0.0, 2.0) * velGain;
    const double period = sr / f0;
    const double noiseMix = clampd(static_cast<double>(params.pickNoiseMix), 0.0, 1.0);
    const double toneScale = clampd(static_cast<double>(params.pickToneScale), 0.05, 4.0);
    const double pickWidth = clampd(params.pickWidth, 0.005, 0.5);
    const double pickWidthTone = 0.015 / pickWidth;

    // Harder plucks sound brighter: the string's high modes see less damping.
    dampingParam_ = clampd(static_cast<double>(params.damping) - 0.20 * (vel - 0.50), 0.0, 1.0);
    t60_ = pluckT60Design(midi_, static_cast<double>(params.decayScale));
    // Size the logical ring to the active note's period (power of two plus
    // margin). Capacity stays at maxBufferSize_, so this never allocates.
    const int activeSize = std::min(
        maxBufferSize_, nextPowerOfTwo(std::max(64, static_cast<int>(std::ceil(period)) + 8)));
    bufferSize_ = activeSize;
    bufferMask_ = activeSize - 1;

    const double d = dampingForLoop(f0, dampingParam_, t60_);
    baseDampingCoeff_ = d;
    // Real string tension is slightly higher during the first cycles of a
    // plucked note: start a few cents sharp and settle to exact pitch in 40 ms.
    pitchGlideDrop_ = 0.003 + 0.008 * std::pow(vel, 1.5);
    if (displacement_) {
        const double pull = params.touch == PluckTouch::Muted ? 1.51 :
                            params.touch == PluckTouch::Nail ? .78 : 1.;
        pitchGlideDrop_ *= pull * clampd(std::sqrt(195. / f0), .43, 1.63);
    }
    pitchGlideTotal_ = std::max(1, static_cast<int>(std::lround(0.050 * sr)));
    pitchGlideElapsed_ = 0;
    calibrateLoop(f0 * (1.0 + pitchGlideDrop_), d, t60_);
    dampingCoeff_ = static_cast<float>(d);

    buffer_.resize(static_cast<size_t>(bufferSize_));
    std::fill(buffer_.begin(), buffer_.end(), 0.0f);
    writePos_ = 0;
    prevRaw_ = 0.0f;
    prevApY_ = 0.0f;

    const double pos = clampd(static_cast<double>(params.pluckPosition), 0.05, 0.5);
    const double comb = std::max(1., pos * period);
    int M = static_cast<int>(comb);
    combFraction_ = static_cast<float>(comb - M);
    previousTap_ = 0;
    M = std::max(1, std::min(M, static_cast<int>(excBuffer_.size()) - 2));
    excRingLength_ = M + 1;
    excNear_ = 0;
    excFar_ = 1;
    for (int i = 0; i < excRingLength_; ++i) {
        excBuffer_[static_cast<size_t>(i)] = 0.0f;
    }
    excNoiseSamples_ = std::max(4, static_cast<int>(std::ceil(period)));
    excTotalSamples_ = excNoiseSamples_ + M + 1;
    excPos_ = 0;
    // Pick/finger softness band-limits the excitation noise instead of feeding
    // full-band white noise into the loop.
    const double excCutoff =
        clampd((500.0 + 6200.0 * vel * (1.0 - 0.60 * dampingParam_)) * toneScale, 350.0, 0.42 * sr);
    excNoiseLpCoeff_ = static_cast<float>(1.0 - std::exp(-kTwoPi * excCutoff / sr));
    excNoiseLpState_ = 0.0f;
    excNoiseMix_ = static_cast<float>(noiseMix);
    // Interpolate between two adjacent window lengths. A one-sample
    // rounding change in the pulse used to create a register boundary.
    excPulseSamples_ = clampd(pickWidth * period, 1., comb);

    excGain_ = static_cast<float>(out);
    rng_ = SplitMix64(mixSeed(params.strikeSeed ? params.strikeSeed : noteId, static_cast<uint64_t>(midi_) * 2654435761ULL + 41ULL));

    // A consistent finger contact under the varying pick grain, only
    // where the loop is too long to contribute to the first 30 ms.
    contact_ = SplitMix64(mixSeed(0x57495245ULL, static_cast<uint64_t>(midi_)));
    contactBlend_ = static_cast<float>(.86 * clampd((period / sr - .022) / .008, 0., 1.));
    const bool nail = params.touch == PluckTouch::Nail;
    const bool muted = params.touch == PluckTouch::Muted;
    if (displacement_) {
        // A string drawn aside at p has two straight segments. The odd
        // continuation of that shape drives the travelling loop. A finite
        // finger pad rounds the corner. A smaller force pulse adds the
        // sharper edge of a nail without overwhelming the first harmonic.
        const double force = clampd(.36 * vel + .20 * (1. - dampingParam_) +
                                     .22 * pickWidthTone * toneScale, .1, 1.);
        const double height = out * (.229 + .038 * force);
        const double pad = muted ? 3.1 : nail ? 1.32 : 2.13;
        const double width = std::min(.75 * pos, std::max(1. / period, pickWidth * pad));
        auto shape = [&](double t) {
            t -= std::floor(t);
            const double x = t <= .5 ? 2. * t : 2. * (1. - t);
            const double d = x - pos;
            const double corner = std::abs(d) < width ?
                .5 * (width + d*d/width) : std::abs(d);
            const double y = 1. + .5 * ((1.-2.*pos)*d - corner) / (pos*(1.-pos));
            // Bridge force follows the slope at the termination. Mixing
            // slope with displacement makes a nail speak more sharply.
            const double slope = .5 - pos - .5 * clampd(d / width, -1., 1.);
            const double edge = (.10 + 1.37*force*force) * (1. - .58*dampingParam_) *
                                (muted ? .57 : nail ? .99 : .70);
            return (t <= .5 ? y : -y) + edge * slope;
        };
        const double increment = (1. + pitchGlideDrop_) / period;
        // Start with zero bridge excursion. Fill just the occupied history
        // plus the allpass predecessor, inside the already prepared ring.
        for (int i=0; i<=delayInt_; ++i)
            buffer_[(i-1-delayInt_)&bufferMask_] = static_cast<float>(
                height * shape((i-1+delayFrac_)*increment));
        prevApY_ = prevRaw_ = static_cast<float>(height * shape(-increment));
        dispersionState_ = prevRaw_ * (1.f - dispersion_);
        // The wire springs clear at a finite velocity. More of that
        // impulse survives a hard nail than the yielding pad of a finger.
        excGain_ *= static_cast<float>((.074 + .23*force*force) * (muted ? .61 : nail ? 1.24 : 1.));
        for (size_t i=0; i<cross_.size(); ++i) {
            auto& m = cross_[i];
            const double k = i+1.;
            m.x = .26 * height * std::sin(kPi*k*pos) / (k*k*std::sin(kPi*pos));
            m.y = 0;
        }
        tuneCross(f0);
    }

    // Direct pick/finger transient, before the first loop period arrives.
    pickNoiseActive_ = true;
    pickEnv_ = 1.0f;
    const double transient = params.pickTransient >= 0 ? clampd(params.pickTransient, 0., 1.) : noiseMix;
    pickGain_ = static_cast<float>(out * (0.07 + 0.17 * vel) *
                                   (0.65 + 0.35 * (1.0 - dampingParam_)) * transient);
    contactWaves_.stop();
    releaseState_ = muteDrive_ = 0;
    if (displacement_) {
        const double bite = nail ? 1. : muted ? .21 : .45;
        const double wound = clampd((65. - midi_) / 31., 0., 1.);
        const double drive = out * transient * (.61 + .63 * vel);
        pickGain_ *= static_cast<float>((.45 + .66 * bite) * std::sqrt(sr / 48000.));
        // The wire slips along the pad and finally clears the nail.
        // The short, local string segment up to the player's hand moves
        // with the pick position. The bridge and air modes do not.
        const double segment = clampd(f0 / pos, 430., 3810.);
        const float edge = static_cast<float>(bite * (.64 + .96 * vel));
        const BodyResonanceSpec slip[]{
            {186., 13., 1.07f}, {357., 18., 1.32f}, {694., 14., 1.28f},
            {segment, 20., 1.12f}, {1.97 * segment, 15., 1.08f * edge},
            {1725., 7., 1.35f}, {2870., 11., 1.24f * edge}, {4580., 8., 1.11f * edge}};
        const auto seed = mixSeed(params.strikeSeed ? params.strikeSeed : noteId, midi_ + 0x7193);
        const double tip = muted ? .00088 : nail ? .00049 : .00095;
        const double width = tip * (1.26 - .55 * vel);
        const double slipTime = .007 + .005 * wound + (muted ? .005 : 0.);
        // A yielding pad transfers less coherent force than a nail.
        // Keep its moving fibres audible without piling up simultaneous
        // pressure impulses on the first millisecond of a wide chord.
        const double pressure = drive * (muted ? 1.24 : nail ? 1.36 : .75);
        const double brush = drive * (1.78 + 1.2 * wound) * (muted ? .94 : 1.);
        contactWaves_.strike(sr, slip, .13, width, slipTime, pressure, brush, seed);
        muteDrive_ = static_cast<float>(drive * (muted ? .46 : .31));
        muteSeed_ = mixSeed(seed, 0x778a);
        releaseRate_ = static_cast<float>(1. - std::exp(-kTwoPi * (520. + .64 * f0) / sr));
    }
    pickDecay_ = static_cast<float>(std::exp(-1.0 / ((0.0028 + 0.0010 * vel) * sr)));
    pickLp1_ = pickLp2_ = 0.0f;
    const double pickHighHz =
        (3800.0 + 5200.0 * vel * (1.0 - 0.50 * dampingParam_)) * toneScale * pickWidthTone;
    const double pickLowHz = 450.0 + 700.0 * vel;
    pickA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * pickHighHz / sr));
    pickA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * pickLowHz / sr));
    double contactSeconds = .00035;
    if (displacement_) {
        // The pad rolls clear over a finite distance. Allow part of
        // the travel time from the pick to the bridge for the string to
        // open up. A rigid nail frees the string almost immediately.
        const double travel = .5 * pos / f0;
        contactSeconds = (.00154 - .00057 * vel) * (nail ? .55 : muted ? 3.88 : 2.87)
                       + travel * (nail ? 0. : muted ? 1.35 : .61);
    }
    pickAttackTotal_ = std::max(1, static_cast<int>(std::lround(contactSeconds * sr)));
    pickAttackRemaining_ = pickAttackTotal_;

    const double spread = clampd(static_cast<double>(params.stereoSpread), 0.0, 1.0);
    const double pan = clampd((static_cast<double>(midi_) - 55.0) / 42.0, -1.0, 1.0) * 0.24 *
                       (1.0 + 2.0 * spread);
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));
    radSideGain_ = static_cast<float>((displacement_ ? 1.12 : 1.60) * spread);
    radHpCoeff_ = static_cast<float>(1.0 - std::exp(-kTwoPi * 280.0 / sr));
    radHpState_ = 0.0f;

    releaseCoeff_ = static_cast<float>(
        std::exp(-1.0 / (clampd(params.releaseSeconds, 0.005, 2.0) * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (t60_ * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);
}

void PluckedStringVoice::startCleanPathProbe(double frequencyHz, double targetAmplitude, double t60Seconds,
                                             const PluckedStringParams& params) {
    active_ = true;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 69;
    pitchRatio_ = 1.0;
    targetPitchRatio_ = 1.0;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
    levelEstimate_ = 1.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    pitchGlideDrop_ = 0.0;
    pitchGlideElapsed_ = 1;
    pitchGlideTotal_ = 1;
    pickNoiseActive_ = false;
    body_.reset();
    radSideGain_ = 0.0f;
    radHpState_ = 0.0f;

    const double sr = sampleRate_;
    const double f0 = clampd(frequencyHz, 20.0, 0.4 * sr);
    probeFrequencyHz_ = f0;
    baseFrequencyHz_ = f0;
    t60_ = std::max(0.1, t60Seconds);
    const double period = sr / f0;
    const int activeSize = std::min(
        maxBufferSize_, nextPowerOfTwo(std::max(64, static_cast<int>(std::ceil(period)) + 8)));
    bufferSize_ = activeSize;
    bufferMask_ = activeSize - 1;

    displacement_ = false;
    const double d = dampingForLoop(f0, static_cast<double>(params.damping), t60_);
    baseDampingCoeff_ = d;
    calibrateLoop(f0, d, t60_);
    dampingCoeff_ = static_cast<float>(d);
    buffer_.resize(static_cast<size_t>(bufferSize_));
    std::fill(buffer_.begin(), buffer_.end(), 0.0f);
    writePos_ = 0;
    prevRaw_ = 0.0f;
    prevApY_ = 0.0f;

    // Steady-state loop output amplitude is drive / (1 - r), where r is the
    // per-period loop gain at the sine frequency. The loop gain is scaled so
    // the probe plateau lands at the requested peak amplitude.
    const double w = kTwoPi * f0 / sr;
    const double c = std::cos(0.5 * w);
    const double mag = std::sqrt(d * d + (1.0 - d * d) * c * c);
    const double r = std::min(0.999999, static_cast<double>(loopGain_) * mag);
    probeDriveAmp_ = std::max(0.0, targetAmplitude) * (1.0 - r);
    probePhase_ = 0.0;
    probeRampGain_ = 0.0f;
    probeRampInc_ = static_cast<float>(1.0 / (0.020 * sr));

    // Unity pan to both channels keeps the probe's per-channel peak at the
    // requested target amplitude, matching the modal clean-path probe.
    panL_ = 1.0f;
    panR_ = 1.0f;
    excGain_ = 0.0f;
    excPos_ = 0;
    excTotalSamples_ = 0;
    excRingLength_ = 1;
    cleanProbe_ = true;
    rng_ = SplitMix64{};
}

void PluckedStringVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0 && !releasing_) {
        // The returning pad absorbs short waves first. The contact it
        // radiates falls with the string energy remaining at key-up.
        if (displacement_ && muteDrive_ > 0 && !contactWaves_.active()) {
            const BodyResonanceSpec stop[]{
                {197., 10., .92f}, {344., 12., 1.24f}, {628., 9., 1.08f}, {907., 10., 1.26f},
                {1261., 9., 1.08f}, {1878., 8., .81f}, {2680., 9., .54f}, {3564., 9., .48f}};
            const double separation = clampd((ageSamples_ / sampleRate_ - .13) / .055, 0., 1.);
            const double pressure = muteDrive_ * levelEstimate_ * separation;
            contactWaves_.strike(sampleRate_, stop, .09, .00163, .0073,
                                 pressure, pressure * .84, muteSeed_);
        }
        releasing_ = true;
    }
}

void PluckedStringVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    active_ = true;
}

void PluckedStringVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || cleanProbe_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    const double sr = sampleRate_;
    const double baseHz = midiToHz(static_cast<double>(midi_));
    const double applied = clampPluckPitchRatio(pitchRatio, midi_, maxBufferSize_, sr);
    const double f0 = baseHz * applied;
    const double period = sr / f0;
    const int needed = std::min(
        maxBufferSize_, nextPowerOfTwo(std::max(64, static_cast<int>(std::ceil(period)) + 8)));
    if (needed > bufferSize_) {
        // Grow the logical ring inside the capacity reserved by prepare();
        // ghost slots keep that capacity through ReusableFloatBuffer. Shift
        // the wrapped history into chronological order. Extend it backwards
        // with the last period instead of opening a hole of zero samples.
        const int oldSize = bufferSize_;
        const int delta = needed - oldSize;
        const int cycle = std::clamp(static_cast<int>(std::lround(delaySamples_)), 1, oldSize);
        std::rotate(buffer_.begin(), buffer_.begin() + writePos_, buffer_.end());
        buffer_.resize(static_cast<size_t>(needed));
        std::copy_backward(buffer_.begin(), buffer_.begin() + oldSize, buffer_.end());
        for (int i = delta - 1; i >= 0; --i) buffer_[i] = buffer_[i + cycle];
        writePos_ = 0;
        bufferSize_ = needed;
        bufferMask_ = needed - 1;
    }
    const double d = dampingForLoop(f0, dampingParam_, t60_);
    baseDampingCoeff_ = d;
    baseFrequencyHz_ = f0;
    pitchGlideDrop_ = 0.0;
    pitchGlideElapsed_ = pitchGlideTotal_ = 1;
    calibrateLoop(f0, d, t60_);
    if (displacement_) tuneCross(f0);
    dampingCoeff_ = static_cast<float>(d);
    pitchRatio_ = applied;
    targetPitchRatio_ = applied;
}

float PluckedStringVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void PluckedStringVoice::addSamples(float* left, float* right, int frames) {
    if (!active_) {
        return;
    }

    if (cleanProbe_) {
        const double phaseInc = kTwoPi * probeFrequencyHz_ / sampleRate_;
        for (int i = 0; i < frames; ++i) {
            const int idxA = (writePos_ - delayInt_) & bufferMask_;
            const int idxB = (writePos_ - delayInt_ - 1) & bufferMask_;
            const float raw0 = buffer_[static_cast<size_t>(idxA)];
            const float raw1 = buffer_[static_cast<size_t>(idxB)];
            float raw;
            if (delayFrac_ <= 0.0001f) {
                raw = raw0;
            } else if (delayFrac_ >= 0.999999f) {
                raw = raw1;
            } else {
                raw = allpassCoeff_ * raw0 + raw1 - allpassCoeff_ * prevApY_;
                prevApY_ = raw;
            }

            const float avg = 0.5f * (raw + prevRaw_);
            const float loopFiltered = dampingCoeff_ * raw + (1.0f - dampingCoeff_) * avg;
            prevRaw_ = raw;

            if (probeRampGain_ < 1.0f) {
                probeRampGain_ = std::min(1.0f, probeRampGain_ + probeRampInc_);
            }
            // Use libm sin() for the offline diagnostic source so the probe's
            // own sine approximation cannot add distortion to the measurement.
            const float drive = static_cast<float>(probeDriveAmp_) * probeRampGain_ *
                                static_cast<float>(std::sin(probePhase_));
            probePhase_ += phaseInc;
            if (probePhase_ >= kTwoPi) {
                probePhase_ -= kTwoPi;
            }

            buffer_[static_cast<size_t>(writePos_)] = loopGain_ * loopFiltered + drive;
            writePos_ = (writePos_ + 1) & bufferMask_;

            const float sample = raw * releaseGain_;
            if (!std::isfinite(sample)) {
                active_ = false;
                return;
            }
            left[i] += sample * panL_;
            right[i] += sample * panR_;
            if (releasing_) {
                releaseGain_ *= releaseCoeff_;
                if (releaseGain_ < 1.0e-5f) {
                    active_ = false;
                    return;
                }
            }
            ++ageSamples_;
        }
        return;
    }

    // Steady state (glide settled, excitation and pick transient finished, no
    // ghost fade/release): one tight pass with the loop and body state in
    // locals. The arithmetic matches the general path below, so the output
    // stays bit-identical.
    if (!contactWaves_.active() && pitchGlideElapsed_ >= pitchGlideTotal_ && excPos_ >= excTotalSamples_ &&
        !pickNoiseActive_ && ghostFadeRemaining_ == 0 && !releasing_) {
        Plate::State bodyState = body_.captureState();
        float* const ring = buffer_.data();
        const int mask = bufferMask_;
        const int delayInt = delayInt_;
        const float delayFrac = delayFrac_;
        const float allpassCoeff = allpassCoeff_;
        const float loopGain = loopGain_;
        const float panL = panL_;
        const float panR = panR_;
        const float radSideGain = radSideGain_;
        const float radHpCoeff = radHpCoeff_;
        float radHp = radHpState_;
        const float releaseGain = releaseGain_;
        const float levelDecay = levelDecay_;
        float prevApY = prevApY_;
        float prevRaw = prevRaw_;
        float level = levelEstimate_;
        uint64_t age = ageSamples_;
        int writePos = writePos_;
        auto emit = [&](int i, float raw) -> bool {
            float dry = Plate::processWith(bodyState, bridgeForce(raw));
            radHp += radHpCoeff * (dry - radHp);
            const float side = radiation(dry, dry - radHp, radSideGain) * releaseGain;
            const float sample = dry * releaseGain;
            if (!std::isfinite(sample) || !std::isfinite(side)) {
                prevApY_ = prevApY;
                prevRaw_ = prevRaw;
                writePos_ = writePos;
                radHpState_ = radHp;
                body_.restoreState(bodyState);
                active_ = false;
                levelEstimate_ = level;
                ageSamples_ = age;
                return false;
            }
            left[i] += sample * panL + side;
            right[i] += sample * panR - side;
            ++age;
            level *= levelDecay;
            if (level < 1.0e-7f) {
                prevApY_ = prevApY;
                prevRaw_ = prevRaw;
                writePos_ = writePos;
                radHpState_ = radHp;
                body_.restoreState(bodyState);
                active_ = false;
                levelEstimate_ = level;
                ageSamples_ = age;
                return false;
            }
            return true;
        };
        if (delayFrac <= 0.0001f) {
            for (int i = 0; i < frames; ++i) {
                const float raw = ring[(writePos - delayInt) & mask];
                const float loopFiltered = filterReturn(raw, prevRaw);
                ring[writePos] = loopGain * loopFiltered + 0.0f;
                writePos = (writePos + 1) & mask;
                if (!emit(i, raw)) {
                    return;
                }
            }
        } else if (delayFrac >= 0.999999f && !displacement_) {
            for (int i = 0; i < frames; ++i) {
                const float raw = ring[(writePos - delayInt - 1) & mask];
                const float loopFiltered = filterReturn(raw, prevRaw);
                ring[writePos] = loopGain * loopFiltered + 0.0f;
                writePos = (writePos + 1) & mask;
                if (!emit(i, raw)) {
                    return;
                }
            }
        } else {
            for (int i = 0; i < frames; ++i) {
                const int idxA = (writePos - delayInt) & mask;
                const int idxB = (writePos - delayInt - 1) & mask;
                const float raw0 = ring[idxA];
                const float raw1 = ring[idxB];
                const float raw = allpassCoeff * raw0 + raw1 - allpassCoeff * prevApY;
                prevApY = raw;
                const float loopFiltered = filterReturn(raw, prevRaw);
                ring[writePos] = loopGain * loopFiltered + 0.0f;
                writePos = (writePos + 1) & mask;
                if (!emit(i, raw)) {
                    return;
                }
            }
        }
        prevApY_ = prevApY;
        prevRaw_ = prevRaw;
        writePos_ = writePos;
        radHpState_ = radHp;
        body_.restoreState(bodyState);
        levelEstimate_ = level;
        ageSamples_ = age;
        return;
    }

    for (int i = 0; i < frames; ++i) {
        if (pitchGlideElapsed_ < pitchGlideTotal_) {
            ++pitchGlideElapsed_;
            if (pitchGlideElapsed_ >= pitchGlideTotal_) {
                calibrateLoop(baseFrequencyHz_, baseDampingCoeff_, t60_);
                dampingCoeff_ = static_cast<float>(baseDampingCoeff_);
            } else if ((pitchGlideElapsed_ & 127) == 0) {
                const double remain = 1.0 - static_cast<double>(pitchGlideElapsed_) /
                                                static_cast<double>(pitchGlideTotal_);
                const double dropNow = pitchGlideDrop_ * remain * remain;
                calibrateLoop(baseFrequencyHz_ * (1.0 + dropNow), baseDampingCoeff_, t60_);
                dampingCoeff_ = static_cast<float>(baseDampingCoeff_);
            }
        }

        // Fractional-delay read: integer delay i0 followed by a first-order
        // all-pass whose group delay is approximately frac samples and whose
        // magnitude is exactly one.
        const int idxA = (writePos_ - delayInt_) & bufferMask_;
        const int idxB = (writePos_ - delayInt_ - 1) & bufferMask_;
        const float raw0 = buffer_[static_cast<size_t>(idxA)];
        const float raw1 = buffer_[static_cast<size_t>(idxB)];
        float raw;
        if (delayFrac_ <= 0.0001f) {
            raw = raw0;
        } else if (delayFrac_ >= 0.999999f && !displacement_) {
            raw = raw1;
        } else {
            raw = allpassCoeff_ * raw0 + raw1 - allpassCoeff_ * prevApY_;
            prevApY_ = raw;
        }

        const float loopFiltered = filterReturn(raw, prevRaw_);

        float excitation = 0.0f;
        if (excPos_ < excTotalSamples_) {
            float u = 0.0f;
            if (excPos_ < excNoiseSamples_) {
                const float white = rng_.bipolar();
                excNoiseLpState_ += excNoiseLpCoeff_ * (white - excNoiseLpState_);
                float shaped = excNoiseLpState_ + 0.18f * white;
                // Window the noise burst at both ends so the excitation does
                // not cut off as a step (which adds a synthetic buzz).
                const int n = excNoiseSamples_;
                const int fadeIn = std::max(2, std::min(48, n / 8));
                const int fadeOut = std::max(4, std::min(96, n / 5));
                float env = 1.0f;
                if (excPos_ < fadeIn) {
                    const float p = static_cast<float>(excPos_ + 1) / static_cast<float>(fadeIn + 1);
                    env = 0.5f - 0.5f * static_cast<float>(std::cos(kPi * static_cast<double>(p)));
                } else if (excPos_ >= n - fadeOut) {
                    const float p = static_cast<float>(excPos_ - (n - fadeOut) + 1) /
                                    static_cast<float>(fadeOut + 1);
                    env = 0.5f + 0.5f * static_cast<float>(std::cos(kPi * static_cast<double>(p)));
                }
                u = shaped * env;
                if (excNoiseMix_ < 1.0f) {
                    u *= excNoiseMix_;
                    if (excPos_ < excPulseSamples_) {
                        const int n0 = static_cast<int>(excPulseSamples_);
                        const auto pulse = [&](int length) {
                            if (excPos_ >= length) return 0.;
                            return std::sin(kPi * (excPos_ + .5) / length);
                        };
                        const double pulseValue = std::lerp(pulse(n0), pulse(n0+1), excPulseSamples_ - n0);
                        u += static_cast<float>(pulseValue) * (1.f - excNoiseMix_) * 2.f;
                    }
                }
            }
            excBuffer_[static_cast<size_t>(excNear_)] = u;
            const float delayed = excBuffer_[static_cast<size_t>(excFar_)];
            const float tap = delayed + (previousTap_ - delayed) * combFraction_;
            previousTap_ = delayed;
            excitation = 0.5f * (u - tap) * excGain_;
            ++excPos_;
            excNear_ = (excNear_ + 1) % excRingLength_;
            excFar_ = (excFar_ + 1) % excRingLength_;
        }

        buffer_[static_cast<size_t>(writePos_)] = loopGain_ * loopFiltered + excitation;
        writePos_ = (writePos_ + 1) & bufferMask_;

        float sample = bridgeForce(raw);
        if (displacement_ && ageSamples_ < static_cast<uint64_t>(pickAttackTotal_)) {
            const float t = static_cast<float>(ageSamples_) / pickAttackTotal_;
            sample *= t*t*(3.f-2.f*t);
        }
        if (pickNoiseActive_) {
            float white = rng_.bipolar();
            if (contactBlend_ > 0.f)
                white = white * (1.f - contactBlend_) + contact_.bipolar() * contactBlend_;
            pickLp1_ += pickA1_ * (white - pickLp1_);
            pickLp2_ += pickA2_ * (pickLp1_ - pickLp2_);
            float attack = 1.0f;
            if (pickAttackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(pickAttackRemaining_) /
                                          static_cast<float>(pickAttackTotal_);
                attack = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                --pickAttackRemaining_;
            }
            sample += (pickLp1_ - pickLp2_) * pickEnv_ * pickGain_ * 1.5f * attack;
            pickEnv_ *= pickDecay_;
            if (pickEnv_ < 1.0e-4f) {
                pickNoiseActive_ = false;
            }
        }
        if (displacement_) {
            if (releasing_) {
                releaseState_ += releaseRate_ * (sample - releaseState_);
                const float open = releaseGain_ * releaseGain_;
                sample = releaseState_ + open * (sample - releaseState_);
            }
            sample += contactWaves_.tick();
        }
        float drySample = body_.process(sample);
        radHpState_ += radHpCoeff_ * (drySample - radHpState_);
        float sideOut = radiation(drySample, drySample - radHpState_, radSideGain_) * releaseGain_;
        sample = drySample * releaseGain_;

        bool ghostDone = false;
        if (ghostFadeRemaining_ > 0) {
            const float g = ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
            sample *= g;
            sideOut *= g;
            --ghostFadeRemaining_;
            ghostDone = (ghostFadeRemaining_ == 0);
        }
        if (!std::isfinite(sample) || !std::isfinite(sideOut)) {
            active_ = false;
            return;
        }

        left[i] += sample * panL_ + sideOut;
        right[i] += sample * panR_ - sideOut;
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

std::size_t PluckedStringVoice::memoryBytes() const {
    // Heap buffers owned by this voice; the voice object itself is counted by
    // PolyInstrument::memoryBytes via sizeof(Voice).
    return buffer_.capacity() * sizeof(float) + excBuffer_.capacity() * sizeof(float);
}

} // namespace proto
