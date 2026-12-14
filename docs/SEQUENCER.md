# The Pattern Sequencer (Digitakt-Style)

`h1` includes an 8-track, 64-step Elektron Digitakt-style pattern sequencer with parameter locks,
trig conditions, micro-timing, retrigs, parameter slides, live recording, and pattern chaining.

## Overview

- **8 tracks**, each with its own instrument, algorithm, knobs, ENV, LFO, level, pan, length (1–64 steps),
  and speed (`1/8X` to `2X`) for polymetric grooves.
- **4 patterns**, switchable immediately when stopped, queued at the end of `MASTER` length while playing, or chained.
- **Trigs** with up to 4 notes (chords), velocity, length, micro-timing (`-23..+23` ticks), retrig, slide,
  and conditions (`FILL`, `PRE`, `NEI`, `1ST` and opposites, probability `%`, `A OF B`).
- **Parameter locks** (up to 384 per pattern) on knobs `K1–K4`, `ENV`, `LFO`, `FX`, `LEVEL`, `PAN`,
  and `SOUND` (instrument/algorithm lock). Lock trigs (trigless locks) modulate sounding notes without retriggering.
- **Drum tracks** (`BONK`, `TILT`, `PLUNK`): 12 polyphonic drum lanes per track with per-lane mutes.

---

## Modes & Controls

`h1` boots into **PLAY** mode so you see the animated instrument art and can play all 27 keys immediately.

### Global Transport & Recording (any mode)

| Action | Control |
|---|---|
| Play / Stop | **PLAY** |
| Arm Live Recording (starts on first note) | tap **REC** (`REC` LED blinks; **REC + PLAY** starts immediately) |
| Toggle Play HUD | tap **EDIT** (**HOME** closes pages and returns to Play) |
| Enter / Exit Step Sequencer (`STEP SEQ`) | **tap SEQ** on drum tracks (`BONK`, `TILT`, `PLUNK`); **double-tap SEQ** on melodic tracks (`HOME` also exits) |
| Live Erase (while live recording) | hold **EDIT** + hold any key (erases note/drum) or turn any knob (erases locks) as the playhead passes |
| Clear Active Track Pattern | **hold SEQ** (>850 ms; undoable with **EDIT + OCT −**) |
| Undo / Redo (everywhere) | **EDIT + OCT −** (Undo) / **EDIT + OCT +** (Redo) |
| Temp Save current pattern | **SEQ + SAVE** |
| Open `SEQ` settings (`TRK LEN`, `MASTER`, `METER`, `QUANT`) | tap **SEQ** (melodic tracks; on drum tracks, hold a step or use `PG_SEQ`) |
| Open / Close **Master Mixer** | **hold GLO** (>400 ms) |
| Switch Track (`T1..T8`, isolated patterns) | turn **PRESETS** (or hold **SEQ** + white 1–8) |
| Change Track's Instrument (`1..15`) | hold **EDIT** + turn **PRESETS** |
| Quick Pattern / Fill / Tap in PLAY mode | hold **SEQ** + black 1–4 (pattern), black 5 (`FILL`), black 6/7 (copy/paste track), black 10 (tap tempo) |

### In Step Sequencer (`STEP SEQ`)

The **16 white keys + LEDs** are the 16-step grid for the current page, while the **240×240 screen** displays full-screen native `bob-os` parameter gauges, held/latched-step P-locks, and drum/chord details.

#### Synth Tracks (`2× SEQ` to enter/exit) — Hands-Free Latched Editing
- **Tap an empty white key:** Places a step **and latches it** (`S05`) hands-free.
- **Tap an existing (unselected) white key:** Latches it hands-free to inspect/edit without deleting it.
- **Tap the already-latched white key again:** Deletes the step and unlatches.
- **Turn `SELECT` while latched:** Sweeps smoothly through all 8 step P-lock & action pages:
  **`SYNTH`** (`K1–K4`) → **`TRIG 1`** (`NOTE`, `VEL`, `GATE`, `COND`) → **`TRIG 2`** (`RETRIG`, `SLIDE`, `LEVEL`, `PAN`) → **`ENV`** → **`LFO`** → **`FX`** → **`NOTE`** (27-key chord visual) → **`STEP`** (`MICRO`, `SOUND`, `ALGO`, `CLR LCK`).
- **Black keys (`BK1–BK11`):** `BK1–BK8` jump directly to those 8 pages (`BK7` twice or **`SEL`** enters 27-key piano chord entry `PM_NOTES`); `BK9` = **COPY**, `BK10` = **PASTE**, `BK11` = **CLEAR** (`EDIT + BK11` clears locks).
- **Tap `EDIT`:** Unlatches the step and cycles track settings (`TRK 1` / `TRK 2`).

#### General Step Controls (Both Synth & Drum)
| Action | Control |
|---|---|
| Parameter lock (held or latched) | hold a white key (or latch on synth), turn **K1–K4** |
| Clear a parameter lock | hold **EDIT** + turn that knob (or `STEP` page `K4` on synth) |
| Micro-timing / Sound lock / Algo lock | hold trig, turn **SELECT** / **PRESETS** / **ALGORITHM** (or `STEP` page on synth) |
| Transpose trig octave | hold trig, press **OCT − / +** |
| Audition trig (stopped) | hold trig, press **PLAY** |
| Trigless lock (no note) | **EDIT** + tap white key |
| Turn step pages (1–4) | **OCT − / +** |

### Sequencer Functions (`SEQ` held + key in Grid Edit)

All sequencer functions live uniformly under **hold `SEQ`** so black keys stay dedicated to drum selection on drum tracks:

