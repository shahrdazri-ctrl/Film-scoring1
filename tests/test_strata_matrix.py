"""Keep the published counts and register coverage reproducible."""

import csv
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from strata_matrix import RATES, VELOCITIES, compare_chords, jobs, read_rows, summarize


class MatrixTests(unittest.TestCase):
    def test_coverage(self):
        for suite, expected, per_note in (("keys", 166320, 5), ("chords", 6804, 9), ("takes", 38880, 5)):
            runs = list(jobs(suite, 0, 60, RATES))
            self.assertEqual(sum(len(run[1]) for run in runs) * per_note * 54, expected)
            self.assertEqual(len(set(run[0] for run in runs)), len(runs))

    def test_velocity_drop_does_not_cross_notes(self):
        rows = [dict(note=n, velocity=v, rate=48000, peak=-10, mono=-1, reduction=0,
                     momentary=-60 + .1 * v + (n - 60) * .25)
                for n in range(21, 109) for v in VELOCITIES]
        # One soft key is accidentally louder than the next velocity layer.
        rows[0]["momentary"] += 3
        report = summarize("keys", 0, "Test", 60, rows)
        self.assertEqual(report["velocity_drops"], 1)
        self.assertEqual(report["max_step_v99_LU"], .25)
        self.assertEqual(report["median_span_LU"], 9.8)

    def test_paired_chord_boundaries(self):
        old = [dict(program=0, rate=48000, note=60 + i, velocity=99, take=0,
                    wheel=110, reduction=2.1, momentary=-18.2) for i in range(4)]
        new = [dict(r, momentary=v, reduction=2) for r, v in
               zip(old, [-18.7001, -18.7, -17.7, -17.6999])]
        report = {r["group"]: r for r in compare_chords(0, "Test", old, new)}
        self.assertEqual(report["similar"]["events"], 2)
        self.assertEqual(report["similar"]["previous_over_2dB"], 2)
        self.assertEqual(report["similar"]["current_over_2dB"], 0)
        self.assertEqual(report["louder"]["events"], 1)
        self.assertEqual(report["quieter"]["events"], 1)
        with self.assertRaises(ValueError):
            list(compare_chords(0, "Test", old, new[::-1]))
        with self.assertRaises(ValueError):
            list(compare_chords(0, "Test", old, new[:-1]))

    def test_malformed_measurements(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "single.csv"
            rows = [[1, 60, v, 0, 48000, -6] for v in VELOCITIES]

            def read(batch):
                with path.open("w", newline="") as f:
                    writer = csv.writer(f)
                    writer.writerow("program note velocity take rate peak".split())
                    writer.writerows(batch)
                return read_rows(path, 1, [60], 48000, 0, False)

            self.assertEqual(len(read(rows)), 5)
            with self.assertRaises(ValueError):
                read(rows[1:])
            with self.assertRaises(ValueError):
                read(rows[:-1] + rows[:1])
            rows[-1][-1] = float("nan")
            with self.assertRaises(ValueError):
                read(rows)
