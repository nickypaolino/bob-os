# Subagent 7 audit: COZY, ORBIT, KOI, HAUNT, TIDE

**Method.** I built host harnesses in `/tmp/fm1_audit/s7/` and ran each one against both trees:
- `h.c`: every instrument and algorithm, MIDI 48/60/72 at velocity 127, 1 s of audio. It measures RMS, peak, DC and NaN over 0.1–0.68 s, a brightness proxy (mean |Δx| / RMS), pitch by autocorrelation at 0.2–0.29 s (cents folded into ±1 octave), the largest sample step in the 45 ms after note-off (the "rel" figure), and host µs per 32-sample block.
- `t2.c`: ORBIT audio with and without `h1_frame` running.
- `t3.c`: per-instrument frame cost with 2 notes held.
- Stack: `clang -Os -fstack-usage`.

Raw output is in `s.txt` (stock) and `b.txt` (broken).

**Limits of the numbers:**
- CPU is the whole engine (FX included), measured on a host CPU, so read it as a ratio, not as target cycles.
- Stack is the host arm64 frame size, not the JieLi target.
- Algorithms with inharmonic, chord or swept pitch give misleading autocorrelation pitch; those are marked †.
- I did not render the live-vs-sequencer comparison (section C); those deltas are calculated from the code.

## Shared findings (all 5 instruments)

| Item | Evidence |
|---|---|
| NaN/Inf | 0 in every one of 135 broken renders and 120 stock renders (`b.txt`, `s.txt`). |
| DC | Always under 0.0006 FS. Pass. |
| Release clicks | Largest post-release step is 0.003–0.08 FS (broken) vs 0.002–0.13 (stock). None stands out above stock. |
| Velocity | None of the 5 DSP files read `v->vel` (grep). Velocity only scales level: `vamp = 0.1+0.9·x²` (synth.c:259). There is no velocity-to-brightness. KOI uses vel only for drawing (inst_koi.c:723). |
| Algorithm count | Stock has 8 algorithms per instrument; broken has 9. The new 9th slots: DETROIT EP, GATE CHOP, LPG PLUCK, DOOM HIT, SUPERSAW. |
| Live vs seq (C) | Sequencer default vel 100 (seq.c:480) → vamp 0.658 vs 1.0 live = **−3.6 dB** (calculated). Track level is squared in seq (seq.c:2062) but linear live (synth.c:2083). At 100 that is 0 dB; at level 70 it is a further **−3.1 dB** (0.49 vs 0.70). Pitch: Δ0. Brightness: Δ0 (no vel→timbre). Pattern FX via `sq_fx()` (synth.c:2414) replace the per-instrument FX, so wet/dry differs by pattern [HYPOTHESIS, not measured]. |
| Stack (host -Os, render path) | COZY block+render 0+80 → 96+288 B. ORBIT 176 → 48+320. KOI 32+256 → 272. HAUNT 192 → 336. TIDE 80 → 32+224 B. All are well under 2,816 B alone. Engine call-chain depth not measured [HYPOTHESIS: OK if draw stays on core 1]. Draw frames grew sharply: `draw_kraken_tentacle` 1312 B (inst_tide.c:436), `tide_draw` 1008, `draw_kraken_head` 928. This is a risk if any draw runs on core 2. |
| Screen cost (D), µs per frame on host, 2 notes held (`t3`) | COZY 146→397 (2.7×), ORBIT 54→141 (2.6×), KOI 179→107 (0.6×), HAUNT 108→292 (2.7×), TIDE 138→423 (3.1×). |

---

## COZY (inst 0)

