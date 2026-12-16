# Subagent 8 audit: PIP, LAVA, KNOT, INK, TURBO (stock 144e131 vs broken ffdc4a2)

**How I measured.** The harness is `/tmp/fm1_audit/s8/h.c`, built once against each tree's `core/*.c` with clang -O2, where `SMALL`/`APART` = minsize is active (internal.h:197). Raw output is in `stock.txt` and `broken.txt` in the same folder.

- **Voice under test:** each instrument's `block`/`note`/`render`/`post` drives one voice directly, 1 s long, 32-sample control blocks (CTRL, internal.h:14).
- **Knobs:** each algorithm's default knobs (`st.knob`).
- **Pitch:** NSDF over 0.5–0.9 s. A reading near ±1200 c means the fundamental is an octave off.
- **Brightness (HF):** the share of energy above 10 kHz, from an 8k-point FFT.
- **v100:** velocity 100 with the engine's velocity low-pass (synth.c:259-261) but **without** the vamp gain.
- **CPU:** ns per 32-sample voice block on the host (an M-series Mac).
- **Stack:** clang `-fstack-usage` on the host (arm64). Device numbers are **[HYPOTHESIS]**.
- **Levels:** dB drift = (rms + 20·log10 algo_gain) broken minus stock, same slot (synth.c:24-41 vs stock synth.c:23-40). `def.gain` is the same in both trees for all five.

**What I did not measure:**
- A full-engine sequencer render. Section C comes from the code plus the v100 render.
- Release and voice-steal clicks. Anything said about them below is a [HYPOTHESIS].

## Cross-cutting findings (all five instruments)

| ID | Pri | Finding | Evidence |
|---|---|---|---|
| X1 | **P1** | **Mod-envelope routed to a knob causes a two-core data race and lets one voice's knobs leak into the next.** `voice_block_job` calls `def->block(&vb)` per voice. That call rewrites the instrument's global knob struct (PIP `B`, LAVA `V`, KNOT `N` including `kd[]`, INK `I`, TURBO `T`). `voices_job` runs on core 2 while core 1 renders other voices that read the same struct. Voices without the mod-env, rendered later, read the modified struct (wrong knobs). tests/cores.c only proves the two cores match when this path is not used. | synth.c:1678-1683, 1692-1697; inst_pip.c:13-16, 22-34; inst_lava.c:20-37; inst_knot.c:39-58; inst_ink.c:15-28; inst_turbo.c:15-35 |
| X2 | P2 | **The algorithm gain table was not re-measured after the algorithms were replaced.** Only slot 8 is new. Slots 0-7 keep gains measured on the stock algorithms, which are now different sounds. TURBO[4] changed 1.585→1.059 (−3.5 dB) and INK[3] 1.000→0.944 (−0.5 dB). | synth.c:29-36 vs stock synth.c:28-36 |
| X3 | P2 | **Sequencer vs live velocity.** The sequencer's default velocity is 100 (seq.c:480). That gives vamp = 0.658 (−3.6 dB) plus a ~5.8 kHz low-pass (synth.c:259-261). Measured brightness above 10 kHz drops by 11–14 dB on every algorithm. FM algorithms also lose index through `VEL_FM` (internal.h:117). | measured "v100 dhf" column |
| X4 | P2 | **Track level scaling.** Lock/automation levels are squared (seq.c:2062), but the track's own level is applied linearly in render (synth.c:2083). A lock of 50 = −12 dB; track level 50 = −6 dB. At the default of 100 both are 1.0, so there is no default drift. | code |
| X5 | P2 | **Picture draw cost blew up (2–20×).** Measured below in section D. A 16.7 ms frame on a device roughly 20–50× slower than the host would not fit for LAVA and KNOT. **[HYPOTHESIS]** on the device speed. | harness DRAW lines |
| X6 | P3 | **Easter-egg triggers are too easy.** Per `Vis.hand` (internal.h:239), arpeggiator notes count as "hand" notes, so a 16th-note arp fires the KNOT and INK eggs at every cooldown. | inst_knot.c:441-460; inst_ink.c:323-334 |
| X7 | — | No full-screen invert or flash in any of the five. gfx.h:13 has only the MAX/ADD/PAINT blend modes, and no full-frame `g_rect` exists in these files (grep). | grep |

---

## PIP (broken index 5)

**A. Math**

