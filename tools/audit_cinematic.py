#!/usr/bin/env python3
"""Audit the five cinematic factory presets from film_cinematic_probe output.

This is an evidence tool, not a listening test. It measures the rendered probe
audio (BS.1770-4 integrated loudness, 4x/8x true peak, spectral balance,
stereo/mono compatibility, envelope and macro behaviour) and checks explicit
gates from the project blueprint. Subjective sound quality still requires human
listeners; see docs/listening-protocol.md.

Usage:
    python3 tools/audit_cinematic.py \
        [--meta artifacts/prototype/cinematic_probe.json] \
        [--out artifacts/prototype/cinematic_audit.json]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import statistics
import sys
from pathlib import Path

try:
    import numpy as np
    from scipy.io import wavfile
    from scipy.signal import butter, hilbert, lfilter, resample_poly, sosfiltfilt, welch
except ImportError as exc:  # pragma: no cover - environment guard
    print(
        "audit_cinematic.py needs numpy and scipy; install them before running "
        f"({exc}).",
        file=sys.stderr,
    )
    raise SystemExit(2)

SR = 48000
PRESET_IDS = (7, 8, 9, 10, 11)
EXPECTED_MODES = {7: "Drone", 8: "Tension", 9: "Riser", 10: "Whoosh", 11: "Impact"}
EXPECTED_NAMES = {
    7: "Black Tide",
    8: "Suspended Floor",
    9: "Ascent Engine",
    10: "Passing Front",
    11: "Monolith Fall",
}

# K-weighting filter coefficients (ITU-R BS.1770-4, 48 kHz).
K_STAGE1_B = [1.53512485958697, -2.69169618940638, 1.19839281085285]
K_STAGE1_A = [1.0, -1.69065929318241, 0.73248077421585]
K_STAGE2_B = [1.0, -2.0, 1.0]
K_STAGE2_A = [1.0, -1.99004745483398, 0.99007225036621]

CRITERIA = {
    "loudnessSpreadMaxLu": 1.5,
    "defaultPeakMaxDbfs": -3.0,
    "pushedTruePeakMaxDbfs": -1.0,
    "subSideToMidMaxDb": -15.0,
    "stereoCorrelationMin": 0.5,
    "foldDownLossMaxDb": 3.0,
    "finalTailMaxDbfs": -50.0,
    "pushedLimiterMinReductionDb": 0.2,
    "pushedCompressorMinReductionDb": 0.5,
    "velocityLoudnessDiffMinLu": 1.5,
    "velocitySoftFloorLu": -45.0,
    "macroDynamicsDiffMinLu": 1.5,
    "macroTimbreCentroidMinRatio": 1.15,
    "macroAirHfMinGainDb": 0.5,
    "macroMotionLineMinGain": 0.05,
    "macroSpaceMinGainLu": 0.5,
    "macroWidthHighMinSideMidGainDb": 20.0,
    "macroWeightMinGainLu": 1.5,
    "distinctMinDistance": 0.85,
    "masterLatencySamples": 372,
}

LIMITATIONS = [
    "No human listening test has been run yet. The listening pack can be built and scored, but subjective preference, realism and cinematic impact are unverified until reviewers return forms.",
    "Probe clips are offline 48 kHz synthetic performances. Other registers, densities, chords and sample rates may produce different loudness and peak values.",
    "Loudness matching is calibrated on the five supplied performance probe scores; it is not a guarantee for arbitrary material.",
    "The master chain adds 372 samples (7.75 ms at 48 kHz) of limiter look-ahead latency. The probe trims it for analysis; real-time hosts must compensate. Enabling or disabling the master chain at runtime resets chain state and can create a transition transient.",
    "K-weighting uses the standard 48 kHz BS.1770-4 biquads. True peak is an 8x polyphase resample estimate, not a certified hardware meter.",
    "The Braam engine mode is implemented and unit-tested, but no factory preset uses it.",
    "Velocity and macro checks measure the supplied probe scores only. They confirm audible response and direction, not artistic sufficiency.",
]


def hash_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def load_wav(path: Path) -> np.ndarray:
    rate, data = wavfile.read(str(path))
    if rate != SR:
        raise ValueError(f"{path}: expected {SR} Hz, got {rate} Hz")
    if data.ndim != 2 or data.shape[1] != 2:
        raise ValueError(f"{path}: expected stereo, got shape {data.shape}")
    if data.dtype != np.float32:
        raise ValueError(f"{path}: expected 32-bit float WAV, got {data.dtype}")
    return data.astype(np.float64, copy=False)


def db_power(value: float) -> float:
    return float(10.0 * math.log10(max(value, 1.0e-30)))


def dbfs(amplitude: float) -> float:
    return float(20.0 * math.log10(max(amplitude, 1.0e-15)))


def integrated_lufs(x: np.ndarray) -> float:
    """BS.1770-4 integrated loudness for stereo 48 kHz audio (L/R weight 1)."""
    y = lfilter(K_STAGE1_B, K_STAGE1_A, x, axis=0)
    y = lfilter(K_STAGE2_B, K_STAGE2_A, y, axis=0)
    n = y.shape[0]
    block = min(int(0.4 * SR), n)
    hop = int(0.1 * SR)
    starts = [0] if n <= block else range(0, n - block + 1, hop)
    mean_squares = np.array(
        [np.mean(y[s : s + block, 0] ** 2) + np.mean(y[s : s + block, 1] ** 2) for s in starts]
    )
    loudness = -0.691 + 10.0 * np.log10(np.maximum(mean_squares, 1.0e-30))
    abs_gate = loudness > -70.0
    if not np.any(abs_gate):
        return -120.0
    relative_gate = -0.691 + 10.0 * np.log10(np.mean(mean_squares[abs_gate])) - 10.0
    keep = abs_gate & (loudness > relative_gate)
    if not np.any(keep):
        return -120.0
    return float(-0.691 + 10.0 * np.log10(np.mean(mean_squares[keep])))


def true_peak_db(x: np.ndarray) -> tuple[float, float]:
    """Return (4x, 8x) true-peak estimates in dBFS."""
    tp4 = 0.0
    tp8 = 0.0
    for ch in range(2):
        channel = x[:, ch]
        up = resample_poly(channel, 8, 1)
        tp8 = max(tp8, float(np.max(np.abs(up))))
        # The 8x grid contains the 4x grid at even indices and the original at
        # multiples of 8; include the original explicitly for safety.
        tp4 = max(tp4, float(np.max(np.abs(up[::2]))), float(np.max(np.abs(channel))))
    return dbfs(tp4), dbfs(tp8)


def rms_db(x: np.ndarray) -> float:
    if x.shape[0] == 0:
        return -120.0
    return db_power(float(np.mean(x[:, 0] ** 2 + x[:, 1] ** 2) * 0.5))


def stereo_metrics(x: np.ndarray) -> dict:
    left, right = x[:, 0], x[:, 1]
    mid = 0.5 * (left + right)
    side = 0.5 * (left - right)
    mid_rms = float(np.sqrt(np.mean(mid**2)))
    side_rms = float(np.sqrt(np.mean(side**2)))
    stereo_rms = float(np.sqrt((np.mean(left**2) + np.mean(right**2)) * 0.5))
    corr = float(np.corrcoef(left, right)[0, 1]) if np.std(left) > 0 and np.std(right) > 0 else 0.0
    side_mid_db = dbfs(side_rms) - dbfs(mid_rms)
    fold_loss_db = dbfs(stereo_rms) - dbfs(mid_rms)

    low_sos = butter(4, 120.0 / (SR / 2.0), btype="low", output="sos")
    low_left = sosfiltfilt(low_sos, left)
    low_right = sosfiltfilt(low_sos, right)
    low_mid = 0.5 * (low_left + low_right)
    low_side = 0.5 * (low_left - low_right)
    low_side_mid_db = dbfs(float(np.sqrt(np.mean(low_side**2)))) - dbfs(float(np.sqrt(np.mean(low_mid**2))))
    return {
        "correlation": corr,
        "sideMidRatioDb": float(side_mid_db),
        "foldDownLossDb": float(fold_loss_db),
        "subSideMidRatioDb": float(low_side_mid_db),
        "leftRightBalanceDb": dbfs(float(np.sqrt(np.mean(left**2)))) - dbfs(float(np.sqrt(np.mean(right**2)))),
    }


def spectrum_metrics(x: np.ndarray, nperseg: int = 8192) -> dict:
    mid = 0.5 * (x[:, 0] + x[:, 1])
    if mid.shape[0] < nperseg:
        nperseg = max(256, 2 ** int(math.floor(math.log2(mid.shape[0]))))
    freqs, power = welch(mid, SR, nperseg=nperseg, noverlap=nperseg // 2)
    total = float(np.trapezoid(power, freqs)) + 1.0e-30
    centroid = float(np.trapezoid(freqs * power, freqs) / total)

    def band(lo: float, hi: float) -> float:
        mask = (freqs >= lo) & (freqs < hi)
        return float(np.trapezoid(power[mask], freqs[mask]) / total)

    hf_sos = butter(4, 1500.0 / (SR / 2.0), btype="high", output="sos")
    high = sosfiltfilt(hf_sos, x, axis=0)
    hf_rms = db_power(float(np.mean(high**2)))
    return {
        "spectralCentroidHz": centroid,
        "subFraction20to120Hz": band(20.0, 120.0),
        "lowMidFraction120to400Hz": band(120.0, 400.0),
        "highFractionAbove2kHz": band(2000.0, 24000.0),
        "hf1500Fraction": band(1500.0, 24000.0),
        "hf1500RmsDb": float(hf_rms),
    }


def envelope_trace(mid: np.ndarray, window_seconds: float = 0.03) -> np.ndarray:
    n = max(1, int(window_seconds * SR))
    frames = mid.shape[0] // n
    if frames == 0:
        return np.zeros(1)
    trimmed = mid[: frames * n].reshape(frames, n)
    return np.sqrt(np.mean(trimmed**2, axis=1) + 1.0e-20)


def envelope_cv(x: np.ndarray) -> float:
    envelope = envelope_trace(0.5 * (x[:, 0] + x[:, 1]))
    return float(np.std(envelope) / (np.mean(envelope) + 1.0e-12))


def pan_center(x: np.ndarray, start: float, end: float) -> float:
    segment = x[int(start * SR) : int(end * SR)]
    left = float(np.sqrt(np.mean(segment[:, 0] ** 2) + 1.0e-20))
    right = float(np.sqrt(np.mean(segment[:, 1] ** 2) + 1.0e-20))
    return float((right - left) / (right + left))


def modulation_index(x: np.ndarray, freq_hz: float, start: float, end: float) -> float:
    """Amplitude-modulation line magnitude at freq_hz relative to mean envelope."""
    mid = 0.5 * (x[:, 0] + x[:, 1])
    segment = mid[int(start * SR) : int(end * SR)]
    envelope = np.abs(hilbert(segment))
    mean = float(np.mean(envelope))
    if mean <= 1.0e-12:
        return 0.0
    centred = envelope - mean
    ticks = np.arange(centred.shape[0]) / SR
    coeff = 2.0 / centred.shape[0] * np.sum(centred * np.exp(-2j * np.pi * freq_hz * ticks))
    return float(abs(coeff) / mean)


def clip_metrics(x: np.ndarray, include_true_peak: bool = False) -> dict:
    peak = float(np.max(np.abs(x))) if x.size else 0.0
    finite = bool(np.all(np.isfinite(x)))
    metrics = {
        "frames": int(x.shape[0]),
        "seconds": round(x.shape[0] / SR, 4),
        "finite": finite,
        "maxAbs": peak,
        "samplePeakDbfs": dbfs(peak),
        "rmsDbfs": rms_db(x),
        "lufsIntegrated": integrated_lufs(x) if finite else -120.0,
        "crestDb": dbfs(peak) - rms_db(x),
        "envelopeCv": envelope_cv(x) if finite else 0.0,
        "tailRmsDbfs": rms_db(x[-int(0.25 * SR) :]) if finite and x.shape[0] > int(0.25 * SR) else -120.0,
        "dcOffset": float(np.mean(x)) if finite else 0.0,
    }
    if include_true_peak and finite:
        tp4, tp8 = true_peak_db(x)
        metrics["truePeak4xDbfs"] = tp4
        metrics["truePeak8xDbfs"] = tp8
    if finite:
        metrics.update(stereo_metrics(x))
        metrics.update(spectrum_metrics(x))
    else:
        metrics.update(
            {key: float("nan") for key in (
                "correlation", "sideMidRatioDb", "foldDownLossDb", "subSideMidRatioDb",
                "leftRightBalanceDb", "spectralCentroidHz", "subFraction20to120Hz",
                "lowMidFraction120to400Hz", "highFractionAbove2kHz", "hf1500Fraction",
                "hf1500RmsDb")}
        )
    return metrics


def segment_spectrum(x: np.ndarray, start: float, end: float) -> dict:
    segment = x[int(start * SR) : int(end * SR)]
    return spectrum_metrics(segment, nperseg=4096)


def mode_metrics(preset_id: int, x: np.ndarray) -> dict:
    if preset_id == 7:  # black tide: sustained evolving drone
        early = rms_db(x[int(1.0 * SR) : int(2.0 * SR)])
        middle = rms_db(x[int(3.0 * SR) : int(6.0 * SR)])
        tail = rms_db(x[int(12.5 * SR) : int(13.5 * SR)])
        envelope = envelope_trace(0.5 * (x[:, 0] + x[:, 1]), 0.05)
        return {
            "sustainDeltaDb": middle - early,
            "sustainEnvelopeCv": float(np.std(envelope) / (np.mean(envelope) + 1e-12)),
            "releaseTailDropDb": middle - tail,
            "spectralCentroidHz": spectrum_metrics(x)["spectralCentroidHz"],
            "subFraction20to120Hz": spectrum_metrics(x)["subFraction20to120Hz"],
        }
    if preset_id == 8:  # suspended floor: tension bed + 2 Hz pulse
        return {
            "pulseLine2HzBeforeSecondNote": modulation_index(x, 2.0, 0.50, 1.95),
            "pulseLine2HzAfterBothNotes": modulation_index(x, 2.0, 3.0, 4.5),
            "sustainRmsDbfs": rms_db(x[int(3.0 * SR) : int(6.0 * SR)]),
            "spectralCentroidHz": spectrum_metrics(x)["spectralCentroidHz"],
            "subFraction20to120Hz": spectrum_metrics(x)["subFraction20to120Hz"],
        }
    if preset_id == 9:  # ascent engine: rising energy, opening spectrum, release drop
        early = x[int(0.5 * SR) : int(2.0 * SR)]
        late = x[int(5.5 * SR) : int(8.0 * SR)]
        after = x[int(10.3 * SR) : int(11.9 * SR)]
        early_spec = spectrum_metrics(early, nperseg=4096)
        late_spec = spectrum_metrics(late, nperseg=4096)
        return {
            "riseRmsGainDb": rms_db(late) - rms_db(early),
            "riseCentroidRatio": late_spec["spectralCentroidHz"] / max(early_spec["spectralCentroidHz"], 1.0),
            "releaseDropDb": rms_db(late) - rms_db(after),
            "lateCentroidHz": late_spec["spectralCentroidHz"],
            "peakWindowDbfs": rms_db(late),
        }
    if preset_id == 10:  # passing front: 3 left-to-right passes, silent gaps
        passes = [(0.20, 3.0), (3.40, 6.2), (6.60, 9.4)]
        drifts = []
        for start, end in passes:
            early_pan = pan_center(x, start + 0.10, start + 0.80)
            late_pan = pan_center(x, end - 0.80, end - 0.10)
            drifts.append(late_pan - early_pan)
        pass_rms = [rms_db(x[int(a * SR) : int(b * SR)]) for a, b in passes]
        gap_rms = [
            rms_db(x[int(3.10 * SR) : int(3.35 * SR)]),
            rms_db(x[int(6.30 * SR) : int(6.55 * SR)]),
        ]
        return {
            "panDriftPerPass": drifts,
            "meanPanDrift": float(np.mean(drifts)),
            "minPanDrift": float(np.min(drifts)),
            "meanPassRmsDbfs": float(np.mean(pass_rms)),
            "passToGapDb": float(np.mean(pass_rms) - np.mean(gap_rms)),
            "passRmsSpreadDb": float(max(pass_rms) - min(pass_rms)),
            "spectralCentroidHz": spectrum_metrics(x)["spectralCentroidHz"],
        }
    # 11: monolith fall: onset-heavy hit with sub drop and ringing metal tail
    early = x[int(0.05 * SR) : int(0.55 * SR)]
    body = x[int(1.2 * SR) : int(2.0 * SR)]
    tail = x[int(4.0 * SR) : int(4.6 * SR)]
    early_spec = spectrum_metrics(x[int(0.15 * SR) : int(1.15 * SR)], nperseg=4096)
    predicted = x[int(3.4 * SR) : int(4.9 * SR)]
    return {
        "onsetDecayDb": rms_db(early) - rms_db(body),
        "firstHitSubFraction20to120Hz": early_spec["subFraction20to120Hz"],
        "firstHitLowMidFraction120to400Hz": early_spec["lowMidFraction120to400Hz"],
        "firstHitCentroidHz": early_spec["spectralCentroidHz"],
        "ringTailRmsDbfs": rms_db(tail),
        "secondHitRmsDbfs": rms_db(x[int(3.45 * SR) : int(3.95 * SR)]),
        "secondHitContrastDb": rms_db(x[int(3.45 * SR) : int(3.95 * SR)]) - rms_db(predicted),
        "tailToOnsetDb": rms_db(tail) - rms_db(early),
    }


def distinct_feature_vector(x: np.ndarray, mode: dict) -> np.ndarray:
    """Scale-invariant-ish feature vector for pairwise preset distinctness."""
    spec = spectrum_metrics(x)
    stereo = stereo_metrics(x)
    centroid = max(spec["spectralCentroidHz"], 1.0)
    return np.array(
        [
            math.log10(centroid / 100.0) / 1.5,
            (spec["subFraction20to120Hz"] - 0.4) / 0.35,
            math.sqrt(max(spec["highFractionAbove2kHz"], 0.0)),
            envelope_cv(x) / 0.8,
            abs(stereo["leftRightBalanceDb"]) / 3.0 + max(-stereo["sideMidRatioDb"], 0.0) / 24.0,
            float(mode.get("meanPanDrift", 0.0)),
            math.log10(max(1.0, abs(mode.get("riseRmsGainDb", 0.0))) + 1.0) / 1.5,
            float(mode.get("pulseLine2HzBeforeSecondNote", 0.0)) / 0.10,
            min(abs(mode.get("onsetDecayDb", 0.0)) / 25.0, 2.0),
        ],
        dtype=float,
    )


def analyze_probe(meta: dict, audio_dir: Path) -> dict:
    presets = {int(p["index"]): p for p in meta["presets"]}
    clips_by_file = {c["file"]: c for c in meta["clips"]}

    clips = {}
    raw_audio = {}
    failures_integrity = []
    if meta.get("sampleRate") != SR:
        failures_integrity.append(f"sampleRate is {meta.get('sampleRate')}, expected {SR}")
    if tuple(sorted(presets)) != PRESET_IDS:
        failures_integrity.append(f"preset indices are {sorted(presets)}, expected {list(PRESET_IDS)}")
    for preset_id in PRESET_IDS:
        preset = presets.get(preset_id, {})
        if preset.get("name") != EXPECTED_NAMES[preset_id]:
            failures_integrity.append(f"preset {preset_id} name {preset.get('name')!r}")
        if preset.get("cinematic", {}).get("mode") != EXPECTED_MODES[preset_id]:
            failures_integrity.append(
                f"preset {preset_id} mode {preset.get('cinematic', {}).get('mode')!r}, expected {EXPECTED_MODES[preset_id]}"
            )
        if not preset.get("master", {}).get("enabled") or not preset.get("master", {}).get("limiterEnabled"):
            failures_integrity.append(f"preset {preset_id} master chain or limiter is disabled")
        if not preset.get("cinematic", {}).get("enabled", False):
            failures_integrity.append(f"preset {preset_id} cinematic flag is disabled")

    expected_kinds = {"performance": 0, "pushed": 0, "velocity": 0, "macro": 0}
    files_on_disk = sorted(p.name for p in audio_dir.glob("*.wav")) if audio_dir.is_dir() else []
    listed_files = set()
    for clip in meta["clips"]:
        path = audio_dir / clip["file"]
        listed_files.add(clip["file"])
        if not path.is_file():
            failures_integrity.append(f"missing audio file {clip['file']}")
            continue
        expected_kinds[clip["kind"]] = expected_kinds.get(clip["kind"], 0) + 1
        if clip.get("latencySamples") != CRITERIA["masterLatencySamples"]:
            failures_integrity.append(
                f"{clip['file']}: latencySamples {clip.get('latencySamples')} != {CRITERIA['masterLatencySamples']}"
            )
        x = load_wav(path)
        if x.shape[0] != clip.get("frames") or x.shape[0] == 0:
            failures_integrity.append(f"{clip['file']}: frame count {x.shape[0]} != metadata {clip.get('frames')}")
        if not np.all(np.isfinite(x)):
            failures_integrity.append(f"{clip['file']}: non-finite samples")
        raw_audio[clip["file"]] = x
        include_tp = clip["kind"] in ("performance", "pushed")
        metrics = clip_metrics(x, include_true_peak=include_tp)
        metrics["file"] = clip["file"]
        metrics["kind"] = clip["kind"]
        metrics["presetIndex"] = clip["presetIndex"]
        metrics["sha256"] = hash_file(path)
        metrics["maxLimiterReductionDb"] = clip.get("maxLimiterReductionDb", 0.0)
        metrics["maxCompressorReductionDb"] = clip.get("maxCompressorReductionDb", 0.0)
        metrics["latencySamples"] = clip.get("latencySamples")
        if clip["kind"] in ("performance", "pushed", "velocity", "macro"):
            metrics["events"] = clip.get("events", [])
        if clip["kind"] == "velocity":
            metrics["velocityKind"] = clip["velocityKind"]
            metrics["velocity"] = clip["velocity"]
        if clip["kind"] == "macro":
            metrics["macroName"] = clip["macroName"]
            metrics["macroExtreme"] = clip["macroExtreme"]
            metrics["macroValue"] = clip["macroValue"]
        clips[clip["file"]] = metrics

    unexpected_files = sorted(set(files_on_disk) - listed_files)
    if unexpected_files:
        failures_integrity.append(f"unlisted WAV files in audio directory: {unexpected_files[:5]}")
    expected_counts = {"performance": 5, "pushed": 5, "velocity": 10, "macro": 70}
    for kind, count in expected_counts.items():
        if expected_kinds.get(kind, 0) != count:
            failures_integrity.append(f"clip kind {kind}: found {expected_kinds.get(kind, 0)}, expected {count}")

    return {
        "presets": presets,
        "clips": clips,
        "rawAudio": raw_audio,
        "integrityFailures": failures_integrity,
        "clipByFile": clips_by_file,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--meta", default="artifacts/prototype/cinematic_probe.json")
    parser.add_argument("--out", default="artifacts/prototype/cinematic_audit.json")
    parser.add_argument("--audio-dir", default="")
    args = parser.parse_args()

    meta_path = Path(args.meta)
    if not meta_path.is_file():
        print(f"Probe metadata not found: {meta_path}", file=sys.stderr)
        return 2
    meta = json.loads(meta_path.read_text())
    audio_dir = Path(args.audio_dir) if args.audio_dir else meta_path.parent / "cinematic"
    if not audio_dir.is_dir():
        print(f"Probe audio directory not found: {audio_dir}", file=sys.stderr)
        return 2

    analyzed = analyze_probe(meta, audio_dir)
    clips = analyzed["clips"]
    raw_audio = analyzed["rawAudio"]
    meta_clips = analyzed["clipByFile"]
    gates = {}
    failures_by_gate = {}

    def add_gate(name: str, failures: list[str], metrics: dict | None = None) -> None:
        gates[name] = {
            "pass": len(failures) == 0,
            "failures": failures,
            "metrics": metrics or {},
        }
        failures_by_gate[name] = failures

    # 1. Probe integrity -------------------------------------------------
    add_gate(
        "probe_integrity",
        analyzed["integrityFailures"],
        {
            "clipCounts": {
                kind: sum(1 for c in clips.values() if c["kind"] == kind)
                for kind in ("performance", "pushed", "velocity", "macro")
            },
            "presetCount": len(analyzed["presets"]),
            "sampleRate": meta.get("sampleRate"),
        },
    )

    # Gather per-preset clip references.
    perf = {}
    push = {}
    velocity = {}
    macros = {}
    for clip in meta["clips"]:
        metrics = clips.get(clip["file"])
        if metrics is None:
            continue
        preset_id = int(clip["presetIndex"])
        if clip["kind"] == "performance":
            perf[preset_id] = metrics
        elif clip["kind"] == "pushed":
            push[preset_id] = metrics
        elif clip["kind"] == "velocity":
            velocity.setdefault(preset_id, {})[clip["velocityKind"]] = metrics
        elif clip["kind"] == "macro":
            macros.setdefault(preset_id, {}).setdefault(clip["macroName"], {})[clip["macroExtreme"]] = metrics

    # 2. Loudness matching ----------------------------------------------
    failures = []
    perf_lufs = {pid: perf[pid]["lufsIntegrated"] for pid in PRESET_IDS if pid in perf}
    median_lufs = statistics.median(perf_lufs.values()) if perf_lufs else float("nan")
    deviations = {pid: perf_lufs.get(pid, float("nan")) - median_lufs for pid in PRESET_IDS}
    for pid in PRESET_IDS:
        if pid not in perf:
            failures.append(f"missing performance clip for preset {pid}")
            continue
        if abs(deviations[pid]) > CRITERIA["loudnessSpreadMaxLu"]:
            failures.append(
                f"preset {pid} integrated loudness {perf_lufs[pid]:.2f} LUFS deviates {deviations[pid]:+.2f} LU "
                f"from median {median_lufs:.2f} (limit {CRITERIA['loudnessSpreadMaxLu']} LU)"
            )
    add_gate(
        "loudness_matching",
        failures,
        {
            "medianLufs": median_lufs,
            "presetLufs": perf_lufs,
            "deviationLu": deviations,
            "maxAbsDeviationLu": max((abs(v) for v in deviations.values()), default=float("nan")),
            "limitLu": CRITERIA["loudnessSpreadMaxLu"],
        },
    )

    # 3. Headroom / true peak -------------------------------------------
    failures = []
    headroom_metrics = {}
    for pid in PRESET_IDS:
        perf_clip = perf.get(pid)
        push_clip = push.get(pid)
        if not perf_clip or not push_clip:
            failures.append(f"missing performance/pushed clip for preset {pid}")
            continue
        headroom_metrics[str(pid)] = {
            "defaultSamplePeakDbfs": perf_clip["samplePeakDbfs"],
            "defaultTruePeak4xDbfs": perf_clip.get("truePeak4xDbfs"),
            "defaultTruePeak8xDbfs": perf_clip.get("truePeak8xDbfs"),
            "pushedSamplePeakDbfs": push_clip["samplePeakDbfs"],
            "pushedTruePeak4xDbfs": push_clip.get("truePeak4xDbfs"),
            "pushedTruePeak8xDbfs": push_clip.get("truePeak8xDbfs"),
            "pushedMaxLimiterReductionDb": push_clip["maxLimiterReductionDb"],
            "pushedMaxCompressorReductionDb": push_clip["maxCompressorReductionDb"],
        }
        if perf_clip["samplePeakDbfs"] > CRITERIA["defaultPeakMaxDbfs"]:
            failures.append(
                f"preset {pid} default sample peak {perf_clip['samplePeakDbfs']:.2f} dBFS exceeds "
                f"{CRITERIA['defaultPeakMaxDbfs']} dBFS"
            )
        if perf_clip["truePeak8xDbfs"] > CRITERIA["defaultPeakMaxDbfs"]:
            failures.append(
                f"preset {pid} default 8x true peak {perf_clip['truePeak8xDbfs']:.2f} dBFS exceeds "
                f"{CRITERIA['defaultPeakMaxDbfs']} dBFS"
            )
        if push_clip["truePeak8xDbfs"] > CRITERIA["pushedTruePeakMaxDbfs"]:
            failures.append(
                f"preset {pid} pushed 8x true peak {push_clip['truePeak8xDbfs']:.3f} dBFS exceeds "
                f"{CRITERIA['pushedTruePeakMaxDbfs']} dBFS"
            )
        if push_clip["truePeak8xDbfs"] > push_clip["truePeak4xDbfs"] + 0.25:
            failures.append(
                f"preset {pid}: 8x true peak exceeds 4x by more than 0.25 dB; interpolation may be under-resolved"
            )
    add_gate(
        "headroom_and_true_peak",
        failures,
        {"presets": headroom_metrics, "limits": {
            "defaultPeakMaxDbfs": CRITERIA["defaultPeakMaxDbfs"],
            "pushedTruePeakMaxDbfs": CRITERIA["pushedTruePeakMaxDbfs"],
        }},
    )

    # 4. Master chain / limiter activity --------------------------------
    failures = []
    for pid in PRESET_IDS:
        push_clip = push.get(pid)
        perf_clip = perf.get(pid)
        if not push_clip or not perf_clip:
            failures.append(f"missing pushed/performance clip for preset {pid}")
            continue
        if push_clip["maxLimiterReductionDb"] < CRITERIA["pushedLimiterMinReductionDb"]:
            failures.append(
                f"preset {pid} pushed limiter reduction {push_clip['maxLimiterReductionDb']:.2f} dB is below "
                f"{CRITERIA['pushedLimiterMinReductionDb']} dB (limiter was not exercised)"
            )
        if push_clip["maxCompressorReductionDb"] < CRITERIA["pushedCompressorMinReductionDb"]:
            failures.append(
                f"preset {pid} pushed compressor reduction {push_clip['maxCompressorReductionDb']:.2f} dB is below "
                f"{CRITERIA['pushedCompressorMinReductionDb']} dB (compressor was not exercised)"
            )
        if push_clip["maxLimiterReductionDb"] > 12.0:
            failures.append(f"preset {pid} pushed limiter reduction {push_clip['maxLimiterReductionDb']:.2f} dB is excessive")
        if not push_clip["finite"] or not perf_clip["finite"]:
            failures.append(f"preset {pid} produced non-finite samples")
    add_gate(
        "master_chain_activity",
        failures,
        {
            "pushedLimiterReductionDb": {pid: push.get(pid, {}).get("maxLimiterReductionDb") for pid in PRESET_IDS},
            "pushedCompressorReductionDb": {pid: push.get(pid, {}).get("maxCompressorReductionDb") for pid in PRESET_IDS},
            "defaultCompressorReductionDb": {pid: perf.get(pid, {}).get("maxCompressorReductionDb") for pid in PRESET_IDS},
            "latencySamples": {pid: perf.get(pid, {}).get("latencySamples") for pid in PRESET_IDS},
        },
    )

    # 5. Stereo / mono compatibility ------------------------------------
    failures = []
    stereo_summary = {}
    for pid in PRESET_IDS:
        clip = perf.get(pid)
        if not clip:
            failures.append(f"missing performance clip for preset {pid}")
            continue
        stereo_summary[str(pid)] = {
            "correlation": clip["correlation"],
            "sideMidRatioDb": clip["sideMidRatioDb"],
            "foldDownLossDb": clip["foldDownLossDb"],
            "subSideMidRatioDb": clip["subSideMidRatioDb"],
            "leftRightBalanceDb": clip["leftRightBalanceDb"],
        }
        if clip["correlation"] < CRITERIA["stereoCorrelationMin"]:
            failures.append(
                f"preset {pid} correlation {clip['correlation']:.3f} < {CRITERIA['stereoCorrelationMin']}"
            )
        if clip["foldDownLossDb"] > CRITERIA["foldDownLossMaxDb"]:
            failures.append(
                f"preset {pid} fold-down loss {clip['foldDownLossDb']:.2f} dB > {CRITERIA['foldDownLossMaxDb']} dB"
            )
        if clip["subSideMidRatioDb"] > CRITERIA["subSideToMidMaxDb"]:
            failures.append(
                f"preset {pid} side/mid below 120 Hz {clip['subSideMidRatioDb']:.2f} dB > "
                f"{CRITERIA['subSideToMidMaxDb']} dB"
            )
        if abs(clip["leftRightBalanceDb"]) > 1.5:
            failures.append(f"preset {pid} overall L/R balance {clip['leftRightBalanceDb']:+.2f} dB exceeds 1.5 dB")
    add_gate(
        "stereo_and_mono_compatibility",
        failures,
        {"presets": stereo_summary, "limits": {
            "correlationMin": CRITERIA["stereoCorrelationMin"],
            "foldDownLossMaxDb": CRITERIA["foldDownLossMaxDb"],
            "subSideToMidMaxDb": CRITERIA["subSideToMidMaxDb"],
        }},
    )

    # 6. Mode character --------------------------------------------------
    mode_results = {}
    failures = []
    for pid in PRESET_IDS:
        clip = perf.get(pid)
        if not clip:
            failures.append(f"missing performance clip for preset {pid}")
            continue
        mode = mode_metrics(pid, raw_audio[clip["file"]])
        mode_results[str(pid)] = mode
        if pid == 7:
            if not (-3.0 <= mode["sustainDeltaDb"] <= 3.0):
                failures.append(f"Black Tide sustain drift {mode['sustainDeltaDb']:+.2f} dB outside +/-3 dB")
            if mode["releaseTailDropDb"] < 40.0:
                failures.append(f"Black Tide release tail drops only {mode['releaseTailDropDb']:.1f} dB")
            if not (120.0 <= mode["spectralCentroidHz"] <= 400.0):
                failures.append(
                    f"Black Tide centroid {mode['spectralCentroidHz']:.0f} Hz outside dark-drone target 120-400 Hz"
                )
            if not (0.45 <= mode["subFraction20to120Hz"] <= 0.85):
                failures.append(
                    f"Black Tide sub fraction {mode['subFraction20to120Hz']:.2f} outside target 0.45-0.85"
                )
        elif pid == 8:
            if mode["pulseLine2HzBeforeSecondNote"] < 0.05:
                failures.append(
                    f"Suspended Floor 2 Hz pulse line {mode['pulseLine2HzBeforeSecondNote']:.3f} < 0.05"
                )
            if mode["spectralCentroidHz"] < 150.0:
                failures.append(f"Suspended Floor centroid {mode['spectralCentroidHz']:.0f} Hz < 150 Hz")
            if mode["subFraction20to120Hz"] > 0.85:
                failures.append(f"Suspended Floor sub fraction {mode['subFraction20to120Hz']:.2f} > 0.85")
        elif pid == 9:
            if mode["riseRmsGainDb"] < 12.0:
                failures.append(f"Ascent Engine rise gain {mode['riseRmsGainDb']:.1f} dB < 12 dB")
            if mode["riseCentroidRatio"] < 1.5:
                failures.append(f"Ascent Engine centroid opens only {mode['riseCentroidRatio']:.2f}x (< 1.5x)")
            if mode["releaseDropDb"] < 20.0:
                failures.append(f"Ascent Engine release drop {mode['releaseDropDb']:.1f} dB < 20 dB")
        elif pid == 10:
            if mode["minPanDrift"] < 0.5:
                failures.append(f"Passing Front weakest pass pan drift {mode['minPanDrift']:+.2f} < +0.5")
            if mode["passToGapDb"] < 20.0:
                failures.append(f"Passing Front pass-to-gap contrast {mode['passToGapDb']:.1f} dB < 20 dB")
            if mode["passRmsSpreadDb"] > 4.0:
                failures.append(f"Passing Front pass level spread {mode['passRmsSpreadDb']:.1f} dB > 4 dB")
        elif pid == 11:
            if mode["onsetDecayDb"] < 8.0:
                failures.append(f"Monolith Fall onset-to-body decay {mode['onsetDecayDb']:.1f} dB < 8 dB")
            if mode["firstHitSubFraction20to120Hz"] < 0.15:
                failures.append(
                    f"Monolith Fall first-hit sub fraction {mode['firstHitSubFraction20to120Hz']:.2f} < 0.15"
                )
            if mode["ringTailRmsDbfs"] < -70.0:
                failures.append(f"Monolith Fall ring tail is too quiet ({mode['ringTailRmsDbfs']:.1f} dBFS)")
            if mode["secondHitRmsDbfs"] < -45.0:
                failures.append(f"Monolith Fall second hit is missing or too quiet ({mode['secondHitRmsDbfs']:.1f} dBFS)")
    # All performance clips must decay to near silence at the end and be finite.
    for pid in PRESET_IDS:
        clip = perf.get(pid)
        if clip and clip["tailRmsDbfs"] > CRITERIA["finalTailMaxDbfs"]:
            failures.append(
                f"preset {pid} final 0.25 s RMS {clip['tailRmsDbfs']:.1f} dBFS > {CRITERIA['finalTailMaxDbfs']} dBFS"
            )
    add_gate("mode_character", failures, {"presets": mode_results})

    # 7. Preset distinctness ---------------------------------------------
    failures = []
    feature_vectors = {}
    for pid in PRESET_IDS:
        clip = perf.get(pid)
        if clip:
            feature_vectors[pid] = distinct_feature_vector(raw_audio[clip["file"]], mode_results.get(str(pid), {}))
    pairwise = {}
    for i, pid_a in enumerate(PRESET_IDS):
        for pid_b in PRESET_IDS[i + 1 :]:
            if pid_a not in feature_vectors or pid_b not in feature_vectors:
                failures.append(f"missing feature vector for pair {pid_a}-{pid_b}")
                continue
            distance = float(np.linalg.norm(feature_vectors[pid_a] - feature_vectors[pid_b]))
            pairwise[f"{pid_a}-{pid_b}"] = distance
            if distance < CRITERIA["distinctMinDistance"]:
                failures.append(
                    f"presets {pid_a} and {pid_b} feature distance {distance:.2f} < {CRITERIA['distinctMinDistance']}"
                )
    unique_modes = len(set(EXPECTED_MODES.values()))
    add_gate(
        "preset_distinctness",
        failures,
        {
            "pairwiseDistance": pairwise,
            "minDistance": min(pairwise.values()) if pairwise else float("nan"),
            "limit": CRITERIA["distinctMinDistance"],
            "uniqueModes": unique_modes,
        },
    )

    # 8. Velocity response ------------------------------------------------
    failures = []
    velocity_summary = {}
    for pid in PRESET_IDS:
        pair = velocity.get(pid, {})
        if "soft" not in pair or "hard" not in pair:
            failures.append(f"missing soft/hard velocity clips for preset {pid}")
            continue
        soft, hard = pair["soft"], pair["hard"]
        diff = hard["lufsIntegrated"] - soft["lufsIntegrated"]
        velocity_summary[str(pid)] = {
            "softLufs": soft["lufsIntegrated"],
            "hardLufs": hard["lufsIntegrated"],
            "loudnessDiffLu": diff,
            "softPeakDbfs": soft["samplePeakDbfs"],
            "hardPeakDbfs": hard["samplePeakDbfs"],
        }
        if diff < CRITERIA["velocityLoudnessDiffMinLu"]:
            failures.append(f"preset {pid} hard-soft loudness difference {diff:.2f} LU < {CRITERIA['velocityLoudnessDiffMinLu']} LU")
        if soft["lufsIntegrated"] < CRITERIA["velocitySoftFloorLu"]:
            failures.append(f"preset {pid} soft velocity is too quiet ({soft['lufsIntegrated']:.1f} LUFS)")
        if hard["samplePeakDbfs"] > -1.0:
            failures.append(f"preset {pid} hard velocity peak {hard['samplePeakDbfs']:.2f} dBFS > -1 dBFS")
    add_gate("velocity_response", failures, {"presets": velocity_summary})

    # 9-15. Macro response ------------------------------------------------
    macro_names = ["Dynamics", "Timbre", "Air", "Motion", "Space", "Width", "Weight"]
    macro_summary = {name: {} for name in macro_names}
    macro_failures = {name: [] for name in macro_names}
    for pid in PRESET_IDS:
        pm = macros.get(pid, {})
        for name in macro_names:
            lo = pm.get(name, {}).get("low")
            hi = pm.get(name, {}).get("high")
            if not lo or not hi:
                macro_failures[name].append(f"missing low/high macro clips for preset {pid} {name}")
                continue
            entry = {
                "lowLufs": lo["lufsIntegrated"],
                "highLufs": hi["lufsIntegrated"],
                "lufsDelta": hi["lufsIntegrated"] - lo["lufsIntegrated"],
                "lowCentroidHz": lo["spectralCentroidHz"],
                "highCentroidHz": hi["spectralCentroidHz"],
                "centroidRatio": hi["spectralCentroidHz"] / max(lo["spectralCentroidHz"], 1.0),
                "lowHf1500RmsDb": lo["hf1500RmsDb"],
                "highHf1500RmsDb": hi["hf1500RmsDb"],
                "hf1500DeltaDb": hi["hf1500RmsDb"] - lo["hf1500RmsDb"],
                "lowSideMidDb": lo["sideMidRatioDb"],
                "highSideMidDb": hi["sideMidRatioDb"],
            }
            if name == "Motion":
                lo_x = raw_audio[lo["file"]]
                hi_x = raw_audio[hi["file"]]
                entry["lowMod45"] = modulation_index(lo_x, 4.5, 0.3, 2.2)
                entry["highMod45"] = modulation_index(hi_x, 4.5, 0.3, 2.2)
                entry["mod45Delta"] = entry["highMod45"] - entry["lowMod45"]
            macro_summary[name][str(pid)] = entry

            if name == "Dynamics":
                if entry["lufsDelta"] > -CRITERIA["macroDynamicsDiffMinLu"]:
                    macro_failures[name].append(
                        f"preset {pid}: low-macro (wider dynamics) not louder than high by at least "
                        f"{CRITERIA['macroDynamicsDiffMinLu']} LU (delta {entry['lufsDelta']:+.2f} LU)"
                    )
            elif name == "Timbre":
                if entry["centroidRatio"] < CRITERIA["macroTimbreCentroidMinRatio"]:
                    macro_failures[name].append(
                        f"preset {pid}: centroid ratio {entry['centroidRatio']:.2f} < "
                        f"{CRITERIA['macroTimbreCentroidMinRatio']}"
                    )
            elif name == "Air":
                if entry["hf1500DeltaDb"] < CRITERIA["macroAirHfMinGainDb"]:
                    macro_failures[name].append(
                        f"preset {pid}: HF (>=1.5 kHz) gain {entry['hf1500DeltaDb']:+.2f} dB < "
                        f"{CRITERIA['macroAirHfMinGainDb']} dB"
                    )
            elif name == "Motion":
                if entry["mod45Delta"] < CRITERIA["macroMotionLineMinGain"]:
                    macro_failures[name].append(
                        f"preset {pid}: 4.5 Hz envelope line grows only {entry['mod45Delta']:+.3f} (< "
                        f"{CRITERIA['macroMotionLineMinGain']})"
                    )
            elif name == "Space":
                if entry["lufsDelta"] < CRITERIA["macroSpaceMinGainLu"]:
                    macro_failures[name].append(
                        f"preset {pid}: wetter space gains only {entry['lufsDelta']:+.2f} LU (< "
                        f"{CRITERIA['macroSpaceMinGainLu']} LU)"
                    )
            elif name == "Width":
                if entry["lowSideMidDb"] > -80.0:
                    macro_failures[name].append(
                        f"preset {pid}: width 0 side/mid {entry['lowSideMidDb']:.1f} dB is not mono (< -80 dB)"
                    )
                if entry["highSideMidDb"] - entry["lowSideMidDb"] < CRITERIA["macroWidthHighMinSideMidGainDb"]:
                    macro_failures[name].append(
                        f"preset {pid}: width 1 side/mid gain {entry['highSideMidDb'] - entry['lowSideMidDb']:.1f} dB < "
                        f"{CRITERIA['macroWidthHighMinSideMidGainDb']} dB"
                    )
            elif name == "Weight":
                if entry["lufsDelta"] < CRITERIA["macroWeightMinGainLu"]:
                    macro_failures[name].append(
                        f"preset {pid}: weight gains only {entry['lufsDelta']:+.2f} LU (< "
                        f"{CRITERIA['macroWeightMinGainLu']} LU)"
                    )
    for name in macro_names:
        add_gate(f"macro_{name.lower()}", macro_failures[name], {"presets": macro_summary[name]})

    gate_order = [
        "probe_integrity", "loudness_matching", "headroom_and_true_peak", "master_chain_activity",
        "stereo_and_mono_compatibility", "mode_character", "preset_distinctness", "velocity_response",
        "macro_dynamics", "macro_timbre", "macro_air", "macro_motion", "macro_space", "macro_width",
        "macro_weight",
    ]
    ordered_gates = {name: gates[name] for name in gate_order}
    passed = all(gate["pass"] for gate in ordered_gates.values())

    # Compact per-preset summary for downstream reports.
    preset_output = {}
    for pid in PRESET_IDS:
        preset_output[str(pid)] = {
            "name": EXPECTED_NAMES[pid],
            "mode": EXPECTED_MODES[pid],
            "performance": perf.get(pid),
            "pushed": push.get(pid),
            "velocity": velocity.get(pid, {}),
            "modeMetrics": mode_results.get(str(pid), {}),
            "macros": {name: macros.get(pid, {}).get(name, {}) for name in macro_names},
        }

    report = {
        "schema": 1,
        "generatedBy": "tools/audit_cinematic.py",
        "probeMeta": str(meta_path),
        "probeMetaSha256": hash_file(meta_path),
        "audioDirectory": str(audio_dir),
        "probeGeneratedBy": meta.get("generatedBy"),
        "sampleRate": meta.get("sampleRate"),
        "passed": passed,
        "gateCount": len(ordered_gates),
        "gatesPassed": sum(1 for gate in ordered_gates.values() if gate["pass"]),
        "criteria": CRITERIA,
        "gates": ordered_gates,
        "medianLufs": median_lufs,
        "presets": preset_output,
        "pairwiseDistinctness": pairwise,
        "limitations": LIMITATIONS,
    }
    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(report, indent=2, allow_nan=True) + "\n")

    # Human-readable summary.
    print("Cinematic audit")
    print(f"  probe: {meta_path} ({len(analyzed['clips'])} clips)")
    print(f"  median performance loudness: {median_lufs:.2f} LUFS")
    for pid in PRESET_IDS:
        clip = perf.get(pid)
        if clip:
            print(
                f"  {pid:2d} {EXPECTED_NAMES[pid]:16s} LUFS {clip['lufsIntegrated']:6.2f}  "
                f"peak {clip['samplePeakDbfs']:6.2f} dBFS  TP8 {clip['truePeak8xDbfs']:6.2f}  "
                f"corr {clip['correlation']:+.2f}  fold {clip['foldDownLossDb']:.2f} dB  "
                f"sub side/mid {clip['subSideMidRatioDb']:6.1f} dB"
            )
    for name, gate in ordered_gates.items():
        status = "PASS" if gate["pass"] else "FAIL"
        print(f"  [{status}] {name}" + ("" if gate["pass"] else f" ({len(gate['failures'])} failures)"))
        for failure in gate["failures"][:4]:
            print(f"      - {failure}")
    print(f"  gates passed: {report['gatesPassed']}/{report['gateCount']}")
    print(f"  wrote {out_path}")
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
