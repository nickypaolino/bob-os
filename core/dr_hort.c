/* Hortator's drum models (DEADACTIVE's drum fork of Leo Kuroshita's Felucca, GPL-3.0; its FM and TRX voices are measured
 * from a Machinedrum), as published: third_party/hortator. All fixed point. This file is the part of Hortator's core.h
 * and drum_core.c the models need: a track with its voices, the hit (drum_play) and the block (track_render). */
#include "drums.h"
#include "bass_voice.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
#undef CTRL
#define CTL 32
#define FS 44100
#define NDV 2
#define NMODELS 22
#define memset __builtin_memset
#define memcpy __builtin_memcpy
#define softclip hort_softclip               /* (mathx.h has a float one) */
#define FEL_EXT_SINE 1
#define FEL_EXT_SVFG 1
#define FEL_EXT_DECAYK 1
#define FEL_EXT_TANH 1
#define SINE bv_sine
#define SVF_G bv_svf_g
#define DECAY_K bv_decay_k
#define TANH_Q15 bv_tanh_p
#define HORT_HOT H1_HOT
#define inline inline __attribute__((always_inline))              /* (RAM code calls nothing in the flash) */
#include "../third_party/hortator/felucca_tables.h"
#include "../third_party/hortator/dsp.c"
static uint32_t pow2_q16(int32_t d16)            /* (eng_sample.c's) */
{
    uint32_t u = (uint32_t)(d16 + 192 * 16), oct = u / 192u;
    uint32_t r = PITCH_INC_1600[u % 192u] / (PITCH_INC_1600[0] >> 16);
    return oct >= 16u ? r << (oct - 16u) : r >> (16u - oct);
}
enum { P_E0 };
typedef struct { int32_t a1, a2, a3, k; } dsvf_t;
#include "../third_party/hortator/dm_state.h"
typedef struct {                                 /* (core.h dvoice_t, without its sample player) */
    uint8_t active, vel;
    uint32_t age, t, ph[3], inc[3];
    int32_t env[3];
    uint32_t k[3];
    dsvf_t c[2];
    int32_t f[4], x[4], rng, last;
    dm_state_t ms;
} dvoice_t;
typedef struct track {                           /* (core.h track_t: what the models read) */
    int16_t p[8];
    int8_t nt;
    uint8_t m;
    int32_t dtail;
    void *memb;
    dvoice_t v[NDV];
} track_t;
static uint32_t dblock, dvage;
#define section(x) unused
#include "../third_party/hortator/dm_dsp.c"
#undef section
#include "../third_party/hortator/phys_dsp.c"
#include "../third_party/hortator/dm_memb.c"
#include "../third_party/hortator/dm_fm.c"
#include "../third_party/hortator/dm_ktrx.c"
#include "../third_party/hortator/dm_sdtrx.c"
#include "../third_party/hortator/dm_xttrx.c"
#include "../third_party/hortator/dm_trxn.c"
#include "../third_party/hortator/dm_rstrx.c"
#include "../third_party/hortator/dm_trxm.c"
#include "../third_party/hortator/dm_b2trx.c"
#include "../third_party/hortator/dm_bdefm.c"
#include "../third_party/hortator/dm_efmn.c"
#include "../third_party/hortator/dm_efmm.c"
#undef inline

