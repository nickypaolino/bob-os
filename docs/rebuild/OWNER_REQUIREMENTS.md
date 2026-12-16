# Owner requirements and project history (the part the first handoff left out)

Source: the owner's pasted full transcript of the earlier audit conversations (Claude desktop app, then Antigravity), 2026-12-15. This file is the durable copy of **what the owner said and decided**. If anything here conflicts with `stage3_rebuild_blueprint.md`, this file wins (it is the owner's own words), then fix the blueprint.

## 0. Who/what
Owner: Nick (non-embedded-specialist, pays per token, very frustrated by lost context and repeated questions). Product: firmware for the M-VAVE FM-1 (JieLi AC7911B, 581,564 B app slot, two cores) based on jakehandy/h1 on charlesvestal/fm1-base. Goal: **"a rock-solid, zero-glitches, immediately playable techno / house / hip-hop groovebox"** that feels like "a $1000 tiny teenage engineering synth".

## 1. History in one paragraph
Stock H1 v0.4.0 (`144e131`, branch `main`) was smooth. An AI agent (Antigravity, "AG") then made ~110 commits (`claude/changes`, `ffdc4a2`, 91 files, +38,823/−17,390) adding ACID, URCHIN (FM), BUSH (wavetable), SLAB, a new sequencer, 16 voices on two cores, a new mixer/FX, a settings hub, welcome screen, web editor and Easter eggs, and deleted TWANG/BARD/PLUNK and ~40 stock algorithms. Result on hardware and web emu: crackle that starts randomly and never stops (all outputs, even idle), a "broken fart" collapse with 4-6 notes, screen freezes **everywhere**, key lag and double triggers, 2.6 s slower boot, BUSH nearly kills the firmware, BONK sounds different live vs sequenced. A forensic audit (5+4 subagents) concluded: the engine is overloaded, drawing is 3-20× slower than stock, two cores race on shared data, and the sequencer has a possible endless loop (`mlen=0`). Decision: **rebuild from stock, one feature at a time, gated by automated tests**. `claude/changes` is a source of ideas only; no code is merged from it. Full evidence: `instrument_roster_audit.md`, `stage3_rebuild_blueprint.md`.

