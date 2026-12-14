# The Pattern Sequencer (Digitakt-Style)

`h1` includes an 8-track, 64-step Elektron Digitakt-style pattern sequencer with parameter locks,
trig conditions, micro-timing, retrigs, parameter slides, live recording, step recording, and pattern chaining.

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
| Enter / exit Grid Recording | tap **REC** (`REC` LED solid; **HOME** also exits Grid to Play) |
| Live Recording | **REC + PLAY** or **PLAY + REC** (`REC` LED blinks; all 27 keys play & record; tap **REC** to end take while playing) |
| Live Erase (while live recording) | hold **EDIT** + hold any key (erases note/drum) or turn any knob (erases locks) as the playhead passes |
| Step Recording | **SEQ + REC** (grid shown with cursor; all 27 keys write chords; **SELECT** moves cursor; **EDIT** writes a rest) |
| Undo / Redo (or Reload Temp Save) | **EDIT + SAVE** |
| Temp Save current pattern (in Grid) | hold **PTN** + press **SAVE** |
| Open `SEQ` settings (`TRK LEN`, `MASTER`, `METER`, `QUANT`) | tap **SEQ** |
| Open / Close **Master Mixer** | **hold GLO** (>550 ms), or tap **MIX** (black 4) in Grid |
| Quick Track / Pattern in PLAY mode | hold **SEQ** + white 1–8 (track), black 1–4 (pattern) |

### In Grid Recording (`REC` LED solid)

The **16 white keys + LEDs** are the 16-step grid for the current page, while the **240×240 screen** displays big Elektron-style parameter gauges, held-step P-locks, drum/note details, and track/pattern cards (never a duplicate 16-box pad grid). **`PRESETS`** and **`ALGORITHM`** always change the track's instrument and algorithm (unless a trig is held, in which case they set Sound/Algo locks).

| Action | Control |
|---|---|
| Add / remove a trig | tap a white key |
| Parameter lock | hold 1+ white keys, turn **K1–K4** (works on Home, `ENV`, `LFO`, `FX`, or `TRIG` strips) |
| Clear a parameter lock | hold trig + tap **EDIT** (or hold **EDIT**), turn that knob |
| Micro-timing / Sound lock / Algo lock | hold trig, turn **SELECT** / **PRESETS** / **ALGORITHM** |
| Transpose trig octave | hold trig, press **OCT − / +** |
| Audition trig (stopped) | hold trig, press **PLAY** |
| Trigless lock (no note) | **EDIT** + tap white key |
| Turn step pages (1–4) | **OCT − / +** (or tap **PAGE** black key) |
| Play keys without leaving Grid | hold **SEQ** and play |

### The 11 Black Keys in Grid Recording (left to right, 3-2-3-2-1)

Identical on both melodic and drum tracks. `COPY`, `PASTE`, and `CLEAR` **never fire on a bare tap**—they always require a target.

| Key | Name | Function |
|---|---|---|
| 1 (F#3) | **TRK** | Hold + white 1–8: select track (also target for `COPY`/`PASTE`/`CLEAR`) |
| 2 (G#3) | **PTN** | Hold + white 1–4: select/queue pattern; tap multiple in sequence to chain; + **SAVE**: temp save |
| 3 (A#3) | **PAGE** | Tap: cycle pages 1–4 (also target for `COPY`/`PASTE`/`CLEAR`) |
| 4 (C#4) | **MIX** | Tap (release alone): open **Master Mixer** (+ **EDIT** on a drum track: mute active drum lane) |
| 5 (D#4) | **FILL** | Hold: `FILL` trig conditions are active |
| 6 (F#4) | **COPY** | Hold + step / `PAGE` / `TRK` / `PTN` (or `PTN` + 1–4) |
| 7 (G#4) | **PASTE** | Hold + step / `PAGE` / `TRK` / `PTN` (or `PTN` + 1–4) |
| 8 (A#4) | **CLEAR** | Hold + step / `PAGE` / `TRK` / `PTN` (or `PTN` + 1–4) |
| 9 (C#5) | **NOTE** | With step(s) held: chord/note entry on all 27 keys (**EDIT** clears step); alone: return to PLAY |
| 10 (D#5) | **TRIG** | Tap: cycle knob strip (`SYNTH` → `TRIG 1` / `TRACK 1: LENGTH, SPEED, METER, MASTER` → `TRIG 2` / `TRACK 2: CLICK, SWING, QUANT, BPM`) |
| 11 (F#5) | **TAP** | Tap tempo |

### Master Mixer (**hold GLO** anywhere, or tap **MIX** in Grid)

Track **Mute**, **Solo**, **Level**, **Pan**, **Delay/Reverb Sends**, and the **Master Compressor + Sidechain** live **exclusively** in the Master Mixer so they never interfere with the sequencer.

- **Keys (same on all 5 tabs):** White 1–8 mute/unmute tracks 1–8; White 9–16 solo/unsolo tracks 1–8; Black 1–5 jump directly to tabs 1–5; **OCT − / +** and **SELECT** switch tabs; tap **EDIT** clears all solos (or unmutes all tracks if no solo is active); tap **GLO** or **HOME** closes the Mixer.
- **Tab 1 — `MIX 1-4`:** Faders + live level meters for tracks 1–4 (`K1–K4`).
- **Tab 2 — `MIX 5-8`:** Faders + live level meters for tracks 5–8 (`K1–K4`).
- **Tab 3 — `CHANNEL`:** Active track `LEVEL`, `PAN`, `DELAY` send, `REVERB` send (`PRESETS` or `EDIT + white 1–8` picks the track).
- **Tab 4 — `COMP`:** Live gain-reduction meter + `THRESH` (`EDIT`: `REL`), `RATIO` (`OFF`..`LIM`), `SC SRC` (`MAIN`, `T1–T8`), `MIX` (`EDIT`: `MAKEUP`).
- **Tab 5 — `MASTER`:** `CLICK` (`REC`/`ON`/`OFF`), `ECHO`, `SPACE`, master `TONE`.

### Drum Tracks (`BONK`, `TILT`, `PLUNK`)

- Turn **SELECT** in Grid mode to pick the active drum lane (auditioned for 300 ms when stopped).
- Tap white keys 1–16 to toggle that drum on each step (the 11 black keys remain sequencer functions).
- **MIX (held) + EDIT** in Grid mutes/unmutes only the active drum lane (without opening the Mixer or muting the whole track).
- In PLAY mode, hold a drum key and tap **EDIT** to clear that drum from every step on the track (`EDIT + SAVE` undoes).

### Performance Extras

- **Momentary FX:** hold **FX** and turn **K1–K4** (`ECHO`, `TIME`, `SPACE`, `TONE`). Releasing **FX** snaps them back.
- **Synced LFO:** turn LFO **RATE** past 100 for `4 BAR`..`1/16` synced rates.
