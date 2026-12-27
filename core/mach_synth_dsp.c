/* SPDX-License-Identifier: GPL-3.0-only
 * M9: SYNTH Hot Polyphonic DSP (.c1_text SRAM, compiled at -O2).
 * Houses ONLY the 3-voice polyphonic engines (SLOOP 3 WHEEL organ + DIGITAL FM e-pianos) in zero-wait-state
 * SRAM at -O2 (~4.5 KB .c1_text total) so 3-note chords never stall on SPI Flash XIP.
 * 1-voice engines (Clipper MACRO, Mini-Tone SY CHIP) live in core/mach_synth.c (Flash -Os)
 * and are dispatched from syn_render() via H1_FAR(syn_render_cold). */
#include "mach_synth_int.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wsign-compare"
#endif

static inline __attribute__((always_inline)) float syn_flush_f(float x)
{
    return (x < GB_TINY && x > -GB_TINY) ? 0.0f : x;
}
#define gb_flush syn_flush_f

#undef GB_HOT
#define GB_HOT __attribute__((noinline)) H1_RAM_DSP
#undef GB_SMALL
#define GB_SMALL SMALL
#undef GB_RO_HOT
#define GB_RO_HOT H1_HOT
#if !SYN_EXACT
#define FM_ALG4_ONLY 1
#define WHEEL_FAST_SIN 1
#define SYN_NO_SPREAD 1
#endif
#define inline inline __attribute__((always_inline))

#define ED fm_ED
#define RATIO fm_RATIO
#include "../third_party/sloop3/engine/fm.c"
#undef ED
#undef RATIO
#undef TURN

#define ED wh_ED
#define RATIO wh_RATIO
#include "../third_party/sloop3/engine/wheel.c"
#undef ED
#undef RATIO
#undef NP

#undef inline
#undef gb_flush

const gb_engine *const gb_engines[] = {
    0, 0, &gb_eng_fm, 0, 0, &gb_eng_wheel, 0, 0, 0,
};
const int gb_nengines = (int)(sizeof(gb_engines) / sizeof(gb_engines[0]));

#if SYN_EXACT
int16_t gb_sine[1025];
#endif

SynTrack syn_trk[NTRK];
SynVoice syn_v[NVOICE];

/* ---- Cold Flash entry points called from core/mach_synth.c ----------------------------- */
SMALL void syn_dsp_init(void)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)W;
#if SYN_EXACT
    for (i = 0; i <= 1024u; i++)
        gb_sine[i] = (int16_t)(gb_sin_turn((float)(i & 1023u) * (1.0f / 1024.0f)) * 32767.0f + (i < 512u ? 0.5f : -0.5f));
#endif
    for (i = 0; i < sizeof(W); i++) p[i] = 0u;
}

SMALL void syn_dsp_wheel_reset(int t, const gb_patch *p)
{
    uint32_t i;
    uint8_t *wp = (uint8_t *)&W[t & 7];
    for (i = 0; i < sizeof(W[0]); i++) wp[i] = 0u;
    W[t & 7].am[0] = W[t & 7].am[1] = 1.0f;
    wheel_params(p, t & 7);
#if SYN_EXACT
    wheel_block(p, t & 7, 0.0f);
#endif
}

SMALL void syn_dsp_wheel_block(int t, const gb_patch *p)
{
#if !defined(WHEEL_FAST_SIN) || !WHEEL_FAST_SIN
    wheel_block(p, t & 7, 0.0f);
#else
    (void)t; (void)p;
#endif
}

SMALL void syn_dsp_wheel_params(int t, const gb_patch *p)
{
    wheel_params(p, t & 7);
}

GB_HOT void syn_dsp_wheel_rotor(int t)
{
#if defined(WHEEL_FAST_SIN) && WHEEL_FAST_SIN
    wheel_rotor_fast(t & 7);
#else
    (void)t;
#endif
}

