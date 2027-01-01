"""Pack printed Strata stems, channel labels, cue markers and tempo into a DAWproject 1.0 session."""

import argparse
from bisect import bisect_right
import json
from pathlib import Path
import tempfile
import wave
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile


def check(test, message):
    if not test:
        raise ValueError(message)


class Clock:
    """Convert frame timestamps to the arrangement beat grid using the MIDI tempo steps."""

    def __init__(self, spec):
        self.rate = spec["sample_rate"]
        self.division = spec["division"]
        changes = {0: 500000}
        for item in spec["tempo_map"]:
            frame, us = item["frame"], item["us_per_quarter"]
            check(0 <= frame <= spec["frames"] and us > 0, "Invalid tempo point")
            changes[frame] = us
        self.frames, self.beats, self.tempi = [], [], []
        self.exact = []
        for frame, us in sorted(changes.items()):
            beat = self.at(frame) if frame else 0
            # Carry the fractional sample at each grid boundary. Accumulating
            # rounded frame intervals can trim a sample off the final clip.
            exact = (
                self.exact[-1] + (beat - self.beats[-1]) * (60 * self.rate) / self.tempi[-1] if frame else 0
            )
            self.beats.append(beat)
            self.exact.append(exact)
            self.frames.append(frame)
            self.tempi.append(60000000 / us)

    def at(self, frame, snap=True):
        index = bisect_right(self.frames, frame) - 1
        check(index >= 0, "Negative timestamp")
        if self.frames[index] == frame:
            return self.beats[index]
        pos = self.beats[index] + (frame - self.exact[index]) * self.tempi[index] / (60 * self.rate)
        # Undo the sample rounding of MIDI ticks only where there is a nearby
        # tick. Keep the end of the audio and arbitrary SMPTE times fractional.
        if snap and 0 < self.division < 32768:
            nearest = round(pos * self.division) / self.division
            if abs(pos - nearest) * (60 * self.rate) / self.tempi[index] < 0.5:
                return nearest
        return pos


def xml(root):
    ET.indent(root)
    return ET.tostring(root, encoding="UTF-8", xml_declaration=True)


def channel(structure, key, name, color, master=False):
    track = ET.SubElement(
        structure, "Track", contentType="audio", loaded="true", id=f"track{key}", name=name, color=color
    )
    mixer = ET.SubElement(
        track,
        "Channel",
        audioChannels="2",
        id=f"channel{key}",
        role="master" if master else "regular",
        solo="false",
    )
    if not master:
        mixer.set("destination", "channelMaster")
    ET.SubElement(mixer, "Mute", id=f"mute{key}", value="false", name="Mute")
    ET.SubElement(
        mixer, "Pan", id=f"pan{key}", min="0", max="1", value="0.5", unit="normalized", name="Pan"
    )
    ET.SubElement(
        mixer, "Volume", id=f"volume{key}", min="0", max="2", value="1", unit="linear", name="Volume"
    )