typedef struct {
    char name[6];                                /* Hortator's */
    uint8_t nv;                                  /* its voices */
    int8_t p[8];                                 /* a preset of his, all eight knobs */
    void (*trigger)(track_t *t, dvoice_t *v);
    void (*render)(track_t *t, dvoice_t *v, int32_t *out, uint32_t n);
} hmod_t;
static const hmod_t HM[] = {                     /* DrumAlgo.sub */
    {"BDEFM", 1, {-13, 68, 10, 32, 29, 5, 4, 24}, bdefm_trigger, bdefm_render},
    {"BDTRX", 1, {-4, 68, 35, 35, 14, 14, 35, 24}, ktrx_trigger, ktrx_render},
    {"B2TRX", 1, {-1, 74, 33, 22, 7, 4, 31, 6}, b2trx_trigger, b2trx_render},
    {"SDTRX", 1, {0, 7, 127, 0, 0, 64, 92, 0}, sdtrx_trigger, sdtrx_render},
    {"SDEFM", 1, {-9, 60, 14, 79, 0, 5, 127, 29}, sdefm_trigger, sdefm_render},
    {"CPTRX", 1, {10, 127, 56, 7, 43, 56, 0, 93}, cptrx_trigger, cptrx_render},
    {"CPEFM", 1, {24, 45, 91, 30, 75, 36, 127, 61}, cpefm_trigger, cpefm_render},
    {"RSTRX", 1, {-4, 0, 0, 0, 0, 0, 0, 0}, rstrx_trigger, rstrx_render},
    {"CHTRX", 2, {0, 8, 0, 0, 127, 0, 0, 0}, chtrx_trigger, trxm_render},
    {"OHTRX", 2, {0, 86, 76, 8, 127, 35, 0, 0}, ohtrx_trigger, trxm_render},
    {"HHEFM", 1, {-2, 52, 0, 0, 3, 12, 78, 26}, hhefm_trigger, hhefm_render},
    {"CYTRX", 2, {0, 35, 127, 93, 107, 127, 0, 0}, cytrx_trigger, trxm_render},
    {"CYEFM", 2, {-2, 93, 22, 107, 76, 88, 86, 0}, cyefm_trigger, cyefm_render},
    {"TMTRX", 1, {0, 48, 48, 102, 64, 0, 0, 0}, xttrx_trigger, xt_render},
    {"TMEFM", 1, {12, 85, 62, 36, 64, 4, 45, 51}, xtefm_trigger, bdefm_render},
    {"SKIN", 1, {0, 60, 64, 20, 40, 30, 24, 0}, memb_trigger, memb_render},
    {"CGTRX", 1, {11, 15, 30, 29, 105, 0, 0, 0}, xctrx_trigger, xt_render},
    {"CBEFM", 1, {-2, 61, 92, 56, 17, 112, 42, 0}, cbefm_trigger, cbefm_render},
    {"FM", 2, {0, 50, 60, 2, 40, 0, 0, 64}, fm_trigger, fm_render},
#define HM_NFIRST 19                             /* up to here: each voice's first preset; from here, others of his bank */
    {"CYTRX", 2, {0, 0, 0, 100, 35, 127, 63, 0}, cytrx_trigger, trxm_render},          /* THINCRSH */
    {"CYEFM", 2, {5, 81, 126, 119, 8, 40, 91, 0}, cyefm_trigger, cyefm_render},        /* SIZZRIDE */
    {"CBEFM", 1, {-11, 92, 0, 0, 126, 24, 127, 0}, cbefm_trigger, cbefm_render},       /* GONG */
    {"BDEFM", 1, {24, 49, 35, 44, 0, 0, 0, 127}, bdefm_trigger, bdefm_render},         /* NOISEZAP */
};
typedef struct {
    uint8_t nv;
    void (*render)(track_t *t, dvoice_t *v, int32_t *out, uint32_t n);
} hren_t;
/* Compact SRAM dispatch table for renh(): zero Flash .rodata reads on Core 2 (full HM[] stays in Flash) */
static const hren_t HM_REN[] H1_HOT = {
    {1, bdefm_render}, {1, ktrx_render}, {1, b2trx_render}, {1, sdtrx_render}, {1, sdefm_render},
    {1, cptrx_render}, {1, cpefm_render}, {1, rstrx_render}, {2, trxm_render}, {2, trxm_render},
    {1, hhefm_render}, {2, trxm_render}, {2, cyefm_render}, {1, xt_render}, {1, bdefm_render},
    {1, memb_render}, {1, xt_render}, {1, cbefm_render}, {2, fm_render},
    {2, trxm_render}, {2, cyefm_render}, {1, cbefm_render}, {1, bdefm_render},
};
_Static_assert(sizeof(HM_REN) / sizeof(HM_REN[0]) == sizeof(HM) / sizeof(HM[0]), "HM_REN matches HM");
/* the membrane's body lies over the second voice: SKIN has one */
_Static_assert(offsetof(track_t, v[1]) + sizeof(memb_body_t) <= DR_STATE_BYTES && sizeof(track_t) <= DR_STATE_BYTES, "Hortator state");

