/* h1 - DSP bricks the instruments share. Header-only, single precision. */
#pragma once
#include "mathx.h"

#ifdef H1_TSIN_BV
extern int16_t bv_sine[1025];
void dsp_init(void);

/* sin(2*pi*t) from shared SRAM bv_sine[1025] Q15 table, t in turns, any value */
H1_INL f32 tsin(f32 t)
{
    f32 x;
    int32_t i;
    t -= (f32)ifloor(t);
    x = t * 1024.0f;
    i = (int32_t)x;
    x -= (f32)i;
    i &= 1023;
    return ((f32)bv_sine[i] + (f32)(bv_sine[i + 1] - bv_sine[i]) * x) * (1.0f / 32767.0f);
}
#else
#define SIN_N 2048
extern f32 sin_tab[SIN_N + 1];
void dsp_init(void);

/* sin(2*pi*t) from the table, t in turns, any value */
H1_INL f32 tsin(f32 t)
{
    f32 x;
    int32_t i;
    t -= (f32)ifloor(t);
    x = t * (f32)SIN_N;
    i = (int32_t)x;
    x -= (f32)i;
    i &= SIN_N - 1;                              /* (a t just under a whole number rounds up to SIN_N; and whatever
                                                  * a number that is not one turns into, it stays in the table) */
    return sin_tab[i] + (sin_tab[i + 1] - sin_tab[i]) * x;
}
#endif

/* MIDI note to Hz (fractional notes fine) */
H1_INL f32 mtof(f32 n) { return 440.0f * exp2fx((n - 69.0f) * (1.0f / 12.0f)); }

/* the polynomial band-limited step: subtract at a saw's wrap, add/subtract at a pulse's edges */
H1_INL f32 blep(f32 t, f32 dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}
H1_INL f32 saw_bl(f32 ph, f32 dt) { return 2.0f * ph - 1.0f - blep(ph, dt); }
H1_INL f32 pulse_bl(f32 ph, f32 dt, f32 duty)
{
    f32 p2 = ph + 1.0f - duty;
    if (p2 >= 1.0f) p2 -= 1.0f;
    return (ph < duty ? 1.0f : -1.0f) + blep(ph, dt) - blep(p2, dt) - (2.0f * duty - 1.0f);
}

/* a state-variable filter (trapezoidal): stable at any cutoff, clean under modulation */
typedef struct Svf { f32 g, k, a1, a2, a3; } Svf;
H1_INL void svf_set(Svf *f, f32 fc, f32 q, f32 isr)
{
    f32 x = fc * isr;
    if (x > 0.42f) x = 0.42f;
    if (x < 0.0002f) x = 0.0002f;
    f->g = tanfx(H1_PI * x);
    f->k = 1.0f / q;
    f->a1 = 1.0f / (1.0f + f->g * (f->g + f->k));
    f->a2 = f->g * f->a1;
    f->a3 = f->g * f->a2;
}
/* one sample; s = two state floats. lp is returned, *bp and *hp optional by the macro below */
#define SVF_TICK(f, s, x, lp, bp) do { \
        f32 v3_ = (x) - (s)[1]; \
        f32 v1_ = (f).a1 * (s)[0] + (f).a2 * v3_; \
        f32 v2_ = (s)[1] + (f).a2 * (s)[0] + (f).a3 * v3_; \
        (s)[0] = 2.0f * v1_ - (s)[0]; \
        (s)[1] = 2.0f * v2_ - (s)[1]; \
        (lp) = v2_; (bp) = v1_; \
    } while (0)

/* white noise from a 32-bit state */
H1_INL f32 noise_s(uint32_t *s) { return (f32)(int32_t)rng_next(s) * (1.0f / 2147483648.0f); }

/* a one-pole coefficient for a time constant in seconds, used once per control block */
H1_INL f32 onepole_k(f32 seconds, f32 rate)
{
    if (seconds <= 0.0f || rate <= 0.0f) return 1.0f;
    return 1.0f - exp2fx(-1.442695f / (seconds * rate));
}

/* ---- Wave 1 Shared DSP Toolkit (dsp_core: single-precision, zero libm, Core-2 safe) ---- */
#define H1_SR_HZ 44117.647f

/* First-order DC blocker: y[n] = x[n] - x[n-1] + r * y[n-1] */
typedef struct DcBlock { f32 x1, y1; } DcBlock;
H1_INL f32 dc_tick(DcBlock *d, f32 x, f32 r)
{
    f32 y = x - d->x1 + r * d->y1;
    if (absf(y) < 1.0e-12f) y = 0.0f;
    d->x1 = x;
    d->y1 = y;
    return y;
}

/* 2-pole Butterworth TPT SVF wrapper (used for anti-alias send/return, 4-pole rumble LPF, BBD pre-LPF) */
typedef struct Bq2 { f32 s[2]; } Bq2;
H1_INL void bq2_butter_set(Svf *f, f32 fc, f32 sr)
{
    f32 isr = sr > 1.0f ? (1.0f / sr) : (1.0f / H1_SR_HZ);
    svf_set(f, fc, 0.70710678f, isr);
}
H1_INL f32 bq2_lp(const Svf *f, Bq2 *b, f32 x)
{
    f32 lp, bp;
    SVF_TICK(*f, b->s, x, lp, bp);
    (void)bp;
    return lp;
}
H1_INL f32 bq2_hp(const Svf *f, Bq2 *b, f32 x)
{
    f32 lp, bp;
    SVF_TICK(*f, b->s, x, lp, bp);
    return x - lp - f->k * bp;
}

/* Settled-state check for click-free bypass (Hardening #3) */
H1_INL int svf_settled(const f32 s[2])
{
    return absf(s[0]) < 1.0e-5f && absf(s[1]) < 1.0e-5f;
}