def documents(spec, title):
    clock = Clock(spec)
    duration = str(spec["frames"] / clock.rate)
    meta = ET.Element("MetaData")
    ET.SubElement(meta, "Title").text = title
    start = spec.get("start_sample", 0)
    ET.SubElement(
        meta, "Comment"
    ).text = f"Strata stereo prints. BWF origin {start} samples at {clock.rate} Hz."
    project = ET.Element("Project", version="1.0")
    ET.SubElement(project, "Application", name="Strata", version="0.2.0")
    transport = ET.SubElement(project, "Transport")
    ET.SubElement(transport, "Tempo", id="tempo", name="Tempo", unit="bpm", value=str(clock.tempi[0]))
    structure = ET.SubElement(project, "Structure")
    arrangement = ET.SubElement(project, "Arrangement", id="arrangement")
    lanes = ET.SubElement(arrangement, "Lanes", id="lanes", timeUnit="beats")
    colors = ("#dda775", "#93b7b9", "#859dd5", "#c893bb", "#a49dd5", "#8bbe96", "#db9378", "#cfa968")
    check(spec["channels"], "Render again with --stems and --report")
    for part in spec["channels"]:
        key = part["channel"]
        filename = f"ch{key:02d}.wav"
        check(
            1 <= key <= 16 and part.get("stem") == filename, "Missing or invalid stem. Render with --stems."
        )
        name = part["tracks"] or f"{key:02d} {part['first_note_patch']}"
        color = colors[(key - 1) % len(colors)]
        channel(structure, key, name, color)
        lane = ET.SubElement(lanes, "Lanes", track=f"track{key}", id=f"lane{key}")
        clips = ET.SubElement(lane, "Clips", id=f"clips{key}")
        clip = ET.SubElement(
            clips,
            "Clip",
            name=name,
            time="0",
            duration=str(clock.at(spec["frames"], snap=False)),
            contentTimeUnit="seconds",
            playStart="0",
            playStop=duration,
        )
        audio = ET.SubElement(
            clip,
            "Audio",
            id=f"audio{key}",
            timeUnit="seconds",
            duration=duration,
            channels="2",
            sampleRate=str(clock.rate),
        )
        ET.SubElement(audio, "File", path=f"audio/{filename}")
    channel(structure, "Master", "Master", "#adb4ba", True)
    if spec["markers"]:
        markers = ET.SubElement(arrangement, "Markers", id="markers", timeUnit="beats")
        for entry in spec["markers"]:
            ET.SubElement(markers, "Marker", time=str(clock.at(entry["frame"])), name=entry["label"])
    points = ET.SubElement(arrangement, "TempoAutomation", id="tempoMap", timeUnit="beats", unit="bpm")
    ET.SubElement(points, "Target", parameter="tempo")
    for beat, bpm in zip(clock.beats, clock.tempi):
        ET.SubElement(points, "RealPoint", time=str(beat), value=str(bpm), interpolation="hold")
    ids = [node.get("id") for node in project.iter() if "id" in node.attrib]
    check(len(ids) == len(set(ids)), "Duplicate track or channel")
    return {"project.xml": xml(project), "metadata.xml": xml(meta)}


def package(report, stems, output, title, schemas=None):
    spec = json.loads(report.read_text(encoding="utf-8"))
    docs = documents(spec, title)
    if schemas:
        from lxml import etree

        for key, schema in [("project.xml", "Project.xsd"), ("metadata.xml", "MetaData.xsd")]:
            etree.XMLSchema(etree.parse(str(schemas / schema))).assertValid(etree.fromstring(docs[key]))
    files = []
    for part in spec["channels"]:
        path = stems / part["stem"]
        with wave.open(str(path), "rb") as stream:
            check(
                stream.getparams()[:4] == (2, 3, spec["sample_rate"], spec["frames"]),
                f"Format mismatch on {path}",
            )
            stream.setpos(spec["frames"] - 1)
            check(len(stream.readframes(1)) == 6, f"Truncated audio in {path}")
        files.append(path)
    output.parent.mkdir(exist_ok=True, parents=True)
    check(output.suffix.lower() == ".dawproject", "Output must end with .dawproject")
    # Build beside the destination, then publish only a complete, CRC-tested session.
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        name = Path(temp) / output.name
        with ZipFile(name, "w", ZIP_DEFLATED, compresslevel=4) as z:
            for key, data in docs.items():
                z.writestr(key, data)
            for path in files:
                z.write(path, "audio/" + path.name)
        with ZipFile(name) as z:
            check(z.testzip() is None, "Corrupt session archive")
        name.replace(output)
    print(f"{output} · {len(files)} stereo tracks, {len(spec['markers'])} markers")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("stems", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--title")
    parser.add_argument(
        "--schemas",
        type=Path,
        help="Validate both documents using lxml and the Bitwig DAWproject schema directory",
    )
    parser.add_argument("--replace", action="store_true")
    args = parser.parse_args()
    if args.output.exists() and not args.replace:
        parser.error("The destination exists. Pass --replace to overwrite it.")
    package(args.report, args.stems, args.output, args.title or args.output.stem, args.schemas)
