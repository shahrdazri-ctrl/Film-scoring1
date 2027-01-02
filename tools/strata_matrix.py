"""Collect and check per-program results from strata_responses. No external Python dependencies."""

import argparse
import csv
from itertools import product
import math
from pathlib import Path
from statistics import median, pstdev
import subprocess


RATES = (32000, 44100, 48000, 88200, 96000, 176400, 192000)
VELOCITIES = (24, 47, 72, 99, 122)


def jobs(suite, program, root, rates):
    if suite == "keys":
        for rate in rates:
            yield f"grid/{rate}-0-{program}.csv", range(21, 109), rate, 0
    if suite == "chords":
        for take in (0, 29703):
            yield f"chords/{take}-{program}.csv", range(root - 14, root + 11, 4), 48000, take
    if suite == "takes":
        for i in range(1, 25):
            take = (3449 * i) % 65536
            yield f"changes/{take}-{program}.csv", range(root - 14, root + 22, 7), 48000, take


def read_rows(path, program, keys, rate, take, chords):
    """Fail on missing, duplicated, misordered or non-finite measurements."""
    velocities = (72, 99, 122) if chords else VELOCITIES
    wheels = (64, 110, 127) if chords else (None,)
    expected = list(product(keys, velocities, wheels))
    with path.open(newline="") as f:
        rows = list(csv.DictReader(f))
    if len(rows) != len(expected):
        raise ValueError(f"{path} has {len(rows)} measurements. Expected {len(expected)}")
    for i, (row, (note, velocity, wheel)) in enumerate(zip(rows, expected), 2):
        actual = [int(row[k]) for k in ("program", "note", "velocity", "take", "rate")]
        if actual != [program, note, velocity, take, rate] or row.get("wheel") != (
                str(wheel) if chords else None):
            raise ValueError(f"Wrong measurement in {path} on line {i}")
        for k, v in row.items():
            row[k] = float(v)
            if not math.isfinite(row[k]):
                raise ValueError(f"Non-finite {k} in {path} on line {i}")
    return rows


def summarize(suite, program, name, root, rows):
    result = dict(sound=program + 1, name=name, root=root, events=len(rows),
                  peak_dBFS=max(r["peak"] for r in rows), worst_mono_dB=min(r["mono"] for r in rows),
                  max_reduction_dB=max(r["reduction"] for r in rows),
                  reduced_over_2dB=sum(r["reduction"] > 2 for r in rows))
    if suite == "keys":
        levels = {(r["note"], r["velocity"]): r["momentary"] for r in rows}
        notes = range(21, 109)
        by_pitch = [levels[n, 99] for n in notes]
        # Keep the bottom and top octaves here, even for orchestral sections
        # where the very highest and lowest keys are intentional effects.
        result.update(rate=int(rows[0]["rate"]), median_v99_LUFS=median(by_pitch),
                      max_step_v99_LU=max(abs(a - b) for a, b in zip(by_pitch, by_pitch[1:])),
                      median_span_LU=median(levels[n, 122] - levels[n, 24] for n in notes),
                      velocity_drops=sum(levels[n, b] < levels[n, a] - .05
                                         for n in notes for a, b in zip(VELOCITIES, VELOCITIES[1:])))
    if suite == "takes":
        # Group by key and velocity so the spread measures repeat variation.
        groups = {}
        for r in rows:
            groups.setdefault((r["note"], r["velocity"]), []).append(r["momentary"])
        result.update(median_sd_LU=median(pstdev(g) for g in groups.values()),
                      max_spread_LU=max(max(g) - min(g) for g in groups.values()))
    return {k: round(v, 4) if isinstance(v, float) else v for k, v in result.items()}


