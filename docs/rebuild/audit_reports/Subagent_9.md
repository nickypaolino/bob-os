I measured TILT, ACID and SLAB on the broken tree. SLAB shows up as "STAB" in `insts[]` (inst_slab.c:788). Only ACID looks worth keeping in the techno set, and it needs a lighter screen and its velocity fixed first. Removing TWANG, BARD and PLUNK took away the only plucked and sample-based sounds; the recommendation is to bring back TWANG and PLUNK.

**How I measured:** a host harness at /tmp/fm1_audit/s9/h.c, built with clang -O2 against each tree's `core/*.c`. Each note goes in via `h1_midi` at velocity 127 (KEYS mode on the broken tree); results are taken from 1 s of the MIDI 60 note.
- CPU is microseconds per 256-sample `h1_render` call, the whole engine with one voice playing.
- Stack is from clang `-fstack-usage` on arm64. The device CPU is different, so absolute stack numbers are **[HYPOTHESIS]**.
- Pitch is an autocorrelation estimate. It is only meaningful for pitched mono voices: TILT (drums) and STAB (chords) gave octave/fifth artefacts, so I show N/A.
- I did not reproduce the 1.77/4.24/2.02 peaks you quoted. A single held note never went above 0.43 for ACID or 0.59 for TILT, so those peaks must come from polyphony or stacking. That is **[HYPOTHESIS]**: I did not measure it.

---
## ACID (broken, slot 8, gain 0.58)
**A. Math**
| Item | Result |
|---|---|
| Oscillators / aliasing | No band-limiting checked; saw/square with `da` clamped to 0.45 (inst_acid.c:123). **[HYPOTHESIS]** aliases at high notes |
| Filter stability | ZDF diode/ladder; no NaN in 27 renders (9 algos × 3 notes). Pass |
| Feedback bounds | `fb_d` 0.9–1.55 (:87), resonance from `A.reso` (:156, :162). Pass at reso default; stress not run |
| Gain staging | RMS −20.6 (a4) to −27.2 dBFS (a0): **6.6 dB spread** across algorithms |
| DC | ≤0.0001. Pass |
| NaN / Inf | 0. Pass |
| CPU | 32.1–33.9 µs/256 vs the stock TWANG it replaced at 9.2–11.6: **about 3×**. Control work runs every 8 samples (:94) |
| Stack | `acid_render` 400 B, `acid_raster_mandala` 1264 B (draw, main core). Render path well under 2,816 B **[HYPOTHESIS: on device]** |

**B. Function**
- **Knobs:** K1–K4 map to cutoff, reso, envmod and accent (:20–23), and all four are used (:121, :125, :133–134, :156). In algo 6, ENV MOD also sets the detune (:125), so that knob does two jobs.
- **Pitch:** the instrument deliberately plays an octave down (`pitch = pitch_s + bend - 12`, :122).
  - Measured −1199 to −1203 cents at MIDI 48/60/72 for algos 0, 1, 2, 5 and 7: within about 3 cents of the octave.
  - Algo 6 is −1192 because of the designed detune.
  - Algos 3, 4 and 8 gave no reliable reading (the estimator hit its edge).
- **Velocity:** 100 vs 127 measured −3.9 to −4.2 dB. The accent term `vacc = (vel−0.35)/0.65` (:70) gives 0.56 at velocity 100 against 1.0 at 127.
- **Release:** biggest sample-to-sample jump 0.003–0.006, but **0.021 on algo 7 (BP SQUELCH)**: a mild click.
- **Shared state:**
  - Static `A` (:12) is rewritten by every part's `block`; a second ACID part with another algorithm depends on block/render ordering **[HYPOTHESIS]**.
  - The legato scan reads other voices' `s[7]` (:38–44). On two cores that is a cross-core read **[HYPOTHESIS: race]**.

