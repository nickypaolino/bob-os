# The pattern sequencer (STEP)

Hold **SEQ** to swap between LOOP (the loop recorder, unchanged) and STEP. STEP is a pattern sequencer
in the Elektron manner: eight tracks, trigs, parameter locks, conditions, micro timing and live recording.

## Why the old STEP mode was replaced

It was a single 64-step grid holding notes and velocities. A step could not carry its own sound, length,
chance or timing, there was one pattern, live playing could not be captured into it with automation, and
every note shared one length rule. The loop recorder is good at free-form playing and stays as it was.

## What there is

- 8 tracks, each with its own instrument, algorithm, knobs, ENV, LFO, level, pan, length (1 to 64) and
  speed (1/8X to 2X), so tracks can run polymetric.
- 4 patterns, queued at the end of the MASTER length, or chained.
- Trigs with up to 4 notes, velocity, length, micro timing (up to 23/24 of a step either way), retrig,
  slide and a condition (FILL, PRE, NEI, 1ST and their opposites, chances, A OF B).
- Parameter locks on the knobs, ENV, LFO, FX, level, pan and the instrument itself (a sound lock),
  384 to a pattern. Lock trigs change a sounding note without playing one.
- Live recording with or without quantize (SNAP on the SEQ page), knob moves recorded as locks.
- Step recording, copy, paste, clear and undo. Swing is SWING on the GLOBAL page.

## Controls

| To | Do this |
|---|---|
| Grid recording on or off | tap **REC** |
| Play, stop | **PLAY** |
| Live record | hold **REC**, press **PLAY**. Tap REC to end the take; it plays on |
| Step record | **SEQ + REC**. Keys write, **SELECT** moves the cursor, **EDIT** leaves a rest |
| Undo (again: redo) | **EDIT + SAVE** |

`EDIT + SAVE` puts the pattern back as it was before the last clear, paste or recording (live or step).
Grid edits made since then go back with it.

### In the grid

The sixteen white keys are one page of the track in hand.

| To | Do this |
|---|---|
| Add or remove a trig | tap it. A new trig takes the last chord played on the track |
| Lock a parameter | hold one or more trigs, turn **K1–K4**. Open ENV, LFO or FX first to lock those |
| Remove a lock | hold the trig and **EDIT**, turn that knob |
| Micro timing / pitch / sound lock | hold the trig, turn **SELECT** / **ALGORITHM** / **PRESETS** |
| Octave | hold the trig, **OCT − / +** |
| Lock trig (no note) | **EDIT** + the key |
| TRIG pages | tap **SEQ**: NOTE VEL LENGTH COND, then RETRIG SLIDE LEVEL PAN, then back |
| Track settings | a TRIG page with nothing held: LENGTH SPEED LEVEL MASTER, then PAN |
| Play notes without leaving | hold **SEQ** and play |

### The black keys, left to right

| Key | Held or tapped |
|---|---|
| 1–4 | Page 1–4. Pressing the page already shown follows the playhead again |
| 5 FILL | held: FILL conditions are true |
| 6 MUTE | + white 1–8: mute a track |
| 7 TRK | + white 1–8: select a track |
| 8 PTN | + white 1–4: select a pattern. Several in turn make a chain |
| 9 COPY, 10 PASTE, 11 CLEAR | + a step or a page key; + TRK for the track; with PTN held, + a pattern |

Outside the grid, **EDIT** + white 1–8 selects a track, **EDIT** + white 9–16 mutes, and **EDIT** +
black 1–4 selects a pattern.

### Also new, in both modes

| To | Do this |
|---|---|
| Move the FX for a moment | hold **FX**, turn **K1–K4** (ECHO, TIME, SPACE, TONE). They go back when you let go. A tap still opens the FX page. In STEP these are the pattern's FX; the move is not recorded |
| Clear one drum (STEP, BONK) | hold its key, then tap **EDIT**. It comes off every step of the track; **EDIT + SAVE** brings it back |
| LFO in time | turn LFO **RATE** past 100: 4 BAR, 2 BAR, 1 BAR, 1/2, 1/4, 1/8, 1/16. It starts with the transport; stopped, it runs at the tempo. A 1/4 RAMP on LEVEL pumps like a sidechain |

