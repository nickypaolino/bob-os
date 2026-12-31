/* SPDX-License-Identifier: GPL-3.0-only
 * Bigorna's basses (github.com/nzimas/bigorna dae0ab5, GPL-3.0-only): SWARM GRIND, LOW SWARM (SUB SWARM),
 * SYNC GRIND, and GRIT FM (FM BASS), seed 1000, held to one mono voice per track.
 * SWARM GRIND and LOW SWARM sound an octave low (UP = 12); here a note is the note, as on the 303.
 * BV_EXACT 1 matches Bigorna's own host sample for sample; BV_EXACT 0 runs the post-chain in Q23 fixed-point
 * (24-bit = -144 dB floor: zero tail hiss and no per-sample soft-float overhead on the no-FPU FM-1). */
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
#define BG_RAM
#define BG_COLD SMALL
#define BG_ALL_FILTERS 0
#define BG_ALL_WAVES 0
#define BG_FM_ALL_ALGOS 0
#define BG_USE_BW 0
#define BG_ALL_TABLES 0
#if !BV_EXACT
#define BG_COMPACT_TABLES 1
#endif
#define AINL static inline
#define REP4(...) { __VA_ARGS__ } i++;
#define FAST
#define FAR(fn) fn
#define FS 44100u
#define CTL 32
#define FLT_LP4 BG_FLT_LP4
#define SINE bv_sine
_Static_assert(CTL == CTRL, "Bigorna block size matches bobOS");

/* Exact constant lookups for the 7 unmodulated Bigorna timing/detune tables (saves 3,584 B Flash, bit-exact on BG_PATCH[0..3]) */
static SMALL uint32_t bg_t_aatk(int i) { return i == 4 ? 450u : i == 5 ? 694u : 21u; }
static SMALL uint32_t bg_t_ahold(int i) { return i == 0 ? 0u : i >= 127 ? 4294967295u : 42u; }
static SMALL uint32_t bg_t_fdel(int i) { (void)i; return 0u; }
static SMALL uint32_t bg_t_opatk(int i) { (void)i; return 0u; }
static SMALL uint32_t bg_t_opdec(int i) { return i == 42 ? 3922312u : i == 78 ? 17997234u : 0u; }
static SMALL uint32_t bg_t_dta(int i) { return i == 54 ? 137u : 0u; }
static SMALL uint32_t bg_t_dtb(int i) { return i == 54 ? 164u : 0u; }

AINL void bg_zero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    while (n--) *b++ = 0;
}
#define memset(p, v, n) bg_zero((p), (uint32_t)(n))

#include "../third_party/bigorna/bg_tables.h"
#include "../third_party/bigorna/bg_voice.h"
#include "../third_party/bigorna/bg_patches.h"
#undef memset
#undef SINE

/* 2-slot comb delay pool (4 KB SRAM total): covers 2 simultaneous comb-filtered bass tracks (SWARM GRIND / LOW SWARM).
 * Assigned on Core 0 in bg_bv_open / bg_bv_on before voices_job; stealing always clears the previous owner's pointer
 * so two concurrently rendering voices can never share a buffer. */
#define BG_COMB_SLOTS 2
static int16_t bg_comb_mem[BG_COMB_SLOTS][COMB_N];
static void *bg_comb_owner[BG_COMB_SLOTS];
static uint32_t bg_comb_age[BG_COMB_SLOTS];
static uint32_t bg_comb_seq;

typedef union { ftck_t ft; wtck_t wt; swck_t sw; } bg_mck_t;
typedef union { ftv_t ft; wtv_t wt; swv_t sw; } bg_mv_t;

