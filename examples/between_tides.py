"""Between Tides. An original Strata scoring session, written as a type-1 MIDI file.

Run with Python 3 from the project root. No audio or MIDI input is used.
"""

import math
from pathlib import Path
import random
from struct import pack
import sys

PPQ = 960
rng = random.Random(1244)
tracks = [[]]


def vlq(value):
    result = [value & 127]
    while value >= 128:
        value >>= 7
        result.insert(0, 128 | (value & 127))
    return bytes(result)


def meta(kind, data):
    if isinstance(data, str):
        data = data.encode("ascii")
    return bytes([255, kind]) + vlq(len(data)) + data


def event(track, beat, data):
    tracks[track].append((round(max(0, beat) * PPQ), bytes(data)))


def part(name, program, volume, pan=64):
    track = len(tracks)
    tracks.append([])
    event(track, 0, meta(3, name))
    event(track, 0, [191 + track, program])
    cc(track, 0, 7, volume)
    cc(track, 0, 10, pan)
    return track


def cc(track, beat, controller, value):
    event(track, beat, [175 + track, controller, round(value)])


def edit(track, beat, name, value):
    """14-bit Strata NRPN edits, matching the controls in the studio."""
    parameter = {
        "Bow": 28,
        "Vibrato": 30,
        "Reverb": 49,
        "Decay": 51,
        "Predelay": 53,
        "Legato": 85,
        "Glide": 86,
        "GrainMix": 88,
        "GrainLength": 89,
        "Lookback": 90,
        "Scatter": 91,
        "Interval": 92,
        "Reverse": 93,
        "Drift": 94,
    }
    n = round(value * 16383)
    for number, amount in [
        (99, 83),
        (98, parameter[name]),
        (6, n >> 7),
        (38, n & 127),
        (99, 127),
        (98, 127),
    ]:
        cc(track, beat, number, amount)


def phrase(track, controller, points):
    """Cosine eased controller swells, quantized only at the MIDI boundary."""
    last = None
    for (a, x), (b, y) in zip(points, points[1:]):
        count = round(12 * (b - a))
        for i in range(count + 1):
            v = round(x + (y - x) * (0.5 - 0.5 * math.cos(math.pi * i / count)))
            if v != last:
                cc(track, a + (b - a) * i / count, controller, v)
                last = v


def play(track, time, note, duration, velocity, jitter=0.012):
    start = max(0, time + rng.uniform(-jitter, jitter))
    event(track, start, [143 + track, note, velocity])
    event(track, start + duration, [127 + track, note, 54])


def write(path):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("wb") as out:
        out.write(b"MThd" + pack(">IHHH", 6, 1, len(tracks), PPQ))
        for track in tracks:
            stream = bytearray()
            cursor = 0
            for tick, data in sorted(track, key=lambda e: e[0]):
                stream.extend(vlq(tick - cursor))
                stream.extend(data)
                cursor = tick
            stream.extend(vlq(max(0, 96 * PPQ - cursor)) + meta(47, b""))
            out.write(b"MTrk" + pack(">I", len(stream)) + stream)


