"""Compile the same instrument for AudioWorklet, then bundle a portable offline studio."""

import argparse
import base64
import csv
import json
import os
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
studio = root / "studio"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--sdk", type=Path, default=os.environ.get("WASI_SDK_PATH"))
parser.add_argument("--build", type=Path, default=root / "build")
parser.add_argument("--bundle-only", action="store_true")
parser.add_argument("--wasm-only", action="store_true")
args = parser.parse_args()
out = args.build.resolve()
out.mkdir(parents=True, exist_ok=True)
wasm = out / "strata.wasm"
if not args.bundle_only:
    if not args.sdk:
        parser.error("Set WASI_SDK_PATH or pass --sdk /path/to/wasi-sdk")
    files = [
        "core/" + x
        for x in ("felt_piano", "percussion", "plucked_string", "sympathetic_bus", "tuning", "modal_bank")
    ]
    files += ["strata/" + x for x in ("instrument", "kinetic", "ensemble", "grains", "space")]
    subprocess.run(
        [
            args.sdk.resolve() / "bin/clang++",
            "-Isrc",
            "-std=c++20",
            "-O3",
            "-flto",
            "-fno-exceptions",
            "-fno-rtti",
            "-msimd128",
            "-mexec-model=reactor",
            "-Wl,--strip-all",
            "-Wl,-z,stack-size=1048576",
            "-Wl,--initial-memory=33554432",
            "-Wl,--max-memory=33554432",
            "studio/bridge.cpp",
            *[f"src/{name}.cpp" for name in files],
            "-o",
            wasm,
        ],
        cwd=root,
        check=True,
    )
if not args.wasm_only:
    catalog = json.loads(subprocess.check_output([out / "strata_catalog"]))
    with (out / "controls.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(
            [
                "NRPN page",
                "NRPN index",
                "VST3 ID",
                "Patch key",
                "Section",
                "Control",
                "Default",
                "Options",
                "Description",
            ]
        )
        for index, p in enumerate(catalog["params"]):
            writer.writerow(
                [
                    83,
                    index,
                    1000 + index,
                    p["key"],
                    p["group"],
                    p["name"],
                    p["init"],
                    p["choices"],
                    p["help"],
                ]
            )
    markup = (studio / "index.html").read_text(encoding="utf8")
    for name in ("style.css", "engine.js", "studio.js", "NOTICES.txt"):
        markup = markup.replace("{{" + name + "}}", (studio / name).read_text(encoding="utf8"))
    markup = markup.replace("{{CATALOG}}", json.dumps(catalog, allow_nan=False).replace("<", r"\u003c"))
    markup = markup.replace("{{WASM}}", base64.b64encode(wasm.read_bytes()).decode())
    target = out / "Strata.html"
    target.write_text(markup, encoding="utf8")
    print(f"{target} ({target.stat().st_size:,} bytes)")
