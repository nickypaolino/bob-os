/* SPDX-License-Identifier: GPL-3.0-only
 * Mini-Tone's basses (github.com/eldontyrellcorp/Mini-Tone 6803c6c, GPL-3.0-only; SID based on reSID 0.16,
 * GPL-2.0-or-later): SID SAW, WARM SUB (TB303), SAW+SINE (DUALVCO), and ANALOG SAW (ANALOG4), one mono voice
 * per track. SAW+SINE and ANALOG SAW sound an octave low (UP = 12); here a note is the note, as on the 303.
 * BV_EXACT 1 matches Mini-Tone's own host sample for sample; BV_EXACT 0 renders amplitude and DIST in Q23
 * fixed-point (24-bit = -144 dB floor: zero tail hiss and no per-sample soft-float on FM-1), and REL 100 ends. */
#include "bass_voice.h"
#include "drums.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshift-op-parentheses"
#endif

#ifndef BV_EXACT
#define BV_EXACT 0
#endif
#define MT_HOT SMALL
#define MT_RAM
#define MT_SID_COMBINED 0
#define FS 44100
#define CTL 32
#define CTL_LOG2 5
#define VOICE_FS 24000
#define softclip mt_softclip
#define SINE bv_sine
#define TANH_Q15 bv_tanh_p
#define PITCH_OCT bv_poct_p
#define MT_EXT_TABLES 1
#define ENV_LIN bv_env_lin
#define ENV_EXP bv_env_exp
#define SVF_G bv_svf_g
#define RSVF_G bv_rsvf_g
#define RES_K bv_res_k
_Static_assert(CTL == CTRL, "Mini-Tone block size matches bobOS");

/* Minimal Mini-Tone parameter IDs matching eng_sid, eng_tb303, eng_dual, eng_ana4 */
enum {
    P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7,
    P_ATK, P_DEC, P_SUS, P_REL, P_ED_FLT, P_DIST, P_GLIDE, P_FTYPE,
    P_FM1_ATK, P_FM1_DEC, P_FM1_SUS, P_FM1_REL, P_FM1_LEVEL,
    P_FM2_ATK, P_FM2_DEC, P_FM2_SUS, P_FM2_REL, P_FM2_LEVEL,
    P_FM3_ATK, P_FM3_DEC, P_FM3_SUS, P_FM3_REL, P_FM3_LEVEL,
    P_FM4_ATK, P_FM4_DEC, P_FM4_SUS, P_FM4_REL, P_FM4_LEVEL,
    P_N
};

typedef struct {
    uint32_t ph[3];
    int32_t s[8];
    int32_t env, env_out, pitch_cur;
    uint8_t gate, active, stage, vel, note;
} voice_t;

typedef struct {
    uint32_t inc;
    int32_t pitch16, fine, cutoff, shape, envq15, amp0, amp1;
} vmod_t;

typedef struct {
    uint8_t pre;                /* offset 0: global bv preset (17..20), set by bass_voice.c */
    uint8_t idx;                /* 0 SID SAW, 1 WARM SUB, 2 SAW+SINE, 3 ANALOG SAW */
    uint8_t pad_[2];
    voice_t v;
    int16_t p[P_N];
    uint32_t a4_cnt;
    int32_t dist_hp, dist_lp1, dist_lp2;    /* Q15 in BV_EXACT, Q23 in normal mode */
#if !BV_EXACT
    int32_t *y23, amp23, damp23;            /* Q23 block output and per-sample amplitude ramp */
#endif
    int32_t at, to, step;       /* glide, 1/4096 semitone */
    f32 k[8], bend, lift;
} track_t;
_Static_assert(sizeof(track_t) <= DR_STATE_BYTES, "Mini-Tone voice fits DR_STATE_BYTES");

#define trk t
#define NPART 1
#define ENG_MEM(i) (&(t)->a4_cnt)
#if !BV_EXACT
#define MT_OUT(i, s) do { \
    t->y23[i] = (int32_t)(((int64_t)(s) * (int64_t)(t->amp23 + t->damp23 * (int32_t)(i))) >> 15); \
} while (0)
#endif

