# Complete Archive — Original Claude Desktop & Antigravity Stage 1–3 Forensic Audit

*Preserved verbatim-in-substance in the repository so zero context is ever lost across chats or models. Raw per-instrument subagent reports are archived alongside this file in [audit_reports/](audit_reports/).*

## 1. Original Audit Mandate & Scope
- **Broken branch:** `claude/changes` (`ffdc4a2`, `/Users/nickpaolino/Documents/bob-os`, read-only reference).
- **Clean baseline:** stock H1 v0.4.0 (`144e131`, branch `main`).
- **Blast radius:** 91 files changed, +38,823 / −17,390 lines across 110 commits; late Flash-cramming commits `dabd5cf` (`unity_opt = "z"`), `bb014a6` (`SMALL` on synth/inst block/note), `390c0c8` (`SMALL` on urchin/cold helpers), `728618f` (dropped `SHRUB_WT_32` mip tier) leaving ~800 B headroom inside the 581,564 B AC7911B app slot.
- **Reported broken symptoms (Hardware + Web Emu):**
  1. Constant random background crackle that never stops (all outputs, even idle).
  2. Carry-over stock H1 instruments sound off/worse; reverb trails terrible.
  3. 4–6 simultaneous notes trigger immediate feedback / "broken fart" collapse (~172 Hz buffer repeat).
  4. BUSH (`inst_shrub.c`): immediate collapse, freezes screen, nearly kills firmware on note-on.
  5. BONK (`inst_bonk.c`): distorted mess, IRON JUNK harsh, screen freezes, broken animations, Easter egg triggers ~35% of the time with inverted strobe, live white-key sounds different from sequencer playback.
  6. URCHIN (`inst_urchin.c`): decent core sound but functionally broken (detuned presets, global page, FM drums dropped).
  7. Smooth stock H1 (`144e131`) UX gone; freezes everywhere; key/encoder lag & double-triggers; 2.6 s boot welcome screen.
- **Target Vision:** A rock-solid, zero-glitches, immediately playable techno / house / hip-hop groovebox cleanly rebuilt from `144e131` that keeps stock's "$1000 tiny Teenage Engineering synth" feel and animations.

