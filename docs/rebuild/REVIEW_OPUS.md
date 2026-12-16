# h1 rebuild review (snapshot fb70480)

Scope read: HANDOFF START HERE + turns 31-36, OWNER_REQUIREMENTS, STATUS_AND_PLAN (skimmed), core/seq.[ch],
core/ui_seq.c, the sequencer/mixer parts of core/synth.c, the button/key/encoder paths of core/ui.c,
inst_bonk/tilt/plunk, app/app.c audio path, tests/gates/g_seq_audio.c. Not read: fx.c in depth (punch passes on
hardware), gfx.c, other instruments. Host experiment: scratchpad `exp/t.c` links core/seq.c alone.
Tags: [V] verified in code or by experiment, [I] inference, [HW] needs the owner's ears.

## 1. Real defects, ranked by what the owner hears or feels

### D1. Every sequenced drum is 10 semitones low (24 on TILT CLICK / PLUNK CHIME) [V]
synth.c:1857 `note = 36 + i`; the drum instruments tune by octave from 60 (bonk.c:104, tilt.c:127, plunk.c:110).
Live keys play from 53 (ui.c:552), so the same drum sounds 10 semitones lower from the sequencer. The low tom
lands at 49 Hz and reads as a kick ("OHH sounds like a kick"). This is the AG defect "BONK sounds different live
vs sequenced" (OWNER_REQUIREMENTS section 1) back again. Fix: `note = 60 + lane`. Gate gap: g_seq_audio parity
covers LAVA only; add a BONK lane-0 live-vs-seq hash check. Labels are wrong too: see drums.md.

### D2. The sequencer always runs at 120 BPM [V]
seq.c:81 sets `bpm = 120`; nothing in the UI writes `pat->bpm` (grep); seq.c:1000 clocks from it, and
synth.c:1851 sizes gates from it. TEMPO (`st.glo[0]`) drives the LAYERS loop, the echo sync and the click
(synth.c:2035). Scenario: TEMPO 100, a LAYERS loop and the new sequencer play together. They drift apart and
the echo repeats are out of time with the sequencer. Fix: clock seq_advance_frames from `st.glo[0]` (one source
of tempo; drop `pat->bpm` or keep it only as a saved per-pattern value copied into glo when the pattern loads).