#include "../third_party/minitone/mt_tables.h"
#include "../third_party/minitone/mt_engines.h"
#undef trk
#undef NPART
#undef ENG_MEM
#if !BV_EXACT
#undef MT_OUT
#endif
#undef SINE
#undef TANH_Q15
#undef PITCH_OCT
#undef SVF_G
#undef RSVF_G
#undef RES_K

enum { MT_SID = 0, MT_TB303 = 1, MT_DUAL = 2, MT_ANA4 = 3 };
static const uint8_t MT_UP[4] = {0, 0, 12, 12};

/* The four exact Mini-Tone presets: {E0..E7}, {A,D,S,R}, fenv, dist */
typedef struct { int16_t e[8]; uint8_t env[4], fenv, dist; } mt_pre_t;
static const mt_pre_t MT_PRE[4] = {
    {{1, 0, 0, 0, 1, 14, 70, 0},     {0, 60, 60, 30},  60, 10}, /* SID: SAW BASS */
    {{1, 25, 30, 20, 95, 40, 0, 64}, {0, 70, 127, 30},  0,  0}, /* TB303: WARM SUB */
    {{0, -12, 127, 127, 4, 0, 0, 20},{0, 64, 127, 25},  0,  0}, /* DUALVCO: SAW+SINE BASS */
    {{2, 64, 0, 0, 2, 64, -12, 6},   {0, 60, 100, 25},  0,  0}, /* ANALOG4: SAW BASS */
};
/* ANALOG4 SAW BASS extended operator slots (eng_ana4.c A4_X[0]) */
static const int8_t MT_A4_X[21] = {0, 55, 30, 30, 127, 100, 0, 0, 127, 0, 0, 0, 70, 9, 100, 10, 0, 127, 0, 127, 0};

/* Knob layout per preset: 0..3 SRC K1..K4, 4..7 AMP SUS/REL/SLIDE/DRIVE */
static const uint8_t MT_KP[4][8] = {
    {P_E5,    P_E6,    P_ED_FLT, P_DEC,  P_SUS, P_REL, P_GLIDE, P_DIST}, /* SID SAW */
    {P_E1,    P_E2,    P_E3,     P_E4,   P_SUS, P_REL, P_GLIDE, P_DIST}, /* WARM SUB */
    {DVC_CUT, DVC_RES, P_E6,     P_E2,   P_SUS, P_REL, P_GLIDE, P_DIST}, /* SAW+SINE: CUTOFF, RESO, BAL, DECAY */
    {AP_CUT1, AP_RES1, AP_F1EN,  AP_FD,  P_SUS, P_REL, P_GLIDE, P_DIST}, /* ANALOG SAW */
};

SMALL static int mt_lo(int p, int i) { return ((p & 3) == MT_DUAL && (i & 7) == 2) ? -64 : 0; }
SMALL static int mt_hi(int p, int i) { return ((p & 3) == MT_DUAL && (i & 7) == 2) ? 63 : 127; }

SMALL static int mt_own(int p, int k)
{
    const int q = p & 3;
    const mt_pre_t *x = &MT_PRE[q];
    if (k <= P_E7) return x->e[k];
    if (k <= P_REL) return x->env[k - P_ATK];
    if (k == P_ED_FLT) return x->fenv;
    if (k == P_DIST) return x->dist;
    if (k == P_GLIDE) return 0;
    if (q == MT_DUAL) {
        if (k == DVC_CUT || k == DVC_KEY) return 127;
        return 0;
    }
    if (q == MT_ANA4) {
        if (k == P_FTYPE) return MT_A4_X[20];
        if (k >= P_FM1_ATK && k <= P_FM4_LEVEL) {
            static const uint8_t A4_ID[20] = {
                AP_FA, AP_FD, AP_FS, AP_FR, AP_LEV1, AP_LEV2, AP_GA, AP_GD, AP_GAM, AP_GDS,
                AP_NOIS, AP_SYNC, AP_F1EN, AP_RES1, AP_CUT1, AP_DRV, AP_F2MD, AP_KEY, AP_RES2, AP_CUT2
            };
            int j;
            for (j = 0; j < 20; j++) if (A4_ID[j] == k) return MT_A4_X[j];
        }
    }
    return 0;
}