## 2. Stage 1 Forensic Findings (Subagents 1–10)
- **Subagent 1 (Git Archaeology & Build):** Core audio rotted on Dec 13–14 BEFORE the Dec 15 Flash squeeze: `2c8911e` (sequencer), `85003d1` (mixer), `9bbdf69` (two-core voice split), `8e5c50d` (8→16 voices). ~244 KB stock sample tier deleted (`smp_data.c`, `plunk_data.c`, `bard`, `plunk`, `twang`). Sample rate consistent at 44.1 kHz everywhere. Per-sample BUSH (`shrub_render`, `shrub_post`, `shrub_eval_rom_pt`) and `sq_tick` compiled `minsize`.
- **Subagent 2 (DSP, FX, BUSH & URCHIN Math):**
  - Core-2 stack default is `2,816 B` (`fm1.toml` unset `cpu2_stack`); BUSH render measured ~3,000 B on host (vs 440 B stock deepest) → core-2 stack crash + `cpu2_fallback = true` drops to 1 core → audio overrun → ~172 Hz buffer-repeat buzz `[HW-UNPROVEN]`.
  - BUSH DSP math is numerically safe (14 filters, 18 warp modes, comb, AHDSR, Lorenz/Rössler, 400 fuzz runs clean); collapse is CPU (44–69 µs/voice vs 4.5–13 µs stock) + stack exhaustion. Dropping `SHRUB_WT_32` causes aliasing >1.4 kHz.
  - FX came from pattern (`sq_fx()` = COZY's defaults) instead of instrument. Reverb redesigned darker/thinner (Nyquist loop gain 0.30 vs 0.52, 120 Hz HPF, pre-echo send); echo buffer never cleared.
  - Instrument slot indices shifted (stock saved states land on wrong instruments).
  - URCHIN FM bugs: `FM CHAOS` plays a tritone sharp (ratio 1.414), Routing 6 detuned 1–3 semitones, two URCHIN parts overwrite each other every block, ALGO p-locks miss comb/chorus, global settings (not per track), 4-voice cap, Dec 14 FM drum presets lost.
- **Subagent 3 (BONK & Roster):** Sequencer vel 100 vs live 127 (−9 to −11 dB and darker via velocity LPF at 5.8 kHz); live keys shift pitch ±5 semitones/oct; track level linear live vs squared in sequencer; IRON JUNK DSP byte-identical to stock; BONK Easter egg fires on 8 hits in 1.4 s with inverted full-screen strobe; ~40 stock algorithms deleted/revoiced.
- **Subagent 4 (Sequencer, UI & Web):**
  - **Confirmed P0 hang:** `clear_pattern` zeroes pattern before setting `mlen=16` (`seq.c:513`) from main loop (`app.c:535`) while audio ISR runs `while (mpos >= mlen*24) mpos -= mlen*24` (`seq.c:1087-1091`) → infinite loop when `mlen=0`.
  - P-lock leaks (Euclid leaves 12/32 orphans; switching BONK/URCHIN deletes locks; 384-lock pool exhaustion fails silently). Chain ghost note 20 ticks before boundary on negative microtiming at step 0. Torn bank saves pass checksum; failed load leaves stale slot data in RAM; flash writes during playback. Web editor `app_sysex` is an empty stub.
- **Subagent 5 (Quantitative Audio Probes):** Zero NaN/clip/wrap in host math across all 16 instruments, 6-note chords, 40-note voice-steal storm, 9,072 BUSH combos, 1,500 random patches → confirms collapse is timing/stack, not math.
- **Subagents 6–10 (All 16 Instruments + Removed 3 — see [audit_reports/](audit_reports/)):**
  - Two-core data race (P1): `voice_block_job` calls `def->block()` per voice, rewriting instrument-wide globals while other core reads them (`synth.c:1678-1697`).
  - Screen drawing 3–20× stock (KNOT 20.6×, LAVA 15.6×, ACID 12×, PIP 6×, INK 4.3×, TIDE 3.1×, BUSH 829 µs/frame).
  - HAUNT tritone strobe egg (55% screen inversion, photosensitivity risk); ORBIT `spin_ph` shared between UI & audio (−1 dB shift); TILT draw triggers `eng_cue`; Easter eggs fire during normal play; gain table never re-measured.
- **Euclid Direct Reproduction (Owner pushback on BONK):** One `euc_st[pat][trk]` shared across all 12 BONK lanes; black keys change lane under knobs without reloading values → notes lost; only 11 black keys for 12 lanes; first touch wipes track to 5/16 C-E-G; shortening LEN leaves stale trigs and changes whole drum track's length; settings not saved; owner also confirmed Euclid edits change the whole mix on hardware.

## 3. Owner's Stage 2 Interview Answers & Final Locked Decisions
- **All 16 AG instruments:** "broken, sounds like shit, presets are bad, freezes" (every one). **ACID:** "does NOT sound like a 303 nor operate like one".
- **Removed stock engines & algorithms:** Bring back **all 16 stock instruments** (incl. TWANG, BARD, PLUNK) and **all deleted stock algorithms** bit-identical; undo every AG DSP change. Rebuild ACID, URCHIN, BUSH, SLAB one at a time in later rounds (URCHIN for bass/melody/pads/lead + FM drums if they fit).
- **TWANG compression:** Approved in principle, deferred until BUSH returns.
- **Sequencer (build Digitakt-style FROM SCRATCH):** 4×8×64 (4 patterns × 8 tracks × 64 steps as four 16-step pages), Grid Rec, Live Rec (`Hold REC + PLAY`), Lock-only trigs, P-locks (visible `LOCKS FULL`, zero orphans), Slides, Microtiming (±23 ticks wrap-safe), Swing (50–80%), Conditions (%, 1:2..8:8, FILL/!FILL, PRE/!PRE, FIRST/!FIRST), Drum Ratchets (1–8 @ 1/16–1/64), Per-track Length (1–64) & 7 rational Speeds, Euclid per-track AND per-12-drum-lanes (non-destructive, saved), Copy/Paste, Undo (keep), Pattern Chaining (replaces Song Mode for now). **Sound locks: CUT.**
- **Voices (SLOOP model):** 8-voice shared synth pool + separate 6-voice drum pool (**BONK, TILT, PLUNK**).
- **FX Sends:** Digitakt style (per-track reverb & delay sends to shared FX) — "do as many things Digitakt style as you can".
- **Sidechain:** MUST HAVE — Elektron master-bus compressor (selectable trigger track, threshold, ratio, attack, release, mix).
- **Punch-In FX:** MUST HAVE (4 modes now via `Hold FX + keys 1–4`, expand to 8–10 later if space allows).
- **Cartridge Bay / Boot:** Welcome screen GONE; Cartridge Bay STAYS with **2 saved song slots** for now (expand later).
- **Second Core:** Fine with safe double-buffered design (held behind Step 1.12 hardware verification).
- **Animations & Easter Eggs:** Keep stock's beautiful "$1000 TE" animation flow & sound quality; remove ALL Easter eggs; keep draw time within stock budget.
- **Web:** Web editor + `.fxp` import CUT for now; Web emulator must match hardware bit-for-bit.
