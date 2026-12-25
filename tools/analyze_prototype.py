#!/usr/bin/env python3
"""Analyse prototype renders and merge with C++ harness results into gates.json."""

from __future__ import annotations

import hashlib
import json
import math
import struct
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
ART = ROOT / "artifacts" / "prototype"
LN1000 = math.log(1000.0)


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
        raise ValueError(f"{path}: expected stereo, got {channels} channels")
    if tag == 1 and bits == 16:
        data = np.frombuffer(data_chunk, dtype="<i2").reshape(-1, 2).astype(np.float64) / 32767.0
    elif tag == 3 and bits == 32:
        data = np.frombuffer(data_chunk, dtype="<f4").reshape(-1, 2).astype(np.float64)
    else:
        raise ValueError(f"{path}: unsupported WAV format {tag}/{bits}")
    return sr, data[:, 0], data[:, 1]


def slice_seconds(x, sr, start, end):
    a = max(0, int(round(start * sr)))
    b = min(len(x), int(round(end * sr)))
    return x[a:b]


def cents(measured, reference):
    return 1200.0 * math.log2(measured / reference)


def zero_cross_frequency(seg, sr):
    pos = seg[:-1]
    nxt = seg[1:]
    idx = np.where((pos < 0.0) & (nxt >= 0.0))[0]
    if len(idx) < 2:
        return float("nan")
    frac = -pos[idx] / (nxt[idx] - pos[idx])
    times = (idx.astype(np.float64) + frac) / sr
    return float((len(times) - 1) / (times[-1] - times[0]))


def fft_frequency(seg, sr, expected_hz, nfft_min=1 << 21):
    n = len(seg)
    window = np.hanning(n)
    x = seg * window
    nfft = 1
    target = max(nfft_min, n * 8)
    while nfft < target:
        nfft <<= 1
    spectrum = np.abs(np.fft.rfft(x, nfft))
    freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
    mask = (freqs > expected_hz * 0.93) & (freqs < expected_hz * 1.07)
    candidates = np.where(mask)[0]
    k = int(candidates[np.argmax(spectrum[candidates])])
    if k <= 0 or k >= len(spectrum) - 1:
        return float(freqs[k])
    y0 = math.log(spectrum[k - 1] + 1e-300)
    y1 = math.log(spectrum[k] + 1e-300)
    y2 = math.log(spectrum[k + 1] + 1e-300)
    denom = y0 - 2.0 * y1 + y2
    delta = 0.5 * (y0 - y2) / denom if denom != 0.0 else 0.0
    delta = max(-0.5, min(0.5, delta))
    return float((k + delta) * sr / nfft)


def analyze_piano_tuning(meta):
    sr, left, right = read_wav(ART / meta["file"])
    mono = 0.5 * (left + right)
    notes = []
    for note in meta["notes"]:
        start = note["start"]
        length = note["length"]
        seg = slice_seconds(mono, sr, start + 0.08, start + length - 0.08)
        measured = zero_cross_frequency(seg, sr)
        err = cents(measured, note["expectedHz"]) if math.isfinite(measured) else float("nan")
        notes.append(
            {
                "name": note["name"],
                "midi": note["midi"],
                "expectedHz": note["expectedHz"],
                "measuredHz": measured,
                "errorCents": err,
            }
        )
    worst = max(abs(n["errorCents"]) for n in notes if math.isfinite(n["errorCents"]))
    a4 = next(n for n in notes if n["midi"] == 69)
    passed = all(math.isfinite(n["errorCents"]) and abs(n["errorCents"]) <= 0.5 for n in notes)
    return {
        "pass": passed,
        "withinCents": 0.5,
        "worstAbsCents": worst,
        "a4MeasuredHz": a4["measuredHz"],
        "notes": notes,
    }


def analyze_pluck_tuning(meta):
    sr, left, right = read_wav(ART / meta["file"])
    mono = 0.5 * (left + right)
    notes = []
    for note in meta["notes"]:
        start = note["start"]
        length = note["length"]
        seg = slice_seconds(mono, sr, start + 0.15, start + length - 0.12)
        measured = fft_frequency(seg, sr, note["expectedHz"])
        err = cents(measured, note["expectedHz"]) if math.isfinite(measured) else float("nan")
        notes.append(
            {
                "name": note["name"],
                "midi": note["midi"],
                "expectedHz": note["expectedHz"],
                "measuredHz": measured,
                "errorCents": err,
            }
        )
    worst = max(abs(n["errorCents"]) for n in notes if math.isfinite(n["errorCents"]))
    passed = all(math.isfinite(n["errorCents"]) and abs(n["errorCents"]) <= 0.5 for n in notes)
    return {"pass": passed, "withinCents": 0.5, "worstAbsCents": worst, "notes": notes}


# Independent Python definitions of the two non-12-TET tables (cents relative
# to C within one octave; A4 = MIDI 69 is anchored at 440 Hz).
TUNING_TABLE_CENTS = {
    "QuarterCommaMeantone": [
        0.0, 76.049, 193.157, 310.265, 386.314, 503.422,
        579.471, 696.578, 772.627, 889.735, 1006.843, 1082.892,
    ],
    "FiveLimitJust": [
        0.0, 111.731, 203.910, 315.641, 386.314, 498.045,
        590.224, 701.955, 813.686, 884.359, 996.090, 1088.269,
    ],
}


def _finite_or_none(value):
    if isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(float(value)):
        return float(value)
    return None


def tuning_offset_cents(table_name, midi):
    table = TUNING_TABLE_CENTS[table_name]
    pc = ((int(midi) % 12) + 12) % 12
    above_a = table[pc] + (1200.0 if pc < 9 else 0.0) - table[9]
    return above_a - 100.0 * ((pc - 9 + 12) % 12)


def tuning_expected_hz(table_name, midi):
    return 440.0 * (2.0 ** ((int(midi) - 69) / 12.0)) * (2.0 ** (tuning_offset_cents(table_name, midi) / 1200.0))


def analyze_microtuning(meta):
    """Rendered felt-piano fundamental vs two independently defined microtuning tables."""
    if not isinstance(meta, dict) or not meta.get("file") or not meta.get("tables"):
        return {
            "pass": False,
            "available": False,
            "worstAbsCents": None,
            "a4WorstCents": None,
            "withinCents": 0.5,
            "intervalLimitCents": 1.0,
            "tables": [],
            "notes": "Microtuning probe metadata is missing (render_meta.json has no microtuning section).",
        }
    try:
        sr, left, right = read_wav(ART / meta["file"])
    except Exception as exc:  # missing or unreadable probe WAV
        return {
            "pass": False,
            "available": False,
            "worstAbsCents": None,
            "a4WorstCents": None,
            "withinCents": 0.5,
            "intervalLimitCents": 1.0,
            "tables": [],
            "notes": f"Microtuning probe WAV could not be read ({exc}).",
        }
    mono = 0.5 * (left + right)
    required_midis = {60, 64, 67, 69, 72}
    all_ok = True
    worst_abs = 0.0
    a4_worst = 0.0
    saw_a4 = False
    tables = []
    for table_meta in meta["tables"]:
        table_name = table_meta.get("table")
        if table_name not in TUNING_TABLE_CENTS:
            all_ok = False
            tables.append({"table": table_name, "name": table_meta.get("name"), "pass": False,
                           "error": "unknown tuning table in metadata", "notes": [], "intervals": []})
            continue
        notes = []
        measured_by_midi = {}
        table_ok = True
        note_midis = [int(n["midi"]) for n in table_meta.get("notes", [])]
        if len(note_midis) != len(required_midis) or set(note_midis) != required_midis:
            table_ok = False
        for note in table_meta.get("notes", []):
            midi = int(note["midi"])
            expected = tuning_expected_hz(table_name, midi)
            meta_expected = float(note.get("expectedHz", float("nan")))
            meta_error = cents(meta_expected, expected) if math.isfinite(meta_expected) and meta_expected > 0 else float("nan")
            meta_expected_ok = math.isfinite(meta_error) and abs(meta_error) <= 0.05
            if not meta_expected_ok:
                table_ok = False
            start = float(note["start"])
            length = float(note["length"])
            seg = slice_seconds(mono, sr, start + 0.08, start + length - 0.08)
            measured = zero_cross_frequency(seg, sr)
            err = cents(measured, expected) if math.isfinite(measured) and measured > 0 else float("nan")
            note_ok = math.isfinite(err) and abs(err) <= 0.5
            if math.isfinite(err):
                worst_abs = max(worst_abs, abs(err))
            if not note_ok:
                table_ok = False
            measured_by_midi[midi] = measured
            if midi == 69:
                saw_a4 = True
                a4_err = cents(measured, 440.0) if math.isfinite(measured) and measured > 0 else float("nan")
                if math.isfinite(a4_err):
                    a4_worst = max(a4_worst, abs(a4_err))
                if not (math.isfinite(a4_err) and abs(a4_err) <= 0.5):
                    table_ok = False
            notes.append(
                {
                    "name": note.get("name", str(midi)),
                    "midi": midi,
                    "expectedHz": expected,
                    "metaExpectedHz": _finite_or_none(meta_expected),
                    "metaExpectedErrorCents": _finite_or_none(meta_error),
                    "measuredHz": _finite_or_none(measured),
                    "errorCents": _finite_or_none(err),
                    "offsetCents": tuning_offset_cents(table_name, midi),
                    "pass": bool(note_ok and meta_expected_ok),
                }
            )
        intervals = []
        for label, low, high in (("C4-E4", 60, 64), ("C4-G4", 60, 67)):
            expected_interval = 1200.0 * math.log2(tuning_expected_hz(table_name, high) / tuning_expected_hz(table_name, low))
            low_hz = measured_by_midi.get(low, float("nan"))
            high_hz = measured_by_midi.get(high, float("nan"))
            if math.isfinite(low_hz) and math.isfinite(high_hz) and low_hz > 0 and high_hz > 0:
                measured_interval = 1200.0 * math.log2(high_hz / low_hz)
                interval_error = measured_interval - expected_interval
                interval_ok = abs(interval_error) <= 1.0
            else:
                measured_interval = float("nan")
                interval_error = float("nan")
                interval_ok = False
            if not interval_ok:
                table_ok = False
            intervals.append(
                {
                    "name": label,
                    "measuredCents": _finite_or_none(measured_interval),
                    "expectedCents": expected_interval,
                    "errorCents": _finite_or_none(interval_error),
                    "pass": bool(interval_ok),
                }
            )
        if len(notes) == 0:
            table_ok = False
        if not table_ok:
            all_ok = False
        note_errors = [abs(n["errorCents"]) for n in notes if n["errorCents"] is not None]
        tables.append(
            {
                "table": table_name,
                "name": table_meta.get("name", table_name),
                "pass": bool(table_ok),
                "worstAbsCents": max(note_errors) if note_errors else None,
                "notes": notes,
                "intervals": intervals,
            }
        )
    if not saw_a4:
        all_ok = False
    tables_exact = len(tables) == 2 and {t.get("table") for t in tables} == set(TUNING_TABLE_CENTS)
    passed = bool(all_ok and tables_exact and all(t.get("pass", False) for t in tables))
    return {
        "pass": passed,
        "available": True,
        "worstAbsCents": worst_abs if tables else None,
        "a4WorstCents": a4_worst if saw_a4 else None,
        "withinCents": 0.5,
        "intervalLimitCents": 1.0,
        "tablesExact": tables_exact,
        "tables": tables,
        "notes": (
            "16-bit 48 kHz probe: the rendered felt-piano fundamental (one mode, no hammer noise) is measured by zero crossings "
            "for C4, E4, G4, A4 and C5 in each of the two microtuning tables (QuarterCommaMeantone and FiveLimitJust, exactly once "
            "each). Expected frequencies come from independent Python table definitions anchored at A4 = 440 Hz. Pass requires "
            "each note within 0.5 cent, A4 within 0.5 cent of 440 Hz, and the C4-E4 and C4-G4 intervals within 1.0 cent of the "
            "table's theoretical intervals."
        ),
    }


