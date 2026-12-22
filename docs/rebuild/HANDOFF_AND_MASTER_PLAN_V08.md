# bobOS Handoff & Master Plan — V08 (Ground-Up Elektron Digitakt + Syntakt Engine Rebuild)

- **Date:** 2026-12-21
- **Base Snapshot:** `rebuild/ux1-pill-v07` @ `69ef0ea` *(remains 100% untouched & flashable as the stable V07 hardware baseline)*
- **Target V08 Branch:** `rebuild/v08-digitakt` *(branched cleanly from `69ef0ea`)*
- **Target Hardware:** M-VAVE FM-1 (JieLi AC7911B / AC791N `pi32v2`, dual-core `240 MHz`, hardware single-precision FPU `-mfprev1`, `24 KB` D-Cache / `32 KB` I-Cache, `240x240` ST7789V display in single-ink monochrome, `16` white keys + `11` black keys)
- **Audio Engine Cadence:** `44,117.65 Hz` hardware DAC (`HALF_FRAMES = 256` = `5,802.7 us` DMA half budget; `audio_aside = true`, `audio_ahead = true`), `CTRL = 32` sub-blocks (`725.3 us` per control block), 10-channel USB Audio In (`usb_audio_channels = 10` preserved)
- **Hard Resource Envelopes:** Enforced inner firmware ceiling `< 556,988 B` (`581,564 B` raw slot); free packed SRAM floor `>= 8,192 B` (**projected V08 free SRAM: `~42 KB`**); `.c1_text` RAM-code window `< 26 KB` (**projected V08 `.c1_text`: `~21 KB`**); zero `malloc`
- **Supersedes:** `HANDOFF_V08_ENGINE_REBUILD.md` *(retired draft — failed Carbon adversarial audit with 10 compile/runtime/UX blockers; see Section 1.2)*
- **Status:** **ARCHITECTURAL SPEC LOCKED BY NICK (`Q1–Q10`) — READY TO CUT `rebuild/v08-digitakt` & EXECUTE MILESTONE 1**

---

## 0. Non-Negotiable Guardrails, V07 Veto-Wall Carry-Forward & Silicon Laws

Every agent executing V08 MUST obey these laws without exception:

### 0.1 Workspace & File Integrity Laws
1. **Authoritative Repo & Worktrees:** Work strictly inside `/Users/nickpaolino/bob-os-push` or a dedicated Novadeck worktree on branch `rebuild/v08-digitakt` cut from `69ef0ea`. Leave `rebuild/ux1-pill-v07` (`69ef0ea`) untouched so Nick always has a known-good V07 `.fwsc` ready to flash.
2. **Forbidden Paths:**
   - **NEVER** run `git`, `grep -R`, or `find` inside `/Users/nickpaolino/Documents/bob-os-rebuild` (iCloud `dataless` worktree — only `cp` finished docs there when requested).
   - **NEVER** touch `/Users/nickpaolino/Documents/bob-os`.
3. **Immutable Historical Files:**
   - **NEVER** edit `tests/known_stock.txt`, `tests/golden_stock.txt`, `tests/draw_baseline.txt`, `tests/poly_pre_baseline.txt`, or historical `docs/rebuild/MASTER_PLAN.md`.
   - Because V08 intentionally retires all 14 legacy stock instruments on `rebuild/v08-digitakt`, V08 establishes its own deterministic gate runner **`tests/run_gates_v08.sh`** and V08 golden/fuzz/core-parity baselines (`tests/v08_*.c`, `tests/golden_v08.txt`) while leaving the historical stock `.txt` files byte-for-byte untouched on disk.
4. **Desktop Hub Sync (`~/Desktop/bobOS/`):** Keep `/Users/nickpaolino/bob-os-push/docs/rebuild/HANDOFF_AND_MASTER_PLAN_V08.md` and `TEST_SHEET_V08.html` synced to `/Users/nickpaolino/Desktop/bobOS/` (validate test sheet JS with `jsc` and auto-open in Firefox when updated).

### 0.2 Preserved V07 Hardware-Verified Wins (Veto Wall — Do NOT Regress)
1. **`SELECT` = Universal Volume Everywhere:** Turning `SELECT` adjusts the active track/machine's unified volume (`v * (0.45f + 0.55f * v)` smooth perceptual taper from `4247137`, synced 1:1 between `HOME` and `SEQ` with zero double-attenuation) and shows a crisp Zone-2 toast (`T1 BD-ANLG VOL 80%`). Strict modal exception ONLY on `TRIG`/`COND` (where `SELECT` scrolls steps `S01..S64`); consumed as no-op on `SONGS`.
2. **Strict Silkscreen Legends Only:** On-screen labels, docs, and quick cards may ONLY reference physical FM-1 panel legends: `SELECT`, `ALGORITHM`, `PRESETS`, `K1..K4`, `FX`, `SEL`, `ENV`, `LFO`, `EDIT`, `GLO`, `HOME`, `SAVE`, `ARP`, `SEQ`, `PLAY`, `REC`, `OCT-`, `OCT+`. Never display `M1..M4`, `FUNC`, or `SHIFT`, and never use unsupported stroke-font glyphs (`[`, `]`, `*`).
3. **Monochrome `240x240` Single-Ink Display:** `pal[0] == 0x0000` pure black background with single-ink monochrome foreground. Every new or modified UI screen MUST be rendered and inspected via `core/gfx.c` `240x240` PNG mock outputs before hardware sign-off.
4. **Proven V07 Master FX, Split Dry-Drum Bus & Lookahead Limiter (`6da0caf`, `019addd`, `4247137`):**
   - Preserve click-free smoothed `TONE` (`tone_run` / `fx_tone_apply` / `fx_tone_fold`), full-range tempo `ECHO` (`31600` master delay cap), register-cached `SPACE` reverb with incremental silent tail scrub, 4 hold-to-engage Punch-In performance FX (`fx_punch_block`), Elektron per-pattern `pat_mfx[4][4]` with `OCT+` undo, post-FX split dry-drum bus (`sc_dl`/`sc_dr` + `W1/W2` 180 Hz 2-pole HPF `sc_tap`), and the 1-CTRL-block lookahead brickwall limiter (`lim_block`, `LIM_T = 0.7f`).