| Check | Result |
|---|---|
| Aliasing | **FAIL** on OPL2 FM: 4-bit output quantizer (15 levels) plus non-bandlimited feedback FM (inst_pip.c:142). **38% of energy is above 10 kHz (−4.2 dB) vs −24.2 dB for stock WAVE** in that slot. algo_gain 1.585 (synth.c:30) adds about +4 dB on top. This is the reported "~10 kHz noise floor". |
| | **FAIL** on HYPER: sample-and-hold at a non-integer 2.2-sample rate plus a 12-level quantizer (inst_pip.c:183-193). HF −9.6 dB. |
| | C64 SYNC hard-syncs without BLEP (inst_pip.c:122-128): HF −54 dB, acceptable. |
| | Pulse, PWM and arp use `pulse_bl` and pass. |
| Filter | Pass. SID SVF cutoff clamped to 220–9500 Hz (inst_pip.c:111). |
| Feedback | Pass. Feedback 0.32·sin, bounded. |
| DC | LFSR −0.061 (same in stock); C64 −0.051 (new). |
| NaN/Inf | 0 |
| CPU | Average 224 vs 111 ns/blk (2.0×). OPL2 557 vs 108 (5.2×). |
| Stack | `pip_render` 64 B: fine against the 2,816 B core-2 stack. `pip_draw` 1,552 B (stock 544); this is the draw core **[HYPOTHESIS]**. |

**B. Function**
- **Knobs:**
  - K1 is overloaded. It sets duty, chord index, sync ratio, FM ratio (`ri`), detune, S&H rate and quantizer depth, all on one knob (inst_pip.c:25,32,104,133,170,183-187). The FM ratio jumps in 6 steps.
  - K2 WOBBLE, K3 ZAP and K4 CRUNCH (post, default 0 = off) are wired correctly.

| Algorithm | Pitch error 48/60/72 (cents) | Note |
|---|---|---|
| 8BIT PULSE | 0 / −0.3 / +0.5 | |
| 4BIT SUB | −1200 at all three | intended −12 st (inst_pip.c:63) |
| CHIP PWM | −5.7 / +4.0 / −2.2 | |
| CHIP ARP | arpeggio; NSDF does not apply | |
| C64 SYNC | −1.3 / −0.8 / −0.4 | |
| OPL2 FM | −1197 / −3.2 / +5.2 | the reading at 48 is an octave-off measurement |
| RAVE CHIP | reads −1200 because of the stacked fifth | ratio 1.4983 = −3.4 c |
| **HYPER CHIP** | **+28 / +26 / +36** | cause **[HYPOTHESIS]**: S&H/quantizer phase bias |

- **Velocity:** OPL2 is −3.8 dB extra at velocity 100 through `VEL_FM`.
- **Shared state:** `pwm_ph` advances inside `block` (inst_pip.c:32) and is also exposed to X1.

**C. Live vs sequencer:** −3.6 dB (vamp) and −11 to −14 dB above 10 kHz. OPL2 totals −7.4 dB. No pitch delta in code **[HYPOTHESIS]**.

**D. Screen**
- Draw 186.8 µs vs 31.3 µs (6.0×); max 245 µs.
- Egg "bork": 8 rising hand notes, each under 0.5 s apart (inst_pip.c:357-384). Plays a sound (`eng_cue(CUE_PIP)`), flashes the eyes (`zflash`). Rare.

**E. Stock mapping**

| Slot | Stock → broken | Drift (dB) |
|---|---|---|
| 0 | PULSE → 8BIT PULSE (same) | 0 |
| 1 | STAIRS → 4BIT SUB | −1.9 |
| 2 | PWM → CHIP PWM | 0 |
| 3 | TRIAD → CHIP ARP | 0 |
| 4 | LEAP → C64 SYNC | −3.5 (LEAP LOST) |
| 5 | WAVE → OPL2 FM | +1.6 (WAVE LOST) |
| 6 | NOISE → LFSR NOISE | 0 |
| 7 | DUO → RAVE CHIP | −2.8 (DUO LOST) |
| 8 | — → HYPER CHIP | new |

**F. Defects and verdict**
- **P1:** OPL2 quantizer noise plus gain 1.585 (inst_pip.c:142, synth.c:30).
- **P1:** X1.
- **P2:** HYPER aliasing and +30 c pitch error (inst_pip.c:183-193).
- **P2:** stale algo_gain for slots 1, 4, 5, 7.
- **P3:** K1 overload.
- **P3:** draw 6×.
- **Verdict: SALVAGE.** Add a band-limit or lowpass before the OPL2 quantizer and re-measure the gains. Restore LEAP, WAVE and DUO as options.
- **Fit:** chip timbres are niche for house and techno; 4BIT SUB fits hip-hop.

