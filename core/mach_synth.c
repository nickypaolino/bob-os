/* SPDX-License-Identifier: GPL-3.0-only
 * M9: SYNTH (Wave A) — SLOOP 3's TRIO, DIGITAL (4-op FM), and WHEEL (tonewheel organ) as published
 * (isod89, GPL-3.0-only, github.com/isod89/sloop3-fm1 c49c4b9: third_party/sloop3/engine/{trio,fm,wheel}.c).
 * Shares bv_sine[1025] (core/bass_voice.c) to save 2 KB SRAM; SYN_EXACT=1 builds SLOOP's own Taylor table
 * so host verification matches upstream SLOOP 3 sample for sample.
 * Runs at native GB_BLOCK=32 (== CTRL, zero 2x block jitter, minimal Core-2 stack) in Flash -Os via I-cache
 * (zero .c1_text SRAM footprint and zero cross-section RAM<->Flash direct calls); wheel_block() and track LFO
 * advance once per block on Core 0 before parallel voice dispatch. */
#include "mach_synth.h"
#include "bass_voice.h"
#include "drums.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wshadow"
#endif
#if defined(H1_DEVICE) && !defined(PLAT_HOST) && !defined(__PI32V2__)
#define __PI32V2__ 1
#endif

#ifndef SYN_EXACT
#define SYN_EXACT 0
#endif

#if !SYN_EXACT
#define GB_BLOCK 32
#define GB_WAVE_A_ONLY 1
#define gb_sine bv_sine
#endif

#include "../third_party/sloop3/engine/engine.h"
#undef GB_HOT
#define GB_HOT SMALL

/* Pull in the three verbatim SLOOP 3 Wave A engines with unique local macro names */
#define ED fm_ED
#define RATIO fm_RATIO
#include "../third_party/sloop3/engine/fm.c"
#undef ED
#undef RATIO
#undef TURN

#define ED tr_ED
#define knee tr_knee
#define st tr_st
#include "../third_party/sloop3/engine/trio.c"
#undef ED
#undef knee
#undef st
#undef K
#undef TURN
#undef INV

#define ED wh_ED
#define RATIO wh_RATIO
#include "../third_party/sloop3/engine/wheel.c"
#undef ED
#undef RATIO
#undef NP

const gb_engine *const gb_engines[] = {
    0, 0, &gb_eng_fm, 0, 0, &gb_eng_wheel, 0, 0, &gb_eng_trio,
};
const int gb_nengines = (int)(sizeof(gb_engines) / sizeof(gb_engines[0]));

#if SYN_EXACT
int16_t gb_sine[1025];
#endif

SMALL float gb_flush(float x) { return (x < GB_TINY && x > -GB_TINY) ? 0.0f : x; }
SMALL void gb_svf_set(gb_svf *f, float hz, float k)
{
    float g = gb_tan_pi(gb_clampf(hz * GB_ISR, 0.0001f, 0.47f));
    f->k = k;
    f->a1 = 1.0f / (1.0f + g * (g + k));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}

const gb_pd gb_sp[SP_N] = {
    [SP_ATK] = {0, 127, 10}, [SP_DEC] = {0, 127, 70}, [SP_SUS] = {0, 127, 90}, [SP_REL] = {0, 127, 60},
    [SP_EFLT] = {-64, 63, 0}, [SP_EPIT] = {-64, 63, 0}, [SP_ESHP] = {-64, 63, 0},
    [SP_LRATE] = {0, 127, 60}, [SP_LPIT] = {-64, 63, 0}, [SP_LFLT] = {-64, 63, 0},
    [SP_LSHP] = {-64, 63, 0}, [SP_LAMP] = {0, 127, 0}, [SP_LPOL] = {0, 1, 0},
    [SP_DIST] = {0, 127, 0},
};

/* Exact SLOOP 3 presets from app/preset_data.c (c49c4b9):
 * engine, E0..E7, ADSR, fenv, dist, lamp, lrate, gain (in 1/1000), poly (1 or 3), cal trim */
typedef struct {
    const char *name;
    uint8_t engine;
    int8_t e[8];
    uint8_t env[4];
    int8_t fenv;
    uint8_t dist, lamp, lrate, poly;
    uint16_t gain;
    f32 cal;
} SynPre;

