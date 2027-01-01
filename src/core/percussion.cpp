#include "core/percussion.h"

#include <algorithm>
#include <cmath>

namespace proto {

namespace {
constexpr float kSqrtHalf = 0.7071067811865475f;

// A bar/bell-style partial set with coupled near-degenerate pairs. The low
// partials follow free-bar/glockenspiel ratios (1, 2.756, 5.40, 8.93, 13.34,
// 18.64); the added octave/bell partials fill out the upper attack spectrum.
struct MalletModeDef {
    double ratio;
    double weight;
    double decayScale;
    bool doubletPartner;
};

constexpr MalletModeDef kMalletModes[] = {
    {1.0000, 1.00, 1.00, false},
    {1.0032, 0.50, 0.90, true}, // second polarisation of the fundamental
    {2.0000, 0.30, 0.93, false},
    {2.7560, 0.72, 1.00, false},
    {4.0000, 0.34, 0.90, false},
    {4.0060, 0.17, 0.84, true}, // coupled split of the 4th partial
    {5.4040, 0.38, 0.90, false},
    {5.4120, 0.16, 0.82, true},
    {6.0800, 0.20, 0.84, false},
    {8.0000, 0.17, 0.78, false},
    {8.9330, 0.30, 0.80, false},
    {8.9410, 0.12, 0.74, true},
    {10.0000, 0.13, 0.72, false},
    {12.0000, 0.09, 0.68, false},
    {13.3440, 0.12, 0.66, false},
    {13.3520, 0.050, 0.60, true},
    {18.6400, 0.040, 0.56, false},
    {21.0000, 0.025, 0.52, false},
};
constexpr int kMalletModeCount = static_cast<int>(sizeof(kMalletModes) / sizeof(kMalletModes[0]));

// Both polarizations of a mode share the same strike node. The wooden
// bar favours the tuned fourth and tenth, glass retains upper modes longer.
double barCoupling(int k, double position, BarMaterial material) {
    if (material == BarMaterial::Legacy) return std::sin(kPi * (k + 1) * position);
    constexpr int shape[] = {1,1,2,2,2,2,3,3,3,4,4,4,3,5,5,5,6,6};
    constexpr double wood[] = {1,.46,.16,.12,2.6,1.6,.12,.09,.1,.24,.19,.15,2.9,.2,.21,.17,.8,.5};
    const double factor = material == BarMaterial::Wood ? wood[k] :
        material == BarMaterial::Glass ? (k < 2 ? .8 : 1.4) : 1.;
    return factor * std::sin(kPi * shape[k] * position);
}

double barLoss(double spread, BarMaterial material) {
    const double loss = material == BarMaterial::Glass ? .44 :
                        material == BarMaterial::Wood ? 1.38 : 1.;
    return 1. / (1. + loss * (.30 * spread + .045 * spread * spread));
}

constexpr BodyResonanceSpec kMalletBody[] = {
    {230.0, 1.4, 0.42f},
    {470.0, 1.6, 0.38f},
    {1150.0, 1.3, 0.24f},
};

// Verified circular-membrane partial ratios: zeros of Bessel J_m(x) divided by
// J_0 first zero (2.4048255577), sorted by frequency. split = 0 marks radial
// m = 0 modes (J0,*, no degenerate partner); split > 0 is the doublet fraction.
struct MembraneModeDef {
    double ratio;
    double split;
};

constexpr MembraneModeDef kMembraneModes[16] = {
    {1.000000, 0.0},    // J0,1 radial
    {1.593341, 0.0045}, // J1,1
    {2.135549, 0.0060}, // J2,1
    {2.295417, 0.0},    // J0,2 radial
    {2.653066, 0.0035}, // J3,1
    {2.917295, 0.0050}, // J1,2
    {3.155465, 0.0070}, // J4,1
    {3.500147, 0.0040}, // J2,2
    {3.598485, 0.0},    // J0,3 radial
    {3.647451, 0.0055}, // J5,1
    {4.058932, 0.0042}, // J3,2
    {4.131738, 0.0},    // J6,1
    {4.230439, 0.0},    // J1,3
    {4.601045, 0.0},    // J4,2
    {4.610052, 0.0},    // J7,1
    {4.831885, 0.0},    // J2,3
};

// J_m(z_mn * radius), evaluated only at onset. The table bounds x below
// 11.63. The power series also works on targets without C++ special functions.
constexpr int membraneOrder[] = {0,1,2,0,3,1,4,2,0,5,3,6,1,4,7,2};
double membraneCoupling(int k, double radius) {
    const int m = membraneOrder[k];
    const double x = 1.20241277885 * kMembraneModes[k].ratio * radius;
    double term = 1.;
    for (int j = 1; j <= m; ++j) term *= x / j;
    double value = term;
    for (int j = 1; j <= 28; ++j) {
        term *= -x * x / (j * (j + m));
        value += term;
        if (std::abs(term) < 1.e-13) break;
    }
    // Finite contact area and shell leakage prevent a dead spot at a node.
    return .08 + .92 * std::abs(value) * (m ? 1.65 : 1.);
}

constexpr BodyResonanceSpec kMembraneBody[] = {
    {78.0, 1.8, 0.48f},
    {148.0, 1.6, 0.38f},
    {275.0, 1.5, 0.26f},
};
} // namespace

// ---------------------------------------------------------------------------
// MalletVoice
// ---------------------------------------------------------------------------

namespace {
// Mirrors the modal weight, decay and normalisation math in
// MalletVoice::start. Keep the two in sync when mallet synthesis changes.
double malletMonoModalLevel(const MalletParams& params, int midi, float velocity, double sampleRate) {
    const double sr = (std::isfinite(sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    const double midiClamped = static_cast<double>(std::clamp(midi, 0, 127));
    const double f0 = midiToHz(midiClamped);
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double hardnessBase = clampd(static_cast<double>(params.hardness), 0.0, 1.0);
    const double hardness = clampd(hardnessBase + 0.22 * (vel - 0.55), 0.0, 1.0);
    const double softness = 1.0 - hardness;
    const double contactSeconds =
        clampd((2.8 - 2.1 * hardness) * (1.0 - 0.25 * (vel - 0.6)), 0.25, 4.0) * 0.001 *
        clampd(static_cast<double>(params.contactSecondsScale), 0.25, 4.0);
    const double strikePosition = clampd(params.strikePosition, 0.02, 0.5);
    double baseT60 = params.decaySeconds * std::exp2(-((midiClamped - 60.0) / 36.0));
    baseT60 *= (1.12 - 0.28 * vel);
    baseT60 = clampd(baseT60, 0.12, 4.0);

    double weights[kMalletModeCount];
    double t60s[kMalletModeCount];
    bool primary[kMalletModeCount];
    double sumAbs = 0.0;
    int n = 0;
    for (int k = 0; k < kMalletModeCount; ++k) {
        const MalletModeDef& mode = kMalletModes[k];
        const double ratio = mode.ratio;
        const double fn = f0 * ratio;
        if (fn >= 0.45 * sr) {
            continue;
        }
        const double comb = barCoupling(k, strikePosition, params.material);
        const double tilt = std::exp(-softness * 0.95 * (ratio - 1.0));
        const double contactArg = kTwoPi * fn * contactSeconds * 0.23;
        const double contact = 1.0 / std::sqrt(1.0 + contactArg * contactArg);
        const double weight = mode.weight * comb * tilt * contact;
        const double spread = ratio - 1.0;
        const double modalDecay = barLoss(spread, params.material);
        weights[n] = weight;
        t60s[n] = std::max(0.025, baseT60 * mode.decayScale * modalDecay);
        primary[n] = !mode.doubletPartner;
        sumAbs += std::fabs(weight);
        ++n;
    }
    const double normalizer = std::max(1.0, 0.62 * std::max(sumAbs, 1.0e-12));
    // White-box mono RMS estimate over the full repeat window used by the
    // audit (0-0.72 s), including attack/early modal energy. Doublet partners
    // cancel in the mono sum, so only primary modes contribute.
    constexpr double t0 = 0.0;
    constexpr double t1 = 0.72;
    const double ln1000 = std::log(1000.0);
    double energy = 0.0;
    for (int i = 0; i < n; ++i) {
        if (!primary[i]) {
            continue;
        }
        const double tau = t60s[i] / ln1000;
        const double amp = weights[i] / normalizer;
        energy += amp * amp * 0.5 * tau * (std::exp(-2.0 * t0 / tau) - std::exp(-2.0 * t1 / tau));
    }
    return std::sqrt(std::max(energy, 0.0));
}
} // namespace

double malletVariationLevelGain(const MalletParams& base, const MalletParams& varied, int midi,
                                float velocity, double sampleRate) {
    const double baseLevel = malletMonoModalLevel(base, midi, velocity, sampleRate);
    const double variedLevel = malletMonoModalLevel(varied, midi, velocity, sampleRate);
    if (baseLevel <= 1.0e-12 || variedLevel <= 1.0e-12) {
        return 1.0;
    }
    return std::clamp(baseLevel / variedLevel, 0.25, 4.0);
}

void MalletVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    bank_ = ModalBank{};
    body_.prepare(sampleRate_);
    body_.configure(kMalletBody, static_cast<int>(sizeof(kMalletBody) / sizeof(kMalletBody[0])), 0.10f);
    active_ = false;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    pitchRatio_ = 1.0;
    panL_ = panR_ = kSqrtHalf;
    sideL_ = sideR_ = 0.0f;
    useDoubletSide_ = false;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.045 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    attackRemaining_ = 0;
    attackTotal_ = 1;
    rng_ = SplitMix64{};
    clickGain_ = clickEnv_ = 0.0f;
    clickDecay_ = 1.0f;
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = clickA2_ = 0.0f;
    clickAttackRemaining_ = 0;
    clickAttackTotal_ = 1;
}

void MalletVoice::start(uint64_t noteId, int midi, float velocity, const MalletParams& params,
                        double pitchRatio) {
    active_ = true;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    releaseGain_ = 1.0f;
    BodyResonanceSpec bodySpecs[3];
    const float bodyMix = std::isfinite(params.bodyMix) ? clampf(params.bodyMix, 0.0f, 1.0f) : 0.10f;
    const float bodyScale = std::isfinite(params.bodyScale) ? clampf(params.bodyScale, 0.25f, 4.0f) : 1.0f;
    for (int i = 0; i < 3; ++i) {
        bodySpecs[i] = kMalletBody[i];
        bodySpecs[i].gain *= bodyScale;
    }
    body_.configure(bodySpecs, 3, bodyMix);

    const double sr = sampleRate_;
    const double f0 = midiToHz(static_cast<double>(midi_));
    const double appliedPitchRatio = (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0;
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double velGain = std::pow(vel, 1.15);
    const double hardnessBase = clampd(static_cast<double>(params.hardness), 0.0, 1.0);
    const double hardness = clampd(hardnessBase + 0.22 * (vel - 0.55), 0.0, 1.0);
    const double softness = 1.0 - hardness;
    // Softer mallets stay in contact longer, which low-passes the strike and
    // removes the unrealistically bright partials of a soft hit.
    const double contactSeconds =
        clampd((2.8 - 2.1 * hardness) * (1.0 - 0.25 * (vel - 0.6)), 0.25, 4.0) * 0.001 *
        clampd(static_cast<double>(params.contactSecondsScale), 0.25, 4.0);

    ModeSpec specs[kMalletModeCount];
    double weights[kMalletModeCount];
    double sideGains[kMalletModeCount] = {};
    int n = 0;
    double sumAbs = 0.0;

    const double strikePosition = clampd(params.strikePosition, 0.02, 0.5);
    for (int k = 0; k < kMalletModeCount; ++k) {
        const MalletModeDef& mode = kMalletModes[k];
        const double ratio = mode.ratio;
        const double fn = f0 * ratio;
        if (fn >= 0.45 * sr) {
            continue;
        }
        // Signed strike-position comb: a real bar mallets mode nulls and phase
        // inversions when a partial has a node at the strike point.
        const double comb = barCoupling(k, strikePosition, params.material);
        const double tilt = std::exp(-softness * 0.95 * (ratio - 1.0));
        const double contactArg = kTwoPi * fn * contactSeconds * 0.23;
        const double contact = 1.0 / std::sqrt(1.0 + contactArg * contactArg);
        const double weight = mode.weight * comb * tilt * contact;
        weights[n] = weight;
        sideGains[n] = mode.doubletPartner ? 1.0 : 0.0;
        sumAbs += std::fabs(weight);
        specs[n].frequencyHz = fn;
        specs[n].amplitude = 0.0;
        specs[n].t60Seconds = 1.0;
        ++n;
    }
    if (n == 0) {
        specs[0] = {std::min(f0, 0.44 * sr), 0.0, 1.0};
        weights[0] = 1.0;
        sumAbs = 1.0;
        n = 1;
    }
    if (sumAbs < 1.0e-12) {
        sumAbs = 1.0;
    }

    double baseT60 = params.decaySeconds * std::exp2(-((static_cast<double>(midi_) - 60.0) / 36.0));
    baseT60 *= (1.12 - 0.28 * vel);
    baseT60 = clampd(baseT60, 0.12, 4.0);
    // Calibrates the signed strike comb to the Stage B level probe while
    // keeping outputLevel as the preset-facing amplitude control.
    constexpr double kMalletLevelCalibration = 1.085;
    const double out =
        clampd(static_cast<double>(params.outputLevel), 0.0, 2.0) * velGain * kMalletLevelCalibration;
    const double normalizer = std::max(1.0, 0.62 * sumAbs);

    for (int i = 0; i < n; ++i) {
        const double ratio = specs[i].frequencyHz / f0;
        const double spread = ratio - 1.0;
        // Higher partials lose energy much faster than the fundamental, so the
        // initial metallic ping settles into a round sustain.
        const double modalDecay = barLoss(spread, params.material);
        // Mode ratios are ascending, so Nyquist exclusion only removes a suffix.
        const double decayScale = kMalletModes[i].decayScale;
        specs[i].t60Seconds = std::max(0.025, baseT60 * decayScale * modalDecay);
        specs[i].amplitude = weights[i] / normalizer * out;
    }

    bank_.configure(specs, n, sr, 1.0f);
    bank_.setSideGains(sideGains, n);
    if (appliedPitchRatio != 1.0) {
        pitchRatio_ = bank_.retune(appliedPitchRatio);
    } else {
        pitchRatio_ = 1.0;
    }
    bank_.trigger(1.0);

    const double attackSeconds =
        clampd(0.00022 + 0.0014 * softness * (0.80 + 0.40 * (1.0 - vel)), 0.0002, 0.0025);
    attackTotal_ = std::max(1, static_cast<int>(std::lround(attackSeconds * sr)));
    attackRemaining_ = attackTotal_;

    const double spread = clampd(static_cast<double>(params.stereoSpread), 0.0, 1.0);
    const double pan = clampd((static_cast<double>(midi_) - 62.0) / 40.0, -1.0, 1.0) * 0.30 *
                       (1.0 + 2.0 * spread);
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));
    useDoubletSide_ = spread > 0.0;
    // Opposite-sign, equal-magnitude side gains keep the mono sum (L+R)/2
    // side-neutral; 2.4 per side keeps the dry-mallet correlation below 0.99.
    sideL_ = static_cast<float>(2.40 * spread);
    sideR_ = static_cast<float>(-2.40 * spread);

