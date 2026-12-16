# Review 4: song saving (plan 4.1, 4.2), dbfa3ae plus persistence changes in 5f5f070..59f747b

The device build 942422f has the same saving code as HEAD: 942422f..59f747b changes only docs.

## Verdict: SAFE WITH CONDITIONS

Pressing SAVE cannot brick the unit. Three separate range checks keep every write inside the data area, and the boot loader and app image are well below it. The only data a save can damage is the songs themselves. The conditions are at the end.

## 1. Flash safety: proven inside 0x98000..0xA7FFF, and nothing else lives there

- **Addresses.** `app/app.h:29-34`: objects 3..10 are at 0x98000, 0x9A000, ... 0xA6000, 0x2000 apart. There are 11 initialisers, which matches `OBJ_NOBJ = 11`. Each object is an A/B pair: `st_sector = map[obj] + copy*0x1000` (`base/device/storage.c:69-77`). The highest sector is 0xA7000, so the range ends at 0xA7FFF.
- **Object index.** The app wrappers only accept `o < 8` (`app/app.c:286-293`). The core computes `slot*4+bank*2+part`, with slot ≤ 1 checked at `core/seq.c:1017,1060`, so the result is ≤ 7.
- **Erase.** `st_erase(base)` erases one 4 KiB sector. `base` is always sector-aligned, so nothing is rounded.
- **Program.** The payload goes to base+256.., with `len ≤ 3840` checked at `storage.c:289`. That ends at base+0x1000 exactly. The 32-byte header goes to `base`. Pages are 256 bytes, written as 256-byte chunks.
- **Overflow.** The song layer writes at most 16 + 2758 bytes per part. The gate measured 2562 bytes; the limit is 3584 (`seq.c:786-788`). The 16-bit length field cannot overflow.
- **Guard 2.** `unity.c:229-242` refuses anything outside `FL_STORE_OK`, which is 0x97000..0xE0000, 0xFC000..0xFF000 or 0xE5000..0xE7000 (`fm1_flash_policy.h:51`).
- **Guard 3.** In RAM, `fl_erase4k_ram` and `fl_prog_ram` check `FL_WRITE_OK` and 4K alignment, and refuse a page that wraps (`fm1_flash.h:210-213,272-274`). `fl_write` checks the whole request before it writes the first page (`fm1_flash_api.h:39-52`).

None of these paths can reach the app area, the head or the key_mac sector.

**What else is in flash, from the repo:**

| Area | Address | Source |
|---|---|---|
| Head (SPL, isd_config) | 0x0..0x4000 | `fm1pkg_make.py:6-10` |
| App area | 0x4000..0x93000 | `fm1pkg_make.py:29-30,128-145`. The image is capped at 0x8DFBC; the h1 gate is lower (`tools/check_size.sh`) |
| XDATA0 | 0x93000..0x97000 | unused by h1 |
| Loop ring | 0xC8000..0xDBFFF | `app.c:269-272` |
| Panel calibration | 0xDC000 | |
| Loop object | 0xDE000 | |
| Update staging | 0xE0000..0xE5000 | |
| Crash log | 0xE2000.. | |
| Debug stats | 0xE4000.. | |
| BT info | 0xE9000 | |
| SDK USR area | 0xEA000.. | |
| State | 0xFC000 | |
| key_mac | 0xFF000 | |

- h1 has no `resources`, `backup` or `xdata2` setting (`app/fm1.toml`), so no other module of the platform writes to 0x98000..0xA7FFF.
- Before dbfa3ae, no commit put anything at 0x98000 (`git log -S`).
- The update loader writes only [0x4000, 0x93000) and its own records. It skips 0x97000..0xE0000 entirely (`bsp/loader/ldr_core.c:15-28,47-50,310-312`; `loader.c:22-26`). An install therefore never erases songs, and never treats them as an update record.
- **Overlap I could not rule out from the repo.** The package's "VM" descriptor covers 0x93000..0xE9000 (`fm1pkg_make.py:145`). M-VAVE's stock firmware may keep its own settings in that range. If the unit ever goes back to stock, those bytes may already have been replaced by the loop ring, and would be by songs. h1 itself ignores foreign bytes there: they need the X0X0 magic, the right type and a header CRC (`storage.c:85-87`). [HW-UNPROVEN what stock keeps there.]

## 2. What happens on the device during a save

