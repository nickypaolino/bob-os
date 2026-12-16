# Outside review brief (2026-12-16)

Read this file first. It is meant to be enough to choose what else to open.

## The product
h1 is custom firmware for the M-VAVE FM-1, a small groovebox: keyboard, 4 knobs (K1-K4), PRESETS, SELECT and ALGO
knobs, a few buttons, a 240x240 screen. Chip: JieLi AC79, two cores. C, no heap, very tight SRAM and Flash
(limit 556,988 B; 942422f was 549,548 B). The goal is to turn the stock firmware into a Digitakt-style 8-track
sequencer with good instruments. One owner, who tests on the real device.

## What is where
- Branch `rebuild/film`: the sequencer plus the new FilM instrument. Review this one.
- Branch `rebuild/main`: the sequencer without FilM. It has one fix `rebuild/film` lacks: `422ef53`
  (a pending SAVE keeps the slot it was asked for).
- Three song-loading fixes are local only, so you cannot see them; do not report these: loaded echo/reverb levels
  out of range; junk data with a high generation number stopping later saves loading; store size/count asserts.

## Status
- Built, host-tested, CI green. **Not hardware-tested:** the second review's fixes, per-track sounds, FILL, saving
  to Flash, and FilM. Host tests passing does not prove device behaviour.
- The old LAYERS loop and step sequencer still exist beside the new one. They are to be deleted once the owner
  trusts live record and saving (MASTER_PLAN.md, Step 5). Do not spend the review on the old loop.
- Known open: a step's knob locks apply to every sounding voice of its track until the next trig; sequencer CPU
  load unmeasured on device; CPU guard not wired on device; drum voice stealing policy; drum lanes on one step
  share velocity, length and condition; no per-track envelope/LFO; no Live Erase or MIDI live record.

## Controls (new sequencer)
Double-tap SEQ: enter/leave. SELECT: track (8 tracks). PRESETS: instrument (on a track with notes it moves to
another track). PLAY: start/stop. REC tap: step writing on/off (opens OFF, keys just play). Hold REC + PLAY: arm
live record. White keys: steps. Black keys: drum lanes. Hold step + knob: parameter lock. EDIT: grid/sound page.
SEL: tracks (level, pan, reverb, delay). SEQ: patterns. FX: effects. HOME: back to grid. Hold REC 1 s: clear.
Hold REC + EDIT: undo. Hold step + OCT-/OCT+: copy/paste. Hold ARP: FILL (tap: ARP page). Tap GLO x4: tempo.
SAVE: songs (two slots).

## Files, in reading order (stop when you have enough)
| Order | File | About | Rough tokens |
|---|---|---|---|
| 1 | docs/rebuild/MASTER_PLAN.md | plan, open items, budgets | 4k |
| 2 | docs/rebuild/OWNER_REQUIREMENTS.md | locked decisions | 3k |
| 3 | core/seq.h, core/seq.c | sequencer engine and save format | 16k |
| 4 | core/ui_seq.h, core/ui_seq.c | sequencer UI and gestures | 19k |
| 5 | core/inst_film.c, docs/rebuild/FILM_PLAN.md | new 4-op FM instrument | 8k |
| - | core/synth.c (30k), core/ui.c (19k), app/app.c (11k) | **search, do not read whole** | |

**Do not open:** core/smp_data.c and core/plunk_data.c (sample data), docs/rebuild/HANDOFF.md (long history),
docs/rebuild/COMPLETE_ARCHIVE_CLAUDE_AUDIT.md, `base/` (vendor SDK submodule), `dist/`, `build/`.
docs/rebuild/REVIEW_OPUS*.md are earlier reviews: form your own view first, then check them only to avoid repeats.
