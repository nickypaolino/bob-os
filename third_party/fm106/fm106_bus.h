/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-106's output stage (PatttF, GPL-3.0-only): what fm106_audio_render does after the voices, high-pass, VCA level and
 * chorus, for a block at a time. bobOS: each stage runs over the whole block before the next, with the switches decided
 * outside the loops; the sums and their order are fm106_hpf_process's and fm106_chorus_process's, and so are the numbers.
 * The delay's taps are 72 to 238 samples back: never in the block that is being written, so they are read first. */
#pragma once
#include "fm106_voice.h"

static inline __attribute__((always_inline)) float fm106_tiny15(float s) { return s > -1.0e-15f && s < 1.0e-15f ? 0.0f : s; }

/* fm106_hpf_process (continuous float domain: eliminates 1-bit >>6 tail quantization fizz!) */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_hpf_block(fm106_hpf_t *h, const float *in, float *out)
{
    uint32_t i;
    {
        float s = h->dc_state;
        FM106_UNROLL
        for (i = 0; i < FM106_BLOCK; i++) {
            const float x = in[i] * (3.0f / 64.0f);
            s = s + (x - s) * (837.0f / 16777216.0f);
            out[i] = x - s;
        }
        h->dc_state = fm106_tiny(s);
    }
    if (h->mode == 0) {
        float s1 = h->bb_s1, s2 = h->bb_s2;
        for (i = 0; i < FM106_BLOCK; i++) {
            const float x = out[i];
            float d = (x - s1) * (70704.0f / 16777216.0f), lp = s1 + d, y;
            s1 = lp + d;
            y = lp + (x - lp) * (27019.0f / 32768.0f);
            d = (y - s2) * (86019.0f / 16777216.0f);
            lp = s2 + d;
            s2 = lp + d;
            y = lp + (y - lp) * (2979.0f / 32768.0f);
            out[i] = x + y * (77000.0f / 32768.0f);
        }
        h->bb_s1 = fm106_tiny(s1);
        h->bb_s2 = fm106_tiny(s2);
    } else if (h->mode >= 2) {
        const float g = h->mode == 2 ? 277423.0f / 16777216.0f : 856006.0f / 16777216.0f;
        float s = h->hp_state;
        FM106_UNROLL
        for (i = 0; i < FM106_BLOCK; i++) {
            const float x = out[i], d = (x - s) * g, lp = s + d;
            s = lp + d;
            out[i] = x - lp;
        }
        h->hp_state = fm106_tiny(s);
    }
}

/* fm106_bbd_filter_process */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_bbd_block(fm106_bbd_filter_t *f, const float *in, float *out)
{
    float a = f->ic1, b = f->ic2;
    uint32_t i;
    FM106_UNROLL
    for (i = 0; i < FM106_BLOCK; i++) {
        const float v3 = in[i] - b;
        const float v1 = 0.35198975f * a + 0.29074097f * v3;
        const float v2 = b + 0.8260784f * v1;
        a = 2.0f * v1 - a;
        b = 2.0f * v2 - b;
        out[i] = v2;
    }
    f->ic1 = fm106_tiny15(a);
    f->ic2 = fm106_tiny15(b);
}

/* one side's tap of the delay; depth: in samples, the right side's negative */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_tap_block(const fm106_chorus_t *c, uint32_t ph, uint32_t inc, float depth, float *out)
{
    const int16_t *buf = c->buf;
    uint32_t i, wr = c->wr_idx;
    for (i = 0; i < FM106_BLOCK; i++, wr++) {
        int32_t tri, whole;
        float del, t;
        uint32_t r;
        ph += inc;
        tri = (int32_t)(ph >> 16) - 32768;
        if (tri < 0) tri = -tri;
        del = 154.0f + (float)((tri - 16384) << 1) * (1.0f / 32768.0f) * depth;
        whole = (int32_t)del;
        t = del - (float)whole;
        r = wr - 1u - (uint32_t)whole;
        {
            const float y0 = (float)buf[(r + 1u) & FM106_CHORUS_MASK], y1 = (float)buf[r & FM106_CHORUS_MASK];
            const float y2 = (float)buf[(r - 1u) & FM106_CHORUS_MASK], y3 = (float)buf[(r - 2u) & FM106_CHORUS_MASK];
            out[i] = fm106_hermite_f(t, y0, y1, y2, y3);
        }
    }
}

