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

## Stage 3: screens, timing and feel (branch `rebuild/fix1-screens`, from `rebuild/fix1`)

Gates: `tests/gates/g_stage3.c` (new), `g_ui_seq.c` and `g_step3.c` (added checks). Full `sh tests/run_gates.sh`:
PASS 3187, KNOWN-STOCK 16, NEW-FAIL 0, REGRESSION 0. Nothing was heard on a device: all sound claims are [HW-UNPROVEN].

| # | Symptom | Cause (file:line at the fix) | Commit subject | Result |
|---|---|---|---|---|
| 1 | TRACKS boxes static while a track loops (G) | nothing drew activity | "TRACKS: a per-track activity mark..." (`synth.c` fire counter `eng_trk_fires`; `ui_seq.c draw_tracks`) | fixed, gate fails without the counter |
| 2 | no "where the knobs were" (H) | none kept | "SOUND and TRACKS: a tick on each knob's value..." (`ui_seq.c draw_sound/draw_tracks`, `ui_seq_orig`) | fixed; SOUND ticks on the bars, TRACKS adds a thin gauge with a tick under each value |
| 3 | swing not at 50 % (M) | none found: `seq.c pat_init_defaults` sets 50, `pat_sanitize` clamps 50..80, the SWG screen prints it, `step_fire_tick` adds 0 at 50 | gate `swing_default_50` | proven false from code; [HW-UNPROVEN] what the owner heard (the GLOBAL page's own SWING, `st.glo[1]`, defaults 0 and is a separate setting) |
| 4a | C4: gate and live-record length ignore speed | `synth.c seq_on_fire` fixed 24-tick step; `ui_seq.c live_release` divided by 6 | "seq: gate length and live-record length follow the track's speed" | fixed, both gated |
| 4b | C3 / N1: short track loses step 1 each bar | `seq.c tick_one`: no early-fire path at the bar wrap | "seq: a short track that does not divide the pattern keeps its step-1 downbeat" | fixed; dividing tracks do not double fire |
| 5a | X1: hold REC on SOUND resets with no undo | `ui_seq.c rec_clear` | "SOUND: holding REC to reset a sound pushes an undo first" | fixed |
| 5b | U5: chain screen drew 8 of 16 slots | `ui_seq.c draw_chain` | "chain screen: draw all 16 slots" | fixed (two rows of eight) |
| 6 | K slide sounds bad | a slide started a SECOND voice with a new attack while the first rang out its release (two voices, retriggered envelope): `synth.c seq_on_fire` | "synth: a slide step glides the voice still holding the last note" | fixed in the engine (gate: 1 voice, was 2); whether it now sounds right is [HW-UNPROVEN] |
| 6b | K "note data goes away on the LEDs if you stop" | `ui_seq_key_leds` reads the pattern, not the transport, so it does not clear on a stop in the host | | not reproduced; belongs to stage 2 (LEDs) [HW-UNPROVEN] |
| 7 | T live knob record loses automation | `ui_seq.c live_locks` wrote only the step under the playhead at each frame, so any step passed between two frames got no lock | "live knob record: a knob held through steps the screen passed unseen..." | fixed (gate: 4 locks, was 2) |
| 7b | T: lock pool | 96 locks per pattern shared by all tracks (`SQ_NLOCKS`); a sweep of two knobs over 64 steps needs 128 and says LOCKS FULL | | not changed: a limit, not a bug. Say if it should grow (RAM cost: 3 bytes per lock per pattern) |
| 8 | sidechain weak, reverb weak (O, G) | measured, see below | | no change |
| 9 | HAUNT, BARD, TURBO lag (Q) | host numbers match stock | | no change; [HW-UNPROVEN] |

### Item 8 numbers (host)
- Sidechain defaults (`seq.c:264`): thresh 16 (-24 dB), ratio 4:1, release 120 ms, mix 0 (OFF until K4 is turned up). T1 is the key (`sc_take`).
- With a BONK kick on T1 and the defaults, the gain reduction at the kick's peak is -10.4 dB (gain 0.304). The mix scales it: applied gain is 1 - mix + mix * 0.304, so K4 at 40 % gives -2.9 dB, 70 % -6.1 dB, 100 % -10.4 dB. The maths match the screen. 4:1 is why the depth stops near -10 dB; ratio 20 would go deeper.
- Real design weakness, not changed: the duck is applied to the finished master (`synth.c` `fx_sc_block` after `fx_block`), so T1 ducks itself too. The kick's own peak is cut by the same amount as the rest. A proper fix needs T1 on its own bus added after the duck; that is a mixer change, not a screen fix. Also a muted T1 makes no key, so it does not duck.
- Reverb: a track's REV send defaults to 0 (`pat_init_defaults`), and sends are only used when more than one track shares an instrument. Otherwise the reverb is the master SPACE (`fx[2]`) taken from the instrument in hand when the sequencer starts. Nothing is wrong in the code; "weak" depends on SPACE being low on that instrument. [HW-UNPROVEN]

### Item 9 numbers (host, per frame, `tests/gates/g_draw.c` against `tests/draw_baseline.txt`)
| instrument | draw mean now | stock | h1_frame now | stock |
|---|---|---|---|---|
| HAUNT | 82.9 us | 81.2 | 129.9 | 125.7 |
| BARD | 109.6 | 108.6 | 150.2 | 150.8 |
| TURBO | 176.0 | 174.7 | 204.9 | 196.1 |

Within 2 to 5 % of stock. Render plus frame with eight sequencer tracks playing the same instrument (host, 735 frames): HAUNT 295 us (112 idle), BARD 175 (145), TURBO 242 (195); that is mostly voice rendering, not drawing. The draw code is not slower than stock, so the lag on the device is most likely audio load starving the UI on the same core ([HW-UNPROVEN]; the `h1_load` wiring is in stage 1 / plan B). BARD "not right" needs the owner to say what is wrong.

### Left for others
- Stage 2: step LEDs vanishing on stop (K), REC LED stuck, whole LED bar in a live take.
- Not done: N2 (swing plus late micro on a last step), the T1-ducks-itself change.

## Merge reconciliation (stages 1, 2 and 3 on rebuild/fix1)

After the merge `sh tests/run_gates.sh` showed 12 NEW-FAIL. All 12 were stale gate setups; no firmware bug was found and
no firmware was changed. No gate was weakened: each repaired gate still asserts its original claim, and each fails
again if its repair is reverted (checked by reverting). No golden, baseline or `known_stock.txt` was edited.

| Failures | Cause | Fix | Kind |
|---|---|---|---|
| controls: `drum_black_key_picks_with_rec_off`, `drum_white_key_writes_with_rec_off`, `drum_black_key_picks_while_playing`, `a_drum_step_of_another_lane_is_half_lit`, `a_stopped_take_keeps_its_steps_shown`, `rec_edit_undoes_the_notes_after_an_undo_in_a_take` | Stage 2 assumed entering the sequencer opens T1 (a drum track). Stage 1 now picks the track holding the home instrument; the default home instrument COZY opens T5, a synth, where keys play and write nothing | `enter_plain()` in `g_controls.c` starts on T1's instrument (BONK) as stage 1 did for the older gates | stale gate |
| sound_path: `same_tone_bonk_knobs_50`, `same_tone_bonk_knobs_85`, `ten_drum_keys_in_seq_do_not_clip` | Stage 2: on a drum grid white keys write steps and play nothing (by design), so the "key played in the sequencer" was silent | In the sequencer these cases play through LIVE REC (REC + PLAY), where drum keys sound. BONK at home and in the sequencer is bit-identical (diff ratio 0); ten drum keys peak 0.6219, no clip | stale gate |
| sound_path: `after_presets_while_playing_`, `after_track_changes_`, `after_all_sounds_as_a_fresh_start` | The disturbance tapped key 7 on T1 (BONK) to play it; that now writes or removes the kick on step 5, and re-adding it gives a default velocity and length, so the pattern and its tail differ from a fresh start | New `play_key()`: on a drum track it taps an empty step twice (written, then taken out); on a synth track it plays as before. Home loudness is back within 0.3 to 1 % of a fresh start | stale gate |

Side note, not changed: on a drum track, tapping a white key on a step that holds a note removes it, and tapping it again puts
it back with default velocity and length, not the old values (stage 2 behaviour). Owner to decide if that matters.