static const SynPre SPRE[SYNTH_NPRE] = {
    /* Stabs (TRIO, 1-voice one-key chords) */
    {"MIN STAB",   ENG_TRIO,  { 0, 3,  7,  6, 0, 82, 20, 64}, {0, 66,  26, 36}, 30,  0,  0, 60, 1, 2946, 0.62f},
    {"MIN7 STAB",  ENG_TRIO,  { 3, 3, 10,  5, 0, 75, 15, 64}, {0, 66,  28, 40}, 20,  0,  0, 60, 1, 2743, 0.60f},
    {"RAVE STAB",  ENG_TRIO,  { 0, 3,  7, 14, 0, 98, 30, 64}, {0, 66,  30, 34}, 40, 16,  0, 60, 1, 2175, 0.62f},
    {"DUB CHORD",  ENG_TRIO,  { 3, 3, 10,  6, 0, 68, 40, 64}, {0, 66,  22, 46}, 28,  0,  0, 60, 1, 2907, 0.62f},
    /* E-Pianos (DIGITAL 4-op FM, 3-voice poly; RHODES & WURLI include SLOOP's authentic tremolo) */
    {"RHODES",     ENG_FM,    { 4, 1,  1, 14, 26, 35,  0,  0}, {0, 85,  35, 55},  0,  0, 26, 84, 3, 2012, 0.38f},
    {"DX RHODES",  ENG_FM,    { 4, 1,  1, 14, 85, 45,  0,  0}, {0, 82,  40, 55},  0,  0,  0, 84, 3, 1777, 0.38f},
    {"WURLI",      ENG_FM,    { 4, 1,  2,  3, 62, 35,  8,  0}, {0, 75,  30, 45},  0, 10, 16, 89, 3, 2676, 0.44f},
    /* Tonewheel Organs (WHEEL, 3-voice poly, single-trigger perc, dual-rotor Leslie) */
    {"HOUSE ORGN", ENG_WHEEL, {13, 2,  0,  1,  1, 80, 22,  0}, {0, 60,  96, 22},  0,  0,  0, 60, 3,  521, 0.40f},
    {"GOSPEL",     ENG_WHEEL, { 6, 0,  0,  0,  1, 60, 40,  2}, {0, 64, 127, 45},  0,  0,  0, 60, 3,  435, 0.46f},
    {"REGGAE ORG", ENG_WHEEL, { 2, 0,  0,  0,  0, 60, 10,  0}, {0, 52,   0, 24},  0,  0,  0, 60, 3, 3630, 0.34f},
};

/* Knob mapping: 0..3 = SRC K1..K4, 4..7 = AMP ATK/DEC/SUS/REL (all 3 engines share AMP ADSR) */
typedef struct { uint8_t par; char nm[7]; } SynK;
static const SynK SK_TRIO[4] = {{SP_E5, "CUTOFF"}, {SP_E6, "RESO"}, {SP_EFLT, "ENVMOD"}, {SP_E3, "DETUNE"}};
static const SynK SK_FM[4]   = {{SP_E4, "TONE"},   {SP_E5, "M.DEC"}, {SP_LAMP, "TREM"},  {SP_DIST, "DRIVE"}};
static const SynK SK_WHL[4]  = {{SP_E4, "PERC"},   {SP_E5, "CLICK"}, {SP_E6, "DRIVE"},   {SP_E7, "ROTOR"}};
static const uint8_t SK_AMP[4] = {SP_ATK, SP_DEC, SP_SUS, SP_REL};

static const char *const WHL_PERC_NM[7] = {"OFF", "2ND", "3RD", "2SFT", "3SFT", "2SLW", "3SLW"};
static const char *const WHL_ROT_NM[3]  = {"OFF", "SLOW", "FAST"};

