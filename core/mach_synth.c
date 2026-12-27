/* SPDX-License-Identifier: GPL-3.0-only
 * M9: SYNTH (Cold Flash Control, Presets & 1-Voice Renderers, -Os)
 * - 0..3   Stabs (SLOOP 3 TRIO, c49c4b9, 1v): MIN STAB, MIN7 STAB, RAVE STAB, DUB CHORD
 * - 4..6   E-Pianos (SLOOP 3 DIGITAL 4-op FM, 3v poly + tremolo): RHODES, DX RHODES, WURLI [hot .c1_text -O2]
 * - 7..9   Tonewheel Organs (SLOOP 3 WHEEL, 3v poly + rotary, CLICK=0): HOUSE ORGN, GOSPEL, REGGAE ORG [hot .c1_text -O2]
 * - 10..15 MACRO (Clipper eng_macro.c, 7bc15a9, 1v): MAC CHORD, MAC PAD, MAC SWARM, MAC ADDTV, MAC BELL, MAC SPEAK
 * - 16..19 SY CHIP (Mini-Tone eng_chip.c, 6803c6c, 1v): CHIP MAJ, CHIP MIN, CHIP RING, CHIP RESO */
#include "mach_synth_int.h"
#include "dsp.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wsign-compare"
#endif

#undef GB_HOT
#define GB_HOT SMALL
#if !SYN_EXACT
#define TRIO_NO_RINGSYNC 1
#define SYN_NO_SPREAD 1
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

/* Verbatim SLOOP 3 TRIO (1-voice stabs, Flash -Os) */
#define ED tr_ED
#define knee tr_knee
#define st tr_st
#define blep tr_blep
#include "../third_party/sloop3/engine/trio.c"
#undef blep
#undef ED
#undef knee
#undef st
#undef K
#undef TURN
#undef INV

/* Verbatim Clipper MACRO (7bc15a9) and Mini-Tone SY CHIP (6803c6c), Flash -Os, sharing bv_* tables */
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
#define MAC_HOT SMALL
#define MAC_RAM const
#define CHP_HOT SMALL
#define CHP_RAM const

SMALL static uint32_t syn_note_inc(f32 pitch)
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

SMALL static uint32_t chp_pitch_inc(uint32_t p)
{
#if SYN_EXACT
    uint32_t i = p + 64u, o = (i * 21846u) >> 22;
    return bv_poct_p[i - o * 192u] >> (10u - o);
#else
    return syn_note_inc((f32)p * (1.0f / 16.0f));
#endif
}

SMALL static uint32_t chp_hz_period(uint32_t hz)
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

const gb_pd gb_sp[SP_N] = {
    [SP_ATK] = {0, 127, 10}, [SP_DEC] = {0, 127, 70}, [SP_SUS] = {0, 127, 90}, [SP_REL] = {0, 127, 60},
    [SP_EFLT] = {-64, 63, 0}, [SP_EPIT] = {-64, 63, 0}, [SP_ESHP] = {-64, 63, 0},
    [SP_LRATE] = {0, 127, 60}, [SP_LPIT] = {-64, 63, 0}, [SP_LFLT] = {-64, 63, 0},
    [SP_LSHP] = {-64, 63, 0}, [SP_LAMP] = {0, 127, 0}, [SP_LPOL] = {0, 1, 0},
    [SP_DIST] = {0, 127, 0},
};

typedef struct {
    const char *name;
    uint8_t kind;
    uint8_t engine;
    int8_t e[8];
    uint8_t env[4];
    int8_t fenv;
    uint8_t dist, lamp, lrate, poly;
    uint8_t fcut, fres, fkey, fty;
    uint16_t gain;
    f32 cal;
} SynPre;

