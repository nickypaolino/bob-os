/* SPDX-License-Identifier: GPL-3.0-only
 * M9: SYNTH Hot Zero-Wait SRAM DSP (.c1_text SRAM, compiled at -O2).
 * Houses ALL M9: SYNTH renderers — 3v DIGITAL FM e-pianos, 2v WHEEL organs, 1v Clipper MACRO, and 1v Mini-Tone SY CHIP —
 * in zero-wait-state SRAM at -O2 with hot .data.hot tables so both Core 0 and Core 2 run SYNTH voices with zero Flash reads. */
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

/* Verbatim Clipper MACRO (7bc15a9) and Mini-Tone SY CHIP (6803c6c) in .c1_text SRAM (-O2), zero Flash reads */
#define CTL 32
#define CTL_LOG2 5
#define VOICE_FS 24000
#define SINE bv_sine
#define TANH_Q15 bv_tanh_p
#define SVF_G bv_svf_g
#define DECAY_K bv_decay_k
#define ENV_EXP bv_env_exp
#define RSVF_G bv_rsvf_g
#define RES_K bv_res_k
#define MAC_HOT GB_HOT
#define MAC_RAM const H1_HOT
#define CHP_HOT GB_HOT
#define CHP_RAM const H1_HOT

GB_HOT static uint32_t syn_note_inc(f32 pitch)
{
#if SYN_EXACT
    int32_t p16 = (int32_t)(pitch * 16.0f + 0.5f);
    uint32_t p = (uint32_t)(p16 < 0 ? 0 : p16 > 2047 ? 2047 : p16);
    uint32_t i = p + 64u, o = (i * 21846u) >> 22;
    return bv_poct_p[i - o * 192u] >> (10u - o);
#else
    f32 dt = clampf(440.0f * exp2fx((pitch - 69.0f) * (1.0f / 12.0f)) * GB_ISR, 0.0f, 0.45f);
    return (uint32_t)(dt * 4294967296.0f);
#endif
}

static inline uint32_t chp_pitch_inc(uint32_t p)
{
#if SYN_EXACT
    uint32_t i = p + 64u, o = (i * 21846u) >> 22;
    return bv_poct_p[i - o * 192u] >> (10u - o);
#else
    return syn_note_inc((f32)p * (1.0f / 16.0f));
#endif
}

static inline uint32_t chp_hz_period(uint32_t hz)
{
#if SYN_EXACT
    return (256u * 44100u) / hz;
#else
    return (uint32_t)((256.0f * GB_SR) / (f32)hz);
#endif
}

#include "../third_party/clipper/macro_engine.h"
#include "../third_party/minitone/chip_engine.h"

#undef SINE
#undef TANH_Q15
#undef SVF_G
#undef DECAY_K
#undef ENV_EXP
#undef RSVF_G
#undef RES_K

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
SynVoice syn_v[SYN_VSLOTS];
uint8_t syn_slot[NVOICE];
uint8_t syn_owner[SYN_VSLOTS];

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