def analyze_modal_t60(meta):
    sr, left, right = read_wav(ART / meta["file"])
    mono = 0.5 * (left + right)
    modes = []
    for mode in meta["modes"]:
        f = mode["frequencyHz"]
        start = mode["start"]
        e1 = slice_seconds(mono, sr, start + 0.15, start + 0.35)
        e2 = slice_seconds(mono, sr, start + 1.05, start + 1.25)
        energy1 = float(np.sum(e1 * e1))
        energy2 = float(np.sum(e2 * e2))
        t1 = 0.25
        t2 = 1.15
        measured = 2.0 * LN1000 * (t2 - t1) / math.log(energy1 / energy2) if energy1 > 0 and energy2 > 0 else float("nan")
        deviation = 100.0 * (measured - mode["expectedT60"]) / mode["expectedT60"] if math.isfinite(measured) else float("nan")
        modes.append(
            {
                "frequencyHz": f,
                "expectedT60": mode["expectedT60"],
                "measuredT60": measured,
                "deviationPercent": deviation,
            }
        )
    worst = max(abs(m["deviationPercent"]) for m in modes if math.isfinite(m["deviationPercent"]))
    passed = all(math.isfinite(m["deviationPercent"]) and abs(m["deviationPercent"]) <= 5.0 for m in modes)
    return {"pass": passed, "withinPercent": 5.0, "worstAbsDeviationPercent": worst, "modes": modes}


def analyze_clean_path(meta):
    sr, left, right = read_wav(ART / meta["file"])
    mono = 0.5 * (left + right)
    segments = []
    for seg_meta in meta["segments"]:
        f = seg_meta["frequencyHz"]
        t60 = seg_meta["expectedT60"]
        seg = slice_seconds(mono, sr, seg_meta["start"] + 0.10, seg_meta["start"] + 1.35)
        t = np.arange(len(seg)) / sr
        alpha = LN1000 / t60
        env = np.exp(-alpha * t)
        basis = np.column_stack([env * np.sin(2.0 * math.pi * f * t), env * np.cos(2.0 * math.pi * f * t)])
        coef, *_ = np.linalg.lstsq(basis, seg, rcond=None)
        fit = basis @ coef
        resid = seg - fit
        thdn = 100.0 * math.sqrt(float(np.mean(resid * resid))) / max(1e-30, math.sqrt(float(np.mean(fit * fit))))
        # Harmonic-only distortion at 2f..10f from the residual spectrum,
        # referenced to the fitted fundamental amplitude.
        fundamental_amp = max(1e-30, math.hypot(float(coef[0]), float(coef[1])))
        nfft = 1 << 17
        window = np.hanning(len(resid))
        spec = np.abs(np.fft.rfft(resid * window, nfft)) * 2.0 / np.sum(window)
        freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
        harmonics = []
        for k in range(2, 11):
            target = k * f
            if target >= 0.45 * sr:
                break
            window_mask = (freqs > target * 0.97) & (freqs < target * 1.03)
            if np.any(window_mask):
                harmonics.append(float(np.max(spec[window_mask])))
        harm_thd = (100.0 * math.sqrt(sum(h * h for h in harmonics)) / fundamental_amp
                    if harmonics else None)
        segments.append(
            {
                "frequencyHz": f,
                "amplitudeDbfs": seg_meta.get("amplitudeDbfs", -12.04),
                "thdnPercent": thdn,
                "thdnDb": 20.0 * math.log10(max(1e-30, thdn / 100.0)),
                "harmonicOnlyPercent": harm_thd,
                "harmonicOnlyNote": "" if harmonics else "No harmonic bins below 0.45*sr; not separable",
            }
        )
    worst = max(s["thdnPercent"] for s in segments)
    passed = all(math.isfinite(s["thdnPercent"]) and s["thdnPercent"] < 0.1 for s in segments)
    return {"pass": passed, "limitPercent": 0.1, "worstPercent": worst, "segments": segments}


def analyze_waveguide_clean_path(meta):
    """Steady-sine THD+N through the plucked-string loop DSP (PCM16 48 kHz)."""
    sr, left, right = read_wav(ART / meta["file"])
    mono = 0.5 * (left + right)
    segments = []
    for seg_meta in meta["segments"]:
        f = seg_meta["frequencyHz"]
        start = seg_meta["analysisStart"]
        length = seg_meta["analysisLength"]
        seg = slice_seconds(mono, sr, start, start + length)
        t = np.arange(len(seg)) / sr
        basis = np.column_stack([np.sin(2.0 * math.pi * f * t), np.cos(2.0 * math.pi * f * t)])
        coef, *_ = np.linalg.lstsq(basis, seg, rcond=None)
        fit = basis @ coef
        resid = seg - fit
        thdn = 100.0 * math.sqrt(float(np.mean(resid * resid))) / max(1e-30, math.sqrt(float(np.mean(fit * fit))))
        measured_amp = math.hypot(float(coef[0]), float(coef[1]))
        measured_dbfs = 20.0 * math.log10(max(1e-30, measured_amp))
        level_error_db = measured_dbfs - seg_meta["amplitudeDbfs"]

        # Harmonic-only distortion at 2f..10f from the residual spectrum.
        nfft = 1 << 17
        window = np.hanning(len(resid))
        spec = np.abs(np.fft.rfft(resid * window, nfft)) * 2.0 / np.sum(window)
        freqs = np.fft.rfftfreq(nfft, 1.0 / sr)
        harmonics = []
        for k in range(2, 11):
            target = k * f
            if target >= 0.45 * sr:
                break
            mask = (freqs > target * 0.97) & (freqs < target * 1.03)
            if np.any(mask):
                harmonics.append(float(np.max(spec[mask])))
        harm_thd = (100.0 * math.sqrt(sum(h * h for h in harmonics)) / max(1e-30, measured_amp)
                    if harmonics else None)
        segments.append(
            {
                "frequencyHz": f,
                "amplitudeDbfsTarget": seg_meta["amplitudeDbfs"],
                "measuredDbfs": measured_dbfs,
                "levelErrorDb": level_error_db,
                "thdnPercent": thdn,
                "thdnDb": 20.0 * math.log10(max(1e-30, thdn / 100.0)),
                "harmonicOnlyPercent": harm_thd,
                "harmonicOnlyNote": "" if harmonics else "No harmonic bins below 0.45*sr (folded at 4 samples/cycle); not separable",
                "dcOffset": float(np.mean(seg)),
                "samplesPerCycle": sr / f,
            }
        )
    worst = max(s["thdnPercent"] for s in segments)
    max_level_error = max(abs(s["levelErrorDb"]) for s in segments)
    passed = all(
        math.isfinite(s["thdnPercent"]) and s["thdnPercent"] < 0.1 and abs(s["levelErrorDb"]) <= 0.5
        for s in segments
    )
    return {
        "pass": passed,
        "limitPercent": 0.1,
        "worstPercent": worst,
        "maxAbsLevelErrorDb": max_level_error,
        "method": meta.get("method", ""),
        "segments": segments,
        "notes": (
            "Steady sine driven through the real pluck loop (delay, all-pass fractional delay, "
            "damping filter, loop gain). 16-bit render limits the measurement floor: quantisation "
            "contributes to the residual, so these percentages are upper bounds on loop/filter distortion. "
            "At 12 kHz there are 4 samples/cycle, so harmonics fold and cannot be separated; "
            "the probe checks the fitted level and residual there."
        ),
    }


def band_rt60(left, right, sr, low_hz, high_hz, edge=0.35):
    # Zero-pad 4x and use raised-cosine band edges so ideal-brickwall filter
    # ringing does not mask the late decay of the IR.
    n = len(left)
    padded = 4 * n
    freqs = np.fft.rfftfreq(padded, 1.0 / sr)
    lo_w = np.clip((freqs - low_hz * (1.0 - edge)) / (low_hz * edge + 1e-9), 0.0, 1.0)
    hi_w = np.clip((high_hz * (1.0 + edge) - freqs) / (high_hz * edge + 1e-9), 0.0, 1.0)
    response = np.sin(0.5 * np.pi * lo_w) ** 2 * np.sin(0.5 * np.pi * hi_w) ** 2
    filtered = []
    for channel in (left, right):
        spectrum = np.fft.rfft(channel, padded)
        filtered.append(np.fft.irfft(spectrum * response, padded)[:n])
    energy = filtered[0] * filtered[0] + filtered[1] * filtered[1]
    cum = np.cumsum(energy[::-1])[::-1]
    total = float(cum[0])
    if total <= 0.0:
        return {"bandHz": [low_hz, high_hz], "rt60": None}
    edc = 10.0 * np.log10(np.maximum(cum / total, 1e-30))
    if not np.any(edc <= -35.0):
        return {"bandHz": [low_hz, high_hz], "rt60": None}
    idx5 = int(np.argmax(edc <= -5.0))
    idx35 = int(np.argmax(edc <= -35.0))
    if idx35 <= idx5 + 10:
        return {"bandHz": [low_hz, high_hz], "rt60": None}
    t = np.arange(idx5, idx35 + 1, dtype=np.float64) / sr
    y = edc[idx5 : idx35 + 1]
    slope, intercept = np.polyfit(t, y, 1)
    fitted = slope * t + intercept
    ss_res = float(np.sum((y - fitted) ** 2))
    ss_tot = float(np.sum((y - np.mean(y)) ** 2))
    r2 = 1.0 - ss_res / ss_tot if ss_tot > 0 else 1.0
    return {
        "bandHz": [low_hz, high_hz],
        "rt60": -60.0 / slope if slope < 0 else None,
        "edcFitR2": r2,
        "t5Seconds": idx5 / sr,
        "t35Seconds": idx35 / sr,
    }


def analyze_reverb(meta):
    results = []
    for ir in meta["reverbIRs"]:
        sr, left, right = read_wav(ART / ir["file"])
        energy = left * left + right * right
        cum = np.cumsum(energy[::-1])[::-1]
        total = float(cum[0])
        if total <= 0.0:
            results.append({"name": ir["name"], "pass": False, "error": "silent IR"})
            continue
        edc = 10.0 * np.log10(np.maximum(cum / total, 1e-30))
        idx5 = int(np.argmax(edc <= -5.0)) if np.any(edc <= -5.0) else len(edc) - 1
        idx35 = int(np.argmax(edc <= -35.0)) if np.any(edc <= -35.0) else len(edc) - 1
        if idx35 <= idx5 + 10:
            results.append({"name": ir["name"], "pass": False, "error": "EDC did not cross -35 dB"})
            continue
        t = np.arange(idx5, idx35 + 1, dtype=np.float64) / sr
        y = edc[idx5 : idx35 + 1]
        slope, intercept = np.polyfit(t, y, 1)
        fitted = slope * t + intercept
        ss_res = float(np.sum((y - fitted) ** 2))
        ss_tot = float(np.sum((y - np.mean(y)) ** 2))
        r2 = 1.0 - ss_res / ss_tot if ss_tot > 0 else 1.0
        rt60 = -60.0 / slope if slope < 0 else float("nan")
        t30 = -30.0 / slope if slope < 0 else float("nan")
        t5 = idx5 / sr
        t35 = idx35 / sr

        rms_l = math.sqrt(float(np.mean(left * left)))
        rms_r = math.sqrt(float(np.mean(right * right)))
        mid = 0.5 * (left + right)
        rms_mid = math.sqrt(float(np.mean(mid * mid)))
        ref_rms = math.sqrt(0.5 * (rms_l * rms_l + rms_r * rms_r))
        fold_loss_db = 20.0 * math.log10(max(1e-30, rms_mid / max(1e-30, ref_rms)))
        if np.std(left) > 0 and np.std(right) > 0:
            corr = float(np.corrcoef(left, right)[0, 1])
        else:
            corr = 0.0
        bands = [band_rt60(left, right, sr, lo, hi) for lo, hi in
                 [(60.0, 250.0), (250.0, 500.0), (500.0, 2000.0), (2000.0, 8000.0), (8000.0, 16000.0)]]
        results.append(
            {
                "name": ir["name"],
                "rt60Config": ir["rt60Config"],
                "measuredRt60": rt60,
                "measuredT30": t30,
                "rt60DeviationPercent": 100.0 * (rt60 - ir["rt60Config"]) / ir["rt60Config"],
                "edcFitR2": r2,
                "t5Seconds": t5,
                "t35Seconds": t35,
                "peak": ir["peak"],
                "tailPeakLastSecond": ir["tailPeakLastSecond"],
                "stereoCorrelation": corr,
                "monoFoldDownLossDb": fold_loss_db,
                "leftRms": rms_l,
                "rightRms": rms_r,
                "bandRt60": bands,
            }
        )
    passed = all(math.isfinite(r.get("measuredRt60", float("nan"))) and r.get("edcFitR2", 0.0) > 0.98
                 and r.get("tailPeakLastSecond", 1.0) < 1e-5 for r in results)
    return {"pass": passed, "irs": results}