static const SynPre SPRE[SYNTH_NPRE] = {
    /* 0..3 Stabs (TRIO, 1-voice one-key chords) */
    {"MIN STAB",   SYNK_TRIO,  ENG_TRIO,  { 0, 3,  7,  6, 0, 82, 20, 64}, {0, 66,  26, 36}, 30,  0,  0, 60, 1, 127, 0, 127, 0, 2946, 1.12f},
    {"MIN7 STAB",  SYNK_TRIO,  ENG_TRIO,  { 3, 3, 10,  5, 0, 75, 15, 64}, {0, 66,  28, 40}, 20,  0,  0, 60, 1, 127, 0, 127, 0, 2743, 0.99f},
    {"RAVE STAB",  SYNK_TRIO,  ENG_TRIO,  { 0, 3,  7, 14, 0, 98, 30, 64}, {0, 66,  30, 34}, 40, 16,  0, 60, 1, 127, 0, 127, 0, 2175, 1.10f},
#if SYN_EXACT
    {"DUB CHORD",  SYNK_TRIO,  ENG_TRIO,  { 3, 3, 10,  6, 0, 68, 40, 64}, {0, 66,  22, 46}, 28,  0,  0, 60, 1, 127, 0, 127, 0, 2907, 0.62f},
#else
    {"DUB CHORD",  SYNK_DUB,   0,         {14, 38, 42, 48, 0, 0,  0,  0}, {0, 62,  28, 44},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 3.19f},
#endif
    /* 4..6 E-Pianos (DIGITAL 4-op FM, 3-voice poly; RHODES & WURLI include SLOOP's authentic tremolo) */
    {"RHODES",     SYNK_FM,    ENG_FM,    { 4, 1,  1, 14, 26, 35,  0,  0}, {0, 85,  35, 55},  0,  0, 26, 84, 3, 127, 0, 127, 0, 2012, 0.60f},
    {"DX RHODES",  SYNK_FM,    ENG_FM,    { 4, 1,  1, 14, 85, 45,  0,  0}, {0, 82,  40, 55},  0,  0,  0, 84, 3, 127, 0, 127, 0, 1777, 0.59f},
    {"WURLI",      SYNK_FM,    ENG_FM,    { 4, 1,  2,  3, 62, 35,  8,  0}, {0, 75,  30, 45},  0, 10, 16, 89, 3, 127, 0, 127, 0, 2676, 0.58f},
    /* 7..9 Tonewheel Organs (WHEEL, 2-voice poly for <86% FM-1 load; CLICK=0 at launch, full 0..100 on K2) */
#if SYN_EXACT
    {"HOUSE ORGN", SYNK_WHEEL, ENG_WHEEL, {13, 2,  0,  1,  1, 80, 22,  0}, {0, 60,  96, 22},  0,  0,  0, 60, 3, 127, 0, 127, 0,  521, 0.40f},
    {"GOSPEL",     SYNK_WHEEL, ENG_WHEEL, { 6, 0,  0,  0,  1, 60, 40,  2}, {0, 64, 127, 45},  0,  0,  0, 60, 3, 127, 0, 127, 0,  435, 0.46f},
    {"REGGAE ORG", SYNK_WHEEL, ENG_WHEEL, { 2, 0,  0,  0,  0, 60, 10,  0}, {0, 52,   0, 24},  0,  0,  0, 60, 3, 127, 0, 127, 0, 3630, 0.34f},
#else
    {"HOUSE ORGN", SYNK_WHEEL, ENG_WHEEL, {13, 2,  0,  1,  1,  0, 22,  0}, {0, 60,  96, 22},  0,  0,  0, 60, 2, 127, 0, 127, 0,  521, 0.85f},
    {"GOSPEL",     SYNK_WHEEL, ENG_WHEEL, { 6, 0,  0,  0,  1,  0, 40,  2}, {0, 64, 127, 45},  0,  0,  0, 60, 2, 127, 0, 127, 0,  435, 0.83f},
    {"REGGAE ORG", SYNK_WHEEL, ENG_WHEEL, { 2, 0,  0,  0,  0,  0, 10,  0}, {0, 60,  96, 28},  0,  0,  0, 60, 2, 127, 0, 127, 0,  520, 0.72f},
#endif
    /* 10..15 Clipper MACRO (eng_macro.c 7bc15a9, 1-voice) */
    {"MAC CHORD",  SYNK_MACRO, 0,         { 0, 50, 20, 20,100, 10, 60, 90}, {0, 90, 100, 40},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 1.91f},
    {"MAC PAD",    SYNK_MACRO, 0,         { 0, 64, 70, 30, 84, 10,  0,  0}, {80,100,120, 90},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 0.73f},
    {"MAC SWARM",  SYNK_MACRO, 0,         { 1, 70, 80,  0,110, 10,  0,  0}, {40,100,120, 80},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 0.55f},
    {"MAC ADDTV",  SYNK_MACRO, 0,         { 2, 30, 40, 64,127,  0, 60,  0}, {10, 90,110, 60},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 0.87f},
    {"MAC BELL",   SYNK_MACRO, 0,         { 2,100, 10,100,127,  0, 70,127}, {0, 110,  0,100},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 1.83f},
    {"MAC SPEAK",  SYNK_MACRO, 0,         { 3, 80, 64, 90,127,  0, 65,  0}, {5,  90,110, 40},  0,  0,  0, 60, 1, 127, 0, 127, 0, 1000, 1.26f},
    /* 16..19 Mini-Tone SY CHIP (eng_chip.c 6803c6c, 1-voice chord-arp) */
    {"CHIP MAJ",   SYNK_CHIP,  0,         { 0,  5, 15,127,  4,  7, 12,  0}, {0, 64, 127, 35},  0,  0,  0, 60, 1, 127,   0, 127, 0, 1000, 0.41f},
    {"CHIP MIN",   SYNK_CHIP,  0,         { 0, 12, 15,127,  3,  7, 12,  0}, {0, 64, 127, 40},  0,  0,  0, 60, 1, 127,   0, 127, 0, 1000, 0.47f},
    {"CHIP RING",  SYNK_CHIP,  0,         { 0,  7, 15,127,  0,  0,  0, 10}, {0, 64, 127, 40},  0,  0,  0, 60, 1, 127,   0, 127, 0, 1000, 0.26f},
    {"CHIP RESO",  SYNK_CHIP,  0,         { 0,  5, 15,127,  4,  7, 12,  0}, {0, 64, 127, 35}, 20,  0,  0, 60, 1,  55, 100, 127, 0, 1000, 0.33f},
};

#define SYN_P_FCUT 0xFEu
typedef struct { uint8_t par; char nm[7]; } SynK;
static const SynK SK_TRIO[4]     = {{SP_E5, "CUTOFF"}, {SP_E6, "RESO"},   {SP_EFLT, "ENVMOD"}, {SP_E3, "DETUNE"}};
static const SynK SK_DUB[4]      = {{0, "VOICE"},      {1, "WAVE"},       {2, "DETUNE"},       {3, "MORPH"}};
static const SynK SK_FM[4]       = {{SP_E4, "TONE"},   {SP_E5, "M.DEC"},  {SP_LAMP, "TREM"},   {SP_DIST, "DRIVE"}};
static const SynK SK_WHL[4]      = {{SP_E4, "PERC"},   {SP_E5, "CLICK"},  {SP_E6, "DRIVE"},    {SP_E7, "ROTOR"}};
static const SynK SK_MAC_CLPG[4] = {{1, "CHORD"},      {2, "INVERT"},     {3, "MORPH"},        {7, "LPG"}};
static const SynK SK_MAC_CPAD[4] = {{1, "CHORD"},      {2, "INVERT"},     {3, "MORPH"},        {4, "CUTOFF"}};
static const SynK SK_MAC_SWM[4]  = {{1, "SPREAD"},     {2, "DRIFT"},      {3, "MORPH"},        {4, "CUTOFF"}};
static const SynK SK_MAC_ADD[4]  = {{1, "HARM"},       {2, "WIDTH"},      {3, "ODD/EV"},       {7, "LPG"}};
static const SynK SK_MAC_SPK[4]  = {{1, "WORD"},       {2, "VOICE"},      {3, "SPEAK"},        {7, "LPG"}};
static const SynK SK_CHIP[4]     = {{1, "WAVE"},       {2, "SPEED"},      {3, "DECAY"},        {7, "DRIVE"}};
static const SynK SK_CHIP_R[4]   = {{1, "WAVE"},       {2, "SPEED"},      {3, "DECAY"},        {SYN_P_FCUT, "CUTOFF"}};
static const uint8_t SK_AMP[4]   = {SP_ATK, SP_DEC, SP_SUS, SP_REL};

