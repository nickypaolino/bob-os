# h1 rebuild review 3 (snapshot 3b751da, diff 5f5f070..3b751da)

Scope: Step 3 (3.1-3.8) and the review-2 fixes (3a7621e), plus a2dfb15 (CI). Step 4 is not reviewed.
Method: the snapshot was exported to scratchpad `review3/`, with 5f5f070 in `old2/` for comparison. Host programs are in
scratchpad `exp3/` (e1-e5 for gestures and leaks, cpu.c, sz.c, and mut.sh for mutation runs of g_step3).
Gates on the snapshot: **3127 PASS, 0 NEW-FAIL, 16 KNOWN-STOCK, 2 SKIP**. The emu gate is skipped because
`dist/h1.rfm1` is stale; the flash gate is skipped because there is no toolchain here.
Tags: [V] = reproduced on the host or plain in the code. [HW-UNPROVEN] = needs the device. [I] = inference.

## Must fix before the hardware test

### R1. Flash: 3b751da does not fit [evidence from a later commit, not checked here]
`origin/rebuild/main` already has afc25dd ("CI: 3b751da was 2,288 B over"). Host text grew by about 12 KB
(ui_seq.o +7.4 KB, synth.o +3.0 KB, seq.o +1.4 KB, x86-64). The build the owner flashes must be at or after afc25dd,
with the CI flash annotation showing spare bytes. Step 4 adds more code on top of that.

### R2. Undo only works if EDIT comes within 0.7 s of REC; otherwise it opens SOUND [V, e1]
ui_seq.c:980 runs before :1006. A held REC turns into a "clear" at 0.7 s (`rec_down = 2`). Any other button then
sets `rec_down = 0`, so the `EDIT && rec_down` undo never fires. EDIT then sets `edit_down = 1`, and letting it go
flips GRID to SOUND.
Reproduced: two steps, hold REC 0.9 s (toast "LET GO TO CLEAR"), tap EDIT, let go. Result: 2 steps (no undo), the
SOUND screen is open, and the clear is cancelled.
Redo has the same problem: a second EDIT tap while REC is still held does not redo (rec_down is 0 after the first
undo) and opens SOUND. The gate's `rec_edit()` taps EDIT within 6 frames, so it never sees this.
Fix: in the "other button cancels the clear" line, leave EDIT out (`btn != H1_BTN_EDIT`), and keep REC "armed for
undo" after an undo so that further EDIT taps toggle undo/redo while REC stays down.

### R3. A step key held while leaving stays held: K1-K4 write locks after coming back [V, e1 E2]
`held_keys` is cleared only by that key's key-up in ui_seq_key (ui_seq.c:1315). That code returns early when
`uisq.mode == UISQ_NONE || away` (:1289), and nothing clears it on HOME, ui_seq_toggle or ui_seq_init.
Reproduced: hold step 1, HOME, let go, double-tap SEQ, turn K1 +3. Result: LEN stays 16, a lock is written on step 1
(lock_used 1), and the grid shows the "STEP 1: TURN TO LOCK" view.
Fix: clear `held_keys/held_fresh/held_used` in ui_seq_toggle, on the HOME exit and when `away` is set, or process
key-ups before the mode check.

### R4. The sidechain ducks hand playing outside the sequencer [V, e1 E4]
The sidechain numbers live in `chain_work.sc` and `sc_take()` applies them every block, on any screen (synth.c:2260).
A hand voice takes `trk = trk_of[inst]`, and `hand_note` sets that (`eng_inst_track`) while the sequencer is stopped.
The stop-edge reset to VT_NONE (synth.c:2237) has already happened by then. So after playing T1 by hand in the
sequencer and leaving, every BONK note at HOME keys the compressor.
Reproduced: mix 100 %, threshold -40 dB, play T1 by hand, HOME, play a key. Gain falls to **0.065 (-24 dB)**.
The same happens at HOME while the sequencer plays, whenever the hand instrument is the one on T1.
Fix: key the sidechain only from `VT_SEQ | sc.src` voices (`t == (VT_SEQ | sc.src)`), or apply it only while
`seq_playing()`.