SMALL int mt_bv_def(int p, int i)
{
    int lo = mt_lo(p, i), hi = mt_hi(p, i), o = mt_own(p, MT_KP[p & 3][i & 7]);
    int span = hi - lo;
    return ((o - lo) * 200 + span) / (2 * span);
}
SMALL const char *mt_bv_knob_name(int p, int i)
{
    static const char *const NM[8] = {"CUTOFF", "RESO", "ENVMOD", "DECAY", "SUS", "REL", "SLIDE", "DRIVE"};
    if ((p & 3) == MT_DUAL && (i & 7) == 2) return "BAL";
    return NM[i & 7];
}
SMALL int mt_bv_knob_of(int p, int what) { (void)p; return what ? 4 : 3; }

SMALL static int mt_kval(int p, int i, f32 v)
{
    const int lo = mt_lo(p, i), hi = mt_hi(p, i), o = mt_own(p, MT_KP[p & 3][i & 7]);
    const f32 df = (f32)mt_bv_def(p, i) * 0.01f;
    f32 off;
    v = clampf(v, 0.0f, 1.0f);
    off = v - df;
    if (absf(off) < 0.0001f) return o;
    if (off < 0.0f) return df > 0.0f ? lo + (int)((f32)(o - lo) * (v / df) + 0.5f) : lo;
    return df < 1.0f ? o + (int)((f32)(hi - o) * (off / (1.0f - df)) + 0.5f) : hi;
}

SMALL void mt_bv_open(void *mem, int p)
{
    track_t *t = (track_t *)mem;
    int i;
    for (i = 0; i < (int)sizeof *t; i++) ((uint8_t *)mem)[i] = 0;
    t->idx = (uint8_t)(p & 3);
    for (i = 0; i < P_N; i++) t->p[i] = (int16_t)mt_own(t->idx, i);
    t->lift = 1.0f / (32768.0f * 256.0f);
    for (i = 0; i < 8; i++) t->k[i] = -1.0f;
}

__attribute__((noinline)) SMALL static void mt_turned(track_t *t, int i, f32 v)
{
    const int p = t->idx, kp = MT_KP[p][i], x = mt_kval(p, i, v);
    t->k[i] = v;
    t->p[kp] = (int16_t)x;
    if (i == 3) {
        if (p == MT_TB303) t->p[P_DEC] = (int16_t)clamp(mt_own(p, P_DEC) + x - mt_own(p, P_E4), 0, 127);
        else if (p == MT_DUAL) t->p[P_E3] = (int16_t)x;
        else if (p == MT_ANA4) t->p[P_DEC] = (int16_t)clamp(mt_own(p, P_DEC) + x - mt_own(p, AP_FD), 0, 127);
    }
}

SMALL void mt_bv_panel(void *mem, const f32 k[4], const f32 a[4], f32 bend)
{
    track_t *t = (track_t *)mem;
    int i;
    t->bend = bend;
    for (i = 0; i < 8; i++) {
        const f32 v = i < 4 ? k[i] : a[i - 4];
        if (v != t->k[i]) mt_turned(t, i, v);
    }
}

SMALL static void mt_glide_set(track_t *t, int glide)
{
#if !BV_EXACT
    const int32_t g = t->p[P_GLIDE] ? t->p[P_GLIDE] : 45, d = t->to - t->at;
    if (!glide || !t->at) { t->at = t->to; return; }
    t->step = (d < 0 ? -d : d) / (1 + g + (g * g) / 136);
#else
    const int32_t g = t->p[P_GLIDE] ? t->p[P_GLIDE] : 22, d = t->to - t->at;
    if (!glide || !t->at) { t->at = t->to; return; }
    t->step = (d < 0 ? -d : d) / (1 + g * g / 8);
#endif
    if (t->step < 1) t->step = 1;
}