static const char *const WHL_PERC_NM[7]  = {"OFF", "2ND", "3RD", "2SFT", "3SFT", "2SLW", "3SLW"};
static const char *const WHL_ROT_NM[3]   = {"OFF", "SLOW", "FAST"};
static const char *const MAC_CHRD_NM[11] = {"OCT", "5TH", "SUS4", "MIN", "MIN7", "MIN9", "M11", "6/9", "MAJ9", "MAJ7", "MAJ"};
static const char *const MAC_WORD_NM[8]  = {"AI", "AU", "OI", "UA", "WOW", "YEAH", "AEIO", "MAMA"};
static const char *const CHP_W_NM[21]    = {
    "SINE", "ASYM", "TRI", "SSAW", "SAW", "SQR", "NOIS",
    "ANM1", "ANM2", "ANM3", "ANM4", "ANM5", "PWM+", "PWM-",
    ".TRI", "+TRI", "TRI+", "TRI2", "TBL1", "TBL2", "TBL3",
};
static const char *const CHP_SPD_NM[28] = {
    "1/2", "1/4", "1/8", "1/16", "1/32", "1/64", "1/128",
    "10H", "15H", "20H", "25H", "30H", "35H", "40H", "50H", "60H", "70H", "80H", "100H", "120H", "150H", "200H", "300H",
    "S15", "S30", "S60", "S120", "S240",
};

static int syn_clamp(int algo) { return (uint32_t)algo < SYNTH_NPRE ? algo : 0; }
static const SynK *syn_kset(int algo)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    if (x->kind == SYNK_TRIO) return SK_TRIO;
    if (x->kind == SYNK_DUB) return SK_DUB;
    if (x->kind == SYNK_FM) return SK_FM;
    if (x->kind == SYNK_WHEEL) return SK_WHL;
    if (x->kind == SYNK_MACRO) {
        if (x->e[0] == 0) return x->e[7] ? SK_MAC_CLPG : SK_MAC_CPAD;
        if (x->e[0] == 1) return SK_MAC_SWM;
        if (x->e[0] == 2) return SK_MAC_ADD;
        return SK_MAC_SPK;
    }
    return x->fres > 0u ? SK_CHIP_R : SK_CHIP;
}
static int syn_kpar(int algo, int i) { return (i & 7) < 4 ? syn_kset(algo)[i & 3].par : SK_AMP[i & 3]; }
static const gb_pd *syn_kpd(int algo, int k)
{
    return k < 8 ? &gb_engines[SPRE[syn_clamp(algo)].engine]->ed[k] : &gb_sp[k];
}
static int syn_own(int algo, int k)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    if (k == SYN_P_FCUT) return x->fcut;
    if (k < 8) return x->e[k];
    if (k >= SP_ATK && k <= SP_REL) return x->env[k - SP_ATK];
    if (k == SP_EFLT) return x->fenv;
    if (k == SP_DIST) return x->dist;
    if (k == SP_LAMP) return x->lamp;
    if (k == SP_LRATE) return x->lrate;
    return gb_sp[k].def;
}
static float syn_round(float x) { return x < 0.0f ? x - 0.5f : x + 0.5f; }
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
static int syn_step_n(int algo, int k)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    k &= 3;
    if (x->kind == SYNK_WHEEL) return k == 0 ? 7 : k == 3 ? 3 : 0;
    if (x->kind == SYNK_MACRO) {
        if (x->e[0] == 0) return k == 0 ? 11 : k == 1 ? 5 : 0;
        if (x->e[0] == 3) return k == 0 ? 8 : 0;
        return 0;
    }
    if (x->kind == SYNK_CHIP) return k == 1 ? 28 : 0;
    return 0;
}
static int syn_def_of(int algo, int i)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    const int k = syn_kpar(algo, i);
    if (i < 4) {
        int sn = syn_step_n(algo, i);
        if (sn > 0) {
            int o = syn_own(algo, k);
            int idx = x->kind == SYNK_MACRO ? (o * sn) / 128 : o;
            return syn_enum_val(idx, sn);
        }
        if (x->kind == SYNK_CHIP && i == 0)
            return x->e[1] <= 20 ? x->e[1] : 21 + ((x->e[1] - 21) * 79 + 49) / 98;
    }
    if (x->kind == SYNK_DUB && i < 4)
        return iclamp(syn_own(algo, k), 0, 100);
    if (x->kind <= SYNK_WHEEL) {
        const gb_pd *d = syn_kpd(algo, k);
        int span = d->max - d->min;
        if (span <= 0) return 0;
        return ((syn_own(algo, k) - d->min) * 200 + span) / (2 * span);
    }
    return (syn_own(algo, k) * 200 + 127) / 254;
}
static int syn_kval(int algo, int i, f32 v)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    const int k = syn_kpar(algo, i), o = syn_own(algo, k);
    const f32 df = (f32)syn_def_of(algo, i) * 0.01f;
    int lo = 0, hi = 127;
    f32 off;
    if (i < 4) {
        int sn = syn_step_n(algo, i);
        if (sn > 0) {
            int idx = syn_enum_idx((int)(v * 100.0f + 0.5f), sn);
            if (x->kind == SYNK_MACRO) return (idx * 128 + 64) / sn;
            return idx;
        }
        if (x->kind == SYNK_CHIP && i == 0) {
            int iv = iclamp((int)(v * 100.0f + 0.5f), 0, 100);
            return iv <= 20 ? iv : 21 + ((iv - 21) * 98 + 39) / 79;
        }
        if (x->kind == SYNK_DUB)
            return iclamp((int)(v * 100.0f + 0.5f), 0, 100);
    }
    if (x->kind <= SYNK_WHEEL) {
        const gb_pd *d = syn_kpd(algo, k);
        lo = d->min;
        hi = d->max;
    }
    v = clampf(v, 0.0f, 1.0f);
    off = v - df;
    if (absf(off) < 0.0001f) return o;
    if (off < 0.0f) return df > 0.0f ? (int)syn_round((f32)lo + (f32)(o - lo) * (v / df)) : lo;
    return df < 1.0f ? (int)syn_round((f32)o + (f32)(hi - o) * (off / (1.0f - df))) : hi;
}

