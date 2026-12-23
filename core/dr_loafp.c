/* LOAF BREAKER's snares and clap (FLEXOR, MPL-2.0; from CHOPPAH), as published: third_party/loaf. The voices, presets
 * and LABs are LOAF's; this file gives each track a voice of its own. The noise and the room are statics of perc.c: these
 * drums stay on core 0 (DRF_CORE0), each track keeps its own noise, the room goes with the last drum that uses it. */
#include "drums.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wcast-align"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wcast-qual"
#endif
#include "../third_party/loaf/dsp/perc.c"
#undef pp
#include "../third_party/loaf/dsp/adpcm.c"          /* (perc.c's sample voice names it; not used here) */

typedef struct { pv_t v; pc_t c; uint32_t rng; uint8_t k, hit; } stp_t;
_Static_assert(sizeof(stp_t) <= DR_STATE_BYTES, "LOAF drum state");
static void *rm_own;

/* DrumAlgo.sub: the voice, LOAF's preset, its extras (PX_*) and its LAB (SNL_*) */
static const struct { uint8_t v, pre, x[PX_N], l[PL_N]; } PM[] = {
    {PV_SNARE, 3, {0}, {0}},                     /* GABBER */
    {PV_SNARE, 0, {0}, {[SNL_CLAP] = 70, [SNL_CTUNE] = 40, [SNL_CSPRD] = 50, [SNL_CDEC] = 40}},   /* snare + clap */
    {PV_SNARE, 2, {[PX_ROOM] = 70}, {[SNL_GATE] = 40, [SNL_HOLD] = 60}},                          /* gated 80s */
    {PV_CLAP, 3, {0}, {0}},                      /* BIG */
    {PV_CLAP, 1, {0}, {0}},                      /* 909 */
};
/* knob ids: 0 level 1 tune 2 decay 3 tone 4 snap 5 drive (0..1000); 10 + PX_*; 20 + SNL_* / CPL_* */
void dr_loafp_init(void) { perc_init(); rng = 0x2545F491u; rm_own = 0; }
static void room_clear(void)
{
    uint32_t i, k;
    for (k = 0; k < RM_C; k++) { for (i = 0; i < 751u; i++) rm_c[k][i] = 0; rm_cp[k] = 0; rm_f[k] = 0.0f; }
    for (k = 0; k < 2u; k++) { for (i = 0; i < 225u; i++) rm_a[k][i] = 0; rm_ap[k] = 0; }
    rm_g = 0.0f; rm_open = 0;
}
static f32 hitp(void *vst, const DrumHit *h)
{
    stp_t *s = (stp_t *)vst;
    perc_voice_t p;
    uint8_t x[PX_N], l[PL_N];
    uint32_t i, k = PM[h->a->sub].v;
    perc_preset(&p, k, PM[h->a->sub].pre);
    for (i = 0; i < PX_N; i++) x[i] = PM[h->a->sub].x[i];
    for (i = 0; i < PL_N; i++) l[i] = PM[h->a->sub].l[i];
    for (i = 0; i < 4; i++) {
        uint32_t id = h->a->k[i].id;
        float q = h->p[i];
        if (h->at_def >> i & 1) continue;
        if (id < 6) *(id == 0 ? &p.level : id == 1 ? &p.tune : id == 2 ? &p.decay : id == 3 ? &p.tone : id == 4 ? &p.snap : &p.drive) = q * 0.001f;
        else if (id >= 10 && id < 10 + PX_N) x[id - 10] = (uint8_t)(q + 0.5f);
        else if (id >= 20 && id < 20 + PL_N) l[id - 20] = (uint8_t)(int8_t)(q + (q < 0.0f ? -0.5f : 0.5f));
    }
    if (h->semi != 0.0f)                         /* the note, on TUNE's own scale */
        p.tune += h->semi * (1.0f / 12.0f) / brk_log2f_c(perc_tune_hz(k, 1.0f) / perc_tune_hz(k, 0.0f));
    if (h->fresh) { s->v = pv[k]; s->rng = 0x2545F491u; }   /* (as perc_init leaves it) */
    s->k = (uint8_t)k;
    perc_set_x(k, x);
    perc_set_lab(k, l);
    pc_make(k, &p, 0.8f, &s->c);                 /* (perc_defaults' volume) */
    if (s->c.room > 0.0f) {
        if (rm_own != vst) { room_clear(); rm_own = vst; }
        if (s->c.gate > rm_open) rm_open = s->c.gate;
    }
    s->hit = 1;
    return dr_velgain(h->vel);
}
static int renp(void *vst, const DrumHit *h, f32 *out, int n)   /* (perc_render, one voice) */
{
    static const uint32_t ALL[2] = {0xFFFFFFFFu, 0xFFFFFFFFu};
    static const uint16_t at0;
    stp_t *s = (stp_t *)vst;
    pv_t *v = &s->v;
    f32 rs[CTRL];
    uint8_t who = (uint8_t)(1u << s->k);
    uint32_t nat = s->hit;
    int i, room = s->c.room > 0.0f && rm_own == vst, on;
    (void)h;
    for (i = 0; i < n; i++) out[i] = rs[i] = 0.0f;
    on = nat || !(v->env <= 1e-5f && v->env2 <= 1e-5f && !v->lon && v->pe <= 1e-5f && (s->k != PV_CLAP || v->ph[1] >= 3.0f) &&
                  brk_absf(v->declick) < 1e-9f);
    if (on) {
        uint32_t r = rng;
        rng = s->rng;
        voice_run_ram(s->k, v, &s->c, &s->c, out, rs, (uint32_t)n, &at0, &who, nat, ALL);
        s->rng = rng; rng = r;
        s->hit = 0;
    } else v->last = v->declick = 0.0f;
    if (room && (on || rm_open || rm_g > 1e-4f)) {
        for (i = 0; i < n; i++)
            if (rs[i] != 0.0f || rm_open || rm_g > 1e-4f) out[i] += room_tick(rs[i] * 0.25f);
        on = 1;
    }
    return on;
}
void dr_loafp_drop(const void *st) { if (rm_own == st) rm_own = 0; }
const DrumSrc dr_loafp = {hitp, renp, sizeof(stp_t)};