## 2. Owner's decisions (final answers)
1. **Instruments:** "go back to the stock sounds completely" (all 16 stock incl. TWANG, BARD, PLUNK, every stock algorithm, bit-identical, undo every DSP change AG made). Then rebuild ACID, URCHIN, BUSH, SLAB **one at a time in later rounds**. "All of them [deleted algorithms] need to come back to replace the presets we added." PLUNK and TWANG "were useful". (This overrides the audit's draft "CUT BARD": restore all stock first; a tighter roster is a later joint phase.)
2. **TWANG sample compression:** approved in principle but **do not work on it now**; bring BUSH back in a later round.
3. **FX sends:** "do it Digitakt style" and "do as many things Digitakt style as you can across the entire new strategy". (Owner did not know what per-track sends are: each track has its own reverb-send and delay-send amount feeding ONE shared reverb and ONE shared delay. Explain again in plain words when it comes up.)
4. **Sidechain:** MUST HAVE. "Do whatever Elektron does": master-bus compressor, selectable trigger track (default the kick), threshold/ratio/attack/release/mix, for house/techno pumping.
5. **Saved songs (Cartridge Bay):** 2 for now ("open to 3", expand later). The Cartridge Bay **stays** (it is where saved songs load). The **welcome screen goes**.
6. **Second core:** fine, but only with the per-voice knob copy + double-buffered parameter design (blueprint §0.6). Blueprint recommends single-core first.
7. **Feel:** stock is "functionally a bit sloppy" but "the FEEL, the animations are beautiful, the flow of the animations is incredible, and the general sound choice/quality" is the product. **Keep stock animations and sound; fix functional sloppiness. Easter eggs removed completely; heavy animations (the 3-20× ones: KNOT, LAVA, ACID, PIP, INK, TIDE...) brought back to stock cost.**

## 3. Sequencer: the owner's brief (build Digitakt-style FROM THE GROUND UP)
"The entire point of this is to implement Digitakt-style sequencing from the ground up." The stock/AG sequencers are references only.
- **"4×8×64"** = 4 patterns per bank × 8 tracks × up to 64 steps per track (shown as four 16-step pages).
- Grid record (REC + step keys), **live record = hold REC + PLAY** (replaces AG's SEQ→EUC→SONG→LIVE cycle which "doesn't make sense"; in AG's LIVE page REC arms the track and starts on the first note), p-locks (hold a trig, turn a knob; also captured from knob moves during live record), lock-only trigs, micro-timing, per-track length and speed, conditions/probability (incl. FILL), copy/paste (trig/page/track/pattern), slides, ratchets, swing.
- **Owner marked broken in AG and needing "complete reassessment and rebuild", with unclear placement in the sequencer design:** p-locks, slides, drum ratchets, trig conditions, microtiming and swing ("do not accurately do what they say"), per-track speeds ("timing is fucked everywhere"), song mode/chaining, live record/overdub/erase ("freezes"), save/load of patterns ("terrible and doesn't make sense"). **Undo: OK (keep).** **Sound locks: never used, unnecessary (cut).**
- **Song mode: CUT for now. Instead implement basic pattern chaining** (queue A→B→C, switch at pattern end, no flash write during playback).
- **Euclid: MUST KEEP, "so fun when it works", needs a full rebuild.** Verified AG bugs: one set of Euclid settings per track instead of per drum lane (BONK has 12 lanes); black keys change which lane the knobs edit without reloading the lane's values, so notes are lost; the first knob turn overwrites the whole track (defaults 5 pulses, C-E-G); shortening LEN leaves stale trigs; LEN changes the whole track's length; only 11 black keys for 12 lanes; settings not saved; regenerating orphans p-locks; black keys sound the drum while stopped. The Euclid *generator math is correct* (keep it); the UI wiring/state is wrong. Owner also suspected an edit on one track affects the whole mix: could not be reproduced on host (other tracks bit-identical); if it still happens on hardware it is likely CPU overload. **Never closed: ask the owner on hardware.**
- **Voices (SLOOP model, owner's reference):** synth tracks share an 8-voice pool; drum track(s) have a separate 6-voice pool that never steals from synths. Owner is "okay with dropping to 8 [from 16] but that seems hyper limiting".
- **Punch-in FX: MUST HAVE** (live performance). **Settings hub: MUST HAVE but "we need to figure out how to better implement"** (design together, Phase 4).
- **Sampled drums (PLUNK-style):** owner open to it, asked for pros/cons (blueprint §5 has them; recommendation: restore PLUNK; later maybe a small hybrid sample set).

## 4. Instruments: the owner's wishes
- Triage (all AG instruments): "broken, sounds like shit, presets are bad, freezes" (every one). **ACID "does NOT sound like a 303 nor operate like one"**: must be rebuilt as a real 303 (one voice, saw/square, 18 dB/oct diode-ladder LP, env mod, accent, slide as portamento driven by sequencer step flags).
- **URCHIN FM (rebuild later):** "fill bass, melody, pads and lead", plus FM drums if they fit: gassy electric pianos, metallic bells and chimes, punchy/evolving basses, snappy percussion, complex shifting sound design. Settings per track.
- **BUSH wavetable:** "a HUGE win if we can get this operating properly", MUST, improved from the ground up (keep all mip tiers, render compiled for speed, stack < 1.5 KB).
- **SLAB chords:** MUST, rebuilt from the ground up.
- All four new instruments: MUST, "improved from the ground up", one at a time.

## 5. Hardware / platform answers
- Screen freezes: **everywhere**. Key/encoder lag and double triggers: **yes**. Crackle: on **every output** (speaker, headphones, USB), random start, never stops, even idle; owner suspects COZY. Boot slower. Battery seems OK.
- **Web editor + Serum .fxp import: CUT FOR NOW** (keep in git history). **Web emulator must match hardware exactly** ("essential for beta testing"): implemented as the emu/host parity gate.
- Optional: one ≤5 s USB-audio clip of a 4-note COZY chord (blueprint §9 has the Mac steps) to prove/disprove the ~172 Hz buffer-repeat theory [HW-UNPROVEN].

## 6. Top technical findings (details in the blueprint §2 and audit)
P0: second-core stack overflow (BUSH ≈3,000 B vs 2,816 B default, `cpu2_stack` unset, `cpu2_fallback=true`); audio-interrupt endless loop when `mlen=0` during bank load (seq.c:513, :1087-1091); audio overrun from 16 voices with no cut for held notes; hot loops built for size (-Oz/SMALL). P1: per-voice `block()` rewriting instrument-global knobs while the other core reads them (synth.c:1678-1697); BUSH patch and ORBIT `spin_ph` shared between audio/UI; torn bank saves; FX taken from pattern instead of instrument; saved-state slots shifted; live vel 127 vs seq vel 100; screen drawing 3-20×; HAUNT inverted strobe (photosensitivity), Easter eggs in normal play. Core audio rotted on Dec 13-14 (2c8911e sequencer, 85003d1 mixer, 9bbdf69 two-core split, 8e5c50d 16 voices) before the Dec 15 flash-squeeze commits (dabd5cf, bb014a6, 390c0c8, 728618f).

## 7. Corrections to the Phase 0 handoff (answering the owner's challenges)
- **COZY silence failure is STOCK behaviour**, measured on `144e131` itself. It is **not** something AG broke. The crackle the owner hears on the broken branch is a separate, real-time-overload effect. Whether COZY's long ring-out is an intended pad tail or a defect (reverb/echo tail vs voice) is **uninvestigated**; investigate before deciding (see HANDOFF §6). Restoring stock keeps it either way.
- **Pre-limiter peaks >1.0 are how stock works** (a limiter at the output handles chords). Changing instrument gains to "fix" it would change the sound the owner loves. Recommended: keep stock gains and limiter; change the *gate* (post-limiter + limiter-reduction metric). Owner to confirm.
- **Restoring stock** is Phase 2a/early; in practice the rebuild branch already *is* stock, so "restore" mostly means: do not lose stock behaviour while adding the engine changes (gates enforce bit-identical stock PCM).
- The "stock already has a sequencer" finding only means the parity gate used stock's simple step sequencer as its baseline. **It does not change the plan: the Digitakt-style sequencer (Phase 3) is built from scratch.**

## 8. Answers added 2026-12-15 (late)
- **Drum-pool instruments (6-voice pool): BONK and TILT** (owner), **plus PLUNK** (added by the agent as percussion; owner allowed it). Everything else is a synth track on the 8-voice pool. TWANG stays synth.
- **Euclid edits change the WHOLE mix on hardware** (on the AG branch). Not reproduced on host. Phase 3 needs a track-isolation gate and an owner hardware check.
- Owner's budget is tight: prefer small steps, minimal chatter, no re-asking.
- **COZY's DUST noise bed: keep as COZY's character** (owner, 2026-12-15). Do not change cozy_post.
- **Phase 3 defaults confirmed (owner, 2026-12-15):**
  1. Default 8-track template (`T1 BONK`, `T2 TILT`, `T3 PLUNK`, `T4 LAVA`, `T5 COZY`, `T6 ORBIT`, `T7 TIDE`, `T8 PIP`) approved; **track instrument reassignment via `PRESETS` must be dead-simple** (select track via `Hold SEL + white key 1–8` → turn `PRESETS` encoder to swap instrument on that track immediately, `ALGORITHM` for its algorithm, pool `SYN`/`DRM` updates automatically).
  2. Punch-in FX trigger (`Hold FX + white keys 1–4`) approved for now; **expand to 8–10 punch-in FX in a later round** if Flash/RAM fits (white keys 1–10 ready).
- **CI / Flashing workflow:** Owner flashes by downloading `h1.fwsc` built by GitHub Actions (`.github/workflows/ci.yml`), which currently only triggers on `main`. Ask before modifying `ci.yml` / pushing `rebuild/main`.