### R5. In LIVE REC, K1-K4 no longer do what the strip says [V, e2 E7]
On the grid with `rec_mode == 2`, K1-K4 write locks at the playhead (playing) or create the track's own SOUND
(armed, stopped) (ui_seq.c:1517-1534). The strip still reads LEN SPD SWG PAT, and the values never move.
Reproduced: LIVE armed, K1 -4. LEN stays 16 and an own sound is created.
Fix: in LIVE, show the four knob names and values (as the held-step view does), or keep LEN..PAT and leave knob
recording to a held step.

### R6. N4 is only half fixed: a stop at HOME or leaving while stopped switches the master FX [V, e3]
`eng_master_fx()` rules only while `mfx_open || seq_playing()`. After a stop at HOME (or leaving the sequencer while
stopped), the next block runs `fx_block` with the hand's `st.ip[cur_i]` set.
Measured: sequencer set to echo 80 / space 100, and the hand instruments' SPACE/ECHO 0. The tail 0.5-1.5 s after
the stop is 5.4e2 when stopped in the sequencer and **0** when stopped at HOME, because fx.c returns early when
SPACE is 0. With real presets (BONK SPACE 12) this is a jump in the reverb, not a cut. [HW-UNPROVEN: audibility]
Fix: keep the sequencer's set until its tails have rung out (`sq_ring`-style countdown), or until the hand plays.

### R7. Tap tempo fires on ordinary navigation [V, e1 E5]
Opening GLO, closing it and opening it again, with gaps under 1.5 s, sets the tempo.
Reproduced: three GLO taps 1.2 s apart change 120 to **50 BPM**. The GLO page is left open with toast "50 BPM".
The owner opens and closes GLO all the time, so this will look like the tempo "randomly" changing.
Fix: count only taps under about 1 s apart and need 4 taps, or tap only while the GLO page is already up (taps 2+).

## Should fix (not blocking)

### R8. HOME on a page opened from the sequencer leaves the sequencer entirely (N6 partly fixed) [V, e1 E3]
On FX/ENV/LFO/GLO/ARP opened from the grid, HOME runs `away = 0; uisq.mode = UISQ_NONE` (ui_seq.c:1023). The owner
lands on HOME with the sequencer still playing, and `rec_mode/armed` are not reset on that path.
A related finding, pre-existing and seen while testing: a SEQ tap to come back from such a page lands on PATTERNS
after the double-tap window (mode 5), not on the grid.

### R9. ALGO wipes a track's own sounds silently; locks survive it [V, e2 E6/E6b]
`seq_track_set_inst` drops every sound of the track when the algo changes (seq.c:344). The ALGO encoder path does
not call `undo_mark` (ui_seq.c ~1494), so one ALGO detent forward and back loses the kick's tuned sound.
Undo then says "UNDONE" but restores the state from before the sound was made, so the sound is still gone; a second
undo (redo) brings it back. Locks (absolute knob values) are kept across algo and instrument changes, and they then
drive a different instrument's knobs.
Fix: `undo_mark(UNDO_TAG(U_INST,...))` on ALGO. Either keep sounds per algo, or clear locks at the same time, and
say so ("SOUND RESET").

### R10. A trig's locks apply to every sounding voice of the track until its next trig [V by code; HW-UNPROVEN audibility]
`trk_lk[trk]` is reset and refilled at each trig (synth.c:1922-1926). `voice_key()` (synth.c:2085-2093) decides a
voice's group from the track's current locks at render time. As a result:
- a ringing note from a locked step jumps back to the plain sound when the next unlocked trig fires;
- an earlier note's release takes the new trig's locks;
- on a drum track, the kick's lock retunes the hats that are still ringing.
- Hand preview notes while playing also take the last trig's locks.
Elektron keeps a trig's locks on that note. A fix needs the lock captured per voice (for example a small lock
index in Voice).

### R11. CPU per block grew [host V; device HW-UNPROVEN]
Test: 8 tracks, 8 trigs each, 20 s of audio, host, single core.
| tree | ms |
|---|---|
| 5f5f070 | 168-178 |
| 3b751da, same pattern | 197-208 (about +17 %) |
| 3b751da, own sounds and 2 locks per step | 215-223 (about +28 %) |
Causes:
- `voice_key()` now does `trk_pat()` and a 16-entry `seq_sound_get` scan per voice per block.
- Every own sound or locked track is a separate group, with its own instrument `block()` call and its own
  `c2_run/c2_wait` sync on the device. A drum track with locks splits into one group per lane.
