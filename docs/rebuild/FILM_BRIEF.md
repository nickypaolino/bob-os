# FilM: brief for the Opus review and plan (branch rebuild/film)

## Owner decisions (2026-12-16)
- New instrument **FilM**: 4-op FM (prototyped as URCHIN FM, then EEL). Reel-to-reel visuals later; design is a separate round.
- FilM **replaces stock TILT**. FM quality outranks keeping three drum machines. Stock URCHIN stays.
- Build on the side on `rebuild/film`; merge into `rebuild/main` only after the owner's sequencer test (build 942422f) passes.
- Owner likes the current sounds as a starting point. Order: remove TILT first, then the DSP, then integrate.
- Opus reviews completely, fixes the earlier mistakes, writes the plan, works out the DSP math; development starts once the plan exists.

## Material
- `prototypes/eel/eel.c` (host prototype, audit fixes applied; render: `cc -O2 eel.c -o /tmp/eel -lm && /tmp/eel DIR`).
- `prototypes/film/film_mockup.html` (screens and how it works). `prototypes/urchin/` is the pre-audit version.
- `docs/rebuild/MASTER_PLAN.md`, `HANDOFF.md` Turn 39, `REVIEW_OPUS_2..4.md`.

## Draft plan to check (written without reading the code; may be wrong)
1. Remove TILT from the build (and from the sequencer's drum handling), measure flash/SRAM.
2. Rewrite the inner loop: block-rate envelopes, integer phase + table sine, 4 voices, unison only for 1-2 notes.
   Audit estimate: about 150+ cycles per voice-sample as written, too slow. Host measurement only.
3. FilM in TILT's slot with a plain screen; 4 knobs RATIO DEPTH FEEDBK DECAY; ALGO = 8 sounds.
4. Gates: pitch, level, clicks, chords, CPU, memory. Changing TILT's golden references is intentional; say which.
5. Owner device test, then visuals.

## Known weak points to resolve
- EEL changes were not re-measured after the audit (chord peaks, FEEDBK effect, PAD level read only in its attack).
- Per-operator DX editing was asked for in OWNER_REQUIREMENTS but the prototype fixes it per sound.
- Saved songs and loops store the instrument index: what TILT data does after the swap.
- No local AC79 toolchain: only CI builds the firmware; CPU is only measurable on the device [HW-UNPROVEN].

## Rules
Never touch /Users/nickpaolino/Documents/bob-os. Do not edit golden/baseline/known_stock files to turn red green.
Do not push to rebuild/main or main. git needs the sandbox disabled. tests/run_tests.sh cannot run locally (no PIL).
