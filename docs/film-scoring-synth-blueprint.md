# The Best Pure-Code Film-Scoring Synthesizer

**Research and product blueprint — 20 December 2026**

> **Film-score synthesis, computed — not played back.**

**How to read this:** Section 1 gives the verdict, the canonical v1.0 scope, and the non-negotiables. Sections 2–11 give the design and evidence. Sections 12–13 cover validation and delivery planning. Section 14 records how the 20 agents' findings were resolved and lists sources. This is a reasoned design hypothesis, not a tested product verdict; the feasibility prototype is the first test.

## Contents

1. [Executive summary](#1-executive-summary)
2. [The brief and what "best" means](#2-the-brief-and-what-best-means)
3. [Market gap and positioning](#3-market-gap-and-positioning)
4. [Product definition and architecture](#4-product-definition-and-architecture)
5. [Sound sources and instrument recipes](#5-sound-sources-and-instrument-recipes)
6. [Factory library and hero presets](#6-factory-library-and-hero-presets)
7. [Expression, modulation, and scoring work flow](#7-expression-modulation-and-scoring-work-flow)
8. [Effects, space, and output](#8-effects-space-and-output)
9. [Interface and user experience](#9-interface-and-user-experience)
10. [Engineering and real-time design](#10-engineering-and-real-time-design)
11. [Pure-code policy and licensing](#11-pure-code-policy-and-licensing)
12. [Validation and release gates](#12-validation-and-release-gates)
13. [Roadmap, budget, and risks](#13-roadmap-budget-and-risks)
14. [Decision log and key sources](#14-decision-log-and-key-sources)

### Terms used in this document

| Term | Plain meaning |
|---|---|
| **Lane** | One sound layer inside a voice. This design has four: Harmonic, Body, Digital, and Utility. |
| **Exciter** | A short pluck, strike, bow, or breath signal that drives a resonator. |
| **Modal resonator bank** | A set of tuned resonators that decay like small virtual objects; it gives a body its pitch, colour, and decay. |
| **Waveguide** | A delay-line model of a string or tube; useful for plucked and bowed strings and wind bores. |
| **FDN** | Feedback delay network: delay loops with mixing and damping that create algorithmic reverb without an impulse response. |
| **MSEG** | Multi-segment envelope generator: a curve with several drawn points that changes a sound over time. |
| **Macro** | One host-automatable control that moves several parameters together. |
| **Hero preset** | One of the 24 launch presets that receives the deepest QA and appears across the demo program. |
| **Flagship instrument** | A major playable modelled or hybrid instrument family in v1.0, such as Felt Piano, Low Brass/Braam, or Wordless Choir. |
| **MPE** | MIDI Polyphonic Expression: per-note pitch, timbre, and pressure over MIDI. |
| **Impulse response (IR)** | A recorded or generated fingerprint of a space or device used by convolution. Forbidden in this product. |
| **DAW** | Digital audio workstation, such as Logic Pro, Cubase, REAPER, or Pro Tools. |
| **VST3 / AUv2 / AAX / CLAP** | Plug-in formats for most DAWs, macOS Audio Units, Pro Tools, and the open CLAP format. |
| **Oversampling** | Running a process at a higher internal rate to reduce aliasing (false high-frequency tones). |

---

## 1. Executive summary

**Build a scoring-first, four-layer hybrid synthesizer with an organic modelled core, and keep it strictly sample-free.** That is the strongest answer to the brief.

The product should help a film, TV, or game composer turn a cue idea into a finished-sounding part quickly. It should complement the sampled orchestra already in the composer's template, not compete with it. It should sound like a coherent instrument, not a collection of modules.

### The recommendation in one paragraph

The instrument has four parallel sound lanes under one expressive, MPE-ready voice. **Harmonic** provides band-limited analogue-style oscillators, additive partial morphing, and unison. **Body** sends procedural exciters through modal resonator banks, with one optional digital-waveguide core for bowed or plucked voices. **Digital** adds FM/PM, phase distortion, hard sync, and oversampling-protected wavefolding. **Utility** adds coloured noise, air, mono sub, and transient weight. A TPT/ZDF state-variable filter is the main filter; one selectable character filter adds ladder, formant, or comb colour. Every preset shares seven host-automatable macros: **Dynamics, Timbre, Air, Motion, Space, Width, and Weight**. A role-based browser, keyswitch articulation, continuous expression, and deterministic offline rendering make it fit real scoring templates. A 16-line feedback-delay-network reverb and a small set of effects run on shared buses. Launch with VST3 on Windows and macOS, AUv2 on macOS, and AAX only after it passes clean-machine Pro Tools validation.

### Decisions at a glance

| Question | Decision | Main reason |
|---|---|---|
| What kind of synth? | Scoring-first four-layer hybrid | Best balance of palette, organic realism, expression, CPU, and usability |
| Is physical modelling the whole engine? | No — the **Body** lane and a few flagship instruments | Full physical modelling is narrow, costly, and weak on sections, pads, and choir |
| What is the pure-code promise? | 100% algorithmic synthesis; no audio samples, impulse responses, or sample-derived wavetables | Clear, testable, and auditable |
| How is it played? | CC1 Dynamics and CC11 Expression kept separate; MPE, poly aftertouch, keyswitch articulation, host automation | Matches how composers already work |
| How is it controlled? | Seven fixed macros with the same direction in every preset | Builds muscle memory across a large template |
| What is the launch scope? | Four parallel lanes, stereo, 200 curated presets, VST3 + AUv2, AAX gated | Proves quality and stability before expanding |
| What is the commercial position? | $199 / €199 regular; $129 / €129 launch; one complete perpetual edition | Sits below Zebra 3 and alongside Chromaphone, Phase Plant, and Pigments list prices |
| What is the realism promise? | "Orchestra-adjacent" and hybrid; credible modelled object voices; solo bowed voice gated on quality | Avoids a comparison pure code cannot win |

### Canonical v1.0 scope

This table is the single authority for what ships at 1.0. Other sections add detail and rationale. If they differ, this table wins and must be updated first.

| Area | In v1.0 | Later, gated, or never |
|---|---|---|
| **Voice engine** | Four parallel lanes (Harmonic, Body, Digital, Utility); main TPT SVF plus one selectable character stage; stereo output; Eco/Studio/Render tiers (96-voice Studio target). | Serial/cross-layer routing and layer morphing (v2); stereo stem buses (1.1 after host tests); 5.1/7.1.4 and ambisonics (v2). |
| **Organic core** | Felt piano; modal mallets, timpani, plucked, and harp family; hybrid chamber strings; hybrid low brass/braam; wordless formant choir. | Solo bowed string is a **gated v1.0 candidate** (must pass the week-14 quality gate, otherwise 1.1). Solo horn/trumpet, wind solos, and spectral/grain motion FX are later. |
| **Expression and tuning** | Seven macros; separate CC1/CC11; velocity, release velocity, CC74, pressure, poly aftertouch, MPE, pitch bend, sustain; keyswitch and on-screen articulation; `.scl`/`.kbm` import; host automation. | MTS-ESP client and MIDI 2.0 (post-1.0); VST3 Note Expression later. Expression maps for Cubase/Nuendo and Logic Pro only after host validation; REAPER/Studio One maps later. |
| **Modulation** | Amp ADSR, filter envelope, two assignable 8-stage envelopes, two 16-point MSEGs, four per-voice LFOs, two global LFOs, deterministic drift, 16-step ostinato engine; 24 per-voice and 8 global routes. | Cross-lane FM/AM and snapshot interpolation (v2). |
| **Effects** | 16-line FDN Room/Hall/Plate; tempo-synced delay; chorus/ensemble; drive stages; tone EQ; mono bass below 120 Hz; true-peak safety limiter. | Shimmer, freeze/reverse, phaser, flanger, bit-depth/sample-rate reduction, transient shaper (post-1.0, gated). |
| **Content and UI** | 200 curated presets including 24 hero presets; six views; MIDI Learn, undo/redo, A/B compare; 10-cue demo program. | 300 presets by v1.x; expansion packs; advanced routing editor. Audio import and sample/wavetable import: never. |
| **Formats and systems** | VST3 on Windows/macOS; AUv2 on macOS; Windows 10/11 x64; current and previous macOS on Apple Silicon and Intel. **AAX gated:** ships in 1.0 only if clean-machine Pro Tools validation passes; otherwise 1.1. | CLAP, Linux, AUv3 (post-1.0). |
| **Release proof** | Technical test harness, 12 scored cues, expert blind review, 25–30 composer beta, accessibility pass, clean-machine signed installers. | Stem/surround validation only when those features ship. |

### Non-negotiables

1. **The sound has to be good without samples.** The organic core must pass blind review by working composers: the felt piano, the modal percussion/plucked family, and the hybrid chamber/low-brass/choir sounds. The solo bowed voice has its own quality gate and ships only if it passes. If the core fails, fix the models before adding features.
2. **The pure-code rule must be true in the installer.** A provenance manifest and release audit guard every table, preset, and effect buffer.
3. **CPU claims must be measured.** "96 voices" is a design target, not marketing copy, until the benchmark passes on the reference machine.
4. **No overclaiming.** The product does not replace orchestral libraries, sing lyrics, run unlimited polyphony, or render Dolby Atmos.

---

## 2. The brief and what "best" means

### 2.1 The brief

Build the best possible synthesizer for film-score work using **pure code and no samples**.

The work is cue-based and iterative. Music is written to picture, revised when picture changes, and delivered in stems and sometimes surround formats. Composers work inside a large template and may run dozens of instrument instances. They need sounds that are quick to find, expressive to play, stable to recall, and mix-ready enough to survive a revision.

A professional scoring synth therefore has to cover two jobs:

1. **Core dramatic voices:** warm strings and pads, solo leads, low brass-like power, choir-like textures, keys, bells, low end, and orchestral percussion.
2. **Cinematic sound design:** tension beds, drones, pulses, braams, risers, whooshes, impacts, sub drops, metallic textures, and evolving atmospheres.

Film scores also need **themes**. A bank of textures without playable melodic voices is not enough.

### 2.2 The pure-code constraint

In this document, **pure code** means:

- No recorded or captured audio files, loops, one-shots, or multisamples.
- No measured or pre-rendered impulse responses, convolution tails, or HRTFs.
- No wavetables or spectral tables derived from recorded audio.
- Every audio value comes from code, parameters, equations, or simulations with no audio input.

Procedurally generated tables, analytic modal ratios, runtime delay/reverb buffers, and factory presets made only of parameter and sequence data are allowed. Section 11 gives the full auditable policy.

### 2.3 Weighted decision criteria

A design choice counts as "best" only if it scores well across the whole job:

| Criterion | Weight | What it measures |
|---|---:|---|
| Scoring palette | 25% | Can it cover themes, beds, tension, motion, impacts, low end, percussion, and acoustic-adjacent sounds? |
| Expression and playability | 20% | Dynamics, timbre, articulation, legato, MPE, microtuning, and natural response |
| Organic realism | 15% | How convincing are keys, plucked strings, mallets, membranes, metal, and solo bowed voices? |
| Real-time performance | 15% | CPU, memory, stability, latency, and offline rendering |
| Work flow and usability | 15% | Speed to a useful sound, consistency, articulation mapping, recall, and mix fit |
| Distinctiveness and honesty | 5% | A clear product identity with claims that survive review |
| Implementation risk | 5% | Can a small team build, test, and maintain it? |

### 2.4 What pure synthesis can and cannot deliver

Pure-code synthesis is strongest where the physics is well behaved and the ear expects an object rather than a room full of players:

- **Strong:** plucked strings, harp, felt piano, electric-piano-style tines, mallets, bells, anvils, membranes, timpani, bass drums, toms, solo bowed strings with careful control, and sub drops.
- **Workable with hybrid layers:** chamber string ensembles, low brass and braam-like sounds, wordless choir, cymbals, gongs, snare wires, large drum ensembles, and trailer hits.
- **Weak or out of scope for 1.0:** recorded-orchestra realism, large exposed string/brass/woodwind sections, oboe/bassoon/saxophone solos, natural solo voice, lyrics, and realistic concert-grand detail in exposed passages.

The product should be honest about this line. "Orchestra-adjacent" is a useful description for hybrid colours. It is not a promise of orchestral realism.

---

## 3. Market gap and positioning

### 3.1 What already exists

Prices are public list prices seen on official stores or maker pages on 20 December 2026. Sales, tax, and currency change them.

| Product | Engine and identity | Price seen | Strength for scoring | Gap against this brief |
|---|---|---|---|---|
| **Zebra 3** | Semi-modular hybrid: wavetable, additive, FM, filters, exciters, modal resonators | €249 | Deep scoring workhorse; 1,200+ presets; CLAP/AU/AAX/VST3; physical-modelling tools | General semi-modular instrument; scoring flow and curated role-based library are left to the user |
| **Zebra Legacy** (Zebra 2 + ZebraHZ) | Semi-modular hybrid | €99 | Famous film-scoring pedigree and value | Older engine; not scoring-first; competes hard on price |
| **Chromaphone 3** | Modal/object physical modelling: 8 resonator types, 2-voice multitimbral; no sampling or wavetables | $199 list; $99 holiday sale | Excellent organic mallet, plucked, drum, and metal tones | Two-voice architecture and narrow palette cannot be a main scoring synth |
| **Phase Plant** | Semi-modular: analogue, wavetable, sample, granular, noise, snap-in effects | $199 list; $99 sale; $9.99/month subscription | Deep modulation, routing, and evolving textures | Blank-canvas complexity; sample and granular sources are outside the brief |
| **Pianoteq 9** | Physical modelling piano and instruments | $139 Stage / $269 Standard / $399 Pro | Proof that pure-code modelled keys can be commercially strong; small footprint | Focused on keys; not a scoring workstation |
| **SWAM Violin** | Bowed-string physical modelling with continuous bow controls | $99 (Solo Strings bundle $339) | Expressive solo strings; proof of real-time waveguide quality | Solo instrument; not a hybrid scoring instrument |
| **Omnisphere 3** | Hybrid synth engine plus a very large sample library | $499 | Fast cinematic discovery and huge palette | 64 GB library and sample-dependent identity fail the pure-code rule |
| **Serum 2** | Wavetable, sample, multisample, granular, spectral; three main oscillators | $249 | Strong sound design and modulation | Sample-based modes are outside the brief; not scoring-first |
| **Pigments** | Multi-engine: virtual analogue, wavetable, sample/granular, harmonic, modal physical modelling | $199 list; $99.99 sale seen | Broad palette and friendly modulation | Not scoring-first; sample and granular content is outside the brief |
| **Surge XT** | Free, open-source hybrid synth | Free | Strong value benchmark; MPE and wide library | Dense interface; not a scoring-first, deep-modelling instrument |

### 3.2 The gap

No leading commercial instrument is all of these at once:

1. **Strictly sample-free** — not just sample-free in some modes.
2. **Scoring-first** — organised by dramatic role, expression, articulations, and cue work flow.
3. **Deeply organic** — modal and waveguide models as a real voice engine, not a side effect.
4. **High-polyphony and template-friendly** — measured limits, deterministic renders, low overhead.
5. **A coherent instrument** — one set of macros and one voice model across keys, strings, percussion, hybrid textures, and synth sounds.

Zebra 3 and Zebra Legacy are the closest scoring benchmarks. Chromaphone 3 is the closest pure-code organic benchmark. Phase Plant and Pigments show the modulation and multi-engine bar. Omnisphere sets the speed-of-discovery bar. Surge XT sets the value floor. The proposed instrument sits between them: **ZebraHZ-style scoring power, Chromaphone-style organic modelling, and a curated scoring work flow, with zero samples.**

### 3.3 Positioning

**Sharpest statement:**

> **Film-score synthesis, computed — not played back.**
> A scoring-first, four-layer hybrid instrument: cinematic and orchestra-adjacent sounds, articulation and MPE control, and algorithmic spaces. No samples. No sample library to load.

**"No samples" is the proof, not the whole sales pitch.** Composers buy outcomes: fast cue-ready sounds, reliability in a template, distinctive hybrid tones, and modelled voices they can shape. Lead with the sound and the work flow; make the pure-code fact the reason to trust and choose it.

### 3.4 Who buys it

| Segment | Role | What they pay for |
|---|---|---|
| Working film, TV, and game composers; hybrid and trailer composers | **Primary** | Cue-ready palette, expression maps, reliable automation, CPU discipline, and textures their sample libraries do not make |
| Assistant composers, producers, and sound designers in cinematic pop, ambient, and electronic music | Secondary volume | Presets, modulation depth, evolving beds, pulses, and brand/community |
| Students and emerging composers | Funnel | Accessible price, strong presets, education discount |
| Linux and anti-dongle users | Niche advocates | Native Linux later, small install, offline licence |

### 3.5 Price and licence proposal

These are proposals to test, not proven prices.

- **Regular price:** $199 / €199 plus local tax.
- **Launch price:** $129 / €129 for the first 60 days.
- **One complete edition:** no Standard/Pro feature split at launch. All lanes, effects, mixer, articulation tools, and factory sounds are included.
- **Perpetual licence:** three machine activations, offline activation, no dongle or iLok requirement. AAX signing is not copy protection.
- **Trial:** 30 days, full sound, saving disabled.
- **Updates:** free through 1.x; later paid 2.0 upgrade at $49–$79 with a grace period for recent buyers.
- **Education:** 40% off with verification. **Crossgrade:** 25% off for verified owners of paid competing synths after 3–6 months.
- **Expansion packs:** $29–$39 from month 4–6, curated by role.
- **Sales floor:** hold promotional prices at about $149 after launch. Avoid permanent $99 pricing.

### 3.6 Go-to-market

**Before launch (8–12 weeks):**

- Recruit 20–30 working composers for a private beta.
- Build four showcase audio demos using the product alone: epic hybrid action with stems, intimate drama, thriller tension, and a mix-context cue beside a standard orchestral library.
- Publish 8–10 short "one preset, one macro" videos, one 20-minute deep dive, a CPU benchmark, an installed-file-size receipt, and a blind listening demo.
- Explain what "pure code" means in plain words. Do not imply full orchestral realism.

**Launch:** sell direct first, then through established music-software resellers. Use a merchant-of-record checkout for global tax. Run a launch stream and a 30-day trial. Send review units to film-scoring educators, newsletters, composer communities, and audio forums. Offer affiliates 20–30%.

**After launch:** ship the gated AAX/CLAP/stem work, add curated packs every 4–6 months, publish composer case studies, run a scoring-cue challenge, and add a free "Stage" edition (macros and factory presets, no saving) later as a funnel. Do not ship Stage at launch.

### 3.7 Commercial risks

1. **Value benchmarks are brutal.** Zebra 3, Zebra Legacy, and free Surge XT already exist. The first three seconds of every demo must sound distinctive.
2. **The factory library decides the review.** A weak library kills the product before the engine is judged. Budget for paid sound designers and real mixing.
3. **Orchestral expectation backlash.** Say "orchestra-adjacent" and show hybrid use. Do not let artwork, demos, or copy suggest a sampled orchestra.
4. **Host trust.** One crash, failed recall, or bad AAX build damages a composer's template reputation quickly.
5. **Price compression.** Frequent $99 sales elsewhere make $199 fragile. Hold the sales floor.
6. **Claim risk.** One sample-derived table or measured IR invalidates the brand.
7. **Niche ceiling.** Direct scoring-composer revenue is modest. Resellers, packs, education, and a broader cinematic-producer audience are needed for growth.

---

## 4. Product definition and architecture

### 4.1 Why four lanes beat the alternatives

Five architectures were compared against the weighted criteria.

| Candidate | Weighted score | Verdict |
|---|---:|---|
| **Four-layer hybrid** | **8.35 / 10** | **Chosen.** Clear jobs per lane, controllable CPU, fast presets, strong hybrid layering |
| Semi-modular routing | 7.20 | Deep, but pushes patching work onto the composer and makes QA and CPU prediction harder |
| Physical-model-first + hybrid ensemble | 7.10 | Best organic identity but costly, weak on choir, pads, and sections; use its physics as the Body lane instead |
| Modular multi-engine workstation | 7.20 | Can make everything, but becomes a platform and loses time-to-first-result |
| Spectral-resynthesis / granular core | 5.85 | Good for textures, poor at crisp attacks, stable tonal playing, and predictable dynamics |

Scores are decision aids from the architecture review, not laboratory measurements.

### 4.2 The four lanes

| Lane | Main sources | What it owns | Guardrail |
|---|---|---|---|
| **Harmonic** | Band-limited saw, pulse, triangle, sine; additive partial morphing; unison up to 9 voices | Warm beds, string-like ensembles, pads, analogue-style polysynth tones, low-brass stacks | Low end sums to mono; alias control on all high-note content |
| **Body** | Procedural exciter (pluck, mallet, bow, breath) → modal resonator bank; optional digital-waveguide string/tube core; procedural body filter bank | Felt piano, harp, plucked strings, mallets, bells, metals, membranes, timpani, solo bowed voices, hybrid string bodies | 8–32 modes for drums, 24–48 for tonal bodies, 32–64 sparse modes for metals; share large bodies across ensemble voices |
| **Digital** | FM/PM pairs, phase distortion, hard sync, wavefolder | Glass, metal, brass bite, bright plucks, sci-fi leads, trailer edge | 2×–4× oversampling or ADAA; 4×–8× only for heavy wavefolding and high-index FM |
| **Utility** | White/pink/brown/blue noise, breath/bow air, mono sine sub, transient click | Weight, air, impact, sub drops, whoosh and riser bodies, percussion sizzle | Sub below 120 Hz stays mono and phase-aligned; noise is high-passed when it would mask dialogue |

The lanes are full generators with their own envelope, tone filter (high-pass/low-pass), drive, level, pan, width, and sends. They are not four simple waveform slots.

### 4.3 Signal flow

```text
MIDI 1.0 / MPE / poly aftertouch / host automation
                       │
             sample-accurate events
                       │
┌──────────────────────▼──────────────────────┐
│              One expressive voice            │
│  stable note ID · tuning · glide · legato    │
│  ┌────────────┐ ┌────────────┐               │
│  │ HARMONIC   │ │ BODY       │               │
│  │ VA+additive│ │ exciter→   │               │
│  │ + unison   │ │ modal/WG   │               │
│  └─────┬──────┘ └─────┬──────┘               │
│  ┌─────┴──────┐ ┌─────┴──────┐               │
│  │ DIGITAL    │ │ UTILITY    │               │
│  │ FM/PD/sync │ │ noise/sub/ │               │
│  │ /fold      │ │ transient  │               │
│  └─────┬──────┘ └─────┬──────┘               │
│        └──────┬───────┘                      │
│   lane envelope, tone filter, drive, pan     │
│        ┌──────▼───────┐                      │
│        │  Voice sum   │                      │
│        └──────┬───────┘                      │
│   main TPT/ZDF SVF → optional character stage│
│   voice drive (oversampled) → amp/pan/width   │
└───────────────┬──────────────────────────────┘
                │ dry + sends
     ┌──────────▼──────────┐
     │ Shared FX buses     │
     │ Room/Hall/Plate FDN │
     │ tempo delay · chorus│
     │ tone EQ · mono bass │
     │ safety limiter      │
     └──────────┬──────────┘
                ▼
        stereo output (v1.0)
```

In v1.0 the four lanes run in **parallel** only. Serial lane feeds, layer-to-layer FM/AM, layer morphing, and snapshot interpolation are post-1.0 features; they add routing complexity, QA cost, and preset-support risk.

### 4.4 Filters and tone stages

- **Main filter:** topology-preserving (TPT/ZDF) state-variable filter with low-pass, high-pass, band-pass, notch, and peak modes, 12/24 dB slopes. It stays tuned and stable under fast modulation; older Chamberlin-style SVFs do not.
- **Character stage:** one selectable second stage — nonlinear TPT ladder, multi-band formant bank, or comb/all-pass bank. Each has a mix or bypass with click-free switching.
- **Lane tone:** simple high-pass and low-pass before the voice sum, plus per-lane drive. This keeps pads clean and lets percussion isolate its body.
- **Avoid:** modulating plain biquads for fast filter sweeps; use them only for static EQ and crossovers. Smooth cutoff, resonance, and gain at control rate or audio rate.

### 4.5 Oscillator and anti-aliasing policy

- Use 4th-order PolyBLEP or additive harmonics for saw, pulse, triangle, and formant-rich sources.
- Use additive/band-limited oscillators for low notes and for any upper partials that would fold.
- FM/PM, hard sync, wavefolding, and high-index modulation are band-limited or oversampled per voice. Master-bus oversampling alone cannot remove aliasing created earlier.
- Unison uses 5–9 detuned voices, a warm low-pass tilt, 2–5 cents spread, deterministic phase initialisation, and mono summing below about 100–120 Hz.
- Drift uses slow 1–4 cent pitch wander and small cutoff or envelope-time offsets, seeded by a stable hash of preset and note/event ID. No wall-clock randomness in DSP paths.

### 4.6 Default voice path and gain staging

1. Sources: oscillators, noise, exciter, modal bank, sub.
2. Lane tone, envelope, drive, level, pan, and send gains.
3. Voice sum with velocity and expression response.
4. Main TPT SVF, then character stage.
5. Post-filter drive at 2× oversampling (Studio); DC block; output trim.
6. Amp/expression gain, pan/width, mono-bass crossover.
7. Shared FX sends; master tone/EQ, glue compression if enabled, true-peak safety limiter at −1 dBTP.

Nominal voice level sits around 0.2–0.35 of full scale so light drive stays musical. Drive changes are gain-compensated. Presets are matched by perceived loudness as well as peak.

### 4.7 Voice capacity and quality tiers

These are **targets to measure**, not promises. The prototype must set final per-preset limits.

| Tier | Voice cap target | Oversampling and modal detail | Intended use |
|---|---:|---|---|
| **Eco** | 64 | Base rate; ADAA or 2× only on key nonlinear stages; 16–24 modes; lighter reverb | Laptop tracking and dense templates |
| **Studio (default)** | 96 | 2×–4× on nonlinear voice stages; 24–48 modes; 16-line FDN; 4× limiter | Normal composition |
| **Render** | 160 | 4×–8× for extreme fold/FM; full modal counts; denser, longer reverb | Offline bounce |

Tiers change only aliasing, modal accuracy, reverb density, and voice cap. Tuning, envelope timing, modulation, and preset loudness stay the same. Tier changes are allowed only when transport is stopped or through a short crossfade.

### 4.8 Model sharing

An eight-player string ensemble built from eight full waveguide bodies is too expensive and usually sounds worse. Use **two modelled desk voices plus 4–8 detuned harmonic/additive voices**, with shared body coefficients, independent slow drift, bow noise, and ensemble spread. Share read-only modal/body tables across players while each player keeps its own excitation, tuning offset, and envelope state. Shared bodies also cut cache pressure and CPU.

---

## 5. Sound sources and instrument recipes

### 5.1 Instrument coverage map

| Instrument family | Best pure-code method | Realistic ceiling | v1.0 role |
|---|---|---|---|
| **Felt piano** | Modal stiff strings + nonlinear hammer pulse + felt-controlled high-frequency roll-off + procedural soundboard bank | Strong; soft attack hides missing bright detail | Flagship modelled instrument |
| **Concert grand piano** | Higher mode count and brighter hammer/body detail | Useful, but exposed classical passages show limits against Pianoteq or sampled grands | Secondary preset; no flagship realism claim |
| **Solo bowed string** | Digital waveguide string + nonlinear friction bow + bow speed/force/position + procedural body bank + bow noise | Credible expressive solo with continuous control | Flagship if prototype passes blind review |
| **Chamber string ensemble** | Hybrid: 2 modelled desk voices + 4–8 detuned band-limited harmonic voices + shared body + ensemble FX | Warm, wide, cinematic; not a recorded section | Hybrid flagship, with sustain, spiccato/marcato, tremolo, pizzicato |
| **Harp and plucked strings** | Waveguide or modal string + pluck-position filtering + per-partial decay + body bank | High; one of pure code's strongest areas | Core modelled family |
| **Mallets, bells, and struck metal** | Exciter → inharmonic modal bank + short noise; 8–32 modes per voice | High | Core modelled family |
| **Cymbals and gongs** | Sparse inharmonic modal bank + dense procedural high-frequency cluster + mild nonlinear shaping + late-blooming upper clusters for gongs | Convincing as cinematic instruments; not literal physics | Hybrid percussion presets |
| **Timpani and membranes** | Circular-membrane modal bank + stiffness/shell coupling + tension-dependent pitch drop + mallet noise + damping | High | Core modelled family |
| **Taiko, bass drum, toms, snare** | Humanised multi-drum membrane models; snare adds coupled membranes and shaped wire noise | Taiko and bass drum strong; snare wires need noise shaping | Percussion presets |
| **Low brass and braams** | Detuned saw/pulse stack + sine sub + brass formants (600–1,200 Hz and 2–4 kHz) + breath noise + asymmetric drive + onset scoop | Strong as hybrid low brass/braam; not a realistic trombone section | Signature hybrid family |
| **Solo horn/trumpet** | Waveguide bore + lip-reed excitation | Possible in a later release; not a launch claim | Post-1.0 if proven |
| **Flute/clarinet-like pipes** | Waveguide bore with breath/reed excitation | Useful solo colour; oboe, bassoon, and sax are weaker | Later; blend winds into textures at launch |
| **Wordless choir** | Glottal/additive harmonic source → five-formant vowel morph filter + breath noise + decorrelated ensemble layers | Convincing cinematic texture; no lyrics or realistic solo singer | Signature hybrid texture |
| **Synth pads, basses, leads, plucks, keys** | Harmonic lane + Digital lane + Utility + modulation | Full range | Core synth library |

### 5.2 Flagship recipe: felt piano

- **String model:** modal bank with slightly inharmonic partials, 24–48 modes per note as a starting range. Higher partials decay faster.
- **Hammer:** short nonlinear force pulse; velocity raises hammer hardness and high-frequency excitation. Felt control lowers high-frequency hammer energy before the string bank.
- **Body:** procedural soundboard/body filter bank shared across notes; sympathetic coupling through a shared resonator bank, not a full model per string.
- **Controls:** felt/hardness, hammer position, lid/body tone, pedal, sympathetic amount, release damping, microtuning.
- **Target:** 64–96 voices in Studio with measured modal counts; benchmark before fixing the limit.
- **Why it is the first flagship instrument:** film scoring uses intimate felt piano constantly, and the soft attack hides the detail a pure-code piano cannot yet match.

### 5.3 Flagship recipe: solo bowed string

- **Core:** digital waveguide string with fractional-delay tuning, loop loss/dispersion, and a nonlinear friction-junction bow model.
- **Inputs:** bow velocity, bow force, and bow position, driven by Dynamics, pressure, and Timbre/Y; body bank models the instrument body without measured impulse responses.
- **Texture:** bow noise driven by velocity and bow pressure; vibrato is a dedicated per-note LFO, not an automatic side effect of Dynamics.
- **Articulations:** legato/sustain, short spiccato burst, tremolo (irregular 8–13 Hz friction/noise modulation), pizzicato switching to a plucked waveguide/modal core.
- **Controls:** dynamics, bow position, bow noise, rosin, vibrato rate/depth, portamento, body tone, width.
- **Target:** 16–24 solo voices per instance as a starting target.
- **Gate:** if the prototype cannot pass a composer usability review by week 14, ship the hybrid chamber strings as the flagship ensemble and keep solo bowed for 1.1.

### 5.4 Ensemble, brass, and choir recipes

**Chamber strings:** two modelled desk voices plus 4–8 detuned Harmonic voices, independent drift, staggered bow attacks, bow noise, shared body response, and ensemble chorus. For spiccato, use a short friction burst into a damped body; for tremolo, irregular friction/noise modulation; for pizzicato, route to a plucked model.

**Low brass / braam:** 3–6 detuned saw or pulse layers across one or two octaves, a mono sine sub, parallel formant peaks near 600–1,200 Hz and 2–4 kHz, breath noise, asymmetric saturation, and a short downward pitch scoop at onset. Keep the sub mono and high-pass the stereo stack around 120 Hz. Treat it as cinematic low brass, not a sampled brass section.

**Wordless formant choir:** a glottal-pulse or additive harmonic source passes through a five-formant vowel filter with continuous **ah–oh–oo–mm** morphing. Add breath noise, slow drift, independent vibrato, and staggered attacks across ensemble layers. Expose vowel morph, male/female balance, breath, ensemble size, vibrato, attack spread, brightness, and dynamics. This is a wordless texture. Do not promise lyrics or a natural solo voice.

**Large-modal economy:** use parallel two-pole resonators; vectorise across modes; share read-only body coefficients; give each ensemble player its own cheap exciter, tuning offset, and envelope. Do not spin up one full physical model per section player.

### 5.5 Percussion recipes

| Family | Recipe | Key controls | Notes |
|---|---|---|---|
| **Bass drum / kick** | 50–80 Hz membrane core with 1.5–3× pitch drop over 20–80 ms; 2–5 ms beater click; slow low modes; light asymmetric drive + sine sub | Size, punch, beater, decay, sub, drive | Avoid constant sub; hard-limit below 20 Hz and DC-block |
| **Taiko ensemble** | Four to eight drums of different sizes; independent strike time (±5–20 ms), tuning (±5–15 cents), velocity, and damping; low “don” body + stick “ka” rim | Ensemble size, humanise, tuning, stick, room | Never exact unison; phase-aligned copies sound like one louder drum |
| **Timpani** | Pitched circular-membrane modes (principal around 65–180 Hz), strong low inharmonic modes, felt thump, 1.5–5 s decay, slow post-strike pitch drift, bowl/air resonance | Mallet hardness, strike position, damping, tuning, dynamics | Tune accurately; soft-to-brassy swell comes from mode coupling/dynamics, not gain alone |
| **Toms / snare** | Membrane core + shell resonances (150–500 Hz) + click; snare adds two coupled membranes and dense 1.5–10 kHz shaped wire noise with decaying micro-bursts | Size, depth, stick, wires, damping | Snares need procedural multi-band noise to avoid a plain hiss |
| **Cymbals** | Sparse inharmonic modal bank + dense procedural high-frequency clusters + noise; high modes decay faster; separate bell/tick cluster for hats and ride | Wash, ping, bell, decay, brightness, choke | Hats need a 5–30 ms choke fade; literal full cymbal physics is too costly per voice |
| **Gongs / tam-tam** | Low fundamental + inharmonic modes with delayed high-frequency bloom, slow pitch glide, mild waveshaping, 5–20 s decay | Bloom, shimmer, decay, drive, size | Use sparse modal + delayed HF cluster; not thousands of modes per voice |
| **Anvils / struck metal** | 16–32 high-Q inharmonic modes + sharp noise/FM strike + fast initial pitch drop + moderate saturation | Material, size, hardness, decay | Cheap and excellent |
| **Shakers** | 8–40 ms band-passed noise grains (about 3–9 kHz) with seeded random amplitude and timing under a master envelope | Grain rate, colour, softness, swing | Good with deterministic seed |
| **Trailer hit / boom** | Aligned layers: pitch-dropping sine sub; membrane/body; distorted low-mid growl; inharmonic metallic cluster; noise transient; FDN room | Size, sub, transient, metal, growl, decay, width | Keep layers phase/polarity aligned; sub mono |
| **Sub drop** | Sine/triangle exponential sweep around 80 → 30 Hz over 1–4 s + click + gentle saturation for small-speaker harmonics | Start/end pitch, curve, duration, drive, click | Hard-limit infrasonic content; DC-block |

Velocity must change timbre and attack, not only gain. Sum content below roughly 120 Hz to mono; keep drum bodies centred; widen only upper modes, noise, and room. A typical drum voice needs 8–32 modes; metals and cymbals use 32–64 sparse modes.

### 5.6 Hybrid and sound-design recipes

| Sound family | Reliable pure-code recipe | Controls that matter |
|---|---|---|
| **Riser** | Noise band-pass sweeping about 200 Hz → 10 kHz + detuned oscillator cluster rising 1–2 octaves + opening filter/Q + exponential rise; widen near the peak | Duration, tonal/noise mix, start/end pitch, peak position, width |
| **Whoosh** | White/pink noise through 2–4 parallel band-passes with offset cutoff paths + stereo pan travel + light comb motion | Duration, centre, Q/bandwidth, travel path, speed curve, tonal/noise mix |
| **Reverse swell** | Rising envelope on synthetic noise, inharmonic partials, or a tonal cluster; later, capture runtime-generated audio and reverse it inside the plug-in | Length, peak position, brightness, mix, width |
| **Pulse / ostinato** | Host-synced 16-step engine triggers short plucks inside the same voice engine: FM pair, filtered pulse/saw, or modal struck body; layer analogue pluck + metallic tick | Step velocity, gate, octave, accent, ratchet, probability, swing, humanise |
| **Tension bed** | Low drone + slightly detuned partials + minor-second/tritone cluster + filtered noise + tempo-synced pulse; Timbre and Motion raise cluster spread, brightness, dissonance, and pulse | Timbre, cluster, pulse rate, dialogue carve |
| **Drone** | Additive or detuned-oscillator stack with independent slow random-walk drift on pitch, filter, and level; long 2–10 s attacks and noise air | Attack, drift, motion rate, brightness, mono-bass weight |
| **Atmosphere** | Coloured noise + formant resonator bank + synthesized grain clouds + pitch-shifted feedback shimmer (post-1.0 if runtime-only) | Density, grain size, pitch randomness, colour, movement, shimmer |
| **Evolving pad** | Detuned saw/triangle unison into slowly modulated filter + additive partial morph + chorus; 1–8 s attacks, long releases, tempo-synced motion | Attack, tilt, motion, width, air, space |
| **Tension / trailer transition** | Noise sweep + tonal cluster + rising filter + peak widening + impact tail on the downbeat | Rise time, tonal centre, intensity, impact alignment |

Common pitfalls: constant-brightness noise sounds static and masks dialogue; static oscillators sound dead; identical repeated envelopes sound mechanical; full-range reverb creates mud; wide sub-bass collapses in mono; stacked layers that are not aligned smear transients.

---

## 6. Factory library and hero presets

### 6.1 Curation principle

Launch with a **curated** library, not a large one. Every preset must do one scoring job well and be playable within three seconds. A composer should never scroll past dozens of near-duplicates.

### 6.2 Taxonomy

**Primary role — choose exactly one:** Theme, Bed, Motion, Tension, Impact, Transition, Atmosphere, Low End, Percussion.

**Family — one primary and at most one secondary:** Keys, Plucked/Harp, Strings, Brass, Winds, Choir, Mallets, Timpani/Pitched Percussion, Drums, Metals, Synth, Hybrid/Noise.

**Articulation tags:** Sustained, Legato, Spiccato, Tremolo, Pizzicato, Swell, Braam-like, Struck, Pluck, Formant, Sequenced, One-shot, Tempo-synced.

**Mood/use tags — choose 3–5:** Intimate, Warm, Dark, Heroic, Epic, Suspenseful, Mysterious, Aggressive, Fragile, Driving, Evolving, Dialogue-safe, Sub-heavy, Bright, Dry, Lush, MPE-ready, CPU-light.

Technical filters such as tempo-synced, MPE, mono/poly, voice count, and CPU cost (Low/Medium/High) are derived from preset data, not duplicated as free-text tags.

### 6.3 Library size by stage

| Group | Prototype | Alpha | v1.0 | v1.x target |
|---|---:|---:|---:|---:|
| Acoustic-adjacent | 4 | 14 | 56 | 80 |
| Cinematic / hybrid | 4 | 18 | 64 | 96 |
| Synth | 4 | 16 | 52 | 76 |
| Percussion | — | 8 | 28 | 48 |
| **Total** | **12** | **56** | **200** | **300** |

At v1.0, 24 presets are designated **hero presets**. They receive the deepest QA and appear across the demo program. Do not add packs until the 200-preset core passes its quality checks.

**v1.0 breakdown (200):**

- **Acoustic-adjacent (56):** Keys/Plucks 14, Strings 14, Brass 8, Winds 5, Choir 5, Mallets/Metals 6, Timpani/Orchestral Percussion 4.
- **Cinematic/hybrid (64):** Drones/Beds 12, Tension 12, Pulses/Ostinati 12, Transitions 9, Impacts/Sub drops/Booms 10, Atmospheres 9.
- **Synth (52):** Pads 14, Basses 12, Leads 10, Plucks 8, Keys 8.
- **Percussion (28):** Taiko-like ensembles 5, Bass drums/Kicks 5, Snares/Toms 6, Cymbals/Gongs/Anvils 6, Shakers/Hats/Misc 6.

### 6.4 Named hero presets

Names carry the mood; a short subtitle in the browser states source and role.

| # | Preset | What it is | Role |
|---:|---|---|---|
| 1 | **Felt Nocturne** | Soft modelled felt piano | Theme |
| 2 | **Ash & Ivory** | Hybrid upright/felt keys with air and body layers | Bed |
| 3 | **Solo Cello** | Bowed-waveguide lead with continuous bow control | Theme |
| 4 | **Chamber Umber** | Warm hybrid string ensemble | Bed |
| 5 | **Wire & Rosin** | Spiccato and pizzicato chamber strings | Motion |
| 6 | **Low Brass Tide** | Swelling hybrid low-brass section | Bed / Impact |
| 7 | **Brass Cathedral** | Low-brass braam cluster | Impact |
| 8 | **Cathedral of Air** | Wordless formant choir | Atmosphere |
| 9 | **Glass Harp** | Modelled concert harp | Theme |
| 10 | **Ironwood Marimba** | Modal mallet instrument | Theme |
| 11 | **Kettle & Ash** | Concert timpani | Percussion / Impact |
| 12 | **Black Tide** | Evolving dark drone | Bed |
| 13 | **Suspended Floor** | Suspenseful tension bed | Tension |
| 14 | **Clockwork Rain** | Tempo-synced pulse engine | Motion |
| 15 | **Ascent Engine** | Tonal/noise riser | Transition |
| 16 | **Passing Front** | Stereo whoosh | Transition |
| 17 | **Abyss Bloom** | Sub drop with saturation | Impact |
| 18 | **The Long Dark** | Evolving ambient texture | Atmosphere |
| 19 | **Monolith Fall** | Layered trailer hit | Impact |
| 20 | **Velvet Orbit** | Warm analogue-style pad | Bed |

Reserve hero presets: **Titan Sub** (Low End), **Signal Flare** (lead), and **Afterglow Pluck**. The 24 hero presets at 1.0 are these 20, the three reserves, and one additional preset chosen after blind QA.

### 6.5 Demo cue plan

Each cue runs 15–30 seconds and uses stock presets with only the instrument's own effects.

1. **Intimate Theme** — Felt Nocturne, Solo Cello, Chamber Umber. Shows dynamics, legato, vibrato, emotional range.
2. **Chamber Study** — Chamber Umber, Wire & Rosin, Glass Harp. Shows articulation switching, bow noise, plucked modelling.
3. **Low Brass Awakening** — Low Brass Tide into Brass Cathedral. Shows dynamics-to-timbre mapping and mono bass.
4. **Wordless Hall** — Cathedral of Air. Shows vowel morphing, ensemble spread, algorithmic hall.
5. **Ticking Tension** — Suspended Floor with Clockwork Rain. Shows tempo sync, step humanisation, dialogue-safe mids.
6. **Trailer Arc** — Black Tide, Ascent Engine, Monolith Fall, Abyss Bloom. Shows transitions, layered impacts, limiter control.
7. **Action Chase** — taiko ensemble, bass drums, Wire & Rosin, Titan Sub. Shows polyphony, voice stealing, CPU stability.
8. **Ambient Mystery** — The Long Dark, Glass Harp, long algorithmic hall. Shows slow modulation and pure-code reverb tails.
9. **MPE Solo** — Solo Cello (when it passes its gate). Shows per-note pressure, timbre, vibrato, pitch gestures.
10. **Synth Montage** — Velvet Orbit, Titan Sub, Signal Flare, Afterglow Pluck. Shows conventional synth range.

### 6.6 Preset QA checklist

- **Identity:** clear role, complete tags, one audible purpose within three seconds.
- **Macros:** all seven work, move in the documented direction, stay gain-compensated, and do something musical at both extremes.
- **Expression:** velocity changes timbre, not only loudness. CC1 Dynamics and CC11 Expression stay independent. Held notes, legato, and releases are smooth.
- **Loudness:** presets sit within about ±1.5 LU of the library median at nominal playing; default peak below −3 dBFS; limiter ceiling reaches −1 dBTP only when pushed.
- **Cleanliness:** no clicks on note-on/off, articulation changes, voice stealing, preset switching, or macro sweeps. Tails decay to silence.
- **Mix:** sub sums to mono below 120 Hz; mono fold-down preserves balance; check stereo correlation.
- **Performance:** record single-note, 8-note chord, and worst-case CPU and voice count. Enforce caps in the engine.
- **Compatibility:** test 44.1/48/96 kHz and 64/128/512-sample buffers; verify MPE where tagged, microtuning, offline-render repeatability, and recall.
- **Audit:** presets contain settings and sequence data only. No audio references, file I/O, or sample-dependent data.

---

## 7. Expression, modulation, and scoring work flow

### 7.1 Core control model

Separate the musical control model from the protocol adapter. MIDI 1.0, MPE, poly aftertouch, host automation, and later MIDI 2.0 all map into the same per-note and per-voice state. The interface says **Dynamics**, not "Filter A Amount".

**Baseline mapping:**

- **Velocity:** attack force, transient hardness, source brightness. **Release velocity:** damping or lift.
- **CC1 Dynamics:** continuous timbral energy and playing intensity. **CC11 Expression:** phrase gain after the voice. These two stay independent by default; never mirror their curves.
- **CC64 Sustain:** pedal, or an articulation-specific re-bow, re-tongue, or slur mode. Make that behaviour visible.
- **CC74 (MPE Y):** timbre axis. **Channel pressure / poly aftertouch:** pressure or intensity. **Pitch bend:** pitch gesture, with RPN-configurable range.
- **CC2 Breath:** breath pressure for wind controllers. Provide CC Learn and response curves.
- **Per-note state:** every note has an internal stable ID plus channel, note number, key, and voice index. This is required for MPE, poly aftertouch, and overlapping repeated notes.

**Per-family mapping:**

| Voice type | Dynamics (CC1) | Timbre (Y / CC74) | Pressure / aftertouch | Velocity | Pitch bend |
|---|---|---|---|---|---|
| Bowed strings | Bow speed + force, brightness | Bow position (tasto ↔ ponticello) + noise | Bow force / overpressure | Attack chiff, initial bow speed | Finger vibrato, glissando |
| Winds (later) | Breath pressure | Embouchure, air, reed brightness | Embouchure force, growl | Tongued attack | Lip bend, vibrato |
| Modal percussion / keys | Strike energy + brightness | Strike position, tension, beater | Damping or mute | Strike energy, mallet/hammer hardness | Tension or pitch bend for timpani/toms |
| Synth / hybrid | Primary timbral-energy path | Secondary morph path | Modulation intensity or drive | Envelope depth, filter, transient | Glide or vibrato |

Vibrato is a dedicated per-note LFO with its own depth and rate, not a side effect of Dynamics. Response curves are adjustable per source.

### 7.2 The seven macros

Every preset ships with the same seven **host-automatable** macros, moving in the same direction across the library. Each macro drives one or more preset-designed modulation routes with a consistent meaning.

| Macro | What it controls | Shared rule |
|---|---|---|
| **Dynamics** | Playing intensity: source drive, brightness, attack weight, filter/formant movement, bow force, hammer brightness | Adds a global offset/curve to the dynamic response. CC1 is the live performance input; CC11 remains separate phrase gain. |
| **Timbre** | Primary spectral shift | Coordinates filter, partial blend, and spectral tilt; never reverses direction between presets |
| **Air** | Breath/bow noise, high-frequency noise layer, high-shelf openness | Adds air without turning every patch into hiss |
| **Motion** | LFO/MSEG depth, drift, chorus movement, pulse activity | Goes from still to active; rate remains separately controllable |
| **Space** | Main reverb and delay send with return-tone compensation | Turning Space up does not just make the patch louder or muddier |
| **Width** | Stereo spread and chorus depth | Sub below 120 Hz stays mono; centre image stays intact |
| **Weight** | Sub level, low-mid body, gain-compensated saturation | Adds size without clipping or masking dialogue |

CC1 Dynamics and CC11 Expression remain independent: CC1 changes character and energy; CC11 changes phrase gain after the voice. Macros are global by default, with optional per-note MPE override for Dynamics, Timbre, and pitch.

### 7.3 Articulations and legato

Model articulation as a **base technique × orthogonal modifiers**:

- **Bowed base techniques:** sustain/legato, spiccato/marcato, tremolo, pizzicato.
- **Modifiers:** mute, bow position, section size, strike/hammer position, vowel shape.
- **Keyswitch behaviour:** latching (until changed) or attribute (one note only), configurable base octave, silent keyswitch keys, and an on-screen selector. Keyswitches outside the playable range are the fallback; never make them the only way to change articulation.
- **Legato:** overlap inside an adjustable window triggers a slur, with separate slow/fast transition rates. Non-overlapping notes re-bow or re-tongue. Portamento offers Auto, fixed time, and interval-dependent modes, with optional tempo sync.
- **DAW articulation maps:** v1.0 targets **Cubase/Nuendo and Logic Pro** first; add REAPER and Studio One only after validation in each host. Two reliable maps are better than six untested claims.

### 7.4 Modulation system

**Per-voice sources:** velocity, release velocity, key/note number, gate, voice index, CC1, CC11, CC64, CC74/Y, channel pressure, poly aftertouch, pitch bend, MPE per-note controls, tuning offset, `Random Note` (new each note), and `Random Voice` (fixed for the note).

**Generators:**

- Amp ADSR and one filter envelope.
- Two assignable multi-stage envelopes, up to 8 stages, curve per stage, loopable.
- Two loopable MSEGs, up to 16 points each, with sync, one-shot/sustain modes, and draggable breakpoints.
- Four per-voice LFOs: sine, triangle, saw up/down, square, sample-and-hold, smooth random, and step sequence. Each has rate or tempo division, phase, polarity, fade-in, retrigger/free-run, key tracking, and depth.
- One deterministic smooth-random drift generator for pitch, cutoff, and timing variation.
- Two global LFOs or motion generators for shared effects and macros.
- Audio-rate cross-modulation is **not** a v1.0 feature. The Digital lane already provides internal FM/PM; cross-lane modulation waits for 2.0.

**Per-voice modulation targets:** layer pitch, detune, unison spread, drift depth, pitch-envelope amount; layer level, pan, and lane send levels; filter cutoff, resonance, drive, key tracking, and type morph; source shape/partial blend, FM index, body hardness, pluck/strike position, modal damping, decay, excitation mix, noise colour, sub level, lane mix; envelope stage times/levels; LFO rate/depth; Dynamics, Timbre, Air, Motion, Weight, Width, Glide, and vibrato rate/depth.

**Global/shared-bus targets (global routes only):** reverb send, mix and return tone; delay time, feedback and mix; chorus/ensemble rate, depth and mix; shared drive and glue-compression amount. Phaser, flanger, freeze, and shimmer are not v1.0 effects and are not modulation targets until they ship.

**Matrix rules:** 24 per-voice routes and 8 global routes. Each route has source, bipolar amount, curve (linear, exponential, S-curve), optional via source, and enable/bypass. The default view lists active routes only; a full table is available for precise work. Every continuous control is smoothed at control rate or audio rate.

### 7.5 Step and ostinato engine

A compact 16-step engine is part of 1.0 because modern scoring pulses are a core sound family. It triggers the **existing voice engine** rather than adding a second synth.

- **Per step:** velocity, gate length, octave, accent, ratchet, flam, skip, and probability.
- **Per pattern:** rate/division, swing, pattern length 1–16, direction (forward, reverse, pendulum, random), seed, and humanise (timing and velocity).
- **Determinism:** probability and humanisation use values seeded from preset ID, transport position, and voice index. No wall-clock randomness. Offline renders repeat exactly.
- **Patterns** can be exported and reused, but the step engine is not an external MIDI sequencer.

### 7.6 Tuning, sync, and automation

- **Tuning:** A4 reference, 12-TET plus `.scl`/`.kbm` import in 1.0. MTS-ESP client and MTS SysEx in 1.1. Tuning is computed from the tuning-table frequency plus expression offset; never encode tuning as hidden pitch bend that collides with MPE.
- **Tempo sync:** LFOs, MSEGs, delays, pulse rates, and step patterns follow host BPM and transport. Support straight, dotted, and triplet divisions; Free vs Retrigger; smooth tracking through tempo changes.
- **Host automation:** stable parameter IDs, readable names, meaningful units, grouped parameters, and sample-accurate or short-block smoothing. Macros, step controls, and all musical parameters are host-automatable and MIDI-learnable. Global performance and per-note modulation stay separate.
- **Offline rendering:** deterministic same-machine renders. If voices are later rendered in parallel, sum each voice into its own buffer and reduce in fixed order. Bit-exactness across different CPU architectures is not promised.

### 7.7 MPE and later protocols

- **MPE 1.0:** configurable zones; member pitch bend default ±48 semitones, master ±2 semitones, changed through RPN 0; reset per-note state when a member channel is reused. MPE uses pitch bend for X, CC74 for Y, and channel pressure for Z.
- **Poly aftertouch and channel pressure:** supported from alpha, with learnable routing.
- **MIDI 2.0:** later. The core uses an internal 16-bit velocity / high-resolution event model, so a MIDI 2.0 adapter can be added without rewriting voices. Native DAW support is uneven; never make it a launch dependency.
- **MTS-ESP:** small, useful post-1.0 addition; ship the unmodified client as documented or point users to the free MTS-ESP Mini.

---

## 8. Effects, space, and output

### 8.1 Routing split

- **Per voice:** source mixing, lane filters and envelopes, expression, main filters, cheap voice-critical drive/wavefolding, pan and send gain. Physical-model resonators are part of synthesis, not effects.
- **Shared buses:** reverb, delay, chorus/ensemble, modulation, return EQ, master tone, mono-bass management, glue compression if enabled, limiter. Process each shared effect once per block, not per voice.

This split keeps quality high and CPU predictable. A reverb inside every voice would multiply cost by polyphony and smear note definition.

### 8.2 Reverb: one 16-line FDN, several tuned spaces

Build the reverb family on a modulated **feedback delay network** with orthogonal feedback matrices (Hadamard or Householder), input diffusion all-passes, per-line delay lengths, per-line damping, and carefully chosen delay lengths.

| Mode | Character | Settings |
|---|---|---|
| **Room** | Short, tight ambience | Low pre-delay, shorter lines, moderate damping, light early-reflection tap network |
| **Hall** | Long, wide cinematic space | Longer lines, longer pre-delay, low-frequency warmth, frequency-dependent decay, smooth build-up |
| **Plate** | Bright, dense gloss | Strong input diffusion, short bright lines, low pre-delay, little room geometry |

A 16-line network is the default for smooth build-up. An 8-line mode can serve short ambience; 32-line mode is optional for Render if CPU allows. A velvet-noise FDN may be evaluated as an optional high-density mode, not the only architecture.

**Pitfalls to design against:** metallic ringing from poor delay lengths or too few lines; unstable feedback when decay or modulation changes abruptly; excessive width that collapses in mono; full-range reverb builds low-end mud; long tails mask dialogue. Use pre-delay, input high-pass filtering, damping, per-bus return EQ, and a dialogue-carve control in the 1–4 kHz region.

**No convolution.** Early reflections come from original procedural tap networks. Shimmer, freeze, and reverse reverb are post-1.0 features; if added, they must use runtime-generated audio and limited feedback.

### 8.3 Other effects

**v1.0:**

- **Delay:** stereo, dual, and ping-pong modes; filtered feedback with independent low/high cut; cross-feedback for width; optional diffusion and light saturation; host-synced straight, dotted, and triplet divisions; smoothed time changes.
- **Chorus / ensemble:** multi-tap modulated delays with randomized phases and per-tap levels; essential for string, choir, and pad width.
- **Drive stages:** soft saturation, asymmetric tube-like colour, tape-like pre-emphasis/compression/high-frequency loss, transformer-like gentle harmonics, wavefolder. Each has gain compensation and oversampling as needed.
- **Tone and dynamics:** channel high-pass (20–30 Hz), broad 3-band EQ or tilt, optional low-mid cut around 200–400 Hz, optional glue compression, true-peak safety limiter at −1 dBTP.
- **Mono bass:** sub content summed to mono below about 120 Hz; reverb kept off the sub.

**Post-1.0 (gated):** shimmer with 2–3 runtime pitch shifters inside an FDN/delay feedback path (commonly +7, +12, +19 semitones), infinite/freeze, runtime-generated reverse tails, phaser, flanger, bit-depth and sample-rate reduction as explicit effects, transient shaper. No pre-rendered spectral layers or sampled tails.

### 8.4 Output strategy

- **Tier 1, v1.0:** stereo output. Composers can render stems with separate instances, mute/solo, or DAW bounce until dedicated buses are validated.
- **Tier 2, v1.1:** extra stereo stem buses (for example Main, Low/Sub, Percussion, FX) only after host testing across launch DAWs. Do not promise them before that.
- **Tier 3, v2:** 5.1 and 7.1.4 layouts with energy-preserving panning and reverb; no reverb in LFE; host-rendered bass management. Ambisonics (AmbiX 1st–3rd order) only if game/VR demand justifies it. Leave decoding to the host or use an original parametric approximation — never bundle measured HRTF assets.
- **Atmos:** do not claim to be an Atmos renderer. If multichannel stems are validated later, use "Atmos-ready" only after fold-down and host tests pass. The DAW panner and renderer remain responsible for objects and ADM.

### 8.5 Effects quality priorities

1. Smooth, stable modulation and no clicks on bypass or preset changes.
2. Mono-compatible width and controlled low end.
3. Dialogue-safe reverb tone.
4. Predictable tails that flush on stop/reset and render identically offline.
5. Host tempo and transport tracking for every synced effect.

---

## 9. Interface and user experience

### 9.1 Principle

Composers should reach a playable cue sound in under 30 seconds, then go as deep as needed without changing mental models. Put **sound selection, performance control, and articulation** first. Put synthesis plumbing behind an explicit Edit view.

### 9.2 Lessons from competing instruments

| Instrument | Adopt | Avoid |
|---|---|---|
| **Zebra 3 / ZebraHZ** | Proven scoring power, flexible modules, deep modulation, compact lane thinking | Hard-to-read patches, hidden modulation, menu-heavy editing, over-engineered browser |
| **Phase Plant** | Clear generator → FX → modulation flow, live displays, undo/redo, good tooltips | Blank-canvas complexity, tiny scrollbars, folder-only browsing, intimidating empty lanes |
| **Omnisphere 3** | Fast, categorised cinematic discovery; macro-driven Play page; strong tags | Dated multi-window feel, buried settings, too many clicks to understand a patch |
| **Pigments** | Play view with macros first; colour-coded drag-and-drop modulation; engine tabs that tame complexity | Clunky browser, tabs that hide signal flow, sample utility noise that fails our rule |
| **Chromaphone 3** | Excellent macro performance view, simple layer controls, clear physical-model identity | Sparse home view, shallow editing depth, two-voice ceiling |
| **Serum 2** | Everything important visible, fast modulation assignment, immediate feedback | Dense menus, formula/wavetable editing that overwhelms newcomers, no scoring work flow |

### 9.3 Persistent top bar and performance strip

The top bar is always visible: preset name, previous/next, Save, Undo/Redo, A/B Compare, CPU/voice meter, Settings. A performance strip below shows voice mode, bend range, mod/pitch-wheel indicators, mono/poly, articulation, and output level. The seven macros and articulation selector are never hidden.

### 9.4 Views

| View | Purpose | v1.0 content |
|---|---|---|
| **Play** | Default performance screen | Preset name, seven macros, articulation selector, lane mixer, lightweight motion/pitch controls, output level, macro automation status |
| **Browser** | Full-window or dockable drawer | Text search; role, family, articulation, mood, tempo-sync, MPE, and CPU filters; favourites/collections; audition; Replace, Layer, Add to Split |
| **Edit** | Sound architecture | Four lane cards (Harmonic, Body, Digital, Utility) with source, tone filter, envelope, level/pan, sends, mute/solo; one expanded at a time; main filter and character stage |
| **Modulation** | Movement and expression | Source tabs for envelopes, MSEGs, LFOs; drag source onto control; route list with depth, curve, polarity, per-source bypass; live mini-scopes |
| **FX / Space** | Tone and space | Per-lane sends; shared reverb mode, delay, chorus/ensemble, drive, tone, mono bass, limiter; left-to-right signal flow |
| **Performance / Mapping** | Host and controller fit | Keyswitch settings, articulation selector, velocity/CC curves, MIDI Learn, expression-map export, `.scl`/`.kbm` tuning |

**Progressive delivery:** prototype/alpha needs Play, Browser, Edit, and basic Modulation/FX. v1.0 needs all six. Build JUCE's native controls first; they are faster, keyboard-accessible, and familiar to hosts. A WebView UI only makes sense if a dedicated UI developer joins.

### 9.5 Browser and discovery

- Search covers name, tags, author, description, and source family.
- Primary filters use **dramatic role** and **family**, because composers search by job ("tension bed", "trailer impact") more often than by oscillator type.
- Show tags, description, author, tempo-sync status, MPE readiness, voice count, and CPU cost (Low/Medium/High).
- Audition on single click; a locked preset stays locked while browsing.
- Buttons for **Replace**, **Layer**, and **Add to Split** remove template busywork.
- Show edited/unsaved status and support favourites and user collections. Preset notes can explain what the macros do in that patch.

### 9.6 Editing and modulation UX

- Four layer cards always summarise what feeds the voice. Advanced routing is opt-in in 2.0.
- Right-click or drag from a source starts modulation assignment. A coloured ring and min/max arc show depth on the destination. One click bypasses a source; a "Simplify" view lists active routes only.
- Draggable MSEG breakpoints with loop/one-shot markers; envelope curves editable per stage.
- Double-click numeric entry, typing values, copy/paste routes, copy/paste layers, Init, Undo/Redo, A/B Compare, and loudness-matched preset compare.
- No cables, no blank-slot scavenger hunt, no wavetable painting, no sample import.

### 9.7 Visual and accessibility rules

- Dark neutral charcoal panels, high contrast, semantic colour for lanes and modulators, no decorative animation during playback, no white flashes.
- Scalable UI from 100% to 200% with HiDPI support. Comfortable minimum window around 1100×700; collapsible side panels instead of tiny scrollbars. Text at least 10–11 px at 100% scale.
- Keyboard navigation and tab order; visible focus; editable numeric values; tooltips plus an optional info line; status never indicated by colour alone; reduced-motion setting; screen-reader labels for core controls where the framework allows.
- WCAG-AA contrast target. Check the interface with a screen reader and keyboard-only pass before launch.

### 9.8 Eight UX rules

1. **Performance before programming.** Presets are playable and musical before Edit is opened.
2. **Same seven macros everywhere.** Muscle memory beats bespoke knobs.
3. **Two clicks to sound.** Browser filter → preset → play. No modal setup.
4. **Show signal flow.** Four lane cards always summarise what feeds the voice.
5. **Make modulation visible and reversible.** Always show source, depth, polarity, and one-click bypass.
6. **Never hide state.** Display voice count, active articulation, muted lanes, CPU mode, and edited/unsaved status.
7. **Design for a dark studio and a deadline.** High contrast, resizable, keyboard-operable.
8. **Do not put everything on screen.** Hide advanced routing, deep model parameters, and detailed FX until requested.

---

## 10. Engineering and real-time design

### 10.1 Stack recommendation

Use **C++20 + JUCE 9 under a commercial licence**, with the DSP engine in a separate framework-independent static library.

| Option | Licence and cost (checked December 2026) | Formats | Assessment |
|---|---|---|---|
| **JUCE 9** | AGPLv3 or commercial EULA. Starter free up to $20k annual revenue/funding; Indie $40/user/month or $800 perpetual up to $300k; Pro $175/user/month or $3,500 perpetual, no limit. Each developer needs a seat. | VST3, AUv2/AUv3, AAX, LV2, standalone; **no native CLAP** | Most mature ecosystem, GUI, accessibility, DSP utilities, documentation, hiring pool |
| **iPlug2** | zlib-like; closed source allowed | Native CLAP, VST3, AUv2/AUv3, AAX, standalone | Strong fee-free alternative; smaller ecosystem and fewer ready-made components |
| **DPF** | ISC | VST3, CLAP, LV2, standalone; no AAX; AU unfinished | Not suitable for a commercial Logic/Pro Tools scoring product |
| **Rust (nih-plug / nice-plug)** | Permissive core, but VST3 binding and maintenance caveats | CLAP, VST3, standalone; no AU/AAX | No mature AU/AAX path; avoid for the primary product |
| **Custom framework** | No fee | Whatever you write | Six to twelve months of non-differentiating work; not justified |

JUCE 9 was released on 21 July 2026. Its pricing and licence tiers match JUCE 8. JUCE 9 still has no native CLAP export; its AudioProcessor v2 work is planned for sample-accurate automation, unique CLAP features, and UMP plugin messages. Treat CLAP as post-launch. VST3 SDK 3.8 (October 2025) is MIT-licensed and can be shipped in a closed-source product with notices; VST2 remains out.

### 10.2 Code layout

```text
film-synth/
  src/core/         C++20 DSP engine: voices, lanes, modal/waveguide models,
                    modulation, step engine, effects, preset model.
                    No JUCE headers and no file or UI dependencies.
  src/plugin/       Thin JUCE AudioProcessor: parameters, state, host transport,
                    MIDI translation, stereo buses, format wrappers.
  src/ui/           JUCE Component editor driven by a plain UI model.
  src/standalone/   Optional standalone app for QA and auditioning.
  tests/            Core unit tests, render harness, audio-hash tests,
                    sanitizers, plugin validation scripts.
  tools/            Table generators, provenance checks, release audits.
```

Only `src/plugin` and `src/ui` depend on JUCE. The core accepts a sample-accurate internal event queue with stable note IDs, 16-bit velocity, per-note pitch, pressure, timbre, and expression. Protocol adapters convert MIDI 1.0, MPE, poly aftertouch, and host automation; later VST3 Note Expression, MIDI 2.0 UMP, or CLAP note expression can plug into the same queue.

### 10.3 Build and release pipeline

- **Build:** CMake 3.22+, pinned JUCE 9.x, C++20, Ninja. Windows: MSVC x64. macOS: Clang universal binary (`arm64` + `x86_64`).
- **CI:** Windows and macOS builds on every pull request; core unit tests, audio-hash tests, address/undefined-behaviour sanitizers, `pluginval` level 10 for VST3, `auval` for AUv2, `clap-validator` when CLAP ships. Real-DAW smoke tests before release.
- **macOS signing:** Apple Developer Program ($99/year); Developer ID signing, hardened runtime, `notarytool` notarisation and stapling; clean-Mac Gatekeeper test.
- **Windows signing:** Authenticode signing with RFC 3161 timestamps for binaries and installer; OV certificate or Azure Artifact Signing; Inno Setup or WiX.
- **AAX:** begin Avid/PACE onboarding in month 1. AAX development and PACE signing have no fee, but require the SDK agreement, an iLok 2 or newer, and local signing tools. Embed signing in release jobs; keep keys out of the repository.
- **Packaging:** VST3/AU/AAX standard paths; clean-machine install test for every installer.

### 10.4 Release formats

| Phase | Deliverable | Exit condition |
|---|---|---|
| Prototype | Core library + standalone harness + unsigned dev VST3 builds | Deterministic renders, no audio-thread allocation, benchmarks recorded |
| Beta | VST3 on Windows/macOS, AUv2 on macOS | MPE, CC1/CC11, microtuning, and recall pass in beta DAWs |
| **v1.0** | VST3 + AUv2 guaranteed; **AAX only if signed build passes shipping Pro Tools on clean machines** | `pluginval`, `auval`; zero Blocker/Major in launch cells; AAX fallback date agreed |
| Post-1.0 | AAX if it missed 1.0, CLAP, Linux VST3/CLAP, optional AUv3 | Format validators pass; no regression in other formats |

If AAX is not loading by beta exit, ship 1.0 without it and state the 1.1 date; do not delay launch by more than six weeks. CLAP uses `clap-juce-extensions` or JUCE's eventual native support and must pass `clap-validator` in Bitwig and REAPER. Linux has no AU or AAX path and comes after 1.0.

### 10.5 Real-time engine rules

**Voice management**

- Preallocate 96–128 voice slots at prepare time; no allocation on note-on, preset change, or when parking voices. Inactive lanes must cost almost nothing.
- Steal deterministically: released voices first, then quietest/oldest. Apply a 5–10 ms fade before reuse so steals never click.
- Give every note a stable internal ID and MIDI channel/note metadata. Handle overlapping same-note input correctly.
- Store voice state in compact structure-of-arrays layout for SIMD across modes and resonators. Keep hot state cache-friendly.
- Share read-only modal/body coefficients across ensemble voices; keep per-voice state separate.

**Threading and callbacks**

- Treat host blocks as arbitrary. Convert MIDI, MPE, and parameter events to sample-stamped events; render in small internal chunks (16–32 samples), splitting at event boundaries.
- Smooth continuous parameters at audio rate or short control blocks (for example 16 samples), not over long host buffers; fast expression must feel immediate.
- UI and background threads send events through bounded single-producer/single-consumer queues. Presets and prepared tables are immutable snapshots; reclaim old objects outside the audio thread.
- The audio thread must not allocate, free, lock, wait on workers, perform file I/O, log, call the OS, or touch UI state. Meters return through lock-free queues or relaxed atomics.
- Preset loading, search, and table preparation run on background workers and install at a block boundary with smoothing or crossfade.
- Start all DSP on the audio thread. Add a bounded worker pool only if profiling proves it helps; never oversubscribe cores because hosts run many instances.
- **No GPU.** Driver latency, non-determinism, sandboxing, and tiny per-voice workloads outweigh any benefit. Use SIMD (AVX2/AVX-512/NEON) with runtime detection and a scalar fallback.

**Stability and determinism**

- Use double precision for coefficients, delay lengths, and filter math; clamp modal pole radii below one, waveguide loop gain below one, and reverb feedback below stability.
- Flush denormals (FTZ/DAZ on x86 and explicit state flushing) below roughly 1e-18. Never let tiny tails keep voices active.
- Guard every voice and bus for non-finite values. On NaN/Inf or runaway level, ramp the offender to zero and reset. Add DC blockers and a transparent limiter.
- Seed randomness from a stable hash of preset and note/event ID. No wall-clock time in DSP.
- Fixed processing order; deterministic same-machine renders. If parallelising voices later, reduce in fixed order.
- Waveguides need fractional-delay interpolation, bounded delay lengths, loop-filter gain strictly below one, and smoothed tuning changes (10–50 ms).

**Instrumentation**

Track callback time, worst-case spikes, voice count, per-lane/per-module CPU, reverb/limiter cost, idle memory, preset load time, xruns, and non-finite events. Test 20–50 instances so cache pressure and host scheduling appear.

### 10.6 Provisional performance targets

Reference machine for planning: recent desktop performance core (for example Apple M2 Pro or Ryzen 7 5800X), 32 GB RAM, 48 kHz, 128-sample buffer. **These are goals to validate in the prototype, not measured results or marketing claims.**

| Scenario | Target |
|---|---:|
| 64 dry hybrid voices, Studio | ≤ 25–30% of one core |
| 96 dry hybrid voices, Studio | ≤ 45% of one core |
| 24 solo modelled waveguide voices | ≤ 30% of one core |
| 64–96 modal piano voices (24–48 modes) | ≤ 35–45% of one core |
| Shared reverb/delay/modulation buses | ≤ 10% of one core |
| Whole instance, 128-sample buffer | ≤ 60% of one core worst case; Eco comfortably lower |

Measure at 44.1, 48, 96, and 192 kHz, buffer sizes 64–512, and with 20 instances. If 10 instances cannot run a dense cue on the reference machine, cut modal counts, unison, and voice caps before launch. Per-preset voice limits are published from measurements.

### 10.7 Top eight engineering rules

1. Allocate and prepare everything outside the audio callback.
2. Keep every queue bounded and every audio-thread loop fixed or clearly bounded.
3. Use stable note IDs and sample-accurate event stamps from day one.
4. Make deterministic voice stealing and click-free fades foundational.
5. Separate shared coefficient data from per-voice state for SIMD and caching.
6. Guard every feedback loop for stability, denormals, and non-finite values.
7. Make offline rendering deterministic with seeded randomness and fixed reduction order.
8. Instrument before optimizing; verify every performance claim on real hosts and multiple instances.

---

## 11. Pure-code policy and licensing

### 11.1 Auditable definition

"Pure code, no samples" is an engineering specification, not a legal term. Define it, enforce it in CI, and make the claim match the audit.

| Category | Rule |
|---|---|
| Recorded or captured audio | **Forbid.** No PCM or compressed audio files, loops, one-shots, multisamples, sliced audio, or external audio import. No recorded audio embedded in presets, source code, or encoded blobs. |
| Impulse responses and HRTFs | **Forbid.** No measured or pre-rendered IRs, convolution tails, measured mode data, or measured HRTFs. Algorithmic reverbs and original procedural early-reflection taps are allowed. |
| Wavetables and spectral data | **Forbid sample-derived tables** (resynthesis, stretching, FFT processing, pitch-mapping recordings). **Allow tables computed at runtime or build time from equations.** Call them "procedurally generated." |
| Physical-model data | **Allow tables generated from equations, published modal ratios, analytic material constants, or offline physics simulations with no audio input.** Commit generator, inputs, and seed; regenerate in CI. Avoid mode data fitted to measurements of real instruments. |
| Runtime buffers | **Allow** FDN delay lines, chorus buffers, spectral frames, and later reverse buffers created solely from the plugin's own runtime output. Clear them on reset. No preloaded buffers. |
| Factory presets | **Allow parameter, modulation, and sequence data only.** Contractor presets pass the same scan. No sampler or audio import in the product. |
| UI, fonts, demo media | Separate licence review. Demo tracks are rendered output and never loaded by the plugin. |

**Public FAQ wording:** "Sample" means recorded or captured audio. Every audio value is calculated at runtime from code and parameters. Procedural tables come from equations or physics simulations, not recordings. Factory presets contain settings and sequence data only.

### 11.2 Build and release audit

1. **Provenance manifest:** every non-code data file records its origin (formula, simulation, preset, UI asset), generator script, seed, and licence.
2. **Repository gate:** reject audio file extensions and audio magic bytes in packaged files. Flag large opaque numeric arrays and base64 blobs for code-owner review so audio cannot hide inside code. Ban audio-loading libraries and import UI.
3. **Release gate:** build the installer, list every installed file, verify only binaries, presets, docs, and licensed UI assets remain, and archive the signed file inventory with the build hash.
4. **Runtime gate:** render a MIDI test suite offline on a clean machine while monitoring file opens. Confirm no audio assets load and renders are deterministic. Test every factory preset for audio references.
5. **Licence gate:** maintain an SBOM and dependency scan, generate third-party notices, block GPL/AGPL/LGPL from proprietary builds unless approved, and record JUCE tier/seats, VST3 SDK version, and AAX agreement.

### 11.3 Approved and forbidden claims

**Primary claim:** "100% algorithmic synthesis — no audio samples, no impulse responses, and no sample-derived wavetables."

**Short claim:** "Pure-code synthesis. No samples."

**Never say:** "zero data," "no buffers," "no wavetables" if procedural wavetables exist, "no recordings" (demos are recordings), "patent-free," "replaces orchestral libraries," "sounds like a recorded orchestra/choir," "unlimited polyphony," "Atmos-ready," "Pro Tools-ready," or "MIDI 2.0 native" before format-specific validation. Avoid instrument-endorsement names such as Moog, Prophet, Stradivarius, or specific taiko brands; use descriptive terms such as "ladder-style filter."

### 11.4 Licensing map

| Component | Terms checked December 2026 | Practical consequence |
|---|---|---|
| **JUCE 9** | Dual AGPLv3 or commercial. Starter free to $20k annual revenue/funding; Indie $40/user/month or $800 perpetual to $300k; Pro $175/user/month or $3,500 perpetual, unlimited. Limits apply to the legal entity and affiliates across all revenue/funding. | Closed-source launch above $20k needs a paid tier. AGPLv3 does not fit a closed-source product. Each developer editing framework-dependent code needs a seat; check the EULA for build-agent terms. |
| **iPlug2** | zlib-like; closed-source use allowed | Strong lower-fee fallback; native CLAP; still needs Avid SDK for AAX |
| **VST3 SDK 3.8+** | MIT since October 2025; no fees or contracts; keep notice | Use 3.8.0 or later. VST2 is excluded. Follow Steinberg's VST usage guidelines if using the logo. |
| **Audio Units** | Apple AudioUnitSDK is Apache-2.0; signed under Apple's developer agreement | AUv2 for desktop; AUv3 is an app-extension path and is post-1.0 |
| **AAX** | Free click-through SDK agreement and PACE signing tools; iLok 2 or newer for signing; no fees or mandatory copy protection | Budget registration time. AAX is also available under GPLv3, which does not fit a closed-source build. |
| **CLAP** | MIT | Low-friction format; `clap-juce-extensions` is unofficial and must be validated with JUCE 9 |
| **STK** | MIT-like | Usable with notice, but some concepts may be patented; do not assume patent clearance |
| **Faust** | Compiler LGPL-2.1-or-later; output licence depends on input, libraries, and architecture files | Audit every included library and architecture file before commercial use |
| **Surge XT** | GPL-3.0 | Do not copy code into a closed-source product |
| **MTS-ESP client** | 0BSD | Permissive; ship `libMTS` unmodified as documented or direct users to free MTS-ESP Mini |

Patent and trademark caution: early FM and digital-waveguide patents have expired, but newer physical-model improvements may be patented. Run a freedom-to-operate review before using recent patented methods. This document is not legal advice; have counsel review before release.

---

## 12. Validation and release gates

Validation must answer four questions before launch: Is the DSP clean and stable? Is it musically useful? Can composers work quickly with it? Does it run reliably in real scoring setups? Set thresholds before testing and do not waive them for schedule.

### 12.1 Technical validation

Build an offline test harness inside the core library. Run fast checks on every pull request and full checks on release candidates at 44.1, 48, 96, and 192 kHz.

| Area | Test | Pass target |
|---|---|---|
| **Aliasing** | Sweep MIDI 24–108 on every oscillator, FM/PM, sync, wavefolder, and high-drive mode at 44.1/48/96 kHz; measure non-harmonic FFT peaks | Clean/default modes: strongest alias ≤ −60 dBc relative to the loudest harmonic at ≤ 4 kHz. Aggressive FX modes: ≤ −40 dBc. No audible aliasing in expert blind tests. |
| **Clean-path distortion** | THD+N of a sine through each clean voice path from 30 Hz–12 kHz at −12 dBFS | < 0.1% (−60 dB). For nonlinear stages, verify intended harmonic growth, gain matching, and bounded output. |
| **Tuning** | A4 = 440 Hz; C1–C7; 12-TET and two microtuning tables; polyphonic retuning | ±0.5 cent normal; ±1 cent microtuning |
| **Physical-model stability** | Modal T60 accuracy; waveguide loop gain; 24-hour soak; tail flushing | T60 within 5% of design; no self-oscillation; tails below −100 dBFS free their voices; no NaN, drift, or DC |
| **Stress** | 200 notes/sec bursts, repeated same-note overlap, ±48-semitone MPE bends, rapid preset and macro changes, 1–4096-sample buffers | Zero crashes, deadlocks, xruns, or non-finite samples; clean ASan, UBSan, TSan runs |
| **Transitions** | 1,000 randomized voice steals, mutes, articulation switches, and preset loads on a 1 kHz test tone | No click or spectral splatter above −70 dBFS; 5–10 ms fades on steals and switches |
| **Determinism** | Render the same event sequence twice; compare engine output at buffers 64/128/256/512 | Sample-identical renders in the engine harness; identical preset recall |
| **CPU** | Reference desktop, 44.1/48/96 kHz, buffers 64–512; measure 99.9th-percentile callback time | Meet the provisional targets in Section 10.6; no xruns in a 30-minute stress run at 128 samples; 20-instance test at 256 samples |
| **Memory and load** | Idle memory, preset load time, 10,000-note/preset-cycle soak | Idle < 250 MB; preset load < 100 ms; zero audio-thread allocations; growth < 5 MB |
| **Loudness and mono** | ITU-R BS.1770 / EBU R128 loudness of all factory presets; fold-down correlation; sub summing | Default loudness within ±1.5 LU of library median; limiter ceiling ≤ −1 dBTP; sub below 120 Hz mono; typical pad fold-down loss ≤ 3 dB RMS and stereo correlation ≥ 0.5 |

Run `pluginval` at strictness 10 for VST3, `auval` for AUv2, Pro Tools validation for AAX, and `clap-validator` when CLAP ships. Measure CPU and xruns inside real hosts as well as the standalone harness.

### 12.2 Musical acceptance tests

Prepare **12 scored cues, 45–90 seconds each**, using only factory presets, documented controls, and DAW automation:

1. Felt piano and strings emotional theme.
2. Thriller tension and pulse.
3. Hybrid action cue with low brass, braam-like layer, and percussion.
4. Mysterious evolving atmosphere.
5. Solo cello or violin theme; if the solo gate is not met, replace it with a hybrid chamber lead.
6. Low-brass swell with choir.
7. Wordless choir bed.
8. Timpani, taiko-style drums, and metals feature.
9. Trailer riser, impact, and sub drop.
10. Electronic/sci-fi lead and bed.
11. Revision test with stems, tempo change, and re-arranged section.
12. Exposed-limits cue — checks honesty of claims; not expected to replace a sampled orchestra.

**Expert rubric:** 12 working composers or sound designers who did not build the product rate each cue from 1–5 on timbre for role, dynamics and expression, mix readiness, musical impact, work-flow speed, and distinctiveness. **Release gate:** mean ≥ 3.8 across the 11 core cues; no core cue below 3.3; at least 80% of experts would use it in a paid cue; no recurring artifact cited by more than 20% of reviewers.

**Blind benchmarks:** independent administration, matched integrated loudness and peak, randomized order, MUSHRA-style 0–100 scale with hidden reference and anchor. Panels: at least 12 experts for pilot decisions and 20 target users for launch claims.

- Hybrid and motion textures versus Zebra 3/ZebraHZ and Phase Plant.
- Mallets, metals, and membranes versus Chromaphone 3.
- Felt piano versus Pianoteq; solo bowed string versus SWAM, where licences permit testing.
- Warm pads and leads versus Surge XT.

**Target:** non-inferiority against the closest benchmark — the lower 95% confidence bound of the mean difference is no worse than −10 MUSHRA points. Winning is not required. For felt piano, harp, mallets, timpani, and solo cello, at least 60% of experts must rate the result usable in a professional cue. Do not benchmark a pure-code instrument against sampled orchestra libraries as if it should win.

**Usability test:** 8–10 composers new to the synth complete five tasks: find a patch for a written brief, shape it with macros, switch articulation, automate dynamics, and save/recall a cue. **Targets:** 90% task completion without help; median time from opening to a brief-fit starting patch ≤ 45 seconds; System Usability Scale ≥ 75; zero critical failures. Repeat recall in a fresh DAW session and require exact state restoration.

### 12.3 Compatibility matrix

**Launch-tier formats and hosts:** VST3 and AUv2 in Logic Pro, Cubase/Nuendo, REAPER, Ableton Live, Studio One, and Digital Performer; AAX in Pro Tools. Check FL Studio VST3 and Bitwig VST3 as second tier. CLAP is post-launch.

**Systems:** Windows 10/11 x64; macOS current and previous major release on Apple Silicon and Intel. Test a mid-range Windows laptop, an Apple Silicon laptop, and a desktop workstation; 44.1/48/96 kHz; buffers 64–1024; generic MIDI keyboard, sustain pedal, and at least two MPE controllers.

**Each cell tests:** install and scan, 20 loaded instances, MIDI 1.0, MPE/poly aftertouch, CC automation, tempo sync and transport locate, offline bounce with tails, freeze/flatten, undo, save/reopen recall, HiDPI resizing, sleep/wake, and sample-rate changes. Add stem outputs only when that feature ships.

Classify failures as **Blocker** (crash, data loss, failed validation, wrong recall, silent output), **Major** (audible glitch, broken automation, unusable UI), or **Minor**. Launch requires zero open Blockers and zero open Majors on launch-tier cells.

### 12.4 Beta and release gates

**MVP / closed beta gate:** technical harness passes aliasing, tuning, stability, determinism, transition, and 64-voice CPU tests; `pluginval`/`auval` pass; 8 of 12 cues complete; 5–8 usability testers complete core tasks; smoke tests pass in four launch DAWs. Recruit **12–15 external testers** for a 4-week beta.

**1.0 launch gate:** **25–30 working composers** across host and platform combinations for 6–8 weeks. Require zero data-loss reports, at least 99.5% crash-free beta sessions, no open Blocker/Major on launch cells, at least 60% of testers using it in a real or portfolio cue, and a 24-hour soak plus 20-instance test passing. Add the full blind benchmark panel, final usability round, accessibility check, all-day saturation run, and signed clean-machine installer test.

**Must-do for MVP:** aliasing, tuning, stability, determinism, CPU, transitions, `pluginval`/`auval`, core cue review, small usability round, four-DAW smoke test, small beta.

**Must-do for 1.0:** full launch-tier DAW matrix including AAX when shipped, 20-user blind benchmarks, 25–30 composer beta, loudness/mono library audit, 20-instance and 24-hour tests, accessibility audit, and any stem/surround validation for shipped features.

**Stop-ship conditions:** any crash or data loss, recall or offline-bounce mismatch, failed host validation, audible aliasing on default presets, unresolved click on normal play, failed sample-free audit, or a core sound family rejected by experts.

---

## 13. Roadmap, budget, and risks

Assumptions: 1–4 founders; Windows/macOS launch with VST3, AU, and gated AAX; fixed four-lane hybrid engine; seven macros; stereo first. Estimates are planning ranges, not guarantees, and exclude founder salaries unless stated.

### 13.1 Phased roadmap

| Phase | Duration (small team) | Milestones | Exit criteria |
|---|---|---|---|
| **0. Feasibility prototype** | 6–8 weeks, 2 people | Core C++ engine outside JUCE; four lane stubs; modal and waveguide proof; one FDN reverb; standalone harness; benchmarks | Deterministic renders; no audio-thread allocation or clicks; one credible flagship model and three hybrid presets; CPU measured; architecture accepted |
| **1. Alpha build** | 10–12 weeks, 2–3 people | All four lanes, filters, basic modulation, seven macros, Play/Edit/Mod/FX screens, browser, 48–64 presets, VST3 + AU dev builds, state recall | 64 voices under Studio target in a real host; 3 demo cues; 8 external composers can load, automate, and recall; no P0 bugs |
| **2. Private alpha / hardening** | 8–10 weeks, 3 people | FDN Room/Hall/Plate, delay/chorus, MPE/PolyAT, CC1/CC11, keyswitches, microtuning, 3 modelled instruments, 100 presets, expression maps for two DAWs | 20 testers across Reaper, Logic, Cubase, Studio One, Ableton; `pluginval`/`auval` pass; CPU and determinism gates pass; usability target met |
| **3. Public beta and AAX gate** | 10–12 weeks, 3–4 people | AAX onboarding started in month 1; 150+ presets, installers, signing, trial/licensing, docs, 10 demo cues | 4 weeks with no P0; AAX loads in shipping Pro Tools if claimed; no host-blocking bug; ≥ 30–40% of engaged beta users would buy at target price |
| **4. v1.0 launch** | 4–6 weeks, 3–4 people | 200 presets, tutorials, store, support process, launch campaign, bug-fix freeze | Signed installers pass clean-machine tests; host/format matrix passes; support process defined; AAX included or 1.1 date committed |
| **5. v1.1 / v2** | 3–4 months post-launch | AAX if gated, CLAP, tested stem buses, MTS-ESP client, MIDI 2.0 adapter, shimmer, one more flagship model, preset packs | Only user-requested features ship; no regression in CPU or stability |

**Calendar estimate:** 11–14 months to 1.0 with two full-time founders plus contractors; 9–11 months with three full-timers. Add a 15–20% buffer. The red-team review recommends keeping the v1.0 scope narrow enough that these dates survive one missed milestone.

### 13.2 Staffing

- **Minimum:** one senior C++ DSP engineer (engine, formats, performance) and one product/UX/sound-design founder who can test, write presets, and manage releases. This is aggressive.
- **Preferred launch team:** add a plugin/UI engineer or experienced contractor for 8–12 weeks, a sound designer/composer for 6–10 weeks, and a QA contractor during beta.
- **Contract:** UI visual designer (3–5 weeks), demo composer (4–6 weeks), copy/manual editor, legal/licensing review. One person owns AAX onboarding from week 1.

### 13.3 Bootstrapped budget (excluding founder salaries)

| Item | Estimate |
|---|---:|
| Dev machines, test hardware, CI | $1,000–3,000 |
| JUCE licences (Indie/Pro per developer; see Section 11.4) | $0–7,000 |
| Apple Developer $99/year; Windows OV signing $150–300/year; AAX tools no fee, iLok hardware | $300–600/year |
| UI/visual design contractor | $4,000–12,000 |
| Preset/demo composer and launch video assets | $5,000–16,000 |
| QA/testers and beta incentives | $2,000–6,000 |
| Website, e-commerce, email | $1,000–4,000 |
| Legal: EULA, privacy, licence/patent review | $1,000–5,000 |
| **Subtotal** | **$14,000–45,000** |
| Contingency, 20% | $3,000–9,000 |
| **Total non-salary** | **$17,000–54,000** |

With modest founder pay, add roughly $150,000–300,000 over 12–15 months. These are rough planning ranges; contractor rates and scope vary widely.

### 13.4 Build versus adopt

- **Build:** core DSP engine, modal/waveguide models, modulation, preset system, scoring UX, factory library, demo cues. This is the product.
- **Adopt:** JUCE 9, CMake, JUCE native GUI, `pluginval`, `auval`, Catch2, CI, merchant-of-record storefront, PACE signing. Do not build a framework, shop, auth system, or copy-protection scheme. Licence no GPL code; implement from papers or permissive sources.
- **Cut from 1.0:** CLAP, Linux, surround/Atmos, native MIDI 2.0, MTS-ESP, layer morphing, serial/cross-layer routing, freeze/reverse, shimmer, AUv3, sample/wavetable import, deep modular patching, full expression-map export beyond two validated DAWs, dedicated stem buses.

### 13.5 MVP versus 1.0 planning view

This is a planning summary. The [Canonical v1.0 scope](#canonical-v10-scope) table in Section 1 is authoritative.

| Area | MVP / private alpha | v1.0 |
|---|---|---|
| Engine | Four lanes, parallel, main SVF + one character filter, basic mod matrix | Full modulation set, MSEGs, 16-step ostinato, MPE/PolyAT, deterministic render, quality tiers |
| Content | 48–64 presets, 2 flagship instruments, 3 demo cues | 200 presets, 24 hero presets, 3–4 flagship instrument families, 10 demo cues |
| FX | Temp delay/chorus, one FDN reverb, drive, mono bass, limiter | Tuned Room/Hall/Plate FDN, tempo delay, chorus/ensemble, drive set, tone, mono bass, limiter |
| Work flow | Play, browser, Edit, basic Mod/FX, keyswitches | Full six views, articulation selector, two validated expression maps, `.scl`/`.kbm`, MIDI Learn, undo/redo, A/B |
| Formats | VST3 and AU dev builds | VST3 (Win/macOS), AUv2 (macOS); AAX only if validated; stereo |
| Quality | Technical harness, 4-DAW smoke, 12 external testers | Full matrix, expert blind review, 25–30 composer beta, accessibility, 24-hour soak, clean-machine installers |

### 13.6 Top risks and kill criteria

| Risk | Mitigation | Kill / pivot criterion |
|---|---|---|
| **DSP quality falls short** | Weekly blind auditions; one flagship modelled instrument first; mix-ready factory presets | If no flagship instrument passes blind preference or production usability by week 14, change model or scope |
| **CPU too high for scoring templates** | Per-module budgets; SIMD; shared bodies; quality tiers; per-preset caps | If 10 instances cannot run a dense cue on the reference machine, cut modal counts, unison, and voice cap before launch |
| **Scope creep into a modular platform** | Fixed four lanes; module freeze after alpha; post-1.0 gates | Any feature not used by two demo cues waits for v2 |
| **AAX / format delays** | Start PACE onboarding in month 1; VST3/AU first | If AAX is not loading by beta exit, ship 1.0 without it and state 1.1 timing; do not delay more than six weeks |
| **Presets or UX feel amateur or slow** | Loudness-normalise; measure time-to-sound; test with five composers per phase | Failing presets are rebuilt or removed; failing screens are redesigned, not documented around |
| **Weak demand for "pure code"** | Waitlist and price test during alpha; demo the sound first | If fewer than 25–30% of engaged beta testers would buy at target price, change positioning or add a must-have work-flow feature |
| **Licence or no-sample claim fails** | Provenance manifest; CI scans; notices; legal review | Any GPL/AGPL code or unattributed data blocks release; unresolved patent exposure blocks that feature |
| **Small-team burnout and cash** | Two-week sprints; monthly go/no-go; 20% buffer; no single-point contractor dependency | If two consecutive milestones miss by over four weeks, cut v1 scope instead of extending crunch |

### 13.7 First five sprints (two weeks each)

1. **Engine skeleton:** repository, CMake, core/JUCE split, standalone harness, event queue, PolyBLEP oscillator, TPT SVF, ADSR, test and benchmark harness. *Done:* standalone plays and passes golden-render, tuning, and no-allocation tests.
2. **Four lanes and macros:** lane mixers, lane envelopes/filters, noise/sub/transient, seven macro routing, preset serialization, gain/loudness calibration. *Done:* hybrid pad, braam, and sub-drop presets; CPU measured.
3. **Modal core:** exciter + modal bank, shared bodies, membrane and struck-metal tests, two candidate modeled instruments, waveguide feasibility spike. *Done:* 24–32 voice modal instrument passes CPU and quality gate.
4. **Space and tone:** 16-line FDN Room/Hall/Plate, delay, chorus, mono bass, safety limiter, oversampling scaffolding, quality-tier settings. *Done:* four cue-ready presets survive sweep and stress tests with no clicks, NaN, or clipping.
5. **Plugin shell and Play UI:** VST3 + AU wrappers, automation/state recall, Play screen, basic browser, 12 presets, `pluginval`/`auval`, five-composer smoke test. *Done:* loads in Reaper and Logic, recalls correctly, issues logged for alpha.

---

## 14. Decision log and key sources

### 14.1 How conflicting recommendations were resolved

| Conflict | Resolution | Why |
|---|---|---|
| Seven or eight macros (one report added "Drama") | **Seven:** Dynamics, Timbre, Air, Motion, Space, Width, Weight | A vague eighth macro weakens muscle memory. CC1 and CC11 already cover live intensity and phrase gain. |
| Launch library: 80, 200, or 250–300 presets | **12 prototype → 48–64 alpha → 120 beta → 200 at 1.0 → 300 by 1.x** | Enough for a credible commercial launch, few enough to QA properly. |
| AAX required at launch or gated | **Start onboarding month 1; ship in 1.0 only if validated; otherwise 1.1** | Pro Tools matters in post, but an untested or late AAX build must not block the product or damage trust. |
| Semi-modular routing, cross-lane modulation, layer morphing | **Cut from 1.0**; parallel lanes only | Modular depth is not the product's core job. It multiplies test and preset-support cost. |
| Internal step sequencer: essential or scope trap | **Include a compact 16-step engine in 1.0**, triggering existing voices | Pulses and ostinati are a core scoring family; the feature is cheap only if it reuses notes and adds no second synth. |
| Physical-model-first or hybrid | **Hybrid with Body lane** | Pure physical modelling cannot efficiently cover pads, large ensembles, choir, and brass. Physics becomes the distinctive organic layer. |
| Solo bowed strings as an unconditional flagship instrument | **Gate by week 14** | Bowed waveguides are the highest-risk flagship instrument. Chamber strings can ship without them; never delay 1.0 for a non-convincing solo. |
| Stereo, stem buses, or surround at 1.0 | **Stereo first; tested stereo buses in 1.1; immersive in v2** | Multichannel buses are host-dependent and hard to validate. Film stems can be produced with separate instances until dedicated buses pass testing. |
| Which DAW articulation maps to promise | **Cubase/Nuendo and Logic Pro first**; add others only after validation | Two tested maps build trust; six untested maps destroy it. |
| Composer library size for launch | **200 curated presets, 24 hero presets** | Matches the price tier without quantity inflation; sound quality and curation matter more than raw count. |
| Price: $149, $199, or €249 | **$199 / €199 list, $129 / €129 launch** | Sits below Zebra 3, matches Chromaphone/Phase Plant/Pigments list tier, leaves a sales floor. Validate with beta demand testing. |
| Free Surge XT as a benchmark | **Treat as the value floor; do not race it** | Compete on scoring flow, modelling depth, and hybrid sound, not on being cheap or feature-count maximalism. |

### 14.2 Strongest defensible product definition

> A pure-code cinematic scoring synthesizer built for hybrid film, TV, and game music: warm harmonic layers, a procedural exciter-plus-resonator body engine, digital edge, and noise/sub/impact utilities under one expressive, MPE-ready voice. Every preset shares seven performance macros and a scoring-first browser organized by dramatic role, with articulations and host automation that fit real cue work. It competes on zero-sample work flow, hybrid sound quality, low load, and playable modelled percussion, keys, plucked, and solo voices — not on replacing recorded orchestral libraries.

### 14.3 Recommended next step

Do **not** start with UI polish, a 200-preset library, or marketing. Proceed to the 6–8 week feasibility prototype and pass four proof gates:

1. **Organic proof:** a felt piano and a modal mallet/timpani/plucked family that composers rate usable in a paid cue.
2. **Hybrid proof:** 64 dry hybrid voices meet the Studio CPU target in a real host, with deterministic renders and no audio-thread allocation.
3. **Solo spike:** determine by week 14 whether the waveguide bowed-string voice is convincing enough to be a flagship.
4. **Cue proof:** three 60–90 second demos (intimate, tension, hybrid action) built only from prototypes and assessed blind by working composers.

If those pass, build outward in the order in Section 13. If the organic proof fails, fix the model before writing another feature. If the CPU proof fails, cut modal counts and voice caps before writing marketing. The concept is strong; the product lives or dies on the first flagship instruments and the honesty of its claims.

### 14.4 Key sources

**Load-bearing claims and where they come from**

| Claim | Evidence |
|---|---|
| JUCE 9 tiers, revenue/funding limits, seat terms, and no native CLAP | JUCE 9 EULA and pricing page; JUCE 9 release announcement |
| VST3 3.8 is MIT-licensed | Steinberg VST 3 licensing portal and VST 3.8.0 release notes |
| Competitor prices, formats, and engine traits | Official product pages listed below, checked 20 December 2026 |
| 16-line FDN as the lowest useful order for smooth high-quality reverb; optional velvet-noise density | Prawda et al., DAFx 2020; Fagerström et al., DAFx 2020 |
| GPU cymbal models use over 2,000 modes per cymbal and are costly for a full kit | Skare and Abel, DAFx 2019 |
| Modal resonator banks fit percussion; physical models need careful stability and cost control | Avanzini and Marogna; Bilbao et al., NESS Project; Smith, CCRMA |
| TPT/ZDF filter stability, PolyBLEP, and antiderivative anti-aliasing | Zavalishin; Välimäki et al.; CCRMA ADAA notes |
| MTS-ESP client licence and free MTS-ESP Mini | ODDSound MTS-ESP repository |
| CPU, voice, latency, and mode-count figures in Sections 4, 10, and 12 | Design targets derived from the agent review, not measured results. The feasibility prototype must validate them before any are published as claims. |

**Licensing, formats, and standards**

- JUCE 9 EULA (17 June 2026): https://juce.com/legal/juce-9-licence/
- JUCE pricing and licence FAQ: https://juce.com/get-juce/
- JUCE 9 release announcement (21 July 2026): https://forum.juce.com/t/juce-9-is-available-now/69175
- VST 3 licensing portal (MIT since 3.8): https://steinbergmedia.github.io/vst3_dev_portal/pages/VST+3+Licensing/VST3+License
- VST 3.8.0 SDK release notes: https://forums.steinberg.net/t/vst-3-8-0-sdk-released/1011988
- Avid AAX SDK developer information: https://developer.avid.com/aax
- iPlug2: https://github.com/iPlug2/iPlug2 · DPF: https://github.com/DISTRHO/DPF
- MTS-ESP library and licence: https://github.com/ODDSound/MTS-ESP
- MIDI Association, MPE overview: https://midi.org/mpe-midi-polyphonic-expression
- Steinberg Cubase expression maps: https://www.steinberg.help/r/cubase-pro/15.0/en/cubase_nuendo/topics/expression_maps/expression_maps_c.html

**Competitors and market (official pages, checked 20 December 2026)**

- u-he Zebra 3: https://u-he.com/products/plug-ins/zebra3/index.html
- u-he product list (Zebra Legacy): https://u-he.com/products/index.html
- Applied Acoustics Systems Chromaphone 3: https://www.applied-acoustics.com/chromaphone-3/ and manual: https://www.applied-acoustics.com/chromaphone-3/manual
- Kilohearts Phase Plant: https://kilohearts.com/products/phase_plant
- Modartt Pianoteq: https://www.modartt.com/pianoteq
- Audio Modeling SWAM Violin: https://www.audiomodeling.com/products/swam-violin
- Spectrasonics Omnisphere 3 purchase page: https://www.spectrasonics.net/products/omnisphere/buyomnisphere.php
- Xfer Records Serum 2 manual: https://www.xferrecords.com/manual/serum-2/docs
- Arturia Pigments: https://www.arturia.com/store/products/software-instruments/pigments
- Surge XT FAQ: https://surge-synth-team.org/surge-xt/faq

**Synthesis, DSP, and audio engineering**

- Julius O. Smith III, physical-modelling and virtual-acoustic-instrument publications, CCRMA: https://ccrma.stanford.edu/~jos/jnmr/jnmr.pdf
- Bilbao et al., *Physical Modeling, Algorithms, and Sound Synthesis: The NESS Project*, Computer Music Journal 2020: https://www.mdphys.org/PDF/cmj_2020.pdf
- Avanzini and Marogna, modal synthesis of percussion: https://avanzini.di.unimi.it/downloads/publications/avanzini_taslp10.pdf
- Skare and Abel, DAFx 2019, real-time modal synthesis of crash cymbals: https://www.dafx.de/paper-archive/details/qe8SzTmE_uIgihtLswWFFA
- Prawda et al., DAFx 2020, flexible real-time reverberation synthesis: https://dafx2020.mdw.ac.at/proceedings/papers/DAFx2020_paper_51.pdf
- Fagerström et al., DAFx 2020, velvet-noise feedback delay network: https://dafx2020.mdw.ac.at/proceedings/papers/DAFx2020_paper_23.pdf
- Zavalishin, *The Art of VA Filter Design*: https://isabelgk.github.io/va-filter-design/
- Välimäki et al., PolyBLEP oscillator paper: https://mac.kaist.ac.kr/pubs/ValimakiPeknenNam-jasa2012.pdf
- CCRMA, antiderivative antialiasing notes: https://ccrma.stanford.edu/~jatin/Notebooks/adaa.html
- Bank, Zambon, and Fontana, *A Modal-Based Real-Time Piano Synthesizer*, IEEE TASLP 2010 (cited in physical-modelling review).

*Prices, licences, and product features change. Re-check official sources before making purchase, build, or marketing decisions. This blueprint is a research and design document, not legal advice or a guarantee of performance.*