N9 is still open: `h1_load` has no caller in app/, so nothing protects the device if this tips it over. Check the
PERF HUD with a dense 8-track pattern in the hardware test.

### R12. Gates that pass without their feature [V, mutation runs]
Each mutation below was run on a copy of the snapshot, with `run_gates.sh --only step3`.
| Mutation | g_step3 result |
|---|---|
| Glide flag removed | `a_slide_is_still_on_its_way` fails |
| Track level removed | `track_level_is_heard` fails |
| `sc_take` removed | `the_kick_ducks_the_mix` fails |
| `eng_master_fx` returns 0 | 3 FX gates fail |
| FILL removed | `arp_held_plays_the_fill_steps` fails |
| Tap tempo's `set_tempo` removed | `tapping_glo_sets_the_tempo` fails |
| Undo removed | 5 undo gates fail |
| Track-keyed voice groups removed | only `the_kicks_tone_changes` and `a_lock_changes_its_step` fail |
Gates that still **pass** without their feature:
- With the track-keyed voice groups removed (`voice_key` never returns a track group):
  - `a_synth_tracks_sound_is_heard`: LAVA differs by 205/1000 against a threshold of 100, from randomness alone.
  - `two_drum_tracks_one_kit_each_its_own_kick` and `two_synth_tracks_one_instrument_each_its_own_sound`: they
    compare "A with its sound alone" to "A in the pair", never to A without its sound.
  So the 3.2 claim "two tracks on one instrument keep their own sounds at once" is not proven by them. Fix: also
  require that A-with-sound differs from A-plain, and raise the synth threshold.
- `the_tail_after_stop_does_not_depend_on_the_track` still passed with `eng_master_fx` forced to 0.
- N1's engine guards (`EV_REC/EV_PLAY` refused, loop stopped every block, not only on the edge) can be removed with
  no gate failing. The UI toast covers the tested path; this is acceptable as defence in depth.