typedef struct {
    uint8_t pre;                /* offset 0: global bv preset (13..16), set by bass_voice.c */
    uint8_t idx;                /* 0..3 within Bigorna */
    uint8_t sounding;
    uint8_t vel;
    uint8_t lfo_ph;
    uint8_t lfo_trig;
    uint8_t lfo_any;
    uint8_t lfo_cooked;
    uint8_t glide_p;            /* SLIDE 0..127 */
    uint8_t dirty;              /* panel changed: recook before render */
    uint8_t lfo_stop;
    uint8_t pad_;
    uint32_t age;
    uint32_t rph;
    uint32_t lfo_rnd;
    uint32_t lfo_p;
    uint32_t lfo_run;
    uint32_t lfo_go;
    int32_t lfo_tgt;
    int32_t lfo_live;
    int32_t lfo_mod;
    int32_t dc;                 /* Q23 (normal) or Q23 lp8 state (exact) */
    int32_t lim_env;            /* Q23 (normal) or Q15 (exact) */
    int32_t lim_g;              /* Q15 */
    int32_t at, to, step;       /* glide, 1/4096 semitone */
    f32 k[8], bend, lift;
    sound_t snd;
    vck_t ck;
    bg_mck_t mck;
    vchain_t ch;
    bg_mv_t m;
} bg_state_t;
_Static_assert(sizeof(bg_state_t) <= DR_STATE_BYTES, "Bigorna voice fits DR_STATE_BYTES");

#if BV_EXACT
static const int8_t BG_UP[4] = {12, 12, 0, 0};
#else
static const int8_t BG_UP[4] = {0, 0, -12, -12};
#endif

/* Knobs: 0 CUTOFF (F_FREQ), 1 RESO (F_RESO), 2 GRIT (X_BR on SWARM GRIND) or ENVMOD (F_ENV),
 * 3 DETUNE (SW_DET+ANIM+NMOD for SWARM) or DECAY (A_DEC+F_DEC), 4 SUS (A_SUS), 5 REL (A_REL, max 120 so REL 100 ends),
 * 6 SLIDE (glide), 7 DRIVE (X_OD). */
SMALL static int bg_own(int p, int k)
{
    const sound_t *s = &BG_PATCH[p & 3];
    switch (k & 7) {
    case 0: return s->flt[F_FREQ];
    case 1: return s->flt[F_RESO];
    case 2: return (p & 3) == 0 ? s->fx[X_BR] : s->flt[F_ENV];
    case 3: return s->mach == ENG_SWM ? s->syn[SW_DET] : s->amp[A_DEC];
    case 4: return s->amp[A_SUS];
    case 5: return s->amp[A_REL];
    case 6: return 0;
    default: return s->fx[X_OD];
    }
}
SMALL static int bg_max(int p, int k)
{
    k &= 7;
    if (k == 7) return 100;
    if (k == 5) return 120;
#if !BV_EXACT
    if (k == 3 && BG_PATCH[p & 3].mach != ENG_SWM) return 68;
#endif
    return 127;
}

SMALL int bg_bv_def(int p, int k)
{
    int mx = bg_max(p, k);
    return (bg_own(p, k) * 200 + mx) / (2 * mx);
}
SMALL const char *bg_bv_knob_name(int p, int k)
{
    static const char *const NM[8] = {"CUTOFF", "RESO", "ENVMOD", "DECAY", "SUS", "REL", "SLIDE", "DRIVE"};
    if ((k & 7) == 2 && (p & 3) == 0) return "GRIT";
    if ((k & 7) == 3 && BG_PATCH[p & 3].mach == ENG_SWM) return "DETUNE";
    return NM[k & 7];
}
int bg_bv_knob_of(int p, int what)
{
    return what ? 4 : (BG_PATCH[p & 3].mach == ENG_SWM ? -1 : 3);
}
SMALL static int bg_kval(int p, int i, f32 v)
{
    const int o = bg_own(p, i), mx = bg_max(p, i);
    const f32 df = (f32)bg_bv_def(p, i) * 0.01f;
    f32 off;
    v = clampf(v, 0.0f, 1.0f);
    off = v - df;
    if (absf(off) < 0.0001f) return o;
    if (off < 0.0f) return df > 0.0f ? (int)((f32)o * (v / df) + 0.5f) : 0;
    return df < 1.0f ? (int)((f32)o + (f32)(mx - o) * (off / (1.0f - df)) + 0.5f) : mx;
}