SMALL void syn_dsp_fel_start(SynVoice *sv, const SynTrack *T, int fresh)
{
    SynFelV *fv = &sv->u.fv;
    uint32_t i;
    if (T->kind == SYNK_MACRO) {
        mac_voice_t mv;
        for (i = 0; i < 3u; i++) mv.ph[i] = fv->ph[i];
        for (i = 0; i < 8u; i++) mv.s[i] = fv->s[i];
        mac_note_on(&mv, T->e[0], fresh);
        for (i = 0; i < 3u; i++) fv->ph[i] = mv.ph[i];
        for (i = 0; i < 8u; i++) fv->s[i] = mv.s[i];
    } else {
        chp_voice_t cv;
        for (i = 0; i < 3u; i++) cv.ph[i] = fv->ph[i];
        for (i = 0; i < 8u; i++) cv.s[i] = fv->s[i];
        chp_note_on(&cv, T->fres);
        for (i = 0; i < 3u; i++) fv->ph[i] = cv.ph[i];
        for (i = 0; i < 8u; i++) fv->s[i] = cv.s[i];
    }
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
#if SYN_EXACT
            if (e < (1.0f / 4096.0f)) { e = 0.0f; v->eg = EG_IDLE; }
#else
            if (e < (1.0f / 1024.0f)) { e = 0.0f; v->eg = EG_IDLE; }
#endif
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
    uint8_t ss = v->idx < NVOICE ? syn_slot[v->idx] : 0xFFu;
    SynVoice *sv;
    const SynTrack *T;
    int i;
    (void)b;
    if (ss >= SYN_VSLOTS) {
        for (i = 0; i < n; i++) out[i] = 0.0f;
        syn_voice_end(v);
        return;
    }
    sv = &syn_v[ss];
    T = &syn_trk[sv->trk];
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
        SynFelV *fv = &sv->u.fv;
        int32_t ibuf[CTRL];
        int32_t amp0, amp1, envq15, cmod;
        f32 scale;
        int k;

        if (!v->gate && fv->stage != 0u && fv->stage != 3u)
            fv->stage = 3u;
        else if (v->gate && fv->stage == 3u)
            fv->stage = 2u;

        if (fv->stage == 1u) {
            if (T->env[0] == 0u) {
                fv->env = 1 << 24;
                fv->stage = 2u;
            } else {
                fv->env += (int32_t)bv_env_lin[T->env[0] & 127u];
                if (fv->env >= (1 << 24)) {
                    fv->env = 1 << 24;
                    fv->stage = 2u;
                }
            }
        } else if (fv->stage == 2u) {
            int32_t sus24 = T->env[2] >= 127u ? (1 << 24) : ((int32_t)T->env[2] << 17);
            fv->env += chp_mulq16(sus24 - fv->env, bv_env_exp[T->env[1] & 127u]);
            if (T->env[2] == 0u && fv->env < 64) {
                fv->env = 0;
                fv->stage = 0u;
            }
        } else if (fv->stage == 3u) {
            int32_t rel_i = T->env[3] > 120u ? 120 : (int32_t)T->env[3];
            fv->env -= chp_mulq16(fv->env, bv_env_exp[rel_i]);
            if (fv->env < 2048) {
                fv->env = 0;
                fv->stage = 0u;
            }
        }

        amp0 = fv->env_out;
        envq15 = fv->env >> 9;
        {
            int32_t vq15 = ((int32_t)fv->vel * 258);
            if (vq15 > 32767) vq15 = 32767;
            amp1 = (envq15 * vq15) >> 15;
        }

        if (T->kind == SYNK_MACRO) {
            mac_voice_t mv;
            uint32_t inc = syn_note_inc(v->pitch + T->bend);
            for (k = 0; k < 3; k++) mv.ph[k] = fv->ph[k];
            for (k = 0; k < 8; k++) mv.s[k] = fv->s[k];
            cmod = (T->fenv * envq15) >> 7;
            mac_render_block(&mv, T->e, T->mac_t, inc, cmod, amp0, amp1, ibuf, CTRL);
            for (k = 0; k < 3; k++) fv->ph[k] = mv.ph[k];
            for (k = 0; k < 8; k++) fv->s[k] = mv.s[k];
            if (T->e[7] >= 127 && fv->s[7] == 0 && (fv->stage == 3u || T->env[2] == 0u)) {
                fv->env = 0;
                fv->stage = 0u;
            }
            fv->env_out = amp1;
#if SYN_EXACT
            scale = 1.0f / (32768.0f * 4.0f);
#else
            scale = T->cal * (1.0f / (32768.0f * 4.0f));
#endif
        } else {
            chp_voice_t cv;
            int32_t pitch16 = (int32_t)((v->pitch + T->bend) * 16.0f + 0.5f);
            for (k = 0; k < 3; k++) cv.ph[k] = fv->ph[k];
            for (k = 0; k < 8; k++) cv.s[k] = fv->s[k];
            amp1 = chp_amp(&cv, T->e[3], amp1);
            cmod = ((int32_t)T->fenv * envq15) >> 7;
            chp_render_block(&cv, T->e, (int32_t)T->fcut, (int32_t)T->fres, (int32_t)T->fkey,
                             (uint32_t)T->fty, T->beat_smp, pitch16, cmod, amp0, amp1, ibuf, CTRL);
            for (k = 0; k < 3; k++) fv->ph[k] = cv.ph[k];
            for (k = 0; k < 8; k++) fv->s[k] = cv.s[k];
            fv->env_out = amp1;
#if SYN_EXACT
            scale = 1.0f / 32768.0f;
#else
            scale = T->cal * (1.0f / 32768.0f);
#endif
        }
#if defined(__clang__)
        _Pragma("clang loop unroll(disable)")
#endif
        for (i = 0; i < CTRL; i++) out[i] = (f32)ibuf[i] * scale;
        sv->last_out = out[n - 1];
        if (fv->stage == 0u) {
            sv->active = 0u;
            syn_voice_end(v);
        }
    }
}
