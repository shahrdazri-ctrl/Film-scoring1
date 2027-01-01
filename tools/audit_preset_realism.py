#!/usr/bin/env python3
"""Measure corrected realism metrics on Suite B preset probes.

Usage:
  python tools/audit_preset_realism.py --dir artifacts/prototype/preset_realism \
      --out artifacts/prototype/preset_realism_audit.json

The probe directory must contain preset_realism_probe.json and the float32 WAV
files written by film_preset_probe. The legacy isolated-lane probe and its
tools/audit_realism.py analyzer are unchanged. This analyzer uses corrected
metrics for stereo image, attack timing, decay, brightness, tuning, dynamics
and space, validates the metric code on synthetic signals, and writes strict
JSON (no bare NaN values).
"""

from __future__ import annotations

import argparse
import json
import math
import struct
from pathlib import Path

import numpy as np


# ---------------------------------------------------------------------------
# WAV and numeric helpers
# ---------------------------------------------------------------------------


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


def rms(x: np.ndarray) -> float:
    return float(np.sqrt(np.mean(x * x))) if x.size else 0.0


def db(value: float, floor: float = 1.0e-12) -> float:
    return 20.0 * math.log10(max(float(value), floor))


def slice_s(x: np.ndarray, sr: int, start: float, end: float) -> np.ndarray:
    a = max(0, min(len(x), int(round(start * sr))))
    b = max(a, min(len(x), int(round(end * sr))))
    return x[a:b]


def finite_or_none(value):
    if value is None:
        return None
    try:
        f = float(value)
    except (TypeError, ValueError):
        return None
    return f if math.isfinite(f) else None


# ---------------------------------------------------------------------------
# Envelope, attack, decay and modulation metrics
# ---------------------------------------------------------------------------