SMALL const char *syn_name(int algo) { return SPRE[syn_clamp(algo)].name; }
SMALL const char *syn_knob_name(int algo, int k) { return syn_kset(algo)[k & 3].nm; }
SMALL int syn_is_poly(int algo) { return SPRE[syn_clamp(algo)].poly > 1u; }
SMALL int syn_poly_cap(int algo) { return (int)SPRE[syn_clamp(algo)].poly; }
SMALL int syn_core0(int algo)
{
    uint8_t k = SPRE[syn_clamp(algo)].kind;
    return k != SYNK_FM && k != SYNK_WHEEL;
}
SMALL int syn_is_stepped(int algo, int k)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    k &= 3;
    if (syn_step_n(algo, k) > 0) return 1;
    if (x->kind == SYNK_CHIP && k == 0) return 1;
    return 0;
}
SMALL uint8_t syn_cost(int algo)
{
    const SynPre *x = &SPRE[syn_clamp(algo)];
    switch (x->kind) {
    case SYNK_TRIO:  return 6u;
    case SYNK_DUB:   return 5u;
    case SYNK_FM:    return 4u;
    case SYNK_WHEEL: return 9u;
    case SYNK_MACRO: return (x->e[0] == 1 || x->e[0] == 2) ? 8u : 5u;
    default:         return 4u;
    }
}
SMALL const char *syn_src_text(int algo, int k, int v)
{
    static char s[4][6];
    const SynPre *x = &SPRE[syn_clamp(algo)];
    k &= 3;
    if (x->kind == SYNK_WHEEL) {
        if (k == 0) return WHL_PERC_NM[syn_enum_idx(v, 7)];
        if (k == 3) return WHL_ROT_NM[syn_enum_idx(v, 3)];
        return "";
    }
    if (x->kind == SYNK_MACRO) {
        if (x->e[0] == 0 && k == 0) return MAC_CHRD_NM[syn_enum_idx(v, 11)];
        if (x->e[0] == 0 && k == 1) {
            s[k][0] = (char)('0' + syn_enum_idx(v, 5));
            s[k][1] = 0;
            return s[k];
        }
        if (x->e[0] == 3 && k == 0) return MAC_WORD_NM[syn_enum_idx(v, 8)];
        return "";
    }
    if (x->kind == SYNK_CHIP) {
        if (k == 0) {
            int w = syn_kval(algo, 0, (f32)v * 0.01f);
            if (w < 21) return CHP_W_NM[w];
            {
                int pct = w - 20;
                char *p = s[k];
                *p++ = 'P';
                if (pct >= 10) *p++ = (char)('0' + pct / 10);
                *p++ = (char)('0' + pct % 10);
                *p++ = '%';
                *p = 0;
                return s[k];
            }
        }
        if (k == 1) return CHP_SPD_NM[syn_enum_idx(v, 28)];
        return "";
    }
    if (x->kind == SYNK_TRIO && k == 2) {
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
    int sn = syn_step_n(algo, k);
    if (sn > 0) return syn_enum_val(syn_enum_idx(v, sn) + (d > 0) - (d < 0), sn);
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

static void syn_set_p(gb_patch *p, int k, int v)
{
    const gb_pd *d = k < 8 ? &gb_engines[p->engine]->ed[k] : &gb_sp[k];
    p->p[k] = gb_nv(v < d->min ? d->min : v > d->max ? d->max : v, d->min, d->max);
}
static float syn_seg_k(float n) { return n < 1.0f ? 0.0f : gb_exp2f(-6.6365f / n); }
static float syn_seg(const gb_patch *p, int k) { return gb_time_ms((float)gb_pv(p->p, k)) * (0.001f * GB_SR); }
static void syn_cook_env_u8(SynTrack *T, int a, int d, int s, int r)
{
    float na = gb_time_ms((float)a) * (0.001f * GB_SR);
    float nd = gb_time_ms((float)d) * (0.001f * GB_SR);
    float nr = gb_time_ms((float)r) * (0.001f * GB_SR);
    T->att_inc = na < 1.0f ? 1.0f : 1.0f / na;
    T->dec_k = syn_seg_k(nd);
    T->rel_k = syn_seg_k(nr);
    T->sus = (float)s * (1.0f / 128.0f);
}
static void syn_cook_env(SynTrack *T)
{
    syn_cook_env_u8(T, gb_pv(T->p.p, SP_ATK), gb_pv(T->p.p, SP_DEC), gb_pv(T->p.p, SP_SUS), gb_pv(T->p.p, SP_REL));
}

SMALL void syn_init(void)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)syn_trk;
    for (i = 0; i < sizeof(syn_trk); i++) p[i] = 0u;
    p = (uint8_t *)syn_v;
    for (i = 0; i < sizeof(syn_v); i++) p[i] = 0u;
    syn_dsp_init();
}