**C. Live vs sequencer** (from code, not rendered)
- The sequencer plays at velocity 100 against 127 live (seq.c:480): about **−4 dB**, and less accent bite and cutoff wow, so the line sounds duller.
- The track level is squared in the sequencer (seq.c:2062) against linear live (synth.c:2083), which adds 20·log(level) dB more. Pitch is the same either way.

**D. Screen**
- **Draw cost:** 543 µs idle / 634 µs while playing, against stock TWANG's 45/68: **12×**.
- **Animation:** a full-screen mandala raster (:363).
- **Easter egg:** 6 played notes within 1.5 s, plus reso or cutoff above 0.65, or 4 or more pitch changes (:697–725). That fires during normal acid playing. It shows a 3.2 s "third eye" with a 6 s cooldown.
- **Flashes:** an accent flash ring (:544), not a full-screen inversion.

**E. Stock:** it replaces TWANG in slot 8, so every TWANG algorithm is lost. Level drift: TWANG averaged about −21.8 dBFS, ACID about −23.9, so **−2.1 dB**.

**F. Defects**
| Rank | Defect |
|---|---|
| P1 | Sequencer velocity 100 removes most of the accent (seq.c:480, inst_acid.c:70) |
| P1 | Draw costs 12× stock (inst_acid.c:363) |
| P2 | 6.6 dB level spread across algorithms |
| P2 | Egg fires during ordinary playing (:719) |
| P2 | Algo 7 release click |
| P3 | ENV MOD doubles as detune in algo 6 |

**Verdict: SALVAGE.** Good fit for techno and house, fair for hip-hop.

---
## TILT (broken, slot 13, gain 0.55; drum kits)
**A. Math:** no NaN, DC 0.
- **Level:** RMS −17.5 (GABBER) to −24.5 dBFS: a 7 dB spread.
- **CPU:** 15.2–21.5 µs against stock TILT's 16.1–27.3. Cheaper. Pass.
- **Stack:** `tilt_render` 256 B, `tilt_draw` 400 B.
- **Bit-crush:** quantising is controlled by K.bits (:139–140), so aliasing there is intended.

**B. Function**
- **Knobs:** TUNE ±12 semitones (:90), DECAY ×2^±2.5 (:91), BOUNCE (:92, used at :105 and :133), BITS (:93, :139). All are wired.
- **Pitch:** drums, so N/A.
- **Velocity:** 100 vs 127 measured −3.7 dB.
- **Release:** jump of 0.039 on GABBER (a8): a click. All other algos ≤0.003.

**C. Live vs sequencer:** the same −4 dB from velocity plus the squared track level, as for ACID (same seq.c lines).

**D. Screen**
- **Draw cost:** 47 µs idle / 85 µs playing, against stock's 119/170. Cheaper.
- **Easter egg:** when "heat" goes above 24 (:688) it shakes the balls and **plays a sound from draw code** (`eng_cue(CUE_TILT)`, :691), so the UI triggers audio.

**E. Stock:** the 8 stock algorithms map to new ones: 8BIT→8BIT KIT, ANALOG→EURORACK?, HOUSE→SPEED UKG?, FM→CLANG MTL?, ZAP→LASER ZAP, GLITCH→IDM GLITCH, CLICK→MIN CLICK, RAVE→GABBER/JUNGLE? (the "?" mappings are by name only). Level drift: stock averaged about −24.1 dBFS, broken about −22.5, so **+1.6 dB**.

**F. Defects**
| Rank | Defect |
|---|---|
| P2 | GABBER release click |
| P2 | 7 dB level spread across kits |
| P2 | Sound triggered from draw code (:691) |
| P3 | Sequencer velocity loss |

**Verdict: KEEP.** Fits techno, house and hip-hop.

