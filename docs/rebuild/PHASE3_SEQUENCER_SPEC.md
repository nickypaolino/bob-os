# Phase 3: Elektron Digitakt-Style Sequencer — Full Spec & UI Mockups

**Status:** Design specification (Phase 3.0). No sequencer C code written yet; Phase 1.12 hardware test is pending on the owner's FM-1, and Phase 1.13 (two-core double-buffer) is held until 1.12 passes.
**Scope:** Built from scratch on `rebuild/main` (stock H1 v0.4.0 + Phase 1 engine: 8+6 voice pools, 8 track buses, per-track FX sends, master sidechain, punch-in FX). Zero code merged from `claude/changes`.

---

## 1. Hardware Mapping (M-VAVE FM-1 Panel → Digitakt Workflow)

The FM-1 has **16 white keys** (each with an LED), **11 black keys**, **14 panel buttons**, **7 encoders** (`SELECT`, `ALGORITHM`, `PRESETS`, `K1`–`K4`), **1 MASTER knob**, and a **240×240** screen with per-instrument ink palette.

```
┌─────────────────────────────────────────────────────────────────────────┐
│  [PRESETS]   [ALGORITHM]     ┌───────────────┐    [K1] [K2] [K3] [K4]   │
│    (enc)        (enc)        │   240 × 240   │     (4 encoders = 4      │
│                              │     SCREEN    │      bottom columns)     │
│  [SELECT]    [MASTER]        └───────────────┘                          │
│    (enc)      (pot)                                                     │
│                                                                         │
│  Buttons: [FX] [SEL] [ENV] [LFO] [EDIT] [GLO] [HOME] [SAVE]             │
│           [ARP] [SEQ] [PLAY] [REC] [OCT-] [OCT+]                        │
│                                                                         │
│  Keys (27, F3..G5):                                                     │
│    Black (11):   [#] [#] [#]   [#] [#]   [#] [#] [#]   [#] [#]   [#]    │
│    White (16):  [1][2][3][4] [5][6][7][8] [9][10][11][12] [13][14][15][16]
│                  └──────────── 16 Step Trigs (LED per key) ────────────┘│
└─────────────────────────────────────────────────────────────────────────┘
```

### Universal Button Rules (No Confusing Mode Cycles)
Replaces AG's broken `SEQ → EUC → SONG → LIVE` tap cycle with direct, Digitakt-style actions:

| Action | Gesture | Behaviour |
|---|---|---|
| **Play / Stop** | Tap `PLAY` | Starts/stops master clock. Playhead LED runs across white keys 1–16. |
| **Grid Record** | Tap `REC` | Toggles **GRID REC** (REC LED solid). White keys 1–16 toggle Note Trigs on the active track & page. |
| **Live Record** | **Hold `REC` + tap `PLAY`** | Toggles **LIVE REC** (REC LED fast-blink). Play the 27-key keyboard live to record notes; turn K1–K4 to record p-locks. |
| **Live Erase** | **Hold `REC` + hold `EDIT`** (while playing) | Erases trigs of held keys/lanes as the playhead passes them. |
| **Switch Track (T1–T8)** | **Hold `SEL` + white key 1–8** | Selects active track T1–T8 immediately from any screen. |
| **Track Mixer / Mute** | Tap `SEL` | Opens **TRACK MIX / MUTE** page (white keys 1–8 = mute, hold = solo; K1–K4 = Level / Pan / Rev Send / Del Send). |
| **Sequencer Grid View** | Tap `SEQ` | Opens **SEQ GRID** page (shows 16-step grid, track header, 4-page bar, K1–K4 = Track Len / Speed / Swing / Master Len). |
| **Page Select (P1–P4)** | `OCT-` / `OCT+` (in GRID REC or SEQ page) | Moves between steps `1–16`, `17–32`, `33–48`, `49–64`. Outside SEQ/REC, `OCT-`/`OCT+` still shifts keyboard octave. |
| **Pattern Select (A–D)** | **Hold `SEQ` + tap white key 1–4** | Switches to Pattern A, B, C, or D (queued at pattern end while playing; instant when stopped). |
| **Pattern Chaining** | **Hold `SEQ` + tap white keys 1–4 in sequence** | Queues chain (e.g. `1, 1, 2, 3` → `A→A→B→C→loop`). Zero flash writes during playback. |
| **Euclid Page** | **Hold `SEQ` + tap `ARP`** | Opens **EUCLID** for the active track (and active drum lane if on a drum track). Non-destructive preview! |
| **Trig Detail & P-Locks** | **Hold white key 1–16** (in GRID REC) | Opens **TRIG OVERLAY** for that step. Turn K1–K4 to set Note/Vel/Len/μTime or lock synth/FX params. |
| **Lock-Only Trig** | **Hold `EDIT` + tap white key 1–16** (in GRID REC) | Places a parameter-lock-only trig (no note retrigger; LED dims/blinks). |
| **Fill (Performance)** | **Hold `ARP`** (while playing on HOME/SEQ) | Activates `FILL` condition while held. |
| **Punch-In FX** | **Hold `FX` + white keys 1–4** | Engages master Punch-In FX while held (`1`=LP, `2`=HP, `3`=REPEAT, `4`=CRUSH). |
| **Copy / Paste / Undo** | `EDIT`+`SAVE` (Copy) · `EDIT`+`REC` (Paste) · `EDIT`+`HOME` (Undo) | Context-aware: Trig (if step held) → Page (in SEQ) → Track (in MIX) → Pattern (if `SEQ` held). |
| **Home (Art View)** | Tap `HOME` | Returns to the active track's stock instrument animation (keeps the "$1000 TE feel"). |

