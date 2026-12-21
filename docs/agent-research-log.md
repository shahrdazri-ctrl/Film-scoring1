# 20-Agent Research Log

This log records how twenty sub-agents worked in four waves of five on 20 December 2026. Each agent had a separate question and returned a research report without editing repository files. The final synthesis is in the [product blueprint](film-scoring-synth-blueprint.md).

## Wave 1 — Film-scoring needs and the existing market

| # | Agent | Question | Core finding | How it shaped the blueprint |
|---:|---|---|---|---|
| 1 | **Film Needs** | What does a professional scoring synth need to do? | Cue work is iterative; delivery needs stems and mix-ready output; the palette needs themes, beds, tension, motion, impacts, low end, and percussion. Expression, recall, automation, and CPU matter as much as timbre. | Set the must-have list and the "complement, don't replace" stance. |
| 2 | **Competitor Scan** | Which existing synths matter and where are the gaps? | Zebra 3/ZebraHZ are the closest scoring benchmarks; Chromaphone 3 is the closest pure-code organic benchmark; broad competitors rely on samples. No leader combines deep modelling, overhead-free scoring work flow, seven consistent macros, and an auditable no-sample policy. | Defined the gap and the product's position between Zebra, Chromaphone, Phase Plant, and a curated scoring work flow. |
| 3 | **Physical Modeling** | How far can pure-code modelling go without samples? | Waveguides and modal banks are strong for plucked strings, felt piano, mallets, metals, membranes, and credible solo bowed strings. Large sections, choir, woodwinds, and full brass are weaker. FDTD and mass-spring networks are too costly for a default polyphonic voice. | Made physical modelling the **Body** lane, not the whole engine, and selected the flagship modelled cores. |
| 4 | **Hybrid Sounds** | How do we make braams, risers, impacts, drones, pulses, and textures without samples? | A small reusable set covers the whole family: tonal stacks, coloured noise, inharmonic resonators, sub, transients, filters, modulation, and algorithmic FX. One-shot gestures should be free-running scenes rather than sample playback. | Produced the hybrid recipe table and the reusable-source logic behind the lane design. |
| 5 | **Expression Control** | How should composers control the synth? | Keep CC1 Dynamics and CC11 Expression independent; map velocity to timbre as well as gain; use MPE, poly aftertouch, keyswitches, legato, and host automation. Articulation can be modelled as base technique × modifiers. | Established the performance model, articulation approach, and later 16-bit internal event model. |

## Wave 2 — Engine, instruments, tone, and space

| # | Agent | Question | Core finding | How it shaped the blueprint |
|---:|---|---|---|---|
| 6 | **Engine Tradeoffs** | Which core architecture is best? | Weighted scoring chose a scoring-first four-layer hybrid (8.35/10) over semi-modular (7.20), physical-model-first (7.10), modular (7.20), and spectral-resynthesis (5.85). Four structured lanes give palette, controllable CPU, and fast presets. | Adopted the four lanes: Harmonic, Body, Digital, Utility. |
| 7 | **Orchestral Hybrid** | How should we cover the orchestra-adjacent palette honestly? | Felt piano, harp, plucked, mallets, timpani, and hybrid chamber strings are strong. Low brass/braam and wordless choir work as hybrid colours. Full orchestral realism and exposed oboe/bassoon/sax are not credible. | Selected flagship instruments, set realism ceilings, and defined the "orchestra-adjacent" promise. |
| 8 | **Percussion Impacts** | How should pure code cover cinematic percussion and impacts? | Membrane modal models excel at bass drum, taiko-like ensembles, timpani, toms, and sub drops. Cymbals, gongs, snare wires, and trailer hits need modal-plus-noise hybrids. Humanise ensembles; sum low end to mono; 8–32 modes for drums, 32–64 sparse modes for metals. | Supplied the percussion recipe table, mode counts, and layering rules. |
| 9 | **Tone Amp Aliasing** | Which tone-shaping choices make a pure-code synth sound polished? | Clean band-limited sources, TPT/ZDF filters, gain staging, loudness consistency, and smooth modulation matter most. Oversample nonlinear stages per voice; use PolyBLEP/additive oscillators; avoid modulating biquads; calibrate nominal voice level around 0.2–0.35. | Defined oscillator anti-aliasing, filters, drive stages, default signal chain, and quality tiers. |
| 10 | **Space FX** | How do we deliver film-grade space without impulse responses? | One tuned 16-line modulated FDN covers Room, Hall, and Plate. Put reverbs and delays on shared buses, not per voice. Stereo stems are the reliable base before immersive formats; no IRs or measured HRTFs. | Set the shared reverb architecture, routing split, and stereo-first output plan. |

## Wave 3 — Control, implementation, work flow, and compliance

