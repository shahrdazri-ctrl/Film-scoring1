#include "core/cinematic.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {

float finiteClamped(float value, float lo, float hi, float fallback) {
    return std::isfinite(value) ? clampf(value, lo, hi) : fallback;
}

bool nearly(float a, float b) {
    return std::fabs(a - b) <= 1.0e-9f;
}

double wrap01(double phase) {
    phase -= std::floor(phase);
    return phase;
}

double wrapTwoPi(double phase) {
    while (phase >= kTwoPi) {
        phase -= kTwoPi;
    }
    while (phase < 0.0) {
        phase += kTwoPi;
    }
    return phase;
}

} // namespace

const char* cinematicModeName(CinematicMode mode) {
    switch (mode) {
    case CinematicMode::Drone:
        return "Drone";
    case CinematicMode::Tension:
        return "Tension";
    case CinematicMode::Riser:
        return "Riser";
    case CinematicMode::Whoosh:
        return "Whoosh";
    case CinematicMode::Impact:
        return "Impact";
    case CinematicMode::Braam:
        return "Braam";
    default:
        return "Drone";
    }
}

CinematicParams normalizeCinematicParams(const CinematicParams& params) {
    CinematicParams out;
    out.enabled = params.enabled;
    const int modeValue = static_cast<int>(params.mode);
    out.mode = (modeValue >= 0 && modeValue < kCinematicModeCount) ? params.mode : CinematicMode::Drone;
    out.outputLevel = finiteClamped(params.outputLevel, 0.0f, 2.0f, 0.55f);
    out.brightness = finiteClamped(params.brightness, 0.0f, 1.0f, 0.5f);
    out.motion = finiteClamped(params.motion, 0.0f, 1.0f, 0.35f);
    out.noiseMix = finiteClamped(params.noiseMix, 0.0f, 1.5f, 0.25f);
    out.subMix = finiteClamped(params.subMix, 0.0f, 1.5f, 0.45f);
    out.metallicMix = finiteClamped(params.metallicMix, 0.0f, 1.5f, 0.30f);
    out.drive = finiteClamped(params.drive, 0.0f, 1.0f, 0.20f);
    out.width = finiteClamped(params.width, 0.0f, 2.0f, 0.80f);
    out.attackSeconds = finiteClamped(params.attackSeconds, 0.0f, 12.0f, 0.8f);
    out.releaseSeconds = finiteClamped(params.releaseSeconds, 0.01f, 12.0f, 1.2f);
    out.durationSeconds = finiteClamped(params.durationSeconds, 0.25f, 20.0f, 5.0f);
    out.rateHz = finiteClamped(params.rateHz, 0.25f, 16.0f, 2.0f);
    out.clusterSemitones = finiteClamped(params.clusterSemitones, 0.0f, 12.0f, 0.0f);
    out.detuneCents = finiteClamped(params.detuneCents, 0.0f, 100.0f, 10.0f);
    out.pitchStartSemitones = finiteClamped(params.pitchStartSemitones, -24.0f, 24.0f, 0.0f);
    out.pitchEndSemitones = finiteClamped(params.pitchEndSemitones, -36.0f, 36.0f, 12.0f);
    out.sweepStartHz = finiteClamped(params.sweepStartHz, 40.0f, 6000.0f, 180.0f);
    out.sweepEndHz = finiteClamped(params.sweepEndHz, 200.0f, 16000.0f, 8000.0f);
    out.formantHz = finiteClamped(params.formantHz, 150.0f, 4000.0f, 850.0f);
    out.panTravel = finiteClamped(params.panTravel, 0.0f, 1.0f, 0.0f);
    return out;
}

bool cinematicParamsEqual(const CinematicParams& a, const CinematicParams& b) {
    return a.enabled == b.enabled && a.mode == b.mode && nearly(a.outputLevel, b.outputLevel) &&
           nearly(a.brightness, b.brightness) && nearly(a.motion, b.motion) &&
           nearly(a.noiseMix, b.noiseMix) && nearly(a.subMix, b.subMix) &&
           nearly(a.metallicMix, b.metallicMix) && nearly(a.drive, b.drive) &&
           nearly(a.width, b.width) && nearly(a.attackSeconds, b.attackSeconds) &&
           nearly(a.releaseSeconds, b.releaseSeconds) && nearly(a.durationSeconds, b.durationSeconds) &&
           nearly(a.rateHz, b.rateHz) && nearly(a.clusterSemitones, b.clusterSemitones) &&
           nearly(a.detuneCents, b.detuneCents) &&
           nearly(a.pitchStartSemitones, b.pitchStartSemitones) &&
           nearly(a.pitchEndSemitones, b.pitchEndSemitones) &&
           nearly(a.sweepStartHz, b.sweepStartHz) && nearly(a.sweepEndHz, b.sweepEndHz) &&
           nearly(a.formantHz, b.formantHz) && nearly(a.panTravel, b.panTravel);
}

