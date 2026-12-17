# Fix log, round 1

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
