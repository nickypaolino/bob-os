# BOB-OS V08 ("Digitakt + Syntakt") — Quick Reference Card

**Firmware:** `bobOS V08` (`H1_FW_REV = 0x08040100`) · **Architecture:** 8 Universal Tracks (`T1..T8`), 9 Universal Machines (`M0..M8`), 16-Voice Pool (8-Voice Per-Track Cap), 64-Preset Sound Pool, 10-Channel USB Audio (Main L/R + 4 Stereo Stems).

---

## 1. Left Knobs (`M1–M4`) & Top Sound Knobs (`K1–K4`)

| Knob | FM-1 Silkscreen | What It Does |
| :--- | :--- | :--- |
| **`M1`** | `MASTER` | Master Output Volume (Headphones / Speaker) |
| **`M2`** | `SELECT` | **Active Track Volume (`0–100`)** on `HOME`/pages; scroll presets in Sound Pool |
| **`M3`** | `PRESETS` | **Unified Track Selector** — switches active track `T1..T8` on every page; **`Hold EDIT + M3`** swaps the track's **Machine** (`M0 DT-SMP` .. `M8 WAVESCW`)! |
| **`M4`** | `ALGO` | Change **Sample** (`001..117` on `DT-SMP`) or **Algorithm/Flavor** (`1..8` on `M1..M8`) on `HOME`; **Master Analog Glue (`0–100%`)** on `SIDECHAIN` |
| **`K1–K4`** | Sound Knobs | Always control the 4 bottom OLED labels (`SRC`, `FLTR`, `AMP`, `LFO`, `TRACKS`, `FX`, `SIDECHAIN`). Regular turns are 100% zero-stutter continuous; **`Hold EDIT + K1–K4`** snaps cleanly to musical stops (`0 / 25 / 50 / 75 / 100`, `0` Center Pan, `99 FULL / 100 LOOP`). On `DT-SMP` SCW synths (`086..117`), `K1–K4` automatically become **`TUNE | DETUNE | SUB | BIT`**! |

---

## 2. Default 8-Track First-Open Kit (`PAT A` Blank Canvas)

| Key | Track | Default Machine | Role |
| :---: | :---: | :--- | :--- |
| **`BK1`** | `T1` | `M1: BD-ANLG` (`909 PUNCH`) | Analog Kick Drum (Dead-Center) |
| **`BK2`** | `T2` | `M2: SD-CLAP` (`909 SNARE`) | Dual-Modal Analog Snare & 808/909 Handclap |
| **`BK3`** | `T3` | `M3: HH-METL` (`808 HAT`) | 6-Osc Metallic Hat / Cymbal (Chokes `T4`) |
| **`BK4`** | `T4` | `M0: DT-SMP` (`043 909 OH`) | 117-Item ADPCM Sample + 32 SCW Loop Engine |
| **`BK5`** | `T5` | `M4: BASS303` (`303 SAW`) | 18 dB Diode Acid / 24 dB Moog / Reese Mono Bass (Dead-Center) |
| **`BK6`** | `T6` | `M6: VA-POLY` (`JUNO SAW`) | 8-Voice Analog Poly + Balanced Stereo Juno-106 BBD Chorus |
| **`BK7`** | `T7` | `M7: DUBCHRD` (`MIN 7`) | 1-Finger 4-Voice Dub Techno & House Chord Machine |
| **`BK8`** | `T8` | `M5: FM-4OP` (`E.PIANO`) | 8-Algorithm 4-Op DX FM Synth (**`Hold EDIT + M3`** to swap to `M8: WAVESCW` 16-Bit Wavetable!) |

---

## 3. 27-Key Elektron Keybed (`BK1–BK11` & `W1–W16`)