void CinematicVoice::prepare(double sampleRate) {
    sampleRate_ = (std::isfinite(sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    invSampleRate_ = 1.0 / sampleRate_;
    pitchSmoothCoef_ = 1.0 - std::exp(-1.0 / (0.008 * sampleRate_));
    resetState();
    p_ = normalizeCinematicParams(CinematicParams{});
}

void CinematicVoice::resetState() {
    active_ = false;
    releasing_ = false;
    noteId_ = 0;
    midi_ = 60;
    ageSamples_ = 0;
    env_ = 0.0;
    attackSamples_ = 1;
    releaseSamples_ = 1;
    releaseRemaining_ = 0;
    releaseTotal_ = 1;
    durationSamples_ = 1;
    releaseStartEnv_ = 0.0;
    holdProgress_ = 0.0;
    earlyReleaseTotal_ = 0;
    earlyReleaseRemaining_ = 0;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    for (double& value : phase_) {
        value = 0.0;
    }
    phaseSub_ = 0.0;
    phaseSub2_ = 0.0;
    phaseLfo1_ = 0.0;
    phaseLfo2_ = 0.0;
    phaseLfo3_ = 0.0;
    pulsePhase_ = 0.0;
    tickPhase_ = 0.0;
    tickEnv_ = 0.0;
    tickAccent_ = 1.0;
    tickPan_ = 0.0;
    tickIndex_ = 0;
    resetFilters();
    for (int i = 0; i < 8; ++i) {
        resY1_[i] = 0.0;
        resY2_[i] = 0.0;
        resC1_[i] = 0.0;
        resC2_[i] = 0.0;
        resGain_[i] = 0.0;
        resPanL_[i] = 0.0;
        resPanR_[i] = 0.0;
    }
    impactStartHz_ = 80.0;
    impactEndHz_ = 30.0;
    impactDropTau_ = 0.18;
    impactBodyHz_ = 1.0;
    levelEstimate_ = 0.0;
}

void CinematicVoice::resetFilters() {
    for (int i = 0; i < 6; ++i) {
        svfL_[i].reset();
        svfR_[i].reset();
    }
}

double CinematicVoice::gFor(double hz) const {
    const double clamped = clampd(hz, 15.0, 0.45 * sampleRate_);
    return std::tan(kPi * clamped / sampleRate_);
}

double CinematicVoice::kFor(double q) const {
    return 1.0 / clampd(q, 0.35, 16.0);
}

double CinematicVoice::sawOsc(double& phase, double dt) {
    const double step = clampd(dt, 0.0, 0.45);
    const double t = phase;
    double value = 2.0 * t - 1.0;
    if (step > 0.0) {
        if (t < step) {
            const double u = t / step;
            value -= u + u - u * u - 1.0;
        } else if (t > 1.0 - step) {
            const double u = (t - 1.0) / step;
            value -= u * u + u + u + 1.0;
        }
    }
    phase += step;
    if (phase >= 1.0) {
        phase -= 1.0;
    }
    return value;
}

void CinematicVoice::panGains(double pan, double& panL, double& panR) {
    const double clamped = clampd(pan, -1.0, 1.0);
    const double angle = (clamped + 1.0) * 0.25 * kPi;
    panL = std::cos(angle);
    panR = std::sin(angle);
}

void CinematicVoice::triggerTick() {
    static constexpr double kAccent[4] = {1.0, 0.46, 0.78, 0.56};
    tickPhase_ = 0.0;
    tickEnv_ = 1.0;
    tickAccent_ = kAccent[tickIndex_ & 3];
    tickPan_ = (tickIndex_ & 1) ? 0.40 : -0.40;
    ++tickIndex_;
}

void CinematicVoice::start(uint64_t noteId, int midi, float velocity, const CinematicParams& params,
                           double pitchRatio) {
    resetState();
    p_ = normalizeCinematicParams(params);
    active_ = true;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    velocity_ = clampd(std::isfinite(velocity) ? static_cast<double>(velocity) : 0.8, 0.001, 1.0);
    nominalHz_ = midiToHz(static_cast<double>(midi_));
    pitchRatioTarget_ = clampd(std::isfinite(pitchRatio) ? pitchRatio : 1.0, 0.25, 4.0);
    pitchRatioCurrent_ = pitchRatioTarget_;

    const uint64_t seed = mixSeed(0xC1E4A710ULL + static_cast<uint64_t>(p_.mode) * 7919ULL,
                                  mixSeed(noteId, static_cast<uint64_t>(midi_) + 1ULL));
    rng_ = SplitMix64(seed);
    for (int i = 0; i < 16; ++i) {
        phase_[i] = static_cast<double>(rng_.unipolar());
    }
    phaseLfo1_ = static_cast<double>(rng_.unipolar()) * kTwoPi;
    phaseLfo2_ = static_cast<double>(rng_.unipolar()) * kTwoPi;
    phaseLfo3_ = static_cast<double>(rng_.unipolar()) * kTwoPi;

    attackSamples_ = static_cast<uint64_t>(
        std::max<long>(1, std::lround(std::max(0.002, static_cast<double>(p_.attackSeconds)) * sampleRate_)));
    releaseSamples_ = static_cast<uint64_t>(
        std::max<long>(1, std::lround(std::max(0.01, static_cast<double>(p_.releaseSeconds)) * sampleRate_)));
    releaseRemaining_ = 0;
    releaseTotal_ = releaseSamples_;
    durationSamples_ = static_cast<uint64_t>(
        std::max<long>(1, std::lround(static_cast<double>(p_.durationSeconds) * sampleRate_)));

    if (p_.mode == CinematicMode::Tension) {
        triggerTick();
    } else if (p_.mode == CinematicMode::Whoosh) {
        earlyReleaseTotal_ = static_cast<uint64_t>(std::max<long>(1, std::lround(0.22 * sampleRate_)));
        earlyReleaseRemaining_ = 0;
    } else if (p_.mode == CinematicMode::Impact) {
        const double hz = nominalHz_ * pitchRatioCurrent_;
        impactStartHz_ = clampd(hz * std::exp2(static_cast<double>(p_.pitchStartSemitones) / 12.0), 24.0, 220.0);
        impactEndHz_ = clampd(hz * std::exp2(static_cast<double>(p_.pitchEndSemitones) / 12.0), 22.0, 140.0);
        impactBodyHz_ = clampd(impactEndHz_ * 1.35, 24.0, 180.0);
        impactDropTau_ = 0.15 + 0.10 * (1.0 - static_cast<double>(p_.brightness));

        static constexpr double kRatios[8] = {1.0, 1.67, 2.65, 4.04, 5.87, 8.41, 11.9, 16.3};
        static constexpr double kWeights[8] = {1.0, 0.85, 0.74, 0.64, 0.54, 0.44, 0.35, 0.28};
        static constexpr double kT60[8] = {2.8, 2.3, 1.9, 1.55, 1.2, 0.95, 0.75, 0.6};
        const double metalBase = 185.0 + 210.0 * static_cast<double>(p_.brightness);
        const double t60Scale = 0.75 + 0.5 * static_cast<double>(p_.brightness);
        for (int k = 0; k < 8; ++k) {
            const double freq = clampd(metalBase * kRatios[k], 60.0, 0.40 * sampleRate_);
            const double w = kTwoPi * freq * invSampleRate_;
            const double t60 = kT60[k] * t60Scale;
            const double r = std::exp(-6.907755278982137 / (t60 * sampleRate_));
            resY1_[k] = 0.0;
            resY2_[k] = 0.0;
            resC1_[k] = 2.0 * r * std::cos(w);
            resC2_[k] = r * r;
            const double sinW = std::max(0.12, std::sin(w));
            // The modal cluster is a colour layer under the sub/growl core.
            // Scale excitation so the sub drop carries the first hit and the
            // metal rings audibly without dominating the spectrum.
            resGain_[k] = 0.085 * sinW * kWeights[k] * 0.10;
            double panL = 0.0;
            double panR = 0.0;
            panGains((k & 1) ? 0.62 : -0.62, panL, panR);
            resPanL_[k] = panL * 1.35;
            resPanR_[k] = panR * 1.35;
        }
    }
}

void CinematicVoice::release() {
    if (!active_ || releasing_) {
        return;
    }
    if (p_.mode == CinematicMode::Impact) {
        // A trailer hit is a complete one-shot and always rings out.
        return;
    }
    if (p_.mode == CinematicMode::Whoosh) {
        releasing_ = true;
        earlyReleaseTotal_ = static_cast<uint64_t>(std::max<long>(1, std::lround(0.22 * sampleRate_)));
        earlyReleaseRemaining_ = earlyReleaseTotal_;
        return;
    }
    releasing_ = true;
    releaseStartEnv_ = env_;
    releaseRemaining_ = releaseSamples_;
    releaseTotal_ = releaseSamples_;
    if (p_.mode == CinematicMode::Riser) {
        holdProgress_ = clampd(static_cast<double>(ageSamples_) / static_cast<double>(durationSamples_), 0.0, 1.0);
    }
}

void CinematicVoice::beginFadeOut(int fadeSamples) {
    ghostFadeRemaining_ = std::max(1, fadeSamples);
    ghostFadeTotal_ = ghostFadeRemaining_;
}

void CinematicVoice::setPitchRatio(double pitchRatio) {
    pitchRatioTarget_ = clampd(std::isfinite(pitchRatio) ? pitchRatio : 1.0, 0.25, 4.0);
    if (!active_) {
        pitchRatioCurrent_ = pitchRatioTarget_;
    }
}

float CinematicVoice::stealScore() const {
    return static_cast<float>(levelEstimate_);
}

float CinematicVoice::progress() const {
    if (durationSamples_ == 0) {
        return 0.0f;
    }
    return static_cast<float>(clampd(static_cast<double>(ageSamples_) / static_cast<double>(durationSamples_),
                                     0.0, 1.0));
}

void CinematicVoice::addSamples(float* left, float* right, int frames) {
    if (!active_ || frames <= 0 || left == nullptr || right == nullptr) {
        return;
    }

    const double inv = invSampleRate_;
    const double level = static_cast<double>(p_.outputLevel) * (0.55 + 0.45 * velocity_);
    const double dur = static_cast<double>(durationSamples_);
    const double releaseTotal = static_cast<double>(std::max<uint64_t>(1, releaseTotal_));
    const double earlyTotal = static_cast<double>(std::max<uint64_t>(1, earlyReleaseTotal_));

    for (int i = 0; i < frames; ++i) {
        if (!active_) {
            break;
        }
        if (pitchRatioCurrent_ != pitchRatioTarget_) {
            pitchRatioCurrent_ += (pitchRatioTarget_ - pitchRatioCurrent_) * pitchSmoothCoef_;
            if (std::fabs(pitchRatioTarget_ - pitchRatioCurrent_) < 1.0e-7) {
                pitchRatioCurrent_ = pitchRatioTarget_;
            }
        }

        double outL = 0.0;
        double outR = 0.0;
        double envValue = 1.0;
        bool endAfter = false;
        const double hz = nominalHz_ * pitchRatioCurrent_;
        const double t = static_cast<double>(ageSamples_) * inv;

        if (p_.mode == CinematicMode::Drone || p_.mode == CinematicMode::Tension ||
            p_.mode == CinematicMode::Braam) {
            if (!releasing_) {
                const double attackPos = attackSamples_ > 1
                    ? clampd(static_cast<double>(ageSamples_) / static_cast<double>(attackSamples_), 0.0, 1.0)
                    : 1.0;
                envValue = 0.5 - 0.5 * std::cos(kPi * attackPos);
            } else {
                const double rem = static_cast<double>(releaseRemaining_);
                const double fade = 0.5 - 0.5 * std::cos(kPi * rem / releaseTotal);
                envValue = releaseStartEnv_ * fade;
                if (releaseRemaining_ > 0) {
                    --releaseRemaining_;
                }
                if (releaseRemaining_ == 0) {
                    endAfter = true;
                }
            }
        } else if (p_.mode == CinematicMode::Riser) {
            if (!releasing_) {
                const double p = clampd(static_cast<double>(ageSamples_) / dur, 0.0, 1.0);
                const double startRamp = clampd(static_cast<double>(ageSamples_) /
                                                    static_cast<double>(std::max<long>(1, std::lround(0.04 * sampleRate_))),
                                                0.0, 1.0);
                envValue = startRamp * (0.04 + 0.96 * std::pow(p, 2.2));
            } else {
                const double rem = static_cast<double>(releaseRemaining_);
                const double fade = 0.5 - 0.5 * std::cos(kPi * rem / releaseTotal);
                envValue = releaseStartEnv_ * fade;
                if (releaseRemaining_ > 0) {
                    --releaseRemaining_;
                }
                if (releaseRemaining_ == 0) {
                    endAfter = true;
                }
            }
        } else if (p_.mode == CinematicMode::Whoosh) {
            const double p = clampd(static_cast<double>(ageSamples_) / dur, 0.0, 1.0);
            double shape = std::sin(kPi * p);
            shape = shape > 0.0 ? std::pow(shape, 1.25) : 0.0;
            double earlyFade = 1.0;
            if (releasing_ && earlyReleaseRemaining_ > 0) {
                const double rem = static_cast<double>(earlyReleaseRemaining_);
                earlyFade = 0.5 - 0.5 * std::cos(kPi * rem / earlyTotal);
                --earlyReleaseRemaining_;
                if (earlyReleaseRemaining_ == 0) {
                    endAfter = true;
                }
            }
            envValue = shape * earlyFade;
            if (ageSamples_ + 1 >= durationSamples_) {
                endAfter = true;
            }
        } else { // Impact
            const double startRamp = clampd(static_cast<double>(ageSamples_) /
                                                static_cast<double>(std::max<long>(1, std::lround(0.0005 * sampleRate_))),
                                            0.0, 1.0);
            double endFade = 1.0;
            const double fadeStart = std::max(0.0, static_cast<double>(p_.durationSeconds) - 0.35);
            if (t > fadeStart) {
                const double fp = clampd((t - fadeStart) / 0.35, 0.0, 1.0);
                endFade = 0.5 + 0.5 * std::cos(kPi * fp);
            }
            envValue = startRamp * endFade;
            if (ageSamples_ + 1 >= durationSamples_) {
                endAfter = true;
            }
        }

        if (p_.mode == CinematicMode::Drone) {
            const double be = clampd(static_cast<double>(p_.brightness) + 0.22 * (velocity_ - 0.7), 0.0, 1.0);
            const double slow1 = std::sin(phaseLfo1_);
            const double slow2 = std::sin(phaseLfo2_);
            const double slow3 = std::sin(phaseLfo3_);
            phaseLfo1_ = wrapTwoPi(phaseLfo1_ + kTwoPi * (0.045 + 0.090 * p_.motion) * inv);
            phaseLfo2_ = wrapTwoPi(phaseLfo2_ + kTwoPi * (0.070 + 0.060 * p_.motion) * inv);
            phaseLfo3_ = wrapTwoPi(phaseLfo3_ + kTwoPi * (0.110 + 0.170 * p_.motion) * inv);

            if ((ageSamples_ & 7u) == 0u) {
                const double cutoff = clampd(85.0 + be * be * 4200.0 * (0.72 + 0.28 * (0.5 + 0.5 * slow1)) +
                                                 hz * 0.5,
                                             70.0, 0.36 * sampleRate_);
                g_[0] = gFor(cutoff);
                k_[0] = kFor(0.75);
                g_[1] = gFor(260.0 + be * 1900.0 + 90.0 * slow1);
                k_[1] = kFor(0.9);
            }
            const double drift = 1.0 + 0.0030 * p_.motion * slow2;
            const double fDrift = hz * drift;
            static constexpr double kRatios[6] = {-1.0, -0.55, -0.20, 0.20, 0.55, 1.0};
            double sL = 0.0;
            double sR = 0.0;
            for (int j = 0; j < 6; ++j) {
                const double fj = clampd(fDrift * std::exp2(kRatios[j] * (static_cast<double>(p_.detuneCents) * 0.01) / 12.0),
                                         15.0, 0.42 * sampleRate_);
                const double s = sawOsc(phase_[j], fj * inv);
                double panL = 0.0;
                double panR = 0.0;
                panGains(kRatios[j] * 0.85, panL, panR);
                sL += s * panL;
                sR += s * panR;
            }
            sL *= 0.30;
            sR *= 0.30;
            double lp = 0.0;
            double bp = 0.0;
            double hp = 0.0;
            svfL_[0].process(sL, g_[0], k_[0], lp, bp, hp);
            sL = lp;
            svfR_[0].process(sR, g_[0], k_[0], lp, bp, hp);
            sR = lp;

            // Fundamental, octave and fifth sine layers.
            const double f1 = std::sin(kTwoPi * wrap01(phase_[6] += hz * inv));
            const double f2 = std::sin(kTwoPi * wrap01(phase_[7] += 2.0 * hz * inv));
            const double f3 = std::sin(kTwoPi * wrap01(phase_[8] += 1.5 * hz * inv));
            double panL = 0.0;
            double panR = 0.0;
            panGains(0.0, panL, panR);
            sL += f1 * 0.16 * panL * 1.41421356;
            sR += f1 * 0.16 * panR * 1.41421356;
            panGains(-0.32, panL, panR);
            sL += f2 * 0.13 * (0.45 + 0.55 * be) * panL * 1.41421356;
            sR += f2 * 0.13 * (0.45 + 0.55 * be) * panR * 1.41421356;
            panGains(0.36, panL, panR);
            sL += f3 * 0.07 * (0.40 + 0.60 * be) * panL * 1.41421356;
            sR += f3 * 0.07 * (0.40 + 0.60 * be) * panR * 1.41421356;
            // A quiet fourth-harmonic layer adds presence on small speakers.
            const double f4 = std::sin(kTwoPi * wrap01(phase_[11] += 4.0 * hz * inv));
            panGains(0.22, panL, panR);
            sL += f4 * 0.055 * (0.35 + 0.65 * be) * panL * 1.41421356;
            sR += f4 * 0.055 * (0.35 + 0.65 * be) * panR * 1.41421356;

            double clusterAmt = 0.0;
            if (p_.clusterSemitones > 0.001f) {
                clusterAmt = clampd(static_cast<double>(p_.clusterSemitones), 0.0, 1.0);
                const double c1 = fDrift * std::exp2(static_cast<double>(p_.clusterSemitones) / 12.0);
                const double c2 = fDrift * std::exp2((static_cast<double>(p_.clusterSemitones) + 0.09) / 12.0);
                const double cs1 = std::sin(kTwoPi * wrap01(phase_[9] += c1 * inv));
                const double cs2 = std::sin(kTwoPi * wrap01(phase_[10] += c2 * inv));
                panGains(-0.55, panL, panR);
                sL += cs1 * 0.20 * clusterAmt * panL * 1.41421356;
                sR += cs1 * 0.20 * clusterAmt * panR * 1.41421356;
                panGains(0.55, panL, panR);
                sL += cs2 * 0.20 * clusterAmt * panL * 1.41421356;
                sR += cs2 * 0.20 * clusterAmt * panR * 1.41421356;
            } else {
                phase_[9] = wrap01(phase_[9] + fDrift * inv);
                phase_[10] = wrap01(phase_[10] + fDrift * 1.005 * inv);
            }

            // Stereo filtered air/noise.
            const double nL = static_cast<double>(rng_.bipolar());
            const double nR = static_cast<double>(rng_.bipolar());
            svfL_[1].process(nL, g_[1], k_[1], lp, bp, hp);
            const double noiseL = bp * 0.58 * p_.noiseMix * (0.6 + 0.4 * be);
            svfR_[1].process(nR, g_[1], k_[1], lp, bp, hp);
            const double noiseR = bp * 0.58 * p_.noiseMix * (0.6 + 0.4 * be);

            const double ampMod = 1.0 - 0.30 * p_.motion * (0.5 + 0.5 * slow3);
            const double sub = std::sin(kTwoPi * wrap01(phaseSub_ += clampd(hz * 0.5, 20.0, 220.0) * inv)) *
                               0.30 * p_.subMix;
            outL = (sL + noiseL) * ampMod + sub;
            outR = (sR + noiseR) * ampMod + sub;
            (void)clusterAmt;
        } else if (p_.mode == CinematicMode::Tension) {
            const double be = clampd(static_cast<double>(p_.brightness) + 0.22 * (velocity_ - 0.7), 0.0, 1.0);
            const double slow1 = std::sin(phaseLfo1_);
            const double slow2 = std::sin(phaseLfo2_);
            const double slow3 = std::sin(phaseLfo3_);
            phaseLfo1_ = wrapTwoPi(phaseLfo1_ + kTwoPi * (0.055 + 0.100 * p_.motion) * inv);
            phaseLfo2_ = wrapTwoPi(phaseLfo2_ + kTwoPi * (0.080 + 0.080 * p_.motion) * inv);
            phaseLfo3_ = wrapTwoPi(phaseLfo3_ + kTwoPi * (0.130 + 0.220 * p_.motion) * inv);

            if ((ageSamples_ & 7u) == 0u) {
                const double cutoff = clampd(120.0 + be * be * 3000.0 * (0.72 + 0.28 * (0.5 + 0.5 * slow1)) +
                                                 hz * 0.6,
                                             95.0, 0.36 * sampleRate_);
                g_[0] = gFor(cutoff);
                k_[0] = kFor(0.85);
                g_[1] = gFor(650.0 + be * 1500.0 + 120.0 * slow2);
                k_[1] = kFor(0.8);
                tickDecay_ = std::exp(-1.0 / (0.085 * sampleRate_));
            }
            const double fDrift = hz * (1.0 + 0.0020 * p_.motion * slow2);
            static constexpr double kRatios[5] = {-0.8, -0.35, 0.0, 0.35, 0.8};
            double sL = 0.0;
            double sR = 0.0;
            for (int j = 0; j < 5; ++j) {
                const double fj = clampd(fDrift * std::exp2(kRatios[j] * (static_cast<double>(p_.detuneCents) * 0.01) / 12.0),
                                         15.0, 0.42 * sampleRate_);
                const double s = sawOsc(phase_[j], fj * inv);
                double panL = 0.0;
                double panR = 0.0;
                panGains(kRatios[j] * 0.7, panL, panR);
                sL += s * panL;
                sR += s * panR;
            }
            sL *= 0.24;
            sR *= 0.24;
            double lp = 0.0;
            double bp = 0.0;
            double hp = 0.0;
            svfL_[0].process(sL, g_[0], k_[0], lp, bp, hp);
            sL = lp;
            svfR_[0].process(sR, g_[0], k_[0], lp, bp, hp);
            sR = lp;

            const double fund = std::sin(kTwoPi * wrap01(phase_[5] += hz * inv));
            sL += fund * 0.10;
            sR += fund * 0.10;
            const double clusterScale = clampd(static_cast<double>(p_.clusterSemitones), 0.0, 1.0);
            if (clusterScale > 0.0) {
                const double c1 = fDrift * std::exp2(static_cast<double>(p_.clusterSemitones) / 12.0);
                const double c2 = fDrift * std::exp2((static_cast<double>(p_.clusterSemitones) + 6.0) / 12.0);
                const double cs1 = std::sin(kTwoPi * wrap01(phase_[6] += c1 * inv));
                const double cs2 = std::sin(kTwoPi * wrap01(phase_[7] += c2 * inv));
                double panL = 0.0;
                double panR = 0.0;
                panGains(-0.65, panL, panR);
                sL += cs1 * 0.17 * clusterScale * panL * 1.41421356;
                sR += cs1 * 0.17 * clusterScale * panR * 1.41421356;
                panGains(0.65, panL, panR);
                sL += cs2 * 0.12 * clusterScale * panL * 1.41421356;
                sR += cs2 * 0.12 * clusterScale * panR * 1.41421356;
                // A slowly beating high minor-second adds unease without harshness.
                const double high = std::sin(kTwoPi * wrap01(phase_[8] += c1 * 4.0 * inv));
                const double high2 = std::sin(kTwoPi * wrap01(phase_[9] += c2 * 2.0 * inv));
                sL += high * 0.045 * clusterScale * (0.4 + 0.6 * slow2);
                sR += high2 * 0.045 * clusterScale * (0.4 - 0.6 * slow2);
            }

            // Tempo-synced metallic pulse.
            pulsePhase_ += static_cast<double>(p_.rateHz) * inv;
            if (pulsePhase_ >= 1.0) {
                pulsePhase_ = std::fmod(pulsePhase_, 1.0);
                triggerTick();
            }
            const double tickFreq = clampd(880.0 + 1250.0 * be + (tickIndex_ & 1 ? 430.0 : 0.0), 200.0, 0.35 * sampleRate_);
            tickPhase_ = wrap01(tickPhase_ + tickFreq * inv);
            const double tickNoise = static_cast<double>(rng_.bipolar());
            double tick = (std::sin(kTwoPi * tickPhase_) * 0.85 + tickNoise * 0.28 * tickEnv_) * tickEnv_ * tickAccent_;
            tickEnv_ *= tickDecay_;
            tick *= 0.50 * p_.metallicMix * (0.55 + 0.45 * velocity_) * (0.55 + 0.45 * be);
            double tPanL = 0.0;
            double tPanR = 0.0;
            panGains(tickPan_, tPanL, tPanR);
            sL += tick * tPanL * 1.41421356;
            sR += tick * tPanR * 1.41421356;

            const double nL = static_cast<double>(rng_.bipolar());
            const double nR = static_cast<double>(rng_.bipolar());
            svfL_[1].process(nL, g_[1], k_[1], lp, bp, hp);
            const double noiseL = bp * 0.55 * p_.noiseMix * (0.55 + 0.45 * be);
            svfR_[1].process(nR, g_[1], k_[1], lp, bp, hp);
            const double noiseR = bp * 0.55 * p_.noiseMix * (0.55 + 0.45 * be);

            const double ampMod = 1.0 - 0.26 * p_.motion * (0.5 + 0.5 * slow3);
            const double sub = std::sin(kTwoPi * wrap01(phaseSub_ += clampd(hz * 0.5, 20.0, 220.0) * inv)) *
                               0.22 * p_.subMix;
            outL = (sL + noiseL) * ampMod + sub;
            outR = (sR + noiseR) * ampMod + sub;
        } else if (p_.mode == CinematicMode::Riser) {
            const double prog = releasing_ ? holdProgress_
                                           : clampd(static_cast<double>(ageSamples_) / dur, 0.0, 1.0);
            const double be = clampd(static_cast<double>(p_.brightness) + 0.22 * (velocity_ - 0.7), 0.0, 1.0);
            const double semis = static_cast<double>(p_.pitchStartSemitones) +
                                 (static_cast<double>(p_.pitchEndSemitones) -
                                  static_cast<double>(p_.pitchStartSemitones)) * prog;
            const double f = clampd(hz * std::exp2(semis / 12.0), 20.0, 0.40 * sampleRate_);
            if ((ageSamples_ & 7u) == 0u) {
                const double cutStart = 140.0 + be * 260.0;
                const double cutEnd = 2600.0 + be * 5200.0;
                const double cut = clampd(cutStart * std::pow(cutEnd / cutStart, prog), 90.0, 0.36 * sampleRate_);
                g_[0] = gFor(cut);
                k_[0] = kFor(0.80 + 2.0 * prog);
                const double sweep = clampd(static_cast<double>(p_.sweepStartHz) *
                                                std::pow(static_cast<double>(p_.sweepEndHz) /
                                                             std::max(40.0, static_cast<double>(p_.sweepStartHz)),
                                                         prog) *
                                                (0.72 + 0.45 * velocity_),
                                            70.0, 0.40 * sampleRate_);
                g_[1] = gFor(sweep);
                k_[1] = kFor(1.3 + 1.5 * prog);
            }
            static constexpr double kRatios[5] = {-1.0, -0.5, 0.0, 0.5, 1.0};
            double sL = 0.0;
            double sR = 0.0;
            for (int j = 0; j < 5; ++j) {
                const double fj = clampd(f * std::exp2(kRatios[j] * (static_cast<double>(p_.detuneCents) * 0.01) / 12.0),
                                         15.0, 0.42 * sampleRate_);
                const double s = sawOsc(phase_[j], fj * inv);
                double panL = 0.0;
                double panR = 0.0;
                panGains(kRatios[j] * 0.9, panL, panR);
                sL += s * panL;
                sR += s * panR;
            }
            sL *= 0.42;
            sR *= 0.42;
            double lp = 0.0;
            double bp = 0.0;
            double hp = 0.0;
            svfL_[0].process(sL, g_[0], k_[0], lp, bp, hp);
            sL = lp;
            svfR_[0].process(sR, g_[0], k_[0], lp, bp, hp);
            sR = lp;

            const double oct = std::sin(kTwoPi * wrap01(phase_[6] += clampd(f * 2.0, 20.0, 0.4 * sampleRate_) * inv));
            const double fifth = std::sin(kTwoPi * wrap01(phase_[7] += clampd(f * 1.5, 20.0, 0.4 * sampleRate_) * inv));
            const double clusterGain = 0.18 * (0.25 + 0.75 * prog);
            sL += (oct * 0.65 - fifth * 0.35) * clusterGain;
            sR += (oct * 0.35 + fifth * 0.65) * clusterGain;

            const double widthNow = p_.width * (0.25 + 0.75 * prog);
            const double mid = 0.5 * (sL + sR);
            const double side = 0.5 * (sL - sR);
            double outSawL = mid + side * widthNow;
            double outSawR = mid - side * widthNow;

            // Mostly shared noise plus a small decorrelated side component:
            // keeps the riser airy and wide while remaining mono-compatible.
            const double nCommon = static_cast<double>(rng_.bipolar());
            const double nL = nCommon * 0.90 + static_cast<double>(rng_.bipolar()) * 0.28;
            const double nR = nCommon * 0.90 + static_cast<double>(rng_.bipolar()) * 0.28;
            svfL_[1].process(nL, g_[1], k_[1], lp, bp, hp);
            const double noiseGain = p_.noiseMix * (0.25 + 0.75 * prog) * (0.50 + 0.35 * velocity_) * 0.70;
            outSawL += bp * noiseGain;
            svfR_[1].process(nR, g_[1], k_[1], lp, bp, hp);
            outSawR += bp * noiseGain;

            const double sub = std::sin(kTwoPi * wrap01(phaseSub_ += clampd(hz * 0.5, 20.0, 220.0) * inv)) *
                               0.32 * p_.subMix * prog;
            outL = outSawL + sub;
            outR = outSawR + sub;
        } else if (p_.mode == CinematicMode::Whoosh) {
            const double p = clampd(static_cast<double>(ageSamples_) / dur, 0.0, 1.0);
            const double path = std::sin(kPi * p);
            const double be = clampd(static_cast<double>(p_.brightness), 0.0, 1.0);
            const double fBase = clampd(static_cast<double>(p_.sweepStartHz) *
                                            std::pow(static_cast<double>(p_.sweepEndHz) /
                                                         std::max(40.0, static_cast<double>(p_.sweepStartHz)),
                                                     path) *
                                            (0.80 + 0.40 * velocity_) * (0.75 + 0.55 * be),
                                        60.0, 0.35 * sampleRate_);
            if ((ageSamples_ & 7u) == 0u) {
                static constexpr double kCenterMul[3] = {0.62, 1.0, 1.65};
                static constexpr double kQ[3] = {0.85, 1.50, 2.30};
                for (int b = 0; b < 3; ++b) {
                    const double center = clampd(fBase * kCenterMul[b], 45.0, 0.40 * sampleRate_);
                    g_[b] = gFor(center);
                    k_[b] = kFor(kQ[b] * (0.80 + 0.50 * be));
                }
            }
            // Mostly shared noise plus a small decorrelated side component.
            // The pass-by still moves from left to right via equal-power pan,
            // while the centred correlation keeps the fold-down loss small.
            const double nCommon = static_cast<double>(rng_.bipolar());
            const double nL = nCommon * 0.92 + static_cast<double>(rng_.bipolar()) * 0.24;
            const double nR = nCommon * 0.92 + static_cast<double>(rng_.bipolar()) * 0.24;
            double bandL = 0.0;
            double bandR = 0.0;
            double lp = 0.0;
            double bp = 0.0;
            double hp = 0.0;
            for (int b = 0; b < 3; ++b) {
                svfL_[b].process(nL, g_[b], k_[b], lp, bp, hp);
                bandL += bp * (b == 0 ? 0.55 : (b == 1 ? 0.80 : 0.45));
                svfR_[b].process(nR, g_[b], k_[b], lp, bp, hp);
                bandR += bp * (b == 0 ? 0.55 : (b == 1 ? 0.80 : 0.45));
            }
            const double pan = -std::cos(kPi * p) * static_cast<double>(p_.panTravel);
            double panL = 0.0;
            double panR = 0.0;
            panGains(pan, panL, panR);
            const double noiseGain = 0.62 * (0.35 + 0.65 * p_.noiseMix) * (0.60 + 0.40 * velocity_);

            const double toneHz = clampd(fBase * 0.125, 25.0, 0.30 * sampleRate_);
            const double tone = std::sin(kTwoPi * wrap01(phase_[0] += toneHz * inv)) * 0.72 +
                                std::sin(kTwoPi * wrap01(phase_[1] += toneHz * 1.5 * inv)) * 0.28;
            const double toneGain = 0.28 * (1.0 - 0.65 * p_.noiseMix) * (0.25 + 0.75 * be);
            outL = bandL * panL * 1.35 * noiseGain + tone * panL * toneGain;
            outR = bandR * panR * 1.35 * noiseGain + tone * panR * toneGain;
        } else if (p_.mode == CinematicMode::Impact) {
            const double be = clampd(static_cast<double>(p_.brightness) + 0.20 * (velocity_ - 0.7), 0.0, 1.0);
            const double drive = static_cast<double>(p_.drive);
            const double driveGain = 1.0 + 3.0 * drive;
            const double subFreq = impactEndHz_ + (impactStartHz_ - impactEndHz_) * std::exp(-t / impactDropTau_);
            phaseSub_ = wrap01(phaseSub_ + clampd(subFreq, 18.0, 0.4 * sampleRate_) * inv);
            const double bodyFreq = impactBodyHz_ + 24.0 * std::exp(-t / 0.045);
            phaseSub2_ = wrap01(phaseSub2_ + clampd(bodyFreq, 18.0, 0.4 * sampleRate_) * inv);
            double sub = std::sin(kTwoPi * phaseSub_);
            const double shapedSub = std::tanh(sub * driveGain) / driveGain * (1.0 + 0.35 * drive);
            const double subEnv = std::exp(-t * 1.15);
            const double bodyEnv = std::exp(-t * 8.0);
            const double body = std::sin(kTwoPi * phaseSub2_) * bodyEnv * 0.32;

            // Low-mid growl saw pair.
            const double growlFreq = clampd(impactEndHz_ * 1.8 * (1.0 + 0.06 * std::exp(-t / 0.08)), 30.0, 0.3 * sampleRate_);
            const double gdt = growlFreq * inv;
            const double s0 = sawOsc(phase_[0], gdt);
            const double s1 = sawOsc(phase_[1], gdt * 1.006);
            const double growlEnv = std::exp(-t * 4.0) * (0.40 + 0.60 * velocity_);
            const double gL = std::tanh((s0 * 0.65 + s1 * 0.35) * 0.5 * driveGain + 0.10 * drive) / (1.0 + 1.2 * drive) *
                              growlEnv * 0.42;
            const double gR = std::tanh((s0 * 0.35 + s1 * 0.65) * 0.5 * driveGain + 0.10 * drive) / (1.0 + 1.2 * drive) *
                              growlEnv * 0.42;

            // High-Q inharmonic metal cluster excited by a short noise burst.
            if ((ageSamples_ & 15u) == 0u) {
                g_[0] = gFor(1600.0 + 3200.0 * be);
                k_[0] = kFor(0.75);
                g_[1] = gFor(4300.0 + 2600.0 * be);
                k_[1] = kFor(0.70);
            }
            const double excNoise = static_cast<double>(rng_.bipolar());
            const double exc = excNoise * std::exp(-t * 28.0) * (0.55 + 0.45 * velocity_);
            double metalL = 0.0;
            double metalR = 0.0;
            for (int k = 0; k < 8; ++k) {
                const double y = resC1_[k] * resY1_[k] - resC2_[k] * resY2_[k] + exc * resGain_[k];
                resY2_[k] = resY1_[k];
                resY1_[k] = y;
                metalL += y * resPanL_[k];
                metalR += y * resPanR_[k];
            }
            const double metalGain = 1.15 * p_.metallicMix * (0.50 + 0.50 * be);

            const double nL = static_cast<double>(rng_.bipolar());
            const double nR = static_cast<double>(rng_.bipolar());
            double lp = 0.0;
            double bp = 0.0;
            double hp = 0.0;
            const double transEnv = std::exp(-t / 0.022);
            const double transGain = p_.noiseMix * (0.65 + 0.35 * velocity_) * 1.15;
            svfL_[0].process(nL, g_[0], k_[0], lp, bp, hp);
            const double transL = (bp * 0.9 + hp * 0.10) * transEnv * transGain;
            svfR_[0].process(nR, g_[0], k_[0], lp, bp, hp);
            const double transR = (bp * 0.9 + hp * 0.10) * transEnv * transGain;
            const double airEnv = std::exp(-t / 0.65);
            svfL_[1].process(nL, g_[1], k_[1], lp, bp, hp);
            const double airL = bp * airEnv * p_.noiseMix * 0.34;
            svfR_[1].process(nR, g_[1], k_[1], lp, bp, hp);
            const double airR = bp * airEnv * p_.noiseMix * 0.34;

            const double monoLow = shapedSub * subEnv * 1.15 * p_.subMix + body;
            outL = monoLow + gL + metalL * metalGain + transL + airL;
            outR = monoLow + gR + metalR * metalGain + transR + airR;
        } else { // Braam
            const double be = clampd(static_cast<double>(p_.brightness) + 0.25 * (velocity_ - 0.7), 0.0, 1.0);
            const double slow1 = std::sin(phaseLfo1_);
            const double slow2 = std::sin(phaseLfo2_);
            phaseLfo1_ = wrapTwoPi(phaseLfo1_ + kTwoPi * (0.080 + 0.120 * p_.motion) * inv);
            phaseLfo2_ = wrapTwoPi(phaseLfo2_ + kTwoPi * (0.060 + 0.070 * p_.motion) * inv);
            const double scoop = 1.0 - 0.050 * std::exp(-t / 0.045);
            const double fDrift = hz * scoop * (1.0 + 0.0020 * p_.motion * slow2);
            if ((ageSamples_ & 7u) == 0u) {
                const double form = static_cast<double>(p_.formantHz);
                g_[0] = gFor(160.0 + be * 750.0);
                k_[0] = kFor(0.72);
                g_[1] = gFor(form * 0.78);
                k_[1] = kFor(2.2);
                g_[2] = gFor(form * 1.08);
                k_[2] = kFor(2.4);
                g_[3] = gFor(form * 2.65);
                k_[3] = kFor(2.0);
                g_[4] = gFor(800.0 + 1500.0 * be);
                k_[4] = kFor(0.8);
            }
            static constexpr double kRatios[5] = {-1.0, -0.5, 0.0, 0.5, 1.0};
            double sL = 0.0;
            double sR = 0.0;
            for (int j = 0; j < 5; ++j) {
                const double fj = clampd(fDrift * std::exp2(kRatios[j] * (static_cast<double>(p_.detuneCents) * 0.01) / 12.0),
                                         15.0, 0.42 * sampleRate_);
                const double s = sawOsc(phase_[j], fj * inv);
                double panL = 0.0;
                double panR = 0.0;
                panGains(kRatios[j] * 0.55, panL, panR);
                sL += s * panL;
                sR += s * panR;
            }
            sL *= 0.33;
            sR *= 0.33;
            auto braamColor = [&](Svf* filters, double input, double& out) {
                double lp = 0.0;
                double bp = 0.0;
                double hp = 0.0;
                filters[0].process(input, g_[0], k_[0], lp, bp, hp);
                double formant = lp * 0.62;
                filters[1].process(input, g_[1], k_[1], lp, bp, hp);
                formant += bp * 0.72;
                filters[2].process(input, g_[2], k_[2], lp, bp, hp);
                formant += bp * 0.52;
                filters[3].process(input, g_[3], k_[3], lp, bp, hp);
                formant += bp * 0.36;
                const double driveGain = 1.0 + 3.0 * p_.drive;
                out = std::tanh(formant * driveGain * (0.65 + 0.35 * be) + 0.10 * p_.drive) / (1.0 + 1.2 * p_.drive);
            };
            double cL = 0.0;
            double cR = 0.0;
            braamColor(svfL_, sL, cL);
            braamColor(svfR_, sR, cR);

            const double nL = static_cast<double>(rng_.bipolar());
            const double nR = static_cast<double>(rng_.bipolar());
            double lp = 0.0;
            double bp = 0.0;
            double hp = 0.0;
            svfL_[4].process(nL, g_[4], k_[4], lp, bp, hp);
            const double breathL = bp * 0.36 * p_.noiseMix * (0.5 + 0.5 * be);
            svfR_[4].process(nR, g_[4], k_[4], lp, bp, hp);
            const double breathR = bp * 0.36 * p_.noiseMix * (0.5 + 0.5 * be);

            const double mix = 0.5 * (cL + cR);
            const double side = 0.5 * (cL - cR) * p_.width;
            const double swell = 1.0 - 0.24 * p_.motion * (0.5 + 0.5 * slow1);
            const double sub = std::sin(kTwoPi * wrap01(phaseSub_ += clampd(hz * 0.5, 20.0, 220.0) * inv)) *
                               0.48 * p_.subMix;
            outL = (mix + side + breathL) * swell + sub;
            outR = (mix - side + breathR) * swell + sub;
        }

        env_ = envValue;
        levelEstimate_ = env_ * velocity_ * 0.5;
        outL *= env_ * level;
        outR *= env_ * level;

        if (ghostFadeRemaining_ > 0) {
            const float g = ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
            outL *= static_cast<double>(g);
            outR *= static_cast<double>(g);
            --ghostFadeRemaining_;
            if (ghostFadeRemaining_ == 0) {
                endAfter = true;
            }
        }
        if (!std::isfinite(outL) || !std::isfinite(outR)) {
            outL = 0.0;
            outR = 0.0;
            endAfter = true;
        }
        left[i] += static_cast<float>(outL);
        right[i] += static_cast<float>(outR);
        ++ageSamples_;
        if (endAfter) {
            active_ = false;
        }
    }
}

} // namespace proto