### D3. Pages 2-4 never play, and slow tracks are cut short [V, host experiment]
The master length `mlen` defaults to 16 (seq.c:79) and `mpos` wraps there (seq.c:966). A track with LEN 32
plays steps 1-16 only. A 1/2-speed track with LEN 16 plays steps 1-8 only (experiment: only steps 0 and 4 of
0/4/8/12 fired). `mlen` can only be changed with K4 on a synth track (ui_seq.c:584); on a drum track K4 is
the lane. Scenario: the owner fills page 2 of a BONK track and it never sounds. Fix: drop the master length as a
user setting for now. Make the pattern loop the LCM of track lengths × speeds, capped at 64 x 4 x 24 ticks,
or simply `max(len*speed)` and let shorter tracks wrap (Digitakt's INF mode). Add a gate: LEN 32 fires step 17.

### D4. Changing a track's instrument reinterprets its steps: garbage low notes, clipping [V]
SeqStep.d is a union (seq.h:73-76). `seq_track_set_inst` (seq.c:301) flips `is_drum` and keeps the steps.
For BONK to COZY, a kick+lane-1 step (`lane_mask` 0x0003) becomes `notes[0]=3`, i.e. MIDI 2, a sub-audio
note into COZY. That is the owner's "corrupting the sound, clipping". Going the other way, note bytes become random
lane bits. A synth-to-synth swap keeps the notes, which the owner also does not want. Minimum fix today: clear the
track's steps (`seq_step_clear` 0..63) whenever `is_drum` changes. Real fix: see design question (b).

### D5. Hold EDIT + a step key wipes the note on that step [V]
ui_seq.c:526-527 `stp->flags = SQF_LOCK` replaces SQF_NOTE. On a drum step all lanes go silent, because the
mask stays but the NOTE flag is gone. Scenario: the owner holds EDIT on a kick to change its velocity, and the
kick disappears. Fix: `if (!(stp->flags & SQF_NOTE)) stp->flags |= SQF_LOCK;` (only an empty step becomes
lock-only).

### D6. The new sequencer is lost at power-off, and its blob is over budget [V]
`seq_save_blob` has no caller (grep core/ app/). sizeof(SeqPat) is 1,728 B, so the payload is 4 x 1,728 + 18 +
1,536 (Euclid) = **8,466 B, above the 8,192 B plan limit** (measured with the host compiler; every field is
u8/u16, so the device layout should match [I]). Fix: write a compact format with one record per used step and
lock (12-16 B each: a full 8-track kit is about 1-2 KB), and do not save `euc_ui` (rebuild it from the steps, or
keep 4 B per lane only for lanes that were edited). Save on SAVE only while stopped, or in pages between audio
blocks. Never write flash from the ISR.

### D7. While playing you cannot choose or edit any pattern except the one playing [V]
ui_seq.c:404 sets `uisq.pat = seq_cur_pat()` on every frame while playing. On the chain screen, a tap without SEQ
(ui_seq.c:514) only sets `start_pat`, and `next_pattern_of` ignores it when `chain_len == 0` (seq.c:811-817).
Scenario: B plays, the owner taps C to queue it, and nothing happens. The screen snaps back to B. Fix: queue
semantics (tap = play next at the end of the pattern: set a `next_pat` byte read in tick_one). Keep `uisq.pat`
as the edit target, show the playing pattern separately, and follow it only if the user has not picked one.

### D8. Track sends leak to the instrument in hand and outlive the sequencer [V]
`trk_of[]` is per instrument (synth.c:1822). Every fire sets the instrument's track and the track's sends
(synth.c:1843-1845). Nothing resets them when the sequencer stops. Scenarios: (1) T5 COZY has REV 80; the owner
stops the sequencer and plays COZY by hand, and it still gets the 80 send. (2) Two tracks on the same instrument
share one bus, and the sends of whichever track fired last apply to both. Fix: on stop, zero `trk_send` and
`trk_of`. Long term, key the buses per voice (`voice.trk`), which also unlocks per-track level and pan (open item).

### D9. 64 steps per pattern across all 8 tracks, and it fails silently [V]
SQ_NACTIVE = 64 (seq.h:18). `seq_step_get_mut` returns NULL when the pool is full, and every UI caller ignores it.
Three drum tracks with 16 steps each plus one synth track with 16 steps already fill the pattern; the next key
press does nothing. Fix now: toast "STEPS FULL". Later: 96-128 once the looper is retired. Each step costs
13 B x 6 copies (5 pool + undo), about 2.5 KB per +32 steps.

### D10. Stopping the new sequencer also cuts the held notes of the LAYERS loop [V code, I audible]
synth.c:2080 releases every voice with `seq` set, and the stock loop also starts its voices with seq=1
(synth.c:871, 1106). A long pad in the loop is cut when the new sequencer stops. Fix: a separate flag (`v->sq3`)
for voices from the new sequencer, which is also what the sq_gate loop should check.

### D11. Buttons and knobs the sequencer swallows (owner-reported, confirmed) [V]
ui_seq_button returns 1 for every button (ui_seq.c:481), so LFO/ENV/FX/ARP/GLO do nothing inside it. Fix:
those buttons leave the sequencer (mode = NONE) and fall through to the stock handler. ui_seq_encoder swallows
SELECT (unused) and K1-K4, so the sound cannot be tweaked inside the sequencer (see section 3, item 2).
Black keys: `wi < 0` returns 1 (ui_seq.c:495). Hold SEQ + ARP opens Euclid even outside the sequencer
(ui_seq.c:428, checked before the `mode == NONE` return). Check whether stock uses SEQ+ARP for anything [I].

### D12. Smaller [V]
- seq_undo_pop (seq.c:621) swaps into the edit slot but never commits. When undo is wired, call seq_commit_pat.
- seq.c:2 claims "~18.6 KB SRAM"; the real figure is 6 x 1,728 + 1,536 = 11.9 KB. Fix the comment so budget
  talk stays honest.
- The euclid apply for a synth track (seq.c:505-516) clears all 64 steps, including lock-only steps and steps
  beyond `steps`, so p-locks are lost. That is the AG "regenerating orphans p-locks" defect again.
- Track LEN/SPD/SWG and TRACKS LVL/PAN edits rebuild the snapshot on every encoder detent: 1.7 KB copy plus
  sanitize. That is fine on the CPU [I], but it is one plausible part of the "laggy keys" on the chain screen.
  Measure with HUD `D` before changing anything.

### Races (main loop vs audio interrupt): no live bug found [I on platform, V on code]
The audio callback (`h1_render` from app.c:550) and the main loop share core 1. Core 2 only renders voices
(`voices_job`) and never touches the sequencer. On one core the ISR cannot be preempted by the main loop, and the
ISR keeps no pointer into a pattern between blocks (rat_st stores indices). So publishing by `pat_slot` swap,
then copying into the old slot, is safe. `seq_commit_pat` also calls `sync_snapshots()` from the main loop
(seq.c:241); that is idempotent, so it is benign. If the platform ever runs the render as a task on the other
core, this design breaks (copy_bytes into a slot the audio is still reading). Add a one-line comment and an
assert in the port. Gate gap: cores.c covers 1-core vs 2-core rendering, not UI edits during play. A host test
could call seq_commit_pat between every block of a playing pattern and check that no fire reads a half-written
step (cheap, worth having before live record).

### CPU / memory
- CPU on core 1: the sequencer is negligible (at most ~0.04 ticks per 32-frame block, 8 tracks x 3 candidates).
  The risk is the voice load, already guarded by vcap. [V code]
- SRAM: about 2.6 KB spendable (STATUS_AND_PLAN). Retiring the looper frees about 6.9 KB and is the only
  realistic source of room for D6/D9 work. Flash: the build is around the 556,988 B floor. Per-kit PLUNK labels
  (275 B) are fine; anything bigger should wait for the looper retirement.

## 2. Design questions

### (a) A recorded LAYERS layer does not follow ALGO
Why [V]: each loop event stores its `part` (instrument + algo, synth.c:867) and each layer stores `part` plus a
snapshot of knobs/env/LFO (internal.h:104). A closed layer is a frozen sound by stock design, so turning ALGO
only changes the instrument in hand.
Recommendation: keep "frozen" as the default; that is what makes layering two algorithms of one instrument
possible. Add an explicit re-voice: **in the LAYERS view, hold the layer's key and turn ALGO**. That rewrites
`st.layer[i].part` and every `lev[].part` with that layer index to the new algo, loads that algo's knobs into the
layer snapshot, and releases the layer's sounding voices (cost: about 30 lines, 0 SRAM). Do not build this if
the looper is being retired (d). In the new sequencer it comes for free: ALGO on the selected track changes the
track's algo and the notes stay (same instrument, so the notes stay musical).

### (b) Changing a sequencer track's instrument carries its notes over
The owner thinks of the data as belonging to the instrument: ORBIT's notes are ORBIT's. With 8 tracks and 16
instruments, per-instrument storage costs SRAM we do not have. Recommendation: **PRESETS in the sequencer
picks the instrument, and the track follows**:
1. If a track already has that instrument, jump to it (its notes are shown, nothing moves).
2. Otherwise, if the current track is empty, assign the instrument to it.
3. Otherwise take the first empty track and jump there. If none is empty, toast "NO FREE TRACK" and change nothing.
This loses nothing, needs no SRAM, never reinterprets a drum step as a note (D4 cannot happen), and makes
"which instrument am I on" the only concept. Replacing a track's instrument becomes deliberate: clear the
track (see section 3, item 4), then choose. Also make the instrument in hand follow the selected track (call
`set_instrument` on track select), so the keys preview the track's sound and live record has a target.

### (c) A better way into the sequencer than SEL + SEQ
SEQ held for 550 ms toggles stock LOOP/STEP mode (ui.c:884), and a SEQ tap opens the stock SEQ page.
- Now: **double-tap SEQ** (second tap within ~300 ms) enters and leaves the new sequencer. That is one finger
  and does not collide with the tap (the stock page opens on release, so delay it by 300 ms only when a second
  tap could follow) or the hold.
- Once the stock looper is retired: **a SEQ tap enters the sequencer**. The stock SEQ page (tempo, meter,
  click) becomes the sequencer's settings screen, reached from inside it (for example by a second SEQ tap,
  which today opens the chain screen; move chaining to hold SEQ + keys only, as it already is).
