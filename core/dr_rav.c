/* Ravel's PERC machines (P-I: physically informed) and its STRIKE voice (De-Pattern, GPL-3.0), as published:
 * third_party/ravel. perc_machine and strike_render are Ravel's; this file plays them as its engine does with the track's
 * effects at their defaults (all off), without its project, mixer and sequencer. */
#include "drums.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wdouble-promotion"
#endif
#define ui_frame rv_ui_frame                     /* (names bobOS has too) */
#define clampf rv_clampf
#define lerpf rv_lerpf
#define sat rv_sat
#include "../third_party/ravel/rv.h"
#undef RV_KS_LEN
#define RV_KS_LEN 8                              /* (the strings' lines: BODY 3, not used here) */
#include "../third_party/ravel/rv_int.h"
#undef RV_HOT2
#define RV_HOT2 inline __attribute__((always_inline))   /* (from the flash, was a section of RAM; the machines not used go) */
#include "../third_party/ravel/rv_perc.c"
/* strike_render's own needs: a track's settings and audio in (none), no DUST link; its level envelope: held at 1 (the
 * body rings down by itself; bobOS's AMP page shapes it) */
static float sine_at(int i) { return fm_sin_turns((float)i * (1.0f / 1024.0f)); }   /* (rv_synth.c's sine_tab, not kept) */
static float sin_lut(float ph)                   /* (rv_synth.c's) */
{
    float x = ph - fm_floorf(ph), f;
    int i;
    x *= 1024.0f;
    i = (int)x;
    f = x - (float)i;
    i &= 1023;
    return sine_at(i) + (sine_at(i + 1) - sine_at(i)) * f;
}
typedef struct { float eff[TP_FINE + 1]; const float *exc; } strike_trk;
#define track_t strike_trk
static const struct { int16_t gp[GP_DUSTLINK + 1]; } rv_none;
#define rv rv_none
#define artic_tick(a, c) 1.0f
#include "../third_party/ravel/rv_strike.c"
#undef rv
#undef track_t

/* Ravel's machines and their eight parameters as its track_src_defaults sets them */
static const struct { uint8_t m; uint8_t p[8]; } RM[] = {   /* DrumAlgo.sub */
    {PM_PI_SD, {60, 50, 64, 20, 30, 80, 50, 0}},
    {PM_PI_HH, {64, 40, 30, 64, 64, 30, 30, 20}},
    {PM_PI_RC, {64, 100, 40, 80, 64, 30, 30, 127}},
    {PM_PI_CC, {64, 100, 80, 60, 70, 20, 40, 127}},
    {PM_PI_MT, {50, 64, 64, 40, 64, 20, 64, 30}},
    {PM_PI_MA, {50, 64, 40, 64, 64, 0, 0, 0}},
};
#define RV_VELO (64.0f * (1.0f / 127.0f))        /* (TP_VELO's default) */
typedef struct { perc_t v; float p[8]; } str_t;
_Static_assert(sizeof(str_t) <= DR_STATE_BYTES, "Ravel state");
static f32 hitr(void *vst, const DrumHit *h)
{
    str_t *s = (str_t *)vst;
    int k;
    for (k = 0; k < 8; k++) s->p[k] = clampf((float)RM[h->a->sub].p[k] * (1.0f / 127.0f), 0.0f, 1.0f);
    for (k = 0; k < 4; k++)
        if (h->a->k[k].id < 8 && !(h->at_def >> k & 1)) s->p[h->a->k[k].id] = clampf((float)(int)(h->p[k] + 0.5f) * (1.0f / 127.0f), 0.0f, 1.0f);
    perc_note_on(&s->v, 60, h->vel, 0, h->seed | 1u, RM[h->a->sub].m, -1);
    return 1.0f;
}
static int renr(void *vst, const DrumHit *h, f32 *out, int n)   /* (perc_render) */
{
    str_t *s = (str_t *)vst;
    perc_t *v = &s->v;
    float g, peak = 0.0f;
    int i;
    if (!v->on) { for (i = 0; i < n; i++) out[i] = 0.0f; return 0; }
    if (v->mach < PM_PI_SD || v->mach > PM_PI_CC) __builtin_unreachable();   /* (the TRX, EFM, GND machines: not built) */
    perc_machine(v, s->p, h->semi, out, n);
    g = (1.0f - RV_VELO + RV_VELO * v->vel) * 0.7f * perc_trim[v->mach % PM_N];
    for (i = 0; i < n; i++) {
        out[i] *= g;
        if (fm_fabsf(out[i]) > peak) peak = fm_fabsf(out[i]);
    }
    if (v->t > 0.02f && v->aenv < 0.0005f && peak < 0.0002f) v->on = 0;
    if (v->t > 30.0f) v->on = 0;
    return 1;
}
const DrumSrc dr_rav = {hitr, renr, sizeof(str_t)};

/* STRIKE: its settings (SRC_STRIKE's defaults) with the metal exciter */
static const uint8_t KP[16] = {EXC_METAL, BODY_MODAL, 70, 70, 40, 20, 40, 6, 64, 40, 50, 20, 60, 0, 20, 1};
typedef struct { strike_t v; strike_trk t; } sts_t;
_Static_assert(sizeof(sts_t) <= DR_STATE_BYTES, "Ravel strike state");
static const float no_exc[CTRL];
static f32 hits(void *vst, const DrumHit *h)
{
    sts_t *s = (sts_t *)vst;
    int k;
    for (k = 0; k < 16; k++) s->t.eff[TP_S0 + k] = (float)KP[k];
    for (k = 0; k < 4; k++)
        if (h->a->k[k].id < 16 && !(h->at_def >> k & 1)) s->t.eff[TP_S0 + h->a->k[k].id] = (float)(int)(h->p[k] + 0.5f);
    s->t.eff[TP_PITCH] = h->semi;
    s->t.exc = no_exc;
    if (h->fresh) s->v.rng = h->seed | 1u;
    strike_note_on(&s->v, 60, h->vel, s->t.eff);
    s->v.a.stage = AS_CONT;
    return 1.0f;
}
static int rens(void *vst, const DrumHit *h, f32 *out, int n)
{
    sts_t *s = (sts_t *)vst;
    int i;
    (void)h;
    for (i = 0; i < n; i++) out[i] = 0.0f;
    if (!s->v.on) return 0;
    strike_render(&s->v, &s->t, out, n);
    return 1;
}
const DrumSrc dr_strike = {hits, rens, sizeof(sts_t)};