SMALL void syn_dsp_cache_fm(SynTrack *T)
{
    const gb_patch *p = &T->p;
    float n = gb_time_ms((float)gb_ev(p, 5)) * (0.001f * GB_SR);
    T->fm_r[0] = 1.0f;
    T->fm_r[1] = fm_RATIO[gb_ev(p, 1)];
    T->fm_r[2] = fm_RATIO[gb_ev(p, 2)];
    T->fm_r[3] = fm_RATIO[gb_ev(p, 3)];
    T->fm_idx_base = (float)gb_ev(p, 4);
    T->fm_menv_k = n < 1.0f ? 0.0f : gb_exp2f(-6.6365f * (float)GB_BLOCK / n);
    T->fm_fb_q = (int32_t)((float)gb_ev(p, 6) * (1.999f / 127.0f) * (4294967296.0f * 0.25f / 32767.0f));
}

SMALL void syn_dsp_poly_start(SynVoice *sv, const SynTrack *T, int fresh)
{
    if (T->kind == SYNK_FM) fm_start(&sv->u.v, &T->p, fresh);
    else wheel_start(&sv->u.v, &T->p, fresh);
}

/* ---- Hot SRAM (.c1_text, -O2) polyphonic FM & WHEEL renderers -------------------------- */
GB_HOT void syn_env_run(gb_voice *v, const SynTrack *T, f32 att, float *eb)
{
    int n = 0;
    float e = v->env;
    while (n < GB_BLOCK) {
        switch (v->eg) {
        case EG_ATT: {
            if (!(e < 1.0f)) { e = 1.0f; v->eg = EG_DEC; break; }
            float inc = att > 0.0f ? att : 1.0f;
            int rem = GB_BLOCK - n;
            int run = (1.0f - e) >= (float)rem * inc ? rem : (int)((1.0f - e) / inc) + 1;
            if (run < 1) run = 1;
            int end = n + run < GB_BLOCK ? n + run : GB_BLOCK;
            for (; n < end; n++) { e += inc; eb[n] = e < 1.0f ? e : 1.0f; }
            if (!(e < 1.0f)) { e = 1.0f; v->eg = EG_DEC; }
            break;
        }
        case EG_DEC: {
            float kk = T->dec_k, su = T->sus;
            GB_UNROLL4
            for (; n < GB_BLOCK; n++) { e = su + (e - su) * kk; eb[n] = e; }
            { float d = e - su; if (d < 1e-6f && d > -1e-6f) e = su; }
            break;
        }
        case EG_REL: {
            float kk = T->rel_k;
            GB_UNROLL4
            for (; n < GB_BLOCK; n++) { e *= kk; eb[n] = e; }
            if (e < (1.0f / 4096.0f)) { e = 0.0f; v->eg = EG_IDLE; }
            break;
        }
        default:
            for (; n < GB_BLOCK; n++) eb[n] = 0.0f;
            e = 0.0f;
            break;
        }
    }
    v->env = e;
}

GB_HOT void syn_dist(float *l, int v, float *st)
{
    float g = gb_exp2f((float)v * (3.0f / 127.0f));
    float mk = 1.0f / (1.0f + (g - 1.0f) * 0.35f);
    float bias = 0.12f, c0 = gb_softclip(bias), a = 0.0028f, hl = *st;
    for (int n = 0; n < GB_BLOCK; n++) {
        hl += (l[n] - hl) * a;
        l[n] = (gb_softclip((l[n] - hl) * g + bias) - c0) * mk;
    }
    *st = syn_flush_f(hl);
}

