# h1 FM-1 rebuild — status, what's wrong, and the plan to finish

Branch `rebuild/main` @ `7447321` (stock `144e131` + our changes). CI: `fb375ba` (the build you tested) passed; `7447321` was still building at review time.
Evidence: all of `docs/rebuild/*`, `git diff 144e131..HEAD`, three independent code reviews (engine/CPU, sequencer/UI, QA/process). Items marked **VERIFIED** I re-checked in the code myself; **HYPOTHESIS** needs a hardware number.

## 1. The honest summary

- The **engine groundwork is real and tested on a computer**: 8+6 voice pools, 8 track buses, per-track sends, sidechain DSP, punch-in FX, golden-PCM gate proving every stock sound is bit-identical to stock.
- The **hardware test failed** because of things the computer tests cannot see: CPU load, FPS, loop capacity, mix levels.
- The **Digitakt sequencer is NOT finished**, though the handoff says "3.1–3.6d DONE". The data engine and Euclid work. Several headline features are stubs (see §3). It has **never been run on hardware**.
- Some fixes I made last turn were **wrong or hacks** (§2). I'm correcting them first.

## 2. Mistakes in our own work (fix first)

| # | Problem | Status |
|---|---|---|
| 1 | I put `SMALL` (compile-for-size) on **hot screen code** (`ui_frame`, `row_tiles`, `h1_present_begin`). Stock does NOT do this. It slows every frame and the audio interrupt then eats the leftover time. Very likely a big part of FPS 36/24/19. | **VERIFIED** stock has none of these as SMALL |
| 2 | The "CPU guard" tighten (72%/52%) does **nothing on the device**: `h1_load()` is never called by `app.c`. Stock never called it either. So voices are never shed on overload. | **VERIFIED** (0 callers in stock and now) |
| 3 | The "drum knee" (soft clip when ≥3 drum voices) is a hack: it switches abruptly (click risk) and changes stock sound. The TILT clipping is stock DSP + limiter behaviour, not a regression. | Proven by review |
| 4 | `lay_fx` **zeroes your echo/reverb** the moment the first loop note is recorded, and does nothing under the new sequencer. | Proven by review |
| 5 | I told you the LOOP FULL fix was verified. The host test ran with the **wrong constants** (the guard `!defined(PLAT_HOST)` means no host test ever builds the device config). That blind spot let `NLEV=128` ship. | **VERIFIED** |
| 6 | HANDOFF marks Phase 3.6b–d "DONE". Real state is **partial** (§3). | **VERIFIED** (`seq_save_blob` has zero callers; level/pan/p-locks never read in `seq_on_fire`) |

## 3. Why the hardware test failed (best current explanation)

Everything runs on **Core 1**: the audio interrupt (`app_render`) preempts the main loop, which does the screen drawing and SPI sending (the drawing is NOT in the interrupt). When audio takes X% of each block, the screen gets only the leftover. Observed audio 39% idle-with-drums → COZY frame ~17 ms of work / (1−0.39) ≈ 28 ms ≈ 36 FPS; with a chord (58%) → 24 FPS; ORBIT 8 voices (64–78%) → 19 FPS. The numbers fit.

