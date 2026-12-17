# Fix log, round 1

## Stage 1: sound path (branch rebuild/fix1)

All numbers are host renders (`tests/gates/g_sound_path.c`, gate `sound_path`). The host cannot hear the device:
anything about how it sounds on the unit stays `[HW-UNPROVEN]` until the owner's retest.

| Owner symptom | Proven cause | Commit | State |
|---|---|---|---|
| A: TWANG fine at home, "absolute shit" in the SEQ; keys play the wrong instrument; LAVA + SEQ opens T1 KNOT; home sounds bad after leaving; C/N "home just as bad, later presets do nothing" | `core/ui.c` `hand_to_track` (about 560) forced the picked track's instrument onto the hand every tick, entering never picked a track (`core/ui_seq.c` `ui_seq_toggle`, 1085-1093), and leaving never gave the instrument back. | 89987a7 | Fixed. Entering picks the lowest track holding the instrument in hand (T1 if none); leaving restores the home instrument and its algorithm (new `ui_seq_pick`). Gate: it fails before (picked inst 6) and passes after; the same dry note at home and in the sequencer is bit-identical for TWANG, COZY, BONK at two knob settings, and differs hugely (diff ratio 16 to 75) without the fix. |
| W1/W2/C: crackle and collapse on a busy pattern; "CPU guard" | `h1_load` (`core/h1.c:289`) had no caller; `app_render` already timed each block. | see log (app: tell the CPU guard) | Fixed in one line (`app/app.c` after `pf_block_us`). The guard's comment said 88/60 %; the code acts at 72/52 %: comment corrected. Gates: app.c calls it (fails before), and the guard cuts the voice cap to 3 when told 150 % with the output still finite. [HW-UNPROVEN] that it cures the stutter: host blocks take about 1 % of their budget (0.06 ms of 5.8 ms mean, 0.15 ms worst), so the host cannot overload. |

### Suspects proven false on the host (gates kept as guards; they pass before and after)
- (a) A track's sound knobs start from defaults, not the home knobs: false. A track with no sound of its own reads the
  instrument's own knobs (`synth.c` `trk_set`), and the SOUND page starts from them (`ui_seq.c:1679`). With the right track
  picked and the effects dry, the sequencer's note equals home's bit for bit. The effects are the one remaining difference
  by design: the sequencer has one captured echo/reverb set (`synth.c` ~1475), taken from the instrument in hand the
  first time; it does not follow home FX turned later. Not changed (a design decision, owner said FX work).
- (b) An instrument change in the sequencer leaves state that persists at home: not reproduced. After presets turned
  while playing, an instrument swap on a track and back, and track moves, both the pattern from the top and a key at
  home match a fresh start (loudness envelope within 0.2 to 1.5 %). The persistent bad sound the owner heard is the swapped
  home instrument above. Note: the old behaviour of PRESETS in the sequencer (jump to the track holding it) is
  untouched; "swap in place" is stage 2.