SMALL static void bg_cook_all(bg_state_t *s, int32_t lfo_fmod)
{
    sound_t tmp = s->snd;
    if (lfo_fmod && tmp.lfo[0].dest == 37u) {
        int32_t v = (int32_t)tmp.flt[F_FREQ] + (int32_t)(((int64_t)lfo_fmod * 127) >> 15);
        tmp.flt[F_FREQ] = (uint8_t)clampi(v, 0, 127);
    }
    vck_cook(&s->ck, &tmp);
    switch (tmp.mach) {
    case ENG_FMT: ft_cook(&s->mck.ft, &tmp); break;
    case ENG_WAV: wt_cook(&s->mck.wt, &tmp); break;
    default:      sw_cook(&s->mck.sw, &tmp); break;
    }
}

SMALL static int16_t *bg_comb_alloc(void *owner)
{
    int i, best = -1;
    uint32_t old_age = 0xFFFFFFFFu;
    for (i = 0; i < BG_COMB_SLOTS; i++) {
        if (bg_comb_owner[i] == owner) { bg_comb_age[i] = ++bg_comb_seq; return bg_comb_mem[i]; }
    }
    for (i = 0; i < BG_COMB_SLOTS; i++) {
        if (!bg_comb_owner[i]) { bg_comb_owner[i] = owner; bg_comb_age[i] = ++bg_comb_seq; return bg_comb_mem[i]; }
    }
    /* Steal oldest non-sounding (or non-Bigorna-comb) slot; never steal an actively sounding comb slot. */
    for (i = 0; i < BG_COMB_SLOTS; i++) {
        const bg_state_t *o = (const bg_state_t *)bg_comb_owner[i];
        int busy = (o->pre >= BASS_NFM && o->pre < BASS_NFM + BASS_NBG && o->sounding && o->ch.cb == bg_comb_mem[i]);
        if (!busy && bg_comb_age[i] < old_age) { old_age = bg_comb_age[i]; best = i; }
    }
    if (best < 0) return 0;
    /* Clear prior owner's pointer so it can never alias this slot if retriggered later without bg_bv_open. */
    {
        bg_state_t *prev = (bg_state_t *)bg_comb_owner[best];
        if (prev && prev->pre >= BASS_NFM && prev->pre < BASS_NFM + BASS_NBG && prev->ch.cb == bg_comb_mem[best])
            prev->ch.cb = 0;
    }
    bg_comb_owner[best] = owner;
    bg_comb_age[best] = ++bg_comb_seq;
    return bg_comb_mem[best];
}

SMALL void bg_bv_open(void *mem, int p)
{
    bg_state_t *s = (bg_state_t *)mem;
    int i;
    bg_zero(s, (uint32_t)sizeof *s);
    s->idx = (uint8_t)(p & 3);
    s->snd = BG_PATCH[s->idx];
    s->lim_g = Q15;
    s->lfo_rnd = 0x2545F491u;
    s->lift = 1.0f / (32768.0f * 256.0f);
    if (s->snd.fmach == FLT_CBM || s->snd.fmach == FLT_CBP)
        s->ch.cb = bg_comb_alloc(mem);
    for (i = 0; i < 8; i++) s->k[i] = -1.0f;
    bg_cook_all(s, 0);
}

