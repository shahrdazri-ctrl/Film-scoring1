#include "core/plucked_string.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace proto {

namespace {
constexpr float kSqrtHalf = 0.7071067811865475f;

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
    t60_ = 4.0;
    pitchRatio_ = 1.0;
    dampingParam_ = 0.55;
    panL_ = panR_ = kSqrtHalf;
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
    const cd loopFilter = d + (1.0 - d) * 0.5 * (1.0 + z);

    // First-order all-pass fractional delay H(z) = (a + z^-1) / (1 + a z^-1)
    // with a = (1-frac)/(1+frac): unity magnitude at every frequency, so the
    // loop does not lose extra gain to linear interpolation at high pitches.
    // Mirror the render-path shortcuts exactly: frac <= 0.0001 is a pure
    // integer read, frac >= 0.999999 is one extra integer sample, and all
    // other fractions use the first-order all-pass.
    auto allpassResponse = [&](double frac) {
        if (frac <= 0.0001) {
            return cd(1.0, 0.0);
        }
        if (frac >= 0.999999) {
            return z;
        }
        const double a = (1.0 - frac) / (1.0 + frac);
        return (a + z) / (1.0 + a * z);
    };

    // Find q in [max(1, P-2), P] so the total loop phase equals -w*P (mod 2π).
    // The bracket spans less than one period, so the root nearest a full period
    // is unique and gives the fundamental loop frequency.
    auto phaseError = [&](double q) {
        const double i0 = std::floor(q);
        const double frac = q - i0;
        const cd interp = allpassResponse(frac);
        const double phi = w * period - w * i0 + std::arg(interp) + std::arg(loopFilter);
        return phi;
    };

    double lo = std::max(1.0, period - 2.0);
    double hi = std::max(lo + 1.0e-6, period);
    double elo = phaseError(lo);
    double ehi = phaseError(hi);
    // phaseError decreases with q. Wrapped roots near 0 are the ones we want.
    for (int iter = 0; iter < 52; ++iter) {
        const double mid = 0.5 * (lo + hi);
        double emid = phaseError(mid);
        if ((elo > 0.0 && emid > 0.0) || (elo <= 0.0 && emid <= 0.0)) {
            lo = mid;
            elo = emid;
        } else {
            hi = mid;
            ehi = emid;
        }
    }
    (void)ehi;
    double q = 0.5 * (lo + hi);
    q = std::min(q, static_cast<double>(bufferSize_ - 4));
    q = std::max(q, 1.0);

    const double i0 = std::floor(q);
    const double frac = q - i0;
    const double a = (frac > 0.0001 && frac < 0.999999) ? (1.0 - frac) / (1.0 + frac) : 0.0;
    const double magProduct = std::max(1.0e-3, std::abs(loopFilter)); // all-pass magnitude is 1
    const double targetGain = std::pow(10.0, -3.0 / (f0 * t60Target));
    loopGain_ = static_cast<float>(std::min(0.99995, targetGain / magProduct));
    delaySamples_ = q;
    delayInt_ = static_cast<int>(i0);
    delayFrac_ = static_cast<float>(frac);
    allpassCoeff_ = static_cast<float>(a);
}

