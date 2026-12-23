/* LOAF BREAKER's kick (FLEXOR, MPL-2.0; from CHOPPAH), as published: third_party/loaf. The voice, its presets and its
 * SYNTH settings are LOAF's; this file gives each track a voice of its own (kick.c has one) and hits it. */
#include "drums.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wcast-qual"
#endif
#define BRK_ENGINE 1
#include "../third_party/loaf/dsp/brk_math.c"
#undef BRK_ENGINE
#include "../third_party/loaf/dsp/kick.c"

#define RUM_N 4096u                              /* the rumble's line, samples (LOAF's length at TIME 0 .. +50) */
static int16_t rum_line[RUM_N] H1_POOL;
static void *rum_own;                            /* one line: the last RUMBLE hit has it */

typedef struct { kv_t v; kc_t c; float gk; } stk_t;
_Static_assert(sizeof(stk_t) <= DR_STATE_BYTES, "LOAF kick state");

/* DrumAlgo.sub: LOAF's preset, its SYNTH settings with it, the glide (ms) */
static const struct { uint8_t pre; int8_t syn[KS_N]; uint8_t glide; } KM[] = {
    {0, {0}, 0},                                 /* 909 */
    {1, {0}, 0},                                 /* TECHNO */
    {3, {0}, 0},                                 /* ROTTERDAM */
    {6, {[KS_DROP] = 20}, 0},                    /* TERROR (its DROP, as LOAF's app sets it) */
    {1, {[KS_RUMBLE] = 35, [KS_RTIME] = 20}, 0}, /* RUMBLE */
    {1, {0}, 120},                               /* SLIDE */
};
/* knob ids: layer * 4 + 0 level 1 pitch 2 decay 3 tone (0..1000); 16 INTENSITY; 17 TERROR 0..100; 20 + KS_* -50..50;
 * 30 GLIDE ms */
void dr_loafk_init(void)
{
    uint32_t i;
    for (i = 0; i < RUM_N; i++) rum_line[i] = 0;
    rum_own = 0;
    kick_init();
    kick_rumble_buf(rum_line, RUM_N);
}
static f32 hitk(void *vst, const DrumHit *h)
{
    stk_t *s = (stk_t *)vst;
    kick_t k;
    int8_t syn[KS_N];
    float glide = (float)KM[h->a->sub].glide;
    static const kick_lab_t lab;
    int i;
    kick_preset(&k, KM[h->a->sub].pre);
    k.volume = 0.8f;                             /* (kick_defaults) */
    for (i = 0; i < KS_N; i++) syn[i] = KM[h->a->sub].syn[i];
    for (i = 0; i < 4; i++) {
        int id = h->a->k[i].id;
        float p = h->p[i];
        if (h->at_def >> i & 1) continue;
        if (id < 16) {
            kick_layer_t *l = &k.l[id >> 2];
            p *= 0.001f;
            if ((id & 3) == 0) l->level = p; else if ((id & 3) == 1) l->pitch = p; else if ((id & 3) == 2) l->decay = p; else l->tone = p;
        } else if (id == 16) k.intensity = p * 0.001f;
        else if (id == 17) KICK_TERROR(&k) = (uint8_t)(p + 0.5f);
        else if (id >= 20 && id < 20 + KS_N) syn[id - 20] = (int8_t)(p + (p < 0.0f ? -0.5f : 0.5f));
        else if (id == 30) glide = p;
    }
    if (h->fresh) s->v = kv;                     /* (a voice as kick_init leaves it) */
    if (syn[KS_RUMBLE] > 0 && rum_own != vst) {
        if (rum_own) ((stk_t *)rum_own)->c.rum = 0.0f;
        for (i = 0; i < (int)RUM_N; i++) rum_line[i] = 0;
        s->v.rpos = 0u;
        rum_own = vst;
    }
    kc_make(&k, &s->c, syn, &lab, p_spb);
    s->gk = glide > 0.5f ? 1.0f / (glide * 0.001f * (float)BRK_SR) : 1.0f;   /* (kick_render) */
    kv_hit(&s->v);
    s->v.pm_t = h->semi == 0.0f ? 1.0f : brk_exp2f_c(h->semi * (1.0f / 12.0f));
    if (s->gk >= 1.0f) s->v.pm = s->v.pm_t;
    return dr_velgain(h->vel);
}
static int renk(void *vst, const DrumHit *h, f32 *out, int n)
{
    stk_t *s = (stk_t *)vst;
    kv_t *v = &s->v;
    int i;
    (void)h;
    if (v->env[KL_SUB] < 3e-5f && v->env[KL_PUNCH] < 3e-5f && v->env[KL_GRIT] < 3e-5f && v->env[KL_CLICK] < 3e-5f &&
        brk_absf(v->declick) < 1e-5f && (v->rlvl < 1e-4f || s->c.rum <= 0.0f)) {   /* (kick_render: gone quiet) */
        for (i = 0; i < n; i++) out[i] = 0.0f;
        v->last = 0.0f;
        return 0;
    }
    if (s->gk >= 1.0f) kv_run_ram(v, &s->c, out, (uint32_t)n);
    else for (i = 0; i < n; i++) {               /* (GLIDE: slid to from the last note) */
        v->pm += (v->pm_t - v->pm) * s->gk;
        kv_run_ram(v, &s->c, out + i, 1u);
    }
    return 1;
}
void dr_loafk_drop(const void *st) { if (rum_own == st) rum_own = 0; }   /* the track's state is about to be another drum's */
const DrumSrc dr_loafk = {hitk, renk, sizeof(stk_t)};