/* one side's summer and line driver: smooth continuous float */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_sum_block(fm106_analog_stage_t *f, const float *dry, const float *wet, float *out)
{
    float s = f->s;
    uint32_t i;
    for (i = 0; i < FM106_BLOCK; i++) {
        const float x = dry[i] * (21209.0f / 32768.0f) + wet[i] * (30892.0f / 32768.0f);
        const float d = 0.749453f * (x - s), y = d + s;
        s = y + d;
        out[i] = fm106_soft_limit_flt(y);
    }
    f->s = fm106_tiny(s);
}
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_line_block(fm106_analog_stage_t *f, const float *in, float *out)
{
    float s = f->s;
    uint32_t i;
    FM106_UNROLL
    for (i = 0; i < FM106_BLOCK; i++) {
        const float d = 0.749453f * (in[i] - s), y = d + s;
        s = y + d;
        out[i] = y;
    }
    f->s = fm106_tiny(s);
}

/* the voices' sum -> left and right. The VCA level goes from v0 by dv a sample. mode: OFF, I or II */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_bus_block(fm106_hpf_t *h, fm106_chorus_t *c, const float *raw, float v0, float dv, float *l, float *r)
{
    float x[FM106_BLOCK];
    float dry[FM106_BLOCK], wet[FM106_BLOCK];
    const uint32_t wr = c->wr_idx;
    uint32_t i;
    fm106_hpf_block(h, raw, x);
    for (i = 0; i < FM106_BLOCK; i++) {
        dry[i] = fm106_soft_limit_flt(x[i] * v0);
        v0 += dv;
    }
    if (c->mode == FM106_CHORUS_OFF) {
        float ds = c->line_l.s - c->line_r.s;
        if (ds < 2.0f && ds > -2.0f) c->line_r.s = c->line_l.s;
        {
            const int same = c->line_l.s == c->line_r.s;
            fm106_line_block(&c->line_l, dry, l);
            if (same) {
                c->line_r.s = c->line_l.s;
                FM106_UNROLL
                for (i = 0; i < FM106_BLOCK; i++) r[i] = l[i];
            } else fm106_line_block(&c->line_r, dry, r);
        }
    } else {
        const uint32_t inc = c->mode == FM106_CHORUS_I ? 50098u : 84114u;
        const float depth = c->mode == FM106_CHORUS_I ? 81.0f : 75.0f;
        fm106_tap_block(c, c->lfo_ph, inc, depth, wet);
        fm106_bbd_block(&c->filt_l, wet, wet);
        fm106_sum_block(&c->line_l, dry, wet, l);
        fm106_tap_block(c, c->lfo_ph, inc, -depth, wet);
        fm106_bbd_block(&c->filt_r, wet, wet);
        fm106_sum_block(&c->line_r, dry, wet, r);
        c->lfo_ph += inc * FM106_BLOCK;
    }
    fm106_bbd_block(&c->filt_in, dry, wet);      /* (OFF too, so that the chorus can come in without a hole) */
    for (i = 0; i < FM106_BLOCK; i++) {
        float w = wet[i];
        if (w > 32767.0f) w = 32767.0f;
        else if (w < -32767.0f) w = -32767.0f;
        c->buf[(wr + i) & FM106_CHORUS_MASK] = (int16_t)fm106_f2i_round(w);
    }
    c->wr_idx = (wr + FM106_BLOCK) & FM106_CHORUS_MASK;
}
