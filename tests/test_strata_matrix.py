"""Keep the published counts and register coverage reproducible."""

import csv
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from strata_matrix import RATES, VELOCITIES, jobs, read_rows, summarize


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
