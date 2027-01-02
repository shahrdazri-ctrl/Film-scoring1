"""Optional independent VST3 integration check using Pedalboard 0.9.26 and NumPy."""

import argparse
from pathlib import Path
import json
import subprocess
from hashlib import sha256

import numpy as np
from pedalboard import load_plugin


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("catalog", type=Path, help="path to the strata_catalog executable")
    args = parser.parse_args()
    path = str(args.bundle.resolve())
    catalog = json.loads(subprocess.check_output([args.catalog.resolve()]))
    bank = catalog["presets"]
    inst = load_plugin(path)
    assert inst.is_instrument
    assert [p["name"] for p in bank] == inst.parameters["strata"].valid_values

    def render(target, note, rate=48000, size=256, controllers=True):
        events = [
            (bytes([144, note, 102]), 0.01),
            (bytes([176, 64, 127]), 0.11),
            (bytes([224, 0, 69]), 0.28),
            (bytes([224, 0, 64]), 0.36),
            (bytes([128, note, 0]), 0.56),
            (bytes([176, 64, 0]), 0.68),
        ]
        # Pedalboard 0.9.26 forwards mapped CCs at block starts. Place
        # them on a shared grid for 128/512, and separately exercise the
        # exact VST3 note offsets across non-divisible block sizes.
        if controllers:
            events = [
                (msg, ((int(t * rate / 512) * 512 + 1) / rate) if msg[0] >= 176 else t) for msg, t in events
            ]
        else:
            events = [e for e in events if e[0][0] < 176]
        pcm = target(events, duration=1, sample_rate=rate, num_channels=2, buffer_size=size)
        assert pcm.shape == (2, rate) and np.isfinite(pcm).all()
        assert 1e-6 < np.max(np.abs(pcm)) < 1, (target.strata, np.max(np.abs(pcm)))
        return pcm

    performances = set()
    for patch in bank:
        inst.strata = patch["name"]
        pcm = render(inst, patch["root"])
        performances.add(sha256(pcm.tobytes()).digest())
    assert len(performances) == 48
    print("All 48 factory programs produced distinct, bounded stereo output.")
    # Exercise the actual files a composer would load in a host without
    # VSTGUI. Compare sound to the same values applied as parameter edits.
    folder = Path(__file__).resolve().parents[1] / "artifacts" / "strata"
    patches = sorted((folder / "Scoring").glob("*.strata"))
    assert len(patches) == 6
    for patch in patches:
        source = dict(row.split("=", 1) for row in patch.read_text().splitlines()[1:])
        direct = load_plugin(path)
        controls = {v.name: v for v in direct.parameters.values()}
        for param in catalog["params"]:
            controls[f"{param['group']} / {param['name']}"].raw_value = float(source[param["key"]])
        preset = load_plugin(path)
        preset.load_preset(str(folder / "VST3-Scoring" / (patch.stem + ".vstpreset")))
        np.testing.assert_array_equal(render(preset, 54, controllers=False),
                                      render(direct, 54, controllers=False), err_msg=patch.stem)
        assert preset.preset_data == direct.preset_data, patch.stem
    print("All six scoring presets matched direct edits in audio and saved state.")

    for rate in [32000, 44100, 48000, 96000, 192000]:
        inst.strata = "Lantern Wake"
        inst.play_dynamics = 67
        render(inst, 60, rate, 127)
        state = inst.raw_state
        other = load_plugin(path)
        other.raw_state = state
        actual = render(other, 60, rate, 127, False)
        assert other.strata == "Lantern Wake" and abs(other.play_dynamics - 67) < 0.1
        control = load_plugin(path)
        control.raw_state = state
        expected = render(control, 60, rate, 512, False)
        np.testing.assert_array_equal(actual, expected)
        other.raw_state = state
        control.raw_state = state
        with_controls = render(other, 60, rate, 128)
        np.testing.assert_array_equal(with_controls, render(control, 60, rate, 512))
        assert np.max(np.abs(with_controls - actual)) > 0.001
        print(f"{rate} Hz · state, 127/512-frame notes and 128/512-frame controls passed")


if __name__ == "__main__":
    main()