- **Same path as the state save.** A song save is two `plat_store_save` calls from `app_frame` in the main loop (`app.c:759` → `ui_seq.c:764-779` → `seq.c:1050`). That is the same path the state save at 0xFC000 already uses every session (`app.c:760-771`), and the same driver the loop ring uses (`plat_data_erase`).
- **Interrupts.** They are off during each erase or page program (`fm1_flash_api.h:31-36,55-58`). Reads happen in 256-byte windows with interrupts off (`unity.c:214-227`).
- **Audio.** The audio buffer is zeroed before each erase (`unity.c:234`, `main_fm1.c:185`), so there is a short silence. USB MIDI and the USB audio input stall for each erase, typically tens of ms, up to the 500 ms / 2 s bound (`fm1_flash.h:221`).
- **Second core.** `fl_enter` refuses to start unless CPU1 has reported that it is idle in RAM (`fm1_flash_access.h`). The second core only works inside the render, which waits for it, so it is idle while the main loop runs.
- **Watchdog.** It is about 8 s (`fm1_wdt_arm(0x0D)`, `main_fm1.c:1532`). The worst case is two song erases at the 2 s bound plus a state save in the same frame: about 6 s, still under 8 s. A part still busy after 2 s resets itself and then the chip, from RAM (`fm1_flash.h:66-82`). That is the same as for every existing save.
- [HW-UNPROVEN] Two erases in a row, and the click or USB gap they cause, have not been seen on a unit. The code path is identical to the state save, which is proven on hardware.

## 3. Data safety

- **Each object is torn-write safe.** The payload is written first and the header last. Both have a CRC, and the copy is read back. A torn copy leaves the previous copy in charge (`storage.c:284-333`).
- **Each song is atomic across its two objects.** A save goes to the bank that does not hold the slot's current song (`seq.c:1019`). A bank counts only when both parts pass the song CRC and carry the same generation (`seq.c:987-997`). A power cut at any point leaves the previous song. The gate `a_power_cut_keeps_the_song_before` covers cuts and torn writes at either write.
- **Generations.** Each save uses the highest generation in any object plus 1 (`seq.c:1020-1024`). Wrapping would take 4×10⁹ saves.
  - Low finding: that scan does not check the CRC. A store object with the X0X0 header, type 3..10 and the H1S8 magic at generation 0xFFFFFFFF would make every later save carry generation 0. The save would say SAVED but could not be loaded. Only foreign or corrupt data could cause this; I don't see a realistic path.
- **Loading.** Both banks are fully checked before anything is applied (`seq.c:1060-1064`). The decoder checks every length and count before reading (`seq.c:865-921,952-961`). The values are then cleaned by `pat_sanitize`, `chain_sanitize` and the tempo clamp (`seq.c:119-174,963`). Fields that are not cleaned are still safe where they are used:
  - `cond` (no division by zero, `seq.c:1155-1176`)
  - notes (guarded at `synth.c:260`)
  - lock params (`synth.c:1955`)
  - echo time (`& 7`, `fx.c`)
  - Not clamped: the echo and reverb levels `mfx` (`synth.c:1466-1473`). A value over 100 could only sound loud; it cannot crash.
- **My experiment.** In a scratch copy I extended the ASan+UBSan gate so the full engine renders audio after each load. It covered:
  - 1500 random sealed corruptions
  - every payload byte of both parts set to 13 edge values (0, 1, 2, 12, 13, 64, 100, 101, 127, 128, 200, 254, 255), resealed, loaded, played for 0.1 s
  - Result: 17,394 loads, no sanitizer report, no NaN or huge output.
  - The shipped gate plays with a NULL fire callback, so it never reached the engine.
- **Boot.** Blank, foreign, old-format (H1S7) or truncated data loads nothing (gates `noise_loads_nothing`, `another_format_is_left_alone`, `a_damaged_bank_falls_back`). The song load is skipped after a failed start (`app.c:535-536,551`).
- **Playing.** Saving and loading are refused while the sequencer plays or the looper is not quiet (`ui_seq.c:717,769`; `seq.c:1017,1060`).
- **Double SAVE.** Harmless: one write. A third press after "SAVE AGAIN" writes again, which is intended.
- **Loading over unsaved work.** Needs a second EDIT and warns "WHAT IS NOT SAVED IS LOST" (`ui_seq.c:735-738,507`).
- **Medium finding (the most severe one).** While "SAVING..." is shown, the save waits up to 2 s for a ringing tail (`ui_seq.c:773`). Pressing KEY 1 or 2 in that time changes `song_slot` (`ui_seq.c:1530-1533`). The save then goes to the other slot, with no "SAVE AGAIN: REPLACE" confirmation. That slot's previous song stays in its other bank, but no screen can reach it. An EDIT load in the same window loads a song, and that song is then saved. Fix: fix the slot when SAVE is pressed and ignore KEY and EDIT while `song_want` is set.