---

## LAVA (index 9)

**A. Math**

| Check | Result |
|---|---|
| Aliasing | Pass on most algorithms: folded `saw_bl` outputs are HF −51 to −118 dB. SHRED −38.6 dB is the same as stock. |
| Filter | Pass, no NaN. |
| Gain | Peak 2.20 on WOBBLE SUB (stock 1.55): hot. |
| DC | ≤0.003 |
| CPU | 492 vs 441 ns (+12%). WOBBLE SUB 646 vs 451. |
| Stack | `lava_render` 144 B (stock 96): fine. Draw 816 B + 720 B nested. |
| Other | `V.algo` is not clamped (inst_lava.c:28); low risk. |

**B. Function**
- Knobs: FOLD, HEAT (cutoff), LEAN, SUB all used (inst_lava.c:29-32). LEAN is also the WOBBLE rate switch (> 0.5 = 1/4 note, inst_lava.c:33): a hidden dual function.
- Pitch: sub-octave algorithms read −1200 ±2 c (by design, same as stock). SHRED reads +719/+582: fold harmonics dominate, same as stock. **HOOVER 666 reads +26 c at 72.** HOLLOW and WOBBLE cannot be measured (unstable pitch).
- Shared state: `wob_ph`/`pwm_ph` in `block`; X1.

**C. Live vs sequencer:** −3.6 dB, −11 dB above 10 kHz. MOLTEN, HOLLOW and REED change little (already dark).

**D. Screen**
- **1,501 µs vs 96.5 µs (15.6×)**; max 1,759 µs.
- Egg: 6 notes at or below C4 (or octave leaps) within 1.5 s, gaps under 0.55 s, cooldown 6 s (inst_lava.c:500-522). **Fires easily during normal bass playing.**

**E. Stock mapping:** all 9 slots are renamed equivalents (MOLTEN→MOLTEN SUB … QUAKE→WOBBLE SUB, HOOVER→HOOVER 666).

| Slot | Drift (dB) |
|---|---|
| 1 FOLD ACID | −1.0 |
| 3 BASS GROWL | −0.4 |
| 4 BUZZ REED | +1.7 |
| 7 WOBBLE SUB | −1.7 |
| 8 HOOVER 666 | +0.5 |
| others | 0 |

QUAKE's character has gone to a synced wobble; QUAKE itself is LOST.

**F. Defects and verdict**
- **P1:** draw cost 15.6×.
- **P1:** X1.
- **P2:** WOBBLE peak 2.2.
- **P2:** egg is too easy.
- **P3:** HOOVER detune.
- **Verdict: KEEP the DSP, REWRITE the picture.**
- **Fit:** strong for techno and hip-hop bass.

---

## KNOT (index 10)

**A. Math**
- Additive sines with HF ≤ −74 dB: pass. Decays are one-pole (`onepole_k`): stable. No NaN. DC 0.001.
- CPU 460 vs 482 ns (−5%). New 666 ANVIL costs 752.
- Stack: `knot_render` 160 B, `knot_block` 80 B (stock 64/0): fine.

**B. Function**
- Knobs:
  - BLOOM, TWIST and WARP go to `N` (inst_knot.c:52-54).
  - **RING (K2) is decay only** (`tau`, inst_knot.c:48). It matches its name loosely.
- The table has 9 rows, so ANVIL indexes safely.

| Algorithm | Pitch error 48/60/72 (cents) | Note |
|---|---|---|
| WIRE PLUCK | 0 | |
| CRYPT BELL | +0.5 / +3.7 / +2.2 | |
| THROAT VOX | 0.1–0.3 | |
| RAVE ORGAN | **+4.6** | stock ORGAN +1.8 |
| IRON GONG | −1194 | inharmonic, same as stock |
| HEX BRASS | +2.5 | |
| SPECTRAL | −1193 | stretched partials 2.008/3.019 (inst_knot.c:33) |
| VOID SINE | −1200 | 0.5 ratio, by design |
| 666 ANVIL | −1257 | √2 partial, by design |

- Possible retrigger click: `knot_note` sets the partial levels `s[0..5]` to 1 even while the voice is sounding (inst_knot.c:66-68). **[HYPOTHESIS]** that this makes a step on steal; the engine's declick may hide it.

