# Third-Party Notices & Attributions

bobOS V08 incorporates clean-room C99 single-precision adaptations of open-source DSP algorithms under permissive licenses, re-timed to the M-VAVE FM-1 `44,117.647 Hz` DAC clock and written using `core/mathx.h` / `core/dsp.h` primitives.

---

## Mutable Instruments Eurorack DSP Algorithms (MIT License)

Algorithms adapted into C99 from Mutable Instruments STM32 modules (`Plaits`, `Clouds`, `Rings`, `stmlib`):
- `core/fx.c`: Dattorro/Griesinger plate reverb topology (`Clouds` `reverb.h` diffuser + modulated 2-loop tank rescaled to 22.05 kHz).
- `core/mach_bd.c`: `AnalogBassDrum` (bridged-T self-damped resonator + FM attack + diode saturation) and `SyntheticBassDrum` (phase-continuous sine/tri + dual pitch envelope + click) topologies (`Plaits`).
- `core/mach_sd.c`: `AnalogSnareDrum` (dual coupled bridged-T resonators + filtered wire noise) and `SyntheticSnareDrum` topologies (`Plaits`).
- `core/mach_hh.c`: `HiHat` (6-oscillator Schmitt metallic square bank + ring-mod matrix + resonant BP/HPF) topology (`Plaits`).
- `core/mach_perc.c`: Retuned bridged-T membrane resonator and 3-mode modal percussion topologies (`Plaits`).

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

Saturation, tape density, and lo-fi decimation concepts (`core/dsp.h` `drv_tape`, `core/mach_dtsmp.c` crush):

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
