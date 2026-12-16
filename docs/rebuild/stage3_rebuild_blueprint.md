# Stage 3: Final audit and clean-rebuild blueprint

**Strategy:** The broken branch `claude/changes` (ffdc4a2) is a source of ideas only. **No code is merged across from it.** We start a fresh branch from `main` (144e131) and add features back one at a time. Nothing moves to the next phase until it passes the automated checks in §6.

Evidence: [instrument_roster_audit.md](file:///Users/nickpaolino/.gemini/antigravity/brain/9aed573c-101f-4a4b-bf55-c71311813a95/instrument_roster_audit.md) and the subagent reports in `scratch/`. All measurements are from host builds of each tree. Anything not yet seen on hardware is marked [HW-UNPROVEN].

---

## 0. Decisions locked (Dec 15)

| # | Decision |
|---|---|
| 1 | Stock 16 instruments only, restored exactly. ACID, URCHIN, BUSH and SLAB are rebuilt one at a time in later rounds. |
| 2 | TWANG sample compression is approved but deferred until BUSH returns. |
| 3 | Digitakt-style everywhere: per-track reverb and delay sends to shared FX, trig and lock workflow, page layout. |
| 4 | Sidechain the Elektron way: master-bus compressor with a selectable sidechain source track (default the kick track) and threshold, ratio, attack, release and mix controls, for kick-driven pumping in house and techno. |
| 5 | 2 saved song slots in Cartridge Bay. |
| 6 | Second core allowed, but only with the per-voice knob copy plus the double-buffered parameter design. |
| 7 | Keep stock's animation feel and sound quality ("$1000 TE feel"); fix its functional sloppiness. Animations stay, Easter eggs go, and every draw stays within stock cost. |

## 1. Why everything is broken

Your answers (freezes everywhere, crackle that starts at random and never stops, key lag and double triggers) match the code findings. **The problem is the engine, not any one instrument.**

```mermaid
flowchart TD
  A["Engine rewrite Dec 13-14: 16 voices, voices split across both cores, new mixer, new sequencer"] --> B["Audio CPU per block up 2-8x"]
  C["Size-over-speed builds on hot audio loops: -Oz, SMALL"] --> B
  D["Screen drawing 3-20x slower than stock"] --> E["Main core starved"]
  F["Second-core stack 2,816 B; BUSH needs about 3,000 B"] --> G["Second core likely crashes, falls back to one core"]
  B --> H["Audio block overruns"]
  G --> H
  H --> I["Buffer repeats: crackle, then the 'broken fart' collapse"]
  E --> J["Screen freezes, key lag, double triggers"]
  K["Data races between the cores on shared knob, patch and pattern data"] --> L["Wrong sounds, voices leaking into each other, torn saves"]
  M["mlen=0 window during bank load"] --> N["Endless loop in the audio interrupt"]
```

[HW-UNPROVEN] The collapse being a repeating buffer is still unproven on hardware. The USB clip (§9) will confirm or rule it out.

---

## 2. Ranked defects (all of them are fixed by the rebuild, not by patching)

| Pri | Defect | Where | Commit / origin | Hits |
|---|---|---|---|---|
| P0 | Audio interrupt loops forever when `mlen=0` during a bank load | seq.c:513, :1087-1091; app.c:535 | sequencer era (2c8911e onward) | Both |
| P0 | Second-core stack overflow on BUSH (≈3,000 B vs 2,816 B available) | fm1.toml (no `cpu2_stack`); inst_shrub.c render | bb014a6/390c0c8 made it worse | HW |
| P0 | Audio CPU overrun: 16 voices, guard never cuts held notes | synth.c:283-300 | 8e5c50d, 9bbdf69 | Both |
| P0 | Hot DSP loops built for size instead of speed | inst_shrub.c:105,1125,1669; seq.c:1077 | dabd5cf, bb014a6, 390c0c8 | HW |
| P1 | Mod-envelope `block()` called per voice rewrites the instrument's global knobs while the other core reads them | synth.c:1678-1697 | voice split | Both |
| P1 | BUSH patch `BP` written from the UI, pattern load and the audio block, with no locking | seq.c:2407, inst_shrub.c:948 | — | Both |
| P1 | ORBIT `spin_ph` shared between audio and screen | inst_orbit.c:19,252 | — | Both |
| P1 | Torn bank saves pass the checksum; a failed load writes stale data into the new slot; flash written during playback | seq.c save path | H1SQ v6 | HW |
| P1 | FX taken from the pattern (`sq_fx`, defaults to COZY's) instead of the instrument | synth.c:2414 vs stock :2173 | 85003d1 | Both |
| P1 | Stock saved states load onto the wrong instruments (slots shifted) | synth.c:17-20 | b2a5349, f128e9c | Both |
| P1 | Sequencer velocity 100 vs live 127 (−3.6 dB and darker); track level squared on one path | seq.c:480, :2062 vs synth.c:2083 | — | Both |
| P1 | Screen drawing 3–20× stock; HAUNT inverted strobe; Easter eggs firing during normal playing | instrument draw code | — | Both |
| P1 | Euclid: one state per track (not per drum lane), black keys switch the lane under the knobs, first touch is destructive, settings not saved | ui_pattern.inc:65,657,77-96; seq.c:1748 | — | Both |
| P2 | Stock algorithms deleted or re-voiced (about 40 lost); gain table not re-measured | synth.c:24-41 | many | Both |
| P2 | URCHIN detuning, parts overwriting each other, global FM page; BUSH aliasing (728618f) | inst_urchin.c, inst_shrub_wt.inc | 728618f | Both |
| P2 | Echo buffer never cleared; reverb made darker and thinner | fx.c:388-424 | 85003d1 | Both |
| P3 | Boot welcome screen 2.6 s; editor SysEx is an empty stub | ui_welcome.inc; app.c:934 | — | Both |

---

## 3. Subsystem verdicts

| Module | Verdict | Why |
|---|---|---|
| core/synth.c, mixer, voice pool | **RESTORE stock, then extend** | Stock was smooth. Add the voice-pool split (§5) on top of the stock engine. |
| core/fx.c | **RESTORE stock** + add sidechain + punch-in FX | The reverb redesign made things worse. |
| Two-core voice split (9bbdf69) | **REWRITE** | Only allowed if each voice gets its own copy of the knobs (no shared globals) and audio uses a double-buffered parameter snapshot. Otherwise stay on one core. |
| core/seq.c / seq.h | **REWRITE** | Elektron-style design (§4). |
| Euclid (tests/euclid.c generator) | **KEEP the generator math, REWRITE the UI and state** | The math is correct; the wiring is wrong. |
| H1SQ v6 persistence | **REWRITE** | New versioned format, atomic snapshot, writes only while stopped or in background chunks, CRC over a copy. |
| Song mode | **CUT for now** | Replaced by simple pattern chaining (§4). |
| Sound locks | **CUT** | Your call. |
| ui.c / ui_*.inc | **RESTORE stock flow**, then add the sequencer pages | Remove the welcome screen; keep Cartridge Bay. |
| gfx.c + instrument animations | **RESTORE stock** | Remove every Easter egg. Cap draw time per frame (§6). |
| Settings hub | **REWRITE later** | Design together in Phase 4. |
| app/web/emu | **KEEP, must match hardware bit for bit** | It compiles the real C core already. Add a check that host and emu output are identical. |
| app/web/editor + .fxp import | **CUT for now** | Your call. Keep it in git history. |

---

## 4. Sequencer: Elektron-style specification

**"4×8×64" means** 4 patterns per bank × 8 tracks × up to 64 steps per track. Steps are shown as four 16-step pages, like a Digitakt.

| Feature | Behaviour (Digitakt model) |
|---|---|
| Grid record | REC on, then a step key toggles a trig on the current page. Page select moves through steps 1–16, 17–32, and so on. |
| Live record | Hold REC and press PLAY. Notes are quantised to the step, with optional microtiming capture. Knob moves while recording become p-locks. This replaces the current SEQ → EUC → SONG → LIVE cycle. |
| Trig types | Note trig; lock-only trig (changes parameters without retriggering). |
| P-locks | Hold a step and turn a knob to lock that parameter on that step. Fixed pool per pattern, with a visible "locks full" message (no silent failure). Locks are cleared when their trig is removed. |
| Slide | A per-step flag. Pitch glides from the previous note over one step, with no retrigger. Shown on the trig menu. |
| Microtiming | ±23 ticks per step (out of 24). The scheduler handles early trigs across the pattern wrap. |
| Swing | Per pattern, 50–80%, applied to even 16ths only. |
| Conditions | Probability (%), plus 1:2…8:8, FILL / !FILL, PRE / !PRE, FIRST / !FIRST. A smaller, testable set instead of 65. |
| Ratchets | Per-step retrig count 1–8 and rate 1/16–1/64. Drum tracks only at first. |
| Per-track length and scale | Length 1–64; speed ×1/8, 1/4, 1/2, 3/4, 1, 3/2, 2. One master tick clock, so tracks never drift apart. |
| Euclid | Per track **and per drum lane** settings (pulses, steps, rotation), saved with the pattern. Black keys select the lane, and the knob display reloads that lane's values. Generating writes into an empty lane; on a lane with existing trigs it asks first. |
| Copy / paste | Trig, page, track, pattern. |
| Chaining | Queue the next pattern by holding PATTERN and pressing slots in order. Plays A→B→C→loop, switching at the end of the pattern, with no flash write during playback. |
| Undo | Keep the current behaviour (you said it works). |

**Design rule:** the audio interrupt only *reads* an immutable pattern snapshot. Edits go to a working copy, and the copies are swapped by pointer once per step boundary. This removes the `mlen=0` hang and the torn saves at the root.

---

## 5. Instruments

**Phase 2a: restore all 16 stock instruments exactly as they were** (your call: undo every change to the stock DSP), including TWANG, BARD, PLUNK and all of their algorithms.

**Phase 2b: rebuild four new instruments from scratch, to spec**, one at a time, each passing the checks:

| New instrument | Spec |
|---|---|
| **ACID** | A real 303: one voice, saw/square, 18 dB/oct diode-ladder low-pass, envelope mod, accent (louder, with a shorter, sharper filter decay), slide as a portamento circuit (not a separate note), accent and slide driven by sequencer step flags, decay knob. Checked against measured 303 curves. |
| **URCHIN FM** | 4-op (or 6-op) FM with DX-style ratio and level per operator, feedback on one operator, and 8 routings verified by pitch tests. Preset banks: E-pianos, bells and chimes, basses, pads, leads, FM drums. Settings per track, not global. |
| **BUSH wavetable** | Keep the stable maths. Rebuild with all mip tiers kept, the render compiled for speed and placed in SRAM, the patch double-buffered between cores, stack under 1.5 KB, and a CPU cap per voice. |
| **SLAB chords** | Chord-stab voice with per-track state. No shared post-processing statics. |

**Slot count:** stock has 16 slots and they are full. Adding 4 new instruments means either **raising the instrument count to 20**, or dropping 4 stock instruments in the later "tight roster" phase. → *Decision needed (§8).*

**Sampled drums (PLUNK-style), pros and cons:**
- Pros: real, punchy transients; very cheap CPU (≈10 µs per voice); instantly "genre-correct" kicks and hats; predictable levels.
- Cons: Flash cost (PLUNK's data alone is 26.7 KB; TWANG's sample set is 164.7 KB); fixed timbres; can't be user-loaded without a file system.
- Recommendation: restore PLUNK as is. Later, consider a small sample set of genre drums (about 60–80 KB, 8-bit µ-law or 12-bit ADPCM) for BONK's kick, clap and hats only. This hybrid of synth and samples is how most grooveboxes do it.

**Voices (SLOOP-style):** a shared 8-voice synth pool across the synth tracks, plus a **separate 6-voice drum pool** that never steals from synths. 14 voices total, close to stock CPU, and drums never drop out.

---

## 6. Permanent automated checks (CI, they must pass before a phase is done)

| Check | Pass condition |
|---|---|
| Silence / crackle | 10 s idle after a note on every instrument: DC < 1e-4, RMS < −90 dBFS, no sample step > 1e-3 |
| Poly headroom | 8-voice chord on every instrument and algorithm: peak ≤ 0.99 pre-limiter, no NaN, no wraparound |
| Instrument fuzz | Every instrument × algorithm × velocity 1/64/127 × MIDI 12–120 × knob corners: no NaN/Inf, clip < 0.1% |
| Algorithm level match | Every algorithm within ±1.5 dB of its stock reference (restored ones must be bit-identical to 144e131) |
| Live vs sequencer | Same note at the same velocity on both paths: PCM hash must be identical |
| Per-voice CPU cap | Worst block per voice ≤ stock worst × 1.25; total at full polyphony < 70% of the block budget (device-calibrated) |
| Stack | `-fstack-usage` on every function reachable from the second core: total < 2,000 B |
| Draw budget | Each instrument's `draw` < 1.5× stock time; no full-screen inversion anywhere |
| Sequencer | Euclid per lane; lock pool exhaustion reported; microtiming across the wrap; ratchets; condition table; chain transitions; `mlen` never 0 |
| Persistence fuzz | Random and truncated blobs never crash; v-old → v-new migration round-trips; save during playback produces a consistent snapshot |
| Flash size | Image < 581,564 − 24,576 B (24 KB reserved headroom), checked in `build.sh` |
| Emu parity | Host build and web emu render identical PCM for a fixed song |

---

## 7. Flash and real-time budget

| Item | Approx. bytes |
|---|---|
| Stock 144e131 free space | **55,280** |
| Reserved headroom (hard floor) | −24,576 |
| Available for new features | **≈30.7 KB** |
| New sequencer (replaces stock seq) | +8–15 KB (est.) |
| ACID / SLAB (lean) | +4–6 KB each (est.) |
| URCHIN rewrite | +8–12 KB (est.) |
| BUSH with full mip tiers | +60–90 KB (est., mostly wavetable data) |

**It doesn't fit as is.** The ways to close the gap, in order of preference:
1. Compress the sample data (TWANG's 164.7 KB at 8-bit µ-law or ADPCM is about 40–80 KB saved) [HYPOTHESIS: quality must be A/B tested by ear].
2. Generate BUSH's wavetables at boot into SRAM from a compact description, instead of storing ROM tables.
3. Drop BARD (about 9–15 KB code; it shares TWANG's sample data) in the tight-roster phase.
4. Never compile hot loops for size: `-O2`, with render functions in SRAM (`.ramfunc`), and only cold UI code compiled with `-Os`.

---

## 8. Decisions I need from you before Phase 1

1. **Instrument slots:** raise to 20 instruments (stock 16 plus ACID, URCHIN, BUSH and SLAB), or keep 16 and pick 4 stock instruments to retire now?
2. **TWANG sample compression:** OK to try lossy compression (with an A/B listen) to free Flash for BUSH?
3. **Per-track FX sends, explained:** each track has two knobs, "how much goes to reverb" and "how much goes to delay". Stock gives each instrument its own FX settings instead. Options: (a) stock per-instrument FX; (b) per-track reverb and delay sends to one shared reverb and one shared delay (Digitakt style, and what makes a mix feel glued together). I recommend **(b)**.
4. **Sidechain:** pumping from the kick (BONK lane 0) ducks every other track, with depth and release on one page. OK?
5. **Saved songs in Cartridge Bay:** how many do you need? Each bank is about 24 KB of flash, so 3 banks ≈ 72 KB of data flash. This doesn't count against the 581 KB app slot [HYPOTHESIS: to be verified against the flash map].
6. **Two cores:** keep the second core for voices (with the safe double-buffer design), or start single-core like stock and add the second core only once the gates pass? I recommend **single-core first**.
7. **Q3f:** you left "what made stock feel smooth" blank. A sentence still helps the Phase 4 UI work.

---

## 9. Optional USB audio clip (Mac)

1. Connect the FM1 by USB and flash ffdc4a2 if it isn't on there already.
2. Open **Audio MIDI Setup** (Spotlight). Confirm the FM1 appears as an input device.
3. Open **QuickTime Player** → File → New Audio Recording. Click the ⌄ next to the record button and choose **FM1** as the microphone. Set quality to Maximum.
4. Press record. On COZY, hold a 4-note chord for about 5 s. Stop.
5. Save it, and drop the .m4a or .aiff path into this chat.
(If the FM1 doesn't appear in step 2, it doesn't expose USB audio input. Use headphone out → a line-in instead, or skip this.)

---

## 10. Phased rebuild roadmap

```mermaid
flowchart LR
  P0["Phase 0: branch rebuild/main from 144e131; add all checks and the size limit; confirm stock passes"] --> P1["Phase 1: engine. Voice pools 8+6, sidechain, FX sends, velocity/level parity, double-buffered params"]
  P1 --> P2a["Phase 2a: restore all 16 stock instruments, bit-identical"]
  P2a --> P3["Phase 3: Elektron sequencer, Euclid per lane, chaining, new persistence"]
  P3 --> P2b["Phase 2b: ACID, URCHIN, SLAB, BUSH, one at a time"]
  P2b --> P4["Phase 4: UI. No welcome screen, Cartridge Bay, settings hub, punch-in FX, draw budget"]
  P4 --> P5["Phase 5: web emu parity check, beta"]
```

| Phase | Done when |
|---|---|
| 0 | Every check is green on stock 144e131 (this sets the reference numbers); the size check works in `build.sh` |
| 1 | Silence, poly, CPU and parity checks pass; on hardware, an 8-voice synth chord plus 6 drum voices plays with no crackle for 10 min |
| 2a | Every stock algorithm is PCM-identical to 144e131 renders |
| 3 | Sequencer checks pass; hardware test: 8 tracks for 30 min with live record, locks, Euclid and chaining, no freeze |
| 2b | Each new instrument passes fuzz, CPU, stack and level checks on its own before the next starts; ACID A/B against a 303 reference by ear |
| 4 | Draw budget check passes; no key lag or double triggers in a hardware test |
| 5 | Emu output identical to host; beta build tagged |