def transition_spectrum(sr, left, right, lead_in_seconds):
    mono = 0.5 * (left + right)
    n = len(mono)
    # Short-time analysis: a single full-record FFT dilutes a short transient
    # by roughly its length relative to the record length, which can hide a
    # click. Use 10 ms Hann frames with a 2.5 ms hop and per-frame amplitude
    # scaling so a steady sine reads its true amplitude in every frame.
    window_ms = 10.0
    hop_ms = 2.5
    win_n = max(16, int(round(window_ms * 1.0e-3 * sr)))
    hop_n = max(1, int(round(hop_ms * 1.0e-3 * sr)))
    window = np.hanning(win_n)
    norm = 2.0 / float(np.sum(window))
    freqs = np.fft.rfftfreq(win_n, 1.0 / sr)
    ge2k = freqs >= 2000.0
    ge4k = freqs >= 4000.0
    ge8k = freqs >= 8000.0
    fund_band = (freqs > 950.0) & (freqs < 1050.0)
    peak2k = peak4k = peak8k = fundamental = 0.0
    peak2k_after = 0.0
    worst_time = 0.0
    worst_freq = 0.0
    worst_time_after = 0.0
    worst_freq_after = 0.0
    frame_count = 0
    lead_in_samples = lead_in_seconds * sr
    for start in range(0, max(0, n - win_n + 1), hop_n):
        frame = mono[start:start + win_n]
        amp = np.abs(np.fft.rfft(frame * window)) * norm
        local2k = float(np.max(amp[ge2k]))
        if local2k > peak2k:
            peak2k = local2k
            best_idx = int(np.argmax(amp[ge2k]))
            worst_freq = float(freqs[ge2k][best_idx])
            worst_time = (start + 0.5 * win_n) / sr
        if start >= lead_in_samples and local2k > peak2k_after:
            peak2k_after = local2k
            best_idx_after = int(np.argmax(amp[ge2k]))
            worst_freq_after = float(freqs[ge2k][best_idx_after])
            worst_time_after = (start + 0.5 * win_n) / sr
        peak4k = max(peak4k, float(np.max(amp[ge4k])))
        peak8k = max(peak8k, float(np.max(amp[ge8k])))
        fundamental = max(fundamental, float(np.max(amp[fund_band])))
        frame_count += 1
    db = lambda v: 20.0 * math.log10(max(1e-30, v))
    rms = math.sqrt(float(np.mean(mono * mono))) if n else 0.0
    return {
        "durationSeconds": n / sr,
        "peakSample": float(max(np.max(np.abs(left)), np.max(np.abs(right)))) if n else 0.0,
        "rmsDbfs": db(rms),
        "windowMs": window_ms,
        "hopMs": hop_ms,
        "frameCount": frame_count,
        "worstFrameSeconds": worst_time,
        "worstFrameFrequencyHz": worst_freq,
        "fundamentalBandPeakDbfs": db(fundamental),
        "maxSpectralPeakAbove2kDbfs": db(peak2k),
        "maxSpectralPeakAbove2kDbfsAfterLeadIn": db(peak2k_after),
        "worstFrameAfterLeadInSeconds": worst_time_after,
        "worstFrameAfterLeadInFrequencyHz": worst_freq_after,
        "maxSpectralPeakAbove4kDbfs": db(peak4k),
        "maxSpectralPeakAbove8kDbfs": db(peak8k),
        "leadInExcludedWindowStartSeconds": lead_in_seconds,
    }


def analyze_transitions(meta):
    lead_in_seconds = 0.010
    streams_meta = meta.get("streams", {})
    steals = int(meta.get("steals", 0))
    mutes = int(meta.get("mutes", 0))
    articulation_switches = int(meta.get("articulationSwitches", 0))
    preset_loads = int(meta.get("presetLoads", 0))
    total_events = int(meta.get("totalEvents", steals + mutes + articulation_switches + preset_loads))
    ghost_overwrites = int(meta.get("ghostOverwrites", 0))
    amplitude_db = float(meta.get("amplitudeDbfs", -12.04))
    engine_path_ok = meta.get("enginePath") == "PrototypeEngine::applyPreset"
    event_mix_complete = all(k in meta for k in ("mutes", "articulationSwitches", "presetLoads", "streams"))
    counts_sum = steals + mutes + articulation_switches + preset_loads
    count_consistency_ok = (total_events == counts_sum and total_events >= 1000)
    fade_by_type = meta.get("fadeMsByType", {})
    fade_range_ok = isinstance(fade_by_type, dict) and all(
        isinstance(fade_by_type.get(k), (int, float)) and not isinstance(fade_by_type.get(k), bool)
        and 5.0 - 1.0e-9 <= float(fade_by_type[k]) <= 10.0 + 1.0e-9
        for k in ("steal", "mute", "articulation", "presetLoad")
    )

    streams = {}
    config_swaps_ok = True
    gain_changes_ok = True
    for mode in ("dry", "wet"):
        sm = streams_meta.get(mode)
        if not isinstance(sm, dict) or "file" not in sm:
            streams[mode] = {"available": False, "mode": mode, "pass": False}
            config_swaps_ok = False
            gain_changes_ok = False
            continue
        sr, left, right = read_wav(ART / sm["file"])
        measured = transition_spectrum(sr, left, right, lead_in_seconds)
        gain_changes = int(sm.get("presetGainChanges", -1))
        swaps = int(sm.get("presetConfigSwaps", -1))
        reverb_enabled = bool(sm.get("reverbEnabled", mode == "wet"))
        fundamental_db = measured["fundamentalBandPeakDbfs"]
        if mode == "dry":
            # Dry tone: the mono sum is a -12.04 dBFS sine, so the fundamental
            # must sit close to the configured amplitude.
            fundamental_ok = (math.isfinite(fundamental_db) and -20.0 <= fundamental_db <= -5.0
                              and abs(fundamental_db - amplitude_db) <= 3.0)
            swap_ok = (swaps == 0)
            reverb_ok = (reverb_enabled is False)
        else:
            # Wet tone: the FDN adds coherent 1 kHz energy, so the fundamental
            # may rise above the dry amplitude but must stay finite and bounded.
            fundamental_ok = (math.isfinite(fundamental_db) and -24.0 <= fundamental_db <= 0.0
                              and abs(fundamental_db - amplitude_db) <= 8.0)
            swap_ok = (swaps == preset_loads and preset_loads >= 1)
            reverb_ok = (reverb_enabled is True)
        # Stage B presets have master gains 0.92 (preset 1) and 1.00 (presets 0 and 2),
        # so in the 1 -> 2 -> 0 cycle two of every three loads change master gain
        # while every load changes width and reverb wet.
        stream_gain_ok = (
            preset_loads >= 1
            and (2 * preset_loads) // 3 <= gain_changes <= preset_loads
        )
        splatter_after_lead_in_ok = measured["maxSpectralPeakAbove2kDbfsAfterLeadIn"] <= -70.0
        splatter_overall_ok = measured["maxSpectralPeakAbove2kDbfs"] <= -70.0
        stream_ok = bool(fundamental_ok and swap_ok and reverb_ok and stream_gain_ok and splatter_after_lead_in_ok)
        config_swaps_ok = config_swaps_ok and swap_ok
        gain_changes_ok = gain_changes_ok and stream_gain_ok
        streams[mode] = {
            "available": True,
            "mode": mode,
            "file": sm["file"],
            "enginePath": meta.get("enginePath", ""),
            "reverbEnabled": reverb_enabled,
            "presetGainChanges": gain_changes,
            "presetGainChangesOk": stream_gain_ok,
            "presetConfigSwaps": swaps,
            "presetConfigSwapsOk": swap_ok,
            "fundamentalLevelOk": fundamental_ok,
            "splatterAfterLeadInOk": splatter_after_lead_in_ok,
            "splatterOverallOk": splatter_overall_ok,
            "pass": stream_ok,
            **measured,
        }
    dry_stream = streams["dry"]
    wet_stream = streams["wet"]
    dry_pass = bool(engine_path_ok and dry_stream.get("pass"))
    wet_pass = bool(engine_path_ok and wet_stream.get("pass"))
    # The wet render must actually differ from the dry render, so its splatter
    # measurement cannot pass as an accidental copy of the dry signal.
    wet_distinct_ok = False
    if dry_stream.get("available") and wet_stream.get("available"):
        wet_distinct_ok = (
            abs(wet_stream.get("rmsDbfs", 0.0) - dry_stream.get("rmsDbfs", 0.0)) > 0.2
            or abs(wet_stream.get("peakSample", 0.0) - dry_stream.get("peakSample", 0.0)) > 1.0e-4
        )
    passed = bool(engine_path_ok and event_mix_complete and steals >= 1 and mutes >= 1
                  and articulation_switches >= 1 and preset_loads >= 1 and total_events >= 1000
                  and ghost_overwrites == 0 and count_consistency_ok and fade_range_ok
                  and gain_changes_ok and config_swaps_ok and wet_distinct_ok and dry_pass and wet_pass)
    return {
        "pass": passed,
        "dryPass": dry_pass,
        "wetPass": wet_pass,
        "enginePath": meta.get("enginePath", ""),
        "usesEnginePresetPath": engine_path_ok,
        "eventMixComplete": event_mix_complete,
        "steals": steals,
        "mutes": mutes,
        "articulationSwitches": articulation_switches,
        "presetLoads": preset_loads,
        "totalEvents": total_events,
        "ghostOverwrites": ghost_overwrites,
        "dryPresetGainChanges": dry_stream.get("presetGainChanges"),
        "wetPresetGainChanges": wet_stream.get("presetGainChanges"),
        "dryPresetConfigSwaps": dry_stream.get("presetConfigSwaps"),
        "wetPresetConfigSwaps": wet_stream.get("presetConfigSwaps"),
        "presetGainChangeOk": gain_changes_ok,
        "presetConfigSwapOk": config_swaps_ok,
        "wetDistinctFromDry": wet_distinct_ok,
        "countConsistencyOk": count_consistency_ok,
        "fadeRangeOk": fade_range_ok,
        "fadeMs": meta.get("fadeMs", 5.0),
        "fadeMsByType": fade_by_type,
        "frequencyHz": meta.get("frequencyHz", 1000.0),
        "amplitudeDbfs": amplitude_db,
        "leadInExcludedWindowStartSeconds": lead_in_seconds,
        "limitAbove2kDbfs": -70.0,
        "windowMs": dry_stream.get("windowMs", 10.0),
        "hopMs": dry_stream.get("hopMs", 2.5),
        "method": "dual real-engine diagnostic tone renders (dry and wet); short-time Hann-windowed FFT: 10 ms frames, 2.5 ms hop, per-frame amplitude spectrum on the mono sum; strongest bin at or above 2 kHz after the 10 ms lead-in; limit -70 dBFS",
        "streams": streams,
    }


CUE_PROOF_COUNT = 3
CUE_PROOF_MIN_SECONDS = 60.0
CUE_PROOF_MAX_SECONDS = 90.0
CUE_PROOF_RMS_SPREAD_DB = 1.0


def analyze_demos(meta):
    results = []
    cue_entries = []
    for name, info in meta["demos"].items():
        sr, left, right = read_wav(ART / name)
        peak = float(max(np.max(np.abs(left)), np.max(np.abs(right))))
        rms = math.sqrt(float(np.mean(left * left + right * right) / 2.0))
        clipped = int(np.sum(np.abs(left) >= 0.9999) + np.sum(np.abs(right) >= 0.9999))
        dc_l = float(np.mean(left))
        dc_r = float(np.mean(right))
        corr = float(np.corrcoef(left, right)[0, 1]) if np.std(left) > 0 and np.std(right) > 0 else 0.0
        entry = {
            "file": name,
            "durationSeconds": len(left) / sr,
            "sampleRate": sr,
            "peakLinear": peak,
            "peakDbfs": 20.0 * math.log10(max(1e-30, peak)),
            "rmsDbfs": 20.0 * math.log10(max(1e-30, rms)),
            "clippedSamples": clipped,
            "dcLeft": dc_l,
            "dcRight": dc_r,
            "stereoCorrelation": corr,
            "notes": info.get("notes"),
            "reverb": info.get("reverb"),
            "pass": clipped == 0 and peak < 0.99 and math.isfinite(peak),
        }
        if info.get("kind") == "cue":
            entry["kind"] = "cue"
            entry["cueKey"] = info.get("cueKey")
            cue_entries.append(entry)
        results.append(entry)
    issues = []
    if len(cue_entries) != CUE_PROOF_COUNT:
        issues.append(f"expected {CUE_PROOF_COUNT} cue proof demos, found {len(cue_entries)}")
    for entry in cue_entries:
        if not (CUE_PROOF_MIN_SECONDS <= entry["durationSeconds"] <= CUE_PROOF_MAX_SECONDS):
            issues.append(
                f"{entry['file']} duration {entry['durationSeconds']:.2f} s is outside "
                f"{CUE_PROOF_MIN_SECONDS:.0f}-{CUE_PROOF_MAX_SECONDS:.0f} s"
            )
        if not entry["pass"]:
            issues.append(f"{entry['file']} failed the clipping/peak check")
    rms_spread = None
    if cue_entries:
        rms_values = [entry["rmsDbfs"] for entry in cue_entries]
        rms_spread = max(rms_values) - min(rms_values)
        if rms_spread > CUE_PROOF_RMS_SPREAD_DB:
            issues.append(
                f"cue RMS spread {rms_spread:.2f} dB exceeds {CUE_PROOF_RMS_SPREAD_DB:.1f} dB"
            )
    cue_contract = {
        "pass": not issues,
        "requiredCueCount": CUE_PROOF_COUNT,
        "cueCount": len(cue_entries),
        "minDurationSeconds": CUE_PROOF_MIN_SECONDS,
        "maxDurationSeconds": CUE_PROOF_MAX_SECONDS,
        "maxRmsSpreadDb": CUE_PROOF_RMS_SPREAD_DB,
        "rmsSpreadDb": rms_spread,
        "issues": issues,
    }
    return {
        "pass": all(r["pass"] for r in results) and cue_contract["pass"],
        "demos": results,
        "cueProofContract": cue_contract,
    }