    releaseCoeff_ = static_cast<float>(
        std::exp(-1.0 / (clampd(params.releaseSeconds, 0.005, 2.0) * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (baseT60 * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);

    // Hard mallets give a bright, short tick; soft mallets give a dark pock.
    clickGain_ = static_cast<float>(
        out * (0.075 + 0.28 * hardness) * clampd(static_cast<double>(params.clickLevelScale), 0.0, 4.0));
    clickEnv_ = 1.0f;
    const double clickSeconds = 0.0038 - 0.0022 * hardness;
    clickDecay_ = static_cast<float>(std::exp(-1.0 / (std::max(0.0008, clickSeconds) * sr)));
    clickLp1_ = clickLp2_ = 0.0f;
    const double clickHighHz = 2600.0 + 6500.0 * hardness;
    const double clickLowHz = 520.0 + 1300.0 * hardness;
    clickA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * clickHighHz / sr));
    clickA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * clickLowHz / sr));
    clickAttackTotal_ = std::max(1, static_cast<int>(std::lround(0.0004 * sr)));
    clickAttackRemaining_ = clickAttackTotal_;
    rng_ = SplitMix64(mixSeed(params.strikeSeed ? params.strikeSeed : noteId, static_cast<uint64_t>(midi_) * 2654435761ULL + 17ULL));
}

void MalletVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0) {
        releasing_ = true;
    }
}

void MalletVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    active_ = true;
}

void MalletVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    pitchRatio_ = bank_.retune(pitchRatio);
}

float MalletVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void MalletVoice::addSamples(float* left, float* right, int frames) {
    if (!active_ || frames <= 0) {
        return;
    }

    // Steady state (contact attack and click finished, no ghost fade/release):
    // one tight pass with the body filter state in a local object so it stays
    // in registers. The arithmetic matches the general path, so output stays
    // bit-identical.
    const bool useSide = useDoubletSide_;
    if (attackRemaining_ == 0 && clickEnv_ <= 1.0e-5f && ghostFadeRemaining_ == 0 && !releasing_) {
        BodyResonator::State bodyState = body_.captureState();
        const float panL = panL_;
        const float panR = panR_;
        const float sideL = sideL_;
        const float sideR = sideR_;
        const float releaseGain = releaseGain_;
        const float levelDecay = levelDecay_;
        float level = levelEstimate_;
        uint64_t age = ageSamples_;
        for (int i = 0; i < frames; ++i) {
            float partner = 0.0f;
            const float bankOut = useSide ? bank_.processSampleSplit(partner) : bank_.processSample();
            float sample = BodyResonator::processWith(bodyState, bankOut);
            sample *= releaseGain;
            const float sideOut = useSide ? partner * releaseGain : 0.0f;
            if (!std::isfinite(sample) || !std::isfinite(sideOut)) {
                body_.restoreState(bodyState);
                active_ = false;
                levelEstimate_ = level;
                ageSamples_ = age;
                return;
            }
            if (useSide) {
                left[i] += std::fma(sideL, sideOut, sample * panL);
                right[i] += std::fma(sideR, sideOut, sample * panR);
            } else {
                left[i] = std::fma(sample, panL, left[i]);
                right[i] = std::fma(sample, panR, right[i]);
            }
            ++age;
            level *= levelDecay;
            if (level < 1.0e-7f) {
                body_.restoreState(bodyState);
                active_ = false;
                levelEstimate_ = level;
                ageSamples_ = age;
                return;
            }
        }
        body_.restoreState(bodyState);
        levelEstimate_ = level;
        ageSamples_ = age;
        return;
    }

    for (int i = 0; i < frames; ++i) {
            float partner = 0.0f;
            const float bankOut = useSide ? bank_.processSampleSplit(partner) : bank_.processSample();
            float sample = body_.process(bankOut);
            float sideOut = partner;
            if (attackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(attackRemaining_) /
                                          static_cast<float>(attackTotal_);
                const float attack = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                sample *= attack;
                sideOut *= attack;
                --attackRemaining_;
            }

            if (clickEnv_ > 1.0e-5f) {
                const float white = rng_.bipolar();
                clickLp1_ += clickA1_ * (white - clickLp1_);
                clickLp2_ += clickA2_ * (clickLp1_ - clickLp2_);
                float attackGain = 1.0f;
                if (clickAttackRemaining_ > 0) {
                    const float p = 1.0f - static_cast<float>(clickAttackRemaining_) /
                                              static_cast<float>(clickAttackTotal_);
                    attackGain = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                    --clickAttackRemaining_;
                }
                sample += (clickLp1_ - clickLp2_) * clickEnv_ * clickGain_ * 1.5f * attackGain;
                clickEnv_ *= clickDecay_;
            }

            sample *= releaseGain_;
            sideOut *= releaseGain_;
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

            if (useSide) {
                left[i] += std::fma(sideL_, sideOut, sample * panL_);
                right[i] += std::fma(sideR_, sideOut, sample * panR_);
            } else {
                left[i] = std::fma(sample, panL_, left[i]);
                right[i] = std::fma(sample, panR_, right[i]);
            }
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

// ---------------------------------------------------------------------------
// MembraneVoice
// ---------------------------------------------------------------------------

void MembraneVoice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    bank_ = ModalBank{};
    body_.prepare(sampleRate_);
    body_.configure(kMembraneBody, static_cast<int>(sizeof(kMembraneBody) / sizeof(kMembraneBody[0])), 0.11f);
    active_ = false;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = 0;
    ageSamples_ = 0;
    midi_ = 60;
    panL_ = panR_ = kSqrtHalf;
    sideL_ = sideR_ = 0.0f;
    useDoubletSide_ = false;
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.04 * sampleRate_)));
    levelEstimate_ = 0.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;
    drop_ = dropEnv_ = 0.0f;
    dropDecay_ = 1.0f;
    thumpPhase_ = 0.0;
    thumpFrequencyHz_ = 0.0;
    baseThumpFrequencyHz_ = 0.0;
    pitchRatio_ = 1.0;
    targetPitchRatio_ = 1.0;
    pitchGlideDrop_ = 0.0;
    pitchGlideElapsed_ = 0;
    pitchGlideTotal_ = 1;
    thumpAmp_ = 0.0f;
    thumpEnv_ = 0.0f;
    thumpEnvDecay_ = 1.0f;
    contactRemaining_ = 0;
    contactTotal_ = 1;
    cavityPhase_ = 0.0;
    cavityFrequencyHz_ = 0.0;
    cavityAmp_ = 0.0f;
    cavityEnv_ = 0.0f;
    cavityEnvDecay_ = 1.0f;
    sineTable_ = sharedSineTable().data();
    rng_ = SplitMix64{};
    clickGain_ = clickEnv_ = 0.0f;
    clickDecay_ = 1.0f;
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = clickA2_ = 0.0f;
    clickAttackRemaining_ = 0;
    clickAttackTotal_ = 1;
}