SMALL void mt_bv_on(void *mem, int note, int vel, int slide)
{
    track_t *t = (track_t *)mem;
    voice_t *v = &t->v;
    const int held = v->active && v->gate;
    const int n = clamp(note + (BV_EXACT ? 0 : (int)MT_UP[t->idx]), 0, 127);
    t->to = n * 4096;
    v->note = (uint8_t)n;
#if !BV_EXACT
    if (slide && held && !t->p[P_GLIDE]) {
        if (vel > v->vel) v->vel = (uint8_t)vel;
        mt_glide_set(t, 1);
        return;
    }
    mt_glide_set(t, slide || t->p[P_GLIDE] != 0);
#else
    if (slide && held) {
        if (vel > v->vel) v->vel = (uint8_t)vel;
        mt_glide_set(t, 1);
        return;
    }
    mt_glide_set(t, 0);
#endif
    if (!v->active) {
#if !BV_EXACT
        t->amp23 = t->damp23 = 0;
#endif
        v->env = v->env_out = 0;
    }
    v->vel = (uint8_t)vel;
    v->gate = v->active = v->stage = 1;
    switch (t->idx) {
    case MT_SID:   sid_note_on(t, v); break;
    case MT_TB303: tb_note_on(t, v); break;
    case MT_DUAL:  dual_note_on(t, v); break;
    default:       a4_note_on(t, v); break;
    }
}

SMALL void mt_bv_off(void *mem) { voice_t *v = &((track_t *)mem)->v; if (v->gate) { v->gate = 0; v->stage = 3; } }
SMALL int mt_bv_done(const void *mem) { return !((const track_t *)mem)->v.active; }

H1_INL int32_t mt_env_tick(const int16_t *p, voice_t *v)
{
    const int32_t sus = (int32_t)p[P_SUS] << 17;
    switch (v->stage) {
    case 1:
        v->env += (int32_t)ENV_LIN[p[P_ATK] & 127];
        if (v->env >= (1 << 24)) { v->env = 1 << 24; v->stage = 2; }
        break;
    case 2: v->env += mulq16(sus - v->env, ENV_EXP[p[P_DEC] & 127]); break;
    case 3:
        {
            const int32_t d = mulq16(v->env, ENV_EXP[p[P_REL] & 127]);
            v->env -= d > 0 || BV_EXACT ? d : 1;
        }
        if (v->env < (1 << 12)) { v->env = 0; v->stage = 0; v->active = 0; }
        break;
    default: v->env = 0; break;
    }
    return v->env >> 9;
}

