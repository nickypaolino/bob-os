# Third-Party Notices & Attributions

bobOS V08 contains code written for this project and, as they land, C99 ports of open-source DSP under permissive licences. This file says which is which.

---

## Mutable Instruments Eurorack DSP (MIT License)

No Mutable Instruments source code is in this build. These files were written for this project after the general designs of `Plaits` and `Clouds`, and are not ports of them:
- `core/fx.c`: the SPACE plate reverb (after the diffuser and two-loop tank layout in `Clouds`).
- `core/mach_perc.c`: the PERC resonators (after the bridged-T and modal designs in `Plaits`).

`core/mach_bd.c`, `core/mach_sd.c` and `core/mach_hh.c` are bobOS's own earlier drum engines. Each real port is listed here, with its source file and commit, when it lands. The licence is kept below for that.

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