static int syn_clamp(int algo) { return (uint32_t)algo < SYNTH_NPRE ? algo : 0; }
static const SynK *syn_kset(int algo)
{
    uint8_t e = SPRE[syn_clamp(algo)].engine;
    return e == ENG_TRIO ? SK_TRIO : e == ENG_FM ? SK_FM : SK_WHL;
}
static int syn_kpar(int algo, int i) { return (i & 7) < 4 ? syn_kset(algo)[i & 3].par : SK_AMP[i & 3]; }
static const gb_pd *syn_kpd(int algo, int k)
{
    return k < 8 ? &gb_engines[SPRE[syn_clamp(algo)].engine]->ed[k] : &gb_sp[k];
}
static int syn_own(int algo, int k)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    if (k < 8) return x->e[k];
    if (k >= SP_ATK && k <= SP_REL) return x->env[k - SP_ATK];
    if (k == SP_EFLT) return x->fenv;
    if (k == SP_DIST) return x->dist;
    if (k == SP_LAMP) return x->lamp;
    if (k == SP_LRATE) return x->lrate;
    return gb_sp[k].def;
}
static float syn_round(float x) { return x < 0.0f ? x - 0.5f : x + 0.5f; }
static int syn_def_of(int algo, int i)
{
    const int k = syn_kpar(algo, i);
    const gb_pd *d = syn_kpd(algo, k);
    int span = d->max - d->min;
    if (span <= 0) return 0;
    return ((syn_own(algo, k) - d->min) * 200 + span) / (2 * span);
}
static int syn_kval(int algo, int i, f32 v)
{
    const int k = syn_kpar(algo, i), o = syn_own(algo, k);
    const gb_pd *d = syn_kpd(algo, k);
    const f32 df = (f32)syn_def_of(algo, i) * 0.01f;
    f32 off;
    v = clampf(v, 0.0f, 1.0f);
    off = v - df;
    if (absf(off) < 0.0001f) return o;
    if (off < 0.0f) return df > 0.0f ? (int)syn_round((f32)d->min + (f32)(o - d->min) * (v / df)) : d->min;
    return df < 1.0f ? (int)syn_round((f32)o + (f32)(d->max - o) * (off / (1.0f - df))) : d->max;
}
static int syn_enum_idx(int v, int n)
{
    int idx = (v * (n - 1) + 50) / 100;
    return idx < 0 ? 0 : idx >= n ? n - 1 : idx;
}
static int syn_enum_val(int idx, int n)
{
    idx = idx < 0 ? 0 : idx >= n ? n - 1 : idx;
    return (idx * 100 + (n - 1) / 2) / (n - 1);
}

SMALL const char *syn_name(int algo) { return SPRE[syn_clamp(algo)].name; }
SMALL const char *syn_knob_name(int algo, int k) { return syn_kset(algo)[k & 3].nm; }
SMALL int syn_is_poly(int algo) { return SPRE[syn_clamp(algo)].poly > 1u; }
SMALL int syn_is_wheel(int algo) { return SPRE[syn_clamp(algo)].engine == ENG_WHEEL; }
SMALL uint8_t syn_cost(int algo)
{
    uint8_t e = SPRE[syn_clamp(algo)].engine;
    return e == ENG_TRIO ? 6u : e == ENG_FM ? 4u : 7u;
}
SMALL const char *syn_src_text(int algo, int k, int v)
{
    static char s[4][5];
    const SynPre *x = &SPRE[syn_clamp(algo)];
    k &= 3;
    if (x->engine == ENG_WHEEL) {
        if (k == 0) return WHL_PERC_NM[syn_enum_idx(v, 7)];
        if (k == 3) return WHL_ROT_NM[syn_enum_idx(v, 3)];
        return "";
    }
    if (x->engine == ENG_TRIO && k == 2) {
        char *p = s[k];
        int val = syn_kval(algo, k, (f32)v * 0.01f), a = val < 0 ? -val : val;
        if (val) *p++ = val < 0 ? '-' : '+';
        if (a > 9) *p++ = (char)('0' + a / 10);
        *p++ = (char)('0' + a % 10);
        *p = 0;
        return s[k];
    }
    return "";
}
SMALL int syn_src_turn(int algo, int k, int v, int d)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    k &= 3;
    if (x->engine == ENG_WHEEL && (k == 0 || k == 3)) {
        int n = k == 0 ? 7 : 3;
        return syn_enum_val(syn_enum_idx(v, n) + (d > 0) - (d < 0), n);
    }
    return -1;
}
SMALL void syn_strip(TrackStrip *ts, int algo)
{
    int i;
    algo = syn_clamp(algo);
    for (i = 0; i < 4; i++) {
        ts->src[i] = (uint8_t)syn_def_of(algo, i);
        ts->amp[i] = (uint8_t)syn_def_of(algo, i + 4);
    }
}

/* ---- per-track and per-voice state ---------------------------------------------------- */
typedef struct {
    gb_patch p;
    f32 att_inc, dec_k, sus, rel_k;
    f32 k[8], bend, lfo;
    uint32_t lfo_ph, age;
    uint8_t pre, ok, blk_ok;
#if SYN_EXACT
    uint8_t tick;
#endif
} SynTrack;