void MembraneVoice::start(uint64_t noteId, int midi, float velocity, const MembraneParams& params,
                          double pitchRatio) {
    active_ = true;
    releasing_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    releaseGain_ = 1.0f;
    BodyResonanceSpec bodySpecs[3];
    const float bodyMix = std::isfinite(params.bodyMix) ? clampf(params.bodyMix, 0.0f, 1.0f) : 0.11f;
    const float bodyScale = std::isfinite(params.bodyScale) ? clampf(params.bodyScale, 0.25f, 4.0f) : 1.0f;
    for (int i = 0; i < 3; ++i) {
        bodySpecs[i] = kMembraneBody[i];
        bodySpecs[i].gain *= bodyScale;
    }
    body_.configure(bodySpecs, 3, bodyMix);

    const double sr = sampleRate_;
    const double f0 = midiToHz(static_cast<double>(midi_));
    const double targetRatio = std::min(.44 * sr / f0,
        (std::isfinite(pitchRatio) && pitchRatio > 0.0) ? pitchRatio : 1.0);
    targetPitchRatio_ = targetRatio;
    pitchRatio_ = targetRatio;
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double velGain = std::pow(vel, 1.2);
    // Calibrates the verified Bessel-mode table to the Stage B level probe.
    constexpr double kMembraneLevelCalibration = 1.15;
    const double out =
        clampd(static_cast<double>(params.outputLevel), 0.0, 2.0) * velGain * kMembraneLevelCalibration;

    double baseT60 = params.decaySeconds * (1.15 - 0.55 * clampd(params.damping, 0.0, 1.0));
    baseT60 *= std::exp2(-((static_cast<double>(midi_) - 60.0) / 36.0));
    baseT60 *= (1.12 - 0.28 * vel);
    baseT60 = clampd(baseT60, 0.06, 4.0);

    ModeSpec specs[kMaxModalModes];
    double weights[kMaxModalModes];
    int n = 0;
    double sumAbs = 0.0;
    // Loud strokes excite more upper-membrane motion; soft strokes are rounder.
    const double rolloff = 0.18 + 0.30 * (1.0 - vel);
    const double strikePosition = clampd(static_cast<double>(params.strikePosition), 0.0, 1.0);
    const bool useStrike = strikePosition > 0.0;
    double sideGains[kMaxModalModes] = {};
    for (int k = 0; k < 16; ++k) {
        const MembraneModeDef& mode = kMembraneModes[k];
        const double ratio = mode.ratio;
        const double fn = f0 * ratio;
        if (fn >= 0.45 * sr) {
            continue;
        }
        double weight = 1.0 / (1.0 + rolloff * (ratio - 1.0));
        if (params.radialModes) {
            weight *= membraneCoupling(k, strikePosition);
        } else if (useStrike) {
            weight *= 0.35 + 0.65 * std::fabs(std::sin(kPi * static_cast<double>(k + 1) * strikePosition));
        }
        double partnerRatio = .85;
        if (params.radialModes && mode.split > 0) {
            const double angle = membraneOrder[k] * params.azimuth;
            const double radial = weight;
            weight *= .18 + .82 * std::abs(std::cos(angle));
            partnerRatio = radial * (.14 + .70 * std::abs(std::sin(angle))) / weight;
        }
        if (n < kMaxModalModes) {
            weights[n] = weight;
            sumAbs += weight;
            specs[n].frequencyHz = fn;
            specs[n].amplitude = 0.0;
            specs[n].t60Seconds = 1.0;
            ++n;
        }
        // Non-radial modes carry a degenerate polarization partner; radial
        // (m = 0) modes have no partner and are never split.
        if (mode.split > 0.0) {
            const double twinFn = fn * (1.0 + mode.split);
            if (twinFn < 0.45 * sr && n < kMaxModalModes) {
                const double twinWeight = weight * partnerRatio;
                weights[n] = twinWeight;
                sideGains[n] = 1.0;
                sumAbs += twinWeight;
                specs[n].frequencyHz = twinFn;
                specs[n].amplitude = 0.0;
                specs[n].t60Seconds = 1.0;
                ++n;
            }
        }
    }
    if (n == 0) {
        specs[0] = {std::min(f0, 0.44 * sr), 0.0, 1.0};
        weights[0] = 1.0;
        sumAbs = 1.0;
        n = 1;
    }
    if (sumAbs < 1.0e-12) {
        sumAbs = 1.0;
    }

    for (int i = 0; i < n; ++i) {
        const double ratio = specs[i].frequencyHz / f0;
        const double spread = ratio - 1.0;
        specs[i].t60Seconds =
            std::max(0.025, baseT60 / (1.0 + 0.62 * spread + 0.030 * spread * spread));
        specs[i].amplitude = weights[i] / sumAbs * out * 0.80;
    }

    // Tension modulation: a struck membrane starts slightly sharp and relaxes
    // to its tuned pitch. The thump carries the full glide; the modal bank
    // follows with a slightly smaller, quadratic settle over 50 ms.
    const double dropAmount = clampd(params.pitchDrop, 0.0, 0.15) * (0.55 + 0.65 * vel);
    pitchGlideDrop_ = dropAmount * 0.65;
    pitchGlideTotal_ = std::max(1, static_cast<int>(std::lround(0.050 * sr)));
    pitchGlideElapsed_ = 0;
    const double contactSeconds = clampd(params.contactSeconds, 0.0, 0.05);
    if (contactSeconds > 0.0) {
        contactTotal_ = std::max(1, static_cast<int>(std::lround(contactSeconds * sr)));
        contactRemaining_ = contactTotal_;
    } else {
        contactTotal_ = 1;
        contactRemaining_ = 0;
    }

    bank_.configure(specs, n, sr, 1.0f);
    bank_.setSideGains(sideGains, n);
    bank_.retune(targetRatio * (1.0 + pitchGlideDrop_));
    bank_.trigger(1.0);

    // Low thump: a sine phase accumulator with a real downward pitch glide
    // from f0*(1+drop) toward f0 over about 30 ms.
    drop_ = static_cast<float>(dropAmount);
    dropEnv_ = 1.0f;
    dropDecay_ = static_cast<float>(std::exp(-1.0 / (0.03 * sr)));
    thumpPhase_ = 0.0;
    baseThumpFrequencyHz_ = std::min(f0, 0.44 * sr);
    thumpFrequencyHz_ = std::min(baseThumpFrequencyHz_ * targetRatio, 0.44 * sr);
    const double thumpScale = clampd(static_cast<double>(params.thumpLevelScale), 0.0, 4.0);
    const double cavityScale = clampd(static_cast<double>(params.cavityLevelScale), 0.0, 4.0);
    thumpAmp_ = static_cast<float>(out * 0.33 * thumpScale);
    thumpEnv_ = 1.0f;
    thumpEnvDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (std::max(0.05, baseT60 * 0.65) * sr)));

    // Kettle/air-cavity mode below the membrane fundamental.
    cavityPhase_ = 0.0;
    cavityFrequencyHz_ = std::min(thumpFrequencyHz_ * 0.56, 0.44 * sr);
    // The lowest air mode responds most strongly to central hits.
    // Feed low-passed head motion back into the radiated cavity pressure.
    airDrive_ = params.radialModes ? static_cast<float>(.24 * cavityScale * (1. - strikePosition)) : 0.f;
    airState_ = 0;
    airRate_ = static_cast<float>(1. - std::exp(-kTwoPi * cavityFrequencyHz_ / sr));
    cavityAmp_ = static_cast<float>(out * 0.13 * cavityScale *
                                  (params.radialModes ? 1.13 - .62 * strikePosition : 1.));
    cavityEnv_ = 1.0f;
    cavityEnvDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (std::max(0.06, baseT60 * 0.55) * sr)));

    const double spread = clampd(static_cast<double>(params.stereoSpread), 0.0, 1.0);
    const double pan = clampd((static_cast<double>(midi_) - 48.0) / 36.0, -1.0, 1.0) * 0.26 *
                       (1.0 + 2.0 * spread);
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));
    useDoubletSide_ = spread > 0.0;
    // Symmetric side gains keep the mono sum side-neutral and match the
    // previous L-R doublet width (2 x 3.40).
    sideL_ = static_cast<float>(3.40 * spread);
    sideR_ = static_cast<float>(-3.40 * spread);

    releaseCoeff_ = static_cast<float>(
        std::exp(-1.0 / (clampd(params.releaseSeconds, 0.005, 2.0) * sr)));
    levelDecay_ = static_cast<float>(std::exp(-std::log(1.0e3) / (baseT60 * sr)));
    levelEstimate_ = 1.0f;
    levelVelocityScale_ = static_cast<float>(0.05 + vel);

    clickGain_ = static_cast<float>(clampd(params.noiseLevel, 0.0, 2.0) * out * (0.36 + 0.16 * vel));
    clickEnv_ = 1.0f;
    clickDecay_ = static_cast<float>(std::exp(-1.0 / ((0.0023 - 0.0005 * vel) * sr)));
    clickLp1_ = clickLp2_ = 0.0f;
    clickA1_ = static_cast<float>(1.0 - std::exp(-kTwoPi * (2600.0 + 4800.0 * vel) / sr));
    clickA2_ = static_cast<float>(1.0 - std::exp(-kTwoPi * (500.0 + 1700.0 * vel) / sr));
    clickAttackTotal_ = std::max(1, static_cast<int>(std::lround(0.0003 * sr)));
    clickAttackRemaining_ = clickAttackTotal_;
    rng_ = SplitMix64(mixSeed(params.strikeSeed ? params.strikeSeed : noteId, static_cast<uint64_t>(midi_) * 2654435761ULL + 29ULL));
}