5. **Proven V07 Navigation & Safety Guards:**
   - Instant `0 ms` `HOME` navigation + `700 ms` hold All-Notes-Off Panic (`D7`).
   - Spacious 2-pill headers (`FLTR | AMP`, `FX | SIDECHAIN`, `ARP | KEYS`) and 5-pill `GLO` (`SYS | PLAY | MIDI | SET | RST`).
   - `PATTERNS` 1-tap queues/selects without wiping `chain_len` (`D4`); `SONGS` full-domain `song_dirty` confirm + `3.0 s` `SAVE` hold; cold-boot `MAX VOL = OFF -> 10%` clamp; post-draw `input()` polling inside `send_rest()` (`app/app.c:82`); `plat_lock()` around shared `TIMER5` sigma-delta LED mutations; 10-channel USB Audio In (`usb_audio_channels = 10`).

### 0.3 JieLi AC7911B (`pi32v2` + `-mfprev1`) Dual-Core & `.c1_text` Silicon Laws
1. **Never set `cache_ram_ways = 2`** in `app/fm1.toml`, and **never erase/write `0xE5000..0xE9FFF`** in `PLAT_XDATA1`.
2. **`.c1_text` Placement Law:** Every DSP function executed by `voices_job()` on Core 2 MUST be annotated `H1_RAM_DSP` (`__attribute__((section(".c1_text")))`, NOT `.ram_text` — see `base/tools/build.py:395`). Keep cold `init`, UI, and preset loaders out of `.c1_text` so `.c1_text` stays well under its `~26 KB` packed window.
3. **Zero Bare `<math.h>` or Unwrapped XIP Calls from `.c1_text`:** `pi32v2` FPU (`-mfprev1`) only accelerates single-precision `+`, `-`, `*`, `/`, `sqrtf`. Calling `<math.h>` `tanf`, `expf`, `powf`, `sinf`, `cosf`, or `floorf` from `.c1_text` pulls slow software `libm` from XIP Flash and **fails `pi32v2` branch relocation unless wrapped in `H1_FAR(...)`** (commits `e1c76f7`, `2c341b3`, `69ef0ea`). Use **only** `H1_INL` primitives in `core/mathx.h` and `core/dsp.h` (`exp2fx`, `log2fx`, `sin_turns`, `cos_turns`, `sqrtfx`, `rsqrtf`, `ifloor`, `svf_set`).
4. **Zero XIP Flash Reads on Core 2:** Core 2 MUST NOT read PCM/ADPCM sample bytes directly from XIP Flash while Core 0 services SPI LCD / flash / UI. All `DT-SMP` XIP ADPCM reads (`<= 44 B` per voice per `CTRL = 32` block) happen on **Core 0** during `block_prep()` *before* `c2_run()`, landing in SRAM `vj_tab[i].adpcm_buf[]`.
5. **Overwrite `vt[i][CTRL]`, Never `+=`:** `voices_job()` renders each voice into un-zeroed per-voice scratch `f32 vt[i][32]`. Every machine `render()` MUST assign `out[n] = sig` (never `out[n] += sig`).
6. **Strict `.rodata` Constness & `-Os` UI Globs:** Every lookup table and string table MUST use `static const` and `const char *const` (never `const char *arr[]`, which silently spills pointer tables into `.data` SRAM). In `app/fm1.toml`, `-Os` UI units MUST be specified relative to `app/` as `os = ["../core/ui*.c", "../core/gfx.c"]`.

---

## 1. Locked Architectural Decisions (`Q1–Q10`) & Retired Draft Post-Mortem

### 1.1 Owner-Approved V08 Design Ballot (`Q1–Q10`)
| # | Architectural Axis | Locked V08 Specification |
| :--- | :--- | :--- |
| **Q1** | **8-Track Topology** | **8 Universal Digitakt/Syntakt Tracks (`T1..T8`):** Any track can load any of the 9 Machines (`M0..M8`); default boot template provides `T1..T4` Drum/Sample machines + `T5..T8` Melodic Synth machines. |
| **Q2** | **Top-Row Black Keys (`BK1..BK11`)** | **Digitakt `[TRK 1–8]` Ergonomics:** On `SEQ GRID`, `BK1..BK8` instant-select/audition `T1..T8` directly above the `W1..W16` step row (`Hold EDIT + BK1..8` mutes, `Hold REC + BK1..8` clears/restores); `BK9` = `SOUND LOCK / POOL`; `BK10` = `RETRIG` rolls; `BK11` = 27-key `CHROMATIC` mode toggle. |
| **Q3** | **Drum Architecture** | **Syntakt + Digitakt Hybrid:** Any track can run EITHER the full `DT-SMP` PCM/SCW Sample Machine (`M0`) OR dedicated Drum Synth Machines (`M1: BD-ANALOG`, `M2: SD-CLAP`, `M3: HH-METAL`). |
| **Q4** | **Track Channel Strip** | **Full 4-Page Digitakt Strip on Native Silkscreen Buttons:** `HOME`/`GRID` = `SRC` (`K1..K4` macros), `ALGORITHM` = Sample/Variant, `ENV` = 2-pill `FLTR \| AMP` (Multimode SVF + Filter Env + Amp Env + Overdrive), `LFO` = Synced Track LFO, `SEL` (`TRACKS`) = Level/Pan/Echo/Space Sends. |
| **Q5** | **Per-Step P-Locks (`Song v12`)** | **Full Digitakt Step Locks:** 128-entry Sparse Lock Pool per pattern locking **Sample/Preset (`SOUND LOCK`)**, 4 `SRC` macros, `CUTOFF`, `RESO`, `DRIVE`, `DECAY`, `ECHO/SPACE` sends, **`RETRIG` (`1/8..1/64` rolls + vel curves)**, plus per-step Microtiming, Slide, Accent & Conditions. |
| **Q6** | **Melodic Synth Roster** | **5-Machine Melodic Suite:** `M4: BASS-303` (Diode/Moog Mono + Slide/Accent), `M5: FM-4OP` (Digitone 4-Op FM), `M6: VA-POLY` (Juno Saw/PWM + Stereo Chorus), `M7: DUB-CHORD` (1-Slot 4-Voice Paraphonic Chord Stab), `M8: WAVE-SCW` (Interpolated Wavetable + Pitch-Tapered Wavefolder). |
| **Q7** | **Factory Sample ROM** | **`~160 KB` 4-Bit IMA ADPCM (`~14.8 s`, `85+` transient-accurate drum/break/stab hits)** + **`32` bandlimited 256-sample `int16_t` Single-Cycle Waveforms (`16 KB`)** in XIP `.rodata`. |
| **Q8** | **Master Bus & Dynamics** | **Preserve V07 Split-Bus Master FX & Lookahead Limiter** (`ECHO`, `SPACE`, `TONE`, `W1/W2` 180 Hz HPF, Punch-In FX, `lim_block`) and upgrade `SIDECHAIN` in-place with pitch-independent `T1..T8` ghost-trigger keying + `K4` Master Analog Glue/Drive. |
| **Q9** | **`HOME` Display & Gates** | **Elektron OLED-Style `240x240` Monochrome Dashboard** (waveform trim / 128-pt scope + graphic filter/ADSR curve + 4 macro cells + `[1..8]` activity/GR meters) + clean `rebuild/v08-digitakt` branch & `run_gates_v08.sh` deterministic suite. |
| **Q10** | **Execution Staging** | **4 Always-Playable Vertical Milestones (`M1..M4`)** — every milestone compiles, passes gates, and flashes a playable `.fwsc` onto physical FM-1 hardware. |

