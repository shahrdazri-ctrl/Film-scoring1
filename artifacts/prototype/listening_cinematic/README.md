# Listening pack (facilitator files)

This folder contains a ready-to-send blind listening pack for the five
cinematic sounds rendered by the current engine.

## What to send

Send **only the contents of `reviewer/`**. Do not send `answer_key.json` or
this README. The answer key maps neutral clip IDs to preset names, modes,
source renders and the hidden repeat pairs.

## What is in the reviewer folder

- `START_HERE.md` - instructions, scale anchors and listening advice.
- `clips/clip_01.wav` ... `clips/clip_07.wav` - 7 anonymous,
  loudness-matched, 48 kHz 24-bit PCM stereo WAVs. 5 are unique
  performances and 2 are hidden repeats with fresh TPDF dither.
- `playlist.m3u` - plays the clips in their randomized order.
- `review_form.md` - printable or editable form.
- `review_form.csv` - the same form in spreadsheet-readable form. A blank
  template is returned as-is until a listener fills in a reviewer code and
  scores.
- `checksums.sha256` - SHA-256 hashes for every other file in `reviewer/`.

## Suggested review process

1. Recruit at least 5 working composers or sound designers who score for
   picture. More is better; confidence intervals are reported only when they
   are meaningful.
2. Send each listener a fresh copy of `reviewer/` only. Do not reveal the
   preset names, the repeat count, or how the sounds were made. The instructions
   already disclose that repeats may occur so listeners rate consistently.
3. Ask listeners to return only the completed CSV form (or transcribe the
   Markdown form into the CSV template). Keep the monitoring and level notes.
4. Do not open `answer_key.json` while recruiting or before forms are returned.
5. Score the returned forms with:

   ```bash
   python3 tools/score_listening_pack.py --key artifacts/prototype/listening_cinematic/answer_key.json \
       --forms path/to/reviewer_forms --out artifacts/prototype/listening_cinematic/scores.json
   ```

6. Read `docs/listening-protocol.md` before running the study. It defines the
   scales, the pre-declared decision criteria, duplicate-consistency checks and
   the difference between a pilot and enough evidence to make a release claim.

## Regenerating and checking

```bash
./build/film_cinematic_probe --outdir artifacts/prototype/cinematic \
    --meta artifacts/prototype/cinematic_probe.json
python3 tools/audit_cinematic.py --meta artifacts/prototype/cinematic_probe.json \
    --out artifacts/prototype/cinematic_audit.json
python3 tools/build_listening_pack.py
python3 tools/build_listening_pack.py --check
```

The builder uses seed `0x11C7E4E` by default. Pass `--seed N` to
choose another assignment and `--duplicates N` to change the hidden repeat
count (1-5; at least one hidden repeat is required so repeat consistency can
be measured). `--check` rebuilds the
expected mapping in memory, verifies every reviewer file's checksum, verifies
each WAV is exactly reproducible from the source clip and seed, checks that no
private file leaked into `reviewer/`, and confirms the two forms carry the
same required questions and columns.

## Honest status

This pack can be built and verified today, but no external listener forms have
been collected for this repository snapshot. The audio checks and the scoring
tool are verified; perceptual claims wait on real returns.