### Elektron Keys Mode (Default on `HOME`, `FLTR`, `AMP`, `LFO`, `FX`, `SEQ GRID`)
* **`BK1–BK8`** — Instant **Select & Audition Track `T1–T8`**
* **`Hold EDIT + BK1–BK8`** — Instant **Mute / Unmute** any track from any screen (muted track LED turns off / blinks dim)
* **`Hold REC + BK1–BK8`** — **Clear Track** steps (tap the same `BK` again while holding `REC` to **Undo / Restore**)
* **`BK9`** — Open/Close **64-Preset Curated Sound Pool** (auto-opens to active track's category!):
  * `W1–W8` = Load & audition preset (8 presets per bank)
  * `W9–W12` (pulsing LEDs) = Switch category pairs (`KICKS/SNARE`, `HATS/PERC`, `BASS/LEADS`, `CHORD/PADS`)
  * `W13–W16` (dim LEDs) = Audition current preset at `C3 / C4 / G4 / C5`
  * **`Hold Step W1–W16 + BK9`** (on `SEQ GRID`) = **Sound-Lock** a different preset onto that single step!
* **`BK10`** — **Zero-Drift Grid-Locked Beat-Roll**:
  * **Hold `BK10`** = Roll active track tightly locked to the kick/beat grid
  * **Hold `BK10` + tap `BK1–BK8`** = Jump the live roll cleanly to another track (`ROLL T#` toast)
  * **Hold `BK10` + turn `K1 / K2`** = Live `RATE` (`1/8` to `1/64`) and velocity `CURVE` (`FLAT / UP / DN / ACNT`)
  * **`Hold Step W1–W16 + BK10`** (on `SEQ GRID`) = Lock a musical `1/16 X2 DN` step retrig (keep holding step & turn `K1 RATE / K2 COUNT / K3 CURVE`)
* **`BK11`** — **Dedicated 1-Tap Piano Mode Toggle**:
  * Tap **`BK11`** once -> **ALL 27 keys** become a 2-octave chromatic piano (`BK11` LED pulses continuously)
  * Tap **`BK11`** again (or press `HOME` / `SEQ`) -> instant 1-tap return to Elektron Keys / Step Grid!
* **`W1–W16`** — On `HOME`/`FLTR`/`AMP`/`LFO`/`FX`: play active track live (`Hold EDIT + white key` on `BASS303` fires a **live 303 Accent**!). On `SEQ GRID`: toggle steps 1–16; **Hold Step + turn `K1–K4`** writes per-step **P-Locks**!

---

## 4. Page & Performance Buttons

| Button | Primary Action | Secondary / Performance Action |
| :--- | :--- | :--- |
| **`HOME`** | Return to **240×240 Elektron OLED Dashboard** | Exits Piano Mode if already on `HOME` |
| **`SEQ`** | Always enters **16-Step `SEQ GRID`** first | Tap again inside `SEQ`: **`GRID → EUCLID → PATTERNS → GRID`** |
| **`TRACKS`** | 8-Track Mixer (`LEVEL / PAN / REV / DEL`) | `W1–W8` = Mute, `W9–W16` = Solo |
| **`ENV`** | Cycles **`FLTR ↔ AMP`** (`CUTOFF/RESO/F.ENV/TYPE` ↔ `ATK/DEC/REL/DRIVE`) | Press `HOME` to exit back to Dashboard |
| **`LFO`** | Per-Track LFO (`WAVE / SPD / DEPTH / DEST`) | `Hold EDIT + K1` = `FREE / TRIG / ONE` mode |
| **`FX`** | Master FX (`ECHO / TIME / SPACE / TONE`); **2nd tap = `SIDECHAIN`** | **`Hold FX + W1–W4`** on ANY screen = live **Punch-In FX**! |
| **`ARP`** | Per-Track Arpeggiator | **`Hold ARP`** while playing = live **`FILL`** trigger condition |
| **`GLO`** | Global Settings (BPM, Scale, LEDs, **`PERF` HUD**) | Tap `GLO` repeatedly to cycle tabs |
| **`EDIT`** | Short tap in `SEQ GRID` = **`TRIG`** (`NOTE / COND / LOCKS`) | `Hold EDIT + K1–K4` in `SEQ GRID` = `LEN / SPD / SWING / MLEN`; `Hold EDIT + W` = Accent (`303`) |
| **`OCT- / OCT+`** | Shift keyboard octave `-2..+2` (works in 16-step `SEQ GRID` too!) | On 32–64 step tracks in `SEQ GRID`: switch 16-step page (`Hold EDIT + OCT-/+` shifts octave) |
| **`SAVE`** | Open `SONGS` (`W1/W2` Load Slot 1/2, Hold `SAVE` 3s to Save) | — |

---

## 5. Master Analog Glue, Sidechain & Showcase Demos (Milestone 4)

* **Master Analog Glue (`FX → FX` `SIDECHAIN`):**
  * Turn **`M4 (ALGO)`** (or **`Hold EDIT + K4`**) for `0–100%` warm analog master bus drive ahead of the limiter (`0%` = bit-exact clean bypass).
  * Tap **`BK1–BK8`** on `SIDECHAIN` to pick **any track `T1–T8`** as the universal pre-fader ghost sidechain key (the key track automatically bypasses self-ducking!).
  * Tap **`W1`** (Drums Dry) or **`W2`** (Drums into FX with 180 Hz HPF).
* **Built-In Showcase Patterns & Song Chain (`SEQ → SEQ → SEQ` `PATTERNS`):**
  * Tap **`W1` (`PAT A`)** Clean Blank Kit · **`W2` (`PAT B — RMBL`)** Berlin Rumble Techno · **`W3` (`PAT C — ACID`)** 303 Acid & House Chords · **`W4` (`PAT D — ELCT`)** Electro FM & Wave.
  * **Song Chain Builder:** **Hold `SEQ` + tap `W1–W4`** in order to append patterns to the chain! Turn `K1 SLOT`, `K2 PAT`, `K3 REP`, `K4 MODE` (`CHN / SNGL`).