| # | Agent | Question | Core finding | How it shaped the blueprint |
|---:|---|---|---|---|
| 11 | **Modulation Engine** | What modulation system does the synth need? | Separate fast per-note expression from slow motion. Seven macros with consistent meaning; per-voice envelopes, MSEGs, LFOs, drift, a compact step engine, and a matrix of active routes. Seed randomness deterministically. | Defined the seven macros, modulation source/target set, and 16-step ostinato engine. |
| 12 | **Plugin Stack** | What stack and formats should a small team use? | C++20 + JUCE 9 under a commercial licence, with DSP in a framework-free core. Ship VST3 + AUv2 first; begin AAX/PACE onboarding in month 1; CLAP is post-launch because JUCE 9 has no native CLAP. | Adopted the stack, code layout, format gate, CI, signing, and release phases. |
| 13 | **Realtime Engine** | How should the audio engine stay fast and stable? | Preallocate voices, use stable note IDs, sample-stamped events, lock-free queues, shared body coefficients, SIMD, denormal/NaN guards, deterministic seeds, and no GPU. Measure voice phases separately and test many instances. | Turned into the real-time rules, tier design, and provisional CPU targets. |
| 14 | **Scoring UX** | How should the UI help composers reach a cue sound fast? | Play, Browser, and Edit come first. Same macros everywhere; browser organized by role; visible signal flow; reversible modulation; dark, scalable, keyboard-accessible UI. Avoid blank modular canvases and nested tab mazes. | Defined six views, the browser/tagging model, visual rules, accessibility, and eight UX rules. |
| 15 | **Pure Code Legal** | What does "no samples" mean, and which licences apply? | Define the rule precisely: no recorded audio, IRs, HRTFs, or sample-derived tables; allow equation/simulation tables and runtime buffers with provenance. Enforce with repo, release, runtime, and licence gates. Verify JUCE 9, VST3 MIT, AAX, and MTS-ESP terms. | Became the pure-code policy, audit gates, claim wording, and licensing table. |

## Wave 4 — Market, content, validation, plan, and red team

| # | Agent | Question | Core finding | How it shaped the blueprint |
|---:|---|---|---|---|
| 16 | **Market Pricing** | Who buys it, how should it be positioned and priced? | Primary buyers are working scoring and hybrid/trailer composers. "No samples" is proof, not the pitch. Price at $199/€199 with a $129 launch, one complete perpetual edition, trial, and education discount. Build four showcase demos. | Set positioning, pricing, licence model, buyers, launch plan, and commercial risks. |
| 17 | **Preset Library** | What library and taxonomy should launch? | Curate around roles, families, articulation, and mood. Proposed 80 presets at MVP and 200 at 1.0; use seven macros, 12–24 hero presets, 10 demo cues, and a strict preset QA checklist. | Defined the role taxonomy, library counts, hero preset names, demo cues, and QA list. |
| 18 | **Validation Plan** | How do we prove it is good before launch? | Combine technical thresholds (aliasing, tuning, T60, stress, determinism, CPU, loudness, mono), 12 scoring cues, expert rubric, blind MUSHRA-style benchmarks, usability tests, a multi-DAW matrix, and a 25–30 composer beta. | Became the validation section, release gates, and stop-ship conditions. |
| 19 | **Roadmap Costs** | What can a small team realistically ship, and when? | About 11–14 months with two full-timers plus contractors. Start with a 6–8 week feasibility prototype. Budget roughly $17k–54k non-salary; founder pay adds $150k–300k. Kill or cut on evidence. | Became the phased plan, staffing, budget, MVP-vs-1.0 table, risks, and first five sprints. |
| 20 | **Red Team** | What could make this fail? | The main dangers are over-scope, overpromising orchestral realism, unproven CPU budgets, and purity loopholes. Cut serial routing, cross-layer modulation, morphing, surround, CLAP, and six-DAW mapping promises from 1.0. Gate AAX and the solo bowed flagship instrument. Ship fewer, better presets and prove the core first. | Forced scope cuts, AAX/solo gates, stereo-first output, the 7-macro decision, preset-size restraint, and the next-step proof gates. |

## Disagreements and how they were settled

- **Macro count:** Agent 11 used seven macros; Agent 14 briefly suggested an eighth ("Drama") or substitutes. Resolved: **seven fixed macros**; CC1/CC11 already cover live intensity and phrase gain.
- **Preset count:** Agent 17 proposed 80 at MVP and 200 at 1.0; Agent 19 proposed 48–64 at MVP and 250–300 at 1.0; Agent 20 argued for 25–30 first. Resolved: **12 prototype, 48–64 alpha, 120 beta, 200 at 1.0, 300 by 1.x**, with 24 hero presets at 1.0.
- **AAX:** Agents 12 and 16 wanted AAX in 1.0; Agent 20 wanted it gated. Resolved: **onboarding starts month 1; AAX ships in 1.0 only after clean-machine Pro Tools validation, otherwise 1.1**.
- **Routing and step engine:** Agent 6 allowed opt-in serial/cross-layer routing; Agent 20 cut it all. Resolved: **parallel lanes only in 1.0; no layer morphing; keep a compact 16-step engine because it reuses existing voices and powers a core sound family**.
- **Solo bowed flagship instrument:** Agents 3, 7, and 17 treated it as a headline; Agent 20 called it the highest-risk flagship. Resolved: **a week-14 quality gate; chamber strings ship regardless, solo bowed ships only if convincing**.
- **Output scope:** Agent 10 called stereo stems Tier 1; Agents 19 and 20 favored stereo-only at launch. Resolved: **stereo-only at 1.0; tested stereo stem buses in 1.1; immersive formats in v2**.
- **Expression maps:** Agents 14, 17, and 19 suggested four to six DAWs; Agent 20 warned against unvalidated claims. Resolved: **Cubase/Nuendo and Logic Pro first; add REAPER and Studio One only after host tests**.
- **Price:** Agent 16 proposed $199/€199 list with $129 launch; no later agent objected. Resolved: **keep it as a proposal to test during beta**.

## Method notes

- Each of the 20 sub-agents had a distinct brief and returned a structured report; none edited repository files.
- One wave-1 agent hit a search-tool argument error during background research. Its report still contained its synthesis and sources; the key facts it covered were re-checked during final source verification where used.
- Key external facts (JUCE 9 licence terms, competitor list prices, VST3 3.8 MIT licence, Chromaphone voice architecture, MTS-ESP licence) were checked against official sources on 20 December 2026.
- Technical links and quantitative targets are starting points for the feasibility prototype, not measured results. The blueprint states clearly which numbers must be validated before being published as claims.