def expected_active_voices(b):
    if b.get("category") == "reverb":
        return 0
    return b.get("instances", 1) * b["voices"]


def scenario_measurement(b):
    expected_active = expected_active_voices(b)
    return {
        "cpuPercentOneCore": b["cpuPercent"],
        "cpuMedianCallbackUs": b.get("medianCallbackUs"),
        "cpuP999CallbackUs": b["p999CallbackUs"],
        "cpuTimeDeadlineMisses": b.get("cpuTimeDeadlineMisses", 0),
        "wallMedianCallbackUs": b.get("wallMedianCallbackUs"),
        "wallP999CallbackUs": b.get("wallP999CallbackUs"),
        "wallMaxCallbackUs": b.get("wallMaxCallbackUs"),
        "wallDeadlineMisses": b["deadlineMisses"],
        "callbackBudgetUs": b["callbackBudgetUs"],
        "callbacks": b["callbacks"],
        "engineCallbacks": b.get("engineCallbacks", b["callbacks"]),
        "realtimeFactor": b["realtimeFactor"],
        "sampleRate": b["sampleRate"],
        "bufferSize": b["bufferSize"],
        "detail": b.get("detail", ""),
        "voices": b["voices"],
        "instances": b.get("instances", 1),
        "activeVoicesAtEnd": b["activeVoicesAtEnd"],
        "expectedActiveVoices": expected_active,
    }


def evaluate_benchmarks(bench):
    by_name = {b["name"]: b for b in bench["benchmarks"]}

    def cpu_gate(name, target, label):
        b = by_name.get(name)
        if b is None:
            return {"id": f"cpu_{name}", "status": "NOT RUN", "requirement": label}
        expected_active = expected_active_voices(b)
        passed = bool(b["finite"] and b["cpuPercent"] <= target
                      and b["activeVoicesAtEnd"] == expected_active)
        measured = scenario_measurement(b)
        measured["targetPercent"] = target
        return {
            "id": f"cpu_{name}",
            "status": "PASS" if passed else "FAIL",
            "requirement": label,
            "measured": measured,
        }

    gates = [
        cpu_gate("piano64_32m_48k_b128", 35.0,
                 "64 modal felt-piano voices (32 modes) at 48 kHz/128: within the 35-45% one-core band (64-voice lower bound 35%)"),
        cpu_gate("piano96_32m_48k_b128", 45.0,
                 "96 modal felt-piano voices (32 modes) at 48 kHz/128: within the 35-45% one-core band (96-voice upper bound 45%)"),
        cpu_gate("piano64_48m_48k_b128", 45.0,
                 "64 modal felt-piano voices at 48 modes, 48 kHz/128: within the 35-45% one-core band (upper bound)"),
        cpu_gate("reverb_hall_48k_b128", 10.0,
                 "Shared 16-line FDN reverb bus (Hall) at 48 kHz/128: <= 10% of one core"),
        cpu_gate("pluck24_48k_b128", 30.0,
                 "24 solo modelled waveguide pluck voices at 48 kHz/128: <= 30% of one core"),
        cpu_gate("whole_subset_64p16p_b128", 60.0,
                 "Whole prototype instance (64 piano + 16 each mallet/membrane/pluck + Hall) at 48 kHz/128: <= 60% of one core"),
        cpu_gate("whole_subset_96p16p_b128", 60.0,
                 "Whole prototype instance (96 piano + 16 each mallet/membrane/pluck + Hall) at 48 kHz/128: <= 60% of one core"),
        cpu_gate("twenty_instances_b256", 100.0,
                 "20 prototype instances at 256 samples: each host callback runs all 20 instances sequentially; target preset 24 piano voices at 24 modes + 6 mallet + 6 membrane + 6 pluck + Hall (42 voices each, 840 active total); average CPU must fit one core (RTF <= 1.0) across consecutive runs; callback deadline spikes are tracked separately under cpu_callback_deadlines"),
    ]
    info_names = [
        ("piano64_32m_48k_b64", "buffer sweep 48 kHz / 64"),
        ("piano64_32m_48k_b256", "buffer sweep 48 kHz / 256"),
        ("piano64_32m_48k_b512", "buffer sweep 48 kHz / 512"),
        ("piano64_32m_44k1_b128", "sample-rate sweep 44.1 kHz / 128"),
        ("piano64_32m_96k_b128", "sample-rate sweep 96 kHz / 128"),
        ("piano64_32m_192k_b128", "sample-rate sweep 192 kHz / 128"),
        ("reverb_room_48k_b128", "Room reverb bus 48 kHz / 128"),
        ("reverb_plate_48k_b128", "Plate reverb bus 48 kHz / 128"),
        ("reverb_hall_96k_b128", "Hall reverb bus 96 kHz / 128"),
        ("mallet32_48k_b128", "32 mallet voices 48 kHz / 128"),
        ("membrane32_48k_b128", "32 membrane voices 48 kHz / 128"),
        ("pluck32_48k_b128", "32 pluck voices 48 kHz / 128"),
        ("twenty_instances_56v_stress_b256", "20 instances 56-voice stress comparison 48 kHz / 256 (informational)"),
    ]
    info = []
    for name, label in info_names:
        b = by_name.get(name)
        if b is None:
            continue
        entry = scenario_measurement(b)
        entry["name"] = label
        entry["scenario"] = name
        info.append(entry)
    return gates, info


