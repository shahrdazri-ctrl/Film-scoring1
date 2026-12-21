# Blind listening pack (facilitator files)

This folder contains a ready-to-send reviewer pack for the three full 60-90 s
blueprint cue proof demos rendered by the current engine.

## What to send

Send **only the contents of `reviewer/`**. Do not send `answer_key.json` or
this README. The answer key maps each neutral clip ID to its cue title, mood,
instruments, tempo, and source render.

Suggested transfer: compress the `reviewer/` folder, or copy it to a shared
folder, and send only that. Check that no file named `answer_key.json` is in the
transfer.

## What is in the reviewer folder

- `START_HERE.md` - instructions and the 1-5 rating scale.
- `clips/clip_A.wav`, `clips/clip_B.wav`, `clips/clip_C.wav` - three
  anonymous, level-matched 48 kHz 16-bit stereo WAVs. Their assignment to the
  three cues is shuffled by seed.
- `playlist.m3u` - plays the clips in order in most audio players.
- `review_form.md` - printable or editable form with per-clip ratings, notes,
  a ranking, comparison questions, and optional reviewer background.
- `review_form.csv` - the same ratings, notes, ranking, comparison questions
  and background in spreadsheet form (two blocks in one file).
- `checksums.sha256` - SHA-256 hashes for every other file in the folder
  (7 files).

## Suggested review process

1. Recruit 3-5 working composers or sound designers who score for picture.
   Do not tell them how the sounds were made or which instruments are used.
2. Send each reviewer a fresh copy of `reviewer/` and ask them to listen alone,
   at one fixed level, and return the form before discussing the clips.
3. Wait until all forms are returned before opening `answer_key.json`.
4. Tally the four 1-5 scores per clip and the preference ranks. Keep the written
   comments; they are more useful than averages alone.
5. Flag any clip that scores below 3 on "use in a paid cue" or
   "instrument naturalness", and note which instruments or moments reviewers
   called artificial or weak.
6. Reveal the cue titles and goals after all forms are in, then decide whether
   the organic and cue proof gates have enough evidence.

The reviewer clips are the three full-length blueprint cue proof demos
(72.5-80.5 s), level-matched for blind comparison. They use
only the built prototype lanes: felt piano, mallet, membrane, plucked waveguide
and 16-line FDN reverb. The blueprint names the third demo "hybrid action", but
the Harmonic, Digital and Utility lanes are not built; the action demo uses the
four built prototype lanes, so the hybrid proof gate stays open. Use this pack
for blind composer review and record that composer ratings and the separate
12-cue scored proof remain open. The blind pack is only a review aid; it does
not replace the full blueprint proof gates.

## Regenerating and checking

```bash
./build/film_prototype render
.venv/bin/python tools/build_blind_pack.py
.venv/bin/python tools/build_blind_pack.py --check
```

The builder uses seed `0x5EEDC0DE` by default. Pass `--seed N` to
shuffle the clip assignment differently, then rerun `--check`. The builder
checks that the reviewer clips are byte-identical to the source cue renders,
have no clipping, have peaks below 0.90 full scale, and have
RMS levels within 1.0 dB of each other. It also checks that
the reviewer text files contain no cue titles or cue keys.

The builder writes into a temporary folder, validates the complete pack, and
only then replaces the old pack. It refuses to replace a non-empty `--out`
folder that is not an existing pack. `--check` verifies the checksum manifest
covers every reviewer file except itself, the playlist and duration table match
the clips, and the Markdown and CSV forms contain the same required questions.