typedef struct {
    gb_voice v;
#if SYN_EXACT
    f32 rem[CTRL];
    uint8_t half;
#endif
    f32 att, dist_st, last_out;
    uint8_t trk, pre, active;
} SynVoice;

static SynTrack syn_trk[NTRK];
static SynVoice syn_v[NVOICE];

static void syn_set_p(gb_patch *p, int k, int v)
{
    const gb_pd *d = k < 8 ? &gb_engines[p->engine]->ed[k] : &gb_sp[k];
    p->p[k] = gb_nv(v < d->min ? d->min : v > d->max ? d->max : v, d->min, d->max);
}
static float syn_seg_k(float n) { return n < 1.0f ? 0.0f : gb_exp2f(-6.6365f / n); }
static float syn_seg(const gb_patch *p, int k) { return gb_time_ms((float)gb_pv(p->p, k)) * (0.001f * GB_SR); }
static void syn_cook_env(SynTrack *T)
{
    float na = syn_seg(&T->p, SP_ATK);
    T->att_inc = na < 1.0f ? 1.0f : 1.0f / na;
    T->dec_k = syn_seg_k(syn_seg(&T->p, SP_DEC));
    T->rel_k = syn_seg_k(syn_seg(&T->p, SP_REL));
    T->sus = (float)gb_pv(T->p.p, SP_SUS) * (1.0f / 128.0f);
}

SMALL void syn_init(void)
{
    uint32_t i;
#if SYN_EXACT
    for (i = 0; i <= 1024u; i++)
        gb_sine[i] = (int16_t)(gb_sin_turn((float)(i & 1023u) * (1.0f / 1024.0f)) * 32767.0f + (i < 512u ? 0.5f : -0.5f));
#endif
    {
        uint8_t *p = (uint8_t *)syn_trk;
        for (i = 0; i < sizeof(syn_trk); i++) p[i] = 0u;
        p = (uint8_t *)syn_v;
        for (i = 0; i < sizeof(syn_v); i++) p[i] = 0u;
        p = (uint8_t *)W;
        for (i = 0; i < sizeof(W); i++) p[i] = 0u;
    }
}

SMALL static void syn_trk_open(int t, int algo)
{
    SynTrack *T = &syn_trk[t & 7];
    const SynPre *x = &SPRE[syn_clamp(algo)];
    uint32_t i;
    uint8_t *raw = (uint8_t *)T;
    for (i = 0; i < sizeof(*T); i++) raw[i] = 0u;
    T->pre = (uint8_t)syn_clamp(algo);
    T->ok = 1u;
    T->p.engine = x->engine;
    for (i = 0; i < SP_N; i++)
        if (i >= 8u || gb_engines[x->engine]->ed[i].max > gb_engines[x->engine]->ed[i].min)
            syn_set_p(&T->p, (int)i, syn_own(algo, (int)i));
    T->p.gain = (float)x->gain * 0.001f * x->cal;
    for (i = 0; i < 8u; i++) T->k[i] = -1.0f;
    syn_cook_env(T);
    if (x->engine == ENG_WHEEL) {
        uint8_t *wp = (uint8_t *)&W[t & 7];
        for (i = 0; i < sizeof(W[0]); i++) wp[i] = 0u;
        wheel_block(&T->p, t & 7, 0.0f);
    }
    T->blk_ok = 1u;
}

SMALL static void syn_turned(SynTrack *T, int i, f32 v)
{
    const int algo = T->pre;
    const int k = syn_kpar(algo, i);
    int val;
    T->k[i] = v;
    if (T->p.engine == ENG_WHEEL && (i == 0 || i == 3))
        val = syn_enum_idx((int)(v * 100.0f + 0.5f), i == 0 ? 7 : 3);
    else
        val = syn_kval(algo, i, v);
    syn_set_p(&T->p, k, val);
    if (k >= SP_ATK && k <= SP_REL) syn_cook_env(T);
}

SMALL void syn_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend)
{
    SynTrack *T = &syn_trk[t & 7];
    int i;
    algo = syn_clamp(algo);
    if (!T->ok || T->pre != (uint8_t)algo) syn_trk_open(t, algo);
    T->bend = bend;
    for (i = 0; i < 8; i++) {
        const f32 v = i < 4 ? k[i] : a[i - 4];
        if (v != T->k[i]) syn_turned(T, i, v);
    }
}

static uint32_t syn_mix32(uint32_t h) { h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16; return h; }