**C. Live vs sequencer:** −3.6 dB; −13.5 dB above 10 kHz.

**D. Screen**
- **1,695.6 µs vs 82.5 µs (20.6×)**; max 2,707 µs. Worst of my set.
- Egg: 5 hand notes in 1.5 s with ≥3 distinct pitches, cooldown 4 s (inst_knot.c:433-460). **Fires on any arpeggio.**

**E. Stock mapping**

| Slot | Stock → broken | Drift (dB) |
|---|---|---|
| 0 | PURE → WIRE PLUCK | −0.9 (PURE LOST) |
| 1 | BELL → CRYPT BELL | 0 |
| 2 | GLASS → THROAT VOX | **+4.3** (GLASS LOST; stock was −18.6 c) |
| 3 | ORGAN → RAVE ORGAN | 0 |
| 4 | GONG → IRON GONG | 0 |
| 5 | BOX → HEX BRASS | +1.6 (BOX LOST) |
| 6 | CHIME → SPECTRAL | **+4.0** (CHIME LOST) |
| 7 | VOID → VOID SINE | 0 |
| 8 | — → 666 ANVIL | new |

**F. Defects and verdict**
- **P1:** draw 20.6×.
- **P1:** X1.
- **P2:** stale gains on slots 2 and 6 (+4 dB).
- **P2:** egg on any arpeggio.
- **P3:** RAVE ORGAN +4.6 c.
- **Verdict: KEEP the DSP, REWRITE the picture, re-gain slots 2/5/6.**
- **Fit:** bells and organ suit house; ANVIL suits techno.

---

## INK (index 11)

**A. Math**
- Band-limited oscillators. HF −25 dB on COLD FLUTE (noise, same as stock).
- DC: **VOX LEAD +0.034, SCREAM LD +0.024** (stock ≤0.004).
- No NaN. CPU 354 vs 328 ns (+8%).
- Stack: `ink_render` 192 B (stock 80): fine.

**B. Function**
- Knobs: SLIDE (glide; ×2.5 on algorithm 5, inst_ink.c:24), SHAKE, PRESS, DRY all reach `I`.
- **Name mismatch:** slot 4 is labelled "THEREMIN" but its code is stock WHISTLE (inst_ink.c:97, `tsin + 0.06·noise`). The measurements match stock WHISTLE exactly: +1199.8 c, rms −6.4, HF −37.1.

| Algorithm | Pitch error (cents) | Note |
|---|---|---|
| GLIDE LEAD | −0.3 to −0.5 | |
| VOX LEAD | −0.3 to −0.5 | |
| COLD FLUTE | ≤0.9 | |
| HARD SYNC | +1.6 to +2.6 | |
| THEREMIN | +1200 | is WHISTLE |
| BOWED SAW | ±19.6 | vibrato from SHAKE |
| FUZZ LEAD | ≤0.5 | |
| GLITCH LD | ≤0.2 | |
| SCREAM LD | ≤0.6 | |

- Shared state: `ink_pitch[NVOICE]` is volatile, written by render and read by draw across cores (inst_ink.c:20). `ink_last` (written in note) is read by the next note: glide starts from the previous voice's pitch, by design.

**C. Live vs sequencer:** −3.6 dB; −9 to −13.5 dB above 10 kHz.

**D. Screen**
- 103.2 µs vs 23.7 µs (4.3×).
- Egg: 6 notes in 1.5 s with ≥5 semitones total travel, cooldown 4 s (inst_ink.c:318-334). **Fires on most fast lines and arps.**

**E. Stock mapping**

| Slot | Stock → broken | Drift (dB) |
|---|---|---|
| 0 | BRUSH → GLIDE LEAD | 0 |
| 1 | REED → VOX LEAD | −0.8 |
| 2 | FLUTE → COLD FLUTE | 0 |
| 3 | ERHU → HARD SYNC | −0.1 (ERHU LOST) |
| 4 | WHISTLE → "THEREMIN" | 0 (same code) |
| 5 | **THEREMIN → BOWED SAW** | −1.1 (**THEREMIN LOST**, though its name is reused) |
| 6 | FUZZ → FUZZ LEAD | 0 |
| 7 | GLITCH → GLITCH LD | 0 |
| 8 | — → SCREAM LD | new |