- (c) Undo of a clear returns silent, then doubled and distorted: not reproduced. Playing, clear, undo, undo, undo gives
  22, 14, 22, 14, 22 note starts per bar (each note fires once) and rms 0.141, 0.066, 0.131, 0.053, 0.134. [HW-UNPROVEN]
  on the device (the owner's silence may be the swapped hand instrument too).
- (d) Clipping with several drums: no digital clip on the host: peak 0.62 against a 0.90 ceiling for ten drum keys
  at once, at home and in the sequencer, and for the 8-track max-density pattern with echo and reverb up. But the
  stage before the master limiter is hot: ten drum keys reach 1.12 (home) and 1.23 (sequencer) before the limiter
  (measured with the limiter patched out, as `poly_pre` does), so the limiter works hard (about -5 dB, peaks bent at
  0.5 to 0.7). That is probably what is heard as "clipping". Not changed: lowering a level moves the golden hashes
  and is a sound-design call. [HW-UNPROVEN] whether it is audible; candidate fix for the owner to decide: drum
  gain or track level default.
- Crackle on entering and when moving between tracks while playing: no click on the host, before or after the fix
  (largest sample step 0.006 to 0.010, the quiet baseline 0.008). Guarded by gates. [HW-UNPROVEN]; the likely hardware
  cause remains the instrument swap on entry, now gone.

### Not fixed in stage 1
- Black keys, locks and the REC rules, ALGO/PRESET jumping tracks, the VOL flash, SELECT after a page, LEDs: stage 2.
- Slide "sounds bad" (K), live automation not all recorded (T), stuck notes (W2), save flow (R): no cause found
  here; nothing in this stage touches them.
- Drum level before the limiter (see (d)).

### Gates
`sh tests/run_gates.sh`: PASS 3201, KNOWN-STOCK 16, NEW-FAIL 0, REGRESSION 0, SKIP 2 (emu stale, flash toolchain).
New gate `sound_path`: 32 PASS items. Four older gates (`quick`, `step3`, `ui_seq`) assumed that entering always
opened T1 while the home instrument was the default COZY; they now start on T1's instrument (BONK). No golden,
baseline or `known_stock.txt` was edited.


## Stage 2: controls and gestures (branch rebuild/fix1-controls, from rebuild/fix1 5bed6da)

Gate: `tests/gates/g_controls.c` (new, `--only controls`). Each fix was checked by reverting its source and seeing the
gate fail. Full gates: PASS 3207, KNOWN-STOCK 16, NEW-FAIL 0, REGRESSION 0 (base: PASS 3169). Nothing here can be heard or
felt on the host: every feel claim is [HW-UNPROVEN] until the owner's retest.

| Owner symptom | Cause | Commit | State |
|---|---|---|---|
| C, M: black keys pick a drum lane only with REC on, never while playing; B, J: REC needed to place a step, a held step plus a knob only played | `ui_seq_live` (`core/ui_seq.c`, the `rec_mode == 1` test in its guard) took every grid key first, so the lane pick and step toggle in `ui_seq_key` were unreachable with REC off | 4675cf6 | Fixed. Drum grid: black key picks, white key writes or removes a step, REC off or on, playing or not (LIVE REC still takes keys). Synth grid, REC off: a tap plays; a held white key also counts as the held step, so a knob makes a lock. Old gate `rec_off_keys_write_nothing` now uses a synth track (a drum track writes by decision) |
| F, G: SELECT does not change the track | `ui_seq_encoder` returned 0 for SELECT while `away` (`ui_seq.c` the `away && enc != PRESET && enc != ALGO` line), so SELECT paged FX/ENV/GLO | 7a637f2 | Fixed: SELECT picks the track on all 8 sequencer screens and on a page opened from the sequencer (the page stays, the track's instrument is shown on it) |
| K: SELECT should page sub-pages "like SHRUB" | The tree has no SHRUB: `inst_shrub.c` (BUSH) exists only on origin/claude/changes as DSP, with no page or SELECT code | none | Not done. Needs the owner to say what SHRUB does (it is not in this rebuild) |
| A, S0, N: PRESETS jumped to other tracks (T1 > T5 > T4) | `preset_turn` (`ui_seq.c`) moved to a track holding the instrument, or an empty one | 4a29348 | Fixed: PRESETS swaps the picked track's instrument in place, steps kept (drum lanes and synth notes convert in `seq_track_set_inst`, base e1463e8). Toast `T5 URCHIN`. ALGO changes only the algorithm (gate) |
| S0, F: "ALGO" behaves like PRESETS | Checked: `base/include/plat.h` `EN_SELECT, EN_ALGO, EN_PRESET, EN_K1..K4` equals `H1_ENC_*` (`core/h1.h:18`), and `B_*` equals `H1_BTN_*`. In code ALGO and PRESETS are not crossed | 3e1eca4 (static asserts in `app/app.c` before `input()`; proven to trip when an order is changed) | Proven false in code; the physical wiring of the knob label cannot be checked here [HW-UNPROVEN]. The owner most likely turned PRESETS |
| A, E, H, K, O: VOL ring flashes on EDIT; mixer EDIT goes to SIDECHAIN | `draw_volume` (`core/ui.c`, `btn_fired[EDIT]` truthy test) read the sequencer's "taken" mark 4 as a fired hold | 18112ea | VOL flash fixed (`== 1`). EDIT on TRACKS going to SIDECHAIN is the designed EDIT-tap page flip (SOUND on the grid, SIDECHAIN on TRACKS): left as is, owner to confirm |
| P: GLO taps change the screen at each press | Each tap toggled the GLO page (`h1_button` release, `seq_page`) | 5d21104, badc0a3 | Fixed in two steps. Now: first tap opens GLO, a quick second tap shuts it only once the third tap is overdue (about 1.25 taps of spacing; a slow second tap shuts at once), a third tap leaves it, four taps set the tempo. Four taps change the screen once. Two old gates now wait for this (`glo_again_goes_back`, `two_taps_of_glo_open_and_shut_as_before` in the sequencer) |
| F: REC or LEDs stuck | Stopping a LIVE take set `rec_mode` to 1 (REC solid, writing steps) instead of off | 7fc23d0 | Fixed: stop ends the take with REC off. Which of REC or LEDs the owner saw stuck in F is unknown; no other stuck path was found [HW-UNPROVEN] |
| R: all white LEDs lit on SONGS | `ui_seq_key_leds` had no SONG or SIDE case and fell through to the grid steps | 7fc23d0 | Fixed: SONGS lights the picked slot key (the other slot half if it holds a song), SIDECHAIN lights none |
| T: whole LED bar lit in a live take | Live knob moves put a lock on every step passed; lock-only steps were lit like notes. The data was real | 7fc23d0 | Fixed for the display: lock-only steps and a drum step of another lane are half-lit; full is a note on the picked lane |
| K: step LEDs vanish when stopped | Drum grid shows only the picked lane, so after a take the other lanes' steps looked gone; could not reproduce a blank grid on the host | 7fc23d0 | Partly: other lanes' steps are half-lit now. If the whole bar still empties on stop it is not reproduced here [HW-UNPROVEN] |
| T: REC+EDIT undo does not work during and after a take | Works for the first undo. An undo inside a take swaps the snapshot, so the notes after it had none and the next REC+EDIT redid the first take | 7fc23d0 | Fixed: the next live note after an undo pushes its own snapshot. Gates: undo during, after stop, and notes after an undo |

Not touched (other stages): `hand_to_track`, `ui_seq_toggle`, drawing, undo of the sound reset, gate length, swing default.
Not fixed: sub-page paging by SELECT (SHRUB missing), the "where the knobs were" ticks, a playing indicator, automation not
all recorded (T), save flow (R): these have no owner decision or are drawing work.