| | |
|---|---|
| **A. Math** | Pass on NaN/DC/stability. CPU 1.26–1.70 → 1.37–1.69 µs/blk (+0–25%; TINE +21%, TOY +31%). Stack 384 B (block+render). |
| **B. Function** | Knobs DUST/WOW/MUFFLE/SWAY are unchanged (inst_cozy.c:719). Pitch: ±11 c for all 9 algorithms. The stock TOY error of +111/+86/+41 c is **fixed** (now −3/−4/−4). DUSK keys reads one octave low at 60/72 in both trees (likely by design). Shared statics: the audio side (`wow_ph`…`act`, `volatile sounding`, :37-39) and the draw side (:205-213) are separate sets. |
| **C. Live vs seq** | See shared findings: −3.6 dB, pitch and brightness Δ0. |
| **D. Screen** | Draw costs 2.7× stock. Easter egg: play the same pitch repeatedly until the pot falls off the sill (`pot_x>24`, +2.6 per repeat, decays 1.2/s, so roughly 10+ quick repeats). It fires once, then re-arms after 3 s idle (:228-248). It sets `cozy_flash=1`, a glow plus lightning lines on RADIO (:523), and decays at 2.5/s (:568). No full-screen inversion. |
| **E. Stock map** | TINE→CRYPT TINE +0.7 dB, REED→RUST REED +0.1, FELT→ASH FELT +0.1, TAPE→TAPE FLUTE +0.4, VIBES→COLD VIBES +0.3, DUSK→DUSK KEYS +1.2, TOY→TAPE BRASS +0.8 (TOY LOST), RADIO→TAPE STR +0.3 (RADIO LOST as a sound; its picture survives at :523). New: DETROIT EP. |
| **F. Defects** | P3: draw cost 2.7×. P3: algorithm 7 is now TAPE STR while RADIO-specific visuals are still keyed to `algo==7` (:523), so the picture no longer matches the sound. **Verdict: KEEP.** Fit: house/hip-hop EP and keys are strong; techno is OK. |

## ORBIT (inst 1)

| | |
|---|---|
| **A. Math** | Pass on NaN/DC. NEBULA uses an SVF at q=26 (inst_orbit.c:91); it is levelled and stable in testing. CPU 1.50–1.89 → 1.57–2.33 (+23% on SONAR, DUB SIREN). Stack 368 B. |
| **B. Function** | Knob order goes through `ORDER={2,0,1,…}` (:22, :27), so knob 0 NEBULA = case 2. This is correct, and draw uses the same mapping (:436, :614). Pitch: NEBULA/SWARM/PULSAR within ±8 c. ORBIT DROP shows −571 c by design (−24 st drop, :93). SONAR −74/+82/+29† is a blip by design (:101). DUB SIREN +388/+177† is LFO sweep by design. WARP −230/+197† is a riser (same in stock). GATE CHOP +356 at 48†. **`spin_ph` shared between audio and screen:** the second file-scope `static f32 spin_ph` (:252) is a tentative definition of the same object as :19. Audio writes it as `fractf(spin_ph+rate·dt)` (:33); draw writes it as `spin_ph += dt·rate·(1+2.4·bh_env)` (:498-499). So the frame rate perturbs the LFO and PULSAR ticks (:87). Measured: PULSAR energy changes −0.98 dB with frames on vs off (`t2`). Stock has one declaration and draw does not write it. |
| **C. Live vs seq** | −3.6 dB at default. Pitch Δ0. PULSAR ticks are also jittered by the screen in either mode. |
| **D. Screen** | Draw costs 2.6× stock. Easter egg: hold a single live note for more than 20 s (UFO_HOLD) for a UFO/event horizon, at most once per 600 s (:403-426). No inversion. |
| **E. Stock map** | NEBULA→NEBULA PAD −3.9 dB, DRIFT→SWARM PAD −4.3, PULSAR→PULSAR LFO −4.7, COMET→ORBIT DROP −2.5 (COMET LOST), QUASAR→SONAR PING −5.1 (LOST), RADIO→DUB SIREN −1.7 (LOST), WARP→WARP RISER −2.9, HOLE→BLACK HOLE −5.5. New: GATE CHOP −26.6 dB average, the quietest of all. **Overall about −4 dB.** |
| **F. Defects** | **P1:** shared `spin_ph` (:19/:252, :33 vs :498). Fix: rename the draw copy. P2: whole instrument −4 dB vs stock, GATE CHOP −26.6 dB. P3: draw 2.6×. **Verdict: SALVAGE.** Fit: techno (siren, drop, sonar) is good; house is OK; hip-hop is weak. |

## KOI (inst 2)

