# h1 rebuild review 2 (snapshot 5f5f070, diff b587b5e..5f5f070)

Scope read: the whole diff (seq.c/h, synth.c, ui.c, ui_seq.c, app.c, gates), ui_seq.c in full, the FX/mixer path of
synth.c and fx.c, inst_bonk/plunk note+render, base/device/plat_fm1.c lights and the BSP LED/keymap header,
MASTER_PLAN, OWNER_REQUIREMENTS, STATUS_AND_PLAN, HANDOFF Turns 31-38, PHASE3 spec (rules table).
Host experiments: snapshot exported to scratchpad `review/`, programs in scratchpad `exp/` (e1-e12; they `#include`
ui_seq.c to see its statics, audio and UI advance together at 17 ms a frame). Gates on the snapshot: **3038 PASS,
0 NEW-FAIL, 16 KNOWN-STOCK, 2 SKIP** (emu: `dist/h1.rfm1` stale, 10 of 16 segments; flash: no toolchain).
Tags: [V] verified in code or by host experiment, [I] inference, [HW-UNPROVEN] needs the device.

## 1. Defects, most severe first

### N1. Two transports run at once; the old loop records and replays behind the new sequencer [V, reproduced e3]
HOME leaves the sequencer without stopping it (ui_seq.c:637-640). At HOME, PLAY and REC go to the old loop
(ui.c:917-925, 776-777): REC arms it, the next key starts LOOP_REC, and when the loop closes it plays back under the
new sequencer. The "one player at a time" rule only fires on the new sequencer's start edge (synth.c:2090), so the
old loop is never stopped after that. The PLAY and REC LEDs show only the old loop (ui.c:1890-1895): the new
sequencer playing shows PLAY dark, LIVE REC shows REC dark.
Reproduced: seq playing, HOME, tap REC, one key: REC LED on for 4.3 s (2 bars at TEMPO 112), then off as the loop
closes; back in the sequencer, hold REC clears T1 ("KIK CLEARED", 0 steps), yet 3 voices keep sounding (the old loop).
This one mechanism explains three owner reports: "REC light stayed on a long time then randomly went off" (the
old loop's take length; longer with more BARS), "notes I played before come back after I cleared them", and
"deleting with REC left the old loop playing".
Fix (small): while `seq_playing()`, PLAY anywhere stops the new sequencer and the old loop's EV_REC/EV_PLAY are
refused (toast "SEQ PLAYING"); in block() stop the old loop/steps whenever `sq_now` (every block, not the edge);
PLAY LED = `seq_playing()`, REC LED = grid REC solid, LIVE fast blink, ARMED slow blink. Gate: HOME + REC + key
while the sequencer plays leaves `loop_state` EMPTY/IDLE and no seq=1 voice sounds.

### N2. Hold REC to clear, then PLAY (the live-record gesture) brings everything back [V, reproduced e4]
ui_seq_hold clears at 0.7 s (ui_seq.c:559), and REC+PLAY after a clear calls seq_undo_pop and switches to LIVE
(ui_seq.c:643-652). Holding REC a little long before reaching PLAY is normal, so "clear, then record" silently
restores the cleared notes. Reproduced: 4 steps, hold REC 0.9 s (0 steps, "KIK CLEARED"), tap PLAY: 4 steps back,
LIVE on. Any keys entered while REC was held are lost too (the undo is the whole pattern).
Fix: decide on REC's release. While held, show "RELEASE: CLEAR KIK" / "...: CLEAR T1"; clear on release; PLAY
during the hold cancels the clear (no undo involved). Gate: REC held 1 s, PLAY, release: steps intact, no undo used;
REC held 1 s, release: lane cleared.

### N3. Drum lanes share one step: ratchet, velocity, length, micro, condition, slide and locks [V, reproduced e7]
SeqStep is one record per (track, step) (seq.h); lanes are only bits in `lane_mask`. Adding CHH to a step where the
kick has ratchet 4 gives the hat ratchet 4 (e7: mask 0x041, ratchet 4); the TRIG page edits every lane on the step;
a live hit overwrites the step's velocity for all lanes (ui_seq.c:741); a Euclid lane with PROB writes `cond` that
the other lanes on that step then obey (seq.c:503-504). This is the owner's PLUNK report "if you add lane info to
one, it brings it automatically to the next drum lane you move to" [I: the closest match found].
Fix options: (a) now: TRIG header "SHARED: KIK CHH" so it is visible, and a new lane added to an occupied step
does not inherit ratchet/cond (store a 16-bit `fx_lanes` mask per step: ratchet/cond/micro apply to those lanes
only; 2 B x 64 x 6 copies = 768 B SRAM, too much today); (b) properly, after the looper is retired: drum steps
keyed by (track, lane, step) in the pool, which also needs more than 64 steps (D9).

### N4. Master echo/reverb follow the selected track; stopping cuts COZY's tail [V, measured e9/e11; HW-UNPROVEN that this is the owner's "pop"]
In the sequencer the hand is always the picked track's instrument (hand_to_track, every frame, ui.c:939), and the
master FX are the hand's: latched at PLAY (synth.c:2408-2410), replaced wholesale by a turn on the FX page
(synth.c:2411-2412), handed back to the hand at stop (synth.c:2416-2417). Measured: PLAY with T1 picked gives BONK's
SPACE 12 / ECHO 0, PLAY with T5 picked gives COZY's 30 / 8, about 4 dB more tail. Stop with T1 picked after COZY
played: COZY's tail 1-2 s after the stop is -143 dB (cut), against -64.7 dB with T5 picked; fx.c:325 returns early
once SPACE is 0. Toggling a track send did not change the tail (e10: 0.3 dB): sends are not the cause.
Fix: inside the sequencer the master FX are one global set (Digitakt): latch it on entering, edit it on the FX
page whatever track is picked, keep it through stop; hand it back only on leaving the sequencer.

### N5. On entry the grid writes steps by default [V]
ui_seq_toggle sets `rec_mode = 1` (ui_seq.c:583). The 5f5f070 fix only made REC *off* play notes; on entry every
white key still toggles a step, and on a synth track the step gets `sq_last_note`, the last note played. So
"keys add notes I played before" survives the fix on the first minute after entering. Digitakt enters with grid
record off. Fix: enter with rec_mode 0 ("KEYS"), REC LED shows grid REC (N1).

### N6. No way back from TRIG; HOME on EUCLID leaves the sequencer although the screen says "HOME: BACK" [V]
TRIG mode ignores step keys and EDIT only flips its page (ui_seq.c:688, 861-944); the exits are SEL twice, a turn of
SELECT (which changes track) or HOME, which leaves the whole sequencer (ui_seq.c:637-640). The Euclid screen draws
"HOME: BACK" (ui_seq.c:273) but HOME there also leaves. Fix: HOME on TRIG, EUCLID, TRACKS, PATTERNS goes to the
grid; HOME on the grid leaves. A step key (or EDIT) on TRIG returns to the grid.

### N7. Screen text: wrong, overflowing or unreadable (the owner's "help text needs upgrading") [V, e8]
- TRACKS sub-header on a synth track is 243 px wide from x=10 (ui_seq.c:196): it runs off the screen and over the
  page pips and REC dot (x 180-224, y 31). PATTERNS sub-header (ui_seq.c:343) is 222 px and overlaps the pips too.
- "·" is not in the stroke font (gfx.c:909-933): it draws as a blank gap in every sub-header that uses it.
- TRIG says "TURN K1-K4 TO P-LOCK" (ui_seq.c:319): there are no p-locks; K1-K4 edit NOTE/VEL/LEN/UTIME.
- PATTERNS says "PICK A, THEN EDIT+KEY 2 COPIES TO B" whatever is picked; COND shows a raw number.
- Grid strip "PAT 16" is now only the shortest pattern length (D3); nothing on the grid says how to reach the
  sound. Synth sub-header "LOCKS 0/96" is noise to the owner.
Fix: one help line per screen, under 200 px, no "·", only gestures that exist; the strip names what K1-K4 do.

### N8. Black keys mean two different things [V]
Grid: black key 1 picks KICK (BK_LANE, ui_seq.c:124-125). LIVE REC and KEYS mode: every key plays `note % 12`, so
black key 1 (F#3) plays CHH, black key 2 (G#3) HTOM, etc. (ui_seq.c:812-815). In KEYS mode black keys cannot pick
a lane at all. Fix: on a drum track in LIVE/KEYS, black keys play BK_LANE (the grid's map) and white keys keep
the chromatic map, or say clearly that LIVE uses the keyboard's C-octave layout.

### N9. The CPU guard is still dead on the device [V]
`h1_load` has no caller in app/ (grep); vcap never moves. STATUS_AND_PLAN §2 #2 marked this VERIFIED and planned
the fix (Stage B, commit 7); MASTER_PLAN dropped it. The sequencer now runs 8 tracks plus the hand: more voices
than any test so far. Fix: call `h1_load(pct)` from app_render with the measured share (the HUD already has it).

### N10. Repeated drum hits: sequenced = live; what really varies [V, measured e5/e6]
Method: BONK/TILT/PLUNK, all 8 kits for the kick, kit 0 for SNR and CHH; 8 hits every step (0.125 s at 120 BPM) and
every 4th step; each 90 ms window aligned to its own onset (voice start, then best xcorr within ±48 samples); the
window ends before the next hit. Live = the same note held 100 ms at the same spacing.
- Sequenced hits are never less consistent than live ones. Every 4th step: kicks correlate 0.96-1.00 with the first
  hit, level spread <= 0.6 dB, seq and live equal to 3 decimals (BONK BOOM 0.83/1.6 dB both ways).
- Every step: the previous kick's tail overlaps (kicks ring longer than 125 ms), so hits differ (corr 0.75-0.90,
  1.4-2.7 dB) live and sequenced alike.
- Random by design: BONK JUNK (±4.5 semitones a hit, bonk.c:105), TILT GLITCH (±7), PLUNK DICE (random sample),
  PLUNK TAPE (wow, ±0.4 semitone drift): these really do "change key". Noise drums (SNR/CHH) differ hit to hit by
  design (random noise, r2 filter 0.7-1.3x on BONK) with < 1 dB level spread.
- **Adding lanes is what changes the sound**: the drum pool has 6 voices. Kick alone on every step: 12 takeovers
  in 16 steps; kick + one more lane: 26 (13 kicks cut while still ringing, envelope up to 1.0); 4 lanes: 58.
  Same counts live. So "when adding another drum lane, the hits are not the same sound" = voice stealing cutting
  ringing kicks. Options: steal the quietest voice instead of the oldest; never steal a kick (lane 0) while it is
  above -12 dB; choke groups (CHH steals OHH, not the kick).

### N11. Smaller [V]
- TRIG encoder allocates a step and may not commit it (K1 on a drum track, any non-handled knob: ui_seq.c:1057-1068
  with commit=0). The empty step stays in the work copy and is published by the next edit: a wasted pool slot. No
  data comes back from it (checked the other work-copy paths: every edit commits; undo pops only from N2).
- `armed` survives leaving the sequencer; harmless today.
- `pat->bpm` is dead but still sanitized and saved. MASTER_PLAN still says 8,466 B blob / 11.9 KB; SeqPat is now
  1,744 B, so the blob is about 8,530 B (still over 8,192 B).
- Slow SEQ press at HOME before ARP still flips stock LOOP/STEP on the way into Euclid (550 ms hold, ui.c:975).
- Hand notes in the sequencer are V_SEQ, so STOP releases a note being held by hand. Minor.

### Not reproduced on the host (say so to the owner)
- **"LANE 1 DRUM" stays under a new track**: SELECT and PRESETS update the sub-header every frame (e1). What is
  true: the picked lane carries from track to track, and BONK and TILT have identical lane names, so T1 -> T2 looks
  unchanged. Suggest showing the kit (ALGO) name and resetting to the track's own last lane. Needs the exact steps.
- **Live record puts everything on step 1 (PLUNK)**: on T3 PLUNK, keys 300 ms apart land on steps 1, 3, 6, 8, 10,
  12, 15 as they should (e2). Not reproduced. Could be N8 (unexpected lanes) seen as "wrong place" [I]. Ask for
  the steps, or show the playhead step in LIVE.
- **COZY reverb pops off while running**: N4 is a real mechanism at stop/start and on FX-page turns; no change was
  found mid-run with nothing touched.

### Lights and power-off
- `plat_lights_mid(0, h1_key_leds_mid())` after `plat_leds` is right for plat_fm1.c:152-167: bit k = key k, it
  masks out lit LEDs, uses the BSP's steady mid level (~12 % with glow 2). Called every frame, which is fine.
- Black keys: all 27 keys (ids 14-40) have matrix positions in FM1_KEYMAP, so led_pos is valid for them, and the
  BSP power-on sweep lights black keys between their whites (fm1_led_anim.h:10,34). Physical LEDs very likely
  [HW-UNPROVEN: look during the boot sweep].
- **Power-off click**: no firmware power-off path exists in app.c or base (the switch cuts the supply), so the
  click is the DAC/amp losing power [HW-UNPROVEN]. Check on `stock-ab`: if stock clicks too, it is hardware and
  nothing to do.

## 2. Previous findings D1-D12

| | State |
|---|---|
| D1 drum pitch | Fixed (synth.c:1871 `60 + i`, labels fixed, gate). New: N8 key maps differ |
| D2 tempo | Fixed (seq.c:1070, gate length too); `pat->bpm` dead |
| D3 pages 2-4, slow tracks | Fixed (`pat_ticks`); the PAT knob is now a minimum, label misleading (N7) |
| D4 instrument swap | Fixed by PRESETS hand-off; conflicts with OWNER_REQUIREMENTS §8.1 wording ("swap on that track immediately") |
| D5 EDIT+step | Fixed (ui_seq.c:914) |
| D6 save | Open (Step 4); blob about 8,530 B |
| D7 queue | Fixed |
| D8 sends | Short-term fixed (stop clears sends and routing); per-voice track (3.1) open |
| D9 STEPS FULL | Toast fixed; capacity open |
| D10 stop vs loop | Fixed (V_SEQ) |
| D11 swallowed buttons | Pages and SELECT fixed; K1-K4 sound open (3.2); SEQ+ARP still global (minor) |
| D12 | Undo commits, Euclid keeps lock-only, comment fixed |

## 3. What was missed in the plan

1. **Two transports (N1)** and **REC/PLAY LEDs for the new sequencer**: never in any plan; spec §1 asked for REC
   solid / fast blink.
2. **CPU guard (N9)** and the rest of STATUS_AND_PLAN §10 commits 6-7 (device-constants checks, `tools/prepush.sh`,
   data-driven CPU fix): dropped when MASTER_PLAN replaced it.
3. **The track/instrument model is not written anywhere for the owner** ("isn't this limited to 6?"). Facts: 8 tracks;
   any of the 16 instruments on any track (PRESETS); BONK/TILT/PLUNK share 6 drum voices, the others 8 synth
   voices; ALGO = the kit/sound of that track. And PRESETS now jumps to another track instead of swapping in
   place: OWNER_REQUIREMENTS §8.1 still says "swap ... on that track immediately". Ask once, record the answer.
4. **3.2 "sound per track" cannot work as written.** Instruments read their knobs from one static per instrument at
   render time (bonk.c:62-75 `K`, plunk.c `K`), set by `part_set` once per part per block. Knobs "applied when the
   track fires" are overwritten by the next block, and two tracks with the same instrument+algo share one voice
   group. It needs voices grouped by track, exactly what closed LAYERS do today (`voice_key` = part | layer<<8,
   `lay_set` with the layer's own knobs/env/LFO, `lrun[16]`). Plan: when the looper retires, give the 8 tracks 8
   of those 16 slots (voice.lay = 1 + track); per-track knobs, envelope and LFO come almost free in SRAM.
5. **"Change the kick's tone"**: even 3.2 tunes the whole kit (TUNE is one knob for all 12 lanes). Per-lane tone is
   missing. Cheap path: drums already shift 5 semitones per octave played (12 on TILT CLICK / PLUNK CHIME), so a
   per-lane octave offset (fire `60 + 12*o + lane`, o in -2..+2) gives ±10 semitones a lane; 4 bits x 12 lanes =
   6 B a track.
6. **Shared drum-step attributes (N3)**: a data-model limit nobody wrote down.
7. **Master FX ownership in the sequencer (N4)**: the spec says Digitakt-style global FX; the code still uses "the
   instrument in hand".
8. Not in MASTER_PLAN although decided: Live Erase (spec: hold REC + hold EDIT), MIDI-keyboard live record (only a
   status line), settings hub (owner MUST, design together), punch-in 8-10 effects later, the Euclid
   "edits change the whole mix" owner check (never closed), the stale `dist/h1.rfm1` (owner: emulator must match).
9. Docs: HANDOFF "START HERE" still describes HEAD `578911d` and the crackle as open; MASTER_PLAN numbers stale.

Ordering risk: Steps 3 and 4 are being built now on top of N1/N2/N4/N5/N6. Tomorrow's big test will hit those
first and blur the results. Do them first (all small, about a day together).

## 4. Ideas and fun things

1. **Per-lane tune** (above, item 5): cheap, and the kick tone the owner asked for.
2. **Tracks as layers**: after the looper goes, reuse `lrun`/layer snapshots for per-track sound (item 4).
3. **Kick-safe drum stealing** (N10): protect lane 0 while loud; choke CHH->OHH; steal the quietest. Makes
   dense beats punchier at no CPU cost.
4. **REC LED states** (N1): solid / blink / slow blink; PLAY LED blinks on beat 1 while playing.
5. **Release-to-clear with a countdown** (N2): the toast fills a bar while REC is held, so the clear is never a
   surprise.
6. **"SHARED" badge** on drum steps with more than one lane (N3), and a per-lane velocity later.
7. **Playhead step number in LIVE** ("REC 05/16"), which also answers the step-1 report next time.

## 5. Proposed MASTER_PLAN edits

- New **Step 2.5 (before Steps 3 and 4)**: N1 one transport + LEDs; N2 clear on REC release; N5 enter with KEYS;
  N6 HOME goes back to the grid; N7 help text; N4 global master FX in the sequencer; N9 call `h1_load`. Gates for
  each (listed in N1/N2).
- Rewrite **3.2**: "sound per track = voices grouped by track (layer machinery), knobs/env/LFO per track; needs
  Step 5's freed layer slots, or 8 of the 16 now". Add **3.2b per-lane tune** (octave offset, 6 B a track).
- Add to **Step 3**: drum stealing policy (N10); "SHARED" badge (N3 interim). Add to **Step 6**: per-lane drum
  steps (N3 proper).
- Add **Live Erase** and **MIDI live record** to Step 3; **settings hub**, **punch-in 8-10** and the **Euclid
  whole-mix owner check** to a "later" list; **emulator rebuild** earlier than Step 7 (it is the owner's beta tool).
- A short **"How tracks work"** paragraph (item 3 of section 3) and a question to the owner on PRESETS swap vs
  hand-off; update OWNER_REQUIREMENTS §8.1 with the answer.
- Fix numbers: blob about 8,530 B; SRAM 12,000 B; Step 0-2 status "built; N1-N9 found after".
- Next review round: power-off click resolved as "compare with stock-ab first" (no firmware path).
