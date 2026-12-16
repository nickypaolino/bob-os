# Plan: Phase 1 (engine) in small steps

Rules for every step: one commit; `tests/run_gates.sh` must end with NEW-FAIL 0 / REGRESSION 0; new features default to OFF/neutral so stock PCM stays bit-identical (enforced by step 1.1's golden gate). Mark hardware claims [HW-UNPROVEN]. Do not re-ask the owner anything in OWNER_REQUIREMENTS.md.

New owner report (2026-12-15): **editing Euclid on one track changes the WHOLE mix on hardware** (seen on the AG branch; host tests showed other tracks bit-identical, so the cause is probably CPU overload/timing, or a path the host test missed). Phase 3 must add a **track-isolation gate** (edit track X, render all other tracks soloed: PCM identical) and a hardware check by the owner. Stock has no Euclid.

## Do first (small, safe, tests/docs only; ~1 session)
| # | Step | Done when |
|---|---|---|
| 1.1 DONE | **Golden stock PCM gate.** `tests/gates/g_golden.c`: for every instrument x algo, fresh-process render of 3 notes/2 velocities, hash into `tests/golden_stock.txt` (record on stock only). Add to run_gates.sh. This is what makes "restore stock bit-identical" and "new feature off = no change" checkable. | gate PASS on stock; deliberately changing one gain in a scratch copy makes it FAIL |
| 1.2 DONE | **COZY investigation (read-only).** Render COZY after release with echo/reverb off vs on, and voice env alone, to see where the ring-out lives. Write the finding in HANDOFF. | one paragraph: tail is intended pad / FX tail / bug; owner decides |
| 1.3 DONE | **Headroom gate policy.** Keep stock gains and limiter (owner to confirm). Change `poly_pre` from "FAIL > 0.99" to INFO plus a post-limiter metric: max limiter gain reduction (dB) per instrument, regression-gated against stock. | stock green without 124 known-fail entries for poly_pre; `known_stock.txt` re-recorded on stock only |
| 1.4 DONE (BONK, TILT, PLUNK; see OWNER_REQUIREMENTS §8) | **Define "drum instruments" and "track".** Needs 2 owner answers: which instruments use the 6-voice drum pool (suggest BONK, PLUNK; TWANG?) and confirm track = one of 8 mixer buses (Digitakt: 1 track = 1 sound). Write in OWNER_REQUIREMENTS. | answers recorded |

## Engine steps (each ~1 commit)
| # | Step | Acceptance |
|---|---|---|
| 1.5 DONE | Read `synth.c` voice alloc/steal (`voice_on_part`, ~l.209-303) and write a 20-line design note: where a `pool` field goes. No code. | note in HANDOFF |
| 1.6 DONE | **Voice pools**: add `pool` (synth/drum) to Voice; NVOICE 8 → 8 synth + 6 drum; steal only within a pool. Drum pool empty = stock behaviour. | golden gate unchanged; poly/fuzz/stack/draw gates green; new gate: 8 synth voices + 6 drum voices all sound, a 9th synth note never steals a drum |
| 1.7 DONE | **Mixer buses**: 8 track buses summed before master; the instrument in hand plays on track 0, gain 1.0. | golden unchanged |
| 1.8 DONE | **Per-track send levels** (reverb, delay), default 0, into the existing shared reverb/delay (stock FX stays per-instrument for the instrument in hand until sends are set). | golden unchanged; new gate: send 0 == no change; send > 0 adds energy only to the FX path |
| 1.9 DONE | **Parity of live vs sequencer path** kept bit-exact when sends/pools exist (already a gate). | parity PASS |
| 1.10 DONE | **Sidechain compressor** on the master bus (Elektron-style): source track select (default kick track), threshold, ratio, attack, release, mix; mix 0 = bypass. | golden unchanged with mix 0; new gate: a kick-triggered duck of >= X dB on other tracks, recovers within release time, no clicks (max sample step), no NaN |
| 1.11 DONE | **Punch-in FX** (hold-to-engage master effects, e.g. filter sweep, repeat, reverb throw, bit crush), off by default. | golden unchanged when off; fuzz/silence gates still green |
| 1.12 | **Owner hardware test**: 8 synth + 6 drum voices, 10 min, no crackle [HW-UNPROVEN until done]. Requires a device build; no toolchain on the agent side, the owner builds/flashes. | owner reports |
| 1.13 | Two cores (only if 1.12 is clean on one core): per-voice knob copy + double-buffered parameter snapshot; core-2 stack gate < 2,000 B. | cores.c-style bit-exact 1-core vs 2-core gate |

## Later phases (unchanged, see blueprint §10)
2a restore/verify all 16 stock instruments bit-identical (mostly free via golden gate) -> 3 Digitakt sequencer from scratch (incl. Euclid per lane, chaining, 2 song slots, track-isolation gate, new persistence with atomic snapshot) -> 2b ACID, URCHIN, SLAB, BUSH one at a time (then TWANG compression) -> 4 UI (no welcome screen, keep Cartridge Bay, settings hub design with owner, draw budget, remove eggs) -> 5 emu parity/beta.

## What can run in parallel (safe for a cheap agent): 1.1, 1.3, and the read-only parts of 1.2 and 1.5. Do NOT parallelise 1.6-1.11 (all touch `synth.c`).