The limiter now lets go in about 50 ms (it was 100).

## Drum tracks (BONK)

A track whose sound is BONK shows a lane for each of its twelve drums. The black keys choose the drum, the white keys are its sixteen steps.

| To | Do this |
|---|---|
| Choose a drum | tap a black key, left to right: kick, snare, hat, open hat, clap, rim, low tom, mid tom, high tom, shaker, cowbell. The last key again: crash |
| Put it on a step, or take it off | tap a white key. Other drums on that step stay |
| Lock a step | hold the white key and turn a knob (the step's locks, velocity and conditions are shared by all its drums) |
| Mute a drum | **SEQ** held + its black key, in the grid or out. Muting the track (all drums) is as before |
| Page, FILL, MUTE, TRK, PTN, COPY, PASTE, CLEAR | **EDIT** + the black key |

## Chords

In the grid, on any track but a drum track: hold a step (or several), press **SEL**, let go, and play up to four notes together. They replace the step's notes; play again to change them. **SELECT** moves to the next or previous step, **SEL** (or SEQ, HOME, REC) finishes. New steps you tap afterwards get the last chord played.

In the grid, **SEQ** held for half a second changes to LOOP only when you let go, and only if you did nothing else with it.

## Solo, HOLD and key lights

- **Solo:** hold MUTE (in the grid) and press white keys 9-16 for tracks 1-8. Outside the grid: **EDIT + MUTE** black key. Solo is not saved.
- **HOLD** (KEYS page) lights SEL. Hold **SEL** to turn it off and let every note go.
- **SETUP > LEDS:** PLAYED, SEQ, SCALE, FULL, MEDIUM, LOW, 1-5 MED, 1-5 LOW (the last two light white keys 1, 5, 9, 13).

## What changed for someone used to 0.4

- A step holds **4 notes** (it held 8). An old step pattern comes across into pattern 1, a track to each
  instrument; chords of more than four notes keep their first four.
- **BARS** and **GRID** on the SEQ page are the loop's. In STEP use a track's LENGTH and SPEED.
- **SONG** parts are a LOOP feature now. In STEP, chain patterns.
- **LAYERS**, hold-REC clear and the hold-PLAY layer view are LOOP's; STEP has tracks and mutes.
- The effects in STEP belong to the pattern, not the instrument, so trigs can lock them.

## Inside

`core/seq.c` is the engine: all pattern changes happen on the audio interrupt, and the panel
(`core/ui_pattern.inc`) asks for them through the event queue. When the track in hand changes, the
interrupt asks for its sound and the main loop puts it on the panel before the next frame, so a picture
is never drawn across two instruments.

Patterns live in RAM (about 5.9 KB each, plus one for undo): a step is 9 bytes and a lock 3. On the
device they are saved to their own two flash slots at 0xB8000 and 0xC0000, under the loop's ring
(`app/app.c`): records are appended with the header written last, and a slot is erased only while nothing
sounds. The simulator (rfm1) and host ports do not keep them.

To make room, `app/app.c` draws its screen bands in the platform's canvas (used otherwise only by the
update, restore, crash and safe-mode screens), and the three big picture buffers (KNOT's, LAVA's and
INK's) share one, cleared when the instrument on screen changes.

The workflow ideas follow Elektron's sequencers and
[LOOM-8](https://github.com/charlesvestal/fm1-loom); no code was taken from either.

## Not yet verified

This has been built and tested on a computer only, and never run on an FM-1. What it costs in audio time
with eight tracks, and whether the flash saver survives power cuts on hardware, are open. Whether it fits
the app slot and RAM is for the device build (CI's `firmware` job) to say. `tests/pattern.c` covers the
sequencer, `tests/banksave.c` runs the flash saver from `app/app.c` against a pretend flash with the power
cut mid-save, and `tests/fuzz.c` feeds the pattern loader junk.