- Inside the sequencer, use the idle **SELECT encoder for the track** (T1-T8) and PRESETS as in (b). Picking a
  track no longer needs the TRACKS screen.

### (d) Stock LAYERS loop vs the new sequencer
Recommendation: retire the stock looper, as the owner already said YES, but only after **live record into the
new sequencer** works, and with one bridge feature: hold REC + PLAY inside the sequencer records the keys into
the selected track, quantised to steps with the micro offset kept (the SeqStep already has `micro` ±23 ticks,
so "loop feel" survives). Until then, keep both, but run them from one clock (D2), and start the new
sequencer on the loop's bar line if the loop is playing. Do not merge the data models: LAYERS events (free
time, per-layer sound snapshots) and steps are different things, and the LAYERS mute/solo/gain become the
TRACKS screen. Retiring frees about 6.9 KB SRAM and 8-12 KB Flash (STATUS_AND_PLAN), which pays for D6/D9 and
per-track knobs. Order: D2 clock, then live record, then the owner plays with both for a week, then delete the
looper with its tests migrated (looper.c, layers.c, song*.c).

## 3. Improvements and fun things (rough cost / risk)

1. **Per-lane mute for drum tracks** (owner asked): `uint16_t lane_mute` per track; `m &= ~lane_mute` in
   seq_on_fire; gesture: on a drum track, hold SEL + black key toggles the lane mute (same "again mutes" logic
   as tracks). Cost: 16 B per pattern, about 20 lines. Risk: low.