SMALL void syn_on(int slot, int t, int algo, int note, int vel, int others)
{
    SynVoice *sv;
    SynTrack *T;
    gb_voice *v;
    int fresh;
    uint32_t i;
    if ((uint32_t)slot >= NVOICE) return;
    t &= 7;
    algo = syn_clamp(algo);
    T = &syn_trk[t];
    if (!T->ok || T->pre != (uint8_t)algo) syn_trk_open(t, algo);
    sv = &syn_v[slot];
    v = &sv->v;
    fresh = !sv->active || sv->trk != (uint8_t)t || sv->pre != (uint8_t)algo || v->state == V_FREE;
    if (fresh) {
        uint8_t *raw = (uint8_t *)sv;
        for (i = 0; i < sizeof(*sv); i++) raw[i] = 0u;
        v->seed = syn_mix32(((uint32_t)T->age + 1u) * 0x9E3779B9u ^ (uint32_t)note * 0x85EBCA6Bu) | 1u;
    }
    sv->trk = (uint8_t)t;
    sv->pre = (uint8_t)algo;
    sv->active = 1u;
#if SYN_EXACT
    sv->half = 0u;
#endif
    v->state = V_ON;
    v->track = (uint8_t)t;
    v->note = (uint8_t)note;
    v->eng = T->p.engine;
    v->others = (uint8_t)(others != 0);
    v->vel = (float)iclamp(vel, 1, 127) * (1.0f / 127.0f);
    v->eg = EG_ATT;
    v->pitch = v->pitch_tgt = (float)note;
    v->pan_l = 0.70710678f * T->p.gain;
    sv->att = fresh || T->att_inc < 1.0f / 64.0f ? T->att_inc : 1.0f / 64.0f;
    T->age++;
    /* Unconditionally start engine (SLOOP 3 behavior: each engine preserves phase/filter internally when !fresh) */
    if (T->p.engine == ENG_TRIO) trio_start(v, &T->p, fresh);
    else if (T->p.engine == ENG_FM) fm_start(v, &T->p, fresh);
    else wheel_start(v, &T->p, fresh);
}

SMALL void syn_off(int slot)
{
    SynVoice *sv;
    if ((uint32_t)slot >= NVOICE) return;
    sv = &syn_v[slot];
    if (sv->active && sv->v.state == V_ON) {
        sv->v.state = V_REL;
        sv->v.eg = EG_REL;
    }
}

SMALL void syn_leave(int slot)
{
    if ((uint32_t)slot >= NVOICE) return;
    syn_v[slot].active = 0u;
    syn_v[slot].v.state = V_FREE;
}

SMALL f32 syn_level(int slot)
{
    return (uint32_t)slot < NVOICE && syn_v[slot].active ? syn_v[slot].v.env : 0.0f;
}

/* Called once per CTRL=32 block on Core 0 before parallel voice dispatch */
SMALL void syn_block(uint8_t active_trk_mask)
{
    int t;
    for (t = 0; t < NTRK; t++) {
        SynTrack *T = &syn_trk[t];
        if (!((active_trk_mask >> t) & 1u) || !T->ok) continue;
#if SYN_EXACT
        if ((T->tick & 1u) == 0u || !T->blk_ok) {
#endif
            if (gb_pv(T->p.p, SP_LAMP) != 0) {
                int lrate = gb_pv(T->p.p, SP_LRATE);
                float turns = gb_lfo_hz((float)lrate) * (float)GB_BLOCK * GB_ISR;
                T->lfo_ph += (uint32_t)(turns * 4294967296.0f);
                T->lfo = gb_sin_turn((float)T->lfo_ph * (1.0f / 4294967296.0f));
            }
            if (T->p.engine == ENG_WHEEL)
                wheel_block(&T->p, t, 0.0f);
            T->blk_ok = 1u;
#if SYN_EXACT
        }
        T->tick ^= 1u;
#endif
    }
}