| Combo | Function |
|---|---|
| **SEQ** + white 1–8 | Select track 1–8 |
| **SEQ** + black 1–4 | Select / queue pattern 1–4 (tap multiple to chain) |
| **SEQ** + black 5 (`D#4`) | Hold `FILL` trig condition active |
| **SEQ** + black 6 (`F#4`) | **COPY** current page (or held step) |
| **SEQ** + black 7 (`G#4`) | **PASTE** current page (or held step) |
| **SEQ** + black 8 (`A#4`) | **CLEAR** current page (or held step) |
| **SEQ** + black 9 (`C#5`) | With step held: chord/note entry on all 27 keys; alone: return to PLAY |
| **SEQ** + black 10 (`D#5`) | Tap tempo |
| **SEQ + SAVE** / **hold SEQ** | Temp save pattern / Clear active track pattern |

### Track Mix (**1× GLO**) & Master Mixer (**hold GLO** anywhere)

Track **Mute**, **Solo**, **Level**, **Pan**, **Echo/Space Sends**, **CLICK + BPM**, **Pattern Timing (`TRK LEN`, `SPEED`, `METER`, `MASTER`)**, and the **Master Compressor + Sidechain** live **exclusively** in the Mixer so they never interfere with the sequencer.

- **`1× GLO` (Track Mix):** Opens the active track's `LEVEL`, `PAN`, `ECHO`, and `SPACE` sends while keeping all 27 keys playable live (`PRESETS` or `SELECT` switches track; a 2nd `GLO` tap opens `GLOBAL` `TEMPO/SWING/TUNE/BRIGHT`; `HOME` exits).
- **`HOLD GLO` (Master Mixer):** Always opens on **Page 1 (`MASTER`: `CLICK` + `TEMPO`)**. **Tap `GLO`** cycles through all 5 tabs (`MASTER` → `MIX 1-4` → `MIX 5-8` → `COMP` → `PATTERN`); `OCT − / +`, `SELECT`, and **Black 1–5** also jump tabs; **HOME** (or **hold GLO**) exits.
- **Keys in Master Mixer:** White 1–8 mute/unmute tracks 1–8 (`EDIT + White 1–8` selects active track on `MIX 1-4` / `MIX 5-8` / `PATTERN`); White 9–16 solo/unsolo tracks 1–8; tap **EDIT** clears all solos (or unmutes all tracks if no solo is active).
- **Tab 1 — `MASTER`:** `CLICK` (`REC`/`ON`/`OFF`), `ECHO`, `SPACE`, `TEMPO` (`40..240` BPM) — hold **EDIT** for `ALT` (`QUANT`, `SWING`, `TONE`, `TIME`).
- **Tab 2 — `MIX 1-4`:** Faders + dotted VU ladders for tracks 1–4 (`K1–K4`).
- **Tab 3 — `MIX 5-8`:** Faders + dotted VU ladders for tracks 5–8 (`K1–K4`).
- **Tab 4 — `COMP`:** Horizontal gain-reduction meter + `THRESH` (`EDIT`: `REL`), `RATIO` (`OFF`..`LIM`), `SC SRC` (`MAIN`, `T1–T8`), `MIX` (`EDIT`: `MAKEUP`).
- **Tab 5 — `PATTERN`:** `TRK LEN` (`1..64`), `SPEED` (`1/8X..2X`), `METER` (`4/4..7/8`), `MASTER` (`1..64`).

### Drum Tracks (`BONK`, `TILT`, `PLUNK`)

- **Tap `SEQ`** to enter/exit Drum Step Sequencer immediately.
- **Tap black keys 1–11** (or turn **SELECT**) to choose & audition the active drum lane (`EDIT + black key` mutes/unmutes lane).
- **Tap an empty white key (1–16)** to add a step for that drum.
- **Tap an entered white key** to open the **Latched P-Lock Menu** for that step:
  - **Black keys 1–7** select & latch the P-Lock page on release (`BK1` `SYNTH`, `BK2` `TRIG 1`, `BK3` `TRIG 2`, `BK4` `ENV`, `BK5` `LFO`, `BK6` `FX`, `BK7` `STEP`); `BK10` auditions; `BK11` clears the step & exits.
  - **Turn `K1–K4`** hands-free to set P-locks (`EDIT` held + turn clears that lock).
  - **Exit P-Lock Menu back to Drum Grid:** tap **`EDIT`** (`EDIT` LED slow-blinks), tap the **same latched white key** again, or tap **`HOME`**.
- **Quick Delete:** **`EDIT` + white key** deletes the drum hit directly without opening P-Lock.

### Performance Extras

- **16 Live Punch-In Master FX:** hold **FX** and hold any **white key 1–16** to engage a momentary master-bus effect across all playing tracks (the FX preset name displays live on screen while held, and releases cleanly with zero clicks):
  - **Beat Repeat (W1–W4):** `W1` `RPT 1/4` · `W2` `RPT 1/8` · `W3` `RPT 1/16` · `W4` `RPT 1/32`
  - **Tape & Time (W5–W8):** `W5` `TAPE STOP` · `W6` `HALF SPD` · `W7` `REVERSE` · `W8` `GATE 1/16`
  - **Filter & Mod (W9–W12):** `W9` `LPF SWP` · `W10` `HPF SWP` · `W11` `RADIO` · `W12` `TREMOLO`
  - **Dirt & Space (W13–W16):** `W13` `CRUSH` · `W14` `OVERDRV` · `W15` `DUB ECHO` · `W16` `WASH`
- **Momentary FX Knobs:** hold **FX** and turn **K1–K4** (`ECHO`, `TIME`, `SPACE`, `TONE`). Releasing **FX** snaps them back.
- **Synced LFO:** turn LFO **RATE** past 100 for `4 BAR`..`1/16` synced rates.