SMALL static void syn_trk_open(int t, int algo)
{
    SynTrack *T = &syn_trk[t & 7];
    const SynPre *x = &SPRE[syn_clamp(algo)];
    uint32_t i;
    uint8_t *raw = (uint8_t *)T;
    for (i = 0; i < sizeof(*T); i++) raw[i] = 0u;
    T->pre = (uint8_t)syn_clamp(algo);
    T->kind = x->kind;
    T->ok = 1u;
    T->cal = x->cal;
    T->beat_smp = (uint32_t)(GB_SR * 0.5f);
    for (i = 0; i < 8u; i++) T->k[i] = -1.0f;
    if (x->kind <= SYNK_WHEEL) {
        T->p.engine = x->engine;
        for (i = 0; i < SP_N; i++)
            if (i >= 8u || gb_engines[x->engine]->ed[i].max > gb_engines[x->engine]->ed[i].min)
                syn_set_p(&T->p, (int)i, syn_own(algo, (int)i));
#if SYN_EXACT
        T->p.gain = (float)x->gain * 0.001f;
#else
        T->p.gain = (float)x->gain * 0.001f;
#endif
        T->lamp_f = (f32)gb_pv(T->p.p, SP_LAMP) * (1.0f / 127.0f);
        T->dist_v = (uint8_t)gb_pv(T->p.p, SP_DIST);
        syn_cook_env(T);
        if (x->kind == SYNK_FM)
            syn_dsp_cache_fm(T);
        else if (x->kind == SYNK_WHEEL)
            syn_dsp_wheel_reset(t & 7, &T->p);
    } else {
        for (i = 0; i < 8u; i++) T->e[i] = x->e[i];
        for (i = 0; i < 4u; i++) T->env[i] = x->env[i];
        T->fenv = x->fenv;
        T->fcut = x->fcut;
        T->fres = x->fres;
        T->fkey = x->fkey;
        T->fty = x->fty;
        if (x->kind == SYNK_DUB)
            syn_cook_env_u8(T, T->env[0], T->env[1], T->env[2], T->env[3]);
    }
    T->blk_ok = 1u;
}

SMALL static void syn_turned(SynTrack *T, int t, int i, f32 v)
{
    const int algo = T->pre;
    const int k = syn_kpar(algo, i);
    int val = syn_kval(algo, i, v);
    T->k[i] = v;
    if (T->kind <= SYNK_WHEEL) {
        syn_set_p(&T->p, k, val);
        if (k >= SP_ATK && k <= SP_REL) syn_cook_env(T);
        else if (k == SP_LAMP) T->lamp_f = (f32)gb_pv(T->p.p, SP_LAMP) * (1.0f / 127.0f);
        else if (k == SP_DIST) T->dist_v = (uint8_t)gb_pv(T->p.p, SP_DIST);
        if (T->kind == SYNK_FM && k < 8) syn_dsp_cache_fm(T);
        else if (T->kind == SYNK_WHEEL && k < 8) syn_dsp_wheel_params(t & 7, &T->p);
    } else {
        if (k == SYN_P_FCUT) T->fcut = (uint8_t)iclamp(val, 0, 127);
        else if (k < 8) T->e[k] = (int16_t)val;
        else if (k >= SP_ATK && k <= SP_REL) {
            T->env[k - SP_ATK] = (uint8_t)iclamp(val, 0, 127);
            if (T->kind == SYNK_DUB)
                syn_cook_env_u8(T, T->env[0], T->env[1], T->env[2], T->env[3]);
        }
    }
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
        if (v != T->k[i]) syn_turned(T, t, i, v);
    }
}

static uint32_t syn_mix32(uint32_t h) { h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16; return h; }

