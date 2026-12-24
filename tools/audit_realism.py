#!/usr/bin/env python3
"""Measure objective realism proxies on isolated-note probe renders.

Usage:
  python tools/audit_realism.py --before DIR --after DIR [--out FILE]
  python tools/audit_realism.py --after artifacts/prototype/realism

DIR must contain realism_probe.json and the WAV files written by
film_realism_probe. The proxies are not a listening test: they measure attack
shape, beating/envelope ripple, brightness, spectral richness, stereo width,
pitch glide and early pick transient energy so a DSP change can be checked
without relying only on opinion.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
from pathlib import Path

import numpy as np


def read_wav(path: Path):
    blob = path.read_bytes()
    if blob[:4] != b"RIFF" or blob[8:12] != b"WAVE":
        raise ValueError(f"{path}: not a RIFF/WAVE file")
    pos = 12
    fmt = None
    data_chunk = None
    while pos + 8 <= len(blob):
        chunk_id = blob[pos : pos + 4]
        size = struct.unpack_from("<I", blob, pos + 4)[0]
        body = blob[pos + 8 : pos + 8 + size]
        if chunk_id == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", body, 0)
        elif chunk_id == b"data":
            data_chunk = body
        pos += 8 + size + (size & 1)
    if fmt is None or data_chunk is None:
        raise ValueError(f"{path}: missing fmt or data chunk")
    tag, channels, sr, _, _, bits = fmt
    if channels != 2:
        raise ValueError(f"{path}: expected stereo")
    if tag == 1 and bits == 16:
        data = np.frombuffer(data_chunk, dtype="<i2").reshape(-1, 2).astype(np.float64) / 32767.0
    elif tag == 3 and bits == 32:
        data = np.frombuffer(data_chunk, dtype="<f4").reshape(-1, 2).astype(np.float64)
    else:
        raise ValueError(f"{path}: unsupported WAV format {tag}/{bits}")
    return sr, data[:, 0], data[:, 1]


def db(value: float, floor: float = 1.0e-12) -> float:
    return 20.0 * math.log10(max(float(value), floor))


def rms(x: np.ndarray) -> float:
    return math.sqrt(float(np.mean(x * x))) if x.size else 0.0


def slice_s(x: np.ndarray, sr: int, start: float, end: float) -> np.ndarray:
    a = max(0, min(len(x), int(round(start * sr))))
    b = max(a, min(len(x), int(round(end * sr))))
    return x[a:b]


def rms_envelope(x: np.ndarray, sr: int, win_s: float, hop_s: float):
    win = max(4, int(round(win_s * sr)))
    hop = max(1, int(round(hop_s * sr)))
    n = max(0, (len(x) - win) // hop + 1)
    env = np.empty(n, dtype=np.float64)
    for i in range(n):
        frame = x[i * hop : i * hop + win]
        env[i] = math.sqrt(float(np.mean(frame * frame)))
    times = (np.arange(n) * hop + 0.5 * win) / sr
    return times, env


def attack_ms(mono: np.ndarray, sr: int, start: float, search_s: float = 0.35) -> float:
    seg = slice_s(mono, sr, start, start + search_s)
    times, env = rms_envelope(seg, sr, 0.001, 0.00025)
    if env.size == 0 or float(np.max(env)) <= 1.0e-12:
        return float("nan")
    peak_i = int(np.argmax(env))
    peak = float(env[peak_i])
    above10 = np.where(env[: peak_i + 1] >= 0.10 * peak)[0]
    above90 = np.where(env[: peak_i + 1] >= 0.90 * peak)[0]
    if len(above10) == 0 or len(above90) == 0:
        return float("nan")
    return float((times[above90[0]] - times[above10[0]]) * 1000.0)


def decay_ripple_db(mono: np.ndarray, sr: int, start: float, hold: float) -> float:
    a = start + 0.30
    b = start + min(hold - 0.05, 2.10)
    if b <= a + 0.5:
        return float("nan")
    seg = slice_s(mono, sr, a, b)
    times, env = rms_envelope(seg, sr, 0.060, 0.020)
    if env.size < 12:
        return float("nan")
    keep = env > 1.0e-7
    if int(np.sum(keep)) < 12:
        return float("nan")
    t = times[keep]
    y = 20.0 * np.log10(env[keep])
    slope, intercept = np.polyfit(t, y, 1)
    residual = y - (slope * t + intercept)
    return float(np.std(residual))


def spectrum(seg: np.ndarray, sr: int):
    if len(seg) < 16:
        return np.array([]), np.array([])
    nfft = 1
    while nfft < max(len(seg), 2048):
        nfft <<= 1
    window = np.hanning(len(seg))
    mag = np.abs(np.fft.rfft(seg * window, nfft))
    freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
    return freqs, mag


def band_fraction(seg: np.ndarray, sr: int, f_lo: float, f_hi: float, floor_hz: float = 40.0) -> float:
    freqs, mag = spectrum(seg, sr)
    if len(mag) == 0:
        return float("nan")
    power = mag * mag
    total = float(np.sum(power[freqs >= floor_hz]))
    if total <= 1.0e-30:
        return float("nan")
    band = float(np.sum(power[(freqs >= f_lo) & (freqs < f_hi)]))
    return band / total


def spectral_centroid(seg: np.ndarray, sr: int, floor_hz: float = 40.0) -> float:
    freqs, mag = spectrum(seg, sr)
    if len(mag) == 0:
        return float("nan")
    power = mag * mag
    mask = freqs >= floor_hz
    total = float(np.sum(power[mask]))
    if total <= 1.0e-30:
        return float("nan")
    return float(np.sum(freqs[mask] * power[mask]) / total)


def count_prominent_peaks(seg: np.ndarray, sr: int, rel_db: float = -30.0, floor_hz: float = 60.0,
                          top_hz: float = 9000.0, min_sep_hz: float = 18.0) -> int:
    freqs, mag = spectrum(seg, sr)
    if len(mag) < 8:
        return 0
    max_mag = float(np.max(mag))
    if max_mag <= 1.0e-12:
        return 0
    threshold = max_mag * (10.0 ** (rel_db / 20.0))
    count = 0
    last_hz = -1.0e9
    for i in range(2, len(mag) - 2):
        f = float(freqs[i])
        if f < floor_hz or f > top_hz:
            continue
        if mag[i] >= threshold and mag[i] > mag[i - 1] and mag[i] >= mag[i + 1] and mag[i] > mag[i - 2] and mag[i] >= mag[i + 2]:
            if f - last_hz >= min_sep_hz:
                count += 1
                last_hz = f
    return count


def stereo_width(left: np.ndarray, right: np.ndarray, sr: int, start: float, end: float) -> float:
    l = slice_s(left, sr, start, end)
    r = slice_s(right, sr, start, end)
    mid = 0.5 * (l + r)
    side = 0.5 * (l - r)
    m = rms(mid)
    return float(rms(side) / m) if m > 1.0e-12 else float("nan")


def lowpass_fft(x: np.ndarray, sr: int, cutoff_hz: float) -> np.ndarray:
    if len(x) < 8:
        return x
    spec = np.fft.rfft(x)
    freqs = np.fft.rfftfreq(len(x), 1.0 / sr)
    spec[freqs > cutoff_hz] = 0.0
    return np.fft.irfft(spec, len(x))


def autocorr_frequency(seg: np.ndarray, sr: int, expected_hz: float, search_fraction: float = 0.22) -> float:
    if len(seg) < int(sr * 0.012) or expected_hz <= 0.0:
        return float("nan")
    cutoff = min(0.42 * sr, max(120.0, expected_hz * 1.75))
    x = lowpass_fft(seg - float(np.mean(seg)), sr, cutoff)
    x = x * np.hanning(len(x))
    energy = float(np.dot(x, x))
    if energy <= 1.0e-18:
        return float("nan")
    lag_lo = int(math.floor(sr / (expected_hz * (1.0 + search_fraction))))
    lag_hi = int(math.ceil(sr / (expected_hz * (1.0 - search_fraction))))
    lag_lo = max(2, lag_lo)
    lag_hi = min(len(x) - 3, lag_hi)
    if lag_hi <= lag_lo + 2:
        return float("nan")
    lags = np.arange(lag_lo, lag_hi + 1)
    corr = np.empty(len(lags), dtype=np.float64)
    for i, lag in enumerate(lags):
        corr[i] = float(np.dot(x[:-lag], x[lag:])) / max(1e-30, energy * (1.0 - lag / len(x)))
    k = int(np.argmax(corr))
    if k <= 0 or k >= len(corr) - 1:
        return float(sr / float(lags[k]))
    y0, y1, y2 = corr[k - 1], corr[k], corr[k + 1]
    denom = y0 - 2.0 * y1 + y2
    delta = 0.5 * (y0 - y2) / denom if abs(denom) > 1e-18 else 0.0
    delta = max(-0.5, min(0.5, delta))
    lag = float(lags[k]) + delta
    return float(sr / lag) if lag > 0.0 else float("nan")


def fft_peak_frequency(seg: np.ndarray, sr: int, expected_hz: float, search_fraction: float = 0.22) -> float:
    """Interpolated FFT peak near expected_hz; more robust than autocorrelation
    on short windows that include the pluck transient."""
    if len(seg) < 16 or expected_hz <= 0.0:
        return float("nan")
    nfft = 1 << 18
    window = np.hanning(len(seg))
    mag = np.abs(np.fft.rfft(seg * window, nfft))
    freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
    lo = expected_hz * (1.0 - search_fraction)
    hi = expected_hz * (1.0 + search_fraction)
    idx = np.where((freqs >= lo) & (freqs <= hi))[0]
    if len(idx) < 3:
        return float("nan")
    k = int(idx[int(np.argmax(mag[idx]))])
    if k <= 0 or k >= len(mag) - 1:
        return float(freqs[k])
    y0, y1, y2 = (math.log(float(mag[k + d]) + 1.0e-30) for d in (-1, 0, 1))
    denom = y0 - 2.0 * y1 + y2
    delta = 0.5 * (y0 - y2) / denom if abs(denom) > 1e-18 else 0.0
    delta = max(-0.5, min(0.5, delta))
    return float((k + delta) * sr / nfft)


def pitch_glide_cents(mono: np.ndarray, sr: int, start: float, expected_hz: float, early_a: float,
                      early_b: float, late_a: float, late_b: float, method: str = "autocorr") -> float:
    early = slice_s(mono, sr, start + early_a, start + early_b)
    late = slice_s(mono, sr, start + late_a, start + late_b)
    estimator = fft_peak_frequency if method == "fft" else autocorr_frequency
    f_early = estimator(early, sr, expected_hz)
    f_late = estimator(late, sr, expected_hz)
    if not (math.isfinite(f_early) and math.isfinite(f_late) and f_early > 0 and f_late > 0):
        return float("nan")
    return float(1200.0 * math.log2(f_early / f_late))


def note_metrics(sr: int, left: np.ndarray, right: np.ndarray, note: dict, instrument: str):
    mono = 0.5 * (left + right)
    start = float(note["start"])
    hold = float(note["hold"])
    expected = float(note["expectedHz"])
    out = {}
    out["attackMs"] = attack_ms(mono, sr, start)
    out["decayRippleDb"] = decay_ripple_db(mono, sr, start, hold)
    out["stereoWidth"] = stereo_width(left, right, sr, start + 0.03, start + min(1.2, hold))
    attack_seg = slice_s(mono, sr, start + 0.002, start + 0.150)
    out["hfRatio1k"] = band_fraction(attack_seg, sr, 1000.0, 0.45 * sr)
    out["midRatio"] = band_fraction(attack_seg, sr, 80.0, 1000.0)
    out["centroidHz"] = spectral_centroid(attack_seg, sr, 60.0)
    partial_seg = slice_s(mono, sr, start + 0.004, start + min(0.140, hold))
    out["partialCount"] = count_prominent_peaks(partial_seg, sr)
    early2 = slice_s(mono, sr, start, start + 0.002)
    early5 = slice_s(mono, sr, start, start + 0.005)
    reference = slice_s(mono, sr, start + 0.020, start + 0.060)
    out["early2msRms"] = rms(early2)
    out["early5msRms"] = rms(early5)
    out["early2VsRef"] = rms(early2) / max(1.0e-12, rms(reference))
    out["early5VsRef"] = rms(early5) / max(1.0e-12, rms(reference))
    out["bodyLowMid"] = band_fraction(slice_s(mono, sr, start + 0.030, start + min(0.400, hold)), sr, 70.0, 650.0)

    if instrument == "feltPiano":
        out["pitchGlideCents"] = pitch_glide_cents(mono, sr, start, expected, 0.008, 0.040, 0.200, 0.500)
    elif instrument == "membrane":
        out["pitchGlideCents"] = pitch_glide_cents(mono, sr, start, expected, 0.005, 0.045, 0.180, 0.420)
    elif instrument == "pluckedString":
        # Interpolated FFT over an early window after the excitation burst,
        # compared with the settled tail. Autocorrelation is unreliable on the
        # short transient-rich early window.
        out["pitchGlideCents"] = pitch_glide_cents(mono, sr, start, expected, 0.008, 0.048, 0.180, 0.420, method="fft")
    else:
        out["pitchGlideCents"] = float("nan")
    return out


def analyze_dir(directory: Path):
    meta = json.loads((directory / "realism_probe.json").read_text())
    result = {"directory": str(directory), "instruments": {}}
    for probe in meta["probes"]:
        sr, left, right = read_wav(directory / probe["file"])
        notes = {}
        for note in probe["notes"]:
            metrics = note_metrics(sr, left, right, note, probe["instrument"])
            notes[note["name"]] = metrics
        result["instruments"][probe["instrument"]] = {
            "file": probe["file"],
            "params": probe.get("params"),
            "notes": notes,
        }
    return result


def get(analysis: dict, instrument: str, note: str, metric: str):
    try:
        value = analysis["instruments"][instrument]["notes"][note][metric]
    except KeyError:
        return None
    if isinstance(value, (int, float)) and math.isfinite(float(value)):
        return float(value)
    return None


def json_safe(value):
    """Replace non-finite floats with None so the artifact is strict JSON."""
    if isinstance(value, dict):
        return {key: json_safe(item) for key, item in value.items()}
    if isinstance(value, list):
        return [json_safe(item) for item in value]
    if isinstance(value, float) and not math.isfinite(value):
        return None
    return value


def summary(analysis: dict):
    """A few compound proxies chosen to describe the realism changes."""
    out = {}

    def ratio(instrument, note, metric, baseline=1.0e-12):
        value = get(analysis, instrument, note, metric)
        return value / baseline if value is not None else None

    piano_hard = "C4_hard"
    piano_med = "C4_medium"
    mallet_soft = "C4_soft"
    mallet_hard = "C4_hard"
    mem_hard = "C2_hard"
    mem_glide = "C3_medium"
    pluck_med = "C4_medium"
    pluck_hard = "C3_hard"

    def safe_div(a, b):
        if a is None or b is None or abs(b) < 1.0e-12:
            return None
        return a / b

    out["feltPiano"] = {
        "attackMs_hard": get(analysis, "feltPiano", piano_hard, "attackMs"),
        "decayRippleDb_medium": get(analysis, "feltPiano", piano_med, "decayRippleDb"),
        "decayRippleDb_hard": get(analysis, "feltPiano", piano_hard, "decayRippleDb"),
        "stereoWidth_medium": get(analysis, "feltPiano", piano_med, "stereoWidth"),
        "stereoWidth_hard": get(analysis, "feltPiano", piano_hard, "stereoWidth"),
        "brightnessHardOverSoft": safe_div(get(analysis, "feltPiano", piano_hard, "hfRatio1k"),
                                           get(analysis, "feltPiano", "C4_soft", "hfRatio1k")),
        "partialCount_hard": get(analysis, "feltPiano", piano_hard, "partialCount"),
        "bodyLowMid_medium": get(analysis, "feltPiano", piano_med, "bodyLowMid"),
    }
    out["mallet"] = {
        "attackMs_hard": get(analysis, "mallet", mallet_hard, "attackMs"),
        "decayRippleDb_medium": get(analysis, "mallet", "C5_medium", "decayRippleDb"),
        "decayRippleDb_hard": get(analysis, "mallet", mallet_hard, "decayRippleDb"),
        "brightnessHardOverSoft": safe_div(get(analysis, "mallet", mallet_hard, "hfRatio1k"),
                                           get(analysis, "mallet", mallet_soft, "hfRatio1k")),
        "partialCount_hard": get(analysis, "mallet", mallet_hard, "partialCount"),
        "bodyLowMid_hard": get(analysis, "mallet", mallet_hard, "bodyLowMid"),
        "stereoWidth_hard": get(analysis, "mallet", mallet_hard, "stereoWidth"),
    }
    out["membrane"] = {
        "attackMs_hard": get(analysis, "membrane", mem_hard, "attackMs"),
        "pitchGlideCents_C3": get(analysis, "membrane", mem_glide, "pitchGlideCents"),
        "decayRippleDb_hard": get(analysis, "membrane", mem_hard, "decayRippleDb"),
        "decayRippleDb_medium": get(analysis, "membrane", "G2_medium", "decayRippleDb"),
        "brightnessHardOverSoft": safe_div(get(analysis, "membrane", mem_hard, "hfRatio1k"),
                                           get(analysis, "membrane", "C2_soft", "hfRatio1k")),
        "partialCount_hard": get(analysis, "membrane", mem_hard, "partialCount"),
        "bodyLowMid_hard": get(analysis, "membrane", mem_hard, "bodyLowMid"),
        "stereoWidth_hard": get(analysis, "membrane", mem_hard, "stereoWidth"),
    }
    out["pluckedString"] = {
        "early2VsRef_C4": get(analysis, "pluckedString", pluck_med, "early2VsRef"),
        "early2VsRef_C3": get(analysis, "pluckedString", pluck_hard, "early2VsRef"),
        "pitchGlideCents_C4": get(analysis, "pluckedString", pluck_med, "pitchGlideCents"),
        "pitchGlideCents_C5": get(analysis, "pluckedString", "C5_medium", "pitchGlideCents"),
        "decayRippleDb_C4": get(analysis, "pluckedString", pluck_med, "decayRippleDb"),
        "brightnessHardOverSoft": safe_div(get(analysis, "pluckedString", pluck_hard, "hfRatio1k"),
                                           get(analysis, "pluckedString", "C3_soft", "hfRatio1k")),
        "bodyLowMid_C4": get(analysis, "pluckedString", pluck_med, "bodyLowMid"),
        "partialCount_C4": get(analysis, "pluckedString", pluck_med, "partialCount"),
    }
    return out


def compare(before: dict, after: dict):
    bs = summary(before)
    as_ = summary(after)
    rows = []
    for instrument, metrics in as_.items():
        for name, after_value in metrics.items():
            before_value = bs.get(instrument, {}).get(name)
            delta = None
            if (after_value is not None and before_value is not None and math.isfinite(after_value)
                    and math.isfinite(before_value)):
                delta = after_value - before_value
            rows.append({
                "instrument": instrument,
                "metric": name,
                "before": before_value,
                "after": after_value,
                "delta": delta,
            })
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--before", type=Path)
    parser.add_argument("--after", type=Path, default=Path("artifacts/prototype/realism"))
    parser.add_argument("--out", type=Path, default=Path("artifacts/prototype/realism_audit.json"))
    parser.add_argument("--baseline-commit", default="a8d91df",
                        help="Git revision documented as the before baseline; reproduce it with tools/build_realism_baseline.sh.")
    args = parser.parse_args()

    after = analyze_dir(args.after)
    before = analyze_dir(args.before) if args.before else None
    rows = compare(before, after) if before else []
    output = {
        "generatedBy": "tools/audit_realism.py",
        "method": "Isolated dry single notes rendered by film_realism_probe; objective proxies only, not a listening test.",
        "metrics": {
            "attackMs": "1 ms RMS envelope, time from 10% to 90% of the first peak.",
            "decayRippleDb": "Std-dev in dB of a 60 ms RMS envelope after removing a linear-in-dB exponential decay trend; beating/multi-polarisation raises this.",
            "early2VsRef": "RMS of first 2 ms / RMS of 20-60 ms; pick/finger transient energy before the loop period.",
            "stereoWidth": "Side RMS / mid RMS over the opening sustain.",
            "hfRatio1k": "Share of spectral energy above 1 kHz in the first 150 ms.",
            "partialCount": "Local spectral peaks within 30 dB of the strongest peak, 60 Hz to 9 kHz.",
            "pitchGlideCents": "1200*log2(early frequency / late frequency); autocorrelation for piano and membrane, interpolated FFT peak for plucked string.",
            "early5VsRef": "RMS of first 5 ms / RMS of 20-60 ms; pick/finger transient energy before the loop period.",
            "bodyLowMid": "Share of 70-650 Hz energy in the early sustain; body/shell colouration proxy.",
        },
        "after": after,
        "comparison": rows,
    }
    if before:
        output["before"] = before
        output["summaryBefore"] = summary(before)
        output["baselineCommit"] = args.baseline_commit
        output["baselineReproduction"] = (
            "tools/build_realism_baseline.sh /tmp/realism_baseline && "
            ".venv/bin/python tools/audit_realism.py --before /tmp/realism_baseline"
        )
    output["summaryAfter"] = summary(after)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(json_safe(output), indent=2, allow_nan=False) + "\n")
    print(f"Wrote {args.out}")
    for row in rows:
        b = row["before"]
        a = row["after"]
        fmt = lambda v: "n/a" if v is None else (f"{v:.4g}" if abs(v) < 1e5 else f"{v:.3e}")
        print(f"  {row['instrument']:14s} {row['metric']:26s} {fmt(b):>12s} -> {fmt(a):>12s}")


if __name__ == "__main__":
    main()