def analytic_envelope(x: np.ndarray) -> np.ndarray:
    """Analytic-signal magnitude (FFT Hilbert transform), per sample.

    The signal is zero-padded on both sides so the circular FFT Hilbert
    transform does not wrap edge discontinuities into the envelope.
    """
    n = len(x)
    if n < 4:
        return np.zeros(max(n, 0), dtype=np.float64)
    pad = max(n, 64)
    centered = x - np.mean(x)
    padded = np.concatenate([np.zeros(pad, dtype=np.float64), centered, np.zeros(pad, dtype=np.float64)])
    total = len(padded)
    spectrum = np.fft.fft(padded)
    h = np.zeros(total, dtype=np.float64)
    h[0] = 1.0
    if total % 2 == 0:
        h[total // 2] = 1.0
        h[1 : total // 2] = 2.0
    else:
        h[1 : (total + 1) // 2] = 2.0
    envelope = np.abs(np.fft.ifft(spectrum * h))
    return envelope[pad : pad + n]


def attack_metrics(mono: np.ndarray, sr: int, start: float, available_s: float):
    search = min(0.35, max(0.05, available_s))
    seg = slice_s(mono, sr, start, start + search)
    if len(seg) < 16:
        return {
            "onsetMs": None,
            "attackMs": None,
            "attackPeakTimeMs": None,
        }
    # Taper the far end of the analysis segment so a sustained tone that is
    # cut by the search window cannot create a Hilbert edge peak.
    fade = min(int(round(0.010 * sr)), len(seg) // 4)
    if fade >= 4:
        seg = seg.copy()
        seg[-fade:] *= 0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, fade)))
    env = analytic_envelope(seg)
    peak_i = int(np.argmax(env))
    peak = float(env[peak_i])
    if peak <= 1.0e-12:
        return {
            "onsetMs": None,
            "attackMs": None,
            "attackPeakTimeMs": None,
        }
    above10 = np.where(env[: peak_i + 1] >= 0.10 * peak)[0]
    above90 = np.where(env[: peak_i + 1] >= 0.90 * peak)[0]
    onset_ms = float(above10[0] / sr * 1000.0) if len(above10) else None
    attack_ms = (
        float((above90[0] - above10[0]) / sr * 1000.0)
        if len(above10) and len(above90)
        else None
    )
    return {
        "onsetMs": onset_ms,
        "attackMs": attack_ms,
        "attackPeakTimeMs": float(peak_i / sr * 1000.0),
    }


def rms_envelope(x: np.ndarray, sr: int, win_s: float = 0.020, hop_s: float = 0.005):
    win = max(4, int(round(win_s * sr)))
    hop = max(1, int(round(hop_s * sr)))
    if len(x) < win:
        return np.array([]), np.array([])
    n = (len(x) - win) // hop + 1
    env = np.empty(n, dtype=np.float64)
    for i in range(n):
        frame = x[i * hop : i * hop + win]
        env[i] = math.sqrt(float(np.mean(frame * frame)))
    times = (np.arange(n, dtype=np.float64) * hop + 0.5 * win) / sr
    return times, env


def fit_t60_segment(seg: np.ndarray, sr: int):
    times, env = rms_envelope(seg, sr, 0.020, 0.005)
    if len(env) < 8:
        return None, None
    keep = env > 1.0e-9
    if int(np.sum(keep)) < 6:
        return None, None
    t = times[keep]
    y = 20.0 * np.log10(env[keep])
    if float(t[-1] - t[0]) < 0.12:
        return None, None
    slope, intercept = np.polyfit(t, y, 1)
    residual = y - (slope * t + intercept)
    ss_res = float(np.sum(residual * residual))
    ss_tot = float(np.sum((y - np.mean(y)) ** 2))
    r2 = 1.0 - ss_res / ss_tot if ss_tot > 1.0e-18 else 1.0
    t60 = float(-60.0 / slope) if slope < -1.0e-8 else None
    return t60, float(r2)


def decay_metrics(mono: np.ndarray, sr: int, start: float, hold: float):
    t0 = start + 0.06
    t1 = start + hold * 0.98
    if t1 - t0 < 0.30:
        return {
            "t60Early": None,
            "t60Late": None,
            "t60FitR2Early": None,
            "t60FitR2Late": None,
            "modulationRateHz": None,
            "modulationDepthDb": None,
        }
    split = t0 + 0.55 * (t1 - t0)
    early = slice_s(mono, sr, t0, split)
    late = slice_s(mono, sr, split, t1)
    t60_early, r2_early = fit_t60_segment(early, sr)
    t60_late, r2_late = fit_t60_segment(late, sr)

    sustain = slice_s(mono, sr, t0, t1)
    times, env = rms_envelope(sustain, sr, 0.030, 0.008)
    mod_rate = None
    mod_depth = None
    if len(env) >= 16:
        keep = env > 1.0e-9
        if int(np.sum(keep)) >= 12:
            t = times[keep]
            y = 20.0 * np.log10(env[keep])
            slope, intercept = np.polyfit(t, y, 1)
            residual = y - (slope * t + intercept)
            window = np.hanning(len(residual))
            mag = np.abs(np.fft.rfft(residual * window))
            freqs = np.fft.rfftfreq(len(residual), d=0.008)
            mask = (freqs >= 0.3) & (freqs <= 20.0)
            if np.any(mask):
                indices = np.where(mask)[0]
                k = int(indices[int(np.argmax(mag[indices]))])
                window_sum = float(np.sum(window))
                if window_sum > 1.0e-12:
                    amplitude_db = 2.0 * float(mag[k]) / window_sum
                    mod_rate = float(freqs[k])
                    mod_depth = float(2.0 * amplitude_db)
    return {
        "t60Early": finite_or_none(t60_early),
        "t60Late": finite_or_none(t60_late),
        "t60FitR2Early": finite_or_none(r2_early),
        "t60FitR2Late": finite_or_none(r2_late),
        "modulationRateHz": finite_or_none(mod_rate),
        "modulationDepthDb": finite_or_none(mod_depth),
    }


# ---------------------------------------------------------------------------
# Spectral, stereo and pitch metrics
# ---------------------------------------------------------------------------


def spectral_metrics(mono: np.ndarray, sr: int, start: float, hold: float):
    end = start + min(0.50, max(0.18, hold * 0.85))
    seg = slice_s(mono, sr, start + 0.03, end)
    if len(seg) < 64:
        return {
            "centroidHz": None,
            "spectralSlopeDbPerOctave": None,
            "bandShares": None,
        }
    x = seg - np.mean(seg)
    window = np.hanning(len(x))
    nfft = 1
    while nfft < max(len(x) * 2, 2048):
        nfft <<= 1
    mag = np.abs(np.fft.rfft(x * window, nfft))
    freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
    power = mag * mag
    total_mask = freqs >= 40.0
    total = float(np.sum(power[total_mask]))
    if total <= 1.0e-30:
        return {
            "centroidHz": None,
            "spectralSlopeDbPerOctave": None,
            "bandShares": None,
        }
    slope_mask = (freqs >= 50.0) & (freqs <= 12000.0)
    if int(np.sum(slope_mask)) > 8:
        f = freqs[slope_mask]
        pdb = 10.0 * np.log10(power[slope_mask] + 1.0e-30)
        slope = float(np.polyfit(np.log2(f), pdb, 1)[0])
    else:
        slope = None
    bands = {
        "low_40_250": (40.0, 250.0),
        "lowMid_250_1000": (250.0, 1000.0),
        "mid_1000_4000": (1000.0, 4000.0),
        "high_4000_12000": (4000.0, 12000.0),
        "air_12000_20000": (12000.0, min(20000.0, 0.5 * sr)),
    }
    shares = {}
    for name, (lo, hi) in bands.items():
        if hi <= lo:
            shares[name] = None
        else:
            band = float(np.sum(power[(freqs >= lo) & (freqs < hi)]))
            shares[name] = finite_or_none(band / total)
    centroid_mask = freqs >= 40.0
    centroid = float(np.sum(freqs[centroid_mask] * power[centroid_mask]) / total)
    return {
        "centroidHz": finite_or_none(centroid),
        "spectralSlopeDbPerOctave": finite_or_none(slope),
        "bandShares": shares,
    }


def lowpass_fft(x: np.ndarray, sr: int, cutoff_hz: float) -> np.ndarray:
    if len(x) < 8:
        return x
    spec = np.fft.rfft(x)
    freqs = np.fft.rfftfreq(len(x), 1.0 / sr)
    spec[freqs > cutoff_hz] = 0.0
    return np.fft.irfft(spec, len(x))


def stereo_metrics(left: np.ndarray, right: np.ndarray, sr: int, start: float, end: float):
    l = slice_s(left, sr, start, end)
    r = slice_s(right, sr, start, end)
    if len(l) < 64:
        return {
            "correlation": None,
            "decorrelation": None,
            "sideMidRatio": None,
            "monoFoldLossDb": None,
            "monoFoldCorrelation": None,
            "lowFreqSideMidRatio": None,
        }
    el = float(np.dot(l, l))
    er = float(np.dot(r, r))
    if el <= 1.0e-24 or er <= 1.0e-24:
        return {
            "correlation": None,
            "decorrelation": None,
            "sideMidRatio": None,
            "monoFoldLossDb": None,
            "monoFoldCorrelation": None,
            "lowFreqSideMidRatio": None,
        }
    corr = float(np.dot(l, r) / math.sqrt(el * er))
    corr = max(-1.0, min(1.0, corr))
    mid = 0.5 * (l + r)
    side = 0.5 * (l - r)
    mid_rms = rms(mid)
    side_mid = rms(side) / mid_rms if mid_rms > 1.0e-12 else None
    average_rms = math.sqrt(0.5 * (el + er) / len(l))
    mono_loss = db(mid_rms / average_rms) if average_rms > 1.0e-12 else None
    em = float(np.dot(mid, mid))
    if em > 1.0e-24:
        corr_ml = max(-1.0, min(1.0, float(np.dot(mid, l) / math.sqrt(em * el))))
        corr_mr = max(-1.0, min(1.0, float(np.dot(mid, r) / math.sqrt(em * er))))
        mono_fold_corr = min(corr_ml, corr_mr)
    else:
        mono_fold_corr = None
    l_low = lowpass_fft(l, sr, 200.0)
    r_low = lowpass_fft(r, sr, 200.0)
    mid_low = 0.5 * (l_low + r_low)
    side_low = 0.5 * (l_low - r_low)
    low_mid_rms = rms(mid_low)
    low_side_mid = rms(side_low) / low_mid_rms if low_mid_rms > 1.0e-12 else None
    return {
        "correlation": corr,
        "decorrelation": 1.0 - corr,
        "sideMidRatio": finite_or_none(side_mid),
        "monoFoldLossDb": finite_or_none(mono_loss),
        "monoFoldCorrelation": finite_or_none(mono_fold_corr),
        "lowFreqSideMidRatio": finite_or_none(low_side_mid),
    }


def tone_magnitude(seg: np.ndarray, sr: int, frequency_hz: float, window: np.ndarray) -> float:
    n = len(seg)
    t = np.arange(n, dtype=np.float64) / sr
    phase = 2.0 * math.pi * frequency_hz * t
    re = float(np.dot(seg * window, np.cos(phase)))
    im = float(-np.dot(seg * window, np.sin(phase)))
    return math.hypot(re, im)


def tone_peak_dtft(
    seg: np.ndarray, sr: int, expected_hz: float, cents_range: float = 60.0, iterations: int = 44
):
    if len(seg) < 128 or not (expected_hz > 0.0):
        return None
    x = seg - np.mean(seg)
    window = np.hanning(len(x))
    factor = math.log(2.0) / 1200.0
    a = math.log(expected_hz) - cents_range * factor
    b = math.log(expected_hz) + cents_range * factor
    golden = 0.6180339887498949
    c = b - golden * (b - a)
    d = a + golden * (b - a)
    fc = tone_magnitude(x, sr, math.exp(c), window)
    fd = tone_magnitude(x, sr, math.exp(d), window)
    for _ in range(iterations):
        if fc > fd:
            b = d
            d = c
            fd = fc
            c = b - golden * (b - a)
            fc = tone_magnitude(x, sr, math.exp(c), window)
        else:
            a = c
            c = d
            fc = fd
            d = a + golden * (b - a)
            fd = tone_magnitude(x, sr, math.exp(d), window)
    return math.exp(0.5 * (a + b))


def band_limited_fft_peak(seg: np.ndarray, sr: int, expected_hz: float, cents_range: float = 300.0):
    if len(seg) < 16 or not (expected_hz > 0.0):
        return None
    x = seg - np.mean(seg)
    window = np.hanning(len(x))
    nfft = 1
    while nfft < max(len(x) * 8, 1 << 16):
        nfft <<= 1
    mag = np.abs(np.fft.rfft(x * window, nfft))
    freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
    factor = math.log(2.0) / 1200.0
    lo = expected_hz * math.exp(-cents_range * factor)
    hi = expected_hz * math.exp(cents_range * factor)
    indices = np.where((freqs >= lo) & (freqs <= hi))[0]
    if len(indices) < 3:
        return None
    idx = int(indices[int(np.argmax(mag[indices]))])
    if idx <= 0 or idx >= len(mag) - 1:
        return float(freqs[idx])
    y0, y1, y2 = (math.log(float(mag[idx + delta]) + 1.0e-30) for delta in (-1, 0, 1))
    denom = y0 - 2.0 * y1 + y2
    delta = 0.5 * (y0 - y2) / denom if abs(denom) > 1.0e-18 else 0.0
    delta = max(-0.5, min(0.5, delta))
    return float((idx + delta) * sr / nfft)


def band_limited_glide_cents(mono: np.ndarray, sr: int, start: float, expected_hz: float, hold: float):
    early = slice_s(mono, sr, start + 0.020, start + 0.120)
    late_end = min(0.650, hold * 0.90)
    if late_end - 0.350 < 0.080:
        return None
    late = slice_s(mono, sr, start + 0.350, start + late_end)
    f_early = band_limited_fft_peak(early, sr, expected_hz, 300.0)
    f_late = band_limited_fft_peak(late, sr, expected_hz, 300.0)
    if not (f_early and f_late and f_early > 0.0 and f_late > 0.0):
        return None
    return float(1200.0 * math.log2(f_early / f_late))


def note_metrics(lane, note, left, right, sr, measure_glide=True):
    mono = 0.5 * (left + right)
    start = float(note["startSeconds"])
    hold = float(note["holdSeconds"])
    tail = float(note.get("tailSeconds", 0.0))
    expected = float(note.get("expectedHz", 0.0))
    out = {}
    out.update(attack_metrics(mono, sr, start, hold + tail))
    out.update(decay_metrics(mono, sr, start, hold))
    out.update(
        stereo_metrics(
            left,
            right,
            sr,
            start + 0.03,
            start + min(0.80, max(0.15, hold * 0.95)),
        )
    )
    out.update(spectral_metrics(mono, sr, start, hold))
    out["glideCents"] = finite_or_none(
        band_limited_glide_cents(mono, sr, start, expected, hold) if measure_glide else None
    )
    out["rmsDb"] = finite_or_none(
        db(rms(slice_s(mono, sr, start + 0.03, start + min(0.80, hold * 0.95))))
    )
    return out


# ---------------------------------------------------------------------------
# Impulse-response metrics
# ---------------------------------------------------------------------------


def bandpass_filter(x: np.ndarray, sr: int, lo_hz: float, hi_hz: float) -> np.ndarray:
    """Second-order RBJ bandpass (time-domain, causal, avoids FFT wrap)."""
    f0 = math.sqrt(lo_hz * hi_hz)
    q = f0 / max(hi_hz - lo_hz, 1.0)
    w0 = 2.0 * math.pi * f0 / sr
    alpha = math.sin(w0) / (2.0 * q)
    b0 = alpha
    b1 = 0.0
    b2 = -alpha
    a0 = 1.0 + alpha
    a1 = -2.0 * math.cos(w0)
    a2 = 1.0 - alpha
    b0 /= a0
    b1 /= a0
    b2 /= a0
    a1 /= a0
    a2 /= a0
    y = np.empty_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i in range(len(x)):
        v = float(x[i])
        out = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2 = x1
        x1 = v
        y2 = y1
        y1 = out
        y[i] = out
    return y


def fit_band_t60(left: np.ndarray, right: np.ndarray, sr: int, lo_hz: float, hi_hz: float):
    n = len(left)
    if n < 512:
        return None
    band_l = bandpass_filter(left, sr, lo_hz, hi_hz)
    band_r = bandpass_filter(right, sr, lo_hz, hi_hz)
    energy = band_l * band_l + band_r * band_r
    edc = np.cumsum(energy[::-1])[::-1]
    if edc[0] <= 1.0e-30:
        return None
    edc_db = 10.0 * np.log10(edc / edc[0] + 1.0e-30)
    indices = np.where((edc_db <= -5.0) & (edc_db >= -35.0))[0]
    if len(indices) < 100:
        return None
    t = indices.astype(np.float64) / sr
    y = edc_db[indices]
    slope, _ = np.polyfit(t, y, 1)
    if slope >= -1.0e-8:
        return None
    return float(-60.0 / slope)


def ir_metrics(left: np.ndarray, right: np.ndarray, sr: int):
    peak_series = np.maximum(np.abs(left), np.abs(right))
    peak = float(np.max(peak_series)) if len(peak_series) else 0.0
    out = {
        "firstArrivalMs": None,
        "peakTimeMs": None,
        "earlyEnergyFraction0to30ms": None,
        "echoDensity": None,
        "t60Low_250_500Hz": None,
        "t60Mid_500_2000Hz": None,
        "t60High_2000_8000Hz": None,
        "stereo": None,
    }
    if peak <= 1.0e-20:
        return out
    first = np.where(peak_series >= 0.001 * peak)[0]
    if len(first):
        out["firstArrivalMs"] = float(first[0] / sr * 1000.0)
    out["peakTimeMs"] = float(int(np.argmax(peak_series)) / sr * 1000.0)
    total_energy = float(np.sum(left * left + right * right))
    early_frames = min(len(left), int(round(0.030 * sr)))
    early_energy = float(np.sum(left[:early_frames] ** 2 + right[:early_frames] ** 2))
    out["earlyEnergyFraction0to30ms"] = finite_or_none(
        early_energy / total_energy if total_energy > 1.0e-30 else None
    )

    mono = 0.5 * (left + right)
    win = max(4, int(round(0.005 * sr)))
    hop = win
    limit = min(len(mono), int(round(0.250 * sr)))
    env = []
    for i in range(0, max(0, limit - win + 1), hop):
        frame = mono[i : i + win]
        env.append(math.sqrt(float(np.mean(frame * frame))))
    if env:
        arr = np.array(env)
        max_env = float(np.max(arr))
        if max_env > 1.0e-20:
            out["echoDensity"] = float(np.mean(arr >= 0.10 * max_env))

    out["t60Low_250_500Hz"] = finite_or_none(fit_band_t60(left, right, sr, 250.0, 500.0))
    out["t60Mid_500_2000Hz"] = finite_or_none(fit_band_t60(left, right, sr, 500.0, 2000.0))
    out["t60High_2000_8000Hz"] = finite_or_none(fit_band_t60(left, right, sr, 2000.0, 8000.0))
    out["stereo"] = stereo_metrics(left, right, sr, 0.0, min(1.0, len(left) / sr))
    return out


# ---------------------------------------------------------------------------
# Self-checks on synthetic signals
# ---------------------------------------------------------------------------


def self_checks(sr: int):
    n = int(round(0.20 * sr))
    t = np.arange(n, dtype=np.float64) / sr
    # Raised-cosine ramp from 0 to 1 over 2 ms starting at 10 ms on a 1 kHz sine.
    amp = np.zeros(n, dtype=np.float64)
    rise = 0.002
    start = 0.010
    mask = (t >= start) & (t <= start + rise)
    amp[mask] = 0.5 * (1.0 - np.cos(math.pi * (t[mask] - start) / rise))
    amp[t > start + rise] = 1.0
    ramp_signal = amp * np.sin(2.0 * math.pi * 1000.0 * t)
    ramp_metrics = attack_metrics(ramp_signal, sr, 0.0, 0.20)
    ramp_attack_ms = ramp_metrics["attackMs"]
    expected_ramp_ms = 0.608 * rise * 1000.0
    ramp_ok = ramp_attack_ms is not None and abs(ramp_attack_ms - expected_ramp_ms) < 0.15

    # Pure tone DTFT peak accuracy.
    tone = np.sin(2.0 * math.pi * 440.0 * t[: int(round(0.10 * sr))])
    tone_hz = tone_peak_dtft(tone, sr, 440.0, 50.0)
    tone_error_cents = (
        1200.0 * math.log2(tone_hz / 440.0) if tone_hz and tone_hz > 0 else None
    )
    tone_ok = tone_error_cents is not None and abs(tone_error_cents) < 0.05

    # Synthetic exponential decay with T60 = 1.0 s.
    decay = (10.0 ** (-3.0 * t / 1.0)) * np.sin(2.0 * math.pi * 1000.0 * t)
    t60, r2 = fit_t60_segment(decay, sr)
    decay_ok = t60 is not None and abs(t60 - 1.0) < 0.10 and r2 is not None and r2 > 0.98

    # Impulse onset resolution.
    impulse = np.zeros(int(round(0.05 * sr)), dtype=np.float64)
    impulse_idx = 100
    impulse[impulse_idx] = 1.0
    impulse_env = analytic_envelope(impulse)
    impulse_onset_ms = float(int(np.argmax(impulse_env)) / sr * 1000.0)
    expected_impulse_ms = impulse_idx / sr * 1000.0
    impulse_ok = abs(impulse_onset_ms - expected_impulse_ms) < 0.25 / 1000.0 * 1000.0

    return {
        "envelopeResolutionMs": float(1000.0 / sr),
        "syntheticRampAttackMs": finite_or_none(ramp_attack_ms),
        "syntheticRampExpectedMs": float(expected_ramp_ms),
        "syntheticRampWithinTolerance": bool(ramp_ok),
        "syntheticToneErrorCents": finite_or_none(tone_error_cents),
        "syntheticToneWithinTolerance": bool(tone_ok),
        "syntheticDecayT60Seconds": finite_or_none(t60),
        "syntheticDecayFitR2": finite_or_none(r2),
        "syntheticDecayWithinTolerance": bool(decay_ok),
        "syntheticImpulseOnsetMs": finite_or_none(impulse_onset_ms),
        "syntheticImpulseExpectedMs": float(expected_impulse_ms),
        "syntheticImpulseWithinResolution": bool(impulse_ok),
    }


# ---------------------------------------------------------------------------
# Suite analysis
# ---------------------------------------------------------------------------


def clean_for_json(value):
    if isinstance(value, dict):
        return {str(k): clean_for_json(v) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [clean_for_json(v) for v in value]
    if isinstance(value, (bool, np.bool_)):
        return bool(value)
    if isinstance(value, (int, np.integer)):
        return int(value)
    if isinstance(value, (float, np.floating)):
        f = float(value)
        return f if math.isfinite(f) else None
    return value


def analyze_directory(probe_dir: Path, out_path: Path):
    meta_path = probe_dir / "preset_realism_probe.json"
    meta = json.loads(meta_path.read_text())
    sr_meta = int(meta.get("sampleRate", 48000))

    result = {
        "generatedBy": "tools/audit_preset_realism.py",
        "method": (
            "Suite B preset probes rendered through PrototypeEngine::applyPreset() and reset() "
            "by film_preset_probe (blended presets 0-2 and solo presets 3-6); corrected objective "
            "metrics plus repeat-variation, disabled-lane silence and solo-lane checks only, not a "
            "listening test."
        ),
        "probeDirectory": str(probe_dir),
        "metrics": {
            "attack": "Analytic-signal (FFT Hilbert) magnitude envelope; onsetMs is the first 10% of peak, attackMs is the 10-90% crossing time, per-sample resolution.",
            "t60": "Linear fit of 20 ms RMS envelope in dB over early and late sustain halves; T60 = -60/slope; fit quality is R^2.",
            "modulation": "Dominant 0.3-20 Hz component of the detrended sustain envelope in dB; depth is peak-to-peak dB of the fitted sinusoid.",
            "spectral": "Power spectrum over the early sustain; spectralSlopeDbPerOctave is 10*log10(power) regressed on log2(f) from 50 Hz to 12 kHz; band shares use power above 40 Hz.",
            "stereo": "Inter-channel Pearson correlation, 1-correlation, side/mid RMS ratio, mono-fold loss dB, and side/mid ratio below 200 Hz; a panned mono source has correlation 1.0.",
            "glide": "Band-limited interpolated FFT peak within +/-300 cents around the expected fundamental over the dry note; 1200*log2(early 20-120 ms / late 350-650 ms). Wet probes report null for glide to avoid reverb-tail bias.",
            "tuning": "Hann-windowed DTFT peak within +/-60 cents of expected frequency over a long sustain window; interval cents are 1200*log2(f_high/f_low).",
            "space": "IR first arrival at -60 dB of peak, early energy fraction 0-30 ms, echo density (fraction of 5 ms windows in 0-250 ms above 10% of max RMS), Schroeder band T60 fits on time-domain biquad bandpassed IR, and L-only vs R-only wet input direction check.",
        },
        "resolution": {"envelopeMs": float(1000.0 / sr_meta)},
        "selfChecks": self_checks(sr_meta),
    }

    # Solo-lane note probes (dry and wet).
    note_results = []
    for probe in meta.get("noteProbes", []):
        sr, left, right = read_wav(probe_dir / probe["file"])
        notes = {}
        for note in probe["notes"]:
            notes[note["name"]] = note_metrics(
                note.get("lane", ""), note, left, right, sr, measure_glide=(probe["mode"] == "dry")
            )
        note_results.append(
            {
                "id": probe["id"],
                "file": probe["file"],
                "mode": probe["mode"],
                "presetIndex": probe["presetIndex"],
                "presetName": probe["presetName"],
                "tuning": probe.get("tuning"),
                "notes": notes,
            }
        )
    result["noteProbes"] = note_results

    # Chords and tuning intervals.
    chord_results = []
    for probe in meta.get("chordProbes", []):
        sr, left, right = read_wav(probe_dir / probe["file"])
        mono = 0.5 * (left + right)
        chords_out = []
        for chord in probe["chords"]:
            start = float(chord["startSeconds"])
            hold = float(chord["holdSeconds"])
            end = start + min(hold * 0.95, 1.65)
            seg = slice_s(mono, sr, start + max(0.15, hold * 0.12), end)
            measured_hz = []
            for expected in chord["expectedHz"]:
                measured_hz.append(finite_or_none(tone_peak_dtft(seg, sr, float(expected), 60.0)))
            intervals_out = []
            for interval in chord["intervals"]:
                low = int(interval["lowMidi"])
                high = int(interval["highMidi"])
                low_i = None
                high_i = None
                for idx, midi in enumerate(chord["midis"]):
                    if int(midi) == low:
                        low_i = idx
                    if int(midi) == high:
                        high_i = idx
                f_low = measured_hz[low_i] if low_i is not None else None
                f_high = measured_hz[high_i] if high_i is not None else None
                measured_cents = (
                    1200.0 * math.log2(f_high / f_low)
                    if f_low and f_high and f_low > 0.0 and f_high > 0.0
                    else None
                )
                expected_cents = float(interval["expectedCents"])
                intervals_out.append(
                    {
                        "name": interval["name"],
                        "lowMidi": low,
                        "highMidi": high,
                        "expectedCents": finite_or_none(expected_cents),
                        "measuredCents": finite_or_none(measured_cents),
                        "errorCents": finite_or_none(
                            measured_cents - expected_cents if measured_cents is not None else None
                        ),
                    }
                )
            chords_out.append(
                {
                    "name": chord["name"],
                    "startSeconds": start,
                    "measuredHz": measured_hz,
                    "intervals": intervals_out,
                }
            )
        chord_results.append(
            {
                "file": probe["file"],
                "presetIndex": probe["presetIndex"],
                "presetName": probe["presetName"],
                "tuning": probe.get("tuning"),
                "chords": chords_out,
            }
        )
    result["chordProbes"] = chord_results

    # A4 tuning reference probes.
    tuning_results = []
    for probe in meta.get("tuningProbes", []):
        sr, left, right = read_wav(probe_dir / probe["file"])
        mono = 0.5 * (left + right)
        start = float(probe["startSeconds"])
        hold = float(probe["holdSeconds"])
        seg = slice_s(mono, sr, start + 0.20, start + min(hold, 1.85))
        expected = float(probe["expectedHz"])
        measured = tone_peak_dtft(seg, sr, expected, 60.0)
        error_cents = (
            1200.0 * math.log2(measured / expected)
            if measured and measured > 0.0 and expected > 0.0
            else None
        )
        full_measured = None
        full_error_cents = None
        full_file = probe.get("fullFile")
        if full_file and (probe_dir / full_file).exists():
            sr_full, full_left, full_right = read_wav(probe_dir / full_file)
            full_mono = 0.5 * (full_left + full_right)
            full_seg = slice_s(full_mono, sr_full, start + 0.20, start + min(hold, 1.85))
            full_measured = tone_peak_dtft(full_seg, sr_full, expected, 60.0)
            full_error_cents = (
                1200.0 * math.log2(full_measured / expected)
                if full_measured and full_measured > 0.0 and expected > 0.0
                else None
            )
        tuning_results.append(
            {
                "file": probe["file"],
                "fullPresetFile": full_file,
                "presetIndex": probe["presetIndex"],
                "presetName": probe["presetName"],
                "tuning": probe.get("tuning"),
                "midi": probe["midi"],
                "expectedHz": finite_or_none(expected),
                "measuredHz": finite_or_none(measured),
                "errorCents": finite_or_none(error_cents),
                "fullPresetMeasuredHz": finite_or_none(full_measured),
                "fullPresetErrorCents": finite_or_none(full_error_cents),
            }
        )
    result["tuningProbes"] = tuning_results

    # Velocity sweeps at Dynamics 0/0.5/1.
    velocity_results = []
    for sweep in meta.get("velocitySweeps", []):
        sr, left, right = read_wav(probe_dir / sweep["file"])
        mono = 0.5 * (left + right)
        hold = float(sweep["holdSeconds"])
        note_rows = []
        for note in sweep["notes"]:
            start = float(note["startSeconds"])
            seg = slice_s(mono, sr, start + 0.03, start + min(0.80, hold * 0.90))
            spect = spectral_metrics(mono, sr, start, hold)
            note_rows.append(
                {
                    "velocity": finite_or_none(note["velocity"]),
                    "startSeconds": start,
                    "rmsDb": finite_or_none(db(rms(seg))),
                    "centroidHz": finite_or_none(spect["centroidHz"]),
                }
            )
        rms_values = [row["rmsDb"] for row in note_rows if row["rmsDb"] is not None]
        centroid_values = [
            row["centroidHz"] for row in note_rows if row["centroidHz"] is not None
        ]
        result_sweep = {
            "file": sweep["file"],
            "presetIndex": sweep["presetIndex"],
            "presetName": sweep["presetName"],
            "tuning": sweep.get("tuning"),
            "dynamics": finite_or_none(sweep["dynamics"]),
            "notes": note_rows,
        }
        if len(rms_values) == len(note_rows) and len(rms_values) >= 2:
            result_sweep["rmsStrictlyIncreasing"] = bool(
                all(rms_values[i + 1] > rms_values[i] for i in range(len(rms_values) - 1))
            )
            result_sweep["topStepRmsGainDb"] = finite_or_none(rms_values[-1] - rms_values[-2])
        if len(centroid_values) == len(note_rows) and len(centroid_values) >= 2:
            result_sweep["centroidStrictlyIncreasing"] = bool(
                all(
                    centroid_values[i + 1] > centroid_values[i]
                    for i in range(len(centroid_values) - 1)
                )
            )
            denom = centroid_values[-2]
            result_sweep["topStepCentroidGainPct"] = finite_or_none(
                (centroid_values[-1] - denom) / denom * 100.0
                if abs(denom) > 1.0e-9
                else None
            )
        velocity_results.append(result_sweep)
    result["velocitySweeps"] = velocity_results

    # Macro sweeps at 0/0.5/1.
    macro_results = []
    for sweep in meta.get("macroSweeps", []):
        sr, left, right = read_wav(probe_dir / sweep["file"])
        mono = 0.5 * (left + right)
        grouped = {}
        macro_indices = {}
        for note in sweep["notes"]:
            macro = note["macro"]
            macro_indices.setdefault(macro, note.get("macroIndex"))
            value = float(note["value"])
            start = float(note["startSeconds"])
            hold = float(note["holdSeconds"])
            end = start + min(0.70, hold * 0.90)
            single_stereo = stereo_metrics(left, right, sr, start + 0.03, end)
            spect = spectral_metrics(mono, sr, start, hold)
            row = {
                "value": finite_or_none(value),
                "rmsDb": finite_or_none(db(rms(slice_s(mono, sr, start + 0.03, end)))),
                "centroidHz": finite_or_none(spect["centroidHz"]),
                "stereoCorrelation": finite_or_none(single_stereo["correlation"]),
                "sideMidRatio": finite_or_none(single_stereo["sideMidRatio"]),
                "monoFoldLossDb": finite_or_none(single_stereo["monoFoldLossDb"]),
            }
            grouped.setdefault(macro, []).append(row)
        for macro, rows in grouped.items():
            rows.sort(key=lambda item: item["value"] if item["value"] is not None else 0.0)
            macro_results.append(
                {
                    "file": sweep["file"],
                    "presetIndex": sweep["presetIndex"],
                    "presetName": sweep["presetName"],
                    "tuning": sweep.get("tuning"),
                    "macro": macro,
                    "macroIndex": macro_indices.get(macro),
                    "values": rows,
                }
            )
    result["macroSweeps"] = macro_results

    # Repeated-note variation.
    repeat_results = []
    for probe in meta.get("repeatProbes", []):
        sr, left, right = read_wav(probe_dir / probe["file"])
        mono = 0.5 * (left + right)
        hold = float(probe["holdSeconds"])
        segments = []
        segment_metrics = []
        for index, start in enumerate(probe["startSeconds"]):
            start = float(start)
            segments.append(slice_s(mono, sr, start, start + hold * 0.90))
            late = slice_s(mono, sr, start + 0.45, start + min(hold * 0.90, 0.72))
            attack = slice_s(mono, sr, start, start + 0.020)
            late_db = db(rms(late)) if late.size else None
            centroid_hz = None
            if attack.size >= 32:
                window = attack * np.hanning(attack.size)
                power = np.abs(np.fft.rfft(window)) ** 2
                freqs = np.fft.rfftfreq(window.size, 1.0 / sr)
                mask = freqs >= 40.0
                total = float(np.sum(power[mask])) if np.any(mask) else 0.0
                if total > 1.0e-24:
                    centroid_hz = float(np.sum(freqs[mask] * power[mask]) / total)
            segment_metrics.append(
                {
                    "noteIndex": index,
                    "lateLevelDb": finite_or_none(late_db),
                    "attackCentroidHz": finite_or_none(centroid_hz),
                }
            )
        late_levels = [m["lateLevelDb"] for m in segment_metrics if m["lateLevelDb"] is not None]
        centroids = [m["attackCentroidHz"] for m in segment_metrics if m["attackCentroidHz"] is not None]
        late_level_spread = (
            max(late_levels) - min(late_levels) if len(late_levels) == len(segment_metrics) else None
        )
        centroid_mean = sum(centroids) / len(centroids) if centroids else 0.0
        attack_centroid_spread_pct = (
            100.0 * (max(centroids) - min(centroids)) / centroid_mean
            if len(centroids) == len(segment_metrics) and centroid_mean > 1.0e-12
            else None
        )
        comparisons = []
        for i in range(len(segments)):
            for j in range(i + 1, len(segments)):
                a = segments[i]
                b = segments[j]
                n = min(len(a), len(b))
                if n < 64:
                    continue
                a = a[:n]
                b = b[:n]
                ea = float(np.dot(a, a))
                eb = float(np.dot(b, b))
                ed = float(np.dot(a - b, a - b))
                corr = float(np.dot(a, b) / math.sqrt(ea * eb)) if ea > 1e-24 and eb > 1e-24 else None
                residual = math.sqrt(ed / n) if eb > 1e-24 else 0.0
                comparisons.append(
                    {
                        "pair": [i, j],
                        "rmsDiffDb": finite_or_none(abs(db(rms(a)) - db(rms(b)))),
                        "waveformCorrelation": finite_or_none(corr),
                        "residualDb": finite_or_none(
                            20.0 * math.log10(residual / math.sqrt(eb / n)) if residual > 0.0 else None
                        ),
                    }
                )
        variation_comparisons = []
        reference_file = probe.get("referenceFile")
        if reference_file:
            sr_ref, ref_left, ref_right = read_wav(probe_dir / reference_file)
            ref_mono = 0.5 * (ref_left + ref_right)
            if sr_ref == sr:
                for index, start in enumerate(probe["startSeconds"]):
                    a = segments[index]
                    b = slice_s(ref_mono, sr, float(start), float(start) + hold * 0.90)
                    n = min(len(a), len(b))
                    if n < 64:
                        continue
                    a = a[:n]
                    b = b[:n]
                    ea = float(np.dot(a, a))
                    eb = float(np.dot(b, b))
                    ed = float(np.dot(a - b, a - b))
                    corr = float(np.dot(a, b) / math.sqrt(ea * eb)) if ea > 1e-24 and eb > 1e-24 else None
                    residual = math.sqrt(ed / n) if eb > 1e-24 else 0.0
                    variation_comparisons.append(
                        {
                            "noteIndex": index,
                            "residualDb": finite_or_none(
                                20.0 * math.log10(residual / math.sqrt(eb / n)) if residual > 0.0 else None
                            ),
                            "rmsDiffDb": finite_or_none(abs(db(rms(a)) - db(rms(b)))),
                            "waveformCorrelation": finite_or_none(corr),
                        }
                    )
        repeat_results.append(
            {
                "file": probe["file"],
                "referenceFile": reference_file,
                "probeId": probe.get("probeId", "base"),
                "sampleRate": probe.get("sampleRate", sr),
                "fileSampleRate": sr,
                "midi": probe.get("midi"),
                "presetIndex": probe["presetIndex"],
                "presetName": probe["presetName"],
                "tuning": probe.get("tuning"),
                "lane": probe.get("lane"),
                "startSeconds": probe["startSeconds"],
                "segmentMetrics": segment_metrics,
                "lateLevelSpreadDb": finite_or_none(late_level_spread),
                "attackCentroidSpreadPct": finite_or_none(attack_centroid_spread_pct),
                "comparisons": comparisons,
                "variationComparisons": variation_comparisons,
            }
        )
    result["repeatProbes"] = repeat_results

    # IR and space probes.
    ir_entries = []
    by_space = {}
    for probe in meta.get("irProbes", []):
        sr, left, right = read_wav(probe_dir / probe["file"])
        metrics = ir_metrics(left, right, sr)
        entry = {
            "space": probe["space"],
            "file": probe["file"],
            "injection": probe["injection"],
            "presetIndex": probe["presetIndex"],
            "config": probe.get("config"),
            "metrics": metrics,
        }
        ir_entries.append(entry)
        by_space.setdefault(probe["space"], {})[probe["injection"]] = (probe["file"], left, right)
    space_results = {}
    for space, injections in by_space.items():
        space_out = {
            "config": None,
            "both": None,
            "stereoInput": None,
        }
        if "both" in injections:
            space_out["both"] = next(
                e["metrics"] for e in ir_entries if e["space"] == space and e["injection"] == "both"
            )
            space_out["config"] = next(
                e["config"] for e in ir_entries if e["space"] == space and e["injection"] == "both"
            )
        if "left" in injections and "right" in injections:
            _, ll, lr = injections["left"]
            _, rl, rr = injections["right"]
            energy_l = math.sqrt(rms(ll) ** 2 + rms(lr) ** 2)
            energy_r = math.sqrt(rms(rl) ** 2 + rms(rr) ** 2)
            diff = np.concatenate([ll - rl, lr - rr])
            diff_rms = rms(diff)
            norm = max(energy_l, energy_r)
            space_out["stereoInput"] = {
                "leftOnlyRms": finite_or_none(energy_l),
                "rightOnlyRms": finite_or_none(energy_r),
                "leftRightDifferenceRatio": finite_or_none(diff_rms / norm if norm > 1.0e-20 else None),
                "leftRightIdentical": bool(diff_rms <= 1.0e-20),
            }
        space_results[space] = space_out
    result["irProbes"] = ir_entries
    result["spaces"] = space_results

    # Stage B acceptance checks: Dynamics top end, macro coverage and preset identity.
    dynamics_top_end = []
    for sweep in velocity_results:
        dyn = sweep.get("dynamics")
        if dyn is None or abs(dyn - 1.0) > 1.0e-6:
            continue
        rms_gain = sweep.get("topStepRmsGainDb")
        centroid_gain = sweep.get("topStepCentroidGainPct")
        passed = bool(
            sweep.get("rmsStrictlyIncreasing")
            and sweep.get("centroidStrictlyIncreasing")
            and rms_gain is not None
            and rms_gain >= 0.5
            and centroid_gain is not None
            and centroid_gain >= 2.0
        )
        dynamics_top_end.append(
            {
                "presetIndex": sweep.get("presetIndex"),
                "presetName": sweep.get("presetName"),
                "topStepRmsGainDb": rms_gain,
                "topStepCentroidGainPct": centroid_gain,
                "rmsStrictlyIncreasing": sweep.get("rmsStrictlyIncreasing"),
                "centroidStrictlyIncreasing": sweep.get("centroidStrictlyIncreasing"),
                "pass": passed,
            }
        )
    velocity_rows = []
    for sweep in velocity_results:
        velocity_rows.append(
            {
                "presetIndex": sweep.get("presetIndex"),
                "presetName": sweep.get("presetName"),
                "dynamics": sweep.get("dynamics"),
                "rmsStrictlyIncreasing": sweep.get("rmsStrictlyIncreasing"),
                "centroidStrictlyIncreasing": sweep.get("centroidStrictlyIncreasing"),
                "pass": bool(
                    sweep.get("rmsStrictlyIncreasing") and sweep.get("centroidStrictlyIncreasing")
                ),
            }
        )
    velocity_monotonic_all_ok = len(velocity_rows) == 9 and all(
        row["pass"] for row in velocity_rows
    )
    dynamics_top_end_ok = (
        len(dynamics_top_end) == 3
        and all(row["pass"] for row in dynamics_top_end)
        and velocity_monotonic_all_ok
    )

    expected_macros = {"Dynamics", "Timbre", "Air", "Motion", "Space", "Width", "Weight"}
    macro_values_by_preset = {}
    for sweep in macro_results:
        macro_values_by_preset.setdefault(sweep["presetIndex"], {})[sweep["macro"]] = sorted(
            v["value"] for v in sweep["values"] if v["value"] is not None
        )
    macro_presets = []
    for preset_index in range(3):
        macros = macro_values_by_preset.get(preset_index, {})
        coverage_ok = set(macros) == expected_macros and all(
            len(values) == 5
            and all(
                abs(values[k] - expected) < 1.0e-6
                for k, expected in enumerate((0.0, 0.25, 0.5, 0.75, 1.0))
            )
            for values in macros.values()
        )
        macro_presets.append(
            {
                "presetIndex": preset_index,
                "macros": sorted(macros),
                "valuesPerMacro": {name: values for name, values in sorted(macros.items())},
                "pass": bool(coverage_ok),
            }
        )
    macro_coverage_ok = all(row["pass"] for row in macro_presets)

    note_index = {(p["presetIndex"], p["mode"]): p for p in note_results}
    identity_names = sorted(
        name
        for name in note_index.get((0, "dry"), {}).get("notes", {})
        if name.endswith("_medium")
    )

    def mean_or_none(values):
        return float(sum(values) / len(values)) if values else None

    identity_pairs = []
    space_order = ["Hall", "Room", "Plate"]
    for i in range(3):
        for j in range(i + 1, 3):
            spec_tv_values = []
            centroid_log2_values = []
            t60_rel_values = []
            stereo_values = []
            for note_name in identity_names:
                dry_a = note_index.get((i, "dry"), {}).get("notes", {}).get(note_name, {})
                dry_b = note_index.get((j, "dry"), {}).get("notes", {}).get(note_name, {})
                shares_a = dry_a.get("bandShares") or {}
                shares_b = dry_b.get("bandShares") or {}
                common_bands = [band for band in shares_a if band in shares_b]
                if common_bands:
                    tv = 0.5 * sum(
                        abs(float(shares_a[band] or 0.0) - float(shares_b[band] or 0.0))
                        for band in common_bands
                    )
                    spec_tv_values.append(tv)
                cent_a = dry_a.get("centroidHz")
                cent_b = dry_b.get("centroidHz")
                if cent_a and cent_b and cent_a > 0.0 and cent_b > 0.0:
                    centroid_log2_values.append(abs(math.log2(cent_a / cent_b)))
                t60_a = dry_a.get("t60Early")
                t60_b = dry_b.get("t60Early")
                if t60_a and t60_b and max(t60_a, t60_b) > 1.0e-9:
                    t60_rel_values.append(abs(t60_a - t60_b) / max(t60_a, t60_b))
                for mode in ("dry", "wet"):
                    sa = note_index.get((i, mode), {}).get("notes", {}).get(note_name, {})
                    sb = note_index.get((j, mode), {}).get("notes", {}).get(note_name, {})
                    corr_a = sa.get("correlation")
                    corr_b = sb.get("correlation")
                    if corr_a is not None and corr_b is not None:
                        dc = abs(corr_a - corr_b)
                        ds = abs((sa.get("sideMidRatio") or 0.0) - (sb.get("sideMidRatio") or 0.0))
                        stereo_values.append(0.5 * (dc + ds))
            space_a = result["spaces"].get(space_order[i], {}).get("both") or {}
            space_b = result["spaces"].get(space_order[j], {}).get("both") or {}
            space_parts = []
            t60a = space_a.get("t60Mid_500_2000Hz")
            t60b = space_b.get("t60Mid_500_2000Hz")
            if t60a and t60b and max(t60a, t60b) > 1.0e-9:
                space_parts.append(abs(t60a - t60b) / max(t60a, t60b))
            arra = space_a.get("firstArrivalMs")
            arrb = space_b.get("firstArrivalMs")
            if arra and arrb and max(arra, arrb) > 1.0e-9:
                space_parts.append(abs(arra - arrb) / max(arra, arrb))
            early_a = space_a.get("earlyEnergyFraction0to30ms")
            early_b = space_b.get("earlyEnergyFraction0to30ms")
            if early_a is not None and early_b is not None:
                space_parts.append(abs(early_a - early_b) * 10.0)
            echo_a = space_a.get("echoDensity")
            echo_b = space_b.get("echoDensity")
            if echo_a is not None and echo_b is not None:
                space_parts.append(abs(echo_a - echo_b))
            spec_tv = mean_or_none(spec_tv_values)
            centroid_log2 = mean_or_none(centroid_log2_values)
            t60_rel = mean_or_none(t60_rel_values)
            stereo_distance = mean_or_none(stereo_values)
            space_distance = max(space_parts) if space_parts else None
            differs = {
                "spectrum": bool(
                    spec_tv is not None
                    and centroid_log2 is not None
                    and spec_tv >= 0.03
                    and centroid_log2 >= 0.10
                ),
                "t60": bool(t60_rel is not None and t60_rel >= 0.05),
                "stereo": bool(stereo_distance is not None and stereo_distance >= 0.01),
                "space": bool(space_distance is not None and space_distance >= 0.10),
            }
            differing_dimensions = sum(1 for value in differs.values() if value)
            identity_pairs.append(
                {
                    "presets": [i, j],
                    "names": [
                        note_index.get((i, "dry"), {}).get("presetName"),
                        note_index.get((j, "dry"), {}).get("presetName"),
                    ],
                    "spectrumBandShareTv": spec_tv,
                    "spectrumCentroidLog2": centroid_log2,
                    "t60RelativeDifference": t60_rel,
                    "stereoDistance": stereo_distance,
                    "spaceDistance": space_distance,
                    "differs": differs,
                    "differingDimensions": differing_dimensions,
                    "pass": differing_dimensions >= 2,
                }
            )
    identity_ok = len(identity_pairs) == 3 and all(pair["pass"] for pair in identity_pairs)

    result["stageBChecks"] = {
        "dynamicsTopEnd": {
            "pass": bool(dynamics_top_end_ok),
            "requiredRmsGainDb": 0.5,
            "requiredCentroidGainPct": 2.0,
            "allDynamicsMonotonic": {
                "pass": bool(velocity_monotonic_all_ok),
                "sweeps": velocity_rows,
            },
            "sweeps": dynamics_top_end,
        },
        "macroCoverage": {
            "pass": bool(macro_coverage_ok),
            "expectedMacros": sorted(expected_macros),
            "presets": macro_presets,
        },
        "presetIdentity": {
            "pass": bool(identity_ok),
            "requiredDimensions": 2,
            "thresholds": {
                "spectrumBandShareTv": 0.03,
                "spectrumCentroidLog2": 0.10,
                "t60RelativeDifference": 0.05,
                "stereoDistance": 0.01,
                "spaceDistance": 0.10,
            },
            "pairs": identity_pairs,
        },
    }

    # Stage C acceptance checks: dry stereo radiation, early reflections,
    # stereo input direction, distinct delay topology, and tuning calibration.
    dry_stereo_rows = []
    for preset_index in range(3):
        probe = note_index.get((preset_index, "dry"), {})
        notes = probe.get("notes", {})
        for lane in ("mallet", "membrane", "pluck"):
            entries = [(name, data) for name, data in notes.items() if name.startswith(lane + "_")]
            correlations = [data.get("correlation") for _, data in entries]
            mono_corrs = [data.get("monoFoldCorrelation") for _, data in entries]
            corr_ok = bool(entries) and all(c is not None and c < 0.99 for c in correlations)
            mono_ok = bool(entries) and all(c is not None and c >= 0.5 for c in mono_corrs)
            numeric_corrs = [c for c in correlations if c is not None]
            numeric_mono = [c for c in mono_corrs if c is not None]
            dry_stereo_rows.append(
                {
                    "presetIndex": preset_index,
                    "presetName": probe.get("presetName"),
                    "lane": lane,
                    "notes": len(entries),
                    "maxCorrelation": finite_or_none(max(numeric_corrs)) if numeric_corrs else None,
                    "minCorrelation": finite_or_none(min(numeric_corrs)) if numeric_corrs else None,
                    "minMonoFoldCorrelation": finite_or_none(min(numeric_mono)) if numeric_mono else None,
                    "pass": bool(corr_ok and mono_ok),
                }
            )
    dry_stereo_ok = all(row["pass"] for row in dry_stereo_rows)

    space_rows = {}
    expected_patterns = {"Room": 1, "Plate": 3, "Hall": 2}
    for space in ("Room", "Plate", "Hall"):
        space_data = result["spaces"].get(space) or {}
        both = space_data.get("both") or {}
        stereo_input = space_data.get("stereoInput") or {}
        config = space_data.get("config") or {}
        stereo = both.get("stereo") or {}
        first_arrival = both.get("firstArrivalMs")
        early_fraction = both.get("earlyEnergyFraction0to30ms")
        mono_corr = stereo.get("monoFoldCorrelation")
        ratio = stereo_input.get("leftRightDifferenceRatio")
        arrival_ok = bool(
            first_arrival is not None
            and (
                (space in ("Room", "Plate") and first_arrival < 10.0)
                or (space == "Hall" and first_arrival > 10.0)
            )
        )
        config_ok = bool(
            config.get("earlyLevel") is not None
            and config.get("earlyLevel") > 0.0
            and config.get("earlyPattern") == expected_patterns[space]
            and config.get("stereoInput") is True
            and isinstance(config.get("baseDelays"), list)
            and len(config.get("baseDelays", [])) == 16
        )
        direction_ok = bool(
            not stereo_input.get("leftRightIdentical", True)
            and ratio is not None
            and ratio > 0.1
        )
        mono_ok = bool(mono_corr is not None and mono_corr >= 0.5)
        space_rows[space] = {
            "firstArrivalMs": first_arrival,
            "earlyEnergyFraction0to30ms": early_fraction,
            "leftRightDifferenceRatio": ratio,
            "monoFoldCorrelation": mono_corr,
            "earlyLevel": config.get("earlyLevel"),
            "earlyPattern": config.get("earlyPattern"),
            "stereoInput": config.get("stereoInput"),
            "firstArrivalPass": bool(arrival_ok),
            "configPass": bool(config_ok),
            "directionPass": bool(direction_ok),
            "monoFoldPass": bool(mono_ok),
            "pass": bool(arrival_ok and config_ok and direction_ok and mono_ok),
        }
    tables = {
        space: tuple((result["spaces"].get(space) or {}).get("config", {}).get("baseDelays") or [])
        for space in ("Room", "Plate", "Hall")
    }
    tables_distinct = len({tables[space] for space in tables}) == 3 and all(
        len(tables[space]) == 16 for space in tables
    )
    room_early = space_rows["Room"]["earlyEnergyFraction0to30ms"]
    plate_early = space_rows["Plate"]["earlyEnergyFraction0to30ms"]
    hall_early = space_rows["Hall"]["earlyEnergyFraction0to30ms"]
    early_distinct = bool(
        room_early is not None
        and plate_early is not None
        and hall_early is not None
        and room_early > plate_early + 1.0e-4
        and plate_early > hall_early + 1.0e-4
    )
    spaces_ok = all(row["pass"] for row in space_rows.values()) and tables_distinct and early_distinct

    tuning_rows = []
    full_preset_errors = []
    for probe in result["tuningProbes"]:
        err = probe.get("errorCents")
        full_error = probe.get("fullPresetErrorCents")
        if full_error is not None:
            full_preset_errors.append(abs(full_error))
        tuning_rows.append(
            {
                "presetIndex": probe.get("presetIndex"),
                "midi": probe.get("midi"),
                "measuredHz": probe.get("measuredHz"),
                "expectedHz": probe.get("expectedHz"),
                "errorCents": err,
                "pass": bool(err is not None and abs(err) <= 0.5),
                "fullPresetMeasuredHz": probe.get("fullPresetMeasuredHz"),
                "fullPresetErrorCents": full_error,
                "fullPresetWithinSpec": bool(full_error is not None and abs(full_error) <= 0.5),
            }
        )
    tuning_ok = len(tuning_rows) == 3 and all(row["pass"] for row in tuning_rows)

    # Stage B pre-Stage-C mean note RMS per preset/mode/lane. Stage C must keep
    # lane balance within +/-1 dB of these measured targets.
    stage_b_level_baseline_db = {
        (0, "dry"): {"piano": -33.94, "mallet": -37.24, "membrane": -41.60, "pluck": -53.01},
        (0, "wet"): {"piano": -34.15, "mallet": -37.13, "membrane": -41.66, "pluck": -52.84},
        (1, "dry"): {"piano": -32.23, "mallet": -43.79, "membrane": -50.32, "pluck": -43.25},
        (1, "wet"): {"piano": -32.25, "mallet": -43.92, "membrane": -50.13, "pluck": -43.03},
        (2, "dry"): {"piano": -34.60, "mallet": -35.04, "membrane": -47.71, "pluck": -43.51},
        (2, "wet"): {"piano": -33.06, "mallet": -35.15, "membrane": -47.65, "pluck": -43.02},
    }
    # Dry notes are direct model output and hold to +/-1 dB. Wet notes include
    # the new early-reflection/stereo topology, whose incoherent sum with the
    # dry note can shift total RMS by another half dB, so they hold to +/-1.5 dB.
    dry_level_tolerance_db = 1.0
    wet_level_tolerance_db = 1.5
    level_rows = []
    for probe_out in note_results:
        key = (probe_out.get("presetIndex"), probe_out.get("mode"))
        baseline = stage_b_level_baseline_db.get(key)
        if baseline is None:
            continue
        notes = probe_out.get("notes") or {}
        for lane in ("piano", "mallet", "membrane", "pluck"):
            entries = [
                data.get("rmsDb")
                for name, data in notes.items()
                if name.startswith(lane + "_") and data.get("rmsDb") is not None
            ]
            mean_db = sum(entries) / len(entries) if entries else None
            # Compare lane balance before the fixed performance headroom trim.
            trim_db = 20 * math.log10(meta["presets"][key[0]].get("performanceTrim", 1.0))
            delta_db = (
                finite_or_none(mean_db - trim_db - baseline[lane])
                if mean_db is not None and baseline.get(lane) is not None
                else None
            )
            tolerance_db = (
                dry_level_tolerance_db
                if probe_out.get("mode") == "dry"
                else wet_level_tolerance_db
            )
            level_rows.append(
                {
                    "presetIndex": probe_out.get("presetIndex"),
                    "mode": probe_out.get("mode"),
                    "lane": lane,
                    "notes": len(entries),
                    "meanRmsDb": finite_or_none(mean_db),
                    "baselineRmsDb": baseline.get(lane),
                    "performanceTrimDb": trim_db,
                    "deltaDb": delta_db,
                    "toleranceDb": tolerance_db,
                    "pass": bool(
                        len(entries) == 6
                        and delta_db is not None
                        and abs(delta_db) <= tolerance_db
                    ),
                }
            )
    levels_ok = len(level_rows) == 24 and all(row["pass"] for row in level_rows)

    # Rendered T60 gate: valid exponential fits on dry notes and shorter
    # Intimate decays than Hall for every matching note. The physical model's
    # 5% design-T60 tolerance is asserted by the C++ unit checks.
    t60_rows = []
    for probe_out in note_results:
        if probe_out.get("mode") != "dry":
            continue
        if int(probe_out.get("presetIndex", 0)) >= 3:
            continue  # solo presets are checked by soloChecks, not the Stage C blend gate
        notes = probe_out.get("notes") or {}
        for lane in ("piano", "mallet", "membrane", "pluck"):
            entries = [
                data for name, data in notes.items() if name.startswith(lane + "_")
            ]
            fits_valid = bool(entries) and all(
                data.get("t60Early") is not None
                and data.get("t60Early") > 0.0
                and data.get("t60Late") is not None
                and data.get("t60Late") > 0.0
                and data.get("t60FitR2Early") is not None
                and data.get("t60FitR2Early") >= 0.80
                and data.get("t60FitR2Late") is not None
                and data.get("t60FitR2Late") >= 0.90
                for data in entries
            )
            t60_rows.append(
                {
                    "presetIndex": probe_out.get("presetIndex"),
                    "presetName": probe_out.get("presetName"),
                    "lane": lane,
                    "notes": len(entries),
                    "minFitR2Early": finite_or_none(
                        min((d.get("t60FitR2Early") for d in entries), default=None)
                    )
                    if entries
                    else None,
                    "minFitR2Late": finite_or_none(
                        min((d.get("t60FitR2Late") for d in entries), default=None)
                    )
                    if entries
                    else None,
                    "fitsValid": fits_valid,
                }
            )
    dry_by_id = {p.get("id"): p for p in note_results if p.get("mode") == "dry"}
    ordering_pairs = []
    ordering_ok = True
    for lane in ("piano", "mallet", "membrane", "pluck"):
        hall_notes = (dry_by_id.get("preset0_dry") or {}).get("notes") or {}
        intimate_notes = (dry_by_id.get("preset1_dry") or {}).get("notes") or {}
        keys = sorted(k for k in hall_notes if k.startswith(lane + "_"))
        lane_ok = bool(keys)
        for key in keys:
            a = hall_notes[key]
            b = intimate_notes.get(key) or {}
            pair_ok = bool(
                a.get("t60Early") is not None
                and b.get("t60Early") is not None
                and b.get("t60Early") < a.get("t60Early")
                and a.get("t60Late") is not None
                and b.get("t60Late") is not None
                and b.get("t60Late") < a.get("t60Late")
            )
            lane_ok = lane_ok and pair_ok
            ordering_pairs.append(
                {
                    "lane": lane,
                    "note": key,
                    "hallT60Early": finite_or_none(a.get("t60Early")),
                    "intimateT60Early": finite_or_none(b.get("t60Early")),
                    "hallT60Late": finite_or_none(a.get("t60Late")),
                    "intimateT60Late": finite_or_none(b.get("t60Late")),
                    "pass": pair_ok,
                }
            )
        ordering_ok = ordering_ok and lane_ok
    t60_fits_ok = len(t60_rows) == 12 and all(row["fitsValid"] for row in t60_rows)
    rendered_t60_ok = bool(t60_fits_ok and ordering_ok)

    result["stageCChecks"] = {
        "dryStereo": {
            "pass": bool(dry_stereo_ok),
            "requiredMaxCorrelation": 0.99,
            "requiredMinMonoFoldCorrelation": 0.5,
            "rows": dry_stereo_rows,
        },
        "spaces": {
            "pass": bool(spaces_ok),
            "requiredFirstArrivalBelowMs": {"Room": 10.0, "Plate": 10.0},
            "earlyFractionOrderedRoomPlateHall": bool(early_distinct),
            "tablesDistinct": bool(tables_distinct),
            "spaces": space_rows,
        },
        "tuning": {
            "pass": bool(tuning_ok),
            "requiredMaxAbsErrorCents": 0.5,
            "probeMode": "calibration isolates the tuned fundamental; fullPreset is a beating diagnostic",
            "fullPresetMaxAbsErrorCents": finite_or_none(max(full_preset_errors))
            if full_preset_errors
            else None,
            "fullPresetAllWithinSpec": bool(
                len(full_preset_errors) == 3 and all(e <= 0.5 for e in full_preset_errors)
            ),
            "probes": tuning_rows,
        },
        "levels": {
            "pass": bool(levels_ok),
            "requiredDryToleranceDb": dry_level_tolerance_db,
            "requiredWetToleranceDb": wet_level_tolerance_db,
            "baseline": "Stage B pre-Stage-C mean note RMS by preset/mode/lane",
            "rows": level_rows,
        },
        "renderedT60": {
            "pass": bool(rendered_t60_ok),
            "requiredMinFitR2Early": 0.80,
            "requiredMinFitR2Late": 0.90,
            "intimateShorterThanHall": bool(ordering_ok),
            "rows": t60_rows,
            "ordering": ordering_pairs,
        },
    }

    # Repeated-note variation and solo-preset checks.
    lane_order = ["piano", "mallet", "membrane", "pluck"]
    note_probe_by_key = {(p.get("presetIndex"), p.get("mode")): p for p in note_results}
    repeat_by_index = {
        p.get("presetIndex"): p for p in repeat_results if p.get("probeId", "base") == "base"
    }
    silence_meta = {p.get("presetIndex"): p for p in meta.get("silenceProbes", [])}

    def build_repeat_row(probe):
        pairwise = probe.get("comparisons") or []
        pairwise_residuals = [
            c.get("residualDb") for c in pairwise if c.get("residualDb") is not None
        ]
        pairwise_min_resid = min(pairwise_residuals) if pairwise_residuals else None
        pairwise_max_resid = max(pairwise_residuals) if pairwise_residuals else None
        pairwise_max_corr = max(
            (c.get("waveformCorrelation") for c in pairwise if c.get("waveformCorrelation") is not None),
            default=None,
        )
        pairwise_max_rms = max(
            (c.get("rmsDiffDb") for c in pairwise if c.get("rmsDiffDb") is not None),
            default=None,
        )
        variation = probe.get("variationComparisons") or []
        residuals = [c.get("residualDb") for c in variation if c.get("residualDb") is not None]
        correlations = [
            c.get("waveformCorrelation") for c in variation if c.get("waveformCorrelation") is not None
        ]
        rms_diffs = [c.get("rmsDiffDb") for c in variation if c.get("rmsDiffDb") is not None]
        min_resid = min(residuals) if residuals else None
        max_resid = max(residuals) if residuals else None
        min_corr = min(correlations) if correlations else None
        max_corr = max(correlations) if correlations else None
        max_rms = max(rms_diffs) if rms_diffs else None
        late_spread = probe.get("lateLevelSpreadDb")
        centroid_spread = probe.get("attackCentroidSpreadPct")
        lane_name = probe.get("lane")
        late_required = {"mallet": 3.0, "membrane": 1.5}.get(lane_name)
        centroid_required = {"membrane": 3.0}.get(lane_name)
        pairwise_rms_required = 0.5 if lane_name in ("mallet", "membrane") else None
        audibility_ok = bool(
            (late_required is None or (late_spread is not None and late_spread >= late_required))
            and (
                centroid_required is None
                or (centroid_spread is not None and centroid_spread >= centroid_required)
            )
        )
        return {
            "probeId": probe.get("probeId", "base"),
            "sampleRate": probe.get("sampleRate"),
            "midi": probe.get("midi"),
            "presetIndex": probe.get("presetIndex"),
            "presetName": probe.get("presetName"),
            "lane": lane_name,
            "lateLevelSpreadDb": finite_or_none(late_spread),
            "attackCentroidSpreadPct": finite_or_none(centroid_spread),
            "requiredMinLateLevelSpreadDb": late_required,
            "requiredMinAttackCentroidSpreadPct": centroid_required,
            "requiredMaxPairwiseRmsDiffDb": pairwise_rms_required,
            "audibilityPass": audibility_ok,
            "comparisons": len(variation),
            "pairwiseComparisons": len(pairwise),
            "pairwiseMinResidualDb": finite_or_none(pairwise_min_resid),
            "pairwiseMaxResidualDb": finite_or_none(pairwise_max_resid),
            "pairwiseMaxCorrelation": finite_or_none(pairwise_max_corr),
            "pairwiseMaxRmsDiffDb": finite_or_none(pairwise_max_rms),
            "minResidualDb": finite_or_none(min_resid),
            "maxResidualDb": finite_or_none(max_resid),
            "minCorrelation": finite_or_none(min_corr),
            "maxCorrelation": finite_or_none(max_corr),
            "maxRmsDiffDb": finite_or_none(max_rms),
            "pass": bool(
                len(variation) == 3
                and min_resid is not None
                and max_resid is not None
                and min_resid > -45.0
                and max_resid > -38.0
                and max_resid < -15.0
                and max_rms is not None
                and max_rms < 0.5
                and len(pairwise) == 3
                and pairwise_min_resid is not None
                and pairwise_min_resid > -35.0
                and (
                    pairwise_rms_required is None
                    or (pairwise_max_rms is not None and pairwise_max_rms < pairwise_rms_required)
                )
                and audibility_ok
            ),
        }

    base_midi_by_lane = {"piano": 72, "mallet": 72, "membrane": 48, "pluck": 60}
    base_repeat_probes = [
        p for p in repeat_results if p.get("probeId", "base") == "base"
    ]
    extended_repeat_probes = [
        p for p in repeat_results if p.get("probeId") in ("96k", "high")
    ]
    base_metadata_ok = bool(
        len(base_repeat_probes) == len(meta.get("presets", []))
        and all(
            probe.get("sampleRate") == 48000
            and probe.get("fileSampleRate") == probe.get("sampleRate")
            and probe.get("midi") == base_midi_by_lane.get(probe.get("lane"))
            for probe in base_repeat_probes
        )
    )
    def extended_metadata_ok(probe):
        lane = probe.get("lane")
        base_midi = base_midi_by_lane.get(lane)
        if base_midi is None:
            return False
        probe_id = probe.get("probeId")
        if probe.get("fileSampleRate") != probe.get("sampleRate"):
            return False
        if probe_id == "96k":
            return probe.get("sampleRate") == 96000 and probe.get("midi") == base_midi
        if probe_id == "high":
            return probe.get("sampleRate") == 48000 and probe.get("midi") == base_midi + 12
        return False
    repeat_variation_rows = [build_repeat_row(probe) for probe in base_repeat_probes]
    repeat_variation_ok = (
        len(repeat_variation_rows) == len(meta.get("presets", []))
        and base_metadata_ok
        and all(row["pass"] for row in repeat_variation_rows)
    )
    extended_repeat_rows = [build_repeat_row(probe) for probe in extended_repeat_probes]
    preset_indices = [p.get("index") for p in meta.get("presets", [])]
    required_extended_keys = {
        (preset_index, probe_id)
        for preset_index in preset_indices
        for probe_id in ("96k", "high")
    }
    found_extended_keys = {
        (probe.get("presetIndex"), probe.get("probeId")) for probe in extended_repeat_probes
    }
    extended_repeat_ok = bool(
        len(extended_repeat_rows) == len(required_extended_keys)
        and found_extended_keys == required_extended_keys
        and all(extended_metadata_ok(probe) for probe in extended_repeat_probes)
        and all(row["pass"] for row in extended_repeat_rows)
    )

    solo_specs = [p for p in meta.get("presets", []) if int(p.get("index", -1)) >= 3]
    solo_rows = []
    silence_rows = []
    for entry in solo_specs:
        index = int(entry.get("index"))
        lanes = entry.get("lanes") or []
        enabled = [lane_order[i] for i, lane in enumerate(lanes) if lane.get("enabled")]
        enabled_lane = enabled[0] if len(enabled) == 1 else None
        dry_probe = note_probe_by_key.get((index, "dry")) or {}
        dry_notes = dry_probe.get("notes") or {}
        lane_notes = {
            name: data
            for name, data in dry_notes.items()
            if enabled_lane is not None and name.startswith(enabled_lane + "_")
        }
        other_notes = [
            name for name in dry_notes if enabled_lane is None or not name.startswith(enabled_lane + "_")
        ]
        rms_values = [data.get("rmsDb") for data in lane_notes.values() if data.get("rmsDb") is not None]
        note_ok = bool(
            enabled_lane is not None
            and len(dry_notes) == 6
            and len(lane_notes) == 6
            and not other_notes
            and len(rms_values) == 6
            and min(rms_values) > -80.0
        )
        repeat_row = next(
            (row for row in repeat_variation_rows if row["presetIndex"] == index), None
        )
        repeat_ok = bool(repeat_row and repeat_row["pass"])
        note_variation = entry.get("noteVariation")
        solo_rows.append(
            {
                "presetIndex": index,
                "name": entry.get("name"),
                "enabledLanes": enabled,
                "noteVariation": note_variation,
                "singleLane": len(enabled) == 1,
                "dryLaneNotes": len(lane_notes),
                "otherLaneNotes": len(other_notes),
                "minRmsDb": finite_or_none(min(rms_values)) if rms_values else None,
                "repeatVariationPass": repeat_ok,
                "pass": bool(
                    len(enabled) == 1
                    and note_ok
                    and repeat_ok
                    and note_variation is not None
                    and float(note_variation) > 0.0
                ),
            }
        )
        silence_entry = silence_meta.get(index)
        if silence_entry is not None:
            sr_s, sl, sr_arr = read_wav(probe_dir / silence_entry["file"])
            peak_left = float(np.max(np.abs(sl))) if sl.size else 0.0
            peak_right = float(np.max(np.abs(sr_arr))) if sr_arr.size else 0.0
            peak_val = max(peak_left, peak_right)
            silence_rows.append(
                {
                    "presetIndex": index,
                    "presetName": silence_entry.get("presetName"),
                    "lane": silence_entry.get("lane"),
                    "peak": finite_or_none(peak_val),
                    "pass": bool(peak_val <= 1.0e-12),
                }
            )
        else:
            silence_rows.append({"presetIndex": index, "pass": False})

    solo_ok = bool(
        len(solo_rows) == 4
        and [row["presetIndex"] for row in solo_rows] == [3, 4, 5, 6]
        and all(row["pass"] for row in solo_rows)
        and len(silence_rows) == 4
        and all(row.get("pass") for row in silence_rows)
        and repeat_variation_ok
    )
    result["repeatChecks"] = {
        "pass": bool(repeat_variation_ok and extended_repeat_ok),
        "basePass": bool(repeat_variation_ok),
        "extendedPass": bool(extended_repeat_ok),
        "method": "each note of the repeat probe is compared with the same note (same events and note ids) rendered with noteVariation = 0; residualDb is the RMS of the difference relative to the reference segment, so it isolates the variation effect from note-id-driven voice randomness. Repeat-to-repeat pairwise comparisons of the probe segments must also each have residualDb > requiredMinPairwiseResidualDb",
        "requiredMinResidualDb": -45.0,
        "requiredMinOfMaxResidualDb": -38.0,
        "requiredMaxResidualDb": -15.0,
        "requiredMaxRmsDiffDb": 0.5,
        "requiredMinPairwiseResidualDb": -35.0,
        "audibility": {
            "method": "lateLevelSpreadDb is the max-minus-min RMS level across the three repeat segments in the 0.45-0.72 s tail window; attackCentroidSpreadPct is the max-minus-min spectral centroid across the 0-20 ms attack, divided by the three-repeat mean. For mallet and membrane, repeat-to-repeat pairwise RMS difference must stay below 0.5 dB, alongside the existing <0.5 dB variation-vs-reference RMS gate and waveform residual gates. Together these show clearly audible repeats that stay small overall.",
            "requiredMinLateLevelSpreadDb": {"mallet": 3.0, "membrane": 1.5},
            "requiredMinAttackCentroidSpreadPct": {"membrane": 3.0},
            "requiredMaxPairwiseRmsDiffDb": {"mallet": 0.5, "membrane": 0.5},
        },
        "rows": repeat_variation_rows,
        "extended": {
            "method": "Extra repeat probes at 96 kHz and one octave above the base MIDI note for every preset. They use the same thresholds and residual checks as the base rows; the existing base rows and gates are unchanged.",
            "requiredProbeIds": ["96k", "high"],
            "rows": extended_repeat_rows,
        },
    }
    result["soloChecks"] = {
        "pass": solo_ok,
        "requiredSoloPresetCount": 4,
        "requiredIndices": [3, 4, 5, 6],
        "presets": solo_rows,
        "silence": silence_rows,
    }

    # Sustain-pedal and shared-bus probes on the three blended presets.
    sustain_bus_rows = []
    for entry in meta.get("sustainBusProbes", []):
        try:
            sr_u, up_l, up_r = read_wav(probe_dir / entry["upFile"])
            sr_d, down_l, down_r = read_wav(probe_dir / entry["downFile"])
            sr_off, off_l, off_r = read_wav(probe_dir / entry["busOffFile"])
            sr_on, on_l, on_r = read_wav(probe_dir / entry["busOnFile"])
            rates_match = sr_u == sr_d == sr_off == sr_on and sr_u > 0
            sr_use = sr_u if sr_u > 0 else sr_meta
            s0 = float(entry.get("sustainWindowStart", 0.70))
            s1 = float(entry.get("sustainWindowEnd", 0.95))
            b0 = float(entry.get("busWindowStart", 0.10))
            b1 = float(entry.get("busWindowEnd", 1.40))

            def stereo_window_rms(left, right, start, end):
                seg_l = slice_s(left, sr_use, start, end)
                seg_r = slice_s(right, sr_use, start, end)
                if seg_l.size == 0 or seg_r.size == 0:
                    return 0.0, 0.0
                n = min(seg_l.size, seg_r.size)
                seg_l = seg_l[:n]
                seg_r = seg_r[:n]
                value = float(np.sqrt(0.5 * np.mean(seg_l * seg_l + seg_r * seg_r)))
                return value, n

            up_rms, _ = stereo_window_rms(up_l, up_r, s0, s1)
            down_rms, _ = stereo_window_rms(down_l, down_r, s0, s1)
            off_rms, n_off = stereo_window_rms(off_l, off_r, b0, b1)
            on_rms, n_on = stereo_window_rms(on_l, on_r, b0, b1)
            n_diff = min(n_off, n_on)
            if n_diff > 0:
                ol = slice_s(off_l, sr_use, b0, b1)[:n_diff]
                orr = slice_s(off_r, sr_use, b0, b1)[:n_diff]
                nl = slice_s(on_l, sr_use, b0, b1)[:n_diff]
                nr = slice_s(on_r, sr_use, b0, b1)[:n_diff]
                diff_rms = float(np.sqrt(0.5 * np.mean((nl - ol) ** 2 + (nr - orr) ** 2)))
                diff_rel = diff_rms / max(off_rms, 1.0e-12)
                diff_db = db(diff_rel)
            else:
                diff_rms = 0.0
                diff_rel = 0.0
                diff_db = -120.0
            sustain_bonus_db = db(max(down_rms, 1.0e-15)) - db(max(up_rms, 1.0e-15))
            finite_values = all(
                math.isfinite(v)
                for v in (up_rms, down_rms, off_rms, on_rms, diff_rms, diff_rel, diff_db, sustain_bonus_db)
            )
            row_pass = bool(
                rates_match
                and finite_values
                and sustain_bonus_db >= 20.0
                and diff_db >= -40.0
                and diff_rel < 2.0
            )
            sustain_bus_rows.append(
                {
                    "presetIndex": int(entry.get("presetIndex", -1)),
                    "presetName": entry.get("presetName"),
                    "tuning": entry.get("tuning"),
                    "sampleRate": int(sr_use),
                    "sustainUpRmsDb": finite_or_none(db(max(up_rms, 1.0e-15))),
                    "sustainDownRmsDb": finite_or_none(db(max(down_rms, 1.0e-15))),
                    "sustainBonusDb": finite_or_none(sustain_bonus_db),
                    "busOffRmsDb": finite_or_none(db(max(off_rms, 1.0e-15))),
                    "busOnRmsDb": finite_or_none(db(max(on_rms, 1.0e-15))),
                    "busDiffRmsDb": finite_or_none(db(max(diff_rms, 1.0e-15))),
                    "busDiffRelative": finite_or_none(diff_rel),
                    "busDiffDb": finite_or_none(diff_db),
                    "pass": row_pass,
                }
            )
        except (OSError, ValueError, KeyError) as exc:
            sustain_bus_rows.append(
                {
                    "presetIndex": int(entry.get("presetIndex", -1)),
                    "pass": False,
                    "error": str(exc),
                }
            )
    sustain_bus_ok = bool(
        len(sustain_bus_rows) == 3
        and [row.get("presetIndex") for row in sustain_bus_rows] == [0, 1, 2]
        and all(row.get("pass") for row in sustain_bus_rows)
    )
    result["sustainBusChecks"] = {
        "pass": sustain_bus_ok,
        "requiredPresetCount": 3,
        "requiredIndices": [0, 1, 2],
        "requiredMinSustainBonusDb": 20.0,
        "requiredMinBusDiffDb": -40.0,
        "method": (
            "dry C4 note-off at 0.5 s; sustainBonusDb compares RMS in 0.70-0.95 s with the pedal "
            "held down (pedal-up at 1.0 s) against no pedal; busDiffRelative and busDiffDb compare "
            "the pedal-held mix with the same probe rendered with sympatheticLevel = 0 over 0.10-1.40 s"
        ),
        "rows": sustain_bus_rows,
    }

    output = clean_for_json(result)
    checks = output["selfChecks"]
    required_checks = (
        "syntheticRampWithinTolerance",
        "syntheticToneWithinTolerance",
        "syntheticDecayWithinTolerance",
        "syntheticImpulseWithinResolution",
    )
    failed = [name for name in required_checks if not checks.get(name)]
    if failed:
        raise SystemExit("Metric self-check failed: " + ", ".join(failed))
    stage_b = output["stageBChecks"]
    failed_stage_b = [name for name, row in stage_b.items() if not row.get("pass")]
    if failed_stage_b:
        raise SystemExit("Stage B check failed: " + ", ".join(failed_stage_b))
    stage_c = output["stageCChecks"]
    failed_stage_c = [name for name, row in stage_c.items() if not row.get("pass")]
    if failed_stage_c:
        raise SystemExit("Stage C check failed: " + ", ".join(failed_stage_c))
    if not output["repeatChecks"].get("pass"):
        failed_rows = [
            row
            for row in output["repeatChecks"]["rows"] + output["repeatChecks"]["extended"]["rows"]
            if not row.get("pass")
        ]
        for row in failed_rows:
            print(
                "Repeat fail:",
                row.get("presetIndex"),
                row.get("probeId"),
                row.get("lane"),
                "midi",
                row.get("midi"),
                "late",
                row.get("lateLevelSpreadDb"),
                "pairRms",
                row.get("pairwiseMaxRmsDiffDb"),
                "minVarResid",
                row.get("minResidualDb"),
                "maxVarResid",
                row.get("maxResidualDb"),
                "maxVarRms",
                row.get("maxRmsDiffDb"),
                "pairMinResid",
                row.get("pairwiseMinResidualDb"),
                "centroid",
                row.get("attackCentroidSpreadPct"),
            )
        raise SystemExit("Repeat variation check failed")
    if not output["soloChecks"].get("pass"):
        raise SystemExit("Solo preset check failed")
    if not output["sustainBusChecks"].get("pass"):
        raise SystemExit("Sustain pedal / shared bus check failed")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    # allow_nan=False makes strict JSON a hard requirement.
    text = json.dumps(output, indent=2, allow_nan=False) + "\n"
    out_path.write_text(text)
    print(f"Wrote {out_path}")
    print(
        "Self-checks: ramp",
        checks["syntheticRampWithinTolerance"],
        "tone",
        checks["syntheticToneWithinTolerance"],
        "decay",
        checks["syntheticDecayWithinTolerance"],
        "impulse",
        checks["syntheticImpulseWithinResolution"],
    )
    print(
        "Stage B checks: dynamics top end",
        stage_b["dynamicsTopEnd"]["pass"],
        "macro coverage",
        stage_b["macroCoverage"]["pass"],
        "preset identity",
        stage_b["presetIdentity"]["pass"],
    )
    print(
        "Stage C checks: dry stereo",
        stage_c["dryStereo"]["pass"],
        "spaces",
        stage_c["spaces"]["pass"],
        "tuning",
        stage_c["tuning"]["pass"],
        "levels",
        stage_c["levels"]["pass"],
        "rendered T60",
        stage_c["renderedT60"]["pass"],
    )
    print(
        "Repeat variation:",
        output["repeatChecks"]["pass"],
        "(base",
        output["repeatChecks"]["basePass"],
        "extended",
        output["repeatChecks"]["extendedPass"],
        ") Solo presets:",
        output["soloChecks"]["pass"],
    )
    print("Sustain/bus checks:", output["sustainBusChecks"]["pass"])
    return output


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dir", type=Path, default=Path("artifacts/prototype/preset_realism"))
    parser.add_argument("--out", type=Path, default=Path("artifacts/prototype/preset_realism_audit.json"))
    args = parser.parse_args()
    analyze_directory(args.dir, args.out)


if __name__ == "__main__":
    main()