SMALL void syn_on(int slot, int t, int algo, int note, int vel, int others)
{
    SynVoice *sv;
    SynTrack *T;
    int fresh;
    uint32_t i;
    if ((uint32_t)slot >= NVOICE) return;
    t &= 7;
    algo = syn_clamp(algo);
    T = &syn_trk[t];
    if (!T->ok || T->pre != (uint8_t)algo) syn_trk_open(t, algo);
    sv = &syn_v[slot];
    if (T->kind <= SYNK_WHEEL) {
        gb_voice *v = &sv->u.v;
        fresh = !sv->active || sv->trk != (uint8_t)t || sv->pre != (uint8_t)algo || v->state == V_FREE;
        if (fresh) {
            uint8_t *raw = (uint8_t *)sv;
            for (i = 0; i < sizeof(*sv); i++) raw[i] = 0u;
            v->seed = syn_mix32(((uint32_t)T->age + 1u) * 0x9E3779B9u ^ (uint32_t)note * 0x85EBCA6Bu) | 1u;
        }
        sv->trk = (uint8_t)t;
        sv->pre = (uint8_t)algo;
        sv->kind = T->kind;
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
#if SYN_EXACT
        v->pan_l = 0.70710678f * T->p.gain;
#else
        v->pan_l = T->p.gain;
#endif
        sv->last_pitch = -1.0e9f;
        sv->last_dt = 0.0f;
        sv->att = fresh || T->att_inc < 1.0f / 64.0f ? T->att_inc : 1.0f / 64.0f;
        T->age++;
        if (T->kind == SYNK_TRIO) trio_start(v, &T->p, fresh);
        else syn_dsp_poly_start(sv, T, fresh);
    } else if (T->kind == SYNK_DUB) {
        static const int8_t DUB_M7[8][4] = {
            { 0, 3,  7, 10}, { 3, 7, 10, 12}, { 7, 10, 12, 15}, {10, 12, 15, 19},
            {-5, 0,  3, 10}, {-2, 3,  7, 12}, { 0,  7, 10, 15}, { 0,  3, 10, 19}
        };
        SynDubV *dv = &sv->u.dv;
        int inv = iclamp((T->e[0] * 8) / 101, 0, 7);
        fresh = !sv->active || sv->trk != (uint8_t)t || sv->pre != (uint8_t)algo || dv->stage == 0u;
        if (fresh) {
            uint8_t *raw = (uint8_t *)sv;
            for (i = 0; i < sizeof(*sv); i++) raw[i] = 0u;
            for (i = 0; i < 4u; i++) dv->ph[i] = (f32)i * 0.23f;
        }
        sv->trk = (uint8_t)t;
        sv->pre = (uint8_t)algo;
        sv->kind = T->kind;
        sv->active = 1u;
        for (i = 0; i < 4u; i++) dv->semi[i] = (f32)DUB_M7[inv][i];
        dv->stab_e = 1.0f;
        dv->inv0 = (f32)inv * (1.0f / 7.0f);
        dv->vel = (f32)iclamp(vel, 1, 127) * (1.0f / 127.0f);
        dv->att = fresh || T->att_inc < 1.0f / 64.0f ? T->att_inc : 1.0f / 64.0f;
        dv->stage = 1u;
        T->age++;
    } else {
        SynFelV *fv = &sv->u.fv;
        fresh = !sv->active || sv->trk != (uint8_t)t || sv->pre != (uint8_t)algo || fv->stage == 0u;
        if (fresh) {
            uint8_t *raw = (uint8_t *)sv;
            for (i = 0; i < sizeof(*sv); i++) raw[i] = 0u;
        }
        sv->trk = (uint8_t)t;
        sv->pre = (uint8_t)algo;
        sv->kind = T->kind;
        sv->active = 1u;
        fv->vel = (uint8_t)iclamp(vel, 1, 127);
        fv->stage = 1u;
        if (fresh) fv->env = fv->env_out = 0;
        T->age++;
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
}

SMALL void syn_off(int slot)
{
    SynVoice *sv;
    if ((uint32_t)slot >= NVOICE) return;
    sv = &syn_v[slot];
    if (!sv->active) return;
    if (sv->kind <= SYNK_WHEEL) {
        if (sv->u.v.state == V_ON) {
            sv->u.v.state = V_REL;
            sv->u.v.eg = EG_REL;
        }
    } else if (sv->kind == SYNK_DUB) {
        if (sv->u.dv.stage != 0u) sv->u.dv.stage = 3u;
    } else if (sv->u.fv.stage != 0u) {
        sv->u.fv.stage = 3u;
    }
}

SMALL void syn_leave(int slot)
{
    if ((uint32_t)slot >= NVOICE) return;
    syn_v[slot].active = 0u;
    if (syn_v[slot].kind <= SYNK_WHEEL) syn_v[slot].u.v.state = V_FREE;
    else if (syn_v[slot].kind == SYNK_DUB) syn_v[slot].u.dv.stage = 0u;
    else syn_v[slot].u.fv.stage = 0u;
}

SMALL f32 syn_level(int slot)
{
    const SynVoice *sv;
    if ((uint32_t)slot >= NVOICE) return 0.0f;
    sv = &syn_v[slot];
    if (!sv->active) return 0.0f;
    if (sv->kind <= SYNK_WHEEL) return sv->u.v.env;
    if (sv->kind == SYNK_DUB) return sv->u.dv.env;
    return (f32)sv->u.fv.env_out * (1.0f / 32768.0f);
}

SMALL void syn_block(uint8_t active_trk_mask, f32 bpm)
{
    int t;
    uint32_t bsmp;
    if (bpm < 40.0f) bpm = 40.0f;
#if SYN_EXACT
    bsmp = (uint32_t)(44100.0f * 60.0f / bpm + 0.5f);
#else
    bsmp = (uint32_t)(GB_SR * 60.0f / bpm + 0.5f);
#endif
    for (t = 0; t < NTRK; t++) {
        SynTrack *T = &syn_trk[t];
        if (!((active_trk_mask >> t) & 1u) || !T->ok) continue;
        T->beat_smp = bsmp;
        if (T->kind == SYNK_MACRO) {
            T->mac_t++;
            continue;
        }
        if (T->kind == SYNK_CHIP || T->kind == SYNK_DUB) continue;
#if SYN_EXACT
        if ((T->tick & 1u) == 0u || !T->blk_ok) {
            if (gb_pv(T->p.p, SP_LAMP) != 0) {
                int lrate = gb_pv(T->p.p, SP_LRATE);
                float turns = gb_lfo_hz((float)lrate) * (float)GB_BLOCK * GB_ISR;
                T->lfo_ph += (uint32_t)(turns * 4294967296.0f);
                T->lfo = gb_sin_turn((float)T->lfo_ph * (1.0f / 4294967296.0f));
            }
            if (T->kind == SYNK_WHEEL)
                syn_dsp_wheel_block(t, &T->p);
            T->blk_ok = 1u;
        }
        T->tick ^= 1u;
#else
        if (T->lamp_f > 0.0f) {
            int lrate = gb_pv(T->p.p, SP_LRATE);
            float turns = gb_lfo_hz((float)lrate) * (float)GB_BLOCK * GB_ISR;
            T->lfo_ph += (uint32_t)(turns * 4294967296.0f);
            T->lfo = (f32)bv_sine[T->lfo_ph >> 22] * (1.0f / 32767.0f);
        }
        if (T->kind == SYNK_WHEEL)
            H1_FAR(syn_dsp_wheel_rotor)(t);
        T->blk_ok = 1u;
#endif
    }
}

/* ---- Cold Flash (-Os) 1-voice renderers: TRIO stabs, Clipper MACRO, Mini-Tone SY CHIP -- */
SMALL static void syn_render_trio_blk(SynVoice *sv, const SynTrack *T, float *vb)
{
    gb_voice *v = &sv->u.v;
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
    H1_FAR(syn_env_run)(v, T, sv->att, eb);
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
    trio_render(v, p, &m, vb);
#if SYN_EXACT
    {
        float g = v->vel * v->pan_l;
        for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
    }
    {
        int dv = gb_pv(q, SP_DIST);
        if (dv) H1_FAR(syn_dist)(vb, dv, &sv->dist_st);
    }
#else
    {
        float g = v->vel * v->pan_l;
        if (T->dist_v) {
            for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
            H1_FAR(syn_dist)(vb, (int)T->dist_v, &sv->dist_st);
            for (n = 0; n < GB_BLOCK; n++) vb[n] *= T->cal;
        } else {
            g *= T->cal;
            for (n = 0; n < GB_BLOCK; n++) vb[n] *= eb[n] * g;
        }
    }
#endif
    if (v->eg == EG_IDLE) v->state = V_FREE;
}

#if !SYN_EXACT
/* Restored bobOS V08 4-note paraphonic DUB CHORD engine (from 0e2f774~1:core/mach_dub.c) */
SMALL static void syn_render_dub(SynVoice *sv, const SynTrack *T, f32 pitch, int gate, f32 *out)
{
    SynDubV *dv = &sv->u.dv;
    f32 isr = GB_ISR;
    f32 base_p = pitch + T->bend;
    f32 k0 = (f32)T->e[0] * 0.01f, wave_k = clampf((f32)T->e[1] * 0.01f, 0.0f, 1.0f);
    f32 det_k = (f32)T->e[2] * 0.01f, morph_k = (f32)T->e[3] * 0.01f;
    f32 voice_shift = (k0 - dv->inv0) * 12.0f;
    f32 d_sp = det_k * 0.48f + absf(voice_shift) * 0.02f;
    f32 dt0 = clampf(mtof(base_p + dv->semi[0] - d_sp * 0.85f) * isr, 0.0001f, 0.44f);
    f32 dt1 = clampf(mtof(base_p + dv->semi[1] + d_sp * 0.45f) * isr, 0.0001f, 0.44f);
    f32 dt2 = clampf(mtof(base_p + dv->semi[2] - d_sp * 0.40f) * isr, 0.0001f, 0.44f);
    f32 dt3 = clampf(mtof(base_p + dv->semi[3] + d_sp * 1.00f) * isr, 0.0001f, 0.44f);
    f32 stab_e = dv->stab_e;
    const f32 denv = 0.99985834f;                /* exp2(-1.442695 / (44117.65 * 0.16)) */
    f32 fc = clampf(340.0f * exp2fx(morph_k * 4.4f + stab_e * 2.5f), 140.0f, 12500.0f);
    f32 q = 0.82f + morph_k * 2.6f;
    f32 g_tgt = tanfx(H1_PI * clampf(fc * isr, 0.0005f, 0.42f));
    f32 k_svf = 1.0f / q;
    f32 g0 = dv->g_prev > 0.0f ? dv->g_prev : g_tgt;
    f32 a1_0 = 1.0f / (1.0f + g0 * (g0 + k_svf));
    f32 a2_0 = g0 * a1_0, a3_0 = g0 * a2_0;
    f32 a1_1 = 1.0f / (1.0f + g_tgt * (g_tgt + k_svf));
    f32 a2_1 = g_tgt * a1_1, a3_1 = g_tgt * a2_1;
    f32 da1 = (a1_1 - a1_0) * (1.0f / (f32)CTRL);
    f32 da2 = (a2_1 - a2_0) * (1.0f / (f32)CTRL);
    f32 da3 = (a3_1 - a3_0) * (1.0f / (f32)CTRL);
    f32 bp_mix = clampf((morph_k - 0.36f) * 1.56f, 0.0f, 1.0f);
    f32 hpf_k = H1_TAU * 180.0f * isr;
    f32 p0 = dv->ph[0], p1 = dv->ph[1], p2 = dv->ph[2], p3 = dv->ph[3];
    f32 st0[2] = {dv->st[0], dv->st[1]};
    f32 hpf_s = dv->hpf_s, env = dv->env;
    f32 gain = dv->vel * T->cal;
    Svf f;
    int i;

    if (!gate && dv->stage != 0u && dv->stage != 3u) dv->stage = 3u;
    else if (gate && dv->stage == 3u) dv->stage = 2u;

    f.g = g0; f.k = k_svf; f.a1 = a1_0; f.a2 = a2_0; f.a3 = a3_0;
    for (i = 0; i < CTRL; i++) {
        f32 o0, o1, o2, o3, x, lp, bp, y;
        if (dv->stage == 1u) {
            env += dv->att;
            if (env >= 1.0f) { env = 1.0f; dv->stage = 2u; }
        } else if (dv->stage == 2u) {
            env = T->sus + (env - T->sus) * T->dec_k;
            if (T->sus <= 0.0f && env < 1.0e-5f) { env = 0.0f; dv->stage = 0u; }
        } else if (dv->stage == 3u) {
            env *= T->rel_k;
            if (env < (1.0f / 4096.0f)) { env = 0.0f; dv->stage = 0u; }
        } else {
            env = 0.0f;
        }
        p0 += dt0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += dt1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += dt2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += dt3; if (p3 >= 1.0f) p3 -= 1.0f;
        if (wave_k < 0.06f) {
            o0 = saw_bl(p0, dt0); o1 = saw_bl(p1, dt1); o2 = saw_bl(p2, dt2); o3 = saw_bl(p3, dt3);
        } else if (wave_k > 0.94f) {
            f32 idx = 0.16f + 0.24f * stab_e;
            o0 = tsin(p0 + idx * tsin(p0 * 2.0f)); o1 = tsin(p1 + idx * tsin(p1 * 2.0f));
            o2 = tsin(p2 + idx * tsin(p2 * 2.0f)); o3 = tsin(p3 + idx * tsin(p3 * 2.0f));
        } else {
            f32 sw = 1.0f - wave_k, idx = 0.14f + 0.22f * stab_e;
            o0 = saw_bl(p0, dt0) * sw + tsin(p0 + idx * tsin(p0 * 2.0f)) * wave_k;
            o1 = saw_bl(p1, dt1) * sw + tsin(p1 + idx * tsin(p1 * 2.0f)) * wave_k;
            o2 = saw_bl(p2, dt2) * sw + tsin(p2 + idx * tsin(p2 * 2.0f)) * wave_k;
            o3 = saw_bl(p3, dt3) * sw + tsin(p3 + idx * tsin(p3 * 2.0f)) * wave_k;
        }
        x = (o0 * 0.92f + o1 * 0.96f + o2 * 1.00f + o3 * 1.06f) * 0.27f;
        hpf_s += (x - hpf_s) * hpf_k;
        x -= hpf_s;
        f.a1 += da1; f.a2 += da2; f.a3 += da3;
        SVF_TICK(f, st0, x, lp, bp);
        y = lp * (1.0f - bp_mix * 0.80f) + bp * (bp_mix * 1.25f);
        out[i] = tanh_fast(y * 1.05f) * env * gain;
        stab_e *= denv;
    }
    if (absf(st0[0]) < 1.0e-7f) st0[0] = 0.0f;
    if (absf(st0[1]) < 1.0e-7f) st0[1] = 0.0f;
    if (absf(hpf_s) < 1.0e-7f) hpf_s = 0.0f;
    if (stab_e < 1.0e-5f) stab_e = 0.0f;
    dv->ph[0] = p0; dv->ph[1] = p1; dv->ph[2] = p2; dv->ph[3] = p3;
    dv->st[0] = st0[0]; dv->st[1] = st0[1];
    dv->stab_e = stab_e; dv->g_prev = g_tgt; dv->hpf_s = hpf_s; dv->env = env;
}
#endif

SMALL static void syn_render_fel(SynVoice *sv, const SynTrack *T, f32 pitch, int gate, f32 *out)
{
    SynFelV *fv = &sv->u.fv;
    int32_t ibuf[CTRL];
    int32_t amp0, amp1, envq15, cmod;
    f32 scale;
    int i, k;

    if (!gate && fv->stage != 0u && fv->stage != 3u)
        fv->stage = 3u;
    else if (gate && fv->stage == 3u)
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
        uint32_t inc = syn_note_inc(pitch + T->bend);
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
        scale = T->cal * (1.0f / (32768.0f * 4.0f));
    } else {
        chp_voice_t cv;
        int32_t pitch16 = (int32_t)((pitch + T->bend) * 16.0f + 0.5f);
        for (k = 0; k < 3; k++) cv.ph[k] = fv->ph[k];
        for (k = 0; k < 8; k++) cv.s[k] = fv->s[k];
        amp1 = chp_amp(&cv, T->e[3], amp1);
        cmod = ((int32_t)T->fenv * envq15) >> 7;
        chp_render_block(&cv, T->e, (int32_t)T->fcut, (int32_t)T->fres, (int32_t)T->fkey,
                         (uint32_t)T->fty, T->beat_smp, pitch16, cmod, amp0, amp1, ibuf, CTRL);
        for (k = 0; k < 3; k++) fv->ph[k] = cv.ph[k];
        for (k = 0; k < 8; k++) fv->s[k] = cv.s[k];
        fv->env_out = amp1;
        scale = T->cal * (1.0f / 32768.0f);
    }

    for (i = 0; i < CTRL; i++) out[i] = (f32)ibuf[i] * scale;
}