GB_HOT static void syn_render_poly(SynVoice *sv, const SynTrack *T, float *vb)
{
    gb_voice *v = &sv->u.v;
    const gb_patch *p = &T->p;
    float eb[GB_BLOCK];
    int n;
    if (v->state == V_FREE) {
        for (n = 0; n < GB_BLOCK; n++) vb[n] = 0.0f;
        return;
    }
    gb_mod m;
    m.env0 = v->env;
    syn_env_run(v, T, sv->att, eb);
    m.env1 = v->env;
    if (v->eg == EG_DEC && v->env < 1e-6f && m.env0 < 1e-6f && T->sus <= 0.0f) {
        for (n = 0; n < GB_BLOCK; n++) vb[n] = 0.0f;
        v->state = V_FREE;
        return;
    }
    m.lfo = T->lfo;
    m.pitch = v->pitch + T->bend;
#if SYN_EXACT
    m.dt = gb_minf(gb_note_hz(m.pitch) * GB_ISR, 0.45f);
#else
    if (m.pitch != sv->last_pitch) {
        sv->last_pitch = m.pitch;
        sv->last_dt = gb_minf(gb_note_hz(m.pitch) * GB_ISR, 0.45f);
    }
    m.dt = sv->last_dt;
#endif
    m.cut0 = m.cut = 0.0f;
    m.shape = 64.0f;

#if defined(FM_ALG4_ONLY) && FM_ALG4_ONLY
    if (v->eng == ENG_FM) fm_render_fast(v, &m, T->fm_r, T->fm_idx_base, T->fm_menv_k, T->fm_fb_q, vb);
    else wheel_render(v, p, &m, vb);
#else
    if (v->eng == ENG_FM) fm_render(v, p, &m, vb);
    else wheel_render(v, p, &m, vb);
#endif

#if SYN_EXACT
    {
        const float *q = p->p;
        float g = v->vel * v->pan_l;
        int la = gb_pv(q, SP_LAMP);
        if (la) g *= 1.0f - (0.5f * (T->lfo + 1.0f)) * (float)la * (1.0f / 127.0f);
        GB_UNROLL4
        for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
        {
            int dv = gb_pv(q, SP_DIST);
            if (dv) syn_dist(vb, dv, &sv->dist_st);
        }
    }
#else
    {
        /* Zero Flash .rodata reads: lamp_f and dist_v are cached in SRAM SynTrack.
         * Apply T->cal AFTER syn_dist() so leveling never alters distortion drive! */
        float g = v->vel * v->pan_l;
        if (T->lamp_f > 0.0f) g *= 1.0f - (0.5f * (T->lfo + 1.0f)) * T->lamp_f;
        if (T->dist_v) {
            GB_UNROLL4
            for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
            syn_dist(vb, (int)T->dist_v, &sv->dist_st);
            {
                float cal = T->cal;
                GB_UNROLL4
                for (n = 0; n < GB_BLOCK; n++) vb[n] *= cal;
            }
        } else {
            g *= T->cal;
            GB_UNROLL4
            for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
        }
    }
#endif
    if (v->eg == EG_IDLE) v->state = V_FREE;
}

GB_HOT void syn_render(Voice *v, const Blk *b, f32 *out, int n)
{
    SynVoice *sv = &syn_v[v->idx];
    const SynTrack *T = &syn_trk[sv->trk];
    int i;
    (void)b;
    if (!sv->active || !T->ok || T->pre != sv->pre) {
        f32 x = sv->last_out;
        for (i = 0; i < n; i++) { x *= 0.85f; out[i] = x; }
        sv->last_out = 0.0f;
        sv->active = 0u;
        if (sv->kind <= SYNK_WHEEL) sv->u.v.state = V_FREE;
        else sv->u.fv.stage = 0u;
        syn_voice_end(v);
        return;
    }

    if (sv->kind == SYNK_FM || sv->kind == SYNK_WHEEL) {
        sv->u.v.pitch = v->pitch;
        if (!v->gate && sv->u.v.state == V_ON) {
            sv->u.v.state = V_REL;
            sv->u.v.eg = EG_REL;
        } else if (v->gate && sv->u.v.state == V_REL) {
            sv->u.v.state = V_ON;
            sv->u.v.eg = EG_DEC;
        }
#if SYN_EXACT
        if (!sv->half) {
            float tmp[GB_BLOCK];
            syn_render_poly(sv, T, tmp);
            for (i = 0; i < CTRL; i++) {
                out[i] = tmp[i];
                sv->rem[i] = tmp[i + CTRL];
            }
            sv->half = 1u;
        } else {
            for (i = 0; i < CTRL; i++) out[i] = sv->rem[i];
            sv->half = 0u;
        }
        sv->last_out = out[n - 1];
        if (sv->u.v.state == V_FREE && !sv->half) {
            sv->active = 0u;
            syn_voice_end(v);
        }
#else
        syn_render_poly(sv, T, out);
        sv->last_out = out[n - 1];
        if (sv->u.v.state == V_FREE) {
            sv->active = 0u;
            syn_voice_end(v);
        }
#endif
    } else {
        H1_FAR(syn_render_cold)(v, (int)v->idx, out, n);
    }
}