#if !BV_EXACT
/* Q23 tanh softclip (8 extra fractional bits -> -144 dB tail floor, zero soft-float) */
H1_INL int32_t mt_softclip23(int32_t x23)
{
    int32_t a = x23 < 0 ? -x23 : x23;
    uint32_t i = (uint32_t)a >> 16;
    int32_t y23;
    if (i >= 256u) y23 = (int32_t)bv_tanh_p[256] << 8;
    else y23 = ((int32_t)bv_tanh_p[i] << 8) + (int32_t)(((int64_t)(bv_tanh_p[i + 1u] - bv_tanh_p[i]) * (int32_t)(a & 0xFFFF)) >> 8);
    return x23 < 0 ? -y23 : y23;
}
static __attribute__((noinline)) SMALL void mt_dist23(track_t *t, int32_t *b23)
{
    const int32_t d = t->p[P_DIST];
    const int32_t g = 4096 + d * d * 2, k = 32000 - d * 95, mk = 30000 - d * 120;
    const int32_t bias23 = 2400 << 8, b0 = mt_softclip23(bias23);
    int32_t hp = t->dist_hp, lp1 = t->dist_lp1, lp2 = t->dist_lp2;
    uint32_t i;
    if (!d) return;
    for (i = 0; i < CTL; i++) {
        int32_t x = b23[i], y;
        hp += (x - hp) >> 7;
        x = clamp(x - hp, -(230000 << 8), 230000 << 8);
        y = mt_softclip23((int32_t)(((int64_t)x * g) >> 12) + bias23) - b0;
        lp1 += (int32_t)(((int64_t)(y - lp1) * k) >> 15);
        lp2 += (int32_t)(((int64_t)(lp1 - lp2) * k) >> 15);
        b23[i] = (int32_t)(((int64_t)lp2 * mk) >> 15);
    }
    t->dist_hp = hp; t->dist_lp1 = lp1; t->dist_lp2 = lp2;
}
#else
H1_INL void mt_dist(track_t *t, int32_t *b)
{
    const int32_t d = t->p[P_DIST], g = 4096 + d * d * 2, k = 32000 - d * 95, mk = 30000 - d * 120, bias = 2400, b0 = softclip(bias);
    int32_t hp = t->dist_hp, lp1 = t->dist_lp1, lp2 = t->dist_lp2;
    uint32_t i;
    if (!d) return;
    for (i = 0; i < CTL; i++) {
        int32_t x = b[i], y;
        hp += (x - hp + 64) >> 7;
        x = clamp(x - hp, -230000, 230000);
        y = softclip((((x >> 2) * g) >> 10) + bias) - b0;
        lp1 += mulq15(y - lp1, k);
        lp2 += mulq15(lp1 - lp2, k);
        b[i] = mulq15(lp2, mk);
    }
    t->dist_hp = hp; t->dist_lp1 = lp1; t->dist_lp2 = lp2;
}
#endif

#if defined(__clang__)
#define MT_NO_UNROLL _Pragma("clang loop unroll(disable)")
#else
#define MT_NO_UNROLL
#endif

SMALL int mt_a4_core0(const void *mem) { return ((const track_t *)mem)->p[P_DIST] != 0; }

#if !BV_EXACT
/* Compact zero-wait .c1_text SRAM helpers for ANALOG SAW (MT_ANA4, Pat 3 T5):
 * Bit-identical to a4_render() on MT_PRE[3]/MT_A4_X, reads ONLY RAM bv_* tables (c2_xip = 0),
 * and fits in ~1.0 KB of .c1_text! If user cranks DRIVE > 0, mt_a4_core0() pins to Core 0 for Flash mt_dist23. */
