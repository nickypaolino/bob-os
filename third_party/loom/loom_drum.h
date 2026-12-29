/* SPDX-License-Identifier: MPL-2.0 */
/* LOOM-8's tambourine and clang (Charles Vestal, https://github.com/charlesvestal/fm1-loom, commit
 * 68b855fbd844fe1d308ca1afea5926a2be8ba007): an excerpt of app/dsp/drumline.c, word for word but where marked "bobOS": the
 * voice holds only what these two models read, and start() and render_voice() keep only their cases. The clang's core is
 * digisophie (Matt Estela, MIT: digisophie.c and .h here, unchanged). tests/drums/loom_ref.c compares both with LOOM-8 whole. */
#pragma once
#include <stdint.h>
#include "digisophie.h"
#define SR 44100.0f                              /* synth.h SY_SR */
#define SUB 32
enum { DM_TAMB, DM_CLANG, NDM };                 /* bobOS: two of the models */
/* a model's length range, seconds to -60 dB at the length knob's ends, and its trim (the balanced gain) */
typedef struct { float dec_lo, dec_hi, trim; } dm_spec_t;
static const dm_spec_t SPEC[NDM] = {[DM_TAMB] = {0.03f, 1.5f, 1.5f}, [DM_CLANG] = {0.03f, 4.0f, 2.26f}};
static const float JINGLE_HZ[6] = {4120.0f, 5230.0f, 6010.0f, 7340.0f, 8560.0f, 9870.0f};
typedef struct {                                  /* bobOS: dvoice_t's fields for these two */
    uint8_t on, model;
    uint32_t rng;
    float env, k, env2, k2, g;
    float f1, f2, c1, a, b;
    uint32_t mp[6], mi[6];
    struct ds_voice ds;
    struct ds_params dp;
    uint8_t dtrig, dfold;
} dvoice_t;
static inline float noise(uint32_t *r)
{
    *r = *r * 1664525u + 1013904223u;
    return (float)(int32_t)*r * (1.0f / 2147483648.0f);
}
static inline float dec_k(float t) { return fm_expf(-6.9078f / (fm_maxf(t, 0.001f) * SR)); }
static inline float lp_c(float hz) { return 1.0f - fm_expf(-FM_TWO_PI * fm_minf(hz, 18000.0f) / SR); }
static void clang_start(dvoice_t *v, float note, const float *kn, const uint8_t *k2, int vel)
{
    float hz = 440.0f * fm_exp2f((note - 69.0f) * (1.0f / 12.0f));
    v->dp.phase_inc = (uint16_t)fm_clampf(hz * (65536.0f / SR), 8.0f, 24576.0f);   /* (digitakt.c's units) */
    v->dp.color = (uint8_t)(kn[0] * 127.0f + 0.5f);
    v->dp.metal = (uint8_t)(kn[1] * 127.0f + 0.5f);
    v->dp.model = (uint8_t)(k2[0] & 3u);
    v->dp.sweep = (int8_t)((int)k2[1] - 64);
    v->dp.feedback = k2[2];
    v->dp.velocity = (uint8_t)vel;
    v->dfold = k2[3];
    v->dtrig = 1;
    ds_voice_init(&v->ds);
}
/* bobOS: start()'s lines for the two: k1..k4 the knobs 0..1, k2nd the second page's four 0..127 */
static void loom_start(dvoice_t *v, int model, int vel, float semi, float k1, float k2, float k3, float k4, const uint8_t *k2nd)
{
    const dm_spec_t *sp = &SPEC[model];
#ifndef LOOM_NO_TAMB
    int i;
#endif
    float dec;
    {
        uint32_t rng = v->rng;
        uint8_t *z = (uint8_t *)v;
        uint32_t n;
        for (n = 0; n < sizeof *v; n++)
            z[n] = 0;
        v->rng = rng;
        v->on = 1;
        v->model = (uint8_t)model;
    }
    dec = sp->dec_lo * fm_powf(sp->dec_hi / sp->dec_lo, k2) * 1.0f;   /* (lscale at its middle) */
    v->env = 1.0f;
    v->k = dec_k(dec);
    v->env2 = 1.0f;
    v->k2 = v->k;
    v->g = (float)vel * (1.0f / 127.0f) * sp->trim;
    switch (model) {
#ifndef LOOM_NO_TAMB
    case DM_TAMB: {                                   /* jingles: six high partials (jingle = how long they
                                                       * ring, their share) and a high-passed noise (hiss = its share and
                                                       * its ring-out); tone = brightness */
        float ratio = fm_exp2f((k1 - 0.73f) * 0.8f + semi * (1.0f / 12.0f));
        for (i = 0; i < 6; i++) {
            v->mi[i] = (uint32_t)(JINGLE_HZ[i] * ratio * (4294967296.0f / SR));
            v->mp[i] = v->rng * (uint32_t)(i * 0x3C6EF372u + 0x9E3779B9u);
        }
        v->c1 = lp_c(2500.0f * fm_exp2f(1.5f * k1));
        v->k2 = dec_k(fm_maxf(0.01f, dec * (0.15f + 0.85f * k3)));   /* the partials */
        v->k = dec_k(fm_maxf(0.01f, dec * (0.1f + 0.9f * k4)));      /* the noise */
        v->a = 0.35f + 0.65f * k4;                    /* the noise's share */
        v->b = 0.3f + 0.7f * k3;                      /* the partials' share */
        break;
    }
#endif
    case DM_CLANG: {                                  /* the length: the key's envelope (env / k), as the
                                                       * Digitakt's AMP was digisophie's */
        float kn[2] = {k3, k4};
        clang_start(v, fm_clampf(k1 * 127.0f + semi, 0.0f, 127.0f), kn, k2nd, vel);
        v->g = sp->trim;                              /* (the velocity: the core's own, into its soft clip) */
        v->env2 = 0.0f;
        break;
    }
    }
}
static void clang_render(dvoice_t *v, float *t, int m, float *envp)
{
    int32_t buf[SUB];
    int i;
    float env = *envp, k = v->k, g = v->g * (1.0f / 2147483648.0f);
    ds_voice_render(&v->ds, &v->dp, v->dtrig, buf, (uint32_t)m);
    v->dtrig = 0;
    ds_fold_block(buf, (uint32_t)m, v->dfold);
    for (i = 0; i < m; i++) {
        t[i] = (float)buf[i] * env * g;
        env *= k;
    }
    *envp = env;
}
/* bobOS: render_voice()'s lines for the two */
static void loom_render(dvoice_t *v, float *t, int m)
{
    float env = v->env, env2 = v->env2;
    uint32_t rng = v->rng;
#ifndef LOOM_NO_TAMB
    int i;
    float k = v->k, k2 = v->k2, g = v->g;
#endif
    switch (v->model) {
#ifndef LOOM_NO_TAMB
    case DM_TAMB: {
        uint32_t p0 = v->mp[0], p1 = v->mp[1], p2 = v->mp[2], p3 = v->mp[3], p4 = v->mp[4], p5 = v->mp[5];
        const uint32_t i0 = v->mi[0], i1 = v->mi[1], i2 = v->mi[2], i3 = v->mi[3], i4 = v->mi[4], i5 = v->mi[5];
        float c = v->c1, f1 = v->f1, f2 = v->f2, nz = v->a, mt = v->b;
        for (i = 0; i < m; i++) {
            uint32_t cnt;
            float x, y;
            p0 += i0; p1 += i1; p2 += i2; p3 += i3; p4 += i4; p5 += i5;
            cnt = (p0 >> 31) + (p1 >> 31) + (p2 >> 31) + (p3 >> 31) + (p4 >> 31) + (p5 >> 31);
            x = (float)(int32_t)(6 - 2 * (int32_t)cnt) * (1.0f / 6.0f) * env2 * mt;
            x += noise(&rng) * env * nz;
            f1 += c * (x - f1);                       /* two one-pole high-passes */
            y = x - f1;
            f2 += c * (y - f2);
            y -= f2;
            t[i] = y * g;
            env *= k;
            env2 *= k2;
        }
        v->mp[0] = p0; v->mp[1] = p1; v->mp[2] = p2; v->mp[3] = p3; v->mp[4] = p4; v->mp[5] = p5;
        v->f1 = f1;
        v->f2 = f2;
        break;
    }
#endif
    case DM_CLANG:
        clang_render(v, t, m, &env);
        break;
    }
    v->env = env;
    v->env2 = env2;
    v->rng = rng;
    if (env < 1e-4f && env2 < 1e-4f)
        v->on = 0;
}
#undef SR
#undef SUB