def score():
    event(0, 0, meta(3, "Between Tides"))
    event(0, 0, meta(88, bytes([4, 2, 24, 8])))
    for beat, bpm, marker in [
        (0, 78, "Shore"),
        (16, 86, "Lantern"),
        (32, 99, "Crossing"),
        (56, 108, "White water"),
        (76, 90, "Horizon"),
        (84, 71, "Afterimage"),
    ]:
        event(0, beat, meta(81, round(60000000 / bpm).to_bytes(3, "big")))
        event(0, beat, meta(6, marker))

    keys = part("01 Blackwood Felt", 1, 94, 59)
    harp = part("02 Salt Harp", 4, 62, 85)
    bows = part("03 Velvet Arc", 7, 53, 55)
    choir = part("04 Night Choir", 19, 51, 71)
    bass = part("05 Bowed Current", 38, 68)
    motor = part("06 Relay Runner", 30, 49, 66)
    ost = part("07 Threadbare", 9, 45, 46)
    horn = part("08 Distant Signal", 12, 75, 75)
    top = part("09 First Desks", 6, 66, 51)
    drum = part("10 Hide and Ash", 42, 104)
    hit = part("11 Sinkhole", 43, 92)
    lift = part("12 Updraft", 46, 50, 73)
    air = part("13 Tin Constellation", 5, 31, 77)

    # Freeze the inner voices before the piano tune enters. The pitched grains
    # hover over the first two bars, then dissolve into the acoustic strings.
    for name, value in [
        ("GrainLength", 0.55),
        ("Lookback", 0.11),
        ("Scatter", 0.27),
        ("Interval", 6 / 7),
        ("Reverse", 0.74),
        ("Drift", 0.53),
        ("Reverb", 0.39),
        ("Decay", 0.52),
        ("Predelay", 0.26),
    ]:
        edit(keys, 0, name, value)
    cc(keys, 1.54, 69, 127)
    edit(keys, 1.54, "GrainMix", 0.325)
    cc(keys, 7.9, 69, 0)
    edit(keys, 7.8, "GrainMix", 0.09)
    edit(keys, 75.8, "GrainMix", 0.14)
    edit(keys, 75.8, "Interval", 5 / 7)
    edit(keys, 93.3, "GrainMix", 0.34)
    # A continuous lead desk above articulated divisi. Overlap the end of
    # selected notes to drive the transition, then lift for a fresh bow.
    edit(top, 0, "Legato", 1 / 3)
    edit(top, 0, "Glide", 0.095)
    edit(top, 0, "Bow", 0.31)
    edit(top, 0, "Vibrato", 0.36)
    edit(top, 0, "Reverb", 0.36)
    edit(top, 0, "Decay", 0.55)
    edit(horn, 0, "Legato", 1 / 3)
    edit(horn, 0, "Glide", 0.09)
    edit(air, 0, "GrainMix", 0.21)
    edit(air, 0, "Reverse", 1.0)
    edit(air, 0, "Scatter", 0.68)
    edit(air, 0, "Interval", 3 / 7)

    # The open ninth returns at the end with a raised third.
    harmony = [
        (38, 50, 57, 64),
        (34, 50, 57, 65),
        (41, 48, 57, 64),
        (36, 48, 55, 62),
        (38, 50, 57, 64),
        (34, 50, 53, 60),
        (31, 50, 58, 65),
        (33, 52, 55, 62),
        (38, 50, 57, 64),
        (41, 48, 57, 64),
        (34, 50, 57, 65),
        (36, 48, 55, 62),
        (31, 50, 58, 65),
        (34, 53, 57, 62),
        (38, 50, 57, 65),
        (36, 52, 55, 62),
        (34, 50, 57, 65),
        (31, 50, 58, 65),
        (33, 52, 55, 62),
        (38, 50, 57, 64),
        (34, 50, 57, 65),
        (41, 48, 57, 64),
        (36, 48, 55, 62),
        (38, 50, 57, 64),
    ]
    phrase(
        bows,
        1,
        [
            (0, 21),
            (7, 41),
            (14, 24),
            (19, 59),
            (27, 36),
            (32, 65),
            (36, 41),
            (52, 68),
            (57, 85),
            (63, 64),
            (75, 88),
            (77, 53),
            (87, 29),
            (94, 17),
        ],
    )
    phrase(
        choir,
        11,
        [
            (0, 1),
            (10, 60),
            (16, 14),
            (28, 85),
            (32, 38),
            (48, 57),
            (58, 98),
            (66, 69),
            (75, 116),
            (80, 55),
            (94, 0),
        ],
    )
    phrase(
        bass, 11, [(0, 28), (16, 84), (24, 67), (32, 85), (53, 92), (57, 104), (72, 91), (79, 60), (85, 0)]
    )
    phrase(
        top,
        1,
        [
            (0, 20),
            (22, 66),
            (29, 39),
            (34, 62),
            (46, 74),
            (54, 49),
            (57, 84),
            (62, 66),
            (67, 93),
            (69, 70),
            (75, 94),
            (79, 55),
            (85, 20),
        ],
    )
    phrase(
        horn,
        1,
        [
            (15, 26),
            (20, 47),
            (27, 32),
            (31, 61),
            (41, 46),
            (52, 74),
            (57, 68),
            (63, 84),
            (68, 69),
            (75, 99),
            (79, 39),
            (82, 0),
        ],
    )
    phrase(motor, 11, [(20, 12), (32, 86), (47, 63), (54, 110), (61, 89), (74, 112), (76, 0)])
    phrase(ost, 11, [(22, 16), (34, 87), (44, 63), (54, 104), (64, 88), (74, 100), (76, 0)])
    for bar, (low, tenor, mid, high) in enumerate(harmony):
        t = bar * 4
        if bar < 8 or bar >= 19:
            cc(keys, t, 64, 127)
            cc(keys, t + 3.90, 64, 0)
            play(keys, t, low + 12 if bar in (2, 22) else low, 0.99, 74 if bar < 8 else 64)
            play(keys, t + 0.21, mid, 1, 55)
            play(keys, t + 0.78, high, 1, 62)
        if 1 <= bar < 23:
            for j, n in enumerate((tenor, mid, high)):
                play(
                    bows, t - 0.22 + 0.062 * j, n, 4.07, 56 + 4 * j + int(18 * math.sin(bar / 24 * math.pi))
                )
        if bar in (2, 3, 5, 6, 7, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22):
            play(choir, t - 0.32, mid + 12, 4.24, 72)
            play(choir, t - 0.21, high, 4.15, 69)
        if 2 <= bar < 21:
            play(bass, t - 0.05, low, 4.085 if bar % 4 != 3 else 3.76, 72 if bar < 14 else 89)
        if 5 <= bar < 19:
            play(motor, t, low + 12, 3.95, 83, 0)
            # Two displaced accents answer the programmed sixteenths.
            cell = [tenor, mid, high, mid, tenor + 12, high, mid, tenor]
            for j, k in enumerate(cell):
                if bar < 8 and j % 2:
                    continue
                if bar % 4 == 3 and j == 7:
                    continue
                play(ost, t + 0.5 * j, k, 0.26, [89, 58, 71, 92, 62, 74, 84, 66][j])
            if bar % 2 == 0:
                for j, k in enumerate((mid, high, tenor + 12, mid + 12, high + 12)):
                    play(harp, t + 1.75 + j * 0.25, k, 1.65, 65 + 3 * j)
        if 8 <= bar <= 18:
            play(drum, t, low + 5, 1.1, 99 if bar % 2 else 112, 0.004)
            play(drum, t + 1.5, low + 12, 0.32, 70)
            if bar >= 11:
                play(drum, t + 2.75, low + 5, 0.48, 86)
                play(drum, t + 3, low + 12, 0.5, 89)
            if bar in (9, 13, 17, 18):
                for j in range(3):
                    play(drum, t + 3.25 + j * 0.25, low + (12 if j % 2 else 17), 0.2, 68 + j * 9)

    # First statement and return. Pitches and durations expressed in quarter notes.
    for t, n, d, v in [
        (1.58, 69, 1, 75),
        (2.87, 76, 0.7, 80),
        (3.54, 77, 1.5, 71),
        (5.89, 72, 1.25, 73),
        (7.30, 69, 0.67, 63),
        (9.12, 67, 1.5, 76),
        (11.66, 64, 1.3, 63),
        (13.47, 62, 1.6, 66),
        (15.43, 57, 0.45, 57),
        (77.24, 69, 0.75, 76),
        (78.4, 76, 0.9, 85),
        (79.28, 77, 1.5, 67),
        (81.62, 72, 1.8, 77),
        (84.8, 69, 1.45, 72),
        (86.78, 67, 0.91, 59),
        (87.79, 64, 1.1, 66),
        (89.56, 62, 1.4, 62),
        (92.49, 66, 2.84, 49),
        (92.61, 74, 2.7, 45),
    ]:
        play(keys, t, n, d, v)
    for t, n in [(3.63, 65), (7.19, 57), (15.45, 57), (22.54, 62), (54, 65), (78.56, 64), (92.63, 62)]:
        play(air, t, n, 1.8, 62)

    for t, n, d, v in [
        (16, 57, 2.5, 75),
        (18.52, 64, 1.45, 72),
        (20, 65, 2.99, 77),
        (23, 60, 2.4, 78),
        (25.41, 58, 1.54, 72),
        (27.54, 57, 2.9, 75),
        (30.48, 55, 1.25, 64),
        (40, 53, 3.36, 74),
        (43.5, 55, 2, 79),
        (46, 60, 2.54, 80),
        (48.54, 58, 3.4, 78),
        (52.36, 57, 3.4, 84),
        (56, 50, 3.9, 92),
        (60, 52, 2.82, 90),
        (63, 55, 1, 83),
        (64, 57, 3.72, 93),
        (68, 58, 2.62, 88),
        (71, 53, 1, 76),
        (72, 52, 3.58, 99),
        (76, 50, 5, 98),
    ]:
        play(horn, t, n, d + (0.16 if t in (16, 18.52, 20, 23, 60, 63, 71) else 0), v)
    for t, n, d in [
        (22.37, 72, 1.6),
        (24, 74, 2.86),
        (27, 70, 1.3),
        (28.37, 69, 3.41),
        (32, 69, 2.42),
        (34.43, 76, 1.47),
        (36, 77, 2.77),
        (39, 72, 2.29),
        (41.4, 69, 1.57),
        (43, 67, 3.75),
        (47, 64, 0.94),
        (48, 65, 2.76),
        (51, 70, 1.31),
        (52.35, 69, 3.45),
        (56, 74, 2.47),
        (58.52, 81, 1.32),
        (60, 79, 2.97),
        (63, 76, 1.3),
        (64.36, 77, 2.95),
        (67.49, 72, 1.23),
        (68.83, 74, 2.8),
        (72, 76, 1.93),
        (74, 73, 1.95),
        (76, 74, 4.66),
    ]:
        play(
            top,
            t,
            n,
            d + (0.21 if t in (22.37, 27, 34.43, 39, 41.4, 47, 51, 58.52, 63, 67.49, 72, 74) else 0),
            84,
        )
    for t, n in [(28, 62), (52, 69), (72, 64)]:
        play(lift, t, n, 4, 79, 0)
    for t, n, v in [(16, 38, 80), (32, 38, 109), (56, 38, 114), (76, 38, 107)]:
        play(hit, t, n, 2.8, v, 0)


if __name__ == "__main__":
    score()
    write(Path(sys.argv[1] if len(sys.argv) > 1 else "build/between-tides.mid"))