SMALL void syn_render_cold(Voice *v, int slot, f32 *out, int n)
{
    SynVoice *sv = &syn_v[slot];
    const SynTrack *T = &syn_trk[sv->trk];
#if SYN_EXACT
    int i;
#endif
    if (sv->kind == SYNK_TRIO) {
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
            syn_render_trio_blk(sv, T, tmp);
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
        syn_render_trio_blk(sv, T, out);
        sv->last_out = out[n - 1];
        if (sv->u.v.state == V_FREE) {
            sv->active = 0u;
            syn_voice_end(v);
        }
#endif
#if !SYN_EXACT
    } else if (sv->kind == SYNK_DUB) {
        syn_render_dub(sv, T, v->pitch, v->gate, out);
        sv->last_out = out[n - 1];
        if (sv->u.dv.stage == 0u) {
            sv->active = 0u;
            syn_voice_end(v);
        }
#endif
    } else {
        syn_render_fel(sv, T, v->pitch, v->gate, out);
        sv->last_out = out[n - 1];
        if (sv->u.fv.stage == 0u) {
            sv->active = 0u;
            syn_voice_end(v);
        }
    }
}

static void syn_blk_cb(const Blk *b) { (void)b; }
static void syn_note_cb(Voice *v, const Blk *b) { (void)v; (void)b; }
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