__attribute__((noinline)) SMALL static void bg_turned(bg_state_t *s, int i, f32 v)
{
    const int p = s->idx, x = bg_kval(p, i, v);
    s->k[i] = v;
    switch (i) {
    case 0: s->snd.flt[F_FREQ] = (uint8_t)x; break;
    case 1: s->snd.flt[F_RESO] = (uint8_t)x; break;
    case 2:
        if (p == 0) {
            s->snd.fx[X_BR] = (uint8_t)x;
            s->snd.fx[X_SRR] = (uint8_t)(x > BG_PATCH[0].fx[X_BR]
                ? (x - BG_PATCH[0].fx[X_BR]) * 36 / (127 - BG_PATCH[0].fx[X_BR]) : 0);
        } else s->snd.flt[F_ENV] = (uint8_t)x;
        break;
    case 3:
        if (s->snd.mach == ENG_SWM) {
            const int o = BG_PATCH[p].syn[SW_DET];
            s->snd.syn[SW_DET] = (int16_t)x;
            if (o > 0) {
                s->snd.syn[SW_ANIM] = (int16_t)clampi((int32_t)BG_PATCH[p].syn[SW_ANIM] * x / o, 0, 127);
                s->snd.syn[SW_NMOD] = (int16_t)clampi((int32_t)BG_PATCH[p].syn[SW_NMOD] * x / o, 0, 96);
            }
        } else {
#if !BV_EXACT
            const int dec = x < 8 ? 8 : x;
            s->snd.amp[A_DEC] = (uint8_t)dec;
            s->snd.flt[F_DEC] = (uint8_t)clampi((int32_t)BG_PATCH[p].flt[F_DEC] + dec - (int32_t)BG_PATCH[p].amp[A_DEC], 8, 96);
            s->snd.amp[A_REL] = (dec == BG_PATCH[p].amp[A_DEC]) ? BG_PATCH[p].amp[A_REL]
                : (uint8_t)clampi(10 + (dec * 28) / 68, 10, 44);
#else
            s->snd.amp[A_DEC] = (uint8_t)x;
            s->snd.flt[F_DEC] = (uint8_t)clampi((int32_t)BG_PATCH[p].flt[F_DEC] + x - (int32_t)BG_PATCH[p].amp[A_DEC], 0, 127);
#endif
        }
        break;
    case 4: s->snd.amp[A_SUS] = (uint8_t)x; break;
    case 5: s->snd.amp[A_REL] = (uint8_t)x; break;
    case 6: s->glide_p = (uint8_t)x; return;
    case 7: s->snd.fx[X_OD] = (uint8_t)x; break;
    default: break;
    }
    s->dirty = 1;
}

SMALL void bg_bv_panel(void *mem, const f32 k[4], const f32 a[4], f32 bend)
{
    bg_state_t *s = (bg_state_t *)mem;
    int i;
    s->bend = bend;
    for (i = 0; i < 8; i++) {
        const f32 v = i < 4 ? k[i] : a[i - 4];
        if (v != s->k[i]) bg_turned(s, i, v);
    }
    if (s->dirty) {
        s->dirty = 0;
        bg_cook_all(s, s->lfo_cooked ? s->lfo_mod : 0);
    }
}

SMALL static void bg_glide_set(bg_state_t *s, int glide)
{
#if !BV_EXACT
    const int32_t g = s->glide_p ? s->glide_p : 45, d = s->to - s->at;
    if (!glide || !s->at) { s->at = s->to; return; }
    s->step = (d < 0 ? -d : d) / (1 + g + (g * g) / 136);
#else
    const int32_t g = s->glide_p ? s->glide_p : 22, d = s->to - s->at;
    if (!glide || !s->at) { s->at = s->to; return; }
    s->step = (d < 0 ? -d : d) / (1 + g * g / 8);
#endif
    if (s->step < 1) s->step = 1;
}