void dr_hort_block(void) { dblock++; }           /* (drum_block_begin) */
void dr_hort_init(void) { dblock = 0; dvage = 0; }

static f32 hith(void *vst, const DrumHit *h)
{
    track_t *t = (track_t *)vst;
    const hmod_t *m = &HM[h->a->sub];
    dvoice_t *v = &t->v[0];
    int k;
    if (h->fresh) t->memb = &t->v[1];
    for (k = 0; k < 8; k++) t->p[k] = m->p[k];
    for (k = 0; k < 4; k++)
        if (h->a->k[k].id < 8) t->p[h->a->k[k].id] = (int16_t)(h->p[k] + (h->p[k] < 0.0f ? -0.5f : 0.5f));
    t->nt = (int8_t)clamp((int32_t)(h->semi + (h->semi < 0.0f ? -0.5f : 0.5f)), -60, 67);
    /* (dv_alloc: a free voice, else the oldest, cut with its last sample as the declick tail) */
    for (k = 0; k < m->nv; k++) {
        if (!t->v[k].active) { v = &t->v[k]; break; }
        if (t->v[k].age < v->age) v = &t->v[k];
    }
    if (h->a->sub == 9u) {
        /* Tightly fade still-ringing sibling OHTRX voice (~2.3 ms tau -> silent in ~19 ms, zero stacked wash/peak) */
        dvoice_t *oth = (v == &t->v[0]) ? &t->v[1] : &t->v[0];
        if (oth->active) {
            oth->ms.tm.nh = 0u;
            oth->ms.tm.dt = 0u;
            if (oth->ms.tm.d < 42000000u) oth->ms.tm.d = 42000000u;
        }
    }
    if (v->active) t->dtail += v->last;
    memset(v, 0, sizeof *v);                     /* (dv_init) */
    v->active = 1;
    v->vel = (uint8_t)clamp((int32_t)(h->vel * 127.0f + 0.5f), 1, 127);
    v->age = ++dvage;
    v->rng = (int32_t)(dvage * 2654435761u) | 1;
    m->trigger(t, v);
    return 1.0f;
}
static H1_RAM_DSP int renh(void *vst, const DrumHit *h, f32 *out, int n)   /* (track_render) */
{
    track_t *t = (track_t *)vst;
    const hren_t *m = &HM_REN[h->sub];
    int32_t b[CTL];
    int i, k, on = 0;
    for (i = 0; i < n; i++) b[i] = 0;
    for (k = 0; k < m->nv; k++)
        if (t->v[k].active) { m->render(t, &t->v[k], b, (uint32_t)n); on = 1; }
    if (t->dtail) {
        int sh = (h->sub == 8u || h->sub == 9u) ? 2 : (h->sub == 16u) ? 5 : 4;
        for (i = 0; i < n && t->dtail; i++) {
            int32_t d = t->dtail >> sh;
            b[i] += t->dtail;
            t->dtail -= d ? d : (t->dtail > 0 ? 1 : -1);
        }
        on = 1;
    }
    for (i = 0; i < n; i++) out[i] = (f32)b[i] * (1.0f / 32768.0f);
    return on;
}
const DrumSrc dr_hort = {hith, renh, DR_STATE_BYTES};