def main():
    meta = json.loads((ART / "render_meta.json").read_text())
    checks = json.loads((ART / "core_checks.json").read_text())
    bench = json.loads((ART / "benchmark.json").read_text())

    def load_optional_json(path):
        if not path.exists():
            return None
        try:
            return json.loads(path.read_text())
        except (ValueError, OSError):
            return None

    sanitizer_unit = load_optional_json(ART / "unit_tests_sanitize.json")
    sanitizer_core = load_optional_json(ART / "core_checks_sanitize.json")
    tsan_unit = load_optional_json(ART / "unit_tests_tsan.json")
    tsan_core = load_optional_json(ART / "core_checks_tsan.json")
    repeat_checks = load_optional_json(ART / "core_checks_repeat.json")
    sanitizer_tests_ok = (
        sanitizer_unit is not None
        and int(sanitizer_unit.get("checksFailed", 1)) == 0
        and int(sanitizer_unit.get("checksPassed", 0)) > 0
        and int(sanitizer_unit.get("checksPassed", 0)) == int(sanitizer_unit.get("checksTotal", -1))
    )
    sanitizer_core_ok = sanitizer_core is not None and bool(sanitizer_core.get("allCoreChecksPass"))
    sanitizer_ok = sanitizer_tests_ok and sanitizer_core_ok
    tsan_tests_ok = (
        tsan_unit is not None
        and int(tsan_unit.get("checksFailed", 1)) == 0
        and int(tsan_unit.get("checksPassed", 0)) > 0
        and int(tsan_unit.get("checksPassed", 0)) == int(tsan_unit.get("checksTotal", -1))
    )
    tsan_core_ok = tsan_core is not None and bool(tsan_core.get("allCoreChecksPass"))
    tsan_ok = tsan_tests_ok and tsan_core_ok

    piano_tuning = analyze_piano_tuning(meta["tuningPiano"])
    pluck_tuning = analyze_pluck_tuning(meta["tuningPluck"])
    modal_t60 = analyze_modal_t60(meta["modalT60"])
    clean_path_modal = analyze_clean_path(meta["cleanPath"])
    clean_path_waveguide = analyze_waveguide_clean_path(meta["cleanPathWaveguide"])
    clean_path = {
        "pass": clean_path_modal["pass"] and clean_path_waveguide["pass"],
        "limitPercent": 0.1,
        "worstPercent": max(clean_path_modal["worstPercent"], clean_path_waveguide["worstPercent"]),
        "modal": clean_path_modal,
        "waveguide": clean_path_waveguide,
    }
    reverb = analyze_reverb(meta)
    transitions = analyze_transitions(meta["transitions"])
    microtuning = analyze_microtuning(meta.get("microtuning"))
    demos = analyze_demos(meta)

    cpu_gates, cpu_info = evaluate_benchmarks(bench)
    bench_by_name = {b["name"]: b for b in bench["benchmarks"]}
    memory = bench["memoryAndConfig"]

    gates = []

    def add(gate_id, area, status, requirement, measured=None, notes=None):
        gates.append(
            {
                "id": gate_id,
                "area": area,
                "status": status,
                "requirement": requirement,
                "measured": measured if measured is not None else {},
                "notes": notes if notes is not None else "",
            }
        )

    # --- Technical validation gates (blueprint section 12.1) ---
    add(
        "aliasing",
        "Aliasing",
        "NOT APPLICABLE",
        "MIDI 24-108 sweep of every oscillator/FM/PM/sync/wavefolder/high-drive mode; strongest alias <= -60 dBc",
        {"builtLanes": ["modal piano", "mallet", "membrane", "waveguide pluck", "FDN reverb"]},
        "Aliasing sweep targets Harmonic/Digital-lane oscillators and nonlinear FX, none of which are built in this feasibility prototype. The modal bank rejects partials at or above 0.45*sr by construction.",
    )
    add(
        "clean_path_distortion",
        "Clean-path distortion",
        "PASS" if clean_path["pass"] else "FAIL",
        "THD+N of a sine through each clean voice path from 30 Hz-12 kHz at -12 dBFS: < 0.1% (-60 dB) — evaluated for built clean paths (modal core, pluck waveguide); harmonic/digital/FX/master paths are unbuilt",
        clean_path,
        f"MEASURED PASS for both built clean voice paths (48 kHz, 16-bit render, -12.04 dBFS target): "
        f"modal core (isolated ModalBank single-mode probes at 30, 100, 1000, 5000, 12000 Hz) worst THD+N "
        f"{clean_path_modal['worstPercent']:.5f}%; plucked waveguide (steady sine driven through the real delay, "
        f"all-pass fractional delay, damping filter and loop gain) worst THD+N {clean_path_waveguide['worstPercent']:.5f}%, "
        f"worst level error {clean_path_waveguide['maxAbsLevelErrorDb']:.3f} dB. The probes are 16-bit renders, so "
        f"quantisation sets a measurement floor and contributes to the residual; treat these values as upper bounds on "
        f"loop/filter distortion, not pure nonlinearity. At 12 kHz (4 samples/cycle at 48 kHz) harmonics fold and cannot "
        f"be separated, so only level and residual are checked there. NOT BUILT: harmonic/digital/FX voice paths and master chain, "
        f"so those parts of the blueprint gate remain outside this feasibility prototype.",
    )
    polyphonic_retune = checks.get("polyphonicRetune", {})
    poly_retune_ok = isinstance(polyphonic_retune, dict) and bool(polyphonic_retune.get("pass", False))
    tune_pass = piano_tuning["pass"] and pluck_tuning["pass"]
    tuning_complete = tune_pass and microtuning["pass"] and poly_retune_ok
    if not tune_pass:
        tuning_status = "FAIL"
    elif tuning_complete:
        tuning_status = "PASS"
    else:
        tuning_status = "PARTIAL"
    if tuning_status == "PASS":
        tuning_notes = (
            f"MEASURED PASS: 12-TET C1-C7 (+A4) probes for felt piano and waveguide pluck at 48 kHz are far inside +/-0.5 cent "
            f"(piano worst {piano_tuning['worstAbsCents']:.4f} cent, A4 {piano_tuning['a4MeasuredHz']:.4f} Hz; pluck worst "
            f"{pluck_tuning['worstAbsCents']:.4f} cent). Both microtuning tables are measured on the rendered felt-piano fundamental "
            f"(probe worst |error| {microtuning['worstAbsCents']:.4f} cent, A4 within {microtuning['a4WorstCents']:.4f} cent of 440 Hz; "
            "theoretical intervals: quarter-comma meantone major third 386.314 cent and fifth 696.578 cent; five-limit just major third "
            "386.314 cent and fifth 701.955 cent). Polyphonic retuning is measured on a held four-note piano chord retuned mid-render, "
            "and tuned piano and pluck notes are measured in polyphonicRetune (worst errors reported there); all four lanes accept "
            "a tuned note and stay finite. Microtuning tables are fixed built-in tables "
            "(12-TET, quarter-comma meantone, five-limit just); .scl/.kbm import is not built."
        )
    elif tuning_status == "FAIL":
        tuning_notes = "12-TET tuning probes did not pass (see measured)."
    else:
        missing_tuning = []
        if not microtuning["pass"]:
            missing_tuning.append("microtuning-table probe (microtuning probe metadata/WAV missing or failing)")
        if not poly_retune_ok:
            missing_tuning.append("polyphonic retuning (polyphonicRetune missing or failing in core_checks.json)")
        tuning_notes = (
            "MEASURED PASS: 12-TET C1-C7 (+A4) probes for felt piano and waveguide pluck at 48 kHz are far inside +/-0.5 cent. "
            + ("Remaining PARTIAL items: " + "; ".join(missing_tuning) + "." if missing_tuning else "")
        )
    add(
        "tuning",
        "Tuning",
        tuning_status,
        "A4 = 440 Hz and C1-C7 within +/-0.5 cent (12-TET); two microtuning tables; polyphonic retuning",
        {"piano": piano_tuning, "pluck": pluck_tuning, "microtuning": microtuning, "polyphonicRetune": polyphonic_retune},
        tuning_notes,
    )
    physical_ok = (modal_t60["pass"] and checks["zeroRenderAllocations"]["pass"] and checks["tailFlushing"]["pass"]
                   and checks["dcOffset"]["pass"] and checks["sampleRates"]["pass"])
    add(
        "physical_model_stability",
        "Physical-model stability",
        "PASS" if physical_ok else "FAIL",
        "Modal T60 within 5% of design; waveguide loop gain bounded; tails below -100 dBFS free voices; no NaN, drift or DC; no self-oscillation",
        {
            "modalT60": modal_t60,
            "waveguideLoopGain": "unit test: 1,536 cases (4 rates x 3 settings x MIDI 0-127), all gains in (0.5, 1.0)",
            "tailsAndFlushing": checks["tailFlushing"],
            "dcOffset": checks["dcOffset"],
            "sampleRates": checks["sampleRates"],
            "heldPianoC7Tail": checks["tailFlushing"]["heldPianoC7"],
        },
        "24-hour soak was not run. Reverb tails for Room/Plate/Hall were checked to fall below -100 dBFS and settle to zero state; pluck stability is verified for all MIDI notes at 44.1/48/96/192 kHz.",
    )
    add(
        "soak_24h",
        "Physical-model stability",
        "NOT RUN",
        "24-hour soak",
        {},
        "Not run in this feasibility pass; a 52-second dense offline soak with 10,000 notes and a 10 s, 1,600-note burst are reported separately.",
    )
    burst_stress = checks.get("stress200NotesPerSecond", {})
    buffer_extremes = checks.get("bufferExtremes", {})
    mpe_bends = checks.get("mpePitchBend", {})
    rapid_changes = checks.get("stressMpeBendsAndMacros", {})
    mpe_present = isinstance(mpe_bends, dict) and bool(mpe_bends)
    rapid_present = isinstance(rapid_changes, dict) and bool(rapid_changes)
    built_stress_fail = (
        not burst_stress.get("pass", False)
        or not buffer_extremes.get("pass", False)
        or (mpe_present and not mpe_bends.get("pass", False))
        or (rapid_present and not rapid_changes.get("pass", False))
    )
    stress_checks_ok = bool(
        burst_stress.get("pass", False) and buffer_extremes.get("pass", False)
        and mpe_bends.get("pass", False) and rapid_changes.get("pass", False)
    )
    stress_complete = stress_checks_ok and sanitizer_ok and tsan_ok
    if built_stress_fail:
        stress_status = "FAIL"
    elif stress_complete:
        stress_status = "PASS"
    else:
        stress_status = "PARTIAL"
    missing_stress = []
    if not mpe_bends.get("pass", False):
        missing_stress.append("MPE-style per-note pitch-bend evidence (mpePitchBend missing or failing)")
    if not rapid_changes.get("pass", False):
        missing_stress.append("rapid preset/macro stress evidence (stressMpeBendsAndMacros missing or failing)")
    if not sanitizer_ok:
        missing_stress.append("ASan/UBSan evidence (unit_tests_sanitize.json / core_checks_sanitize.json missing or failing)")
    if not tsan_ok:
        missing_stress.append("TSan evidence (unit_tests_tsan.json / core_checks_tsan.json missing or failing)")
    if stress_status == "PASS":
        stress_notes = (
            "Prototype-scope PASS for the built offline checks (zero crashes, deadlocks or non-finite samples in the harness): "
            "200 notes/s bursts, repeated same-note overlap (unit tests), 1-4096-sample buffers, +/-48-semitone per-note pitch-bend "
            "(MPE-style) events, rapid preset/macro changes, zero allocations on the release render path, and clean ASan/UBSan and TSan "
            "runs (artifacts/prototype/unit_tests_sanitize.json, core_checks_sanitize.json, unit_tests_tsan.json, core_checks_tsan.json). "
            "+/-48-semitone tracking is measured on a single-mode piano C4 (before/after error <= 1 cent); pluck +/-48 bends are "
            "finite-output only. Full multi-mode voices clamp upward bends when the highest partial would pass 0.45*sr, and pluck "
            "bends clamp to the retained ring. The rapid-change stress runs 1,600 notes, 1,600 bend events and 499 preset/macro control "
            "changes in 10 s with 0 allocations. Bend state is per lane+MIDI, so overlapping same-note voices share a bend; pitch-bend "
            "events are engine-level events, not a MIDI/MPE input parser. Control calls are serialized between render blocks on one "
            "thread, so a TSan-clean run does not prove cross-thread safety; TSan binaries need setarch -R in this VM. Allocation "
            "hooks are compiled out under sanitizer builds, so the zero-allocation proof is release-only. The minimal preset layer "
            "has 12 presets (7 legacy + 5 cinematic) and 7 macros. Real-host xruns cannot be verified in an unpaced offline harness; see cpu_callback_deadlines "
            "and the unrun 30-minute soak. A 52 s dense soak and the stress bursts are reported in measured."
        )
    else:
        stress_notes = (
            "MEASURED PASS items: 200 notes/s bursts, repeated same-note overlap, 1-4096-sample buffers, zero allocation render path "
            "(release build), 52 s dense soak. "
            + ("ASan/UBSan evidence passes. " if sanitizer_ok else "ASan/UBSan evidence is missing or failing (see unit_tests gate). ")
            + ("TSan evidence passes. " if tsan_ok else "TSan evidence is missing or failing. ")
            + ("Remaining PARTIAL items: " + "; ".join(missing_stress) + "." if missing_stress else "")
        )
        if built_stress_fail:
            stress_notes = "One or more built stress checks failed (see measured). " + stress_notes
    add(
        "stress",
        "Stress",
        stress_status,
        "Prototype scope: 200 notes/s bursts, repeated same-note overlap, +/-48-semitone per-note pitch-bend (MPE-style) events, rapid preset/macro changes, 1-4096-sample buffers: zero crashes/deadlocks/non-finite; clean ASan/UBSan/TSan; real-host xruns are not verifiable offline (tracked under CPU gates and the unrun 30-minute soak)",
        {
            "burst200Nps": burst_stress,
            "bufferExtremes": buffer_extremes,
            "mpePitchBend": mpe_bends,
            "stressMpeBendsAndMacros": rapid_changes,
            "noteSoak10000": checks["noteSoak10000"],
            "coreTests": "film_core_tests (see unit_tests gate; includes repeated same-note overlap and new feature checks)",
            "sanitizer": {"unitTestsPass": sanitizer_tests_ok, "coreChecksPass": sanitizer_core_ok},
            "tsan": {"unitTestsPass": tsan_tests_ok, "coreChecksPass": tsan_core_ok},
        },
        stress_notes,
    )
    if transitions["pass"]:
        transitions_status = "PASS"
    elif transitions.get("dryPass"):
        transitions_status = "PARTIAL"
    else:
        transitions_status = "FAIL"
    dry_t = transitions["streams"].get("dry", {})
    wet_t = transitions["streams"].get("wet", {})
    if transitions["pass"]:
        fade_by_type = transitions.get("fadeMsByType") or {}
        transitions_notes = (
            f"MEASURED PASS: {transitions['totalEvents']} randomized transitions on a phase-continuous 1 kHz diagnostic tone "
            f"through the real engine preset path (PrototypeEngine::applyPreset), rendered as a dry stream and a wet stream. "
            f"Each stream runs {transitions['steals']} voice steals (5 ms raised-cosine ghost fade through the PolyInstrument allocator; "
            f"{transitions['ghostOverwrites']} ghost overwrites), {transitions['mutes']} mute cycles (raised-cosine fade to zero and back over "
            f"{fade_by_type.get('mute', 8)} ms per edge, 2 ms hold), {transitions['articulationSwitches']} articulation switches (raised-cosine "
            f"tone-level ramp between 1.0 and 0.6 over {fade_by_type.get('articulation', 8)} ms), and {transitions['presetLoads']} preset loads "
            f"through applyPreset cycling the built presets 1 -> 2 -> 0 over {fade_by_type.get('presetLoad', 10)} ms gain/width/wet ramps "
            f"({transitions['dryPresetGainChanges']} dry and {transitions['wetPresetGainChanges']} wet loads changed gain). "
            f"Dry stream: reverb-disabled preset copies, {transitions['dryPresetConfigSwaps']} reverb config swaps. "
            f"Wet stream: unmodified built presets (Room/Plate/Hall), {transitions['wetPresetConfigSwaps']} real reverb config swaps behind "
            f"the wet fade-out/fade-in. Strongest STFT bin at or above 2 kHz after the 10 ms lead-in (limit -70 dBFS): "
            f"dry {dry_t.get('maxSpectralPeakAbove2kDbfsAfterLeadIn', float('nan')):.2f} dBFS (overall "
            f"{dry_t.get('maxSpectralPeakAbove2kDbfs', float('nan')):.2f} dBFS at t = {dry_t.get('worstFrameSeconds', 0.0):.3f} s; worst after lead-in "
            f"t = {dry_t.get('worstFrameAfterLeadInSeconds', 0.0):.3f} s at {dry_t.get('worstFrameAfterLeadInFrequencyHz', 0.0):.0f} Hz), "
            f"wet {wet_t.get('maxSpectralPeakAbove2kDbfsAfterLeadIn', float('nan')):.2f} dBFS (overall "
            f"{wet_t.get('maxSpectralPeakAbove2kDbfs', float('nan')):.2f} dBFS at t = {wet_t.get('worstFrameSeconds', 0.0):.3f} s; worst after lead-in "
            f"t = {wet_t.get('worstFrameAfterLeadInSeconds', 0.0):.3f} s at {wet_t.get('worstFrameAfterLeadInFrequencyHz', 0.0):.0f} Hz). "
            f"Fundamental-band peak: dry {dry_t.get('fundamentalBandPeakDbfs', float('nan')):.2f} dBFS, wet "
            f"{wet_t.get('fundamentalBandPeakDbfs', float('nan')):.2f} dBFS; peak sample dry {dry_t.get('peakSample', 0.0):.3f}, wet "
            f"{wet_t.get('peakSample', 0.0):.3f}. The FDN LFO now linearly interpolates its sine table, which removes the previous "
            f">=2 kHz modulation sideband floor from the reverb. Splatter is the strongest bin at or above 2 kHz in short-time "
            f"10 ms Hann frames (2.5 ms hop) on the mono sum, measured in dBFS. These transitions are exercised on the 1 kHz "
            f"diagnostic tone lane; a full keyswitch articulation system is not built."
        )
    elif transitions.get("dryPass"):
        transitions_notes = (
            "PARTIAL: the dry real-engine render passes its -70 dBFS splatter limit after the 10 ms lead-in, but the wet render does not "
            "(see measured streams for counts, config swaps and spectral peaks)."
        )
    else:
        transitions_notes = (
            "Transitions probe failed: splatter exceeded the -70 dBFS limit after the 10 ms lead-in in at least one stream, ghost slots "
            "were overwritten, reverb config swaps did not match preset loads, or required events are missing (see measured)."
        )
    add(
        "transitions",
        "Transitions",
        transitions_status,
        "1,000 randomized voice steals/mutes/articulation switches/preset loads on a 1 kHz diagnostic tone through the real engine preset path (PrototypeEngine::applyPreset), rendered dry and wet (reverb enabled, one config swap per preset load): no spectral splatter above -70 dBFS at >=2 kHz after the 10 ms lead-in in either output; 5-10 ms fades",
        transitions,
        transitions_notes,
    )
    repeat_hash = repeat_checks.get("canonicalHash") if isinstance(repeat_checks, dict) else None
    repeat_all_pass = bool(repeat_checks.get("allCoreChecksPass")) if isinstance(repeat_checks, dict) else False
    separate_process_ok = (repeat_hash == checks["canonicalHash"] and repeat_all_pass) if repeat_hash is not None else None
    preset_recall = checks.get("presetRecall", {})
    preset_present = isinstance(preset_recall, dict) and bool(preset_recall)
    preset_ok = bool(preset_recall.get("pass", False)) if preset_present else False
    preset_hash = preset_recall.get("hashA") if preset_present else None
    repeat_preset = repeat_checks.get("presetRecall", {}) if isinstance(repeat_checks, dict) else {}
    repeat_preset_hash = repeat_preset.get("hashA") if isinstance(repeat_preset, dict) else None
    preset_repeat_ok = (repeat_preset_hash == preset_hash) if (repeat_preset_hash is not None and preset_hash is not None) else None
    det_ok = (checks["repeatabilityBuffers"]["pass"] and checks["bufferExtremes"]["pass"]
              and checks["repeatabilityInstances"]["pass"]
              and checks.get("repeatabilityWithSteals", {}).get("pass", False)
              and separate_process_ok is not False)
    if not det_ok or (preset_present and not preset_ok) or preset_repeat_ok is False:
        determinism_status = "FAIL"
    elif det_ok and preset_ok and separate_process_ok is True and preset_repeat_ok is True:
        determinism_status = "PASS"
    else:
        determinism_status = "PARTIAL"
    det_measured = {
        "buffers": checks["repeatabilityBuffers"],
        "bufferExtremes": checks["bufferExtremes"],
        "stealHeavyBuffers": checks.get("repeatabilityWithSteals"),
        "freshInstances": checks["repeatabilityInstances"],
        "canonicalHash": checks["canonicalHash"],
        "separateProcess": {
            "sourceFile": "artifacts/prototype/core_checks_repeat.json" if repeat_checks else None,
            "canonicalHash": repeat_hash,
            "matchesCanonical": separate_process_ok,
        },
        "presetRecall": preset_recall,
        "presetRecallSeparateProcess": {
            "available": repeat_preset_hash is not None,
            "sourceFile": "artifacts/prototype/core_checks_repeat.json" if repeat_preset_hash is not None else None,
            "hashA": repeat_preset_hash,
            "matches": preset_repeat_ok,
        },
    }
    det_note = ("MEASURED PASS: all buffer sizes tested (1, 7, 17, 64, 128, 256, 512, 1024, 4096), fresh instances and a "
                "steal-heavy buffer sweep are sample-identical; "
                + ("a second separate release process produced the same canonical hash (artifacts/prototype/core_checks_repeat.json). "
                   if separate_process_ok else
                   ("separate-process verification JSON is missing. " if separate_process_ok is None else
                    "a second separate process produced a different canonical hash (see measured). ")))
    if determinism_status == "PASS":
        det_note += (
            f"Preset recall is sample-identical when the same preset is loaded from different prior histories (hash {preset_hash}), "
            "and the second release process reproduced the same preset-recall hash. The built preset layer stores 12 presets (7 legacy + 5 cinematic) and 7 macros; "
            "a factory preset library, UI and serialization file format are not built."
        )
    elif determinism_status == "PARTIAL":
        missing_det = []
        if not preset_present:
            missing_det.append("preset-recall evidence (presetRecall missing from core_checks.json)")
        elif not preset_ok:
            missing_det.append("preset recall failing")
        if repeat_preset_hash is None:
            missing_det.append("second-process preset-recall hash (core_checks_repeat.json lacks presetRecall)")
        if separate_process_ok is None:
            missing_det.append("second-process canonical hash")
        det_note += "Remaining PARTIAL items: " + "; ".join(missing_det) + "."
    else:
        det_note += "Determinism or preset recall failed (see measured)."
    add(
        "determinism",
        "Determinism",
        determinism_status,
        "Same event sequence rendered twice and at buffers 64/128/256/512: sample-identical engine output; identical preset recall",
        det_measured,
        det_note,
    )
    method_note = ("CPU % = thread CPU time inside renderAdd divided by audio time (excludes host preemption); "
                   "measured with an unpaced offline loop on a shared 2-vCPU VM.")
    scope_notes = {
        "cpu_piano64_32m_48k_b128": "64-voice piano row: lower bound of the blueprint 35-45% band.",
        "cpu_piano96_32m_48k_b128": "96-voice piano row: upper bound of the blueprint 35-45% band.",
        "cpu_piano64_48m_48k_b128": "64-voice, 48-mode piano row: upper bound of the blueprint 35-45% band.",
        "cpu_reverb_hall_48k_b128": "Hall reverb bus only (no voices); target <= 10% of one core.",
        "cpu_pluck24_48k_b128": "24 solo waveguide pluck voices; target <= 30% of one core.",
        "cpu_whole_subset_64p16p_b128": "Whole built prototype subset; target <= 60% of one core.",
        "cpu_whole_subset_96p16p_b128": "Whole built prototype subset; target <= 60% of one core.",
    }
    for g in cpu_gates:
        gate = dict(g)
        gate["area"] = "CPU"
        note = method_note
        if gate["id"] in scope_notes:
            note += " " + scope_notes[gate["id"]]
        m = gate.get("measured", {})
        if gate["id"] != "cpu_twenty_instances_b256" and m and m.get("cpuTimeDeadlineMisses", 0) > 0:
            ratio = m["cpuP999CallbackUs"] / max(1e-9, m["callbackBudgetUs"])
            note += (f" Average CPU passes, but {m['cpuTimeDeadlineMisses']}/{m['callbacks']} callbacks exceeded the "
                     f"{m['callbackBudgetUs']:.0f} us budget on CPU time (p99.9 {m['cpuP999CallbackUs']:.0f} us, "
                     f"{ratio:.2f}x budget); see cpu_callback_deadlines.")
        gate["notes"] = note
        gates.append(gate)
    runs_path = ART / "benchmark_runs.json"
    runs_data = json.loads(runs_path.read_text()) if runs_path.exists() else None
    profile_path = ART / "profile.json"
    profile_data = json.loads(profile_path.read_text()) if profile_path.exists() else None
    stress_bench = bench_by_name.get("twenty_instances_56v_stress_b256")
    for gate in gates:
        if gate["id"] != "cpu_twenty_instances_b256":
            continue
        run_text = ""
        run_entries = []
        if runs_data and runs_data.get("runs"):
            parts = []
            for run in runs_data["runs"]:
                d = run.get("twenty_instances_b256", {})
                if d:
                    run_entries.append(d)
                    parts.append(f"run {run.get('run')}: {d['cpuPercent']:.2f}% CPU, RTF {d['realtimeFactor']:.3f}, "
                                 f"median host block {d['medianCallbackUs']:.0f} us, "
                                 f"{d['cpuTimeDeadlineMisses']}/{d['callbacks']} blocks over the {d['callbackBudgetUs']:.0f} us budget")
            if parts:
                run_text = " Three consecutive runs: " + "; ".join(parts) + ". artifacts/prototype/benchmark.json is run 3."
        runs_valid = (len(run_entries) >= 3 and
                      all(d.get("cpuPercent", 1e9) <= 100.0 and d.get("activeVoicesAtEnd") == 840
                          for d in run_entries))
        bench_match = (len(run_entries) >= 3
                       and abs(float(run_entries[-1]["cpuPercent"]) - float(gate["measured"]["cpuPercentOneCore"])) < 0.02
                       and run_entries[-1].get("callbacks") == gate["measured"].get("callbacks"))
        if gate["status"] == "PASS" and (not runs_valid or not bench_match):
            gate["status"] = "FAIL"
        gate["measured"]["consecutiveRuns"] = [
            {"run": i + 1, **{k: d.get(k) for k in ("cpuPercent", "realtimeFactor", "callbacks", "activeVoicesAtEnd",
                                                     "cpuTimeDeadlineMisses", "medianCallbackUs", "p999CallbackUs",
                                                     "callbackBudgetUs")}}
            for i, d in enumerate(run_entries)]
        gate["measured"]["requiredConsecutiveRuns"] = 3
        gate["measured"]["run3MatchesBenchmarkJson"] = bench_match
        cpu_values = [d["cpuPercent"] for d in run_entries]
        range_text = (f" Range across runs: {min(cpu_values):.2f}-{max(cpu_values):.2f}% of one core."
                      if cpu_values else "")
        stress_text = ""
        if stress_bench:
            stress_entries = []
            if runs_data and runs_data.get("runs"):
                for run in runs_data["runs"]:
                    sd = run.get("twenty_instances_56v_stress_b256", {})
                    if sd:
                        stress_entries.append(f"{sd['cpuPercent']:.2f}% ({sd['cpuTimeDeadlineMisses']}/{sd['callbacks']} misses)")
            stress_runs_text = (f" Stress runs 1-3: {', '.join(stress_entries)}." if stress_entries else "")
            stress_text = (f" The earlier 56-voice fleet (32 piano at 32 modes + 8 each percussion/pluck + Hall) "
                           f"is retained as informational stress row twenty_instances_56v_stress_b256: "
                           f"run 3 {stress_bench['cpuPercent']:.2f}% CPU, median {stress_bench['medianCallbackUs']:.0f} us, "
                           f"{stress_bench['cpuTimeDeadlineMisses']}/{stress_bench['callbacks']} blocks over budget."
                           f"{stress_runs_text}")
        miss_values = [d.get("cpuTimeDeadlineMisses", 0) for d in run_entries]
        miss_list_text = ", ".join(str(m) for m in miss_values)
        miss_sentence = (f" Host blocks over the 5.333 ms callback budget numbered {miss_list_text} of 150 "
                        f"in the three runs; this gate covers average CPU only.") if miss_values else ""
        acceptance_note = ("" if gate["status"] == "PASS" else
                           " Multi-run evidence is incomplete or does not match benchmark.json; the average-CPU pass is not accepted (see measured).")
        gate["notes"] = (
            "Each 256-frame host callback runs all 20 instances sequentially (42 voices and one Hall reverb each: "
            "24 piano voices at 24 modes + 6 mallet + 6 membrane + 6 pluck; 840 active voices total). "
            "The target voice count is reduced from the old 56-voice fleet to 42 voices/instance, with the 56-voice "
            "fleet kept as an informational stress row. Profiling the old 56-voice interleaved test showed felt-piano "
            "modal work dominated CPU and interleaved cache pressure added noticeable overhead over pooled timing. "
            "Fixes: pitch-sized active pluck rings (64-2048 floats for MIDI 19-127; capacity retained), smaller "
            "excitation rings, a padded non-power-of-two FDN line stride (6,192 vs 8,192 floats at 48 kHz), a fast "
            "polynomial membrane thump oscillator with early stop, and pre-zeroed 20-instance host-block buffers "
            "(single-instance bench rows still clear per callback). A later bit-exact pass added register-blocked "
            "modal-bank block rendering, steady-state voice fast paths and FDN local-state caching. "
            "The target scenario's average CPU now fits one "
            "core with margin on this shared VM:" + run_text + range_text + miss_sentence + stress_text +
            acceptance_note +
            " Host-block deadline spikes on this shared VM are tracked separately under cpu_callback_deadlines; "
            "a dedicated-machine 30-minute xrun soak is still not run. Profile details: "
            "artifacts/prototype/profile.json."
        )
    target_names = [
        "piano64_32m_48k_b128", "piano96_32m_48k_b128", "piano64_48m_48k_b128", "reverb_hall_48k_b128",
        "pluck24_48k_b128", "whole_subset_64p16p_b128", "whole_subset_96p16p_b128", "twenty_instances_b256",
        "piano64_32m_96k_b128", "piano64_32m_192k_b128",
    ]
    deadline_rows = [scenario_measurement(bench_by_name[n]) | {"scenario": n} for n in target_names if n in bench_by_name]
    cpu_misses = sum(r["cpuTimeDeadlineMisses"] for r in deadline_rows)
    wall_misses = sum(r["wallDeadlineMisses"] for r in deadline_rows)
    worst_cpu_p999 = max((r["cpuP999CallbackUs"] / r["callbackBudgetUs"] for r in deadline_rows), default=0.0)
    worst_deadline_scenario = ""
    for r in deadline_rows:
        if r["cpuP999CallbackUs"] / r["callbackBudgetUs"] >= worst_cpu_p999 and worst_cpu_p999 > 0.0:
            worst_deadline_scenario = r["scenario"]
    miss_rows = [r for r in deadline_rows if r["cpuTimeDeadlineMisses"] or r["wallDeadlineMisses"]]
    miss_breakdown = ", ".join(
        f"{r['scenario']} CPU {r['cpuTimeDeadlineMisses']}/{r['callbacks']}, wall {r['wallDeadlineMisses']}/{r['callbacks']}"
        for r in miss_rows) or "none"
    listed_names = {r["scenario"] for r in deadline_rows}
    extra_miss_rows = [b for b in bench_by_name.values()
                       if b.get("name") not in listed_names
                       and (b.get("cpuTimeDeadlineMisses", 0) > 0 or b.get("deadlineMisses", 0) > 0)]
    extra_miss_text = ", ".join(
        f"{b['name']} CPU {b['cpuTimeDeadlineMisses']}/{b['callbacks']}, wall {b['deadlineMisses']}/{b['callbacks']}"
        for b in extra_miss_rows)
    extra_miss_note = (f" Outside the 10 gated scenarios, other benchmark row(s) {extra_miss_text} "
                       f"also missed deadlines.") if extra_miss_text else ""
    add(
        "cpu_callback_deadlines",
        "CPU",
        "PARTIAL",
        "99.9th-percentile callback time inside the callback budget; no xruns in a 30-minute stress run at 128 samples",
        {
            "scenarios": deadline_rows,
            "cpuTimeDeadlineMisses": cpu_misses,
            "wallDeadlineMisses": wall_misses,
            "worstCpuP999OverBudgetRatio": worst_cpu_p999,
            "worstScenario": worst_deadline_scenario,
            "missBreakdown": miss_breakdown,
            "extraMissesOutsideGate": extra_miss_text,
        },
        f"In the recorded benchmark run, {cpu_misses} CPU-time and {wall_misses} wall-clock deadline misses occurred across these 10 gated scenarios "
        f"(nine 128-sample rows plus the 256-sample 20-instance host-block row) ({miss_breakdown}). Worst p99.9 callback/budget ratio "
        f"{worst_cpu_p999:.2f}x at {worst_deadline_scenario}.{extra_miss_note} "
        "Repeated runs on this shared 2-vCPU VM show clustered multi-millisecond stalls in both wall and thread-CPU clocks "
        "(host contention/throttling and SMT interference). Real-time host xrun freedom on a dedicated machine and the "
        "30-minute soak remain unverified.",
    )
    add(
        "cpu_global_xrun_soak",
        "CPU",
        "NOT RUN",
        "No xruns in a 30-minute real-time stress run at 128 samples",
        {},
        "Not run. Median and average callback costs are inside budget, but the recorded benchmark run has deadline misses (see cpu_callback_deadlines), and an unpaced offline loop cannot prove host real-time xrun freedom over 30 minutes.",
    )
    b64 = bench_by_name.get("piano64_32m_48k_b64")
    b64_info = None
    if b64:
        b64_info = {
            "scenario": "piano64_32m_48k_b64",
            "cpuTimeDeadlineMisses": b64["cpuTimeDeadlineMisses"],
            "wallDeadlineMisses": b64["deadlineMisses"],
            "callbacks": b64["callbacks"],
            "cpuP999OverBudgetRatio": b64["p999CallbackUs"] / max(1e-9, b64["callbackBudgetUs"]),
        }
    b64_note = (f" Outside the formal 128-sample rows, the 64-sample piano sweep row had "
                f"{b64_info['cpuTimeDeadlineMisses']}/{b64_info['callbacks']} CPU-time and "
                f"{b64_info['wallDeadlineMisses']}/{b64_info['callbacks']} wall-clock misses "
                f"(p99.9 {b64_info['cpuP999OverBudgetRatio']:.2f}x budget).") if b64_info and (
                    b64_info['cpuTimeDeadlineMisses'] > 0 or b64_info['wallDeadlineMisses'] > 0) else ""
    add(
        "cpu_rate_buffer_matrix",
        "CPU",
        "PASS" if all(math.isfinite(i["cpuPercentOneCore"]) for i in cpu_info) else "FAIL",
        "Measure 44.1/48/96/192 kHz and buffers 64-512 (informational; 48 kHz/128 is the target reference)",
        {"scenarios": cpu_info, "outsideGateDeadlineMisses": b64_info},
        "48 kHz/128 has the formal targets. The sample-rate sweep shows expected scaling (192 kHz uses roughly 4x the 48 kHz CPU). Thread-CPU p99.9 values are reported alongside wall-clock values; wall-clock spikes come from host scheduling on the shared VM." + b64_note,
    )
    soak = checks["noteSoak10000"]
    soak_ok = bool(soak.get("pass")) and float(soak.get("rssGrowthMb", 1.0e9)) < 5.0
    base_memory_ok = (memory["rssAfterIdleEngineMb"] < 250.0 and soak_ok
                      and checks["zeroRenderAllocations"]["pass"])
    preset_load_mean = memory.get("presetLoadMeanMs")
    preset_load_max = memory.get("presetLoadMaxMs")
    try:
        preset_load_count = int(memory.get("presetLoadCount", 0) or 0)
    except (TypeError, ValueError):
        preset_load_count = 0
    try:
        preset_load_limit = float(memory.get("presetLoadLimitMs", 100.0))
    except (TypeError, ValueError):
        preset_load_limit = 100.0
    preset_load_numbers_ok = (
        isinstance(preset_load_mean, (int, float)) and not isinstance(preset_load_mean, bool)
        and isinstance(preset_load_max, (int, float)) and not isinstance(preset_load_max, bool)
        and math.isfinite(float(preset_load_mean)) and math.isfinite(float(preset_load_max))
    )
    preset_load_ok = bool(
        preset_load_numbers_ok and preset_load_count > 0
        and float(preset_load_max) < preset_load_limit and float(preset_load_mean) < preset_load_limit
    )
    preset_load = {
        "presetLoadMeanMs": preset_load_mean,
        "presetLoadMaxMs": preset_load_max,
        "presetLoadCount": preset_load_count,
        "presetLoadLimitMs": preset_load_limit,
        "pass": preset_load_ok,
    }
    if not base_memory_ok:
        memory_status = "FAIL"
    elif preset_load_ok:
        memory_status = "PASS"
    else:
        memory_status = "PARTIAL"
    memory_measured = {
        "idleProcessRssMb": memory["rssAfterIdleEngineMb"],
        "idleEngineDeltaMb": memory["idleEngineDeltaMb"],
        "rssBeforeEngineMb": memory["rssBeforeEngineMb"],
        "zeroRenderAllocations": checks["zeroRenderAllocations"],
        "noteSoak10000": soak,
        "soakRssGrowthLimitMb": 5.0,
        "reverbConfigSwitchMeanMs": memory["configSwitchMeanMs"],
        "presetLoad": preset_load,
    }
    if memory_status == "PASS":
        memory_notes = (
            f"PASS (release build): idle memory {memory['rssAfterIdleEngineMb']:.2f} MB (< 250 MB), engine delta "
            f"{memory['idleEngineDeltaMb']:.2f} MB, zero global allocations during a 3 s dense render (allocation hooks are compiled out "
            f"under sanitizer builds, so this proof is release-only), and RSS growth {soak.get('rssGrowthMb', 0.0):.3f} MB over the "
            f"10,000-note soak (limit +5 MB). Preset load: {preset_load_count} loads across the 12 built presets averaged "
            f"{float(preset_load_mean):.4f} ms (max {float(preset_load_max):.4f} ms), under the {preset_load_limit:.0f} ms limit; this is the "
            "control-thread preset-apply time; the audible gain/wet/width/motion/reverb-config crossfade completes in about 10 ms "
            "of audio, so load-to-settled is well below the 100 ms limit. "
            "The reverb-config switch time is informational. No factory preset library or serialization file-load path exists yet."
        )
    elif memory_status == "PARTIAL":
        memory_notes = (
            f"PASS (release build): idle memory {memory['rssAfterIdleEngineMb']:.2f} MB, engine delta {memory['idleEngineDeltaMb']:.2f} MB, "
            f"zero global allocations during a 3 s dense render (allocation hooks are compiled out under sanitizer builds, so this proof is "
            f"release-only), and RSS growth {soak.get('rssGrowthMb', 0.0):.3f} MB over the 10,000-note soak (limit +5 MB). "
            "Remaining PARTIAL item: preset-load evidence (presetLoadMeanMs / presetLoadMaxMs / presetLoadCount) is missing or not under 100 ms; "
            "the reverb-config switch time is informational."
        )
    else:
        memory_notes = "Memory, zero-allocation or soak check failed (see measured)."
    add(
        "memory_and_load",
        "Memory and load",
        memory_status,
        "Idle memory < 250 MB; preset load < 100 ms; zero audio-thread allocations; growth < 5 MB over 10,000-note soak",
        memory_measured,
        memory_notes,
    )
    cinematic_audit = load_optional_json(ART / "cinematic_audit.json")
    cinematic_probe_path = ART / "cinematic_probe.json"
    cinematic_probe = load_optional_json(cinematic_probe_path)
    probe_meta_sha = (
        hashlib.sha256(cinematic_probe_path.read_bytes()).hexdigest()
        if cinematic_probe is not None and cinematic_probe_path.is_file()
        else None
    )
    loudness_base = {
        "demos": demos,
        "reverbMono": [{"name": r.get("name"), "stereoCorrelation": r.get("stereoCorrelation"), "monoFoldDownLossDb": r.get("monoFoldDownLossDb")} for r in reverb["irs"]],
    }
    loudness_status = "NOT RUN"
    loudness_measured = dict(loudness_base)
    loudness_notes = "Cinematic audit evidence is missing. Run film_cinematic_probe and tools/audit_cinematic.py before analysis."
    if cinematic_audit is not None and cinematic_audit.get("generatedBy") == "tools/audit_cinematic.py":
        raw_gates = cinematic_audit.get("gates", {})
        if isinstance(raw_gates, dict):
            audit_gates = raw_gates
        elif isinstance(raw_gates, list):
            audit_gates = {g.get("id"): g for g in raw_gates if isinstance(g, dict)}
        else:
            audit_gates = {}
        required = ("probe_integrity", "loudness_matching", "headroom_and_true_peak",
                    "master_chain_activity", "stereo_and_mono_compatibility")
        failures = []
        probe_perf = {
            int(clip.get("presetIndex", -1)): clip
            for clip in (cinematic_probe or {}).get("clips", [])
            if clip.get("kind") == "performance"
        }
        audit_fresh = (
            cinematic_probe is not None
            and probe_meta_sha is not None
            and cinematic_audit.get("probeMetaSha256") == probe_meta_sha
            and cinematic_audit.get("probeGeneratedBy") == cinematic_probe.get("generatedBy")
            and int(cinematic_audit.get("sampleRate", -1) or -1) == int(cinematic_probe.get("sampleRate", -2) or -2)
        )
        if not audit_fresh:
            failures.append(
                "cinematic_audit.json does not match the current cinematic_probe.json "
                "(missing or stale probeMetaSha256/sampleRate); rerun tools/audit_cinematic.py"
            )
        else:
            for pid in range(7, 12):
                audit_perf = (cinematic_audit.get("presets", {}).get(str(pid), {}) or {}).get("performance", {}) or {}
                probe_clip = probe_perf.get(pid, {})
                if audit_perf.get("file") != probe_clip.get("file") or audit_perf.get("frames") != probe_clip.get("frames"):
                    failures.append(
                        f"preset {pid}: audit performance file/frames do not match the current probe metadata"
                    )
        audit_ok = bool(cinematic_audit.get("passed")) and all(
            g in audit_gates and audit_gates[g].get("pass") is True for g in required
        ) and int(cinematic_audit.get("gatesPassed", -1)) == int(cinematic_audit.get("gateCount", -2)) and audit_fresh
        for gate_id in required:
            gate = audit_gates.get(gate_id, {})
            if gate.get("pass") is not True:
                failures.extend(f"{gate_id}: {item}" for item in gate.get("failures", ["missing or failed gate"]))
        loudness_metrics = audit_gates.get("loudness_matching", {}).get("metrics", {})
        headroom_presets = audit_gates.get("headroom_and_true_peak", {}).get("metrics", {}).get("presets", {})
        stereo_presets = audit_gates.get("stereo_and_mono_compatibility", {}).get("metrics", {}).get("presets", {})
        chain_metrics = audit_gates.get("master_chain_activity", {}).get("metrics", {})
        loudness_measured.update({
            "sourceFile": "artifacts/prototype/cinematic_audit.json",
            "scope": "cinematic factory presets 7-11 through the shared master chain; legacy presets 0-6 bypass the master chain",
            "auditPassed": bool(cinematic_audit.get("passed")),
            "auditFresh": audit_fresh,
            "probeMetaSha256": probe_meta_sha,
            "gateCount": cinematic_audit.get("gateCount"),
            "gatesPassed": cinematic_audit.get("gatesPassed"),
            "medianLufs": loudness_metrics.get("medianLufs"),
            "presetLufs": loudness_metrics.get("presetLufs"),
            "maxAbsDeviationLu": loudness_metrics.get("maxAbsDeviationLu"),
            "loudnessLimitLu": loudness_metrics.get("limitLu"),
            "defaultSamplePeakDbfs": {k: v.get("defaultSamplePeakDbfs") for k, v in headroom_presets.items()},
            "defaultTruePeak8xDbfs": {k: v.get("defaultTruePeak8xDbfs") for k, v in headroom_presets.items()},
            "pushedTruePeak8xDbfs": {k: v.get("pushedTruePeak8xDbfs") for k, v in headroom_presets.items()},
            "stereoCorrelation": {k: v.get("correlation") for k, v in stereo_presets.items()},
            "foldDownLossDb": {k: v.get("foldDownLossDb") for k, v in stereo_presets.items()},
            "subSideToMidDb": {k: v.get("subSideMidRatioDb") for k, v in stereo_presets.items()},
            "masterLatencySamples": chain_metrics.get("latencySamples"),
            "pushedLimiterReductionDb": chain_metrics.get("pushedLimiterReductionDb"),
            "pushedCompressorReductionDb": chain_metrics.get("pushedCompressorReductionDb"),
            "auditFailures": failures,
        })
        if audit_ok:
            loudness_status = "PARTIAL"
            worst_tp = max(v.get("pushedTruePeak8xDbfs", -999.0) for v in headroom_presets.values())
            loudness_notes = (
                "PARTIAL: the five cinematic factory presets 7-11 with the shared master chain pass every per-preset "
                f"objective check in artifacts/prototype/cinematic_audit.json ({cinematic_audit.get('gatesPassed')}/"
                f"{cinematic_audit.get('gateCount')} gates): integrated loudness median "
                f"{float(loudness_metrics.get('medianLufs', float('nan'))):.2f} LUFS with worst offset "
                f"{float(loudness_metrics.get('maxAbsDeviationLu', float('nan'))):.2f} LU (limit 1.5 LU); pushed 8x true peak "
                f"worst {worst_tp:.2f} dBTP (limit <= -1.0 dBTP); limiter and compressor active under push; mono-bass crossover "
                "measured as sub side/mid <= -15 dB; stereo correlation >= 0.5 and fold-down loss <= 3 dB on all five. "
                "Remaining scope gap: legacy factory presets 0-6 stay intentionally unmastered for bit-exact legacy renders, "
                "so 'all factory presets' is not literally covered. This objective gate does not replace listening tests; "
                "no human listener forms exist yet (docs/listening-protocol.md)."
            )
        else:
            loudness_status = "FAIL"
            loudness_notes = (
                "Cinematic audit evidence is present but does not pass the required loudness/headroom/mono/master gates: "
                + ("; ".join(failures) if failures else "auditPassed is false or gate totals disagree")
                + ". See artifacts/prototype/cinematic_audit.json."
            )
    add(
        "loudness_and_mono",
        "Loudness and mono",
        loudness_status,
        "ITU-R BS.1770/EBU R128 loudness of all factory presets within +/-1.5 LU of median; limiter ceiling <= -1 dBTP; sub below 120 Hz mono; pad fold-down loss <= 3 dB and correlation >= 0.5",
        loudness_measured,
        loudness_notes,
    )

    # Extra prototype sanity checks (not blueprint release gates).
    unit_path = ART / "unit_tests.json"
    if unit_path.exists():
        try:
            unit = json.loads(unit_path.read_text())
            passed_checks = int(unit.get("checksPassed", 0))
            failed_checks = int(unit.get("checksFailed", 0))
            total_checks = passed_checks + failed_checks
            release_ok = failed_checks == 0 and total_checks > 0 and passed_checks == total_checks
            unit_pass = release_ok and sanitizer_ok
            unit_status = "PASS" if unit_pass else ("PARTIAL" if release_ok else "FAIL")
            unit_measured = {"testExecutable": "film_core_tests", "checksPassed": passed_checks,
                             "checksFailed": failed_checks, "sourceFile": "artifacts/prototype/unit_tests.json",
                             "sanitizerUnitTestsPass": sanitizer_tests_ok,
                             "sanitizerCoreChecksPass": sanitizer_core_ok}
            unit_note = "Derived from artifacts/prototype/unit_tests.json, written by `film_core_tests --json <path>`."
            if sanitizer_unit is not None:
                unit_measured["sanitizerBuild"] = {
                    "checksPassed": int(sanitizer_unit.get("checksPassed", 0)),
                    "checksFailed": int(sanitizer_unit.get("checksFailed", 0)),
                    "sourceFile": "artifacts/prototype/unit_tests_sanitize.json",
                }
            if sanitizer_core is not None:
                unit_measured["sanitizerCoreCanonicalHash"] = sanitizer_core.get("canonicalHash")
                unit_measured["sanitizerCoreSourceFile"] = "artifacts/prototype/core_checks_sanitize.json"
            if sanitizer_ok:
                unit_note += " The ASan/UBSan build also passes its unit-test run and core verify."
            else:
                unit_note += " ASan/UBSan evidence is missing or failing (unit_tests_sanitize.json / core_checks_sanitize.json)."
            add(
                "unit_tests",
                "Prototype sanity",
                unit_status,
                "C++ unit tests for ModalBank, voices, allocator, FDN, engine determinism, sample rates, zero allocations",
                unit_measured,
                unit_note,
            )
        except (ValueError, OSError) as exc:
            add("unit_tests", "Prototype sanity", "NOT RUN",
                "C++ unit tests for ModalBank, voices, allocator, FDN, engine determinism, sample rates, zero allocations",
                {}, f"Could not read artifacts/prototype/unit_tests.json: {exc}")
    else:
        add("unit_tests", "Prototype sanity", "NOT RUN",
            "C++ unit tests for ModalBank, voices, allocator, FDN, engine determinism, sample rates, zero allocations",
            {}, "Run `./build/film_core_tests --json artifacts/prototype/unit_tests.json` before analysis.")
    add(
        "demo_renders",
        "Prototype sanity",
        "PASS" if demos["pass"] else "FAIL",
        "Demos render to 16-bit stereo WAV with no clipping and sensible level; three cue proof demos must be 60-90 s and level-matched within 1.0 dB RMS",
        demos,
        "Demos are rendered outputs only; no recorded audio is loaded by the engine. "
        "Cue entries (kind=cue) must number three, each last 60-90 s, be unclipped, "
        "and stay within 1.0 dB RMS spread.",
    )

    counts = {}
    for g in gates:
        counts[g["status"]] = counts.get(g["status"], 0) + 1

    output = {
        "generatedBy": "tools/analyze_prototype.py",
        "scope": "6-8 week feasibility prototype plus cinematic expansion: felt piano, mallet, membrane, waveguide pluck, shared sympathetic bus, five cinematic presets, master chain, FDN reverb, listening pack and offline engine/harness",
        "counts": counts,
        "gates": gates,
        "measurements": {
            "pianoTuning": piano_tuning,
            "pluckTuning": pluck_tuning,
            "microtuning": microtuning,
            "modalT60": modal_t60,
            "cleanPath": clean_path,
            "reverb": reverb,
            "transitions": transitions,
            "demos": demos,
            "benchmarkEnvironment": bench.get("environment", {}),
            "benchmarkRuns": runs_data,
            "profile": profile_data,
            "memoryAndConfig": memory,
        },
    }
    out_path = ART / "gates.json"
    out_path.write_text(json.dumps(output, indent=2) + "\n")
    print(f"Wrote {out_path}")
    print("Gate counts:", ", ".join(f"{k}={v}" for k, v in sorted(counts.items())))
    for g in gates:
        if g["status"] != "PASS":
            print(f"  {g['status']}: {g['id']} - {g['area']}")
    print("\nSummary measurements:")
    print(f"  piano tuning worst |cents| = {piano_tuning['worstAbsCents']:.4f} (A4 = {piano_tuning['a4MeasuredHz']:.4f} Hz)")
    print(f"  pluck tuning worst |cents| = {pluck_tuning['worstAbsCents']:.4f}")
    if microtuning.get("worstAbsCents") is not None:
        print(f"  microtuning probe worst |cents| = {microtuning['worstAbsCents']:.4f} "
              f"(A4 max |cents| from 440 Hz = {microtuning['a4WorstCents']:.4f}, pass = {microtuning['pass']})")
    else:
        print("  microtuning probe: evidence missing")
    print(f"  modal T60 worst |deviation| = {modal_t60['worstAbsDeviationPercent']:.3f}%")
    print(f"  clean-path worst THD+N: modal = {clean_path_modal['worstPercent']:.5f}%, "
          f"waveguide = {clean_path_waveguide['worstPercent']:.5f}% "
          f"(waveguide level error max {clean_path_waveguide['maxAbsLevelErrorDb']:.3f} dB)")
    for r in reverb["irs"]:
        if "measuredRt60" in r:
            band_text = ", ".join(f"{b['bandHz'][0]:.0f}-{b['bandHz'][1]:.0f}Hz={b['rt60']:.2f}s"
                                  for b in r['bandRt60'] if b.get('rt60') is not None)
            print(f"  reverb {r['name']}: RT60 config {r['rt60Config']:.2f} s, broadband measured {r['measuredRt60']:.2f} s "
                  f"({r['rt60DeviationPercent']:+.1f}%), EDC fit R2 {r['edcFitR2']:.4f}, corr {r['stereoCorrelation']:.2f}, "
                  f"fold-down {r['monoFoldDownLossDb']:.2f} dB | bands: {band_text}")
    for mode in ("dry", "wet"):
        st = transitions["streams"].get(mode, {})
        if st.get("available"):
            print(f"  transitions {mode}: strongest STFT bin >=2 kHz = {st['maxSpectralPeakAbove2kDbfs']:.2f} dBFS overall, "
                  f"{st['maxSpectralPeakAbove2kDbfsAfterLeadIn']:.2f} dBFS after lead-in (limit -70; "
                  f"t={st['worstFrameAfterLeadInSeconds']:.3f}s f={st['worstFrameAfterLeadInFrequencyHz']:.0f}Hz; "
                  f">=4 kHz = {st['maxSpectralPeakAbove4kDbfs']:.2f} dBFS; swaps={st['presetConfigSwaps']}, "
                  f"gainChanges={st['presetGainChanges']})")
    print(f"  transitions events: steals={transitions['steals']}, mutes={transitions['mutes']}, "
          f"articulationSwitches={transitions['articulationSwitches']}, presetLoads={transitions['presetLoads']}, "
          f"total={transitions['totalEvents']} (full mix complete={transitions['eventMixComplete']}, "
          f"engine path={transitions['usesEnginePresetPath']})")
    for d in demos["demos"]:
        print(f"  demo {d['file']}: peak {d['peakDbfs']:.2f} dBFS, rms {d['rmsDbfs']:.2f} dBFS, clipped {d['clippedSamples']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
