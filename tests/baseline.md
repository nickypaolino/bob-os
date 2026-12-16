# Phase 0 gate baseline: stock H1 v0.4.0 (144e131)

Run: `tests/run_gates.sh` (≈50 s, macOS arm64, Apple clang 21, `-O2 -ffp-contract=off`). Result on stock:
**1801 PASS, 140 KNOWN-STOCK, 0 NEW-FAIL, 1 SKIP (flash, no AC79 toolchain).**
Known-stock failures are recorded with their stock value in `known_stock.txt` (ceiling; +2% tolerance). A known item that gets worse is a REGRESSION; any other FAIL is NEW. Nothing in stock was changed to make a gate pass.

| Gate | Result on stock | Reference numbers |
|---|---|---|
| Silence/crackle (`g_silence`; 129 inst×algo, 1 s hold + 10 s idle, last 2 s measured) | **16 known-stock fails: COZY (all 8 algos) fails RMS and step** | COZY RMS −49…−68 dBFS (limit −90), max step ≈0.003 (limit 1e-3). DC passes everywhere; the 15 other instruments are silent. COZY is not silent 9 s after release (a sustained/long-tail voice, not a bug in the gate). |
| Poly headroom, post-limiter (`g_poly`) | PASS 387/387 | peak ≤ 0.9 FS ceiling, no NaN, no jumps |
| Poly headroom, **pre**-limiter (`g_poly_pre`: a build-dir copy of synth.c with limiter/softclip removed) | PASS. Changed in step 1.3: gate is now limiter reduction <= 12.5 dB (stock worst 11.99 dB, TWANG/2); raw peak is INFO. The 124 known-stock entries were removed. | worst TWANG/2 2.78 FS, TILT/6 2.76 FS. Only COZY/7 (0.77) and a few others pass. Stock relies on its limiter by design; the pre-limiter gate is kept as the ceiling to compare against. |
| Fuzz (`g_fuzz`; 129 combos × 5 knob corners × vel 1/64/127 × notes 12–120 step 6; `FUZZ_FULL=1` for all notes) | PASS 387/387 | 0 non-finite raw samples, 0 NaN in mix, clip < 0.1 % everywhere. ~35 s |
| Live vs sequencer parity (`g_parity`; key path vs SEQ STEP, 4 velocities, first 4096 audible frames hashed) | PASS 516/516 | bit-identical. Each path runs in a fresh process because `h1_init` does not reset every engine static (see notes). |
| Core-2 stack (`stack_gate.py`; clang `-fstack-usage` + LLVM call graph from `voices_job` through every `*_render`) | PASS | **528 B** (limit 2,000). Largest render frames: BARD/TWANG 400, ORBIT 240, BONK/HAUNT/TILT 224. Host arm64 frames are a proxy for the JieLi target. |
| Draw time (`g_draw`, baseline `draw_baseline.txt`; fail > 1.5× baseline, machine-calibrated) | PASS 32/32 | host µs mean per draw: PLUNK 261, KOI 268, TURBO 175, COZY 131, BONK 124, TIDE 117, URCHIN 111, BARD 109, TILT 107, LAVA 99, KNOT 85, HAUNT 81, ORBIT 72, TWANG 35, PIP 31, INK 23. Full `h1_frame` also recorded. |
| Persistence fuzz (`g_persist`, ASan+UBSan) | PASS | state blob 3,344 B: 9,756 loads (every truncation, 400 random, 6,000 mutations, 0xFF/0x00); 5,966 accepted, 3,790 refused, no crash/hang/NaN, valid blob round-trips. Loop blob (644 B sample): 3,440 loads, same result. |
| Flash size (`tools/check_size.sh`, called from `build.sh`; limit 581,564 − 24,576 = **556,988 B**) | **SKIPPED here** (no AC79 toolchain, `base/` submodule empty) | Logic tested with synthetic images (530,000 B passes, 557,000 B fails). Per the blueprint stock is ~526,284 B (55,280 B free) [HW-UNPROVEN, not measured]. Assumes the image is `app/build/h1*.bin` or `.fwsc`; set `FLASH_IMAGE` if the real artifact differs. |
| Emu/host PCM parity (`emu_parity.mjs` vs `emu_ref.c`, 16 instruments, notes + release tails, via rfm1's int16/MASTER path) | PASS 16/16 segments | bit-identical. Tests the **committed `dist/h1.rfm1`**; there is no `wasm-ld` here, so it cannot be rebuilt from the tree. If `wasm-ld` exists, `run_gates.sh` rebuilds it first. |

## Notes / limits
- `h1_init()` doesn't reset every static (osc/LFO/FX state carries over), so two runs in one process differ. Gates that compare runs use fresh processes. Not changed (engine code is off-limits in Phase 0).
- The engine limiter lives inside `h1_render`, so "pre-limiter" is measured on a patched build-dir copy; source is untouched.
- Silence "step" metric uses the final 2 s of the 10 s idle; thresholds are the blueprint's.
- Not covered (no stock equivalent): algorithm level match vs stock reference (needs Phase 2a), per-voice CPU cap and the 70 % budget (needs device calibration), sequencer-specific checks (Phase 3). Draw gate numbers are host-only.
- Update known-stock only on stock: `tests/run_gates.sh --record-known` / `--record-draw`.

> Handoff for the next agent (status, findings, next steps, gotchas): [docs/rebuild/HANDOFF.md](../docs/rebuild/HANDOFF.md)

Golden gate: `g_golden` (774 items, tests/golden_stock.txt, `--record-golden` on stock only). Verified deterministic across runs and that a 0.01% gain change fails all 774.

Per-instrument pre-limiter baseline: tests/poly_pre_baseline.txt (peak per instrument/algo on stock; fail if >5% above). Re-record with `tests/run_gates.sh --only poly --record-draw` on stock (the draw flag also re-records the baseline).

**2026-12-16 (rebuild/film):** TILT was removed and FilM (`FILM`) took slot 14. On purpose, and only these lines:
`golden_stock.txt` 48 TILT -> 48 FILM, `poly_pre_baseline.txt` 8 TILT -> 8 FILM, `draw_baseline.txt` 1 TILT -> 1 FILM.
TILT's numbers in the rows above are history. New gate `g_film` (docs/rebuild/FILM_PLAN.md section 3b).