2. **Sound per track**: 4 knob bytes per track (32 B per pattern), applied through part_set when the track fires.
   Inside the sequencer, K1-K4 then edit the selected track's sound on a "SOUND" page (EDIT toggles GRID/SOUND),
   and this is also exactly what p-locks need. Cost: about 1 day. Risk: medium (part_set eases knobs per
   instrument, so two tracks on one instrument need care).
3. **Clear track / clear lane** (owner asked): hold REC on the grid for 0.7 s clears the lane (drum) or the
   track (synth); hold longer clears the track, the same escalation as stock REC. Push undo first, so one
   wired undo (hold REC + tap EDIT, say) saves the owner from a mistake. Cost: small. Risk: low.
4. **Black-key lane select with preview** (owner spec): first tap is a silent select, a tap within ~250 ms
   previews; previews while stopped are allowed. Use drums.md's BK_TYPE table. Cost: small.
5. **Sidechain page**: the DSP exists (eng_sc_set); one screen with 4 knobs (THR/RAT/REL/MIX, source T1)
   gives the house/techno pump the owner rated MUST. Cost: about half a day. Risk: low.
6. **FILL**: the SQC_FILL conditions already evaluate `fill_held`; only an input is missing (hold PLAY inside the
   sequencer, or hold OCT- + OCT+). Cost: tiny. A big live-performance payoff.
7. **Tap tempo** on the grid (tap GLO 3-4 times), once D2 is fixed. Cost: tiny.
8. **Mutate**: hold ARP + turn K1 on a drum lane to randomly flip a few steps per loop (non-destructive, done in
   seq_on_fire with seq_rng, a probability per track). Cost: small. Risk: low. Fun with Euclid.
9. **Beat-repeat punch** on white keys 5-8 with FX held: grab the last 1/8, 1/16 or 1/32 of the master bus and
   loop it, synced to the sequencer clock. Needs about 1/8 bar of audio buffer (about 11 KB at 120 BPM
   mono int16): too much SRAM until the looper is retired. Cost: medium. Risk: SRAM.
10. **Accent lane**: a per-step velocity of 127 or 100 toggled by holding a step key and tapping a black key
    (synth tracks), cheap expressiveness for 303-style lines before ACID returns. Cost: small.
11. **Step entry from the keyboard for synth tracks**: hold a step (white key) and turn K1 already sets the note.
    Better: hold a step and press a key on a second octave. That is impossible on one keyboard, so make
    live record the note-entry path and keep K1 for fine edits.
12. **Gates to add first** (cheap insurance): drum live-vs-seq parity (D1), LEN 32 plays page 2 (D3), the
    instrument-swap clears or keeps steps by design (D4), EDIT-hold keeps the note (D5), tempo follows glo
    (D2), sends reset on stop (D8), commit-during-play stress (races).

Suggested order for the builder: D1 + labels + black keys (drums.md), D5, D4 (minimum fix), D3, D2, D11 page
buttons, then (b), lane mute, clear lane/track, D6 save, then live record and the looper retirement.