double PluckedStringVoice::dampingForLoop(double f0, double dampingParam, double t60Target) const {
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
    auto filterMag = [w](double mix) {
        const double d = 1.0 - mix;
        const double c = std::cos(0.5 * w);
        return std::sqrt(d * d + (1.0 - d * d) * c * c);
    };
    const double neededFilterMag = targetGain / 0.9995; // keep loopGain <= 0.9995
    if (filterMag(avgWeight) < neededFilterMag) {
        double lo = 0.0;
        double hi = avgWeight;
        for (int iter = 0; iter < 40; ++iter) {
            const double mid = 0.5 * (lo + hi);
            if (filterMag(mid) >= neededFilterMag) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        avgWeight = lo;
    }
    return 1.0 - avgWeight;
}

void PluckedStringVoice::start(uint64_t noteId, int midi, float velocity, const PluckedStringParams& params,
                               double pitchRatio) {
    active_ = true;
    releasing_ = false;
    cleanProbe_ = false;
    ghostFadeRemaining_ = 0;
    ghostFadeTotal_ = 1;
    noteId_ = noteId;
    midi_ = std::clamp(midi, 0, 127);
    ageSamples_ = 0;
    releaseGain_ = 1.0f;

    const double sr = sampleRate_;
    const double baseHz = midiToHz(static_cast<double>(midi_));
    pitchRatio_ = clampPluckPitchRatio(pitchRatio, midi_, maxBufferSize_, sr);
    const double f0 = baseHz * pitchRatio_;
    dampingParam_ = static_cast<double>(params.damping);
    const double vel = std::clamp(static_cast<double>(velocity), 0.001, 1.0);
    const double velGain = std::pow(vel, 1.25);
    const double out = clampd(static_cast<double>(params.outputLevel), 0.0, 2.0) * velGain;
    const double period = sr / f0;

    t60_ = pluckT60Design(midi_, static_cast<double>(params.decayScale));
    // Size the logical ring to the active note's period (power of two plus
    // margin). Capacity stays at maxBufferSize_, so this never allocates.
    const int activeSize = std::min(
        maxBufferSize_, nextPowerOfTwo(std::max(64, static_cast<int>(std::ceil(period)) + 8)));
    bufferSize_ = activeSize;
    bufferMask_ = activeSize - 1;
    const double d = dampingForLoop(f0, dampingParam_, t60_);
    calibrateLoop(f0, d, t60_);
    dampingCoeff_ = static_cast<float>(d);

    buffer_.resize(static_cast<size_t>(bufferSize_));
    std::fill(buffer_.begin(), buffer_.end(), 0.0f);
    writePos_ = 0;
    prevRaw_ = 0.0f;
    prevApY_ = 0.0f;

    const double pos = clampd(static_cast<double>(params.pluckPosition), 0.05, 0.5);
    int M = static_cast<int>(std::lround(pos * period));
    M = std::max(1, std::min(M, static_cast<int>(excBuffer_.size()) - 2));
    excRingLength_ = M + 1;
    excNear_ = 0;
    excFar_ = 1;
    for (int i = 0; i < excRingLength_; ++i) {
        excBuffer_[static_cast<size_t>(i)] = 0.0f;
    }
    excNoiseSamples_ = std::max(4, static_cast<int>(std::ceil(period)));
    excTotalSamples_ = excNoiseSamples_ + M;
    excPos_ = 0;

    excGain_ = static_cast<float>(out);
    rng_ = SplitMix64(mixSeed(noteId, static_cast<uint64_t>(midi_) * 2654435761ULL + 41ULL));

    const double pan = clampd((static_cast<double>(midi_) - 55.0) / 42.0, -1.0, 1.0) * 0.24;
    const double angle = (pan + 1.0) * kPi * 0.25;
    panL_ = static_cast<float>(std::cos(angle));
    panR_ = static_cast<float>(std::sin(angle));

    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sr)));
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
    releaseGain_ = 1.0f;
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / (0.035 * sampleRate_)));
    levelEstimate_ = 1.0f;
    levelDecay_ = 1.0f;
    levelVelocityScale_ = 1.0f;

    const double sr = sampleRate_;
    const double f0 = clampd(frequencyHz, 20.0, 0.4 * sr);
    probeFrequencyHz_ = f0;
    t60_ = std::max(0.1, t60Seconds);
    const double period = sr / f0;
    const int activeSize = std::min(
        maxBufferSize_, nextPowerOfTwo(std::max(64, static_cast<int>(std::ceil(period)) + 8)));
    bufferSize_ = activeSize;
    bufferMask_ = activeSize - 1;

    const double d = dampingForLoop(f0, static_cast<double>(params.damping), t60_);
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
    if (active_ && ghostFadeRemaining_ == 0) {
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
        // the old history up so the newest contiguous samples stay directly
        // behind writePos_ after a downward retune or bend (older wrapped
        // history is not recovered).
        const int oldSize = bufferSize_;
        const int delta = needed - oldSize;
        buffer_.resize(static_cast<size_t>(needed));
        std::copy_backward(buffer_.begin(), buffer_.begin() + oldSize, buffer_.begin() + needed);
        std::fill(buffer_.begin(), buffer_.begin() + delta, 0.0f);
        writePos_ += delta;
        bufferSize_ = needed;
        bufferMask_ = needed - 1;
    }
    const double d = dampingForLoop(f0, dampingParam_, t60_);
    calibrateLoop(f0, d, t60_);
    dampingCoeff_ = static_cast<float>(d);
    pitchRatio_ = applied;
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

    for (int i = 0; i < frames; ++i) {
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
        } else if (delayFrac_ >= 0.999999f) {
            raw = raw1;
        } else {
            raw = allpassCoeff_ * raw0 + raw1 - allpassCoeff_ * prevApY_;
            prevApY_ = raw;
        }

        // Loop damping filter: d*raw + (1-d)*average(raw[n], raw[n-1]).
        const float avg = 0.5f * (raw + prevRaw_);
        const float loopFiltered = dampingCoeff_ * raw + (1.0f - dampingCoeff_) * avg;
        prevRaw_ = raw;

        float excitation = 0.0f;
        if (excPos_ < excTotalSamples_) {
            float u = 0.0f;
            if (excPos_ < excNoiseSamples_) {
                u = rng_.bipolar();
            }
            excBuffer_[static_cast<size_t>(excNear_)] = u;
            const float delayed = excBuffer_[static_cast<size_t>(excFar_)];
            excitation = 0.5f * (u - delayed) * excGain_;
            ++excPos_;
            excNear_ = (excNear_ + 1) % excRingLength_;
            excFar_ = (excFar_ + 1) % excRingLength_;
        }

        buffer_[static_cast<size_t>(writePos_)] = loopGain_ * loopFiltered + excitation;
        writePos_ = (writePos_ + 1) & bufferMask_;

        float sample = raw * releaseGain_;
        bool ghostDone = false;
        if (ghostFadeRemaining_ > 0) {
            sample *= ghostFadeGain(ghostFadeRemaining_, ghostFadeTotal_);
            --ghostFadeRemaining_;
            ghostDone = (ghostFadeRemaining_ == 0);
        }
        if (!std::isfinite(sample)) {
            active_ = false;
            return;
        }

        left[i] += sample * panL_;
        right[i] += sample * panR_;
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