| | |
|---|---|
| **A. Math** | Pass on NaN/DC. CPU 1.97–2.10 → 2.04–2.81 µs/blk (CYBER KOTO +34%, MICRO PING +34%). Stack 272 B. |
| **B. Function** | Pitch: algorithms 0–4 and 7–8 are within ±3 c. GAMELAN reads −143/−129/−113† (stock −137/−2/−31; inharmonic). CYBER KOTO +501 at MIDI 60† (fourth partial dominates). Knobs are unchanged (inst_koi.c:863). Audio state `sink_l/r` (:38) is separate from the draw-side statics (:214-219, :595). |
| **C. Live vs seq** | −3.6 dB at default. Pitch Δ0. Fish strike size is the only vel→anything mapping, and it is in drawing (:723). |
| **D. Screen** | The only instrument that got cheaper: 179→107 µs (0.6×). Easter egg: hold 5 or more live notes for a frog/frenzy, which re-arms when fewer than 2 are held (:598-612). No inversion. |
| **E. Stock map** | PAN→STEEL PAN −1.7 dB, TONGUE→LOG DRUM +2.5, KALIMBA −1.5, MARIMBA −1.0, DROPS→RAVE DONK −0.3 (DROPS LOST), GAMELAN −1.2, BOWL→CYBER KOTO −2.3 (BOWL LOST), RAIN→MICRO PING −4.6 (RAIN LOST). New: LPG PLUCK −19.3 dB, which is bright (brightness 0.27 vs about 0.04 typical). |
| **F. Defects** | P2: MICRO PING −4.6 dB. P3: CYBER KOTO/MICRO PING CPU +34%. P3: LPG PLUCK is very bright [HYPOTHESIS: aliasing, not checked by FFT]. **Verdict: KEEP.** Fit: house/techno (RAVE DONK, LOG DRUM) is strong; hip-hop is OK. |

## HAUNT (inst 3)

| | |
|---|---|
| **A. Math** | Pass on NaN/DC. CPU 2.09–2.55 → 2.40–3.57 µs/blk (WRAITH PAD 2.48→3.57, +44%; BOWED IRON +29%; ABYSS SUB +31%). This is the heaviest of my 5. Stack 336 B. |
| **B. Function** | Pitch: SEANCE −28/+7/+1. FOGHORN +22/+33/+23 c, a consistent sharp offset (stock CRYPT was about 0) [HYPOTHESIS: detune offset not centred]. WRAITH PAD −60 c (stock −35..−63; detuned by design). DEAD RADIO +387 at 48†. **DOOM HIT +357/−220/−204 c** [HYPOTHESIS: inharmonic hit, or pitch tracking off]. Knobs are unchanged (inst_haunt.c:787). Audio `hum_ph` (:21) is separate from draw. |
| **C. Live vs seq** | −3.6 dB at default. Pitch Δ0. |
| **D. Screen** | Draw costs 2.7× stock. **Easter egg with large inverted flashes:** hold a bare tritone (2 live notes, interval 6) for more than 1 s (:269-277). It shows "666" static, CRT snow, scanline tears and an **inverted strobe slab** (188×146 px, about 55% of the screen, value 0.94, black 666 and inverted pentagram) on 6 discrete `f20` frames while tear>0.75 (:303, :322-330). It lasts about 4.2 s (eyes −0.24/s, :280). Strobe rate is about 2 Hz [HYPOTHESIS: depends on the `f20` frame clock]. It is easy to trigger by accident (any tritone dyad), so it is a photosensitivity and brand risk. |
| **E. Stock map** | SEANCE −4.1 dB, CRYPT→FOGHORN −6.4 (CRYPT LOST), WRAITH −2.6, STATIC→DEAD RADIO −3.9, CHOIR→HEX CHOIR −5.9, BELLS→BOWED IRON −7.2 (BELLS LOST), DEEP→ABYSS SUB −5.0, VOID→VOID DRONE −5.7. New: DOOM HIT −22.6 dB. **Overall about −5 dB.** |
| **F. Defects** | **P1:** tritone-triggered inverted strobe (:269-277, :322-330). Fix: gate it behind an option or remove the inversion. P2: −5 dB level drift. P2: CPU up to +44% (WRAITH). P3: FOGHORN +25 c. P3: DOOM HIT pitch. **Verdict: SALVAGE.** Fit: techno (ABYSS SUB, DOOM HIT) is good; hip-hop is OK (dark pads); house is weak. |

