/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Two pieces of Ultramaster KR-106 (Kayrock Screenprinting, GPL-3.0; commit in THIRD_PARTY_NOTICES.md), in C:
 *   Source/DSP/KR106Oscillators.h   Oscillators::Process, 4th-order PolyBLEP, with the Juno-106 levels
 *   Source/DSP/KR106Voice.h         InitVariance: small fixed differences between voices, and dacToHz's trims
 * bobOS's part: phase step, pulse width and noise come from fm-106's DCO, so both oscillators hear one panel; the pulse's
 * DC is taken out by the line KR-106 has commented out (fm-106 does the same). tests/juno/run.sh compares it. */
#pragma once
#include <stdint.h>

typedef struct {
    float mPos;
    float mSawGain, mPulseGain, mSubGain;
    uint8_t mSubState;
} kr106_osc_t;

#define KR106_SWITCH_RAMP 0.015516818f   /* 1 - exp(-1 / (0.00145 * 44100)) */
#define KR106_GAIN_EPS 1e-4f

static inline void kr106_osc_init(kr106_osc_t *o)
{
    o->mPos = 0.0f;
    o->mSubState = 0;
    o->mSawGain = 1.0f;
    o->mPulseGain = 1.0f;
    o->mSubGain = 0.0f;
}
static inline void kr106_osc_reset(kr106_osc_t *o, const fm106_dco_t *d)
{
    o->mPos = (float)(d->ph >> 8) * (1.0f / 16777216.0f);   /* (0 at a new note) */
    o->mSubState = d->sub_state;
}

static inline __attribute__((always_inline)) float kr106_polyblep(float t, float dt)
{
    float dt2 = dt + dt;
    if (t < dt) {
        float n = t / dt;
        float n2 = n * n;
        return 0.25f * n2 * n2 - 0.66666667f * n2 * n + 1.33333333f * n - 1.f;
    } else if (t < dt2) {
        float u = 1.f - (t - dt) / dt;
        float u2 = u * u;
        return -0.08333333f * u2 * u2;
    } else if (t > 1.f - dt) {
        float n = (t - 1.f) / dt;
        float n2 = n * n;
        return -0.25f * n2 * n2 - 0.66666667f * n2 * n + 1.33333333f * n + 1.f;
    } else if (t > 1.f - dt2) {
        float u = 1.f + (t - 1.f + dt) / dt;
        float u2 = u * u;
        return 0.08333333f * u2 * u2;
    }
    return 0.f;
}

/* Oscillators::Process as a Juno-106 (mPulseInvert; levels 0.6, 0.5, 0.75) */
static inline __attribute__((always_inline)) float kr106_osc_process(kr106_osc_t *o, float cps, float pulseWidth,
                                                                     int sawOn, int pulseOn, int subOn, float subLevel)
{
    o->mPos += cps;
    if (o->mPos >= 1.f) {
        o->mPos -= 1.f;
        o->mSubState = !o->mSubState;
    }
    o->mSawGain   += ((sawOn   ? 1.f : 0.f) - o->mSawGain)   * KR106_SWITCH_RAMP;
    o->mPulseGain += ((pulseOn ? 1.f : 0.f) - o->mPulseGain) * KR106_SWITCH_RAMP;
    o->mSubGain   += ((subOn   ? 1.f : 0.f) - o->mSubGain)   * KR106_SWITCH_RAMP;

    float blepAtReset = kr106_polyblep(o->mPos, cps);

    float saw = 2.f * o->mPos - 1.f;
    saw -= blepAtReset;
    float out = saw * 0.6f * o->mSawGain;

    if (pulseOn || (o->mPulseGain > KR106_GAIN_EPS)) {
        float effPW = 1.f - pulseWidth;
        effPW = effPW < 0.01f ? 0.01f : effPW > 0.99f ? 0.99f : effPW;
        float pulse = (o->mPos < effPW) ? -1.f : 1.f;
        pulse -= (1.f - 2.f * effPW);
        pulse -= blepAtReset;
        float pw2 = o->mPos - effPW;
        if (pw2 < 0.f) pw2 += 1.f;
        pulse += kr106_polyblep(pw2, cps);
        out += pulse * 0.5f * o->mPulseGain;
    }
    if (subOn || (o->mSubGain > KR106_GAIN_EPS)) {
        float subSign = o->mSubState ? -1.f : 1.f;
        float ab = blepAtReset < 0.f ? -blepAtReset : blepAtReset;
        float sub = subSign * (1.f - ab);
        out += sub * 0.75f * subLevel * o->mSubGain;
    }
    return out;
}

/* bobOS: fm106_dco_process_fast's place in the voice, and its noise */
static inline __attribute__((always_inline)) int32_t kr106_dco_process(kr106_osc_t *o, fm106_dco_t *d, uint32_t eff_inc,
    uint8_t pw_slider, uint8_t pw_mode, int32_t lfo_tri, int32_t pw_lo, uint32_t pw_step)
{
    float m = (float)pw_slider;
    if (pw_mode == 0) m *= (float)(32768 + lfo_tri) * (1.0f / 65536.0f);
    if (m > 105.0f) m = 105.0f;
    float pw = 0.5f + ((float)pw_lo + m * (float)pw_step) * (1.0f / 4294967296.0f);
    float s = kr106_osc_process(o, (float)eff_inc * (1.0f / 4294967296.0f), pw, d->saw_on, d->pulse_on,
                                d->sub_on && d->sub_level > 0,
                                (float)FM106_SUB_LEVEL_J106[d->sub_level > 127u ? 127u : d->sub_level] * (1.0f / 32768.0f));
    int32_t total = (int32_t)(s * 32768.0f);
    if (d->noise_level > 0) {
        uint32_t nr = fm106_noise32(&d->noise_seed);
        int32_t raw_n = (int32_t)(nr >> 16) - 32768;
        d->noise_lpf += (9300 * (raw_n - d->noise_lpf)) >> 15;
        int32_t n_level = FM106_NOISE_LEVEL_J106[d->noise_level > 127u ? 127u : d->noise_level];
        total += (((d->noise_lpf * n_level) >> 15) * 11375) >> 12;
    }
    return total;
}

typedef struct { float VcfFrqTrim, VcfWidthTrim, VcaGainScale, PwMinOffset, PwMaxOffset; } kr106_variance_t;

static inline float kr106_rng(uint32_t *seed)
{
    *seed = *seed * 196314165u + 907633515u;
    return (float)*seed / (float)0xFFFFFFFF * 2.f - 1.f;
}
static inline void kr106_variance(kr106_variance_t *o, int voiceIndex)
{
    uint32_t seed = (uint32_t)voiceIndex * 2654435761u + 0x46756E6Bu;
    (void)kr106_rng(&seed);                                  /* mVcfFreqOffset: the Juno-6's */
    o->VcfFrqTrim   = kr106_rng(&seed) * 10.f;
    o->VcfWidthTrim = 1.f + kr106_rng(&seed) * (10.f / 1200.f);
    o->VcaGainScale = 1.f + kr106_rng(&seed) * 0.024f;
    o->PwMinOffset  = kr106_rng(&seed) * 0.02f;
    o->PwMaxOffset  = kr106_rng(&seed) * 0.02f;
}

/* dacToHz's trims, before the DAC's 12 bits */
static inline __attribute__((always_inline)) uint16_t kr106_trim_dac(uint16_t dac, float frqTrim, float widthTrim)
{
    float cv_lin = (float)dac * widthTrim + frqTrim;
    int internal = (int)(cv_lin + 0.5f);
    return (uint16_t)(internal < 0 ? 0 : internal > 16383 ? 16383 : internal);
}
