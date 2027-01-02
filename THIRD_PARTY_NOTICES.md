# Third-Party Notices & Attributions

bobOS as a whole is under the GNU General Public License, version 3 only ([LICENSE](LICENSE)), because it contains GPL-3.0 drums and a GPL-3.0 bass. It is built on h1 by Jake Handy, which stays MIT ([LICENSE-h1-MIT](LICENSE-h1-MIT)). Whoever gets a bobOS build is entitled to its complete source: this repository at the commit it was built from.

The drums, the 303, the JUNO and the SYNTH machine are other people's published DSP. Their source is in `third_party/`, each folder with its author's licence. bobOS's own part is the adapters (`core/dr_*.c`, `core/mach_303.c`, `core/bass_voice.c`, `core/bass_mini.c`, `core/bass_bg.c`, `core/bass_mt.c`, `core/mach_juno.c`, `core/mach_synth.c`, `core/mach_synth_dsp.c`), which hand over the knobs, the note and the level. `tests/drums/run.sh` compares each drum with its author's untouched code, `tests/v08_drums.c` the 303 with X0X's, and `tests/juno/run.sh` the JUNO with fm-106 and KR-106: no sample differs. (On the FM-1 the JUNO is tuned for its 44,117.65 Hz, and its voices have KR-106's small differences.)