/* Airwindows-inspired harmonic drive curves (MIT-concept, pure f32) */
H1_INL f32 drv_soft(f32 x) { return tanh_fast(x); }
H1_INL f32 drv_tape(f32 x)
{
    /* Gentle cubic density (Airwindows Density/ToTape spirit): warm odd harmonics, unity near 0 */
    f32 c = clampf(x, -1.5f, 1.5f);
    return c - 0.148148f * c * c * c;
}
H1_INL f32 drv_diode(f32 x)
{
    /* Asymmetric warm even+odd clipping */
    f32 y = x >= 0.0f ? tanh_fast(x * 1.15f) * 0.90f : tanh_fast(x * 0.85f) * 1.05f;
    return y;
}
H1_INL f32 drv_fold(f32 x)
{
    /* West-coast smooth wavefold */
    f32 c = clampf(x, -3.0f, 3.0f);
    return tsin(c * 0.25f);
}

/* Zero-delay 4-pole transistor ladder with tanh saturation (Zavalishin TPT, self-oscillates @ k=4) */
H1_INL f32 zdf_ladder4(f32 s[4], f32 x, f32 g, f32 k)
{
    f32 G = g / (1.0f + g);
    f32 G2 = G * G;
    f32 G3 = G2 * G;
    f32 G4 = G2 * G2;
    f32 S = G3 * s[0] + G2 * s[1] + G * s[2] + s[3];
    f32 u = (x - k * S) / (1.0f + k * G4);
    f32 v, y;
    u = tanh_fast(u);
    v = (u - s[0]) * G; y = v + s[0]; s[0] = y + v;
    v = (y - s[1]) * G; y = v + s[1]; s[1] = y + v;
    v = (y - s[2]) * G; y = v + s[2]; s[2] = y + v;
    v = (y - s[3]) * G; y = v + s[3]; s[3] = y + v;
    return y;
}

/* Placeholder diode ladder (1-sample feedback delay): replace with full implicit ZDF diode solver in Wave 3 ACID */
H1_INL f32 zdf_diode4(f32 s[4], f32 x, f32 g, f32 k)
{
    f32 a = g / (1.0f + g);
    f32 b = a * 0.5f;
    f32 fb = k * s[3];
    f32 u = tanh_fast(x - fb);
    f32 y0, y1, y2, y3, v;
    v = (u + b * s[1] - s[0]) * a; y0 = v + s[0]; s[0] = y0 + v;
    v = (y0 + b * s[2] - s[1]) * a; y1 = v + s[1]; s[1] = y1 + v;
    v = (y1 + b * s[3] - s[2]) * a; y2 = v + s[2]; s[2] = y2 + v;
    v = (y2 - s[3]) * a;            y3 = v + s[3]; s[3] = y3 + v;
    return y3;
}

/* ---- Wave 2 Shared Drum & Sampler Bricks (Plaits-grade bridged-T resonator & Hermite4) ---- */

/* 4-point cubic Hermite interpolation (Catmull-Rom) for pitched SAMPLER playback */
H1_INL f32 hermite4(f32 y0, f32 y1, f32 y2, f32 y3, f32 t)
{
    f32 c0 = y1;
    f32 c1 = 0.5f * (y2 - y0);
    f32 c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    f32 c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

/* The same curve on int16 samples, the same bits as hermite4 on them scaled by 1/32768: twice its coefficients are whole
 * numbers under 2^19, so every step of theirs is exact, and a power of two scales the result without rounding */
H1_INL f32 hermite_i16(int32_t y0, int32_t y1, int32_t y2, int32_t y3, f32 t)
{
    const f32 c0 = (f32)(2 * y1), c1 = (f32)(y2 - y0);
    const f32 c2 = (f32)(2 * y0 - 5 * y1 + 4 * y2 - y3), c3 = (f32)(y3 - y0 + 3 * (y1 - y2));
    return (((c3 * t + c2) * t + c1) * t + c0) * (1.0f / 65536.0f);
}

/* Self-damped bridged-T / SVF bandpass resonator tick (Plaits AnalogBassDrum / AnalogSnareDrum / PERC).
 * Retimed to H1_SR_HZ (44,117.65 Hz) via caller's `isr`.
 * `g` = tan(pi * fc * isr), `k` = 1 / Q (damping); returns bandpass resonance output. */
H1_INL f32 tbridge_tick(f32 s[2], f32 x, f32 g, f32 k)
{
    f32 a1 = 1.0f / (1.0f + g * (g + k));
    f32 a2 = g * a1;
    f32 a3 = g * a2;
    f32 v3 = x - s[1];
    f32 v1 = a1 * s[0] + a2 * v3;
    f32 v2 = s[1] + a2 * s[0] + a3 * v3;
    s[0] = 2.0f * v1 - s[0];
    s[1] = 2.0f * v2 - s[1];
    return v1;
}

/* Fast per-sample damped bridged-T tick using precomputed (a1, a2, a3) from Svf */
H1_INL f32 tbridge_svf(const Svf *f, f32 s[2], f32 x)
{
    f32 v3 = x - s[1];
    f32 v1 = f->a1 * s[0] + f->a2 * v3;
    f32 v2 = s[1] + f->a2 * s[0] + f->a3 * v3;
    s[0] = 2.0f * v1 - s[0];
    s[1] = 2.0f * v2 - s[1];
    return v1;
}

/* Asymmetric diode soft clipper for analog drum punch (Plaits Diode style) */
H1_INL f32 drum_diode(f32 x)
{
    if (x >= 0.0f) return tanh_fast(x * 1.12f) * 0.92f;
    return tanh_fast(x * 0.88f) * 1.04f;
}