SMALL void bg_bv_on(void *mem, int note, int vel, int slide)
{
    bg_state_t *s = (bg_state_t *)mem;
    const int held = s->sounding && s->ch.gate;
    const int fresh = !s->sounding;
    const int n = clampi(note + (BV_EXACT ? 0 : (int)BG_UP[s->idx]), BV_EXACT ? 0 : 12, 127);
    s->to = n * 4096;
#if !BV_EXACT
    if (slide && held && !s->glide_p) {
        if (vel > s->vel) s->vel = (uint8_t)vel;
        bg_glide_set(s, 1);
        return;
    }
    bg_glide_set(s, slide || s->glide_p != 0);
#else
    if (slide && held) {
        if (vel > s->vel) s->vel = (uint8_t)vel;
        bg_glide_set(s, 1);
        return;
    }
    bg_glide_set(s, 0);
#endif
    s->vel = (uint8_t)vel;
    s->lfo_trig = 1;
    /* Re-acquire or refresh comb slot on Core 0 before rendering if previously stolen or unavailable */
    if (fresh && (s->snd.fmach == FLT_CBM || s->snd.fmach == FLT_CBP))
        s->ch.cb = bg_comb_alloc(mem);
    {
        uint32_t seed = 0x5EEDu + s->age * 131u;
        s->age++;
        switch (s->snd.mach) {
        case ENG_FMT: ft_on(&s->m.ft, &s->mck.ft, fresh); break;
        case ENG_WAV: wt_on(&s->m.wt, &s->mck.wt, fresh, seed); break;
        default:      sw_on(&s->m.sw, fresh, seed); break;
        }
    }
    vc_on(&s->ch, &s->ck, fresh);
    s->sounding = 1;
}

SMALL void bg_bv_off(void *mem)
{
    bg_state_t *s = (bg_state_t *)mem;
    if (s->ch.gate) {
        if (s->snd.mach == ENG_FMT) ft_off(&s->m.ft);
        else if (s->snd.mach == ENG_WAV) wt_off(&s->m.wt, &s->mck.wt);
        vc_off(&s->ch, &s->ck);
    }
}

SMALL int bg_bv_done(const void *mem) { return !((const bg_state_t *)mem)->sounding; }

/* Bigorna LFO 1 step (only lfo[0] with LW_RND / dest 37 = F_FREQ is used by our 4 patches) */
#define BG_LFO_EVERY 4u
#define BG_LFO_K 664862u
#define BG_SEQ_16TH (FS * 15u * 10u)
__attribute__((noinline)) SMALL static void bg_lfo_step_cold(bg_state_t *s)
{
    const lfo_t *l = &s->snd.lfo[0];
    int32_t spd = (int32_t)l->spd - 64, dep = clampi((int32_t)l->dep - 64, -64, 64), o, fq = Q15;
    uint32_t mult = 1u << (l->mult % 12u), bpm10 = 1200u, inc, p0;
    int trig = s->lfo_trig;
    s->lfo_trig = 0;
    s->lfo_mod = 0;
    s->lfo_any = 0;
    if (!l->dest || l->dep == 64) return;
    {
        uint64_t i64 = (((uint64_t)bpm10 * (uint32_t)absi(spd) * mult * BG_LFO_K) >> 16) * BG_LFO_EVERY;
        inc = i64 > 0x7FFFFFFFu ? 0x7FFFFFFFu : (uint32_t)i64;
    }
    if (trig) {
        s->lfo_go = 0;
        if (l->mode != LM_FREE && l->mode != LM_HOLD) { s->lfo_p = (uint32_t)l->sph << 25; s->lfo_run = 0; s->lfo_stop = 0; }
    }
    p0 = s->lfo_p;
    if (!s->lfo_stop) {
        s->lfo_p += spd >= 0 ? inc : (uint32_t)-inc;
        s->lfo_run += inc;
    }
    if ((spd >= 0 ? s->lfo_p < p0 : s->lfo_p > p0) || trig) {
        s->lfo_rnd = s->lfo_rnd * 1664525u + 1013904223u;
        s->lfo_tgt = (int32_t)(s->lfo_rnd >> 16) - 32768;
    }
    s->lfo_live += l->sph >= 48u ? (s->lfo_tgt - s->lfo_live) >> (l->sph / 16u - 1u) : s->lfo_tgt - s->lfo_live;
    o = s->lfo_live;
    if (l->fade != 64) {
        uint32_t len = (uint32_t)absi((int32_t)l->fade - 64) * (BG_SEQ_16TH / CTL / BG_LFO_EVERY) / bpm10 + 1u;
        uint32_t g = s->lfo_go < len ? s->lfo_go : len;
        fq = (int32_t)(g * (uint32_t)Q15 / len);
        if (l->fade > 64) fq = Q15 - fq;
        if (s->lfo_go < 0xFFFFFFF0u) s->lfo_go++;
    }
    s->lfo_mod = (o * fq >> 15) * dep / 64;
    s->lfo_any = 1;
}

