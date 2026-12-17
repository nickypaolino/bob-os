# Drum lanes: what each lane really plays (BONK, TILT, PLUNK)

> Stale: fixed in `4228ebb`; drums fire 60 + i, `core/synth.c:1979`.

Source: snapshot fb70480. "V" = verified in code, "I" = inference (sound judged from DSP parameters, not heard).

## How a lane becomes a sound (V)
- `core/synth.c:1853-1858` seq_on_fire: lane i -> `voice_on_part(36 + i, ...)`.
- Every drum instrument picks the drum by `type = note % 12` (bonk.c:80, tilt.c:98, plunk.c:78) with the
  SAME enum in all three: `KICK, RIM, SNARE, CLAP, TOML, TOMM, HAT, TOMH, SHAKE, COW, OHAT, CRASH`
  (bonk.c:19, tilt.c:31, plunk.c:23). So lane i == drum type i, for every algorithm.
- `ui_seq.c:10` labels assume a GM-like order (`KCK SNR CLP CHH OHH RIM TM1 TM2 RDE COW SHK CRS`), which is
  wrong for 9 of 12 lanes. Only lane 0 (kick), 9 (cowbell), 11 (crash) are right.

## SECOND BUG, same cause, louder than the labels (V)
The drums are tuned by the octave they are played in: `oct = (note - 60 - type) / 12`, pitch shift
`oct * 5` semitones (bonk.c:104-105, tilt.c:127-128, plunk.c:110-111), `oct * 12` in TILT CLICK and PLUNK CHIME.
Lane notes 36..47 are oct = -2, so every sequenced drum is **10 semitones lower** than the same drum played
live at OCT 0 (live keys are `53 + key`, ui.c:552, so live C = 60), and **24 semitones lower** on TILT CLICK and
PLUNK CHIME. Example: BONK low tom 88 Hz -> 49 Hz = a kick. That is why the "OHH" lane (really low tom) sounds
like a kick, and why the whole sequenced kit sounds dull/muddy next to the live kit.
**Fix: `int note = 60 + lane_type;` in synth.c:1857** (one line; the gate loop at 1859-1861 matches on `note`
so it follows). Do this together with the relabel, or the new labels will still sound wrong.

## Per instrument: lane, current label, real sound, correct label
BONK (same 12 drums in all 8 kits, kits only recolour them; V). TILT identical roles (V); its CLICK kit makes
every lane a tuned blip at `523 Hz * 2^(deg/12)` (tilt.c:76,129), so roles are nominal there (I: still fine
to keep the role names).

| lane | now | BONK / TILT real sound                  | label |
|-----:|-----|-----------------------------------------|-------|
| 0 | KCK | kick                                         | KICK |
| 1 | SNR | rim (short 470/880 Hz click)                 | RIM  |
| 2 | CLP | snare                                        | SNR  |
| 3 | CHH | clap (three-burst noise)                     | CLAP |
| 4 | OHH | low tom (49 Hz in seq = kick-like, see above)| LTOM |
| 5 | RIM | mid tom                                      | MTOM |
| 6 | TM1 | closed hat (chokes open hat)                 | CHH  |
| 7 | TM2 | high tom                                     | HTOM |
| 8 | RDE | shaker (band-passed noise, no ride exists)   | SHKR |
| 9 | COW | cowbell                                      | COW  |
|10 | SHK | open hat                                     | OHH  |
|11 | CRS | crash                                        | CRSH |

PLUNK: samples per kit from `KITS[kit][type]` (plunk.c:31-57). Algo 5 TAPE uses the WORLD kit, 6 TINY uses
HANDS, 7 DICE picks a random sample on every hit (plunk.c:78,84) so it has no fixed lanes (show "RND").
Numbers in () are semitone offsets (semis5/5).