## 4. What is saved and what silently is not

**Saved:**
- the 4 patterns: length, swing, and per track the instrument, algorithm, drum flag, length, speed, level, pan, mute, solo, sends and lane mutes
- each pattern's own sounds
- the steps: notes or lanes, velocity, length, microtiming, condition, ratchet and its rate, slide and lock-only flags, and their locks
- the chain and start pattern, the sidechain, TEMPO, and the sequencer's echo and reverb

**Not saved:**
- Euclid generator settings past 16 per pattern are dropped silently (`seq.c:825`). The steps they laid are kept; only the settings the generator screen remembers are lost.
- `pat->bpm` (not used).
- Undo and the clipboard.
- The instruments' own knobs, presets and other global settings. These live in the state save, not the song.
- The looper.
- The sequencer is not autosaved. A power-off loses anything not SAVEd.
- Each boot loads the newest song, and its TEMPO replaces the state's tempo (`ui_seq.c:755-761`).

## 5. Tests: what they cover and what they miss

- **`g_seq_persist`** (11 checks, ASan+UBSan; I reran it: PASS 11). It tests the song layer well against a RAM object store that can be cut, torn, refuse a write, or return noise. It does not run the engine with loaded data; my experiment above closes that gap.
- **`tests/songs.txt`.** One round trip: two steps, SAVE SAVE, power, check. I could not run it because the host build needs PIL, which is not installed here.
- **The host flash model does not match the device.** `base/host/plat_host.c:1379-1412` keeps objects as RAM arrays: no addresses, no A/B pair, no erase, no read-back. The new APP_STORE_MAP offsets, `storage.c` with them, and the driver are only exercised on hardware.
- **Not tested:**
  - a slot change while a save is pending
  - the UI drawing after a corrupt load
  - erase timing against the watchdog
- **Low findings:**
  - Nothing checks that `SEQ_STORE_N` (app.h) equals `SQ_STORE_OBJS` (seq.h), or that `blob` (3840) is at least `SQ_PART_MAX` (3584). Both hold today.
  - `songs_in_the_data_area_under_the_ring` (`app.c:280`) checks LO and HI but not the hand-written map list. I checked the list by hand and it is right.

## 6. Backup and recovery

**Backup:**
- h1 has no backup or export of songs or state: `backup` is off in `fm1.toml`, and `tools/fm1_backup.py` needs a firmware built with it.
- Nothing else is at risk from SAVE, so there is nothing to back up first.
- I don't know from the repo whether JieLi's own update-mode tools can read out the flash.

**Recovery, from the repo:**
- **A crash or hang in the first 30 s counts as a failed start** (`main_fm1.c:1400,1538-1546`). The next start skips loading both the state and the song (`app.c:535`). SONGS still works in that session (`app.c:534`), so saving any song there, even an empty one, makes it the newest and it loads from then on. Two failed starts in a row bring up safe mode, from which an install works. Four bring up the chip's own update mode.
- **Starts alternate.** A song that crashes the boot would load on every other start until it is saved over.
- **A crash after 30 s (for example on PLAY) does not stop the next boot loading the song.** The sequencer starts stopped, so this cannot loop. An external MIDI Start received at boot is an untested edge case.
- **Reinstalling h1 does not remove songs:** the loader never touches the data area.
- **Installing a build from before dbfa3ae** (its APP_STORE_MAP has 3 objects) ignores the songs completely. That is a clean fallback.
- **No in-firmware recovery:** there is no "erase songs" and no "hold a key at power-on to skip the song".

## Conditions for the first SAVE

1. Stop the sequencer, wait for silence, press SAVE twice, and **don't touch KEY 1/2 or EDIT until "SAVED SONG n" appears** (medium finding above).
2. Leave power on until the toast appears. A cut earlier is safe and only keeps the song before, but it makes the test unclear.
3. Then power-cycle and check the song comes back. Also check that the panel calibration, the state and the looper's loop are unchanged.
4. If it misbehaves at boot: power-cycle once (the next start skips the song) and save over it from SONGS. Or install a build from before dbfa3ae. Keep that build's .fwsc at hand before pressing SAVE.
5. [HW-UNPROVEN] Watch for a USB audio or MIDI dropout of tens of ms during SAVE. It is expected and harmless.
6. Suggested before release, but not needed for the first press:
   - fix the slot when SAVE is pressed
   - add a key held at power-on that skips the song load
   - add `_Static_assert`s for SEQ_STORE_N == SQ_STORE_OBJS and sizeof blob ≥ SQ_PART_MAX
   - check the CRC in the generation scan
   - clamp `mfx` to 0..100 on load
