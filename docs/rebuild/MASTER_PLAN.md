# h1 master plan

This is the one plan. It merges [REVIEW_OPUS.md](REVIEW_OPUS.md) and [DRUM_LANES.md](DRUM_LANES.md), with duplicates removed. Where it disagrees with STATUS_AND_PLAN.md or older "DONE" notes, follow this.

**Status:** Steps 0, 1 and 2 are built and merged, awaiting the hardware test (HANDOFF Turn 37). Not done: 1.6 (chain screen lag, needs HUD `D`/`B` readings) and the assert half of 1.5. MIDI keyboard notes are not live-recorded yet.

**2026-12-16 (HANDOFF Turn 39):** Step 2.5 (second review fixes), Step 3 (3.1-3.8) and Step 4 (4.1, 4.2) are built, host-checked and pushed; **none of it is hardware-tested**. Steps 0-2 are built; the second review ([REVIEW_OPUS_2.md](REVIEW_OPUS_2.md)) found N1-N9 in them afterwards. Next: the owner's big test.

The third review ([REVIEW_OPUS_3.md](REVIEW_OPUS_3.md)): R1 (flash) fits; R2-R9 and R12 (weak gates) fixed the same day; R10 and R11 are open.

**Open from review 3:** R10 (a trig's locks apply to every sounding voice of its track until the next trig; needs the lock captured per voice). R11 (CPU per block up about 17-28 % on the host; check the PERF HUD on a dense pattern). Smaller: FILL is on from ARP down, so a tap for the ARP page is a short FILL; Euclid PROB writes conditions the COND knob does not list; the first slide after a restart glides from the last run's note; a track paste takes the source as it is at paste time; "NOT ALL FIT" replaces the paste toast; "UNDONE" does not say which pattern; LIVE knob recording uses step slots (64 a pattern) on empty steps it passes; a shared instrument's sends are taken before its post.

**Open (not built, or waiting for the owner):** N9 (the CPU guard is dead on the device: nothing calls `h1_load`); N10 (drum stealing policy); N3 (shared drum-step attributes); N8 (black keys differ in KEYS and LIVE); **PRESETS on a track with notes: swap the instrument in place (OWNER_REQUIREMENTS §8.1) or hand off to another track (what is built now)?** — ask once, record the answer in §8.1.

**After the first hardware test (HANDOFF Turn 38):** 1.6 is closed (lag gone). Track solo and pattern copy are in. Added: **one player at a time** (the new sequencer stops the old loop). Added to Step 3.2: change a drum\'s tone (kick) from the sequencer. Added to Step 6: repeated drum hits sound slightly different (look into, optional).

## The rule that removes the confusion

**The old LAYERS loop is being retired** (owner: yes). The new sequencer replaces it, in this order:

1. Live record into the new sequencer works.
2. The new sequencer can **save** (today only the old loop survives power-off, so the loop cannot go first).
3. The owner plays with both for a while and agrees.
4. The old loop and old step sequencer are deleted.

So: **build nothing new for the old loop.** Fix it only if it breaks, or if it breaks the new sequencer while both exist.

## Step 0: in progress now

| What | Source | Who |
|---|---|---|
| Live record (Hold REC + PLAY) | owner | builder agent |
| Drum lane mute on TRACKS (black keys, same as track mute) | owner, review 3.1 | builder |
| PRESETS never carries notes to another instrument | owner, D4, design (b) | builder |
| Hold REC clears lane or track | owner, review 3.3 | builder |
| Drum pitch: lane plays at 60 + lane, not 36 + lane | D1 | builder |
| FX, ENV, LFO, GLO, ARP open from the sequencer | owner, D11 | builder |
| Black keys select lanes, quick second press previews | owner, review 3.4 | builder |
| Correct drum lane names | owner, DRUM_LANES | builder |
| Follow the device TEMPO (stuck at 120) | D2 | quick-fix agent |
| 32+ step tracks and slow tracks play in full | D3 | quick-fix agent |
| EDIT + step no longer deletes the note | D5 | quick-fix agent |
| Track sends stop with the sequencer | D8 | quick-fix agent |
| Stopping the sequencer leaves the loop's held notes alone | D10 (only matters until Step 5) | quick-fix agent |

**Finish Step 0:** merge `rebuild/quick-wins` into `rebuild/main`, run all gates and tests, push, then one hardware test covering everything above.

## Step 1: make the sequencer trustworthy

| # | Change | Source | Done when |
|---|---|---|---|
| 1.1 | Queue the next pattern while playing: tap = plays at pattern end. The screen stops snapping back to the playing one. | D7 | B plays, tap C, C follows |
| 1.2 | Show "STEPS FULL" instead of doing nothing (64 used steps per pattern, all tracks together). | D9 | toast on the 65th |
| 1.3 | Undo commits its result. Euclid keeps lock-only steps and steps beyond its length. Fix the SRAM comment in seq.c (real: 11.9 KB). | D12 | gates |
| 1.4 | Add the missing checks: drum live = sequenced sound; LEN 32 fires step 17; instrument change keeps data; EDIT-hold keeps the note; tempo follows; sends reset; pattern commits between every audio block while playing. | review 3.12, D1 gap | all in `run_gates.sh` |
| 1.5 | One-line comment and an assert: pattern publishing assumes audio and UI share core 1. | review "Races" | in code |
| 1.6 | Chain screen key lag: read HUD `D` and `B` on that screen first, then fix. Each knob notch also rebuilds a 1.7 KB pattern copy. | owner, D12 | measured, then fixed |

**Races:** the Opus review found no live bug (audio and UI share core 1; core 2 never touches the sequencer). This replaces the older "real race" claim. 1.4 and 1.5 keep it that way.

## Step 2: getting around

| # | Change | Source |
|---|---|---|
| 2.1 | (owner approved) **Double-tap SEQ** enters and leaves the new sequencer, replacing Hold SEL + SEQ. A single tap still opens the old SEQ page (it waits about 300 ms), hold still switches LOOP/STEP. | owner, design (c) |
| 2.2 | SELECT knob picks the track (T1-T8) inside the sequencer. | design (c) |
| 2.3 | The instrument you play follows the selected track, so keys preview its sound. | design (b) |
| 2.4 | Hold SEQ + ARP currently opens Euclid from anywhere: check stock does not use it, else limit it to the sequencer. | D11 |

## Step 2.5: second review fixes (built 2026-12-16, not hardware-tested)

| # | Change | State |
|---|---|---|
| N1 | One transport: PLAY anywhere stops the new sequencer; the old loop's record and play are refused ("SEQ PLAYING"); PLAY and REC LEDs follow the sequencer (REC solid = writing steps, blinking = LIVE, slow blink = ARMED). | built |
| N2 | A held REC clears only on release; PLAY or another button keeps everything. | built |
| N4 | One echo and reverb set for the sequencer, whatever track is picked, playing or stopped. | built |
| N5 | **Decided (owner): the sequencer opens with REC off** (KEYS; keys only play until REC is tapped). | built |
| N6 | HOME goes back to the grid from TRIG, EUCLID, TRACKS, PATTERNS, SOUND, SIDECHAIN, SONGS; HOME on the grid leaves. | built |
| N7 | Help lines name only real gestures, fit the screen, use only the font's glyphs (checked by a gate). | built |
| N9 | Call `h1_load` so the CPU guard works on the device. | **open** |

## How tracks work

Eight tracks. A new pattern starts with T1 BONK, T2 TILT, T3 PLUNK (drum tracks) and T4 LAVA, T5 COZY, T6 ORBIT, T7 TIDE, T8 PIP. PRESETS changes the instrument (on a track with notes it moves to another track instead of overwriting them: see the open question above); ALGORITHM changes that track's kit or algorithm. BONK, TILT and PLUNK share 6 drum voices; all other instruments share 8 synth voices. Each track has its own level, pan, sends and four sound knobs, and each drum lane can have its own four (16 such own sounds a pattern). Envelope, LFO and ARP are still per instrument, not per track. Echo and reverb are one set for the whole sequencer.

## Step 3: finish the Digitakt core (3.1-3.8 built 2026-12-16, not hardware-tested)

Order matters: 3.1 before 3.2, 3.2 before 3.3.

| # | Change | Source | Cost / risk |
|---|---|---|---|
| 3.1 | Each voice knows its track, so level and pan work and two tracks on one instrument stop sharing sends. | D8 long-term, STATUS plan | medium |
| 3.2 | A sound per track (4 knobs), edited on a SOUND page (EDIT toggles GRID / SOUND). Built as voices grouped by track, with per-drum-lane knobs as well (change the kick alone). Envelope and LFO per track: not built (needs Step 5's freed layer slots). | review 3.2, D11 | built |
| 3.2b | Per-lane tune as an octave offset: not built; a lane's own four knobs cover the kick's tone. Revisit if TUNE's range is not enough. | review 2 item 5 | open |
| 3.3 | P-locks: hold a step, turn a knob; also captured in live record. "LOCKS FULL" message. | owner brief | medium |
| 3.4 | Slides that audibly glide; trig conditions editing; microtiming and swing checked by ear. | owner brief | medium |
| 3.5 | FILL: hold ARP inside the sequencer (tap still opens the ARP page). The Mutate gesture in Step 6 needs another button. | review 3.6 | built |
| 3.6 | Undo / redo: hold REC + tap EDIT. Copy / paste: hold a step, OCT- / OCT+; on TRACKS, OCT- / OCT+ for a whole track. | owner brief, review 3.3 | built |
| 3.7 | **Sidechain screen**: threshold, ratio, release, mix, source T1. The sound engine already exists. | owner MUST, review 3.5 | half day, low |
| 3.8 | Tap tempo (tap GLO 3-4 times), after D2. | review 3.7 | built |
| 3.9 | Drum stealing policy (N10): protect the kick while loud, closed hat chokes open, steal the quietest. | review 2 | open |
| 3.10 | "SHARED" badge on drum steps with more than one lane (N3, until per-lane steps). | review 2 | open |
| 3.11 | Live Erase (hold REC + hold EDIT) and live record from a MIDI keyboard. Note: hold REC + **tap** EDIT is now undo. | spec, review 2 | open |

## Step 4: saving (built 2026-12-16, flash writes not yet proven on hardware)

| # | Change | Source |
|---|---|---|
| 4.1 | Packed save format (H1S8): one record per used step, lock, own sound and edited Euclid lane. A full song fits two 3,584 B parts. The old raw format (about 8,530 B) never fitted a store object and was never written. | D6 |
| 4.2 | SAVE inside the sequencer opens SONGS: two slots, each two banks with CRC, written only when asked and stopped, from the main loop; the newest song loads at start. Store objects at 0x98000..0xA7FFF. | D6, owner brief |

Only what was saved to a slot survives power-off. Loading from the Cartridge Bay is not built (the SONGS screen does it).

## Step 5: retire the old loop

| # | Change |
|---|---|
| 5.1 | Owner confirms live record and saving work well enough. |
| 5.2 | Move the tests that use the old loop, then delete the loop and old step sequencer. Frees about 6.9 KB SRAM and 8-12 KB Flash. |
| 5.3 | A single SEQ tap now enters the sequencer; the old SEQ page (tempo, meter, click) becomes its settings screen. |
| 5.4 | The loop's mute/solo/level live on the TRACKS screen. |

**Dropped by this step, kept here for the record:**
- Re-voicing a recorded loop layer with ALGO (design (a); owner's earlier follow-up). In the new sequencer it comes free: ALGO changes the track's sound and the notes stay. Build the loop version (hold the layer key + turn ALGO, about 30 lines) only if the loop is kept after all.
- Running loop and sequencer from one clock and starting on the loop's bar line (design (d)): the clock part is D2; bar-line start only if both live on long.

## Step 6: once memory is freed

| Item | Source | Note |
|---|---|---|
| 96-128 steps per pattern (about 2.5 KB per +32) | D9 | |
| Per-lane drum steps (N3 proper: each lane its own velocity, length, condition) | review 2 | after Step 5 |
| Beat-repeat punch on white keys 5-8 with FX held (about 11 KB audio buffer) | review 3.9 | SRAM risk |
| Mutate: hold ARP + K1 flips a few drum steps each loop | review 3.8 | low risk |
| Accent: a per-step louder/softer toggle for 303-style lines | review 3.10 | small |
| Note entry for synth tracks is live record; K1 for fine edits | review 3.11 | no work |

## Step 7: instruments and release

ACID, then SLAB, URCHIN, BUSH, one at a time, each passing checks and a hardware test. Before them: reclaim memory (reverb buffer, string buffers, TWANG sample compression). Then rebuild the web emulator and tag a beta.

## Later list

- Settings hub (owner MUST, design together).
- Punch-in effects 8-10.
- Owner check still open: do Euclid edits change the whole mix?
- Rebuild the web emulator earlier than Step 7 (it is the owner's beta tool; `dist/h1.rfm1` is stale).

## Next review round

- **Loud click when powering off**, even at low volume (owner, minor). Compare with stock (stock-ab) first: review 2 found no firmware path.
- Review the builder's and quick-fix agent's changes.

## Budgets to watch

About 2.6 KB SRAM is spendable until Step 5 (the sequencer itself holds about 12,000 B). Flash sits near the 556,988 B limit: Steps 3 and 4 only fit after the pictures' helper drawing code was built small (942422f: 549,548 B, 7,440 B spare). CPU risk is voice load, not the sequencer.

## Reference: drum lanes

Lane number = drum type for every kit. Labels before the fix were wrong on 9 of 12 lanes. Lane 5 (mid tom) is dropped from the 11 black keys on all kits: it is the least distinct, and on PLUNK it is always a re-pitched copy of a neighbour, so no unique sound is lost. "TM1" was the closed hat, so it stays. If you want three toms back, the alternative on BONK/TILT is to drop the shaker.

| Black key | F#3 | G#3 | A#3 | C#4 | D#4 | F#4 | G#4 | A#4 | C#5 | D#5 | F#5 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Lane | 0 | 2 | 3 | 6 | 10 | 4 | 7 | 1 | 8 | 9 | 11 |
| BONK / TILT | KICK | SNR | CLAP | CHH | OHH | LTOM | HTOM | RIM | SHKR | COW | CRSH |
| PLUNK WORLD, TAPE | DUM | FRAM | ZILL | SHKR | BEL2 | LOG | BAL2 | TEK | BELL | AGGO | GONG |
| PLUNK HANDS, TINY | TMBA | QNTO | CLAP | CABS | CAJN | TMB2 | BNG2 | CLAV | SHKR | COW | TAMB |
| PLUNK HALL | BASS | SNR | SLAP | TRI | TRIO | TIM1 | TIM3 | STIK | WOOD | CHIM | CYM |
| PLUNK SHOP | CAJN | BRAK | SLAP | CHH | ANV3 | BRK2 | ANV2 | WOOD | CABS | COW | BRK3 |
| PLUNK CHIME | MBR1 | MBRA | ZILL | TRI | BELL | CHM1 | CHM3 | GLK1 | GLK2 | GLK3 | GONG |

PLUNK DICE plays a random sample on every hit: show `RND`. Code evidence, pitch maths and the per-lane descriptions are in [DRUM_LANES.md](DRUM_LANES.md). Sounds were judged from the code, not by ear.
