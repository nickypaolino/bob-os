# FilM: review, DSP math and plan (branch rebuild/film)

Written 2026-12-16 by an automated Opus run, after reading the code (not only the brief). Owner decisions are in
`FILM_BRIEF.md` and are not re-opened here. **[HW-UNPROVEN]** marks anything only the FM-1 itself can prove.
Host numbers are from an Apple-silicon Mac; they rank instruments against each other, they are not AC79 cycles.

## 1. Review: what the brief, prototype and mock-up got wrong or left out

Checked against `core/` and `tests/`:

| # | Claim or assumption | What the code says | Consequence for FilM |
|---|---|---|---|
| R1 | "Remove TILT from the sequencer's drum handling" | TILT is named in **four** drum checks: `synth.c` `is_drum()` (voice pool and lane key), `seq.c` `seq_track_set_inst()`, `ui_seq.c` (lane screens), and the default template `seq.c` `DEF_INST/DEF_DRUM` (T2 = TILT, drum). | All four change. T2 of the default template becomes FilM as a **synth** track (as the mock-up's TRACKS screen shows). |
| R2 | "Anything saved with TILT would play FilM instead" (mock-up) | Only half true. A saved sequencer song stores each track's `is_drum` byte and `dec_pat()` restores it **as saved**; nothing re-derives it. An old song's TILT track would load as a FilM track still flagged drum: its steps' `lane_mask` would trigger notes 60..71 through the drum path into the **drum** voice pool. | Fix: `pat_sanitize()` derives `is_drum` from the instrument and converts the track's steps when the saved flag disagrees (lanes -> notes 60+lane, the notes the drum path played). |
| R3 | (not mentioned) | Pre-existing: `seq_track_set_inst()` keeps note steps when a track changes between drum and synth instrument, so `lane_mask` bits are read as MIDI notes (bit 0 -> note 0, 8 Hz) and the other way round. | Same conversion helper used there. Small, separate commit. |
| R4 | Saved state (`H1State`) "stores the instrument index" | True: knob table `st.knob[14][algo][4]`, `st.ip[14]` (ENV, LFO, FX), layers' `part` and loop events all keep index 14. There is no instrument identity in the state, so a state saved with TILT cannot be told apart. | Accepted: a TILT preset's knobs, ENV and loop notes come back on FilM. Documented for the owner, tested (loads, does not crash, plays). |
| R5 | Prototype has its own per-sound release (`rel`) and a "click" de-click | The engine already owns the amplitude envelope (ENV page A/D/S/R, `voice_block`) and the take-over de-click (`Voice.declick`/`tail`). | FilM keeps its per-sound release inside `render` (it is part of each sound), and sets its ENV defaults so the ENV page is transparent (S 100, R long); ENV R can still shorten it. The prototype's click code is dropped. |
| R6 | Prototype unison: doubles the whole 4-op stack (8 operators a voice) | Twice the cost for every detuned sound; the brief's fix "unison only for 1-2 notes" would switch cost and level in the middle of a chord. | **Kept as the prototype: a second, detuned 4-operator stack** for the six detuned sounds (fixed cost, no switching). This plan's first idea, a detuned copy of operator 1 only, was wrong and was dropped while building: the copy shares operator 1's modulation, so the two sum to sin(a) + sin(a + 2 pi df t) = a 100 %-deep tremolo at df (measured: 2-5 dB per 20 ms frame off the prototype). The full stack measures within 0.02 dB of the prototype and still costs 0.86x URCHIN (host). |
| R7 | "About 150+ cycles per voice-sample as written" | Too low. Per sample the prototype calls `expf` 5 times, `powf` once, `floorf` 8 times and 8 interpolated sines. Estimate 500-700 cycles [estimate]. | Envelopes, pitch drop, aliasing fades and knob maths move to the 32-frame control block. |
| R8 | Velocity | The prototype ignores it; the engine gives every voice `vel` and URCHIN scales its FM index by `VEL_FM` (0.3..1). | FilM does the same; at velocity 127 (the panel keys, sequencer default) it equals the prototype. |
| R9 | Prototype level table ("-9.0 dB" for every sound) | `loud()` reads only the first 0.2 s, so PAD (0.45 s attack) reads -24 dB in its attack, and the gains were tuned to that. | Levels are set by the engine's own per-algorithm table (`algo_gain`) measured over a 1 s phrase in the firmware render, and gated. |
| R10 | Prototype "cents off" (BASS +5.9 low) | The phases are exact; the autocorrelation search over 4,000 samples is coarse at 33 Hz. | Pitch is gated with a longer window in the firmware. |
| R11 | "4 voices" | FilM becomes a synth instrument: it plays in the 8-slot synth pool shared with every synth, not TILT's drum pool. The engine already caps the string engines at 4 (`pool_hi`). | Decision by measurement (section 2.6): FilM's per-voice cost is in the range of the synths that already play 8 voices, so no extra cap. The CPU guard (`eng_vcap`) still applies. [HW-UNPROVEN] |
| R12 | Live knobs vs sequencer locks | Review 3's open item R10: a step's locks apply to every voice of the track until the next step. | DECAY is taken when the note starts (as TILT's BOUNCE was), so a long BELL keeps its own step's DECAY. RATIO, DEPTH, FEEDBK stay live. This also keeps `tests/v031.c`'s #52 check meaningful (it was written against TILT's BOUNCE). |
| R13 | "Per-operator DX editing" | Not in the prototype; the FM-1 has four knobs and the sequencer locks four. | Out of this round; open question Q1. |
| R14 | What removing TILT frees | Host object: TILT is ~26 KB code+constants and ~1 KB `.bss` (host arm64, `-O2`; AC79 numbers come from CI's map). It frees **no** voice SRAM: `Voice` is shared and the drum pool (`NDRM 6`) stays for BONK and PLUNK. | FilM needs no new per-voice SRAM: its state fits the existing `Voice` fields (`q[4]`, `u[3]`, `s[14]`). |
| R15 | Golden references | `golden_stock.txt` (48 TILT lines), `poly_pre_baseline.txt` (8 TILT lines), `draw_baseline.txt` (1 TILT line) key by instrument **name**. | Exactly those lines are replaced by FILM lines, on purpose, and nothing else in those files may change. `known_stock.txt` has no TILT line. |
| R16 | Web emulator | `tests/gates/emu_song.h` plays instrument 14; `dist/h1.rfm1` is already stale on this branch (gate SKIPs: "10 of 16 segments differ") and no wasm-ld here. | Unchanged song line (index 14 is now FilM); the emu gate stays SKIP until someone rebuilds `dist/h1.rfm1`. |
| R17 | Sound cue `CUE_TILT`, eggs | The eggs are compiled out (`EGGS_ON 0`); only TILT's picture called `eng_cue(CUE_TILT)`. | The cue entry stays (it keeps the enum layout; a few bytes); `tests/eggs.c` hammers FilM instead. |

## 2. DSP math

### 2.1 Signal flow (per voice, per sample)

Operators 1..4, op 4 has self-feedback. For each sound, `MOD[op]` is the set of operators modulating it and `CAR`
the set heard (8 wirings, as the prototype). Evaluated op 4 first:

    pm_i  = sum_{m in MOD[i]} y_m * L_m * D * B           (phase modulation, in turns)
    pm_4 += z * F * B                                     (feedback)
    y_i   = sin(2*pi*(phi_i + pm_i)) * e_i
    z     = (z + y_4) / 2                                 (one-pole average: tames feedback, as the prototype)
    out   = G * sum_{c in CAR} y_c * L_c   [+ the same for a second stack at f*(1+d), the first at f*(1-d), G halved]

L = operator level (turns of modulation for modulators, volume for carriers), D = DEPTH factor * velocity factor,
B = brightness scale, F = feedback, e = operator envelope, G = per-sound gain.

### 2.2 Phase accumulators and sine

* Phase in **Q8.24 turns** in a `uint32_t`: one turn = 2^24, the word wraps every 256 turns, which is a whole
  number of turns, so wrapping is free and exact.
* Increment `inc = f * ratio / SR * 2^24` (computed per block). Resolution 44100 / 2^24 = 0.0026 Hz.
* Modulation enters as `(int32_t)(pm * 2^24)`: no overflow while |pm| < 128 turns (worst case here < 4).
* Sine: the engine's existing 2048-entry float table `sin_tab` (8 KB, already in SRAM, shared): index =
  bits 23..13, fraction = bits 12..0, linear interpolation. Error of a linearly interpolated 2048 table
  ~ (2*pi/2048)^2 / 8 = 1.2e-6 (-118 dB): far below the 24-bit output's needs. No new table.
* Cost vs `tsin()`: saves the `floor` and one float->int conversion per operator.

### 2.3 Envelopes (control rate)

Per operator, at the end of each 32-frame block (`t` = note age):

    e(t) = t / a                                      while t < a
    e(t) = s + (1 - s) * 2^(-6.64 * (t - a) / (d * T))  after       (= exp(-4.6 x): -40 dB at d*T)

T = DECAY factor 4^(2*K4 - 1) taken at note start (0.25x .. 4x). Within the block e ramps linearly from the
previous value (one add per operator per sample). 4 `exp2fx` per voice per block instead of 5 `expf` per sample:
a 160x cut in transcendental calls. The prototype's per-sound release becomes a fifth block-rate gain
`r = 2^(-6.64 * t_off / max(rel*T, 0.015))` after the key is let go, folded into G's ramp.

A 1 ms attack is 44 frames, so it is rendered as a 1-2 block ramp (0.7-1.5 ms): inaudible difference; the gate
checks the note-on for clicks.

### 2.4 Aliasing control

1. **Brightness** B = min(1, 500 Hz / f_note) as the prototype (keeps its sound).
2. **Carson guard** per modulator->carrier pair, per block: highest strong sideband ~ f_c + (beta + 1) * f_m with
   beta = 2*pi*index. Index is capped so that sits below 18 kHz:
   `index_max = ((18000 - f_c) / f_m - 1) / (2*pi)`, never below 0. Rarely engages below C6; costs one divide a
   block.
3. **Operator fade**: an operator above 16 kHz fades to nothing at 20 kHz (block-rate gain, as the prototype).
4. Feedback is averaged (2.1) and scaled by B.

### 2.5 Voice gain

G = preset gain / (sqrt(carriers) * 1.2 when more than one carrier) / (2 for a detuned sound), as the prototype, then
the engine's `inst.gain * algo_gain[FILM][algo]` levels the eight sounds against each other and against the other
instruments; `algo_gain` is measured over a 1 s phrase in the real engine (section 3, step 3).

### 2.6 Budget

**AC79 estimate** [estimate, HW-UNPROVEN]: 360 MHz, two cores; 8,163 cycles per output sample per core at 44.1 kHz.
Per operator per sample, assuming a single-issue core with a hardware FPU (the whole engine is float):
phase add 1, modulation multiply+convert 3, index/fraction 5, two table loads 3, interpolate 2, envelope ramp and
multiply 2, modulation sum 2 = ~20 cycles. 4 operators + feedback + output + loop = **~95 cycles per
voice-sample**, **~180 for the six detuned sounds** (two stacks); block-rate work (4 `exp2fx`, increments, Carson) ~400 cycles per block = ~12 a sample.
8 voices of a detuned sound = ~1,550 cycles a sample = **~19 % of one core**, ~10 % of each with two cores, before
the engine's own per-voice mixing (shared by all instruments). On the host FilM costs less than URCHIN, which
already plays 8 voices on the FM-1.

Prototype as written, same model: ~600 cycles per voice-sample (R7) = 5x more.

**Host measurement** (same engine, 4-note chord, cost above the same instrument at rest, best of 5,
microseconds of host CPU per voice per second of audio; before the change):

| URCHIN | TILT | BONK | HAUNT | LAVA | BARD | ORBIT | COZY |
|---|---|---|---|---|---|---|---|
| 775 mean / 836 max | 1091 / 1267 | 971 / 1239 | 632 / 845 | 622 / 913 | 680 / 802 | 502 / 558 | 388 / 765 |

**Gate (CPU):** FilM's dearest sound <= 1.5x URCHIN's dearest in the same run (TILT was 1.52x). If it does not
fit, stop and report.

**Memory:** per voice: none new (q[0..3] phases, u[0] detune phase, s[] envelopes/feedback/release).
Static: 8 sounds x ~100 B of constants (flash), ~100 B of block state, a small picture state. TILT's ~26 KB of
host code goes; FilM's is expected at ~6-10 KB host. CI's firmware map gives the AC79 numbers; the flash gate
(`tools/check_size.sh`) runs there.

## 3. Plan (each step is a commit; each must leave every gate green)

| Step | What | Checks |
|---|---|---|
| 1 | This plan. | - |
| 2 | **Seq drum flag**: one helper converts a track's steps between drum and synth; `seq_track_set_inst()` and `pat_sanitize()` use it; `is_drum` comes from the instrument. | New gate items in `g_seq_persist`/own gate: a saved drum track on a now-synth instrument loads as synth with notes 60+lane; drum<->synth reassign keeps the rhythm. All gates and C tests. |
| 3 | **Remove TILT, add FilM** in slot 14 with the new DSP and a plain screen (name, sound, four values, a small scope). One `is_drum_inst()` replaces the three copies of the drum test. T2 default = FilM synth. Tests that named TILT move to FilM (`knobs.c`, `v031.c` #52 on DECAY, `eggs.c`), `h1_loop_mid.py` names. | New `g_film` gate: pitch (3 notes x 7 pitched sounds, within 5 cents), level (each sound within 4 dB of the eight's mean over 1 s at C4), clicks (largest sample step at note-on/off/steal), chord peak (4 notes, pre-limiter), CPU ratio, silence after release, 1-core == 2-core (existing `cores.c`). Golden/poly_pre/draw: exactly TILT's lines replaced by FILM's (diff shown). Renders compared with the prototype (same notes) and written to disk for the owner. |
| 4 | Docs: README instrument line, CHANGELOG, ARCHITECTURE mention, HANDOFF turn. | - |
| 5 | Push `rebuild/film`; CI's firmware build gives flash/SRAM. | CI host job and firmware job green; flash gate in CI. |
| 6 | Owner device test (below), then the reel-to-reel design round. | [HW-UNPROVEN] until done. |

## 3b. What the build measured (host, 2026-12-16)

* Gates: `tests/run_gates.sh` PASS 3199, KNOWN-STOCK 16 (COZY's stock silence items, unchanged), NEW-FAIL 0,
  REGRESSION 0, SKIP 2 (emu: `dist/h1.rfm1` stale, no wasm-ld here; flash: no AC79 toolchain here). The 15 core-alone
  C tests of `run_tests.sh` pass. `g_fuzz`, `g_film`, `g_poly` pass under ASan/UBSan with float-cast-overflow.
* `g_film`: pitch within 1.4 cents (6 pitched sounds x 3 octaves); every sound's level within 0.6 dB of the eight's
  mean after `algo_gain`, the mean 0.8 dB under URCHIN's; no click at note start or end (largest step <= the sound's
  own); every let-go note frees its voice within 2.9 s (BELL) or less; CPU 0.86x URCHIN's dearest sound.
* Against the prototype (each sound, one note, knobs at the middle, voice DSP alone): level within 0.01 dB, 20 ms
  envelope within 0.04 dB, spectral centroid the same.
* Core-2 stack: FILM_render's frame 336 B (worst path unchanged at 528 B, limit 2,000).
* Host object: FilM 7.5 KB code, TILT was 26.4 KB: about 19 KB less on the host; AC79 flash from CI.
* References changed on purpose, nothing else in them: `golden_stock.txt` the 48 TILT lines -> 48 FILM lines (new
  sound); `poly_pre_baseline.txt` 8 TILT -> 8 FILM; `draw_baseline.txt` 1 TILT -> 1 FILM (new picture).
  `known_stock.txt` untouched. (Recording the whole poly_pre file would also have moved BONK, already different from
  its stock line on HEAD before this work, and PLUNK/0 by 0.07 %, because the instrument before it uses the random
  numbers differently; both left as they were, both still pass.)
* Tests that named TILT, moved to FilM: `tests/knobs.c` (names), `tests/eggs.c` (hammers FilM), `tests/v031.c` #52
  (a layer's note starts on the layer's knobs: now FilM's DECAY). Two gates assumed T2 is a drum track:
  `g_ui_seq` presets_takes_an_empty_track (T2 is now an empty synth track it may take) and `g_seq_persist`
  a_full_song_fits (sets T2 to a drum machine itself to stay "as full as it gets").
* The name shows as FILM: the panel's font has capitals only.

## 4. Owner device test (button by button)

Flash the `rebuild/film` CI build. Turn the PERF HUD on: hold **GLO**, tap **EDIT**.

1. Turn **PRESETS** to the 15th instrument: the screen says **FilM** and the sound name **EPIANO**.
2. Play a few keys, then a 4-key chord. Expect an electric piano, no click on press or release.
3. Turn **ALGO** through all eight: EPIANO, BELL, BASS, PAD, LEAD, BRASS, PLUCK, DRUM. Each should be about as loud
   as the last (DRUM and BASS feel heavier, by design).
4. On EPIANO turn **K1 RATIO** slowly: it steps through 8 timbres (hollow -> bright -> metallic). **K2 DEPTH**: soft
   -> snarling. **K3 FEEDBK**: towards grit/noise. **K4 DECAY**: changes the *next* note's length (short -> long).
5. Hold 8 keys on PAD (the slowest sound) and look at the HUD: write down `A avg/max %`, and compare with URCHIN
   (PRESETS to URCHIN, the same 8 keys). Listen for crackle.
6. Sequencer: **SEQ**, pick T2. It is FilM (synth, "S" on its card). Place notes on steps with the white keys,
   press PLAY. Hold a step and turn K2: only that step changes.
7. Load a song saved with the old build that used TILT on T2 (if you have one): it should play T2's rhythm on FilM
   (C4 upwards by lane), not crash, not use drum lanes.
8. Turn the FM-1 off and on: FilM's knobs and sound are kept.

Report: anything that clicks, any sound much louder or softer than the others, the HUD numbers from step 5.

## 5. Open questions for the owner

* Q1. Per-operator editing (each operator's ratio/level/envelope, DX style) needs a page of its own; do you want
  it, and where (EDIT page of FilM?)
* Q2. Old TILT songs: converting TILT's drum rhythms to FilM notes on C4.. (as built) or clearing those tracks?
* Q3. A voice cap of 4 for FilM if the HUD shows it is heavy on the device?
* Q4. TILT's place in the default template now holds FilM as T2: keep, or another drum machine on T2?
