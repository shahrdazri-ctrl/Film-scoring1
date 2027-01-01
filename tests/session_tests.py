"""DAWproject regression checks. No DAW, third-party packages or live network required."""

import json
from pathlib import Path
import sys
import tempfile
import unittest
import wave
import xml.etree.ElementTree as ET
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strata_session import documents, package


def example():
    # Rounded tempo positions of Between Tides. The last tempo point is
    # 0.4 samples after its exact beat. Copying that rounding error to the
    # end of the music and snapping the tail loses a sample.
    points = [
        (0, 769231),
        (590769, 697674),
        (1126583, 606061),
        (1824765, 555556),
        (2358099, 666667),
        (2614099, 845070),
    ]
    return {
        "division": 960,
        "sample_rate": 48000,
        "frames": 3340860,
        "tempo_map": [{"frame": f, "us_per_quarter": us} for f, us in points],
        "markers": [{"frame": f, "label": f"Mark {n}"} for n, (f, _) in enumerate(points)],
        "channels": [{"channel": 1, "tracks": "Felt & air", "stem": "ch01.wav"}],
    }


class SessionTests(unittest.TestCase):
    def test_exact_tempo_boundaries(self):
        spec = example()
        root = ET.fromstring(documents(spec, "Take 1")["project.xml"])
        beat, elapsed, tempo = 0, 0, 120
        markers = root.findall(".//Markers/Marker")
        changes = root.findall(".//TempoAutomation/RealPoint")
        self.assertEqual(len(markers), 6)
        self.assertEqual(len(changes), 6)
        for change, marker, source in zip(changes, markers, spec["markers"]):
            pos = float(change.get("time"))
            self.assertEqual(pos, float(marker.get("time")))
            self.assertEqual(marker.get("name"), source["label"])
            elapsed += (pos - beat) * 60 / tempo
            self.assertEqual(round(elapsed * 48000), source["frame"])
            beat, tempo = pos, float(change.get("value"))
        length = float(root.find(".//Clip").get("duration"))
        self.assertEqual(round((elapsed + (length - beat) * 60 / tempo) * 48000), spec["frames"])

    def test_packaging(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            report = base / "session.json"
            output = base / "session.dawproject"
            spec = example()
            spec.update(frames=32000, tempo_map=[], markers=[], sample_rate=32000, division=0xE728)
            report.write_text(json.dumps(spec))
            stem = base / "ch01.wav"
            with wave.open(str(stem), "wb") as w:
                w.setparams((2, 3, 32000, 0, "NONE", ""))
                w.writeframes(bytes(32000 * 6))
            package(report, base, output, "A & B")
            with ZipFile(output) as z:
                root = ET.fromstring(z.read("project.xml"))
                self.assertEqual(root.find(".//Clip").get("name"), "Felt & air")
                self.assertEqual(float(root.find(".//Clip").get("duration")), 2)
                self.assertEqual(z.read(root.find(".//File").get("path")), stem.read_bytes())
                self.assertEqual(ET.fromstring(z.read("metadata.xml")).findtext("Title"), "A & B")
            original = output.read_bytes()
            spec["frames"] += 1
            report.write_text(json.dumps(spec))
            with self.assertRaises(ValueError):
                package(report, base, output, "Failed")
            self.assertEqual(output.read_bytes(), original)
            spec["channels"][0]["stem"] = "../ch01.wav"
            with self.assertRaises(ValueError):
                documents(spec, "Outside")


if __name__ == "__main__":
    unittest.main()