GB_HOT static void syn_env_run(gb_voice *v, const SynTrack *T, f32 att, float *eb)
{
    int n = 0;
    float e = v->env;
    while (n < GB_BLOCK) {
        switch (v->eg) {
        case EG_ATT: {
            float inc = att > 0.0f ? att : 1.0f;
            int run = (int)((1.0f - e) / inc) + 1;
            int end = n + run < GB_BLOCK ? n + run : GB_BLOCK;
            for (; n < end; n++) { e += inc; eb[n] = e < 1.0f ? e : 1.0f; }
            if (e >= 1.0f) { e = 1.0f; v->eg = EG_DEC; }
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

GB_HOT static void syn_dist(float *l, int v, float *st)
{
    float g = gb_exp2f((float)v * (3.0f / 127.0f));
    float mk = 1.0f / (1.0f + (g - 1.0f) * 0.35f);
    float bias = 0.12f, c0 = gb_softclip(bias), a = 0.0028f, hl = *st;
    for (int n = 0; n < GB_BLOCK; n++) {
        hl += (l[n] - hl) * a;
        l[n] = (gb_softclip((l[n] - hl) * g + bias) - c0) * mk;
    }
    *st = gb_flush(hl);
}

GB_HOT static void syn_render_block(SynVoice *sv, const SynTrack *T, float *vb)
{
    gb_voice *v = &sv->v;
    const gb_patch *p = &T->p;
    const float *q = p->p;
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
    m.dt = gb_minf(gb_note_hz(m.pitch) * GB_ISR, 0.45f);
    {
        float ef = (float)gb_pv(q, SP_EFLT) + (v->vel > (110.0f / 127.0f) ? 24.0f : 0.0f);
        m.cut0 = m.env0 * ef;
        m.cut = m.env1 * ef;
        m.shape = 64.0f;
    }
    if (v->eng == ENG_TRIO) trio_render(v, p, &m, vb);
    else if (v->eng == ENG_FM) fm_render(v, p, &m, vb);
    else wheel_render(v, p, &m, vb);

    {
        float g = v->vel * v->pan_l;
        int la = gb_pv(q, SP_LAMP);
        if (la) g *= 1.0f - (0.5f * (T->lfo + 1.0f)) * (float)la * (1.0f / 127.0f);
        GB_UNROLL4
        for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
    }
    {
        int dv = gb_pv(q, SP_DIST);
        if (dv) syn_dist(vb, dv, &sv->dist_st);
    }
    if (v->eg == EG_IDLE) v->state = V_FREE;
}

static void syn_blk_cb(const Blk *b) { (void)b; }
static void syn_note_cb(Voice *v, const Blk *b) { (void)v; (void)b; }

GB_HOT static void syn_render(Voice *v, const Blk *b, f32 *out, int n)
{
    SynVoice *sv = &syn_v[v->idx];
    const SynTrack *T = &syn_trk[sv->trk];
    int i;
    (void)b;
    if (!sv->active || !T->ok || T->pre != sv->pre) {
        /* Preset switched while voice was releasing: smooth 0.7 ms fade to silence, zero click */
        f32 x = sv->last_out;
        for (i = 0; i < n; i++) { x *= 0.85f; out[i] = x; }
        sv->last_out = 0.0f;
        sv->active = 0u;
        sv->v.state = V_FREE;
        dr_ended(v);
        return;
    }
    /* Follow bobOS Voice->pitch for SQF_SLIDE & PLAY > GLIDE, and re-gate cleanly if legato re-opened */
    sv->v.pitch = v->pitch;
    if (!v->gate && sv->v.state == V_ON) {
        sv->v.state = V_REL;
        sv->v.eg = EG_REL;
    } else if (v->gate && sv->v.state == V_REL) {
        sv->v.state = V_ON;
        sv->v.eg = EG_DEC;
    }
#if SYN_EXACT
    if (!sv->half) {
        float tmp[GB_BLOCK];
        syn_render_block(sv, T, tmp);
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
    if (sv->v.state == V_FREE && !sv->half) {
        sv->active = 0u;
        dr_ended(v);
    }
#else
    syn_render_block(sv, T, out);
    sv->last_out = out[n - 1];
    if (sv->v.state == V_FREE) {
        sv->active = 0u;
        dr_ended(v);
    }
#endif
}

static void syn_draw(const Vis *vis) { ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic); }

const InstDef mach_synth = {
    "SYNTH",
    {160, 220, 255},
    {"CUTOFF", "RESO", "ENVMOD", "DETUNE"},
    {"MIN STAB", "MIN7 STAB", "RAVE STAB", "DUB CHORD", "RHODES", "DX RHODES", "WURLI", "HOUSE ORGN"},
    {
        {65, 16, 74, 12},
        0,
        {0, 52, 20, 28},
        {0, 25, 50, LFOD_CUTOFF},
        {0, 0, 0, 0},
        {0, 0, 0, 0},
        {0, 0, 0},
    },
    1.0f,
    syn_blk_cb, syn_note_cb, syn_render, 0, syn_draw, 0
};
