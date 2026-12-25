#!/usr/bin/env python3
"""Collect three consecutive film_prototype bench runs.

The 20-instance gate requires three consecutive runs. film_prototype bench
writes one JSON file per process, so run it three times, then call:

    python tools/collect_benchmark_runs.py run1.json run2.json run3.json

Run 3 is copied to artifacts/prototype/benchmark.json, and selected rows from
all three runs are written to artifacts/prototype/benchmark_runs.json.
"""

from __future__ import annotations

import argparse
import json
import shutil
from pathlib import Path

KEPT_ROWS = [
    "cinematic_twenty_instances_b256",
    "cinematic_black_tide_16v_b128",
    "cinematic_black_tide_8v_b128",
    "cinematic_suspended_floor_8v_b128",
    "cinematic_ascent_engine_8v_b128",
    "cinematic_passing_front_8v_b128",
    "cinematic_monolith_fall_8v_b128",
    "twenty_instances_b256",
    "twenty_instances_56v_stress_b256",
    "whole_subset_64p16p_b128",
    "whole_subset_96p16p_b128",
    "piano64_32m_48k_b128",
    "piano64_32m_96k_b128",
    "piano64_32m_192k_b128",
    "piano96_32m_48k_b128",
    "piano64_48m_48k_b128",
    "reverb_hall_48k_b128",
    "pluck24_48k_b128",
]
KEPT_FIELDS = [
    "cpuPercent",
    "realtimeFactor",
    "medianCallbackUs",
    "p999CallbackUs",
    "maxCallbackUs",
    "callbacks",
    "engineCallbacks",
    "deadlineMisses",
    "cpuTimeDeadlineMisses",
    "callbackBudgetUs",
    "activeVoicesAtEnd",
    "voices",
    "instances",
    "detail",
]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", nargs=3, help="three consecutive bench JSON outputs")
    parser.add_argument("--out-dir", default="artifacts/prototype", help="artifact directory")
    args = parser.parse_args()

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    runs = []
    for index, path in enumerate(args.runs, start=1):
        data = json.loads(Path(path).read_text())
        by_name = {b["name"]: b for b in data["benchmarks"]}
        entry = {"run": index}
        for name in KEPT_ROWS:
            bench = by_name.get(name)
            if bench is not None:
                entry[name] = {key: bench[key] for key in KEPT_FIELDS if key in bench}
        for required in ("twenty_instances_b256", "twenty_instances_56v_stress_b256"):
            if required not in entry:
                raise SystemExit(f"{path}: missing required scenario {required}")
        runs.append(entry)

    shutil.copyfile(args.runs[2], out_dir / "benchmark.json")
    out = {
        "note": (
            "Three consecutive bench runs on the same shared 2-vCPU VM, showing run-to-run host contention. "
            "artifacts/prototype/benchmark.json is run 3. Selected rows only; full rows live in each run JSON."
        ),
        "runs": runs,
    }
    (out_dir / "benchmark_runs.json").write_text(json.dumps(out, indent=2) + "\n")
    print(f"Wrote {out_dir / 'benchmark.json'} (run 3) and {out_dir / 'benchmark_runs.json'} ({len(runs)} runs)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