void MembraneVoice::release() {
    if (active_ && ghostFadeRemaining_ == 0) {
        releasing_ = true;
    }
}

void MembraneVoice::beginFadeOut(int fadeSamples) {
    const int fade = std::max(1, fadeSamples);
    ghostFadeRemaining_ = fade;
    ghostFadeTotal_ = fade;
    active_ = true;
}

void MembraneVoice::setPitchRatio(double pitchRatio) {
    if (!active_ || !std::isfinite(pitchRatio) || pitchRatio <= 0.0) {
        return;
    }
    pitchRatio = std::min(pitchRatio, .44 * sampleRate_ / baseThumpFrequencyHz_);
    targetPitchRatio_ = pitchRatio;
    pitchRatio_ = bank_.retune(pitchRatio);
    // A live retune/bend settles immediately; cancel any remaining attack glide.
    pitchGlideElapsed_ = pitchGlideTotal_;
    pitchGlideDrop_ = 0.0;
    thumpFrequencyHz_ = std::min(baseThumpFrequencyHz_ * pitchRatio, 0.44 * sampleRate_);
    cavityFrequencyHz_ = std::min(thumpFrequencyHz_ * 0.56, 0.44 * sampleRate_);
    airRate_ = static_cast<float>(1. - std::exp(-kTwoPi * cavityFrequencyHz_ / sampleRate_));
}