| Folder | What bobOS plays from it | Source and commit | Licence |
| --- | --- | --- | --- |
| `third_party/x0x` | the 808, the 909 (with ER-99's hat and ride samples), the 303, the seven drive types, TB-3PO bassline generator (after schwung-tb3po / Phazerville Hemisphere `TB_3PO` by djphazer and contributors, GPL-3.0) | [charlesvestal/fm1-x0x](https://github.com/charlesvestal/fm1-x0x) `ce13c53c5c`, Charles Vestal | GPL-3.0-only |
| `third_party/hortator` | FM kicks, snares, claps, cymbals and percussion | [DeadActive/hortator](https://github.com/DeadActive/hortator) `44c9ad4aa5`, on Felucca by Leo Kuroshita, Hügelton Instruments | GPL-3.0-only |
| `third_party/ravel` | snares, claps and percussion | [De-Pattern/Ravel_FM1](https://github.com/De-Pattern/Ravel_FM1) `62626d9dcf` | GPL-3.0 |
| `third_party/sloop3`, `core/speaker.h` | the 606; what brings kicks and basses out of the built-in speaker; Wave A SYNTH engines (`TRIO` stabs, `DIGITAL` 4-op FM e-pianos, `WHEEL` tonewheel organ) | [isod89/sloop3-fm1](https://github.com/isod89/sloop3-fm1) `c49c4b94cb` | GPL-3.0 |
| `third_party/fmini1` | thirteen basses: its Minimoog voice and patches | [ruppert/fmini-1](https://github.com/ruppert/fmini-1) `193f47f`, on Felucca-Engines by Leo Kuroshita, Hügelton Instruments (MIT) | GPL-3.0-only, MIT |
| `third_party/fomajam` | the Simmons drums and the CR-78 bongos | [konsumer/fomajam](https://github.com/konsumer/fomajam) `bf21d39510` | GPL-3.0-only |
| `third_party/loom` | the tambourine; the clang (digisophie, Matt Estela, MIT) | [charlesvestal/fm1-loom](https://github.com/charlesvestal/fm1-loom) `68b855fbd8` | MPL-2.0, MIT |
| `third_party/fm106` | the JUNO: oscillators, filter, envelope, high-pass, chorus, and Roland's 128 factory patches | [patttf/fm-106](https://github.com/patttf/fm-106) `a17aeb5`, PatttF | GPL-3.0-only |
| `third_party/kr106` | the JUNO's second oscillator (OSC B) and the small differences between its voices, in C | [kayrockscreenprinting/ultramaster_kr106](https://github.com/kayrockscreenprinting/ultramaster_kr106) `bc15cae`, Kayrock Screenprinting | GPL-3.0 |
| `third_party/mutable` | Plaits, Peaks and Braids drums, in C | [pichenettes/eurorack](https://github.com/pichenettes/eurorack) `f4cfa76970`, [stmlib](https://github.com/pichenettes/stmlib) `d18def816c`, Emilie Gillet | MIT |
| `third_party/elixir` | VERB's PLATE, HALL and SPRING reverbs, and its tape echo (not used yet); PLATE is Clouds' (Mutable Instruments, Emilie Gillet, MIT) in fixed point | [dmajka/elixir](https://github.com/dmajka/elixir) `da9417e`, on Felucca by Leo Kuroshita, Hügelton Instruments | GPL-3.0-only, MIT |
| `third_party/minitone` | VERB's ELEK reverb; four basses (`SID SAW`, `WARM SUB`, `SAW+SINE`, `ANALOG SAW`), with reSID 0.16 (Dag Lem, GPL-2.0-or-later) for `SID SAW`; Wave 2B SYNTH `SY CHIP` chord-arp engine (`chip_engine.h`) | [eldontyrellcorp/Mini-Tone](https://github.com/eldontyrellcorp/Mini-Tone) `6803c6c`, Stephane Schmitz, on Felucca by Leo Kuroshita, Hügelton Instruments | GPL-3.0-only, GPL-2.0-or-later |
| `third_party/clipper` | Wave 2B SYNTH `MACRO` engine (`CHORD`, `SWARM`, `ADDTV`, `SPEECH` + vactrol LPG, `macro_engine.h`) | [isod89/clipper-fm1](https://github.com/isod89/clipper-fm1) `7bc15a9`, 3dSam, on Felucca by Leo Kuroshita, Hügelton Instruments | GPL-3.0-only |
| `third_party/bigorna` | four basses (`SWARM GRIND`, `LOW SWARM`, `SYNC GRIND`, `GRIT FM`, seed 1000; RAT diode table from Erica Synths LXR, GPL-3.0-only) | [nzimas/bigorna](https://github.com/nzimas/bigorna) `dae0ab5` | GPL-3.0-only |
| `third_party/drumtonic` | the filter: VERB's low cut | [fc79/drumtonic](https://github.com/fc79/drumtonic) `082f49e`, fc79 | GPL-3.0-only |
| `third_party/saira`, `core/ui_font_data.h` | Saira Condensed Bold (17, 24, 30, 60 px) and Saira Extra Condensed SemiBold (16 px) UI bitmap font tables | [Omnibus-Type/Saira](https://github.com/Omnibus-Type/Saira), Héctor Gatti & The Saira Project Authors | SIL OFL-1.1 |

Ten of the 303's sounds are other settings of the same code (`PRE` in `core/mach_303.c`). ACID, BRIGHT, MELLOW, SQUELCH and SQR DARK are X0X's own test settings (`tools/drive_line.h`, the commit above). ACID SQR and ACID RAGE are presets of [w0ts/optimist](https://github.com/w0ts/optimist) `209c1f7` (`firmware/src/engines/acid/eng_acid.c`, GPL-3.0-only). ROUND ACID, SUB ACID and OPEN RAT are bobOS's.

What X0X itself is built on, from its own list (`third_party/x0x/LICENSING.md`): the 909 after 9W9 (athousanddetails) and ER-99 (Matthew Cieplak), the 808 after 8W8 (athousanddetails) and sc808 (Yoshinosuke Horiuchi, Sam Aaron), the 303 after Open303 (Robin Schmidt, MIT), jc303 (midilab), dm-Rat (Dave Mollen) and Kerem Kilic's work in Optimist.

---

## Mutable Instruments (MIT License)

The drums in `third_party/mutable` are ports of Mutable's code, under:

```text
Copyright (c) 2014-2022 Emilie Gillet (Mutable Instruments)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## Airwindows DSP Concepts (MIT License)

Written for this project after ideas in Airwindows, not ported from its source: saturation, tape density and lo-fi decimation (`core/dsp.h` `drv_tape`, `core/mach_dtsmp.c` crush):

```text
Copyright (c) Chris Johnson (Airwindows)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## M11: STAB Lightweight Chord Engines (`core/mach_stab.c`, `core/stab_pcm.h`)
- **DUBWISE** (`aviron3/fm-1`, `firmware/src/eng_stab.c`, GPL-3.0-only) — fixed-point Q15 alternating saw/square chord oscillators & cascaded integer TPT SVF (`DUBWISE HALF`, `DUBWISE WIDE`, `DUBWISE RAVE`).
- **DUB-1** (`sbegueria/fm1-dub`, `firmware/src/dsp/amb.c`, GPL-3.0-only) — mono TPT SVF + 160 Hz dub HPF chord voices (`DUB-1 SAWS`, `DUB-1 NOISE`, `DUB-1 PAD`, `DUB-1 RAVE`, `DUB-1 WHEEL`, `DUB-1 ORGAN`, `DUB-1 UKG`).
- **Chordism** (`charlesvestal/fm1-chordism`, `app/dsp/chd.c`, MIT) — branchless wavefolder (`WAVEFOLD DUB`, `WAVEFOLD BRS`) & Chebyshev harmonic recurrence (`CHEBYSHEV PAD`).
- **dubengine** (`marwanfarha/dubengine`, `firmware/src/dsp/amb.c`, GPL-3.0-only) — `FM_ALG2` 2-op FM with 2-sample feedback (`DUB-1 FM KEYS`, `FM RAVE`, `FM HORN`).
- **DUBPLATE** (`KyleWerle/DUBPLATE`, GPL-3.0-only) — single-layer detuned tri-saw dark chord (`DUBPLATE DARK`).
- **RAVE 93** (`RossFader93/rave93`, GPL-3.0-only) — pitched 1-shot ADPCM chord pattern (`RAVE93 ADPCM`, `UKG ADPCM`, `M1 ORGAN WT`).