static __attribute__((noinline)) H1_RAM_DSP int32_t a4_softclip_ram(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256) y = bv_tanh_p[256];
    else y = bv_tanh_p[i] + (((bv_tanh_p[i + 1] - bv_tanh_p[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}
static __attribute__((noinline)) H1_RAM_DSP int32_t a4_knee_ram(int32_t y, int32_t k)
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k) return y;
    a = k + (a4_softclip_ram((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}
static __attribute__((noinline)) H1_RAM_DSP int32_t a4_saw_ram(uint32_t ph, uint32_t inc)
{
    uint32_t d = inc >> 15;
    int32_t b = 0;
    if (d) {
        if (ph < inc) {
            int32_t x = (int32_t)(ph / d);
            b = x + x - ((x * x) >> 15) - 32768;
        } else if (ph > 0xFFFFFFFFu - inc) {
            int32_t x = -(int32_t)((0xFFFFFFFFu - ph) / d);
            b = ((x * x) >> 15) + x + x + 32768;
        }
    }
    return ((int32_t)(ph >> 16) - 32768) - b;
}
static __attribute__((noinline)) H1_RAM_DSP void a4_rsvf_coef_ram(rsvf_t *c, int32_t cut, int32_t res)
{
    int32_t i, g, k;
    uint32_t den;
    if (res < 0) res = 0; else if (res > 127) res = 127;
    if (cut < 0) cut = 0; else if (cut > (127 << 8)) cut = 127 << 8;
    k = bv_res_k[res];
    i = cut >> 8;
    g = (int32_t)bv_rsvf_g[i] + (int32_t)(((int64_t)((int32_t)bv_rsvf_g[i + 1] - (int32_t)bv_rsvf_g[i]) * (cut & 255)) >> 8);
    den = (1u << 24) + (uint32_t)(((int64_t)g * (g + (k << 12))) >> 24);
    c->a1 = (int32_t)(0xFFFFFFFFu / (den >> 8)) << 8;
    c->a2 = (int32_t)(((int64_t)c->a1 * g) >> 24);
    c->a3 = (int32_t)(((int64_t)c->a2 * g) >> 24);
    c->k = k;
    c->ig = res <= 100 ? 4096 : 4096 - (res - 100) * 91;
}
static __attribute__((noinline)) H1_RAM_DSP int32_t a4_flt_lp_ram(const rsvf_t *c, int32_t in, int32_t *ic1, int32_t *ic2)
{
    int32_t x = (in * c->ig) >> 4, v3 = x - *ic2;
    int32_t v1 = (int32_t)(((int64_t)c->a1 * *ic1 + (int64_t)c->a2 * v3) >> 24);
    int32_t v2 = *ic2 + (int32_t)(((int64_t)c->a2 * *ic1 + (int64_t)c->a3 * v3) >> 24);
    int32_t n1 = 2 * v1 - *ic1, a1 = n1 >> 8;
    int32_t n2 = 2 * v2 - *ic2, a2 = n2 >> 8;
    *ic1 = (a1 < 0 ? -a1 <= 120000 : a1 <= 120000) ? n1 : (a4_knee_ram(a1, 120000) << 8);
    *ic2 = (a2 < 0 ? -a2 <= 6500 : a2 <= 6500) ? n2 : (a4_knee_ram(a2, 6500) << 8);
    return a4_knee_ram((v2 + 128) >> 8, 16000);
}
static __attribute__((noinline)) H1_RAM_DSP uint32_t a4_pinc_ram(int32_t p)
{
    uint32_t i, o;
    if (p < 0) p = 0; else if (p > 2047) p = 2047;
    i = (uint32_t)p + 64u;
    o = (i * 21846u) >> 22;
    return bv_poct_p[i - o * 192u] >> (10u - o);
}
static __attribute__((noinline)) H1_RAM_DSP int32_t a4_mulq16(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k) >> 16));
}

__attribute__((noinline)) H1_RAM_DSP int mt_a4_render_v(void *mem, int gate, f32 *out)
{
    track_t *t = (track_t *)mem;
    voice_t *v = &t->v;
    int32_t b[CTL];
    uint32_t i;
    if (!gate && v->gate) { v->gate = 0; v->stage = 3; }
    MT_NO_UNROLL
    for (i = 0; i < CTL; i++) b[i] = 0;
    if (v->active) {
        const int16_t *p = t->p;
        int32_t env, amp0, amp1;
        {
            const int32_t sus = (int32_t)p[P_SUS] << 17;
            if (v->stage == 1) {
                v->env += (int32_t)bv_env_lin[p[P_ATK] & 127];
                if (v->env >= (1 << 24)) { v->env = 1 << 24; v->stage = 2; }
            } else if (v->stage == 2) {
                v->env += a4_mulq16(sus - v->env, bv_env_exp[p[P_DEC] & 127]);
            } else if (v->stage == 3) {
                const int32_t d = a4_mulq16(v->env, bv_env_exp[p[P_REL] & 127]);
                v->env -= d > 0 ? d : 1;
                if (v->env < (1 << 12)) { v->env = 0; v->stage = 0; v->active = 0; }
            } else {
                v->env = 0;
            }
            env = v->env >> 9;
        }
        amp1 = (env * (v->vel * 258)) >> 15;
        amp0 = v->env_out;
        v->env_out = amp1;
        {
            const int32_t to23 = (int32_t)((((int64_t)(v->env >> 1) * (v->vel * 258)) >> 15) * VOICE_FS >> 15);
            t->amp23 += t->damp23 * (int32_t)CTL;
            t->damp23 = (to23 - t->amp23) / (int32_t)CTL;
        }
        if (t->at != t->to) {
            const int32_t d = t->to - t->at, st = t->step;
            t->at += d > 0 ? (d < st ? d : st) : (-d < st ? d : -st);
        }
        v->pitch_cur = t->at >> 8;
        if (env || amp0 || v->stage != 2) {
            int32_t q = (t->at >> 4) + (int32_t)(t->bend * 256.0f);
            int32_t pitch16, fine, fe = v->s[4], key, mcut, cut1, cut2;
            uint32_t fst = (uint32_t)v->s[6] & 3u;
            int32_t in1, in2, ic1 = v->s[0], ic2 = v->s[1], jc1 = v->s[2], jc2 = v->s[3];
            uint32_t ph0 = v->ph[0], ph1 = v->ph[1];
            rsvf_t f1, f2;
            if (q < 0) q = 0; else if (q > 2047 * 16) q = 2047 * 16;
            pitch16 = q >> 4;
            fine = (q & 15) * 2367 / 2560;
            mcut = (v->vel > 110) ? ((env * 24) >> 7) : 0;
            if (!v->gate) fst = 2u;
            if (fst == 0u) { fe = 1 << 24; fst = 1u; }
            else if (fst == 1u) fe += a4_mulq16((30 << 17) - fe, bv_env_exp[p[AP_FD] & 127]);
            else fe -= a4_mulq16(fe, bv_env_exp[30]);
            if (fe < 0) fe = 0; else if (fe > (1 << 24)) fe = 1 << 24;
            key = ((pitch16 - 960) * 19) >> 1;
            cut1 = (p[AP_CUT1] << 8) - (((32767 - (fe >> 9)) * p[AP_F1EN]) >> 7) + key + mcut;
            cut2 = (127 << 8) + key + mcut;
            a4_rsvf_coef_ram(&f1, cut1, p[AP_RES1]);
            a4_rsvf_coef_ram(&f2, cut2, 0);
            in1 = (int32_t)a4_pinc_ram(pitch16);
            in2 = (int32_t)a4_pinc_ram(pitch16 - 192);
            in1 += (in1 >> 12) * fine;
            in2 += (in2 >> 12) * (fine + 14);
            MT_NO_UNROLL
            for (i = 0; i < CTL; i++) {
                int32_t o1 = a4_saw_ram(ph0, (uint32_t)in1);
                int32_t o2 = a4_saw_ram(ph1, (uint32_t)in2);
                int32_t acc = ((o1 * (127 * 258)) >> 15) + ((o2 * (100 * 258)) >> 15);
                int32_t s = acc * 5 >> 3, y;
                ph0 += (uint32_t)in1;
                ph1 += (uint32_t)in2;
                if (s < -65535) s = -65535; else if (s > 65535) s = 65535;
                s = a4_softclip_ram(((s >> 2) * (37888 >> 2)) >> 11);
                y = a4_flt_lp_ram(&f1, s >> 1, &ic1, &ic2);
                y = a4_flt_lp_ram(&f2, y, &jc1, &jc2);
                y <<= 1;
                if (y < -32767) y = -32767; else if (y > 32767) y = 32767;
                b[i] = (int32_t)(((int64_t)y * (int64_t)(t->amp23 + t->damp23 * (int32_t)i)) >> 15);
            }
            v->ph[0] = ph0; v->ph[1] = ph1;
            v->s[0] = ic1; v->s[1] = ic2; v->s[2] = jc1; v->s[3] = jc2;
            v->s[4] = fe; v->s[6] = (int32_t)fst;
        }
    }
    if (t->p[P_DIST]) H1_FAR(mt_dist23)(t, b);
    {
        const f32 to = v->vel >= 115 ? 1.0f / (27000.0f * 256.0f) : 1.0f / (32768.0f * 256.0f);
        const f32 d = (to - t->lift) * (1.0f / (f32)CTL);
        f32 g = t->lift;
        MT_NO_UNROLL
        for (i = 0; i < CTL; i++) { g += d; out[i] = (f32)b[i] * g; }
        t->lift = to;
    }
    return !v->active;
}
#else
SMALL int mt_a4_render_v(void *mem, int gate, f32 *out)
{
    track_t *t = (track_t *)mem;
    if (!gate && t->v.gate) { t->v.gate = 0; t->v.stage = 3; }
    mt_bv_render(mem, out);
    return !t->v.active;
}
#endif

MT_HOT void mt_bv_render(void *mem, f32 *out)
{
    track_t *t = (track_t *)mem;
    voice_t *v = &t->v;
    vmod_t m;
    int32_t b[CTL], env;
    uint32_t i;
#if !BV_EXACT
    if (t->idx == MT_ANA4) { H1_FAR(mt_a4_render_v)(mem, v->gate, out); return; }
#endif
    for (i = 0; i < CTL; i++) b[i] = 0;
#if !BV_EXACT
    t->y23 = b;
#endif
    if (v->active) {
        env = mt_env_tick(t->p, v);
        m.envq15 = env;
        m.amp1 = mulq15(env, v->vel * 258);
        m.amp0 = v->env_out;
        v->env_out = m.amp1;
#if !BV_EXACT
        {
            /* Target Q23 amplitude: (v->env >> 1) * (vel * 258) / 32768 * VOICE_FS / 32768 */
            const int32_t to23 = (int32_t)((((int64_t)(v->env >> 1) * (v->vel * 258)) >> 15) * VOICE_FS >> 15);
            t->amp23 += t->damp23 * (int32_t)CTL;
            t->damp23 = (to23 - t->amp23) / (int32_t)CTL;
        }
#endif
        if (t->at != t->to) {
            const int32_t d = t->to - t->at, st = t->step;
            t->at += d > 0 ? (d < st ? d : st) : (-d < st ? d : -st);
        }
        v->pitch_cur = t->at >> 8;
        if (env || m.amp0 || v->stage != 2) {
            const int32_t q = clamp((t->at >> 4) + (int32_t)(t->bend * 256.0f), 0, 2047 * 16);
            m.pitch16 = q >> 4;
            m.fine = (q & 15) * 2367 / 2560;
            m.inc = pitch_inc((uint32_t)m.pitch16);
            if (m.fine) m.inc += (uint32_t)((int32_t)(m.inc >> 12) * m.fine);
            m.cutoff = (m.envq15 * t->p[P_ED_FLT]) >> 7;
            if (v->vel > 110) m.cutoff += (m.envq15 * 24) >> 7;
            m.shape = 64 << 8;
            switch (t->idx) {
            case MT_SID:   sid_render(t, v, b, CTL, &m); break;
            case MT_TB303: tb_render(t, v, b, CTL, &m); break;
            case MT_DUAL:  dual_render(t, v, b, CTL, &m); break;
#if BV_EXACT
            default:       a4_render(t, v, b, CTL, &m); break;
#else
            default:       break;
#endif
            }
        }
    }
#if BV_EXACT
    mt_dist(t, b);
    for (i = 0; i < CTL; i++) out[i] = (f32)b[i] * (1.0f / 32768.0f);
#else
    mt_dist23(t, b);
    {
        const f32 to = v->vel >= 115 ? 1.0f / (27000.0f * 256.0f) : 1.0f / (32768.0f * 256.0f);
        const f32 d = (to - t->lift) * (1.0f / (f32)CTL);
        f32 g = t->lift;
        for (i = 0; i < CTL; i++) { g += d; out[i] = (f32)b[i] * g; }
        t->lift = to;
    }
#endif
}