Contributors (ranked):
1. **SMALL on hot UI code** (our mistake, #1 above) — makes the 17 ms frame longer.
2. **14 voice slots** with 4–6 BONK voices on top of heavy synths (BONK does ~32 `exp2` per voice per block; KOI 5 sines/sample).
3. **Core-2 hand-off per part every 32 frames** (`c2_run`/`c2_wait`): up to 16–24 cross-core syncs per audio block, and the wait time is counted in AUDIO % on Core 1. **HYPOTHESIS** — the 1-core vs 2-core A/B build decides it.
4. ~~COZY's `post` runs idle~~ **Refuted by the Opus review:** stock does the same and you chose to keep COZY's DUST. Not a regression.
5. ~~Volatile send checks / 8 buses~~ **Refuted as significant** (already trimmed by `bus_used`; ~17 loads per block).
5b. **The COZY-vs-HAUNT puzzle:** HAUNT (59 FPS) and COZY (36 FPS) had nearly the same audio load (35% vs 39%), and on the computer HAUNT's frame is the *more* expensive one. So audio load alone does not explain 36 FPS. The leading **HYPOTHESIS**: COZY and ORBIT repaint far more screen area, so the **SPI send to the panel (a full flush is ~21 ms)** and the tile scan dominate. The HUD `D` (draw) vs `S` (send) split will settle this, which is why instrumentation is commit #1.
6. KOI crackle and TILT clipping are **stock DSP** (identical code to stock). They crackle because the CPU overruns with 14 voices, not because of a DSP bug. **HYPOTHESIS** until an overrun counter shows it.

## 4. Sequencer completeness (what the Digitakt workflow actually does today)

| Feature | State |
|---|---|
| 4×8×64 data, grid keys, per-track length/speed/swing, microtiming, ratchets, Euclid (per lane, non-destructive), chaining engine | Works (host-tested) |
| **Live record (Hold REC+PLAY)** | **Stub**: sets a flag and starts play; records nothing |
| **P-locks** | Pool works; **no UI to create them and the audio never applies them** |
| **Track level and pan** | **Ignored by audio** (knobs only change the picture) |
| Conditions, FILL (Hold ARP) | Engine done; UI incomplete / not wired |
| Slide | Wired but **no audible glide** (snaps in 0.7 ms) |
| Copy/paste/undo | Engine done; **no buttons wired** |
| Pattern chain gesture (Hold SEQ + keys) | **Cannot be performed** from the chain screen (SEQ press exits the screen) |
| **Save/load (Cartridge Bay, 2 slots)** | **Not wired at all.** `seq_save_blob` is never called. One slot is 8.5 KB, but the store sectors are 4 KB each. Everything is lost on power-off. |
| Sidechain | DSP done, **no way to turn it on** (no UI) |
| Punch-in FX | Works, but **can get stuck ON** if you release FX before the key |
| Stuck notes on stop | **Yes**: stopping the sequencer leaves gated voices ringing |
| Entering/leaving the sequencer screen | Traps: leaves you on the KEYS page; holding SAVE can reset the synth; holding EDIT shows the wrong overlay |
| Easter eggs removed | **No**, all 7 stock eggs are still active by default |
| Stock looper + stock step sequencer + new sequencer | All three run side by side with no coordination |

## 5. Memory budget reality

- Flash gate: image must be < 556,988 B. After Carbon's trim there is an *estimated* 12–16 KB spare (**unmeasured**; the CI log of the latest build is the truth).
- SRAM: ~10 KB free, 8 KB of which is a mandatory spare → **≈2.6 KB spendable**.
- TWANG/PLUNK/BARD sample data (~191 KB) is **still in the build** (good: stock sounds are intact).
- **ACID + URCHIN + SLAB + BUSH do not fit as planned.** BUSH alone is +60–90 KB. Headroom exists only if we reclaim it:
  1. Retire the stock looper (+stock step sequencer): ~6–8 KB SRAM, ~8–12 KB Flash.
  2. `rev_buf` float→int16: ~19.7 KB SRAM.
  3. `ks_line` (TWANG/BARD strings) shrink: up to 32 KB SRAM.
  4. TWANG sample compression (owner-approved): 40–80 KB Flash.
  Phase 2b cannot start until at least #1–#2 are done.

## 6. The plan (each step = one commit, host gates green, pushed to a branch, CI green)

> **Superseded by §10 (Opus-reviewed commit order).** Stage A below is kept for context; follow §10 for the order.

### Stage A — Stop the bleeding and make hardware numbers decisive (do now)
| Step | Change | Done when |
|---|---|---|
| A1 | Add **instrumentation to the PERF HUD**: second line `D<draw ms> S<send ms>`, `W<c2_wait µs>`, an **audio overrun counter** (blocks over 100%), Core-2 stack free. | HUD shows the new fields on a build |
| A2 | **Remove `SMALL` from hot UI code**: `ui_frame`, `row_tiles`, `h1_present_begin/next`, `eng_active_voices`, `draw_perf_hud`. Recover the bytes from cold code only. | Flash gate still passes; draw gate green |
| A3 | **Revert the drum knee.** | `g_golden/poly` green |
| A4 | **Fix `lay_fx`**: latch the *current* FX when layers/sequencer start (do not zero), apply when `seq_playing()` too, and stop master dry signal feeding reverb/echo when per-track sends are active. | New gate `g_fx_switch`: sweeping PRESETS while BONK loops leaves drums unchanged and user FX intact |
| A5 | **Sequencer stop safety**: `seq_play(0)` releases gated voices; `voice_on_part` clears `sq_gate`; `seq_play(1)` sets `playing` last. | New gate: stop mid-note → silence |
| A6 | Two builds to you: **2-core and 1-core with the new HUD** (CI already makes both). | You send the HUD numbers (§8) |

### Stage B — Decide from numbers (contingencies)
- **If 1-core ≤ 2-core CPU**: make 1-core the default; defer Step 1.13.
- **If audio still >70% with 6 drums + 8 synth**: cap drum pool 6→4 and/or NVOICE 14→12; batch Core-2 work (one hand-off per block, not per part); cost-gate `c2_run`.
- **If FPS still <50 after A2**: cap UI to 30–40 FPS while audio >50%, or simplify the heaviest `draw` calls.
- **If crackle only when overrun counter climbs**: wire a *correct* CPU guard (`h1_load` in `app_render`, 85%/65%, shed voices per pool without chopping tails).
- **If KOI/TILT still clip with no overruns**: tune per-instrument gain/limiter knee, but only after the owner approves any sound change (golden gate will force a conscious re-record).

### Stage C — Loop capacity decision (owner)
Keep the stock looper (needs `NLEV` back toward 2048 ⇒ ~12 KB SRAM we don't have) **or retire it** in favour of the new sequencer (frees SRAM/Flash; matches "Digitakt from the ground up"). Recommendation: **retire it** once live record works in the new sequencer.

### Stage D — Make the Digitakt sequencer genuinely usable (order matters)
1. Input plumbing: dispatch button *release*, fix Punch-FX stuck, `btn_fired=3` for SAVE/EDIT collisions, exit to HOME page, chain-gesture fix, one sequencer running at a time.
2. Track level/pan/track-id **per voice** (replace instrument-indexed `trk_of`).
3. Grid record only when REC on; keyboard notes pass through and set last note.
4. **Live record** (quantize + microtiming, K1–K4 → p-locks).
5. **P-locks**: hold step + turn knob, lock IDs, apply in `seq_on_fire`, "LOCKS FULL" toast; lock-only trig keeps note flag.
6. Slide glide, COND editing, FILL, copy/paste/undo gestures, sidechain page, BPM from encoder.
7. **Cartridge Bay persistence**: 2 slots × 3 sectors in raw data area below the ring, written only when stopped and silent, CRC verified, boot-load; extend `g_seq_persist` to a real flash-sector simulation.
8. Gate additions: live-record round trip, p-lock audible, level/pan audible, power-loss simulation.

### Stage E — Cleanup and budget (before new instruments)
Remove Easter eggs (needs `tests/eggs.c` updated deliberately), welcome screen already gone; reclaim SRAM (§5 #1–#3); doc truth pass (§7).

### Stage F — Phase 2b instruments, one at a time
Order: **ACID**, **SLAB**, **URCHIN**, **BUSH** last (with TWANG compression). Each must pass fuzz/CPU/stack/draw gates and a hardware check before the next.

### Stage G — Emulator parity and beta
Rebuild `dist/h1.rfm1` on a machine with `wasm-ld`; re-enable the emu gate; tag a beta.

## 7. Process fixes (stop the CI ping-pong)
- Add a **device-constants host build** (same `NLEV`, `SQ_*`, pool sizes as the device) to `run_gates.sh`; run `looper`, `persist`, `seq_*`, `poly`, `fuzz` on it.
- Add a `tools/prepush.sh` (all gates + `run_tests.sh` + grep for banned builtins `__sync_`/doubles).
- Work on feature branches; merge to `rebuild/main` only on green CI; tag hardware-verified builds; show the git SHA in the boot/PERF screen so a flashed build matches CI.
- New permanent gates: `g_cpu` (host cost proxy calibrated by your HUD readings), `g_dev_looper` (record 4 bars of 6 drums), `g_fx_switch`, `g_drum_headroom`, 2-core vs 1-core bit-exact with sequencer + 14 voices.
- Doc corrections: SQ_NLOCKS/NACTIVE (now 96/64, not 256/192), H1S7 is 8,482 B (not 24 KB), "Phase 1 not started", "base/ empty", `baseline.md` "140 known" (is 16), push policy, 3.6b–d = PARTIAL.

## 8. Hardware test protocol (what to send me)
On each of the 2-core and 1-core builds, `Hold GLO + EDIT` shows the HUD. Please write down (each value once settled): idle on COZY/ORBIT/HAUNT/KOI; BONK loop + COZY; BONK loop + 8-note ORBIT chord; BONK loop + KOI chord; 6 TILT hits fast. For each: `F`, `A avg/max`, `V`, plus the new `D`, `S`, `W`, overrun count, and whether you heard crackle.

## 9. Decisions only you can make
1. **Retire the stock looper** in favour of the new live-record sequencer? (recommended)
2. If 1-core turns out as fast as 2-core: **ship 1-core by default**? (recommended)
3. If we must cut polyphony to fit the CPU: **8 synth + 4 drum** acceptable?
4. Remove all 7 stock Easter eggs now (Phase 4 plan) — still yes?

## 10. Opus review: corrections and the final commit order

### Extra mistakes found in our own work
1. The first PERF HUD read the wrong voice table, so it showed `V0` while drums played (fixed in `7447321`).
2. **Real-time race in `seq_commit_pat`** (`seq.c:236-245`): the main loop can reuse the old pattern slot while the audio interrupt is still reading it. Editing while playing can tear a pattern.
3. Button *release* is never passed to the sequencer UI, so Punch-FX release and SAVE-hold protection are dead code.
4. Switching a track between drum and synth leaves old step data reinterpreted (drum lane bits become note numbers).
5. Two CI breaks in Turn 22 were self-inflicted (device flag leaking into the host build; FX lock breaking the stems test).
6. `tests/cores.c` never tests 14 voices or the sequencer on two threads.

### Plan corrections
- **FX fix must not re-break the stems test**: that test records 3 layers starting on COZY and fails if effects exceed 20%. Fix the root cause in `fx.c:325` (master dry signal still feeds reverb when per-track sends are active) instead of latching/zeroing FX.
- **Sequencer start/stop must go through the audio side** (`eng_post`), not call `voices[]` from the main loop; and `seq_commit_pat` needs a handshake before reusing a slot.
- **Cartridge Bay save is not power-safe as planned**: one copy is 8,482 B = 3 sectors, erase-then-write in place loses the slot on a power cut. Either shrink the blob to ≤ 8,192 B (2 sectors) with A/B copies, or use the old ring area (80 KB) for A/B. Saving also needs an 8.5 KB RAM buffer we do not have: **stream it in 256 B pages**.
- **SRAM "reclaim" can break the golden sound gate**: `rev_buf` → int16 (frees ~24 KB) changes reverb noise on every instrument; `ks_line` shrink changes TWANG/BARD. Needs a conscious re-record of FX-tail golden separately from dry-synth golden, with your ear approval. Retiring the looper frees ~6.9 KB (not 8).
- **Retiring the looper touches 11 C tests and 3 host scripts** (looper, song, v031, v040, songmode, eggs, cores, fuzz, persist, stems, looppower, export). That's a planned migration, not a delete.
- **Core-2 batching** (one hand-off per block) needs a per-voice parameter snapshot, since the shared job record holds only one part.
- More input bugs: Hold SEQ+ARP over 550 ms flips stock mode; Hold FX+key opens the FX page; black keys are dropped (BONK's 12 lanes need them).

### Final order of the next 10 commits (each: one feature, host gates + CI green, push to a branch)
| # | Commit | Accept | Rollback if |
|---|---|---|---|
| 1 | **Instrumented PERF HUD + build SHA.** Line 1: `F A avg/max O<overruns> V<active>/<cap> C`. Line 2: `D<draw ms> S<send ms> W<core-2 wait µs> K<core-2 stack free> B<KB/frame>` | gates + CI green; HUD readable | Flash > 556,988 B |
| 2 | **Remove size-compile (`SMALL`) from hot UI/present code**; recover bytes from cold code | draw gate 32/32, CI Flash | Flash over limit |
| 3 | **Revert the drum knee** | golden 774/774, poly, pools | — |
| 4 | **Sequencer real-time safety**: transport through audio side, slot handshake, clear stale gates, stop-mid-note release | new stop-mid-note gate + 2-thread test + seq gates | any seq/cores test fails |
| 5 | **FX isolation**: stop dry master feeding reverb when sends are active; FX unchanged on preset switch | stems check + new `g_fx_switch` | stems or golden fails |
| 6 | **Device-constants host build + 14-voice/sequencer two-thread test + `tools/prepush.sh`**; ship **1-core and 2-core builds to you** | all host + CI green; you send the HUD numbers | CI break |
| 7 | **Data-driven CPU/FPS fix** from your numbers (see Stage B contingencies) | golden + guard tests; hardware ≥50 FPS, overruns 0 | golden fails or hardware worse |
| 8 | **Input plumbing/UI safety** (release dispatch, no stuck FX, no page bleed, black keys, drum↔synth data clear, SEQ chain gesture) | expanded UI gate + stock UI tests | stock UI test regresses |
| 9 | **Per-voice track id/level/pan, live record, p-locks (UI + audible)** | golden + new plock/liverec/level gates | golden or pools regress |
| 10 | **Slide glide, conditions, FILL, copy/paste/undo, sidechain page**; then blob ≤ 8,192 B with paged A/B Cartridge Bay | new gates + CI Flash/SRAM | Flash/SRAM over limit |

### Top 3 project risks and how to retire them early
1. **Core-1 budget (audio + 21 ms panel flush) leaves no room for ACID/URCHIN/SLAB/BUSH.** Retire with commits 1, 2, 6, 7: get real D/S/W/O numbers, decide 1-core vs 2-core, calibrate a host CPU gate **before** more sequencer UI or any new instrument.
2. **Flash/SRAM ceiling (~2.6 KB spendable SRAM) and the golden gate fighting any reclaim.** Retire by migrating the looper tests and retiring the looper first, stream saves in pages (no extra RAM), and split FX-tail golden from dry-synth golden before touching `rev_buf`/`ks_line`.
3. **Host-blind real-time bugs.** Retire with device-constants host build, two-thread tests, build SHA on screen so every hardware test maps to one CI build.