## TIDE (inst 4)

| | |
|---|---|
| **A. Math** | Pass on NaN/DC. New stereo chorus with a 256-sample buffer (inst_tide.c:154-192) costs 2 KB of static RAM. Its delay is 96 ± (28+44·DRIFT) samples, so at most 168 < 256 and in bounds. CPU 1.31–1.91 → 1.67–2.31 µs/blk (+20–40%, the chorus runs on every algorithm). Stack 256 B for render, but draw frames are 1–1.3 KB (:436, :569, :828). |
| **B. Function** | Pitch: algorithms 0–4 and 7–8 are within ±5 c. MIST FOG −393 at 72† (stock FOG +500 at 60†, noisy). LASER SWP +310..+340† (stock COMET +304..+318: a sweep, by design). Knobs GLOW/HALO/DRIFT/SURGE (:1186). DRIFT and SURGE now also drive chorus depth and rate (:166-168), which is a new side effect of these knobs. Chorus state `tide_ch_*` is audio-only. Draw statics (:219-225) are separate. |
| **C. Live vs seq** | −3.6 dB at default. Pitch Δ0. |
| **D. Screen** | Worst of my 5: 3.1× stock (138→423 µs), driven by the kraken (:436-600). Easter egg: 5 low notes (pitch 60 or below) within 1.5 s (:871-880). It has a cooldown (`tide_egg_cd`). No inversion. |
| **E. Stock map** | MOON→DARK MOON −2.8 dB, SUN→SYN BRASS −2.3 (SUN LOST), ECLIPSE −3.2, AURORA→NEON PAD −3.0 (LOST), STORM→GLASS PAD −1.7 (STORM LOST), FOG→MIST FOG −2.5, COMET→LASER SWP −1.8, ABYSS→RAVE PLUCK **−12.0** (ABYSS sub LOST). New: SUPERSAW −24.8 dB. |
| **F. Defects** | P2: ABYSS LOST, and slot 7 is −12 dB. P2: draw 3.1× and 1.3 KB draw frames (stack risk if drawn on core 2) [HYPOTHESIS]. P3: chorus forced on all algorithms (+30% CPU, moves knob meanings). P3: SUPERSAW −24.8 dB. **Verdict: SALVAGE.** Fit: house/techno (SUPERSAW, RAVE PLUCK, SYN BRASS) is strong; hip-hop is OK. |

## Ranked defects

| Rank | Instrument | Defect | Location |
|---|---|---|---|
| P1 | ORBIT | `spin_ph` shared between audio and screen; screen perturbs LFO and PULSAR (−0.98 dB measured) | inst_orbit.c:19, :252, :33, :498 |
| P1 | HAUNT | Tritone-triggered inverted strobe and 666 egg | inst_haunt.c:269-277, :322-330 |
| P2 | ORBIT, HAUNT | Level drift −4 / −5 dB vs stock | `b.txt` vs `s.txt` |
| P2 | Seq path (all) | −3.6 dB at default vel 100; squared track level | seq.c:480, :2062 vs synth.c:2083, :259 |
| P2 | TIDE | ABYSS lost (slot −12 dB) | inst_tide.c:1187 |
| P2 | HAUNT | CPU up to +44% | `b.txt` |
| P2 | TIDE | Draw 3.1× stock; 1.3 KB draw frames | inst_tide.c:436 |
| P3 | Most | New 9th algorithms 19–27 dB quieter than the rest (except DETROIT EP) | `b.txt` |
| P3 | HAUNT | FOGHORN +25 c | `b.txt` |
| P3 | COZY | RADIO visuals left on TAPE STR (algo 7) | inst_cozy.c:523 |
| P3 | COZY, ORBIT, HAUNT | Draw cost about 2.7× stock | `t3` |

**Verdicts:** COZY KEEP, KOI KEEP, ORBIT SALVAGE, HAUNT SALVAGE, TIDE SALVAGE.