#if !BV_EXACT
/* Q23 ceiling matching Bigorna's ceiling() (knee at half-scale 16384<<8, linear tanh_q15 interpolation) */
AINL int32_t bg_ceiling23(int32_t x23)
{
    int32_t a = x23 < 0 ? -x23 : x23;
    if (a <= (16384 << 8)) return x23;
    {
        int32_t d = (a - (16384 << 8)) << 1;     /* Q23 -> index = d >> 16 (0..512), frac = d & 0xFFFF */
        uint32_t idx = (uint32_t)d >> 16;
        int32_t th23;
        if (idx >= 512u) th23 = (int32_t)TANH_Q15[512] << 8;
        else th23 = ((int32_t)TANH_Q15[idx] << 8) + (int32_t)(((int64_t)(TANH_Q15[idx + 1u] - TANH_Q15[idx]) * (int32_t)(d & 0xFFFF)) >> 8);
        a = (16384 << 8) + (th23 >> 1);
    }
    return x23 < 0 ? -a : a;
}
#endif

FAST void bg_bv_render(void *mem, f32 *out)
{
    bg_state_t *s = (bg_state_t *)mem;
    int32_t vb[CTL];
    uint32_t i;
    /* LFO timing matches Bigorna's lfo_block() every 4 blocks; F_FREQ update runs inline in RAM (zero Flash cook). */
    if (s->snd.lfo[0].dest) {
        s->lfo_ph = (uint8_t)((s->lfo_ph + 1u) % BG_LFO_EVERY);
        if (s->lfo_ph == 0u) bg_lfo_step_cold(s);
        else if (s->lfo_ph == BG_LFO_EVERY / 2u && s->lfo_any) {
            int32_t fv = clampi((int32_t)s->snd.flt[F_FREQ] + (int32_t)(((int64_t)s->lfo_mod * 127) >> 15), 0, 127);
            s->ck.f_v = fv;
            s->ck.f_oct = 152170 + fv * 6246;
            s->lfo_cooked = 1;
        }
    }
    if (!s->sounding) {
        for (i = 0; i < CTL; i++) out[i] = 0.0f;
        return;
    }
    if (s->at != s->to) {
        const int32_t d = s->to - s->at, st = s->step;
        s->at += d > 0 ? (d < st ? d : st) : (-d < st ? d : -st);
    }
    {
        const int32_t note16 = (s->at << 4) + (int32_t)(s->bend * 65536.0f);
        switch (s->snd.mach) {
        case ENG_FMT: ft_render(&s->m.ft, &s->mck.ft, note_inc(note16), note16, vb); break;
        case ENG_WAV: wt_render(&s->m.wt, &s->mck.wt, note16, vb); break;
        default:      sw_render(&s->m.sw, &s->mck.sw, note16, vb); break;
        }
#if BV_EXACT
        s->sounding = (uint8_t)vc_block(&s->ch, &s->ck, vb, note16, s->vel);
    }
    if (s->snd.mg[M_FOLD] | s->snd.mg[M_RING])
        bg_wreck_block(&s->rph, vb, s->snd.mg);
    {
        int32_t dc = s->dc;
        for (i = 0; i < CTL;) {
            REP4({
                int32_t xg = mulq12(vb[i], TRACK_GAIN);
                vb[i] = xg - lp8(&dc, xg, 47);
            })
        }
        s->dc = dc;
    }
    lim_block(&s->lim_env, &s->lim_g, vb);
    for (i = 0; i < CTL; i++) {
        int32_t x = mulq15(vb[i], 23170);
        int32_t y = ceiling(mulq12(x, 2048));
        out[i] = (f32)y * (1.0f / 32768.0f);
    }
#else
        /* Run voice chain up to vc_br, then AMP envelope + M_FOLD + DC + limiter + ceiling in Q23 integer:
         * 24-bit (-144 dB) tail floor with zero quantization hiss and zero per-sample soft-float on FM-1. */
        {
            vchain_t *v = &s->ch;
            const vck_t *c = &s->ck;
            int32_t a0 = v->ae.lv, a1, fl, e, de, g_vel, pk = 0, want, g0, dg, dc = s->dc;
            const f32 to_lift = s->vel >= 115 ? 1.0f / (27000.0f * 256.0f) : 1.0f / (32768.0f * 256.0f);
            const f32 dlift = (to_lift - s->lift) * (1.0f / (f32)CTL);
            f32 lift = s->lift;
            fl = env_step(&v->fe, &c->fe, v->gate);
            a1 = env_step(&v->ae, &c->ae, v->gate);
            if (c->srr_inc) vc_srr(v, c, vb);
            if (c->od_g && !c->od_post) vc_od(v, c, vb);
            vc_filter(v, c, vb, note16, fl);
            if (c->od_g && c->od_post) vc_od(v, c, vb);
            if (c->br_bits) vc_br(c, vb);
            s->sounding = (uint8_t)(v->ae.st != EV_DONE);
            g_vel = mulq15(c->vol, s->vel * 258);       /* Q15 */
            e = a0;                                      /* Q24 */
            de = (a1 - a0) / (int32_t)CTL;
            if (s->snd.mg[M_FOLD]) {
                const int32_t gf = 4096 + (int32_t)(s->snd.mg[M_FOLD] & 127u) * (4 * 4096) / 127;
                for (i = 0; i < CTL;) {
                    REP4({
                        int32_t ev, x23, xv;
                        uint32_t u;
                        e += de;
                        ev = (int32_t)(((int64_t)e * g_vel) >> 16);             /* Q23 */
                        x23 = (int32_t)(((int64_t)vb[i] * ev) >> 15);           /* Q23 */
                        xv = (int32_t)(((int64_t)x23 * gf) >> 12);
                        u = (uint32_t)(xv + (1 << 23)) & ((4u << 23) - 1u);
                        vb[i] = (int32_t)(u < (2u << 23) ? u : (4u << 23) - u) - (1 << 23);
                    })
                }
            } else {
                for (i = 0; i < CTL;) {
                    REP4({
                        int32_t ev;
                        e += de;
                        ev = (int32_t)(((int64_t)e * g_vel) >> 16);             /* Q23 */
                        vb[i] = (int32_t)(((int64_t)vb[i] * ev) >> 15);         /* Q23 */
                    })
                }
            }
            for (i = 0; i < CTL;) {
                REP4({
                    int32_t xg = vb[i] + (vb[i] >> 1);   /* TRACK_GAIN = 1.5 */
                    dc += (int32_t)(((int64_t)(xg - dc) * 47) >> 15);
                    vb[i] = xg - dc;
                    pk = maxi(pk, absi(vb[i]));
                })
            }
            s->dc = dc;
            if (pk > s->lim_env) s->lim_env = pk;
            else s->lim_env -= s->lim_env >> 8;
            {
                const int32_t lim23 = LIM << 8;
                want = s->lim_env > lim23 ? (int32_t)((uint32_t)LIM * 32768u / (uint32_t)(s->lim_env >> 8)) : Q15;
            }
            g0 = s->lim_g;
            if (want > g0 && g0 < Q15) want = g0 + ((want - g0) >> 3);
            dg = (want - g0) / (int32_t)CTL;
            s->lim_g = want;
            for (i = 0; i < CTL; i++) {
                int32_t x23, y23;
                g0 += dg;
                x23 = (int32_t)(((int64_t)vb[i] * g0) >> 15);
                x23 = (int32_t)(((int64_t)x23 * 23170) >> 16);                  /* * 23170 / 32768 * 2048 / 4096 */
                y23 = bg_ceiling23(x23);
                lift += dlift;
                out[i] = (f32)y23 * lift;
            }
            s->lift = to_lift;
        }
    }
#endif
}