---
## SLAB / "STAB" (broken, slot 14, gain 0.32; chord stabs)
**A. Math:** no NaN, DC ≤0.0001.
- **Level:** RMS −21.8 to −26.1 dBFS (SHIV, a3, is the low one).
- **CPU:** 17.3–22.5 µs.
- **Stack:** `slab_render` 304 B, `slab_draw` 688 B.
- **Post (chorus/tape):** `slab_post` keeps instrument-wide statics (`ch_buf`, `ch_w` and others, :159–162) that every SLAB part shares.

**B. Function**
- **Knobs:** SHAPE, CUTOFF, RESO and TAPE (:37–40) are all used (:72, :80–85, :43, post :166).
- **Pitch:** chords, so N/A. Only AXE [UNI] (a8) is a single pitch, and it measured 0/+1/0 cents.
- **Velocity:** scales cutoff (:81).

**C. Live vs sequencer:** the −4 dB velocity loss as above, and the stab is darker because velocity drives cutoff (:81).

**D. Screen**
- **Draw cost:** 243 µs idle / 315 µs playing. Stock had no SLAB; PLUNK, which it effectively replaces, was 275/288.
- **Easter egg:** 5 stabs within 1.5 s (:367). Any 16th-note playing triggers it. It shows a 1.5 s effect with a 4 s cooldown.

**E. Stock:** a new instrument with no stock counterpart. Against PLUNK (about −30 dBFS) it runs about **+7 dB** hotter.

**F. Defects**
| Rank | Defect |
|---|---|
| P2 | Egg fires on any 16th-note playing (:367) |
| P2 | Shared post-effect statics across parts (:159) |
| P3 | SHIV (a3) about 3.5 dB quieter than the others |

**Verdict: KEEP.** Fits house and hip-hop, fair for techno.

---
## Stock baselines (/tmp/h1_stock)
| Instrument | A. Math | B. Pitch / function | D. Screen | E. Status |
|---|---|---|---|---|
| **TWANG** (8 algos, plucked strings over samples via smp.c) | CPU 9.2–11.6 µs; no NaN; RMS −18.4 to −25.3 dBFS; release jumps 0.045 on SITAR (a3) and BOW (a7) | 0 to −3 cents at all three notes; BASS is −1200 by design; KOTO +27 at MIDI 48 | 45/68 µs | LOST (slot taken by ACID) |
| **BARD** (8 algos) | CPU 12.3–15.0 µs; RMS −19.6 to −23.3; jumps 0.10–0.13 on SHAWM (a5) and BAGPIPE (a6) (bowed/blown attacks); long tails | ±5 cents, except REBEC −17 at MIDI 72 | 131/159 µs | LOST |
| **PLUNK** (8 algos, sample-based) | CPU 9.8–12.6 µs; RMS −26.1 to −38.1 (DICE is the quiet one) | Pitch unreliable/N/A because the samples are percussive or unpitched | 275/288 µs | LOST |

- **Sample data in Flash:** `smp_data.c` is 164,672 B and `plunk_data.c` is 26,668 B, so **about 186 KiB** (host `size`, read-only data).
- **Restoring them:** the code is self-contained: inst_twang.c (408 lines), inst_bard.c (851), inst_plunk.c (517), smp.c (74), plus the two data files.
  - There is no slot free: `insts[]` has 16 entries (synth.c:17), so each restore displaces something.
  - The broken engine's knob, FX and sequencer changes (`sq_fx`, synth.c:2414) need a port **[HYPOTHESIS: small API drift]**.
  - The cost is about 186 KiB Flash and a cheap ~10–15 µs render each.
  - Suggestion: **RESTORE TWANG and PLUNK** (cheap, unique sounds that fit hip-hop and house). BARD is optional (weak fit for techno, house and hip-hop).

**Overall:**
- ACID: SALVAGE. Cut the draw cost and make sequencer velocity default to 127.
- TILT: KEEP.
- SLAB: KEEP.
- TWANG and PLUNK: RESTORE.
- BARD: CUT.

All builds and the harness are in /tmp/fm1_audit/s9/; the bob-os workspace and both source trees were not modified.