| lane | now | WORLD (TAPE)   | HANDS (TINY)     | HALL            | SHOP             | CHIME          |
|-----:|-----|----------------|------------------|-----------------|------------------|----------------|
| 0 | KCK | darbuka low DUM | low conga TMBA(-3)| bass drum BASS | cajon(-12) CAJN  | kalimba(-24) MBR1 |
| 1 | SNR | darbuka rim TEK | claves CLAV      | snare rim STIK  | woodblock(-5) WOOD| glock(+12) GLK1 |
| 2 | CLP | frame drum(+10) FRAM | high conga QNTO  | snare SNR       | brake drum BRAK  | kalimba MBRA   |
| 3 | CHH | finger cym ZILL | clap CLAP        | slapstick SLAP  | slapstick(-4) SLAP| zill(+5) ZILL |
| 4 | OHH | slit drum LOG   | low conga(+2) TMB2| timpani(-5) TIM1| brake(-12) BRK2 | chime(-12) CHM1 |
| 5 | RIM | balafon BALA    | bongo(-5) BNG1   | timpani TIM2    | anvil(-12) ANV1  | chime(-7) CHM2 |
| 6 | TM1 | shaker SHKR     | cabasa CABS      | triangle short TRI| closed hat CHH | triangle(+5) TRI |
| 7 | TM2 | balafon(+5) BAL2| bongo BNG2       | timpani(+5) TIM3| anvil(-5) ANV2   | chime(-3) CHM3 |
| 8 | RDE | hand bell BELL  | shaker SHKR      | woodblock WOOD  | cabasa(-7) CABS  | glock GLK2     |
| 9 | COW | agogo(-2) AGGO  | cowbell COW      | chime CHIM      | cowbell(-4) COW  | glock(+7) GLK3 |
|10 | SHK | bell(-7) BEL2   | cajon CAJN       | triangle open TRIO| anvil(+3) ANV3 | bell BELL      |
|11 | CRS | gong GONG       | tambourine TAMB  | cymbal CYM      | brake(+7) BRK3   | gong(+12) GONG |

## Which lane to drop: lane 5 (mid tom slot) on all three (recommendation)
- Owner's guess "TM1/TM2" is lanes 6/7 = **closed hat** and high tom: do NOT drop lane 6, it is the most-used drum.
- Lane 5 is the weakest everywhere (V from the tables): on BONK and TILT it is the middle of three toms that
  differ only in pitch (K1 TUNE / a lock covers it). On PLUNK lane 5 is ALWAYS a re-pitched copy of a
  neighbouring lane's sample: WORLD bala=lane7, HANDS bongo=lane7, HALL timp=lanes4/7, SHOP anvil=lanes7/10,
  CHIME chime=lanes4/7. Dropping it loses no unique sound in any kit of any instrument.
- One rule for all three instruments means one lane table in the UI and no per-instrument special case.
- Runner-up if the owner wants three toms: drop shaker (lane 8) on BONK/TILT (I: least distinct of the noise
  hits next to CHH); on PLUNK that would lose unique samples, so lane 5 stays the PLUNK choice regardless.

## Black-key layout (11 keys, F3..G5 keyboard: F#3 G#3 A#3 C#4 D#4 F#4 G#4 A#4 C#5 D#5 F#5)
Keep lane bit index == drum type (0..11, bit 5 simply unused) so existing patterns and `note = 60 + type`
stay trivial; map key -> type with an 11-entry table. Grouped by the keyboard's 3-2-3-2-1 black groups:

| black key | F#3 | G#3 | A#3 | C#4 | D#4 | F#4 | G#4 | A#4 | C#5 | D#5 | F#5 |
|-----------|-----|-----|-----|-----|-----|-----|-----|-----|-----|-----|-----|
| type      | 0   | 2   | 3   | 6   | 10  | 4   | 7   | 1   | 8   | 9   | 11  |
| BONK/TILT | KICK| SNR | CLAP| CHH | OHH | LTOM| HTOM| RIM | SHKR| COW | CRSH|
| WORLD/TAPE| DUM | FRAM| ZILL| SHKR| BEL2| LOG | BAL2| TEK | BELL| AGGO| GONG|
| HANDS/TINY| TMBA| QNTO| CLAP| CABS| CAJN| TMB2| BNG2| CLAV| SHKR| COW | TAMB|
| HALL      | BASS| SNR | SLAP| TRI | TRIO| TIM1| TIM3| STIK| WOOD| CHIM| CYM |
| SHOP      | CAJN| BRAK| SLAP| CHH | ANV3| BRK2| ANV2| WOOD| CABS| COW | BRK3|
| CHIME     | MBR1| MBRA| ZILL| TRI | BELL| CHM1| CHM3| GLK1| GLK2| GLK3| GONG|
| DICE      | RND (all)                                                         |

As C: `static const uint8_t BK_TYPE[11] = {0,2,3,6,10,4,7,1,8,9,11};` black key keyboard indices
(key = note - 53): `{1,3,5,8,10,13,15,17,20,22,25}`.
Label storage: BONK/TILT one 11x5 table; PLUNK 5 kits x 11 x 5 B = 275 B Flash (I: affordable; or show the
role labels for PLUNK too and accept they are approximate).

## Notes for the builder
- Lane select on a black key must not also toggle a step (white keys only toggle). Owner asked: while live,
  first tap of a black key is silent select, a quick second tap previews over the recording (UI work, ui_seq.c:484).
- Euclid state is stored per lane index (seq.h:157-161, 12 lanes); keep the 12-slot arrays, just never expose type 5.
- Verified only by reading code; no audio rendered. Pitches above computed from the DRUMS tables.
