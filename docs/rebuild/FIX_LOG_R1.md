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