float MembraneVoice::stealScore() const {
    if (ghostFadeRemaining_ > 0) {
        return 0.0f;
    }
    return levelEstimate_ * releaseGain_ * levelVelocityScale_;
}

void MembraneVoice::addSamples(float* left, float* right, int frames) {
    if (!active_ || frames <= 0) {
        return;
    }

    if (sineTable_ == nullptr) {
        sineTable_ = sharedSineTable().data();
    }
    const double phaseScale = kTwoPi / sampleRate_;

    // Steady state (glide settled, click finished, no ghost fade/release):
    // one tight pass over the samples with the body filter state in a local
    // object so it stays in registers, and with the click/glide/ghost/release
    // branches removed. The arithmetic matches the general path below.
    const bool useSide = useDoubletSide_;
    if (pitchGlideElapsed_ >= pitchGlideTotal_ && clickEnv_ <= 1.0e-5f && ghostFadeRemaining_ == 0 &&
        contactRemaining_ == 0 && !releasing_) {
        BodyResonator::State bodyState = body_.captureState();
        const float panL = panL_;
        const float panR = panR_;
        const float sideL = sideL_;
        const float sideR = sideR_;
        const float releaseGain = releaseGain_;
        const float levelDecay = levelDecay_;
        float level = levelEstimate_;
        uint64_t age = ageSamples_;
        for (int i = 0; i < frames; ++i) {
            float partner = 0.0f;
            float sample = useSide ? bank_.processSampleSplit(partner) : bank_.processSample();
            if (thumpAmp_ > 0.0f && thumpEnv_ > 1.0e-6f) {
                const double freqNow = thumpFrequencyHz_ *
                                       (1.0 + static_cast<double>(drop_) * static_cast<double>(dropEnv_));
                thumpPhase_ += phaseScale * std::min(freqNow, .45 * sampleRate_);
                if (thumpPhase_ >= kTwoPi) {
                    thumpPhase_ -= kTwoPi;
                }
                sample += thumpAmp_ * thumpEnv_ * sharedSineLookup(sineTable_, thumpPhase_);
                thumpEnv_ *= thumpEnvDecay_;
                dropEnv_ *= dropDecay_;
            }
            if (cavityAmp_ > 0.0f && cavityEnv_ > 1.0e-6f) {
                cavityPhase_ += phaseScale * cavityFrequencyHz_;
                if (cavityPhase_ >= kTwoPi) {
                    cavityPhase_ -= kTwoPi;
                }
                airState_ += airRate_ * (sample - airState_);
                sample += cavityAmp_ * cavityEnv_ * sharedSineLookup(sineTable_, cavityPhase_) + airDrive_ * airState_;
                cavityEnv_ *= cavityEnvDecay_;
            }
            sample = BodyResonator::processWith(bodyState, sample);
            sample *= releaseGain;
            const float sideOut = useSide ? partner * releaseGain : 0.0f;
            if (!std::isfinite(sample) || !std::isfinite(sideOut)) {
                body_.restoreState(bodyState);
                active_ = false;
                levelEstimate_ = level;
                ageSamples_ = age;
                return;
            }
            if (useSide) {
                left[i] += std::fma(sideL, sideOut, sample * panL);
                right[i] += std::fma(sideR, sideOut, sample * panR);
            } else {
                left[i] = std::fma(sample, panL, left[i]);
                right[i] = std::fma(sample, panR, right[i]);
            }
            ++age;
            level *= levelDecay;
            if (level < 1.0e-7f) {
                body_.restoreState(bodyState);
                active_ = false;
                levelEstimate_ = level;
                ageSamples_ = age;
                return;
            }
        }
        body_.restoreState(bodyState);
        levelEstimate_ = level;
        ageSamples_ = age;
        return;
    }

    for (int i = 0; i < frames; ++i) {
        if (pitchGlideElapsed_ < pitchGlideTotal_) {
            ++pitchGlideElapsed_;
            if (pitchGlideElapsed_ >= pitchGlideTotal_) {
                bank_.retune(targetPitchRatio_);
            } else if ((pitchGlideElapsed_ & 127) == 0) {
                const double remain = 1.0 - static_cast<double>(pitchGlideElapsed_) /
                                                static_cast<double>(pitchGlideTotal_);
                bank_.retune(targetPitchRatio_ * (1.0 + pitchGlideDrop_ * remain * remain));
            }
        }

        float partner = 0.0f;
        float sample = useSide ? bank_.processSampleSplit(partner) : bank_.processSample();
        float sideOut = partner;
        if (thumpAmp_ > 0.0f && thumpEnv_ > 1.0e-6f) {
            const double freqNow = thumpFrequencyHz_ *
                                   (1.0 + static_cast<double>(drop_) * static_cast<double>(dropEnv_));
            thumpPhase_ += phaseScale * std::min(freqNow, .45 * sampleRate_);
            if (thumpPhase_ >= kTwoPi) {
                thumpPhase_ -= kTwoPi;
            }
            sample += thumpAmp_ * thumpEnv_ * sharedSineLookup(sineTable_, thumpPhase_);
            thumpEnv_ *= thumpEnvDecay_;
            dropEnv_ *= dropDecay_;
        }
        if (cavityAmp_ > 0.0f && cavityEnv_ > 1.0e-6f) {
            cavityPhase_ += phaseScale * cavityFrequencyHz_;
            if (cavityPhase_ >= kTwoPi) {
                cavityPhase_ -= kTwoPi;
            }
            airState_ += airRate_ * (sample - airState_);
            sample += cavityAmp_ * cavityEnv_ * sharedSineLookup(sineTable_, cavityPhase_) + airDrive_ * airState_;
            cavityEnv_ *= cavityEnvDecay_;
        }
        if (contactRemaining_ > 0) {
            const float p = 1.0f - static_cast<float>(contactRemaining_) /
                                      static_cast<float>(contactTotal_);
            const float contactGain =
                0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
            sample *= contactGain;
            sideOut *= contactGain;
            --contactRemaining_;
        }
        sample = body_.process(sample);

        if (clickEnv_ > 1.0e-5f) {
            const float white = rng_.bipolar();
            clickLp1_ += clickA1_ * (white - clickLp1_);
            clickLp2_ += clickA2_ * (clickLp1_ - clickLp2_);
            float attackGain = 1.0f;
            if (clickAttackRemaining_ > 0) {
                const float p = 1.0f - static_cast<float>(clickAttackRemaining_) /
                                          static_cast<float>(clickAttackTotal_);
                attackGain = 0.5f * (1.0f - static_cast<float>(std::cos(kPi * static_cast<double>(p))));
                --clickAttackRemaining_;
            }
            sample += (clickLp1_ - clickLp2_) * clickEnv_ * clickGain_ * 1.5f * attackGain;
            clickEnv_ *= clickDecay_;
        }

        sample *= releaseGain_;
        sideOut *= releaseGain_;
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

        if (useSide) {
            left[i] += std::fma(sideL_, sideOut, sample * panL_);
            right[i] += std::fma(sideR_, sideOut, sample * panR_);
        } else {
            left[i] = std::fma(sample, panL_, left[i]);
            right[i] = std::fma(sample, panR_, right[i]);
        }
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

} // namespace proto
