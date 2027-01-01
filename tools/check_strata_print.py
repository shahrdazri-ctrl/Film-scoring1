"""Compare a stereo Strata print and all listed stems using their exact PCM integers."""

import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import struct
import wave

import numpy as np


def check(condition, message):
    if not condition:
        raise ValueError(message)


def metadata(path):
    """Read the timeline independently of the MIDI parser and WAV writer."""
    cues, labels, start = {}, {}, None
    with path.open("rb") as f:
        header = f.read(12)
        check(header[:4] == b"RIFF" and header[8:] == b"WAVE", f"{path} is not a WAV")
        check(struct.unpack_from("<I", header, 4)[0] + 8 == path.stat().st_size, "RIFF size mismatch")
        while chunk := f.read(8):
            tag, n = struct.unpack("<4sI", chunk)
            if tag not in [b"bext", b"cue ", b"LIST"]:
                f.seek(n + (n % 2), 1)
                continue
            body = f.read(n)
            if n % 2:
                f.seek(1, 1)
            if tag == b"bext":
                (start,) = struct.unpack_from("<Q", body, 338)
            if tag == b"cue ":
                (count,) = struct.unpack_from("<I", body)
                check(len(body) == 4 + 24 * count, "Cue point count mismatch")
                for i in range(count):
                    index, frame = struct.unpack_from("<I16xI", body, 4 + 24 * i)
                    cues[index] = frame
            if tag == b"LIST" and body[:4] == b"adtl":
                pos = 4
                while pos < n:
                    sub, size = struct.unpack_from("<4sI", body, pos)
                    if sub == b"labl":
                        (index,) = struct.unpack_from("<I", body, pos + 8)
                        labels[index] = body[pos + 12 : pos + 8 + size].rstrip(b"\0").decode("ascii")
                    pos += 8 + size + (size % 2)
    return start, [(frame, labels[index]) for index, frame in cues.items()]


def pcm(reader, frames):
    data = reader.readframes(frames)
    check(len(data) == frames * 6, "Short audio block")
    b = np.frombuffer(data, np.uint8).reshape(-1, 3).astype(np.int32)
    return b[:, 0] + (b[:, 1] << 8) + ((b[:, 2] ^ 128) - 128) * 65536


def verify(mix, stems, report):
    spec = json.loads(report.read_text())
    paths = [mix] + [stems / channel["stem"] for channel in spec["channels"]]
    frames = spec["frames"]
    expected = [(m["frame"], m["label"]) for m in spec["markers"] if m["frame"] < frames]
    with ExitStack() as stack:
        streams = []
        for path in paths:
            check(metadata(path) == (spec.get("start_sample"), expected), f"Timeline mismatch on {path}")
            reader = stack.enter_context(wave.open(str(path), "rb"))
            check(
                reader.getparams()[:4] == (2, 3, spec["sample_rate"], frames), f"Format mismatch on {path}"
            )
            streams.append(reader)
        for offset in range(0, frames, 32768):
            n = min(32768, frames - offset)
            difference = pcm(streams[0], n)
            for stem in streams[1:]:
                difference -= pcm(stem, n)
            if np.any(difference):
                frame = offset + int(np.flatnonzero(difference)[0]) // 2
                raise ValueError(f"Stem mismatch at frame {frame}")
    print(
        f"{len(paths) - 1} stems sum exactly to {frames} stereo frames. "
        f"Verified {len(expected)} markers and start sample {spec.get('start_sample')}."
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mix", type=Path)
    parser.add_argument("stems", type=Path)
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    verify(args.mix, args.stems, args.report)