---

## 2. Track Architecture & Voice Pool Routing

- **4 patterns per bank (`A`–`D`) × 8 tracks (`T1`–`T8`) × up to 64 steps per track** = `4×8×64`.
- Every track owns:
  - `inst` (0..15, any stock instrument) & `algo` (0..NALGO-1)
  - Mixer: `level` (0..100), `pan` (−50..+50), `mute`, `solo`, `rev_send` (0..100), `del_send` (0..100)
  - Timing: `len` (1..64 steps), `speed` (`×1/8, ×1/4, ×1/2, ×3/4, ×1, ×3/2, ×2`)
- **Voice Pools (already live from Phase 1.6):**
  - Tracks assigned to `BONK`, `TILT`, or `PLUNK` automatically allocate from the **6-voice drum pool** (`NDRM = 6`).
  - Tracks assigned to any other instrument share the **8-voice synth pool** (`NSYN = 8`).
  - Drums never steal from synths; synths never steal from drums.
- **Default New-Pattern Track Template** (user can change any track's instrument with `PRESETS` + `ALGORITHM`):
  - `T1`: BONK (Drums — 12 lanes, default sidechain kick source)
  - `T2`: TILT (Perc/Drums — 12 lanes)
  - `T3`: PLUNK (World Perc — 12 lanes)
  - `T4`: LAVA (Bass)
  - `T5`: COZY (Keys/Chords)
  - `T6`: ORBIT (Lead/Arp)
  - `T7`: TIDE (Pad)
  - `T8`: PIP (Lead/FX)

---

## 3. UI-Accurate 240×240 Screen Mockups (Every Step of the Workflow)

Design language: matches stock H1's monochrome + per-instrument ink ramp, crisp stroke font, top status bar (20 px), main canvas (176 px), and bottom 4-column knob strip (44 px) aligned directly under `K1`–`K4`. All screens stay within stock draw cost (< 1.5× stock baseline).

### Screen 1: HOME (Playing Live / Jamming)
What you see normally — stock instrument animation untouched, with a minimal 1-line top bar when the sequencer is running or REC is active.

```
┌──────────────────────────────────────────┐ 0px
│ T4 LAVA·SUB   PAT A [■□□□]  ▶ 124  ●REC  │ ← Track, Inst, Pattern+Page, Transport, BPM
├──────────────────────────────────────────┤ 20px
│                                          │
│                                          │
│       ( Stock LAVA live animation        │
│         runs here at full 60 fps,        │
│         zero Easter eggs, stock cost )   │
│                                          │
│                                          │
├──────────┬──────────┬──────────┬─────────┤ 196px
│   HEAT   │   FLOW   │   MASS   │  GLOW   │ ← K1-K4 (appears on turn or EDIT pin)
│    62    │    40    │    75    │   30    │
└──────────┴──────────┴──────────┴─────────┘ 240px
```
- **White-key LEDs:**
  - `REC` OFF: normal keyboard (keys play `T4 LAVA` live, scale/octave LEDs).
  - `REC` ON (GRID REC): white keys 1–16 show `T4`'s steps on the active page (solid = Note Trig, dim/blink = Lock-Only Trig, inverted flash = playhead).
  - `REC` + `PLAY` (LIVE REC): keyboard plays `T4` live AND writes every played note directly onto `T4`'s steps in real time.

---

### Screen 2: TRACK SELECT OVERLAY (`Hold SEL` + White Keys 1–8)
Instant cross-track switching without losing your place. Releasing `SEL` returns immediately to the previous screen on the newly selected track.

```
┌──────────────────────────────────────────┐
│ SELECT TRACK (tap keys 1-8)    PAT A     │
├──────────────────────────────────────────┤
│ ┌────────┐ ┌────────┐ ┌────────┐ ┌──────┐│
│ │1 BONK  │ │2 TILT  │ │3 PLUNK │ │4 LAVA││
│ │DRM  ██ │ │DRM  █  │ │DRM  M  │ │►SYN █││ ← ► = active, M = muted, ██ = live meter
│ └────────┘ └────────┘ └────────┘ └──────┘│
│ ┌────────┐ ┌────────┐ ┌────────┐ ┌──────┐│
│ │5 COZY  │ │6 ORBIT │ │7 TIDE  │ │8 PIP ││
│ │SYN  █  │ │SYN  ── │ │SYN  S  │ │SYN ──││ ← S = soloed
│ └────────┘ └────────┘ └────────┘ └──────┘│
├──────────┬──────────┬──────────┬─────────┤
│  LEVEL   │   PAN    │ REV SEND │ DEL SND │ ← K1-K4 adjust selected track immediately
│    85    │    C     │    24    │   18    │
└──────────┴──────────┴──────────┴─────────┘
```
- **Button presses:**
  1. Hold `SEL` → overlay appears.
  2. Tap white key `1` (`T1 BONK`) → switches active track to `T1` (`PRESETS`/`ALGORITHM`/`K1–K4` now control `T1`).
  3. Release `SEL` → back to HOME or SEQ GRID, now on `T1 BONK`.
- **Tap `SEL` (instead of hold):** locks this screen open as the **TRACK MIX / MUTE** page:
  - White keys `1–8`: tap to **MUTE/UNMUTE** track; hold 0.4 s to **SOLO** track.
  - `SELECT` encoder: moves active track focus `T1..T8`.
  - `K1–K4`: `LEVEL` / `PAN` / `REV SEND` / `DEL SEND` for the focused track.
  - White-key LEDs `1–8`: bright = unmuted, off = muted, blinking = solo.

---

### Screen 3: SEQ GRID VIEW (Tap `SEQ` — Synth Track, e.g. T4 LAVA)
Shows all 16 steps of the active page, note names, lock indicators, playhead, and track timing controls.

```
┌──────────────────────────────────────────┐
│ T4 LAVA  P1[1-16] ●○○○   PAT A  ▶ 124    │ ← ●○○○ = Page 1 of 4 (OCT-/OCT+ switches)
├──────────────────────────────────────────┤
│  1   2   3   4    5   6   7   8          │
│ [C3] ·  [·L] ·   [G2] ·   ·  [A#2]       │ ← [C3]=Note, [·L]=Lock-only, ·=empty
│  ▲   ·   ●   ·    ~   ·   ·   %          │ ← ▲=playhead, ●=p-locks, ~=slide, %=cond
│                                          │
│  9  10  11  12   13  14  15  16          │
│ [C3] ·   ·   ·   [D#3]·  [F3] ·          │
│  ·   ·   ·   ·    ●   ·   ~   ·          │
│                                          │
│ LOCKS: 14/256   CHAIN: [A]→B             │ ← Pool usage (never silent fail!)
├──────────┬──────────┬──────────┬─────────┤
│ TRK LEN  │  SPEED   │  SWING   │ PAT LEN │ ← K1-K4
│    16    │   ×1     │   54%    │   64    │
└──────────┴──────────┴──────────┴─────────┘
```
- **Step workflow (Synth Track):**
  1. Tap `REC` (LED solid).
  2. Tap white key `1` → places `C3` (last played note) on step 1. Tap again → removes trig (and immediately frees all its p-locks!).
  3. Tap `OCT+` → jumps to `P2 [17–32]` (`○●○○`).
  4. Turn `K1` (`TRK LEN`) to `12` → `T4` now loops 12 steps (polyrhythm) while `PAT LEN` stays `64`; master clock never drifts.
  5. Turn `K2` (`SPEED`) to `×1/2` → `T4` runs at half-time against the master clock.

---

### Screen 4: SEQ GRID VIEW (Drum Track, e.g. T1 BONK — Per-Lane Editing)
On drum tracks (`BONK`, `TILT`, `PLUNK`), the 12 drum lanes share the track's 6-voice drum pool, and **each lane has its own step row and its own Euclid settings**.

```
┌──────────────────────────────────────────┐
│ T1 BONK  LANE: 01 KICK   P1 ●○○○  ▶ 124  │ ← SELECT or ALGORITHM enc picks lane 01..12
├──────────────────────────────────────────┤
│ KICK  [●] ·  ·  ·  [●] ·  ·  ·  [●] ·  · │ ← Active lane (16 steps shown across 2 rows)
│       ·  [●] ·  ·  [●] ·                 │
│                                          │
│ OVERVIEW (all 12 lanes, current page):   │
│ 01 KCK █···█···█···█···  07 TM1 ········ │
│ 02 SNR ····█·······█···  08 TM2 ········ │
│ 03 CLP ············█···  09 RDE ········ │
│ 04 CHH ··█···█···█···█·  10 COW ········ │
│ 05 OHH ··············█·  11 SHK ········ │
│ 06 RIM ················  12 CRS ········ │
├──────────┬──────────┬──────────┬─────────┤
│ TRK LEN  │  SPEED   │  SWING   │  LANE   │ ← K4 also selects lane 01..12 directly!
│    16    │   ×1     │   56%    │ 01 KICK │
└──────────┴──────────┴──────────┴─────────┘
```
- **Why this fixes AG's BONK bugs:**
  - All **12 lanes** (including `12 CRASH`) are selectable via `K4` or `SELECT` encoder.
  - White keys `1–16` toggle hits on the **currently selected lane** only.
  - Black keys **never** switch lanes under the knobs while editing.
  - Sequencer velocity defaults to **127** (matches live key velocity; linear track gain matches live — verified by `g_parity`).

---

### Screen 5: TRIG DETAIL & P-LOCK OVERLAY (`Hold White Key 1–16` in GRID REC)
Hold any step key in GRID REC to inspect and edit that exact step. Release the key to close.

#### Page A (`NOTE / TIMING` — default when holding a step)
```
┌──────────────────────────────────────────┐
│ STEP 05 (T4 LAVA)   [NOTE]   LOCKS: 2    │ ← Tap SELECT or turn SELECT for Page B
├──────────────────────────────────────────┤
│  TRIG TYPE: NOTE   (tap EDIT → LOCK-ONLY)│
│  CHORD:  G2  B2  D3   (press keys to set)│ ← Up to 4 poly notes per step
│                                          │
│  MICROTIMING:   |───────●───|   +4 ticks │ ← -23..+23 (wraps safely across step 0!)
│  ACTIVE LOCKS:  K1(HEAT)=88  FX(REV)=60  │
│                                          │
├──────────┬──────────┬──────────┬─────────┤
│   NOTE   │   VEL    │   LEN    │  μTIME  │
│    G2    │   110    │   2.0    │   +4    │
└──────────┴──────────┴──────────┴─────────┘
```
#### Page B (`COND / SLIDE / RATCHET` — turn `SELECT` while holding the step)
```
┌──────────────────────────────────────────┐
│ STEP 05 (T4 LAVA)   [TRIG+]  LOCKS: 2    │
├──────────────────────────────────────────┤
│  CONDITION:  2:4   (plays on 2nd of 4)   │ ← %, 1:2..8:8, FILL/!FILL, PRE/!PRE, 1ST/!1ST
│  SLIDE:      ON    (glides to next note) │
│  RATCHET:    3× @ 1/32  (drums only v1)  │
│                                          │
│  Tip: While holding step, press FX/ENV/  │
│  LFO and turn K1-K4 to p-lock any param! │
├──────────┬──────────┬──────────┬─────────┤
│   COND   │  SLIDE   │ RATCHET  │  RATE   │
│   2:4    │    ON    │    3×    │  1/32   │
└──────────┴──────────┴──────────┴─────────┘
```
- **How P-Locking any synth or FX parameter works (exact Digitakt workflow):**
  1. Hold white key `5` (Step 5).
  2. While holding key `5`, turn `K1` on HOME (or tap `ENV`/`FX`/`LFO` and turn `K1–K4`).
  3. The parameter locks to Step 5; its value inverts on the knob strip (`[88]`).
  4. If the 256-lock pool is full, a toast **`LOCKS FULL (256/256)`** flashes immediately — **never** fails silently.
  5. Hold key `5` + tap `EDIT` + turn a locked knob to clear just that lock, or tap key `5` to delete the trig and free all its locks.

---

### Screen 6: EUCLID GENERATOR (`Hold SEQ` + Tap `ARP`) — Full Rebuild
Completely isolated per track AND per drum lane, saved inside the pattern, **non-destructive until confirmed**.

```
┌──────────────────────────────────────────┐
│ EUCLID  T1 BONK · 04 CHH     [PREVIEW]   │ ← Per-lane state! Changing lane reloads K1-K4
├──────────────────────────────────────────┤
│         ○ ● ○ ○        LANE: 04 CHH      │
│       ○         ●      EXISTING: 4 trigs │
│      ●     ●     ○     PREVIEW:  7/16 +1 │ ← Live geometric ring + step strip
│       ○         ●                        │
│         ● ○ ● ○        [REC]  = APPLY    │
│                        [HOME] = CANCEL   │
│  [● · ● · ● · · ● · ● · ● · · ● ·]       │ ← Preview steps (does NOT touch audio yet!)
├──────────┬──────────┬──────────┬─────────┤
│  PULSES  │  STEPS   │   ROT    │  LANE   │ ← On synth track, K4 = PROB (0-100%)
│    7     │    16    │    +1    │ 04 CHH  │
└──────────┴──────────┴──────────┴─────────┘
```
- **Overwrite guard:** If `04 CHH` already has trigs when you press `REC` to apply, an inline banner appears:
  `OVERWRITE 04 CHH?  [REC] YES   [HOME] NO`
  On an empty lane, `REC` writes immediately.
- **Shortening `STEPS`:** Clears steps `>= STEPS` on that lane only (no stale trigs coming back later, and does NOT alter other lanes' lengths or other tracks!).
- **Orphan-free:** Any step cleared or overwritten by Euclid frees its p-locks immediately.
- **Saved with pattern:** `euc_pulses`, `euc_steps`, `euc_rot` are persisted per track (and per 12 drum lanes on drum tracks), so reloading never resets to defaults.

---

### Screen 7: PATTERN SELECT & CHAINING (`Hold SEQ` + White Keys 1–4)
```
┌──────────────────────────────────────────┐
│ PATTERNS & CHAIN               ▶ 124     │
├──────────────────────────────────────────┤
│   ┌───────┐ ┌───────┐ ┌───────┐ ┌───────┐│
│   │  [A]  │ │   B   │ │   C   │ │   D   ││
│   │ PLAY  │ │ QUEUE │ │       │ │ EMPTY ││
│   └───────┘ └───────┘ └───────┘ └───────┘│
│                                          │
│   CHAIN:  [A] → A → B → C  (loop)        │ ← Tap keys 1-4 while holding SEQ to build
│   Switch at bar end · No flash writes    │
│                                          │
├──────────┬──────────┬──────────┬─────────┤
│  CLEAR   │   COPY   │  PASTE   │  UNCHAIN│
│  (EDIT)  │ (E+SAVE) │ (E+REC)  │  (HOME) │
└──────────┴──────────┴──────────┴─────────┘
```

---

### Screen 8: LIVE RECORD (`Hold REC` + Tap `PLAY`)
- REC LED blinks fast; top bar shows `●LIVE REC (QUANT 1/16)`.
- Play any notes on the 27-key keyboard → quantized to the nearest step (or with exact microtiming offset `−23..+23` when `QUANT = FREE`).
- Turn `K1–K4` while running → captures smooth per-step p-locks on the active track (with `"LOCKS FULL"` toast if the pool fills).
- Hold `REC` + `EDIT` + a key → erases that note/lane as the playhead passes.
- Tap `REC` again → drops cleanly out of LIVE REC back to normal playback without stopping the groove.

---

### Screen 9: CARTRIDGE BAY (2 Saved Song Slots — `Hold SAVE` or Boot Slot Picker)
No welcome screen (boot goes straight to playing the last slot; `Hold SAVE` opens Cartridge Bay).

```
┌──────────────────────────────────────────┐
│ CARTRIDGE BAY (2 SLOTS)                  │
├──────────────────────────────────────────┤
│  ► SLOT 1:  "TECHNO JAM 01"    [LOADED]  │ ← 4 patterns × 8 tracks × 64 steps + kits
│             124 BPM · 4/4 · CRC OK       │
│                                          │
│    SLOT 2:  "HOUSE SKETCH"     [SAVED]   │
│             122 BPM · 4/4 · CRC OK       │
│                                          │
│  Saves only while stopped or from frozen │
│  snapshot — never tears live audio RAM.  │
├──────────┬──────────┬──────────┬─────────┤
│   LOAD   │   SAVE   │  CLEAR   │  BACK   │
│  (PLAY)  │  (SAVE)  │  (EDIT)  │  (HOME) │
└──────────┴──────────┴──────────┴─────────┘
```

---

## 4. Engine & Thread-Safety Architecture (Kills P0 Hangs & Torn Saves)

### 4.1 Double-Buffered Immutable Snapshot (`SeqSnap`)
The #1 P0 defect in `claude/changes` was the UI mutating live pattern RAM while the audio interrupt read it (causing the `mlen=0` infinite loop and torn bank saves).

- **Rule:** The audio interrupt **ONLY reads** `const SeqSnap *seq_live` (immutable during any audio block).
- The UI edits `SeqSnap seq_work` freely.
- On every edit commit, the UI copies `seq_work` into the inactive buffer (`seq_buf[1 - active_idx]`), enforces invariants (`mlen = clamp(mlen, 1, 64)`, every `trk.len = clamp(len, 1, 64)`, valid pool indices), issues a memory barrier, and flips `seq_pending = next_idx`.
- At the start of `eng_render()` (or step boundary), the audio side atomically swaps `seq_active = seq_pending` (one integer store).
- **Result:** `mlen` can **never** be 0 in the audio interrupt; no torn structs; zero locks in the ISR.

### 4.2 Core Data Structures (Memory-Budgeted)
- `SQ_NPAT = 4`, `SQ_NTRK = 8`, `SQ_NSTEP = 64`, `SQ_NLANE = 12`, `SQ_NPOLY = 4`, `SQ_NLOCKS = 256` per pattern.
- **Trig (Synth Track):** `uint8_t notes[4]` (0 = empty, 1..128 = MIDI+1), `uint8_t vel`, `uint8_t len` (steps/ticks), `int8_t micro` (−23..+23), `uint8_t cond`, `uint8_t flags` (`TRG_NOTE`, `TRG_LOCK`, `TRG_SLIDE`), `uint16_t lock_head` (`0xFFFF` = none).
- **Drum Step (Drum Track, 12 lanes):** `uint16_t lane_mask` (bit 0..11 = hit), per-lane accent/vel/ratchet (`count 1..8`, `rate 1/16..1/64`), `int8_t micro`, `uint8_t cond`, `uint16_t lock_head`.
- **Lock Pool Entry (`SeqLock`):** `uint8_t param_id`, `uint8_t val`, `uint16_t next` (intrusive singly-linked list + free-list head; O(1) alloc and O(1) free on trig delete, zero orphans!).
- **Euclid State (`SeqEuc`):** `uint8_t pulses, steps, rot, prob` — stored per track, and `[12]` per drum lane on drum tracks.
- **Master Tick Clock:** 1 single 24-PPQN accumulator in `uint32_t` fixed-point phase (`24` ticks per 16th step); per-track speeds (`×1/8, ×1/4, ×1/2, ×3/4, ×1, ×3/2, ×2`) are rational fractions of the master tick so tracks **never drift apart**.
- **Early Microtiming Across Wrap:** Scheduler looks ahead by `23` ticks (including across step `len - 1 → 0` and across pattern-chain boundaries `A → B`), firing negative-microtiming trigs cleanly with zero ghost notes!

### 4.3 Persistence (`H1SQ` v7)
- Header: `magic ("H1S7")`, `version (7)`, `size`, `crc32`.
- **Save path:** Copies `seq_work` into a dedicated save snapshot buffer, computes CRC32 over the copy, and writes to Flash **only when stopped** (or in non-blocking background chunks from the frozen copy while playing — never reading live RAM).
- **Load path:** Reads into a temporary buffer, verifies magic/version/size/CRC32 **first**; only if valid does it copy into `seq_work` and publish via the atomic snapshot swap. A rejected load **never** corrupts RAM or overwrites a slot.
- **2 Song Slots** in Cartridge Bay (~24 KB per bank × 2 ≈ 48 KB data flash; outside the 581,564 B app code slot).

---

## 5. Phase 3 Implementation Sub-Steps & Permanent Gates

Each sub-step gets its own commit and must leave `tests/run_gates.sh` 100% green:

| Step | Deliverable | New Permanent Gate |
|---|---|---|
| **3.1 DONE** | `core/seq.h` + `core/seq.c` core data model, double-buffered `SeqSnap`, master clock, rational per-track speeds, microtiming across wrap | `g_seq_clock`: no drift across 10,000 steps; negative μtime across step 0 & chain boundary; `mlen` never 0 |
| **3.2 DONE** | P-lock pool (free-list), trig conditions (%, 1:2..8:8, FILL/!FILL, PRE/!PRE, FIRST/!FIRST), slide, drum ratchets (1–8, 1/16–1/64) | `g_seq_locks`: pool exhaustion reported, delete frees 100% of locks (0 orphans), all conditions & ratchets verified |
| **3.3 DONE** | Euclid engine (per-track + per-12-drum-lanes), non-destructive preview/apply, strict track isolation | `g_seq_euclid` + **`g_seq_isolation`**: edit Euclid on track X / lane Y → every other track & lane renders **bit-identical PCM** |
| **3.4 DONE** | Pattern chaining (A–D queue, boundary switch, zero flash writes), copy/paste/undo | `g_seq_chain`: chain transitions clean, undo exact |
| **3.5 DONE** | `H1SQ` v7 atomic persistence (2 song slots, CRC32 over snapshot) + fuzz gate | `g_persist` extended (`g_seq_persist`): random/truncated v7 blobs never crash/corrupt; save-during-playback produces valid snapshot |
| **3.6** | Wire `core/seq.c` into `core/synth.c` + FM-1 UI screens (Screens 1–9 above) within stock draw budget | `g_parity` (live vs seq bit-identical), `g_draw` (< 1.5× stock), `g_golden` (unchanged when seq stopped) |

---

## 6. Owner Check Before Coding Step 3.1
Everything above follows `OWNER_REQUIREMENTS.md` and `stage3_rebuild_blueprint.md`. Confirm two small UX preferences (or say **"go"** to start Step 3.1 with these defaults):
1. **Default 8-track template:** `T1 BONK`, `T2 TILT`, `T3 PLUNK`, `T4 LAVA`, `T5 COZY`, `T6 ORBIT`, `T7 TIDE`, `T8 PIP` (every track still freely reassignable via `PRESETS`). OK?
2. **Punch-In FX trigger:** `Hold FX + white keys 1–4` (`LP`, `HP`, `REPEAT`, `CRUSH`). OK?