### 1.2 Summary of Retired `HANDOFF_V08_ENGINE_REBUILD.md` Bugs (Never Re-Introduce)
1. `NINST = 1` stub caused an infinite `do..while` lockup in `core/ui_seq.c:3051` and broke `4247137` `HOME <-> SEQ` volume sync.
2. `pack_drums.py` deleted `smp_mu[256]`, broke `smp_read()`, mismatched `extern const int16_t smp_mu[256]` against `const f32 smp_mu[256]` (`-90.3 dB` IEEE-754 bit-slice corruption), and inverted positive G.711 mu-law half-waves (`0` silence mapped to `+1.0448f` full-scale DC!). _(Solved cleanly by V08's self-contained 4-bit IMA ADPCM + `int16_t` SCW packer with automated SNR & DC-zero unit assertions.)_
3. `fast_sin01()` received unwrapped phases outside `[0, 1]` in `DRUM_ENG_EFM` feedback and `MICROTONIC` noise FM, diverging cubically (`±8.8x` blowup). _(V08 uses wrapped `H1_INL sin_turns()` everywhere.)_
4. Bare `<math.h>` `tanf`/`expf`/`powf`/`floorf` calls inside DSP broke `.c1_text` `pi32v2` relocation and stalled XIP.
5. `fx_track_process()` hard-switched its `0.48..0.52` DJ filter deadband into stale `ic1`/`ic2` states (loud pop) and had no UI/P-lock mapping.
6. `drum_voice_trigger()` left `srr_phase = 0.0f` unprimed (12-sample stale transient click), mis-pitched SCWs by 2x, and dropped fractional `q16` loop phase.
7. `out_mono[i] += ...` inside `render()` raced with BOB-OS's un-zeroed `vt[i][CTRL]` dual-core `voices_job()` architecture.
8. `usb_audio_channels = 2` needlessly killed 10-channel USB stems (`ks_line` alone frees `32 KiB`).
9. `os = ["core/ui*.c", ...]` lacked `../` prefix required by `app/fm1.toml`.
10. Post-mix `DYN_STREAMS` `fast_tanh` double-limited audio ahead of `lim_block()` and broke V07's split dry-drum sidechain bus.

---

## 2. Universal 8-Track Elektron Architecture & FM-1 Ergonomics

### 2.1 Per-Track Audio & Modulation Signal Flow
```
┌──────────────────────────────────────────────────────────────────────────────────────────┐
│ UNIVERSAL TRACK STRIP (T1..T8 — any track loads any Machine M0..M8)                      │
│                                                                                          │
│  [SeqStep / Live Key / Retrig]                                                           │
│        │  (Pitch, Vel, Gate, Slide, Accent, Sound-Lock Slot, 12-Param Sparse P-Locks)    │
│        ▼                                                                                 │
│  ┌────────────────────┐    ┌──────────────────────────┐    ┌──────────────────────────┐  │
│  │ Machine Core M0..8 │───►│ Multimode ZDF SVF        │───►│ Asymmetric Track Drive   │  │
│  │ (SRC K1..K4, ALGO) │    │ (LP2/LP4/BP/HP2/DJ-TILT  │    │ (1.0 + drive*7 -> tanh   │  │
│  │ Writes vt[i][32]   │    │  + Bipolar Filter Env)   │    │  w/ gain compensation)   │  │
│  └────────────────────┘    └──────────────────────────┘    └────────────┬─────────────┘  │
│        ▲                                ▲                               │                │
│        └─────────────── [Per-Track BPM-Synced LFO] ─────────────────────┤                │
│                                                                         ▼                │
│                                                            ┌──────────────────────────┐  │
│                                                            │ Amp ADSR + Track Vol/Pan │  │
│                                                            │ + Echo/Space Track Sends │  │
│                                                            │ (+ VA-POLY Stereo Chorus)│  │
│                                                            └────────────┬─────────────┘  │
└─────────────────────────────────────────────────────────────────────────┼────────────────┘
                                                                          │
         ┌────────────────────────────────────────────────────────────────┴───────┐
         ▼ (Tracks w/ Drum-Bus Flag: M0..M3 default)                              ▼ (Melodic Tracks: M4..M8 default)
┌───────────────────────────┐                                        ┌─────────────────────────────┐
│ Un-Ducked Dry Drum Bus    │───► [180 Hz 2p HPF W2 Tap] ───────────►│ Master FX (TONE/ECHO/SPACE) │
│ (sc_dl/sc_dr + TONE fold) │                                        └──────────────┬──────────────┘
└─────────────┬─────────────┘                                                       ▼
              │   (Pre-Fader Ghost Key from Selected Key Track T1..T8) ──► [SIDECHAIN + Master Glue]
              └──────────────────────────────┬──────────────────────────────────────┘
                                             ▼
                    [Punch-In FX] ──► [1-Block Lookahead Limiter lim_block] ──► [DAC + 10-Ch USB Stems]
```

### 2.2 Complete FM-1 Keybed Matrix (`16 White + 11 Black = 27 Keys`)
- **In `SEQ GRID` Mode (`BK11 CHROMATIC = OFF`):**
  - **`W1..W16` (16 White Step Keys):** Steps `1..16` of current bar (`OCT- / OCT+` switches Bars 1–4 up to 64 steps).
    - Tap = toggle step trig; `Hold Step` = open inline P-Lock inspector (turn `K1..K4` on `SRC`, `ENV`, `LFO`, or `TRACKS` to P-lock; turn `ALGORITHM` to lock Sample/Variant; turn `PRESETS` to lock a Sound-Pool preset; press `OCT-` / `OCT+` while holding step to Copy / Paste step with all locks).
    - `Hold EDIT + W1..W16` = place/convert **Lock-Only Trig** (yellow-style winking trig: modulates filter/sends/LFO without retriggering amp!).
  - **`BK1..BK8` (Left 8 Black Keys = Digitakt `[TRK 1..8]` Row):**
    - **1st Tap:** Select track `T1..T8` (`W1..W16` and OLED dashboard switch immediately).
    - **2nd Tap (within 450 ms, or 1st tap when stopped / in `LIVE REC`):** Trigger/audition track at velocity `127` (records step into `LIVE REC` if armed).
    - **`Hold EDIT + BK1..BK8`:** Instant 1-handed **Track Mute / Unmute** from any `SEQ` page.
    - **`Hold REC + BK1..BK8`:** Clear track trigs in active pattern (re-tap while still holding `REC` to toggle-restore).
  - **`BK9` (`SOUND POOL / LOCK`):**
    - Tap = toggle Sound Pool overlay (`64` factory + user sounds); `Hold W_step + BK9` + turn `PRESETS`/`ALGORITHM` = audition & lock a Sound/Sample onto that single step; `Hold EDIT + W_step + BK9` = clear step's Sound Lock.
  - **`BK10` (`RETRIG` Beat-Roll Performance & Step Lock):**
    - **Live Roll:** `Hold BK10 + BK1..BK8` fires tempo-quantized retrig rolls (`1/16` default; turn `K1` while holding `BK10` to sweep `1/8, 1/12, 1/16, 1/24, 1/32, 1/48, 1/64` live, `K2` = velocity slope).
    - **Step Roll:** `Hold W_step + BK10` latches/edits step `retrig` lock (`K1 = RATE`, `K2 = COUNT 1..8`, `K3 = VEL CURVE`).
  - **`BK11` (`CHROMATIC` 27-Key Keyboard Toggle):**
    - Toggles full 27-key chromatic playing (`F3..G5`, shifted `±2` octaves by `OCT- / OCT+`, respecting `ARP | KEYS` scale snap when enabled; drums/samples pitch chromatically across 27 semitones or slice-map when `DT-SMP` is in `SLICE` algo).
    - In `CHROMATIC` mode: `LIVE REC` records pitched melodies/chords (up to 4 notes/step on poly machines), and `Hold W_step` (via `TRIG` cursor) + key sets exact step pitch/chord.

### 2.3 Silkscreen Panel Button & Encoder Map
| Control | `HOME` Behavior | `SEQ` Behavior | Hold / 2-Tap / Combo |
| :--- | :--- | :--- | :--- |
| **`HOME`** | Root dashboard (`SRC` `K1..K4`) | `0 ms` instant return to `HOME` (`D7`) | `Hold >= 700 ms` = All-Notes-Off Panic |
| **`SEQ`** | Enter `SEQ GRID` | Toggle `SEQ GRID` / return | `SEQ + ARP` = `EUCLID` generator; `Hold SEQ` on `PATTERNS` = build chain |
| **`SEL`** | Open `TRACKS` mixer (`Level/Pan/Echo/Space`) | Pure toggle `GRID <-> TRACKS` | On `TRACKS`: `W1..W8 + ALGO` changes track's Machine `M0..M8`; `W9..W16` = Solo |
| **`ENV`** | **`FLTR \| AMP` 2-Pill Page** (Tap 1 `FLTR`, Tap 2 `AMP`) | Opens `FLTR \| AMP` for active track (`Hold Step` P-locks Filter/Drive/Decay!) | `Hold EDIT + ENV` = reset track Filter/Amp to Machine default |
| **`LFO`** | **Track `LFO` Page** (`Wave/Speed/Depth/Dest`) | Opens active track's `LFO` (`Hold Step` P-locks LFO Depth/Speed!) | `LFO` tap 2 toggles `TRIG / FREE / ONE-SHOT` mode badge |
| **`FX`** | **`FX \| SIDECHAIN` 2-Pill Master Bus** | Same (away-page playhead LED stays active per `4b40b3c`) | `Hold EDIT + FX` = reset FX; `SAVE` hold commits `pat_mfx`; `OCT+` undoes FX save |
| **`ARP`** | **`ARP \| KEYS` 2-Pill** (Tap 1 `ARP`, Tap 2 `KEYS`) | Same | `Hold ARP >= 180 ms` in `SEQ` = momentary `FILL` |
| **`GLO`** | 5-Pill `SYS \| PLAY \| MIDI \| SET \| RST` | Same | Unchanged V07 5-pill layout |
| **`EDIT`** | Toggle pinned `HOME` macro strip | Tap `< 220 ms`: cycle `GRID -> TRIG -> COND -> GRID`; Hold `>= 220 ms`: peek `LEN / SPEED / SEQ SWG / PAT LEN` strip without page jump | `Hold EDIT + BK1..8` = Track Mute; `Hold EDIT + W1..16` = Lock-Only Trig |
| **`SAVE`** | Open `SONGS` (16 slots in V08 / 8+ slots w/ `song_dirty` guard) | Same | `Hold 3.0 s` on slot = Save Song; `1.0 s` confirm on dirty load |
| **`SELECT`** | **Active Track Volume** (`Zone-2` toast) | **Active Track Volume** (`TRIG`/`COND`: step cursor `S01..S64`) | Unified 1:1 with `TRACKS K1` (`4247137`) |
| **`ALGORITHM`** | Select Sample (`001..112`) or Machine Algo (`1..8`) | Same; **`Hold Step + ALGO` = Sample / Variant Lock** | Push/turn fast-scrolls sample categories on `DT-SMP` |
| **`PRESETS`** | **Switch active track `T1..T8`** (`Hold EDIT + PRESETS` = Swap Track Machine `M0..M8`) | **Switch active track `T1..T8`** (`Hold EDIT + PRESETS` = Swap Machine; `Hold Step + PRESETS` = Sound Lock; `SONGS`: safe no-op) | Unified Option A muscle memory everywhere; `BK9` opens Sound Pool browser (M2) |

---

## 3. Complete 9-Machine Specification & ADPCM Sample ROM

### 3.1 Unified Machine Vtable (`core/machine.h`)
All 9 machines plug into a single zero-overhead dispatch table (`NINST = 9`, `NALGO = 8`), preserving `Voice voices[14]` and `vt[i][32]` dual-core batching:

```c
typedef enum {
    MACH_DT_SMP = 0,   /* M0: Digitakt 4-bit IMA ADPCM + 16-bit SCW Sampler */
    MACH_BD_ANALOG,    /* M1: Dual-Slope 909/Syntakt Rumble & Punch Kick */
    MACH_SD_CLAP,      /* M2: Dual-Modal Snare / Rim / 4-Tap Handclap */
    MACH_HH_METAL,     /* M3: 6-Osc Schmitt Metallic / Wrapped 2-Op EFM Perc */
    MACH_BASS_303,     /* M4: 2x-OS PolyBLEP Acid Diode (18dB) / Moog Ladder (24dB) */
    MACH_FM_4OP,       /* M5: Digitone-Style 8-Algo 4-Operator FM */
    MACH_VA_POLY,      /* M6: Dual PolyBLEP Saw/PWM Poly + Stereo Dimension Chorus */
    MACH_DUB_CHORD,    /* M7: 1-Slot 4-Note Paraphonic Dub/House Chord Generator */
    MACH_WAVE_SCW,     /* M8: Linearly Interpolated 2D Wavetable + Pitch-Tapered Folder */
    MACH_COUNT         /* 9 */
} MachineId;
```

### 3.2 Per-Machine Parameter & DSP Table
| Machine | `ALGO` (`1..8`) Variants | `K1` | `K2` | `K3` | `K4` | `.c1_text` DSP Implementation Notes |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **`M0: DT-SMP`** | *(Selects Sample `001..085` or SCW `086..117`; categories: `BD, SD, CP, CH, OH, CYM, PERC, STAB, BREAK, SCW`)* | `TUNE` (`-24..+24 st`, 0-detent) | `START` (`0..95%` sample offset) | `LEN / LOOP` (`0..90%` decay gate, `91..100%` fwd loop; SCWs always loop) | `BIT / SRR` (`0%` clean Hermite/lerp; `1..100%` 12-bit + SRR decimation) | Core 0 prefetches `<= 44 B` ADPCM nibbles into `vj_tab[i].adpcm[44]` + rolling `(valprev, idx)` state before `c2_run()`. Sample 0 primes `srr_phase = 1.0f`. SCWs wrap via `pos_q16 -= (256u << 16)` (exact pitch!). |
| **`M1: BD-ANALOG`** | `909 PUNCH`, `808 LONG`, `RUMBLE`, `HARD TECH`, `PLASTIC`, `SUB SINE`, `KNOCK`, `GABBER` | `TUNE` (`28..110 Hz`) | `SWEEP` (`0..600 Hz` 2-stage snap+drop) | `CLICK` (impulse + BP noise transient) | `DECAY / SUB` (`30 ms..1.4 s` + sub tail) | `exp2fx` decay coeffs computed once on trigger/knob change. Phase-continuous sine/tri + post-osc asymmetric sub shaper. `V_PROTECT` priority. |
| **`M2: SD-CLAP`** | `909 SNARE`, `808 SNARE`, `TIGHT RIM`, `909 CLAP`, `808 CLAP`, `FAT CRACK`, ` electro`, `BRUSH` | `TUNE` (`90..480 Hz`) | `SNAP / CLAP` (`<50%` wire snap, `>=50%` 4-burst 11 ms clap) | `NOISE / BP` (`400 Hz..4.5 kHz` crack BP) | `DECAY` (`25..900 ms`) | 2 coupled bridged-T/sine modes + LFSR white noise shaped by multi-tap retriggering burst envelope (`dt` counter, zero `expf`). `V_PROTECT` priority. |
| **`M3: HH-METAL`** | `808 HAT`, `606 METAL`, `909ISH`, `COWBELL`, `CYMBAL`, `EFM BELL`, `EFM CLANG`, `SHAKER` | `TUNE` (`160..2400 Hz`) | `RATIO / TONE` (inharmonic spread / FM ratio) | `FM / GRIT` (cross-mod / XOR ring) | `DECAY` (`12 ms` tight CH .. `1.1 s` OH/Ride) | 6-square metallic bank (`ALGO 0..4`) or 2-Op feedback FM (`ALGO 5..7`) using `sin_turns(p)` (auto-wraps negatives & `>=1.0`, impossible to diverge) + 2-pole HPF. |
| **`M4: BASS-303`** | `303 SAW`, `303 SQR`, `303 SUB`, `303 HOLLOW`, `MOOG SAW`, `MOOG DUAL`, `MOOG SUB`, `REESE MONO` | `WAVE / PW` (Saw/Pulse/Sub blend) | `CUTOFF` (base Hz, sums w/ track `FLTR`) | `RESO / ACID` (up to self-osc w/ bass comp) | `ENV MOD / ACC` (303 diode decay + Accent capacitor boost) | **2x oversampled** PolyBLEP + 4-pole ZDF TPT ladder (`ALGO 0..3`: 18 dB diode nonlinear feedback; `ALGO 4..7`: 24 dB Moog transistor). Constant-time `60 ms` legato Slide. `V_PROTECT` priority. |
| **`M5: FM-4OP`** | `STACK 4`, `2x2 E.PIANO`, `BELL PLUCK`, `3-MOD BRASS`, `DX BASS`, `ORGAN 4`, `GLASS PAD`, `FEEDBACK` | `RATIOS` (`32` musical ratio tuples in `.rodata`) | `TIMBRE A` (Mod 1/2 index + vel scale) | `HARM B + FB` (Mod 3 index + Op4 feedback) | `MOD DECAY` (operator index decay speed) | 4 phase accumulators in `Voice.ph[0..3]`, `sin_turns()`, internal mod envelopes in `Voice.s[]`, feeds track ZDF SVF + Drive. |
| **`M6: VA-POLY`** | `JUNO SAW`, `PWM PAD`, `SUPER DETUNE`, `PROPHET 5TH`, `SYNC LEAD`, `POLY BRASS`, `WARM STR`, `BELL SAW` | `SHAPE / PWM` (Saw + PWM width, LFO-able) | `DETUNE` (`0..45 ct` dual/unison spread) | `SUB / NOISE` (`-1 oct` sqr sub + air noise) | `CHORUS` (off -> Juno I -> Juno II -> Wide) | Dual PolyBLEP per voice; per-track stereo BBD chorus runs once per `CTRL = 32` block on the track's summed stereo bus (`512`-sample `int16_t` delay in `.bss` = `1 KB`). |
| **`M7: DUB-CHORD`** | `MINOR 7`, `MIN 9 DUB`, `MAJ 7 HOUSE`, `DOM 7`, `SUS4 TECH`, `FIFTH RAVE`, `ORGAN STAB`, `DARK CLUSTER` | `VOICING / INV` (smoothly walks inversions & extensions) | `WAVE` (PolyBLEP Saw $\leftrightarrow$ 2-Op Dub Organ) | `DETUNE` (tight stab $\leftrightarrow$ lush rave drift) | `LP-BP MORPH` (deep dub sub-chord $\leftrightarrow$ resonant mid-stab) | **1 `Voice` slot = 4 chord notes!** `const int8_t CHORD_TAB[8][8][4]` (`256 B` XIP `.rodata`), 4 PolyBLEP/FM phases in `ph[0..3]` -> internal morphing Cytomic SVF -> track sends. |
| **`M8: WAVE-SCW`** | `BASIC->HARSH`, `FORMANT`, `PPG DIGITAL`, `ORGAN->BELL`, `ACID MORPH`, `PWM TABLE`, `METALLIC`, `SCW BANK` | `POSITION` (`0..15` smooth frame scan) | `FOLD` (West-Coast sine/Lockhart folder) | `WARP` (phase distortion / asymmetry) | `SUB` (`-1 oct` sine/tri foundation) | `16 x 128` `int8_t` bandlimited tables (`2 KB` XIP `.rodata`) + 32 `int16_t` SCWs; 2D linear interpolation (table frame + sample phase) + `fold *= clampf((108.0f - pitch) * (1.0f/36.0f), 0.15f, 1.0f)` anti-alias taper. |

### 3.3 `tools/pack_adpcm_rom.py` Specification (Replaces Broken `pack_drums.py`)
- **Encoding:** Standard IMA DVI 4-bit ADPCM (`2` samples per byte, `step_table[89]` in `.c1_text` = `178 B`).
  - One-shot drums (`bd_*`, `sd_*`, `cp_*`, `ch_*`, `oh_*`, `cym_*`, `perc_*`, `stab_*`, `brk_*`): resampled via windowed-sinc (`kaiser`) to `22,059 Hz` (`29,412 Hz` for bright hats/cymbals `ch_*`/`oh_*`/`cym_*` via per-entry `base_inc_q16`!), peak-normalized to `-0.3 dBFS`, silence-trimmed with a 3 ms declick cosine tail.
  - Single-Cycle Waveforms (`scw_*`, `32` waveforms): resampled/bandlimited via FFT brickwall (harmonics capped `<= 64` so fundamental up to `340 Hz` has zero Nyquist foldover) to **exact `256` `int16_t` samples (`512 B` each = `16,384 B` total)** for zero-ADPCM-state random-access looping and `WAVE-SCW` reuse.
- **Automated Build-Time Self-Test (Inside `pack_adpcm_rom.py`):**
  1. Decodes every packed ADPCM asset back to float and asserts **`SNR >= 32 dB`**, **tail DC offset `< 0.002f`**, and **zero polarity inversion** (`corr(orig, decoded) > 0.995`).
  2. Fails build cleanly if `SMP_COUNT == 0` or `total_bytes > args.max_kb * 1024` (default `176 KB` combined ADPCM + SCW ceiling).
  3. Emits `const char name[12]` (fixed inline array, **never** `const char *`, guaranteeing 100% XIP `.rodata` placement).

---

## 4. Unified 14-Voice Allocator, `Song v12` Sparse Lock Pool & Master Bus

### 4.1 Unified 14-Voice Pool (`NVOICE = 14`) & Core 2 LPT Cost Weights
- **Single Pool `voices[0..13]`:** Eliminates rigid `NSYN`/`NDRM` walls so any `T1..T8` machine mix utilizes all 14 voices.
- **Track Voice Modes:**
  - `VMODE_MONO` (default on `M0..M3`) & `VMODE_MONO_LEGATO` (default on `M4`): Track owns at most 1 active slot; retriggering captures `v->last` into `v->tail` (`v->declick = 1`, ~1.5 ms exponential decay, **0 extra voices, 0 clicks**). Thus Sound-Locking `CH` and `OH` on `T3` naturally chokes `OH` when `CH` hits!
  - `VMODE_CHORD1` (`M7: DUB-CHORD`): Paraphonic 4-note chord in **1 slot**.
  - `VMODE_POLY` (default on `M5, M6, M8`; optional on `M0` SCWs): Shares remaining slots up to `vcap`.
- **Optional Track Choke Group:** Per-pattern bit `choke_34` (default `ON` when `T3` & `T4` are drum/sample machines): triggering `T3` fast-releases `T4` (`stage = 4`, 3 ms decay).
- **Deterministic Steal Priority (`alloc_voice`):**
  1. `MONO` / `CHORD1` track's existing slot (or `POLY` same track + same MIDI note) $\to$ in-place `v->declick`.
  2. Free slot (`stage == 0`) below `vcap`.
  3. Quietest releasing voice (`stage == 4`, minimum `v->env`, ignoring `V_PROTECT` active attacks).
  4. Oldest voice on the **same track** (`(v->trk & 7) == trk`).
  5. Oldest unprotected voice globally (`!(v->flags & V_PROTECT)` — `BD-ANALOG`, `SD-CLAP`, and `BASS-303` active gates are protected so pad chords never drop kicks, snares, or bass!).
- **Dual-Core `cpu2 = true` LPT Weights (`MACHINE_COST[9]`):**
  `{ 4 /*DT-SMP*/, 4 /*BD*/, 5 /*SD-CLAP*/, 6 /*HH-METAL*/, 9 /*BASS-303*/, 8 /*FM-4OP*/, 7 /*VA-POLY*/, 7 /*DUB-CHORD*/, 6 /*WAVE-SCW*/ }` — sorted descending into `w2 < w0` greedy LPT (`core/synth.c:1886`) for balanced 50/50 Core 0 / Core 2 completion before `c2_wait()`.

### 4.2 `Song v12` & `State v12` Schema (`core/seq.h`, `core/internal.h`)
```c
#define SEQ_MAX_LOCKS 128u   /* 128 rich Digitakt step locks per pattern (1,536 B/pat) */

typedef struct {
    uint8_t sound_slot;      /* 0xFF = unlocked; 0..127 = Sample ID (M0) or Sound Pool Preset (0x80 | id) */
    uint8_t src[4];          /* 0xFF = unlocked; 0..100 = Machine SRC K1..K4 */
    uint8_t cutoff;          /* 0xFF = unlocked; 0..100 = Track SVF Cutoff */
    uint8_t reso;            /* 0xFF = unlocked; 0..100 = Track SVF Resonance */
    uint8_t drive;           /* 0xFF = unlocked; 0..100 = Track Overdrive */
    uint8_t decay;           /* 0xFF = unlocked; 0..100 = Amp/Env Decay */
    uint8_t send_ec;         /* 0xFF = unlocked; 0..100 = Echo Send throw */
    uint8_t send_rv;         /* 0xFF = unlocked; 0..100 = Space Reverb Send throw */
    uint8_t retrig;          /* 0 = off; bits 0..2 rate (1/8..1/64), bits 3..5 count (1..8), bits 6..7 vel slope */
} SeqLockEntry;              /* 12 bytes exact */
```
- **Compile-Time Flash Slot Proof:** Keep `_Static_assert` / `a_song_part_fits_the_buffer` (`app/app.c:244`) verifying serialized `SeqPat` + `SeqLockEntry[128]` fits strictly within `PLAT_STORE_MAX`.
- **Backwards-Compatible Migration (`v4..v11 -> v12`):** `h1_state_load()` and `seq_song_load()` upgrade pre-V08 saves without crashing or corrupting flash (`BONK -> BD-ANALOG/DT-SMP`, `TILT -> HH-METAL`, `LAVA/INK -> BASS-303`, `COZY/ORBIT -> VA-POLY`, `KNOT/TURBO -> FM-4OP`, `HAUNT/TIDE -> DUB-CHORD`, `TWANG/KOI/PIP/URCHIN -> WAVE-SCW`).

### 4.3 Master Bus `FX | SIDECHAIN` Upgrade (Zero Double-Limiting)
- Retains V07's split dry-drum bus (`sc_dl`/`sc_dr` for any track with `trk_drum_bus = 1`, defaulting `ON` for `M0..M3` and `OFF` for `M4..M8`), parallel click-free `TONE` (`fx_tone_apply` + `fx_tone_fold`), and `W1/W2` 180 Hz 2-pole HPF drum-to-FX feed (`sc_tap`).
- **Two surgical V08 upgrades inside `core/synth.c` & `core/fx.c`:**
  1. **Pitch-Independent Track Ghost Keying:** Remove the legacy `(v->note % 12) == 0` filter (`core/synth.c:2166`) so any note/sample fired on the chosen `sc.src` track (`T1..T8`, even when track mixer volume is `0%`!) feeds the pre-fader `sck[CTRL]` sidechain detector.
  2. **Master Analog Glue / Drive (`SIDECHAIN K4`):** Gentle stereo-linked `fast_tanh` saturation (`drive 0..100%` with `1 / (1 + 0.45 * d)` makeup trim) applied after dry-drum re-sum and **before** `lim_block()` (`LIM_T = 0.7f` 1-block lookahead brickwall limiter), giving Digitakt/Heat master glue without clipping or double-limiting.

---

## 5. `240x240` Monochrome Elektron OLED Dashboard (`core/ui.c`, `core/ui_seq.c`)

Designed strictly for 1-bit/8-bit single-ink monochrome (`pal[0] == 0x0000`), `< 1.8 ms` CPU draw time per frame:

- **Zone 1 (`y = 0..24`, Top Pill Header):**
  - `HOME` / `GRID`: `[T1 BD-ANLG]   126.0   PAT A1` (inverts pill when `CHROMATIC` or `LIVE REC` active).
  - Sub-pages: Spacious 2-pill `FLTR | AMP`, `FX | SIDECHAIN`, `ARP | KEYS`, or 5-pill `SYS | PLAY | MIDI | SET | RST`.
- **Zone 2 (`y = 25..44`, Toast & 8-Track Telemetry Bar):**
  - Idle: 8 crisp mini track boxes `1 2 3 4 5 6 7 8` (filled = firing flash, outline = active, dim dot = muted, right-edge mini bar = Sidechain GR meter).
  - Active turn/action: Full-width high-contrast Zone-2 value toast (`T3 DT-SMP VOL 84%`, `LOCK S05: 909 OH`, `RETRIG 1/32 x4 DN`).
- **Zone 3 (`y = 45..182`, Context-Adaptive Elektron Center Canvas):**
  - **`SRC` on `DT-SMP` (`M0`):** Precomputed 120-column PCM peak waveform silhouette + draggable `START`, `LEN`, and `LOOP` vertical brackets + live playhead tick.
  - **`SRC` on `M1..M8`:** 128-sample live decimated `scope` trace on upper half + machine glyph (FM 4-op routing diagram on `FM-4OP`, 4-note chord interval bars on `DUB-CHORD`, 3D frame stack on `WAVE-SCW`, pitch-sweep curve on `BD-ANALOG`) on lower half.
  - **`FLTR | AMP` (`ENV`):** Live plotted ZDF SVF frequency-response curve (cutoff peak + reso Q + LP/BP/HP slope) beside graphic Attack/Hold/Decay envelope.
  - **`LFO`:** Live animated waveform + destination badge + bipolar depth bar.
- **Zone 4 (`y = 183..239`, 4-Encoder Elektron Strip):**
  - Four `58 px` cells (`K1..K4`) with silkscreen-clean 3–7 char uppercase labels, numeric readout, progress arc/bar, and **inverted pill label** whenever the held step carries a P-lock on that parameter.

---

## 6. Verified AC7911B Resource & Timing Budgets

| Metric | Hard Limit | `69ef0ea` V07 | V08 Target | Headroom / Proof |
| :--- | :--- | :--- | :--- | :--- |
| **Packed Free SRAM** | `>= 8,192 B` | `~15 KB` | **`~42 KB`** | `+32 KB` (`ks_line`) `+1 KB` (`smp_mu_ram`) `-6 KB` (`Song v12` Lock Pool + Track SVF/LFO/Chorus/ADPCM); **10-ch USB stems kept!** |
| **`.c1_text` RAM Code** | `< ~26 KB` | `~26 KB` (ceiling) | **`~21 KB`** | Retires 10 legacy `.c1_text` engines; 9 machines share 1 `.c1_text` SVF/PolyBLEP/ADPCM toolkit. |
| **Inner Flash (`h1.bin`)** | `< 556,988 B` | `450,960 B` | **`~514 KB`** | `-81.7 KB` (TWANG) `-52 KB` (14 engines/draws) `-8 KB` (`-Os` UI) `+160 KB` (ADPCM) `+16 KB` (32 SCWs) `+28 KB` (9 machines + UI + 64 presets) = **`~42 KB` spare**. |
| **Audio DMA Half (`256f`)** | `< 5,802 us` (`<95%` peak) | `~55–72%` | **`< 75%` peak** | 50/50 Core 0 + Core 2 LPT in zero-wait `.c1_text` + Core-0 ADPCM prefetch (zero Core-2 XIP stalls). |
| **UI Frame Draw** | `< 16.7 ms` (60 fps) | `3–9 ms` | **`< 2.0 ms`** | Lightweight vector OLED dashboard replaces heavy per-pixel legacy canvas shaders (`urchin`/`koi`/`cozy`). |

---

## 7. Execution Plan: 4 Always-Playable Vertical Milestones (`rebuild/v08-digitakt`)

Every milestone MUST end with: (1) `./build.sh` clean AC7911B `.fwsc` + logged Flash/SRAM/`.c1_text` exact byte counts, (2) `sh tests/run_gates_v08.sh` + `cores` (1c/2c bit-exact) + ASan/UBSan `h1fuzz` 100% green, (3) `core/gfx.c` `240x240` monochrome PNG visual proof bundle, and (4) in-place updated `TEST_SHEET_V08.html` (`jsc`-validated).

### Milestone 1 (`M1`) — Branch Cut, 8-Track Universal Core, `DT-SMP` ADPCM/SCW Engine & `[TRK 1–8]` UX
- **M1.1 (Build & Clean Teardown):** Cut `rebuild/v08-digitakt` from `69ef0ea`. Add `os = ["../core/ui*.c", "../core/gfx.c"]` in `app/fm1.toml` (keep `usb_audio_channels = 10`). Remove `core/inst_*.c` (14 legacy files), `ks_line` (`32 KB`), `smp_mu_ram` (`1 KB`), `TWANG` `smp_data.c`, and vestigial `Voice.lay`/`lay_fx_on`/`build_dummy`. Guard `ui_seq.c:3051` bounded loop. Add `State v12` / `Song v12` load migration (`v4..v11 -> v12`) and `tests/run_gates_v08.sh`.
- **M1.2 (ADPCM + SCW Factory ROM & `M0: DT-SMP`):** Build `tools/pack_adpcm_rom.py` with built-in SNR/DC/polarity assertions; pack initial `~160 KB` 4-bit IMA ADPCM factory drum/stab bank + `32` bandlimited 256-sample `int16_t` SCWs. Implement Core-0 ADPCM prefetch (`<= 44 B` into `vj_tab[i]`) + `.c1_text` `M0: DT-SMP` renderer + unified per-track `FLTR | AMP` (`ENV` 2-pill) & `LFO` channel strip.
- **M1.3 (Digitakt Keybed & OLED Dashboard):** Wire `BK1..BK8` `[TRK 1..8]` select/audition/mute (`Hold EDIT + BK`)/clear (`Hold REC + BK`)/4-tier LED ladder, `BK11` 27-key `CHROMATIC` toggle, additive playhead LED, and `240x240` Elektron OLED Waveform/Filter/LFO Dashboard (`core/gfx.c` PNG proofs).
- **M1 Hardware Gate:** Flash `h1.fwsc` — FM-1 is already a fully playable **8-track Digitakt PCM + SCW Sampler**!

### Milestone 2 (`M2`) — Drum Synth Machines (`BD-ANALOG`, `SD-CLAP`, `HH-METAL`), Sound Locks & Retrig Rolls
- **M2.1 (3 Drum Synth Machines):** Land `.c1_text` `M1: BD-ANALOG`, `M2: SD-CLAP` (with 4-tap 11 ms clap generator), and `M3: HH-METAL` (6-osc schmitt matrix + phase-wrapped 2-Op EFM) using strictly `H1_INL` `mathx.h`/`dsp.h`.
- **M2.2 (`Song v12` Sparse Digitakt Lock Pool & Retrig):** Land `SeqLockEntry[128]` per pattern: **`BK9` / `Hold Step + ALGO/PRESETS` Sound & Sample Locks**, Filter/Drive/Decay/Send P-locks, Lock-Only Trigs (`Hold EDIT + W1..16`), **`BK10` live & step-locked Retrig Rolls (`1/8..1/64` + velocity curves)**, Microtiming, and `T3 <-> T4` Choke Group.
- **M2 Hardware Gate:** Flash & verify 1-track `CH + OH` Sound-Lock natural choking, live `1/32` snare rolls, and rumble kicks on FM-1.

### Milestone 3 (`M3`) — 5 Melodic Synth Machines (`BASS-303`, `FM-4OP`, `VA-POLY`, `DUB-CHORD`, `WAVE-SCW`) & LPT Tuning
- **M3.1 (`BASS-303` & `DUB-CHORD`):** Land 2x-oversampled `M4: BASS-303` (18 dB diode / 24 dB Moog ladder + 60 ms constant-time legato Slide + 303 Accent) and 1-slot 4-note paraphonic `M7: DUB-CHORD`.
- **M3.2 (`FM-4OP`, `VA-POLY` & `WAVE-SCW`):** Land 8-algo Digitone-style `M5: FM-4OP`, `M6: VA-POLY` (with stereo Juno Dimension chorus), and 2D-interpolated pitch-tapered `M8: WAVE-SCW`.
- **M3.3 (14-Voice Protection & Dual-Core Calibration):** Enable `V_PROTECT` priority on Kick/Snare/303, verify 1-core vs 2-core bit-exactness (`tests/cores.c`), and tune `MACHINE_COST[9]` against physical FM-1 `PERF` HUD (`A max < 75%`, `O = 0` overruns on an 8-track dense acid/dub/techno stress jam).

### Milestone 4 (`M4`) — Master Glue/Sidechain Upgrade, 64 Factory Sounds, Demo Patterns & Release Sign-Off
- **M4.1 (Master Bus Glue & Universal Keying):** Upgrade `FX | SIDECHAIN` (`core/fx.c`, `core/synth.c`) with pitch-independent `T1..T8` pre-fader ghost-trigger keying + `K4` Master Analog Glue/Drive feeding `lim_block()` (`W1/W2` 180 Hz HPF split drum bus intact).
- **M4.2 (64 Sound-Pool Presets & 4 Showcase Patterns):** Ship 64 curated Track Sounds across `M0..M8` + 4 factory patterns (`A1: Berlin Rumble Techno`, `A2: 303 Acid & Breaks`, `A3: Dub Chord Echoes`, `A4: Electro FM`).
- **M4.3 (Full Audit & Hardware Sheet):** Run 8-seed ASan/UBSan `h1fuzz`, complete `run_gates_v08.sh`, `core/gfx.c` PNG gallery, `TEST_SHEET_V08.html` (`jsc`-checked + opened in Firefox), and refresh `docs/rebuild/QUICK_CARD.md` using strictly FM-1 silkscreen legends.