**F. Defects and verdict**
- **P2:** slot 4 name/function mismatch.
- **P2:** DC on VOX LEAD and SCREAM LD.
- **P1:** X1.
- **P3:** egg is too easy.
- **Verdict: KEEP; rename slot 4, add DC blocking.**
- **Fit:** leads for house and hip-hop.

---

## TURBO (broken index 12; stock index 13)

**A. Math**
- Band-limited saws, HF −41 to −73 dB.
- DC: **SLAP BASS +0.107** (stock SLAP same); ITALO −0.028.
- No NaN. CPU 379 vs 370 ns.
- Stack: `turbo_render` 128 B: fine. Draw: `draw_giant_dog` 1,088 B + `turbo_draw` 672 B ≈ 1.76 KB nested (stock 704 B).

**B. Function**
- Knobs: CHORUS, TAPE (wow), GLARE (cutoff), DRIVE all reach `T` (inst_turbo.c:25-31). CHORUS also sets RAVE 5TH detune and EBM pulse width.

| Algorithm | Pitch error 48/60/72 (cents) | Note |
|---|---|---|
| OUTRUN SAW | ≤3.8 | |
| EBM BASS | −1190 | intended −12 st (inst_turbo.c:61), ~+10 c off |
| SLAP BASS | −1198 | intended −12 st |
| 80S BRASS | ≤2.3 | |
| RAVE 5TH | −1213 / −1204 / −1199 | |
| **ITALO SYN** | **−9.7 / −7.4 / −5.1** | |
| ARCADE FM | ≤4.9 | |
| ORCH HIT | −1199 | |
| **MENTASM** | **+23 / −12 / +1** | detuned saws |

- `step_ph` in `block` follows BPM; X1 applies.

**C. Live vs sequencer:** −3.6 dB; −10 to −12.6 dB above 10 kHz.

**D. Screen**
- 382.8 µs vs 172.6 µs (2.2×).
- Egg "hyper-warp": more than 14 hand notes with no 3 s gap (inst_turbo.c:728-739). Plays a sound (`eng_cue(CUE_TURBO)`).

**E. Stock mapping**

| Slot | Stock → broken | Drift (dB) |
|---|---|---|
| 0 | CRUISE → OUTRUN SAW | −1.1 |
| 1 | KEYS → EBM BASS | +1.3 (**KEYS LOST**) |
| 2 | SLAP → SLAP BASS | +0.7 |
| 3 | BRASS → 80S BRASS | −0.8 |
| 4 | MALL → RAVE 5TH | **−2.5** (algo_gain 1.585→1.059; MALL LOST) |
| 5 | LEAD → ITALO SYN | +0.4 (LEAD LOST) |
| 6 | ARCADE → ARCADE FM | −1.2 |
| 7 | NIGHT → ORCH HIT | **−3.0** (NIGHT LOST) |
| 8 | — → MENTASM | new |

Mean over slots 0-7 is −0.8 dB for a single voice. The reported −2.9 dB is **not reproduced** as a mean. It matches slot 7 (−3.0) and slot 4 (−2.5). **[HYPOTHESIS]:** the report came from a phrase or patch weighted toward those two slots.

**F. Defects and verdict**
- **P2:** slot 4 gain cut (synth.c:37).
- **P2:** slot 7 −3 dB.
- **P2:** SLAP DC 0.107.
- **P1:** X1.
- **P3:** ITALO −7 c.
- **P3:** draw 2.2×, 1.76 KB draw stack.
- **Verdict: SALVAGE.** Re-gain slots 4 and 7. **RESTORE KEYS and MALL** (house staples).
- **Fit:** EBM and MENTASM suit techno; KEYS was the house asset.

---

## Summary

| Instrument | Worst issue | Verdict |
|---|---|---|
| PIP | OPL2 FM quantizer noise (+1.6 dB, 38% of energy above 10 kHz) | SALVAGE |
| LAVA | Picture 15.6× slower | KEEP DSP / REWRITE picture |
| KNOT | Picture 20.6× slower; +4 dB on slots 2 and 6 | KEEP DSP / REWRITE picture |
| INK | Slot labelled THEREMIN is WHISTLE; DC offset | KEEP (fix labels and DC) |
| TURBO | Slots 4/7 down ~3 dB; KEYS/MALL lost | SALVAGE / RESTORE |

Shared by all five: the mod-envelope path calling `block()` per voice causes a race between the cores (P1, synth.c:1682). Fix it by passing knobs per voice instead of writing them into the instrument's globals.