- Only right pan is tested.
No test or baseline was weakened without reason. The g_ui_seq and g_quick edits follow behaviour changed on purpose:
- an extra REC tap on entry (N5);
- the REC clear checked after release (N2);
- two HOMEs (N6);
- the FX turn direction (N4: the set starts from BONK's echo 0).
No `tests/*.txt` baselines and no `known_stock.txt` changed.

## Review-2 items

| Item | State | Evidence |
|---|---|---|
| N1 one transport and LEDs | **Fixed** (gaps listed) | PLAY anywhere stops (ui.c:875), REC refused with "SEQ PLAYING" (ui.c:790, synth.c:1531/1558), the old loop is stopped every block while playing (synth.c:2213), LEDs (ui.c:1933-1940). Gaps: the old loop can still be started at HOME while the sequencer is stopped and keeps playing behind its screens until PLAY; the sidechain leak (R4); a REC hold >0.7 s at HOME while playing still clears the old LAYERS loop (stock path, ui.c:971). |
| N2 clear on REC release | **Fixed** with caveats | ui_seq.c:906-938, 980-987; gates `held_rec_clears_nothing_yet`, `play_during_the_hold_keeps_the_notes`, `letting_go_clears`. Caveats: R2 (it kills undo); keys and knobs during the hold do not cancel it (a step written while REC is held is cleared on release); the SOUND-page reset is not undoable. |
| N4 global master FX | **Partly** | Fixed inside the sequencer (gates); a stop at HOME or leaving while stopped switches sets (R6). |
| N5 open with REC off | **Fixed** | ui_seq.c:945; gate `it_opens_with_rec_off`; keys play and write nothing. |
| N6 HOME back to the grid | **Partly** | TRIG/EUCLID/TRACKS/PATTERNS/SOUND/SIDE go to the grid and a step key leaves TRIG (gates); FX/ENV/LFO/GLO/ARP opened from the sequencer leave it (R8). |
| N7 screen text | **Partly** | No "·"; widths gated; TRIG, PATTERNS and COND names fixed; LOCKS 0/96 gone. Still: the grid strip says PAT (a minimum length) and is wrong in LIVE (R5); nothing on the grid says EDIT opens SOUND; the TRACKS headers dropped "AGAIN MUTES" for drum lanes and "EDIT SOLOS" for synths (see below). |
| 3.2 concern (section 3 item 4) | **Addressed for knobs** | Track-keyed voice groups (`voice_key` 32 + trk*13 + lane, `trk_set`), so two tracks on one instrument are separate groups. The ENV and LFO are still the instrument's. 16 sounds per pattern are shared by all tracks and lanes (a kit can use 12). The per-lane kick tone (item 5) comes as a lane sound. The sound gates are weak (R12). |
| N3, N8, N9, N10 | Not addressed | N9: `h1_load` still has no caller. |

**What the plan missed:** MASTER_PLAN.md has had no commits since review 2 (`git log 5f5f070..3b751da` is empty
for it). None of review 2's plan edits are in it:
- Step 2.5;
- N3 shared drum steps, N8 key maps, N9 CPU guard, N10 drum stealing;
- Live Erase and MIDI live record;
- "How tracks work" and the PRESETS swap question;
- stale numbers: SeqPat is now 1,824 B, the undo copy 6 x 1,824.

## Smaller [V]
- FILL turns on at ARP *down* (ui_seq.c:973). Every ARP tap meant to open the ARP page is a short FILL; a FILL
  step can fire during it.
- Euclid PROB writes conditions that are not in COND_LIST (any 5 % step). K1 on such a step jumps to FILL (the search
  falls to index 0, ui_seq.c:1591).
- `sq_prev_note` is never reset at stop. The first slide step after a restart glides from the last note of the
  previous run.
- Track copy is by reference (`clip.pat/trk`). The paste takes the source as it is at paste time, not at copy time.
- "NOT ALL FIT" overwrites the "T1 PASTED T2" toast (u_puts writes from the start of `b`).
- A paste or copy shown as "UNDONE" can be of another pattern (the undo copy is global). The toast does not say which.
- LIVE knob recording makes a lock-only step on every step passed for about 0.5 s after each turn. One knob over one
  bar uses 16 of the pattern's **64 step slots (shared by all 8 tracks)**; four knobs over one bar use 64 of the 96
  locks.
- The per-voice send path (2+ tracks on one instrument) sends pre-`post` signal while the dry is post. The wet balance
  differs from the one-track case.

## SRAM and Flash
- SRAM, host data+bss: seq.o +492 B (SeqPat 1,744 to 1,824 B, x6); synth.o -1,868 B (the 8x2xCTRL `bus` buffers are
  gone, `sck`, `trk_lk` and `mfx` added); ui_seq.o +112 B. **Net about -1.3 KB.** Voice size is unchanged (232 B
  host, the two new bytes fit in padding). [Device link map not checked]
- Flash: see R1. There is no toolchain here, so the device image size was not measured.

## What the owner cannot find from the screens alone
No screen mentions any of these:
- **undo / redo** (hold REC + tap EDIT; only within 0.7 s, R2);
- **FILL** (hold ARP);
- **tap tempo** (tap GLO 3+ times);
- **SOUND page** (EDIT tap on the grid);
- **TRIG screen** (EDIT + step);
- **LIVE REC** (REC + PLAY: the grid says only "TAP REC: WRITE");
- **hold REC clears** on the grid (only SOUND says "HOLD REC: RESET");
- **EDIT while holding a step clears its locks** (the hold view shows only COPY/PASTE);
- **drum lane mute** (black key again on TRACKS: the header no longer says it);
- **solo on a synth track** (EDIT+key: dropped from the synth header);
- **sidechain** when a drum track is picked on TRACKS (the default T1 is a drum; the hint is shown only for synths);
- that **K1-K4 in LIVE record the sound** (R5).
The screens do show: copy/paste on a held step and on TRACKS, the SIDECHAIN numbers, "LET GO: CLEAR KIK", "FILL"
while it is held, the COND names, and "SEQ PLAYING".

## Not checked
- Device CPU, two-core group syncs and DMA timing [HW-UNPROVEN].
- The flash image size.
- The emu parity: `dist/h1.rfm1` is stale (10 of 16 segments).
- By ear: slides, swing and micro (the gates check timing and pitch only).
- `tests/run_tests.sh`: only `run_gates.sh` was run.
- Persistence of the new `snd`/`sc` fields (Step 4).
- MIDI and external clock paths.