def compare_chords(program, name, previous, current):
    """Stratify identical performances by their measured change in output level."""
    groups = {"quieter": [], "similar": [], "louder": []}
    fields = ("program", "rate", "note", "velocity", "take", "wheel")
    for old, new in zip(previous, current, strict=True):
        if any(old[k] != new[k] for k in fields):
            raise ValueError(f"Chord events differ for {name}")
        # The driver reports four decimal places. Keep both 0.5000 boundaries
        # inclusive even when subtraction rounds just beyond them.
        delta = round(new["momentary"] - old["momentary"], 4)
        group = "similar" if abs(delta) <= .5 else ("quieter" if delta < 0 else "louder")
        groups[group].append((delta, old["reduction"], new["reduction"]))
    for group, entries in groups.items():
        yield dict(sound=program + 1, name=name, group=group, events=len(entries),
                   median_change_LU=round(median(r[0] for r in entries), 4) if entries else "",
                   previous_over_2dB=sum(r[1] > 2 for r in entries),
                   current_over_2dB=sum(r[2] > 2 for r in entries))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="Keep one directory per build")
    parser.add_argument("--probe", type=Path, help="Render with strata_responses. Omit to inspect saved CSVs")
    parser.add_argument("--scoring", type=Path, default=Path("artifacts/strata/Scoring"))
    parser.add_argument("--suite", choices=("keys", "chords", "takes"), default="keys")
    parser.add_argument("--rates", type=int, choices=RATES, nargs="+", help="Keyboard rates, default 48000")
    parser.add_argument("--compare-to", type=Path, help="Previous chord results folder for a paired report")
    args = parser.parse_args()
    if args.compare_to and args.suite != "chords":
        parser.error("--compare-to needs --suite chords")
    if args.compare_to and args.compare_to.resolve() == args.folder.resolve():
        parser.error("Keep previous and current chord measurements in separate folders")
    if args.rates and (args.suite != "keys" or len(set(args.rates)) != len(args.rates)):
        parser.error("Choose distinct rates for the keys suite only")
    suite = args.suite
    bank = args.folder / "bank.tsv"
    if args.probe:
        probe = args.probe.resolve()
        library = subprocess.check_output([probe, "--list", args.scoring], text=True, encoding="utf-8")
        bank.parent.mkdir(parents=True, exist_ok=True)
        if bank.exists() and bank.read_text(encoding="utf-8") != library:
            parser.error("Program list changed. Choose a fresh output folder")
        bank.write_text(library, encoding="utf-8")
    listing = bank.read_text(encoding="utf-8")
    if args.compare_to and (args.compare_to / "bank.tsv").read_text(encoding="utf-8") != listing:
        parser.error("Cannot pair performances across different program lists")
    sounds = list(csv.reader(listing.splitlines(), delimiter="\t"))
    if [int(row[0]) for row in sounds] != list(range(54)):
        raise ValueError("Expected programs 0 through 53 in bank.tsv")
    report, comparison = [], []
    for program, (_, root, name) in enumerate(sounds):
        all_rows, previous = [], []
        for filename, keys, rate, take in jobs(suite, program, int(root), args.rates or [48000]):
            path = args.folder / filename
            if args.probe:
                path.parent.mkdir(parents=True, exist_ok=True)
                flags = ["--chords"] if suite == "chords" else []
                numbers = (program, program + 1, rate, take, keys[0], keys[-1], keys.step)
                # A rendering run always regenerates the requested measurements.
                with path.open("w") as f:
                    subprocess.run([probe, *flags, *map(str, numbers), args.scoring], stdout=f, check=True)
            rows = read_rows(path, program, keys, rate, take, suite == "chords")
            if args.compare_to:
                previous.extend(read_rows(args.compare_to / filename, program, keys, rate, take, True))
            if suite == "keys":
                report.append(summarize(suite, program, name, int(root), rows))
            else:
                all_rows.extend(rows)
        if all_rows:
            report.append(summarize(suite, program, name, int(root), all_rows))
            if previous:
                comparison.extend(compare_chords(program, name, previous, all_rows))
    for filename, data in [(suite, report), ("chord-comparison", comparison)]:
        if data:
            with (args.folder / (filename + ".csv")).open("w", newline="", encoding="utf-8") as f:
                writer = csv.DictWriter(f, fieldnames=data[0], lineterminator="\n")
                writer.writeheader()
                writer.writerows(data)
    print(f"{suite} · {sum(row['events'] for row in report):,} events across {len(sounds)} sounds")


if __name__ == "__main__":
    main()
