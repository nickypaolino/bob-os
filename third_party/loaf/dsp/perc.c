/* SPDX-License-Identifier: MPL-2.0 */
/* CHOPPAH's snare and hi-hat (perc.h). */
#define BRK_ENGINE 1                     /* (LOAF BREAKER, 0.226: the maths inlined into the per-sample code) */
#include "perc.h"
#include "brk.h"
#include "brk_math.h"
#include "adpcm.h"
#include "../lb_custom.h"
#if LB_CUT_DRUMS                            /* (FLEXOR's CUSTOM: no drums; .ram_text is kept whole, so not there) */
#define PERC_RAM
#else
#define PERC_RAM BRK_RAM
#endif

const char *const PERC_VOICE_NAME[PERC_VOICES] = {"SNARE", "HAT", "CLAP", ""};   /* (LOAF BREAKER, 0.209: the fourth,
                                          * the MELODY's, gone: kicks and drums only; its place kept, the saves' layout) */
const char *const PERC_PRESET_NAME[PERC_VOICES][PERC_PRESETS] = {{"909", "TIGHT", "FAT", "GABBER"},
                                                                 {"909 CH", "808", "909 OH", "TRASH"},
                                                                 {"808", "909", "TIGHT", "BIG"},
                                                                 {"", "", "", ""}};

BRK_INL float soft(float x) { return x / (1.0f + brk_absf(x)); }
const char *const DIRT_NAME[DIRT_N] = {"SOFT", "HARD", "FOLD", "BITS"};
#define decay_factor brk_decay_c     /* -40 dB (brk_math.c: one copy for the kick and the drums) */

static float onepole(float hz) { return 1.0f - brk_exp2f_c(-9.0647f * hz / (float)BRK_SR); }   /* 1 - e^(-2 pi f / fs) */

static const float HAT_RATIO[6] = {1.0f, 1.4827f, 1.8003f, 2.5460f, 2.6303f, 3.8967f};   /* 808: 205.3 .. 800 Hz */

BRK_COLD float perc_tune_hz(uint32_t voice, float t)
{
    t = brk_clampf(t, 0.0f, 1.0f);
    return voice == PV_SNARE ? 120.0f * brk_exp2f_c(t * 1.737f) : voice == PV_CLAP ? 700.0f * brk_exp2f_c(t * 1.8f)
           : 100.0f * brk_exp2f_c(t * 3.0f);
}
BRK_COLD float perc_decay_ms(uint32_t voice, float d)
{
    d = brk_clampf(d, 0.0f, 1.0f);
    return voice == PV_SNARE ? 60.0f + 640.0f * d * d : voice == PV_CLAP ? 60.0f + 840.0f * d * d
           : 15.0f + 885.0f * d * d;
}

typedef struct {                         /* a voice sounding */
    float env, env2, pe, ph[6], hp1, hp2, lp, last, declick;
    float lenv, lg, bits;                /* (LOAF BREAKER: LIFT's level followed and its gain; BITS' sample held) */
    uint32_t ln;
    adpcm_state_t sst;                   /* (LOAF BREAKER 0.9.45: its sample: the decoder, the next sample to decode, */
    uint32_t spos;                       /* the two read between, how far between; playing) */
    float sa, sb, sf;
    uint8_t sact;
    uint8_t op;                          /* (0.9.97: the hat, hit open: the OH sound, perc_t's fourth voice) */
    uint8_t lon;                         /* (SNARE LAB: its clap layer still sounding) */
    float ce, chp, clp, re, rph, s1, s2, gg;   /* (SNARE LAB: CRACK's level and band, RIM's level and phase, RING's
                                          * resonance, the GATE's gain) */
    float lhp, llp, lph0, lph1, lpe, le, lx;   /* (its clap: the band, the bursts counted, their level, the tail, a
                                          * clean layer's sample) */
    uint32_t t, lw;                      /* (samples since the hit; the clap's wait, LW_NEW until it is known) */
    float a1, a2, a3, a4;                /* (HAT, CLAP LABS: held noise / the tail's tone, the sweep, the tremolo's phase
                                          * / the second band) */
    uint32_t q1;                         /* (the held noise's count) */
} pv_t;
#define LW_NEW 0xFFFFFFFFu
typedef struct {                         /* a voice's settings, mapped for the block */
    float f, dec, dec2, lvl, hpk, lpk, body, noise, crack, g, make;
    float depth, kpe, lift, room;        /* (LOAF BREAKER: the drop, its fall a sample, LIFT, the room's send) */
    uint32_t dirt, gate;                 /* (the saturation; the room's length in samples) */
    const uint8_t *sdat;                 /* (0.9.45: its sample, or 0: the synthesis; its length; its step a sample at */
    uint32_t slen;                       /* the pitch; its tone, a low-pass or a high-pass) */
    float sstep;
    uint8_t shp;
    uint8_t lab, wave, l_on, glue, curve;   /* (SNARE LAB: any of it on; BODY's WAVE; the clap's, clean; the noise's fall) */
    float cr_amt, cr_hp, cr_lp, cr_dec, rim, rim_f, rim_dec, ratio, b1, bm, ring, rf;
    float l_lvl, l_hpk, l_lpk, l_dec, l_dec2, l_sp, l_nb, lin, gstep;
    uint32_t l_del, sgate, hold;
    float hr[6], bq, hq, hlpk, shim, am, swp, swd;   /* (HAT LAB: the ratios, the band's gain and damping, the low-pass,
                                          * the tremolo, the sweep) */
    float hdf[6], hinv, hk0;             /* (each oscillator's step, 1 / VOICES, the cut once swept) */
    uint32_t hv, grit;
    uint8_t hwave, hband, cshape;
    float crr, b2hp, b2lp, b2, gapk, first, thf, thd, thl, ttk, slap;   /* (CLAP LAB: RESO, the second band, the gaps'
                                          * shape, the first burst, the thump, the tail's tone) */
} pc_t;
static volatile uint32_t p_gen = 1u;    /* (each setter's change: the render works its settings out again, pc_c) */
static const uint8_t *volatile p_sd[PERC_VOICES];   /* (LOAF BREAKER 0.9.45: each drum's sample, perc_set_sample) */
static volatile uint32_t p_sl[PERC_VOICES], p_sr[PERC_VOICES];
BRK_COLD void perc_set_sample(uint32_t voice, const uint8_t *adpcm, uint32_t len, uint32_t rate)
{
    voice %= PERC_VOICES;
    p_sd[voice] = 0;                     /* (the render sees none, or all of the new one: the pointer last) */
    p_gen++;
    p_sl[voice] = len;
    p_sr[voice] = rate;
    p_sd[voice] = len && rate ? adpcm : 0;
    p_gen++;
}
BRK_COLD float perc_sample_ms(float d)
{
    d = brk_clampf(d, 0.0f, 1.0f);
    return d >= 0.99f ? 0.0f : 30.0f + 1500.0f * d * d;
}
static volatile uint8_t p_x[PERC_VOICES][PX_N];   /* (LOAF BREAKER: the extras, perc_set_x) */
void perc_set_x(uint32_t voice, const uint8_t *x)
{
    uint32_t j;
    for (j = 0; j < PX_N; j++)
        p_x[voice % PERC_VOICES][j] = x[j];
    p_gen++;
}

static volatile uint8_t p_l[3][PL_N];   /* (SNARE, HAT, CLAP LABS: each drum's, perc_set_lab) */
BRK_COLD void perc_set_lab(uint32_t voice, const uint8_t *l)
{
    uint32_t j;
    if (voice > PV_CLAP)
        return;
    for (j = 0; j < PL_N; j++)
        p_l[voice][j] = l[j];
    p_gen++;
}
static float lab_x(const volatile uint8_t *l, uint32_t j) { return brk_exp2f_c((float)(int8_t)l[j] * 0.04f); }
/* (16 Dec 2026, the soak's lab scan) a byte the pages give 0..100 (ui/perc.c SNL_HI / XL_HI), read no further: past it,
 * from a save or a backup made elsewhere, these made the drum not a number (its filters past what they hold, a damping
 * below 0, a high-pass pole past 1), which stays in its state: the drum, and the chain it feeds, silent until a restart.
 * At 100 and below, as ever */
static uint32_t lab_u(const volatile uint8_t *l, uint32_t j) { return l[j] > 100u ? 100u : l[j]; }
static float gate_ms(const volatile uint8_t *l, uint32_t g)   /* (a lab's GATE's end: its cut and its fade) */
{
    return 15.0f * brk_exp2f_c((float)l[g] * 0.05f) + 1.0f + (float)l[g + 1u] * 0.8f;
}
BRK_COLD float perc_lab_ms(uint32_t voice, const uint8_t *l, float ms)
{
    float m, c;
    if (voice == PV_HAT || voice == PV_CLAP) {   /* (the hat's, the clap's: HOLD on, GATE's end before) */
        uint32_t g = voice == PV_HAT ? HHL_GATE : CPL_GATE;
        m = ms + (float)l[g + 2u] * 1.2f;
        if (voice == PV_CLAP && l[CPL_THUMP]) {
            c = 10.0f * brk_exp2f_c((float)l[CPL_THDEC] * 0.049f) * 1.5f;
            m = c > m ? c : m;
        }
        if (l[g]) {
            c = gate_ms(l, g);
            m = c < m ? c : m;
        }
        return m;
    }
    m = ms * lab_x(l, SNL_NDEC) + (float)l[SNL_HOLD] * 1.2f;
    if (l[SNL_CLAP]) {                   /* (its clap's tail, after its delay) */
        c = (float)l[SNL_CDEL] + perc_decay_ms(PV_CLAP, (float)l[SNL_CDEC] * 0.01f) * 0.7f;
        m = c > m ? c : m;
    }
    if (l[SNL_GATE]) {
        c = 15.0f * brk_exp2f_c((float)l[SNL_GATE] * 0.05f) + 1.0f + (float)l[SNL_GFADE] * 0.8f;
        m = c < m ? c : m;
    }
    return m;
}

static volatile perc_t p_p;
static volatile uint32_t p_hits[PERC_VOICES];
static uint32_t hits_seen[PERC_VOICES];
static pv_t pv[PERC_VOICES];
static uint32_t rng = 0x2545F491u;

BRK_INL float noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (float)(int32_t)rng * (1.0f / 2147483648.0f);
}

static uint8_t lab_any(const volatile uint8_t *l)
{
    uint32_t j;
    uint8_t a = 0u;
    for (j = 0; j < PL_N; j++)
        a |= l[j];
    return a;
}
static void lab_common(pc_t *c, const volatile uint8_t *l, uint32_t cr, uint32_t g, float ms);
static void hat_lab_make(pc_t *c, const volatile uint8_t *l, float ms);
static void clap_lab_make(pc_t *c, const volatile uint8_t *l, float ms, float tone);
BRK_COLD static void pc_make(uint32_t voice, const perc_voice_t *s, float volume, pc_t *c)
{
    float snap = brk_clampf(s->snap, 0.0f, 1.0f), tone = brk_clampf(s->tone, 0.0f, 1.0f);
    float dr = brk_clampf(s->drive, 0.0f, 1.0f);
    float ms = perc_decay_ms(voice, s->decay);
    c->f = perc_tune_hz(voice, s->tune) / (float)BRK_SR;
    c->lvl = brk_clampf(s->level, 0.0f, 1.0f) * brk_clampf(volume, 0.0f, 1.0f);
    c->g = 1.0f + 15.0f * dr * dr;       /* the drive, made back up to a full-scale peak */
    c->make = (1.0f + c->g) / c->g;
    {                                    /* LOAF BREAKER: the extras (all 0: as it always was) */
        const volatile uint8_t *x = p_x[voice % PERC_VOICES];
        float t = (float)x[PX_DTIME];
        c->depth = x[PX_DROP] ? 0.7f + 0.043f * (float)x[PX_DROP] : 0.7f;
        c->kpe = x[PX_DTIME] ? brk_exp2f_c(-1.4427f / (3.0f * brk_exp2f_c(t * (1.0f / 18.0f)) * 0.001f * (float)BRK_SR))
                             : 0.9985f;
        c->dirt = x[PX_DIRT] % DIRT_N;
        c->lift = (float)x[PX_LIFT] * 0.01f;
        c->room = (float)x[PX_ROOM] * 0.01f;
        c->gate = (uint32_t)((40.0f + 5.0f * (float)x[PX_ROOM]) * 0.001f * (float)BRK_SR);
    }
    c->sdat = 0;
    c->lab = c->l_on = 0u;
    if (p_x[voice % PERC_VOICES][PX_RSV] == PX_SAMPLE && p_sd[voice % PERC_VOICES]) {   /* (0.9.45: its sample) */
        float sms = perc_sample_ms(s->decay);
        c->sdat = p_sd[voice % PERC_VOICES];
        c->slen = p_sl[voice % PERC_VOICES];
        c->sstep = (float)p_sr[voice % PERC_VOICES] * (1.0f / (float)BRK_SR) *
                   brk_exp2f_c((brk_clampf(s->tune, 0.0f, 1.0f) - 0.5f) * 2.0f);
        c->dec = sms > 0.0f ? decay_factor(sms) : 1.0f;
        c->shp = tone > 0.52f;           /* TONE: left a low-pass 18 kHz .. 400 Hz, right a high-pass 20 Hz .. 3 kHz */
        c->hpk = tone > 0.52f ? onepole(20.0f * brk_exp2f_c((tone - 0.52f) * 15.0f)) : 0.0f;
        c->lpk = tone < 0.48f ? onepole(400.0f * brk_exp2f_c(tone * 11.4f)) : 1.0f;
        return;
    }
    if (voice == PV_SNARE) {
        c->dec = decay_factor(ms * 0.55f);           /* the body: shorter than the noise */
        c->dec2 = decay_factor(ms);
        c->hpk = onepole(700.0f * brk_exp2f_c(tone * 2.2f));
        c->lpk = onepole(3500.0f * brk_exp2f_c(tone * 1.5f));
        c->body = 1.0f - 0.6f * snap;
        c->noise = 0.35f + 0.85f * snap;
        c->crack = snap;
        c->lab = 0u;
        c->l_on = 0u;
        {                                /* SNARE LAB (all 0: none of it, the snare as it always was) */
            const volatile uint8_t *l = p_l[PV_SNARE];
            uint32_t j;
            uint8_t any = 0u;
            for (j = 0; j < SNL_N; j++)
                any |= l[j];
            if (any) {
                float hz, w = (float)(int8_t)l[SNL_WIDTH] * 0.025f, lp, hp, t;
                c->lab = 1u;
                c->dec = decay_factor(ms * 0.55f * lab_x(l, SNL_BDEC));
                c->dec2 = decay_factor(ms * lab_x(l, SNL_NDEC));
                hp = brk_clampf(700.0f * brk_exp2f_c(tone * 2.2f - w), 60.0f, 12000.0f);
                lp = brk_clampf(3500.0f * brk_exp2f_c(tone * 1.5f + w), 300.0f, 18000.0f);
                c->hpk = onepole(hp);
                c->lpk = onepole(lp);
                hz = 1000.0f * brk_exp2f_c((float)l[SNL_CTONE] * 0.03585f);   /* (CRACK: 1 .. 12 kHz) */
                c->cr_amt = (float)l[SNL_CRACK] * 0.08f;
                c->cr_hp = onepole(hz * 0.7f);
                c->cr_lp = onepole(brk_clampf(hz * 1.6f, 1000.0f, 19000.0f));
                t = brk_exp2f_c((float)l[SNL_CTIME] * 0.049f);   /* (1 .. 30 ms) */
                c->cr_dec = brk_exp2f_c(-1.4427f / (t * 0.001f * (float)BRK_SR));
                c->rim = (float)l[SNL_RIM] * 0.02f;
                c->rim_f = c->f * 6.3f;
                c->rim_dec = brk_exp2f_c(-1.4427f / (0.008f * (float)BRK_SR));
                c->wave = (uint8_t)(l[SNL_WAVE] % SNW_N);
                c->ratio = 1.62f * brk_exp2f_c((float)(int8_t)l[SNL_RATIO] * (1.0f / 12.0f));
                c->bm = brk_clampf(0.4f + (float)(int8_t)l[SNL_BMIX] * 0.008f, 0.0f, 0.8f);
                c->b1 = 1.0f - c->bm;
                c->ring = (float)l[SNL_RING] * 0.01f;
                c->rf = 6.2832f * 150.0f * brk_exp2f_c((float)lab_u(l, SNL_RHZ) * 0.0332f) / (float)BRK_SR;
                c->l_on = l[SNL_CLAP] != 0u;
                if (c->l_on) {           /* (its clap, as the CLAP's voice makes one) */
                    float ch = perc_tune_hz(PV_CLAP, (float)l[SNL_CTUNE] * 0.01f), ct = (float)l[SNL_CTONE2] * 0.01f;
                    c->l_lvl = (float)l[SNL_CLAP] * 0.01f;
                    c->l_hpk = onepole(ch * 0.6f);
                    c->l_lpk = onepole(brk_clampf(ch * (1.2f + 1.5f * ct), 100.0f, 19000.0f));
                    c->l_sp = (4.0f + 14.0f * (float)l[SNL_CSPRD] * 0.01f) * 0.001f * (float)BRK_SR;
                    c->l_dec = decay_factor(perc_decay_ms(PV_CLAP, (float)l[SNL_CDEC] * 0.01f));
                    c->l_dec2 = decay_factor(14.0f);
                    c->l_nb = (float)((l[SNL_CBURST] ? l[SNL_CBURST] % 9u : 4u) - 1u);
                    c->l_del = (uint32_t)((float)(l[SNL_CDEL] > 40u ? 40u : l[SNL_CDEL]) * 0.001f * (float)BRK_SR);
                    c->glue = (uint8_t)(l[SNL_GLUE] & 1u);
                }
                c->curve = (uint8_t)(l[SNL_CURVE] % SNC_N);
                c->hold = (uint32_t)((float)l[SNL_HOLD] * 0.0012f * (float)BRK_SR);
                c->lin = 1.0f / (ms * lab_x(l, SNL_NDEC) * 0.0006f * (float)BRK_SR + 1.0f);
                c->sgate = l[SNL_GATE] ? (uint32_t)(15.0f * brk_exp2f_c((float)l[SNL_GATE] * 0.05f) * 0.001f * (float)BRK_SR) : 0u;
                c->gstep = 1.0f / ((1.0f + (float)l[SNL_GFADE] * 0.8f) * 0.001f * (float)BRK_SR);
            }
        }
    } else if (voice == PV_CLAP) {       /* LOAF BREAKER: the bursts' band, their spacing, the tail */
        float hz = c->f * (float)BRK_SR;
        c->dec = decay_factor(ms);
        c->dec2 = decay_factor(14.0f);   /* a burst: gone in 14 ms */
        c->hpk = onepole(hz * 0.6f);
        c->lpk = onepole(hz * (1.2f + 1.5f * tone));
        c->body = 0.0f;
        c->crack = (4.0f + 14.0f * snap) * 0.001f * (float)BRK_SR;   /* samples between bursts */
        c->noise = 2.5f;
        c->lab = lab_any(p_l[PV_CLAP]);  /* (29 Nov 2026: the CLAP LAB) */
        if (c->lab)
            clap_lab_make(c, p_l[PV_CLAP], ms, tone);
    } else {
        c->dec = c->dec2 = decay_factor(ms);
        c->hpk = onepole(3000.0f * brk_exp2f_c(snap * 1.74f));
        c->lpk = 0.0f;
        c->body = 1.0f - tone;           /* metal against noise */
        c->noise = tone;
        c->crack = 0.0f;
        c->lab = lab_any(p_l[PV_HAT]);   /* (29 Nov 2026: the HAT LAB, the open hat's too) */
        if (c->lab)
            hat_lab_make(c, p_l[PV_HAT], ms);
    }
}

/* the labs' shared blocks: CRACK (crack, its tone, its time, at l[cr]), the GATE (gate, fade, hold, curve at l[g]) */
BRK_COLD static void lab_common(pc_t *c, const volatile uint8_t *l, uint32_t cr, uint32_t g, float ms)
{
    float hz = 1000.0f * brk_exp2f_c((float)l[cr + 1u] * 0.03585f), t;
    c->cr_amt = (float)l[cr] * 0.08f;
    c->cr_hp = onepole(hz * 0.7f);
    c->cr_lp = onepole(brk_clampf(hz * 1.6f, 1000.0f, 19000.0f));
    t = brk_exp2f_c((float)l[cr + 2u] * 0.049f);
    c->cr_dec = brk_exp2f_c(-1.4427f / (t * 0.001f * (float)BRK_SR));
    c->rim_dec = brk_exp2f_c(-1.4427f / (0.008f * (float)BRK_SR));
    c->curve = (uint8_t)(l[g + 3u] % SNC_N);
    c->hold = (uint32_t)((float)l[g + 2u] * 0.0012f * (float)BRK_SR);
    c->lin = 1.0f / (ms * 0.0006f * (float)BRK_SR + 1.0f);
    c->sgate = l[g] ? (uint32_t)(15.0f * brk_exp2f_c((float)l[g] * 0.05f) * 0.001f * (float)BRK_SR) : 0u;
    c->gstep = 1.0f / ((1.0f + (float)l[g + 1u] * 0.8f) * 0.001f * (float)BRK_SR);
}
static const float HAT_DT[6] = {-3.0f, 2.0f, -1.0f, 3.0f, -2.0f, 1.0f};
BRK_COLD static void hat_lab_make(pc_t *c, const volatile uint8_t *l, float ms)
{
    uint32_t k;
    float sp = 1.0f + (float)(int8_t)l[HHL_SPREAD] * 0.01f, dt = (float)l[HHL_DETUNE] * 0.0004f, hz;
    lab_common(c, l, HHL_CRACK, HHL_GATE, ms);
    c->hwave = (uint8_t)(l[HHL_WAVE] % HHW_N);
    c->hv = l[HHL_VOICES] ? (l[HHL_VOICES] < 2u ? 2u : l[HHL_VOICES] > 6u ? 6u : l[HHL_VOICES]) : 6u;
    for (k = 0; k < 6u; k++) {
        c->hr[k] = brk_exp2f_c(brk_log2f_c(HAT_RATIO[k]) * sp) * (1.0f + dt * HAT_DT[k]);
        c->hdf[k] = c->f * c->hr[k] * 2.0f;
    }
    c->hinv = 1.0f / (float)c->hv;
    c->hband = l[HHL_BAND] != 0u;
    hz = 1500.0f * brk_exp2f_c((float)lab_u(l, HHL_BAND) * 0.022f);
    c->rf = 6.2832f * hz / (float)BRK_SR;
    c->hq = 1.4f - 1.3f * (float)lab_u(l, HHL_RESO) * 0.01f;
    c->bq = c->hq;
    c->hlpk = l[HHL_LPF] ? onepole(18000.0f * brk_exp2f_c(-(float)l[HHL_LPF] * 0.0275f)) : 1.0f;
    c->grit = l[HHL_GRIT] ? 1u + l[HHL_GRIT] / 10u : 0u;
    c->rim = (float)l[HHL_PING] * 0.015f;
    c->rim_f = c->f * 9.0f;
    c->shim = (float)l[HHL_SHIM] * 0.01f;
    c->am = 4.0f * brk_exp2f_c((float)l[HHL_RATE] * 0.04f) / (float)BRK_SR;
    c->swp = (float)lab_u(l, HHL_SWEEP) * 0.0075f;   /* (the cut down to a quarter of its frequency on the hit) */
    c->ttk = -brk_log2f_c(1.0f - (c->hpk < 0.9f ? c->hpk : 0.9f));   /* (the cut's pole as a frequency: hk = 1 - 2^-w) */
    c->hk0 = 1.0f - brk_exp2f_c(-(c->ttk < 3.3f ? c->ttk : 3.3f));
    c->swd = brk_exp2f_c(-1.4427f / ((5.0f + 1.95f * (float)l[HHL_SWTIME]) * 0.001f * (float)BRK_SR));
}
BRK_COLD static void clap_lab_make(pc_t *c, const volatile uint8_t *l, float ms, float tone)
{
    float hz = c->f * (float)BRK_SR, w = (float)(int8_t)l[CPL_WIDTH] * 0.025f, h2;
    lab_common(c, l, CPL_CRACK, CPL_GATE, ms);
    c->hpk = onepole(brk_clampf(hz * 0.6f * brk_exp2f_c(-w), 60.0f, 12000.0f));
    c->lpk = onepole(brk_clampf(hz * (1.2f + 1.5f * tone) * brk_exp2f_c(w), 200.0f, 18000.0f));
    c->dec2 = decay_factor(14.0f * lab_x(l, CPL_BDEC));
    c->l_nb = (float)((l[CPL_BURST] ? (l[CPL_BURST] > 8u ? 8u : l[CPL_BURST]) : 4u) - 1u);
    c->cshape = (uint8_t)(l[CPL_SHAPE] % CPS_N);
    c->gapk = c->cshape == CPS_TIGHT ? 0.72f : c->cshape == CPS_LOOSE ? 1.3f : 1.0f;
    c->first = brk_exp2f_c((float)(int8_t)l[CPL_FIRST] * 0.02f);
    c->crr = (float)lab_u(l, CPL_RESO) * 0.01f;
    c->rf = 6.2832f * brk_clampf(hz, 200.0f, 7000.0f) / (float)BRK_SR;
    c->hq = 1.4f - 1.2f * c->crr;
    c->b2 = (float)l[CPL_B2MIX] * 0.012f * (l[CPL_BAND2] != 0u);
    h2 = 500.0f * brk_exp2f_c((float)l[CPL_BAND2] * 0.038f);
    c->b2hp = onepole(h2 * 0.7f);
    c->b2lp = onepole(brk_clampf(h2 * 1.5f, 300.0f, 18000.0f));
    c->slap = (float)l[CPL_SLAP] * 0.015f;
    c->rim = c->slap;
    c->rim_f = brk_clampf(hz, 200.0f, 7000.0f) * 0.35f / (float)BRK_SR;
    c->thl = (float)l[CPL_THUMP] * 0.012f;
    c->thf = 60.0f * brk_exp2f_c((float)l[CPL_THTUNE] * 0.0232f) / (float)BRK_SR;
    c->thd = decay_factor(10.0f * brk_exp2f_c((float)l[CPL_THDEC] * 0.049f));
    c->ttk = l[CPL_TTONE] ? onepole(12000.0f * brk_exp2f_c(-(float)l[CPL_TTONE] * 0.05f)) : 1.0f;
}

BRK_INL void pv_hit(pv_t *v)
{
    uint32_t k;
    v->declick = v->last;                /* what still sounds fades out under the new hit */
    v->env = v->env2 = v->pe = 1.0f;
    for (k = 0; k < 6u; k++)
        v->ph[k] = 0.0f;
    v->sst.pred = 0;                     /* (0.9.45: its sample from the start) */
    v->sst.index = 0u;
    v->spos = 0u;
    v->sa = v->sb = 0.0f;
    v->sf = 1.0f;
    v->sact = 1u;
    v->ce = v->re = v->gg = 1.0f;        /* (SNARE LAB) */
    v->rph = v->s1 = v->s2 = v->chp = v->clp = 0.0f;
    v->lon = 1u;
    v->lhp = v->llp = v->lph0 = v->lph1 = v->lx = 0.0f;
    v->lpe = v->le = 1.0f;
    v->t = 0u;
    v->lw = LW_NEW;
    v->a1 = v->a3 = v->a4 = 0.0f;        /* (the HAT and CLAP LABS) */
    v->a2 = 1.0f;
    v->q1 = 0u;
}

/* LOAF BREAKER (0.9.45): the voice's sample, decoded a sample at a time as the pitch asks, read between two; the fade,
 * the tone */
BRK_INL float sample_tick(pv_t *v, const pc_t *c)
{
    float x;
    if (!v->sact)
        return 0.0f;
    v->sf += c->sstep;
    while (v->sf >= 1.0f) {
        v->sf -= 1.0f;
        v->sa = v->sb;
        if (v->spos < c->slen)
            v->sb = (float)adpcm_at(&v->sst, c->sdat, v->spos++) * (1.0f / 32768.0f);
        else if (v->sb == 0.0f && v->sa == 0.0f) {
            v->sact = 0u;                /* (its end: quiet) */
            return 0.0f;
        } else
            v->sb = 0.0f;
    }
    x = (v->sa + (v->sb - v->sa) * v->sf) * v->env;
    v->env *= c->dec;
    if (v->env < 1e-5f)
        v->sact = 0u;
    v->lp += (x - v->lp) * c->lpk;       /* (TONE: the low-pass, open at the middle) */
    x = v->lp;
    if (c->shp) {
        v->hp1 += (x - v->hp1) * c->hpk;
        x -= v->hp1;
    }
    return x;
}

#define BODY_MIN 1e-6f                   /* (a body's level under it: silent, its oscillators left; -120 dB) */
BRK_INL float snare_tick(pv_t *v, const pc_t *c)
{
    float b = 0.0f, n = noise(), x;
    if (v->env > BODY_MIN) {             /* (the body: below -120 dB, not worked out any more) */
        b = 0.6f * brk_sin_turns(v->ph[0]) + 0.4f * brk_sin_turns(v->ph[1]);
        v->ph[0] += c->f * (1.0f + c->depth * v->pe);
        v->ph[1] += c->f * 1.62f * (1.0f + c->depth * v->pe);
        if (v->ph[0] >= 1.0f)
            v->ph[0] -= 1.0f;
        if (v->ph[1] >= 1.0f)
            v->ph[1] -= 1.0f;
    }
    v->pe *= c->kpe;                     /* (the body's drop: ~15 ms; LOAF BREAKER: PX_DTIME's) */
    v->hp1 += (n - v->hp1) * c->hpk;     /* noise: a high-pass then a low-pass, a band */
    v->lp += ((n - v->hp1) - v->lp) * c->lpk;
    x = b * v->env * c->body + v->lp * v->env2 * (c->noise + c->crack * 2.0f * v->pe * v->pe);
    v->env *= c->dec;
    v->env2 *= c->dec2;
    return x;
}

/* SNARE LAB: its clap, as clap_tick (the bursts c->l_sp samples apart, then the tail), after its delay */
BRK_INL float lay_tick(pv_t *v, const pc_t *c)
{
    float n, x;
    if (v->lw == LW_NEW)
        v->lw = c->l_del;
    if (v->lw) {
        v->lw--;
        return 0.0f;
    }
    n = noise();
    v->lhp += (n - v->lhp) * c->l_hpk;
    v->llp += ((n - v->lhp) - v->llp) * c->l_lpk;
    if (v->lph1 < c->l_nb) {
        v->lph0 += 1.0f;
        if (v->lph0 >= c->l_sp) {
            v->lph0 = 0.0f;
            v->lph1 += 1.0f;
            v->lpe = 0.7f;
        }
        x = v->llp * v->lpe;
    } else {
        float t = 0.5f * v->le;
        x = v->llp * (v->lpe > t ? v->lpe : t);
        v->le *= c->l_dec;
        if (v->le < 1e-5f && v->lpe < 1e-5f)
            v->lon = 0u;
    }
    v->lpe *= c->l_dec2;
    return x * 2.5f * c->l_lvl;
}
#define RING_G 1.2f                      /* (RING 100's level: measured, the engine test's) */
BRK_INL float sn_wave(float p, uint32_t w, float pe)
{
    if (w == SNW_TRI) {
        float q = p + 0.25f;
        q -= (float)(int32_t)q;
        return 4.0f * brk_absf(q - 0.5f) - 1.0f;
    }
    if (w == SNW_SQUARE)
        return soft(5.0f * brk_sin_turns(p)) * 1.2f;
    if (w == SNW_FM)
        return brk_sin_turns(p + (0.12f + 0.3f * pe) * brk_sin_turns(p * 2.0f));
    return brk_sin_turns(p);
}
/* SNARE LAB: the snare with its blocks (snare_tick's, then CRACK, RIM, BODY's WAVE and second pitch, NOISE's RING and
 * fall, the clap, the GATE) */
BRK_INL float snare_lab_tick(pv_t *v, const pc_t *c)
{
    float b = 0.0f, n = noise(), x, w = 1.0f + c->depth * v->pe, nz;
    if (v->env > BODY_MIN) {
        b = c->b1 * sn_wave(v->ph[0], c->wave, v->pe) + c->bm * sn_wave(v->ph[1], c->wave, v->pe);
        v->ph[0] += c->f * w;
        v->ph[1] += c->f * c->ratio * w;
        if (v->ph[0] >= 1.0f)
            v->ph[0] -= 1.0f;
        if (v->ph[1] >= 1.0f)
            v->ph[1] -= (float)(int32_t)v->ph[1];
    }
    v->pe *= c->kpe;
    v->hp1 += (n - v->hp1) * c->hpk;
    v->lp += ((n - v->hp1) - v->lp) * c->lpk;
    nz = v->lp * v->env2;
    x = b * v->env * c->body + nz * (c->noise + c->crack * 2.0f * v->pe * v->pe);
    if (c->ring > 0.0f) {                /* (RING: a resonance the noise rings, s1 its low, s2 its band) */
        v->s1 += c->rf * v->s2;
        v->s2 += c->rf * (nz - v->s1 - 0.06f * v->s2);
        x += v->s2 * c->ring * RING_G;
    }
    if (v->ce > 1e-5f) {                 /* (CRACK, RIM: on the hit) */
        v->chp += (n - v->chp) * c->cr_hp;
        v->clp += ((n - v->chp) - v->clp) * c->cr_lp;
        x += v->clp * v->ce * c->cr_amt;
        v->ce *= c->cr_dec;
    }
    if (c->rim > 0.0f && v->re > 1e-5f) {
        x += soft(4.0f * brk_sin_turns(v->rph)) * v->re * c->rim;
        v->rph += c->rim_f;
        if (v->rph >= 1.0f)
            v->rph -= 1.0f;
        v->re *= c->rim_dec;
    }
    v->env *= c->dec;
    if (v->t < c->hold) {                /* (the noise held, or rising: SWELL) */
        if (c->curve == SNC_SWELL)
            v->env2 = 0.25f + 0.75f * (float)v->t / (float)c->hold;
    } else if (c->curve == SNC_LINEAR)
        v->env2 = v->env2 > c->lin ? v->env2 - c->lin : 0.0f;
    else
        v->env2 *= c->curve == SNC_SWELL ? c->dec2 * c->dec2 : c->dec2;
    v->lx = 0.0f;
    if (c->l_on && v->lon) {             /* (its clap: in the drive with it, or clean beside it) */
        float l = lay_tick(v, c);
        if (c->glue)
            v->lx = l * 2.0f;
        else
            x += l;
    }
    if (c->sgate && v->t >= c->sgate) {    /* (GATE: cut, faded) */
        v->gg -= c->gstep;
        if (v->gg <= 0.0f) {
            v->gg = 0.0f;
            v->env = v->env2 = v->ce = v->re = 0.0f;
            v->lon = 0u;
        }
    }
    v->t++;
    v->lx *= v->gg;
    return x * v->gg;
}

/* the HAT and CLAP LABS' shared blocks: CRACK and a knock (RIM / PING / SLAP) on the hit; the envelope e held, falling
 * as CURVE says; the GATE (returns the gain, 0: the hit over) */
BRK_INL float lab_hit(pv_t *v, const pc_t *c, float n)
{
    float x = 0.0f;
    if (v->ce > 1e-5f) {
        v->chp += (n - v->chp) * c->cr_hp;
        v->clp += ((n - v->chp) - v->clp) * c->cr_lp;
        x += v->clp * v->ce * c->cr_amt;
        v->ce *= c->cr_dec;
    }
    if (c->rim > 0.0f && v->re > 1e-5f) {
        x += soft(4.0f * brk_sin_turns(v->rph)) * v->re * c->rim;
        v->rph += c->rim_f;
        if (v->rph >= 1.0f)
            v->rph -= 1.0f;
        v->re *= c->rim_dec;
    }
    return x;
}
BRK_INL void lab_fall(pv_t *v, const pc_t *c, float *e, float k)
{
    if (v->t < c->hold) {
        if (c->curve == SNC_SWELL)
            *e = 0.25f + 0.75f * (float)v->t / (float)c->hold;
    } else if (c->curve == SNC_LINEAR)
        *e = *e > c->lin ? *e - c->lin : 0.0f;
    else
        *e *= c->curve == SNC_SWELL ? k * k : k;
}
BRK_INL float lab_gate(pv_t *v, const pc_t *c)
{
    if (c->sgate && v->t >= c->sgate) {
        v->gg -= c->gstep;
        if (v->gg <= 0.0f) {
            v->gg = 0.0f;
            v->env = v->env2 = v->pe = v->ce = v->re = v->le = 0.0f;
            v->lon = 0u;
        }
    }
    v->t++;
    return v->gg;
}
/* the HAT LAB: its oscillators (WAVE, SPREAD, DETUNE, VOICES), its noise (GRIT), the cut swept (SWEEP), BAND, LPF,
 * CRACK and PING, the tremolo (SHIM), the fall and the GATE */
BRK_INL float hat_lab_tick(pv_t *v, const pc_t *c)
{
    float m = 0.0f, x, h, n, hk = c->hpk, q[6];
    uint32_t k, nv = c->hv;
    for (k = 0; k < nv; k++) {
        v->ph[k] += c->hdf[k];
        if (v->ph[k] >= 1.0f)
            v->ph[k] -= (float)(int32_t)v->ph[k];
    }
    if (c->hwave == HHW_PULSE)           /* (the wave picked once a sample, not once an oscillator) */
        for (k = 0; k < nv; k++)
            m += v->ph[k] < 0.25f ? 1.5f : -0.5f;
    else if (c->hwave == HHW_TRI)
        for (k = 0; k < nv; k++)
            m += 4.0f * brk_absf(v->ph[k] - 0.5f) - 1.0f;
    else if (c->hwave == HHW_RING) {
        for (k = 0; k < nv; k++)
            q[k] = v->ph[k] < 0.5f ? 1.0f : -1.0f;
        for (k = 0; k + 1u < nv; k++)
            m += q[k] * q[k + 1u];
        m += q[nv - 1u] * q[0];
    } else
        for (k = 0; k < nv; k++)
            m += v->ph[k] < 0.5f ? 1.0f : -1.0f;
    m *= c->hinv;
    if (c->grit) {                       /* (GRIT: the noise held a few samples) */
        if (!v->q1) {
            v->a1 = noise();
            v->q1 = c->grit;
        }
        v->q1--;
        n = v->a1 * 1.5f;
    } else
        n = noise();
    x = m * c->body + n * c->noise;
    if (c->swp > 0.0f) {                 /* (SWEEP: the cut lower on the hit, rising to its own: a zip) */
        if (v->a2 > 1e-4f) {
            float w = c->ttk * (1.0f - c->swp * v->a2);
            hk = 1.0f - brk_exp2f(-(w < 3.3f ? w : 3.3f));
            v->a2 *= c->swd;
        } else
            hk = c->hk0;                 /* (the sweep over: its own cut, no exp2 a sample) */
    }
    v->hp1 += (x - v->hp1) * hk;
    h = x - v->hp1;
    v->hp2 += (h - v->hp2) * hk;
    h -= v->hp2;
    if (c->hband) {                      /* (BAND: a resonant band, its gain kept) */
        v->s1 += c->rf * v->s2;
        v->s2 += c->rf * (h - v->s1 - c->hq * v->s2);
        h = v->s2 * c->bq * 5.0f;
    }
    if (c->hlpk < 1.0f) {
        v->lp += (h - v->lp) * c->hlpk;
        h = v->lp;
    }
    x = h * 2.5f + lab_hit(v, c, n);
    if (c->shim > 0.0f) {                /* (SHIM: a tremolo) */
        v->a3 += c->am;
        if (v->a3 >= 1.0f)
            v->a3 -= 1.0f;
        x *= 1.0f - c->shim * (0.5f + 0.5f * brk_sin_turns(v->a3));
    }
    x *= v->env;
    lab_fall(v, c, &v->env, c->dec);
    if (v->env < 1e-5f && v->ce < 1e-5f && v->re < 1e-5f)
        v->lon = 0u;
    return x * lab_gate(v, c);
}
/* the CLAP LAB: its bursts (BURSTS, SHAPE, BDEC, FIRST), its band (WIDTH, RESO, BAND2), CRACK and SLAP, THUMP, the
 * tail (TTONE, HOLD, CURVE), the GATE */
BRK_INL float clap_lab_tick(pv_t *v, const pc_t *c)
{
    float n = noise(), x, nz;
    v->hp1 += (n - v->hp1) * c->hpk;
    v->lp += ((n - v->hp1) - v->lp) * c->lpk;
    nz = v->lp;
    if (c->crr > 0.0f) {                 /* (RESO: a peak at the band's note) */
        v->s1 += c->rf * v->s2;
        v->s2 += c->rf * (n - v->s1 - c->hq * v->s2);
        nz = nz * (1.0f - 0.5f * c->crr) + v->s2 * c->hq * c->crr * 0.6f;
    }
    if (c->b2 > 0.0f) {                  /* (BAND2) */
        v->a3 += (n - v->a3) * c->b2hp;
        v->a4 += ((n - v->a3) - v->a4) * c->b2lp;
        nz += v->a4 * c->b2;
    }
    if (!v->t) {
        v->pe = c->first;                /* (FIRST: the first burst's level) */
        v->ph[2] = c->crack;
    }
    if (v->ph[1] < c->l_nb) {
        v->ph[0] += 1.0f;
        if (v->ph[0] >= v->ph[2]) {
            v->ph[0] = 0.0f;
            v->ph[1] += 1.0f;
            v->pe = 0.7f;
            if (c->cshape == CPS_HUMAN)  /* (SHAPE: HUMAN uneven, TIGHT / LOOSE each gap shorter / longer) */
                v->ph[2] = c->crack * (0.6f + 0.8f * (0.5f + 0.5f * noise()));
            else
                v->ph[2] *= c->gapk;
        }
        x = nz * v->pe;
    } else {                             /* (the tail, its tone darker with TTONE) */
        float t = 0.5f * v->env, tl = nz;
        if (c->ttk < 1.0f) {
            v->a1 += (nz - v->a1) * c->ttk;
            tl = v->a1;
        }
        x = v->pe > t ? nz * v->pe : tl * t;
        lab_fall(v, c, &v->env, c->dec);
    }
    v->pe *= c->dec2;
    x = x * c->noise + lab_hit(v, c, n);
    if (c->thl > 0.0f && v->le > 1e-5f) {   /* (THUMP: a low sine under it) */
        x += brk_sin_turns(v->lph0) * v->le * c->thl;
        v->lph0 += c->thf;
        if (v->lph0 >= 1.0f)
            v->lph0 -= 1.0f;
        v->le *= c->thd;
    }
    if (v->ph[1] >= c->l_nb && v->env < 1e-5f && v->pe < 1e-5f && v->ce < 1e-5f && v->re < 1e-5f &&
        (c->thl <= 0.0f || v->le < 1e-5f))
        v->lon = 0u;
    return x * lab_gate(v, c);
}

BRK_INL float hat_tick(pv_t *v, const pc_t *c)
{
    float m = 0.0f, x, h;
    uint32_t k;
    for (k = 0; k < 6u; k++) {           /* six squares */
        v->ph[k] += c->f * HAT_RATIO[k] * 2.0f;
        if (v->ph[k] >= 1.0f)
            v->ph[k] -= 1.0f;
        m += v->ph[k] < 0.5f ? 1.0f : -1.0f;
    }
    x = m * (1.0f / 6.0f) * c->body + noise() * c->noise;
    v->hp1 += (x - v->hp1) * c->hpk;     /* two high-passes at CUT */
    h = x - v->hp1;
    v->hp2 += (h - v->hp2) * c->hpk;
    x = (h - v->hp2) * 2.5f * v->env;
    v->env *= c->dec;
    return x;
}

/* LOAF BREAKER: the clap: three more bursts c->crack samples apart (ph[0] counting, ph[1] how many), then the tail */
BRK_INL float clap_tick(pv_t *v, const pc_t *c)
{
    float n = noise(), x;
    v->hp1 += (n - v->hp1) * c->hpk;
    v->lp += ((n - v->hp1) - v->lp) * c->lpk;
    if (v->ph[1] < 3.0f) {
        v->ph[0] += 1.0f;
        if (v->ph[0] >= c->crack) {
            v->ph[0] = 0.0f;
            v->ph[1] += 1.0f;
            v->pe = 0.7f;                /* (the first burst the loudest) */
        }
        x = v->lp * v->pe;
    } else {                             /* the tail under the last burst */
        float t = 0.5f * v->env;
        x = v->lp * (v->pe > t ? v->pe : t);
        v->env *= c->dec;
    }
    v->pe *= c->dec2;
    return x * c->noise;
}

BRK_INL float synth_tick(uint32_t k, pv_t *v, const pc_t *c)   /* (the synthesis; a sample: sample_tick) */
{
    if (k == PV_SNARE)
        return c->lab ? snare_lab_tick(v, c) : snare_tick(v, c);
    if (k == PV_CLAP)
        return c->lab ? clap_lab_tick(v, c) : clap_tick(v, c);
    return c->lab ? hat_lab_tick(v, c) : hat_tick(v, c);
}
/* LOAF BREAKER: a voice's sample out: its saturation (SOFT as ever, HARD, FOLD, BITS: 5 bits held 3 samples), LIFT
 * (quiet up, loud down: the gain worked out every 16th sample), its level */
BRK_INL float voice_out(pv_t *v, const pc_t *c, float x)
{
    float u = x * c->g, y;
    if (c->dirt == DIRT_SOFT)
        y = soft(u) * c->make;
    else if (c->dirt == DIRT_HARD)
        y = brk_clampf(u, -1.0f, 1.0f);
    else if (c->dirt == DIRT_FOLD) {
        float t = 0.25f * u + 0.25f;
        t -= (float)(int32_t)(t + 1000.0f) - 1000.0f;
        y = 1.0f - 4.0f * brk_absf(t - 0.5f);
    } else {
        if (!(v->ln % 3u)) {
            float q = brk_clampf(u, -1.0f, 1.0f) * 16.0f;
            v->bits = (float)(int32_t)(q + (q < 0.0f ? -0.5f : 0.5f)) * (1.0f / 16.0f);
        }
        y = v->bits;
    }
    if (c->lift > 0.0f) {
        float a = brk_absf(y);
        v->lenv += (a - v->lenv) * (a > v->lenv ? 0.05f : 0.0008f);
        if (!(v->ln & 15u))
            v->lg = brk_clampf(brk_exp2f(c->lift * (-2.0f - brk_log2f(v->lenv + 1e-3f))), 0.3f, 6.0f);
        y *= v->lg;
    }
    v->ln++;
    return y * c->lvl;
}
/* LOAF BREAKER: the drums' short room (Schroeder: four combs, two allpasses; 16-bit lines), gated: open for the longest
 * hit's PX_ROOM length, then closed in ~6 ms */
#define RM_C 4u
static const uint16_t RM_CL[RM_C] = {557u, 617u, 691u, 751u}, RM_AL[2] = {225u, 76u};
static int16_t rm_c[RM_C][751] BRK_POOL, rm_a[2][225] BRK_POOL;   /* (0.9.71: in the pool, 6.9 KB of RAM freed; in
                                          * RAM 0.9.99-0.9.103, the dub line longer) */
static uint16_t rm_cp[RM_C], rm_ap[2];
static float rm_f[RM_C], rm_g;
static uint32_t rm_open;
BRK_INL float room_tick(float in)
{
    float s = 0.0f;
    uint32_t k;
    for (k = 0; k < RM_C; k++) {
        float o = (float)rm_c[k][rm_cp[k]] * (1.0f / 8192.0f);
        rm_f[k] += (o - rm_f[k]) * 0.6f;
        rm_c[k][rm_cp[k]] = (int16_t)brk_clampf((in + rm_f[k] * 0.82f) * 8192.0f, -32767.0f, 32767.0f);
        if (++rm_cp[k] >= RM_CL[k])
            rm_cp[k] = 0u;
        s += o;
    }
    for (k = 0; k < 2u; k++) {
        float o = (float)rm_a[k][rm_ap[k]] * (1.0f / 8192.0f), w = s + o * 0.5f;
        rm_a[k][rm_ap[k]] = (int16_t)brk_clampf(w * 8192.0f, -32767.0f, 32767.0f);
        if (++rm_ap[k] >= RM_AL[k])
            rm_ap[k] = 0u;
        s = o - w * 0.5f;
    }
    rm_g = rm_open ? 1.0f : rm_g * 0.9962f;
    if (rm_open)
        rm_open--;
    return s * rm_g * 2.2f;
}

BRK_COLD void perc_init(void)
{
    uint32_t k;
    for (k = 0; k < PERC_VOICES; k++) {
        pv[k].env = pv[k].env2 = pv[k].pe = 0.0f;
        pv[k].last = pv[k].declick = 0.0f;
        pv[k].ph[1] = 3.0f;              /* (LOAF BREAKER: the clap's bursts done: none until a hit) */
        pv[k].lg = 1.0f;                 /* (LIFT: untouched until it has followed something) */
        hits_seen[k] = p_hits[k];
    }
}
BRK_COLD void perc_set(const perc_t *p)
{
    *(perc_t *)&p_p = *p;
    p_gen++;
}
void perc_hit(uint32_t voice)
{
    if (voice <= PV_STAB)                /* (the drums; PV_STAB, the MELODY's place: the hat open, 0.9.97) */
        p_hits[voice]++;
}

static const float *vs_sp;               /* LOAF BREAKER: the vinyl's speed (perc_speed), as the kick's */
static float vs_ph, vs_a, vs_b, vs_last;
static uint8_t vs_on;
void perc_speed(const float *sp) { vs_sp = sp; }

/* LOAF BREAKER (30 Nov 2026, FLEXOR: "avec le snare, le hh et le clap, j'atteins plus facilement le fx bypassed due to
 * overload"): a voice over the block (its hits where they come, the samples the vinyl moves on, tk), into out (its sample
 * and its declick added) and rs (its room send); the synthesis from RAM on the FM-1 (voice_run_ram: everything inlined,
 * out of the flash cache's way, as the FX chain), a sample voice from the flash (adpcm_at) */
BRK_INL void voice_loop(uint32_t k, pv_t *v, const pc_t *c0, const pc_t *coh, float *out, float *rs, uint32_t n,
                        const uint16_t *at, const uint8_t *who, uint32_t nat, const uint32_t *tk, uint32_t smp)
{
    uint32_t i, j;
    for (i = 0, j = 0; i <= n; i++) {
        const pc_t *ck;
        float x = 0.0f;
        while (j < nat && (i == n || at[j] <= i)) {   /* (its hits; past the last sample: as they came) */
            if (who[j] >> k & 1u) {
                pv_hit(v);
                if (k == PV_HAT)         /* (0.9.97: open (bit PV_STAB) or closed; one voice: each chokes the other) */
                    v->op = (uint8_t)(who[j] >> PV_STAB & 1u);
            }
            j++;
        }
        if (i == n)
            break;
        if (!(tk[i >> 5] >> (i & 31u) & 1u))
            continue;                    /* (the vinyl: this sample not a step of theirs) */
        ck = k == PV_HAT && v->op ? coh : c0;   /* (0.9.97: OH or HH) */
        if (k == PV_SNARE ? !ck->l_on : !ck->lab)
            v->lon = 0u;                 /* (SNARE LAB: no clap layer; HAT, CLAP: no lab) */
        if (ck->sdat ? v->sact : v->env > 1e-5f || (k == PV_SNARE && (v->env2 > 1e-5f || v->lon)) ||
                                 (k != PV_SNARE && v->lon) || (k == PV_CLAP && (v->pe > 1e-5f || v->ph[1] < 3.0f)))
            x = voice_out(v, ck, smp ? (ck->sdat ? sample_tick(v, ck) : 0.0f) : synth_tick(k, v, ck));   /* (0.226:
                                          * a voice gone quiet costs nothing) */
        if (k == PV_SNARE && ck->lab && v->lx != 0.0f)
            x += v->lx * ck->lvl;        /* (SNARE LAB: its clap clean, beside the drive) */
        v->last = x;
        out[i] += x + v->declick;
        v->declick *= 0.985f;
        rs[i] += x * ck->room;
    }
}
PERC_RAM static void voice_run_ram(uint32_t k, pv_t *v, const pc_t *c0, const pc_t *coh, float *out, float *rs,
                                  uint32_t n, const uint16_t *at, const uint8_t *who, uint32_t nat, const uint32_t *tk)
{
    voice_loop(k, v, c0, coh, out, rs, n, at, who, nat, tk, 0u);
}
static void voice_run_smp(uint32_t k, pv_t *v, const pc_t *c0, const pc_t *coh, float *out, float *rs, uint32_t n,
                          const uint16_t *at, const uint8_t *who, uint32_t nat, const uint32_t *tk)
{
    voice_loop(k, v, c0, coh, out, rs, n, at, who, nat, tk, 1u);
}
static void (*volatile voice_run_p)(uint32_t, pv_t *, const pc_t *, const pc_t *, float *, float *, uint32_t,
                                    const uint16_t *, const uint8_t *, uint32_t, const uint32_t *) = voice_run_ram;
/* one voice's samples for the pictures (perc_shape, perc_wave, perc_rgb, perc_pic_*): no hit, its saturation SOFT, no
 * LIFT (pic_c), as they always drew it */
static void pic_run(uint32_t k, pv_t *v, const pc_t *c, float *x, uint32_t n)
{
    static const uint32_t ALL[1] = {0xFFFFFFFFu};
    uint32_t i;
    float r[32];
    while (n) {
        uint32_t m = n < 32u ? n : 32u;
        for (i = 0; i < m; i++)
            x[i] = r[i] = 0.0f;
        (c->sdat ? voice_run_smp : voice_run_p)(k, v, c, c, x, r, m, 0, 0, 0u, ALL);
        x += m;
        n -= m;
    }
}
#define PIC_EACH(voice, v, c, per, x, body) \
    do {                                 /* (the column's per samples, 32 at a time, x each in turn) */ \
        uint32_t pe_ = (per);            \
        float pb_[32];                   \
        while (pe_) {                    \
            uint32_t pm_ = pe_ < 32u ? pe_ : 32u, pi_; \
            pic_run(voice, v, c, pb_, pm_); \
            for (pi_ = 0; pi_ < pm_; pi_++) { \
                float x = pb_[pi_];      \
                body                     \
            }                            \
            pe_ -= pm_;                  \
        }                                \
    } while (0)
static void pic_c(pc_t *c)
{
    c->dirt = DIRT_SOFT;
    c->lift = 0.0f;
    c->room = 0.0f;
}

static pc_t pc_c[PERC_VOICES];           /* (the voices' settings as the render uses them: worked out again only when a
                                          * setter changed something, p_gen) */
static uint32_t pc_gen;
#define PR_MAX 256u                      /* (a block's samples at most: the room's sends kept a sample each) */
void perc_render(float *out, uint32_t n, const uint16_t *at, const uint8_t *who, uint32_t nat)
{
    pc_t *c = pc_c;
    uint32_t i, j, k, hit = nat ? 1u : 0u, room;
    uint32_t mh = 0u, tk[PR_MAX / 32u];
    float rs[PR_MAX];
    if (n > PR_MAX)
        n = PR_MAX;
    for (k = 0; k <= PV_STAB; k++)
        if (p_hits[k] != hits_seen[k]) {     /* a MIDI note: now (0.9.97: PV_STAB's, the hat open) */
            uint32_t kv = k == PV_STAB ? PV_HAT : k;
            hits_seen[k] = p_hits[k];
            pv_hit(&pv[kv]);
            if (kv == PV_HAT)
                pv[PV_HAT].op = (uint8_t)(k == PV_STAB);
            hit = 1u;
            mh |= 1u << kv;
        }
    if (!hit && !rm_open && rm_g < 1e-4f && !(pv[0].sact | pv[1].sact | pv[2].sact) && pv[0].env < 3e-5f && pv[0].env2 < 3e-5f && !pv[0].lon && !pv[1].lon && !pv[2].lon && pv[1].env < 3e-5f && pv[2].env < 3e-5f &&
        pv[2].pe < 3e-5f && brk_absf(pv[0].declick) + brk_absf(pv[1].declick) + brk_absf(pv[2].declick) < 1e-5f) {
        for (i = 0; i < n; i++)          /* quiet, nothing coming: no work */
            out[i] = 0.0f;
        pv[0].last = pv[1].last = pv[2].last = vs_last = 0.0f;
        vs_on = 0u;
        return;
    }
    if (pc_gen != p_gen) {               /* (the settings changed since: worked out again, not every block) */
        perc_t s = *(const perc_t *)&p_p;
        pc_gen = p_gen;
        pc_make(PV_HAT, &s.v[PV_STAB], s.volume, &c[PV_STAB]);   /* (0.9.97: the hat open, OH: perc_t's fourth
                                          * voice, the hat's extras) */
        for (k = 0; k < PV_STAB; k++)    /* (the drums: snare, hat, clap) */
            pc_make(k, &s.v[k], s.volume, &c[k]);
    }
    for (k = 0; k < PV_STAB; k++)
        if (mh >> k & 1u && c[k].room > 0.0f && c[k].gate > rm_open)
            rm_open = c[k].gate;         /* (LOAF BREAKER: a MIDI hit opens the room) */
    if (vs_sp && !vs_on) {               /* the vinyl begins: from the drums as they are */
        vs_a = vs_b = vs_last;
        vs_ph = 0.0f;
    }
    vs_on = vs_sp != 0;
    for (i = 0; i < PR_MAX / 32u; i++)   /* the samples the drums move on: all, or the vinyl's (as below) */
        tk[i] = 0xFFFFFFFFu;
    if (vs_sp) {
        float ph = vs_ph;
        for (i = 0; i < n; i++) {
            ph += vs_sp[i];
            if (ph < 1.0f)
                tk[i >> 5] &= ~(1u << (i & 31u));
            else
                ph -= 1.0f;
        }
    }
    room = rm_open || rm_g > 1e-4f || c[0].room > 0.0f || c[1].room > 0.0f || c[2].room > 0.0f ||
           c[PV_STAB].room > 0.0f;
    for (i = 0; i < n; i++) {
        out[i] = 0.0f;
        rs[i] = 0.0f;
    }
    for (k = 0; k < PV_STAB; k++) {      /* (LOAF BREAKER, 30 Nov 2026: a voice at a time over the block, not the
                                          * three a sample at a time: the same sums in the same order) */
        pv_t *v = &pv[k];
        uint32_t own = 0u;
        for (j = 0; j < nat; j++)
            own |= who[j] >> k & 1u;
        if (!own && !v->sact && v->env <= 1e-5f && v->env2 <= 1e-5f && !v->lon && v->pe <= 1e-5f &&
            (k != PV_CLAP || v->ph[1] >= 3.0f) && brk_absf(v->declick) < 1e-9f) {   /* (quiet, no hit: nothing a
                                          * sample) */
            v->last = v->declick = 0.0f;
            continue;
        }
        (c[k].sdat ? voice_run_smp : voice_run_p)(k, v, &c[k], &c[PV_STAB], out, rs, n, at, who, nat, tk);
    }
    for (i = 0, j = 0; i < n; i++) {     /* the room, then the vinyl's reading */
        float f = 1.0f;
        while (j < nat && at[j] <= i) {
            for (k = 0; k < PV_STAB; k++)
                if ((who[j] >> k) & 1u) {
                    const pc_t *ck = k == PV_HAT && who[j] >> PV_STAB & 1u ? &c[PV_STAB] : &c[k];
                    if (ck->room > 0.0f && ck->gate > rm_open)
                        rm_open = ck->gate;   /* (LOAF BREAKER: its room open for its length) */
                }
            j++;
        }
        if (vs_sp) {                     /* the vinyl: their own time at the speed, read between two samples */
            f = vs_sp[i] < 0.02f ? vs_sp[i] * 50.0f : 1.0f;
            vs_ph += vs_sp[i];
            if (vs_ph < 1.0f) {
                out[i] = (vs_a + (vs_b - vs_a) * vs_ph) * f;
                continue;
            }
            vs_ph -= 1.0f;
        }
        if (room && (rs[i] != 0.0f || rm_open || rm_g > 1e-4f))
            out[i] += room_tick(rs[i] * 0.25f);
        if (vs_sp) {
            vs_a = vs_b;
            vs_b = out[i];
            out[i] = (vs_a + (vs_b - vs_a) * vs_ph) * f;
        }
    }
    vs_last = out[n - 1u];
}

BRK_COLD void perc_shape(uint32_t voice, const perc_voice_t *s, uint8_t *px, uint32_t n, uint32_t ms, uint32_t height)
{
    pc_t c;
    pv_t v;
    uint32_t i, k, per = ms * (BRK_SR / 1000u) / (n ? n : 1u);
    voice %= PERC_VOICES;
    pc_make(voice, s, 1.0f, &c);
    pic_c(&c);
    for (k = 0; k < 6u; k++)
        v.ph[k] = 0.0f;
    v.hp1 = v.hp2 = v.lp = v.last = v.declick = 0.0f;
    pv_hit(&v);
    v.declick = 0.0f;
    for (i = 0; i < n; i++) {
        uint32_t j;
        float pk = 0.0f;
        (void)j;
        PIC_EACH(voice, &v, &c, per, x, {
            x = brk_absf(x);
            if (x > pk)
                pk = x;
        });
        px[i] = (uint8_t)(brk_clampf(pk, 0.0f, 1.0f) * (float)height + 0.5f);
    }
}

BRK_COLD void perc_wave(uint32_t voice, const perc_voice_t *s, int8_t *px, uint32_t n, uint32_t ms, uint32_t height)
{
    pc_t c;
    pv_t v;
    uint32_t i, k, per = ms * (BRK_SR / 1000u) / (n ? n : 1u);
    voice %= PERC_VOICES;
    pc_make(voice, s, 1.0f, &c);
    pic_c(&c);
    for (k = 0; k < 6u; k++)
        v.ph[k] = 0.0f;
    v.hp1 = v.hp2 = v.lp = v.last = v.declick = 0.0f;
    pv_hit(&v);
    v.declick = 0.0f;
    for (i = 0; i < n; i++) {
        uint32_t j;
        float best = 0.0f;
        (void)j;
        PIC_EACH(voice, &v, &c, per, x, {
            if (brk_absf(x) > brk_absf(best))
                best = x;
        });
        px[i] = (int8_t)(brk_clampf(best, -1.0f, 1.0f) * (float)height);
    }
}

/* LOAF BREAKER (0.231, FLEXOR: the KICK's RGB view for the drums too): one hit's lows, mids, highs and peak a column,
 * each band followed (~15 ms down), as kick_rgb: the KICK menu's colours, rekordbox's or SERATO's */
BRK_COLD void perc_rgb(uint32_t voice, const perc_voice_t *s, uint8_t (*col)[4], uint32_t n, uint32_t ms)
{
    static const float G[4] = {300.0f, 380.0f, 520.0f, 255.0f};
    pc_t c;
    pv_t v;
    uint32_t i, j, k, per = ms * (BRK_SR / 1000u) / (n ? n : 1u);
    float l1 = 0.0f, l2 = 0.0f, e[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    voice %= PERC_VOICES;
    pc_make(voice, s, 1.0f, &c);
    pic_c(&c);
    for (k = 0; k < 6u; k++)
        v.ph[k] = 0.0f;
    v.hp1 = v.hp2 = v.lp = v.last = v.declick = 0.0f;
    pv_hit(&v);
    v.declick = 0.0f;
    for (i = 0; i < n; i++) {
        float pk[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        PIC_EACH(voice, &v, &c, per, x, {
            float b[4];
            l1 += (x - l1) * 0.0285f;    /* (~200 Hz) */
            l2 += (x - l2) * 0.356f;     /* (~2.5 kHz) */
            b[0] = brk_absf(l1);
            b[1] = brk_absf(l2 - l1);
            b[2] = brk_absf(x - l2);
            b[3] = brk_absf(x);
            for (j = 0; j < 4u; j++) {
                e[j] = b[j] > e[j] ? b[j] : e[j] * 0.9985f;
                pk[j] = e[j] > pk[j] ? e[j] : pk[j];
            }
        });
        for (j = 0; j < 4u; j++)
            col[i][j] = (uint8_t)brk_clampf(pk[j] * G[j], 0.0f, 255.0f);
    }
}

/* LOAF BREAKER (0.9.83, FLEXOR: "optimiser tout ça à tout prix"): the drums' big picture a slice at a time, as the
 * kick's (kick.c kick_pic_*): perc_rgb's columns, or perc_shape's and perc_wave's in one pass */
typedef struct {
    pc_t c;
    pv_t v;
    uint32_t voice, n, per, i, s, rgb, on, bi;
    float l1, l2, e[4], pk[4], h, buf[16];   /* (bi: the next of buf's samples, worked out 16 at a time) */
    uint8_t (*col)[4];
    uint8_t *px;
    int8_t *wv;
} pp_t;
_Static_assert(sizeof(pp_t) <= sizeof brk_pic_mem, "the drums' picture's work fits brk_pic_mem");
#define pp (*(pp_t *)brk_pic_mem)   /* (2 Dec 2026: in kick.c's brk_pic_mem, as kick.c's kp: one picture at a time) */
BRK_COLD void perc_pic_start(uint32_t voice, const perc_voice_t *s, uint32_t rgb, uint8_t (*col)[4], uint8_t *px,
                             int8_t *wv, uint32_t n, uint32_t ms, uint32_t height)
{
    uint32_t k;
    pp.voice = voice % PERC_VOICES;
    pc_make(pp.voice, s, 1.0f, &pp.c);
    pic_c(&pp.c);
    for (k = 0; k < 6u; k++)
        pp.v.ph[k] = 0.0f;
    pp.v.hp1 = pp.v.hp2 = pp.v.lp = pp.v.last = pp.v.declick = 0.0f;
    pv_hit(&pp.v);
    pp.v.declick = 0.0f;
    pp.n = n;
    pp.per = ms * (BRK_SR / 1000u) / (n ? n : 1u);
    pp.i = pp.s = 0u;
    pp.rgb = rgb;
    pp.col = col;
    pp.px = px;
    pp.wv = wv;
    pp.h = (float)height;
    pp.l1 = pp.l2 = 0.0f;
    for (k = 0; k < 4u; k++)
        pp.e[k] = pp.pk[k] = 0.0f;
    pp.on = n && pp.per;
    pp.bi = 16u;
}
BRK_COLD int perc_pic_step(uint32_t ticks)   /* 1: done (or nothing begun) */
{
    static const float G[4] = {300.0f, 380.0f, 520.0f, 255.0f};
    uint32_t j;
    while (pp.on && ticks--) {
        float x;
        if (pp.bi >= 16u) {
            pic_run(pp.voice, &pp.v, &pp.c, pp.buf, 16u);
            pp.bi = 0u;
        }
        x = pp.buf[pp.bi++];
        if (pp.rgb) {
            float b[4];
            pp.l1 += (x - pp.l1) * 0.0285f;
            pp.l2 += (x - pp.l2) * 0.356f;
            b[0] = brk_absf(pp.l1);
            b[1] = brk_absf(pp.l2 - pp.l1);
            b[2] = brk_absf(x - pp.l2);
            b[3] = brk_absf(x);
            for (j = 0; j < 4u; j++) {
                pp.e[j] = b[j] > pp.e[j] ? b[j] : pp.e[j] * 0.9985f;
                pp.pk[j] = pp.e[j] > pp.pk[j] ? pp.e[j] : pp.pk[j];
            }
        } else {
            float a = brk_absf(x);
            pp.pk[0] = a > pp.pk[0] ? a : pp.pk[0];
            if (a > brk_absf(pp.pk[1]))
                pp.pk[1] = x;
        }
        if (++pp.s < pp.per)
            continue;
        if (pp.rgb)
            for (j = 0; j < 4u; j++)
                pp.col[pp.i][j] = (uint8_t)brk_clampf(pp.pk[j] * G[j], 0.0f, 255.0f);
        else {
            pp.px[pp.i] = (uint8_t)(brk_clampf(pp.pk[0], 0.0f, 1.0f) * pp.h + 0.5f);
            pp.wv[pp.i] = (int8_t)(brk_clampf(pp.pk[1], -1.0f, 1.0f) * pp.h);
        }
        for (j = 0; j < 4u; j++)
            pp.pk[j] = 0.0f;
        pp.s = 0u;
        if (++pp.i >= pp.n)
            pp.on = 0u;
    }
    return !pp.on;
}

/* the built-in sounds: level, tune, decay, tone, snap (the hat's cut), drive */
static const float PRESET[PERC_VOICES][PERC_PRESETS][6] = {
    {{0.80f, 0.36f, 0.50f, 0.60f, 0.60f, 0.10f},    /* 909 (0.9.97, FLEXOR's 909 Lab, kit A: 185 Hz, brighter noise,
                                                    * 220 ms; 0.45 0.40 0.50 0.55 before) */
     {0.75f, 0.65f, 0.20f, 0.70f, 0.70f, 0.20f},    /* TIGHT */
     {0.85f, 0.25f, 0.65f, 0.35f, 0.45f, 0.30f},    /* FAT */
     {0.85f, 0.55f, 0.45f, 0.60f, 0.75f, 0.85f}},   /* GABBER */
    {{0.60f, 0.65f, 0.25f, 0.60f, 0.70f, 0.00f},    /* 909 CH (0.9.97, kit A: metallic, bright, 70 ms; CLOSED
                                                    * 0.55 0.10 0.55 0.55 before) */
     {0.60f, 0.35f, 0.18f, 0.20f, 0.45f, 0.10f},    /* 808 */
     {0.55f, 0.65f, 0.68f, 0.60f, 0.70f, 0.00f},    /* 909 OH (0.9.97, kit A: 909 CH's colour, ~430 ms; OPEN before) */
     {0.65f, 0.80f, 0.15f, 0.85f, 0.70f, 0.80f}},   /* TRASH */
    {{0.75f, 0.35f, 0.45f, 0.40f, 0.45f, 0.10f},    /* CLAP 808 (snap: the bursts' spread) */
     {0.75f, 0.36f, 0.48f, 0.50f, 0.43f, 0.10f},    /* 909 (0.9.97, kit A: bursts ~10 ms apart, 1.1 kHz, a 250 ms
                                                    * tail; 0.55 0.35 0.60 0.35 0.15 before) */
     {0.70f, 0.60f, 0.15f, 0.55f, 0.20f, 0.10f},    /* TIGHT */
     {0.80f, 0.30f, 0.65f, 0.35f, 0.70f, 0.30f}},   /* BIG */
    {{0.0f}},                                      /* (the MELODY's place, empty) */
};
BRK_COLD void perc_preset(perc_voice_t *v, uint32_t voice, uint32_t i)
{
    const float *p = PRESET[voice % PERC_VOICES][i % PERC_PRESETS];
    v->level = p[0];
    v->tune = p[1];
    v->decay = p[2];
    v->tone = p[3];
    v->snap = p[4];
    v->drive = p[5];
}

/* LOAF BREAKER (0.9.97, FLEXOR: "les drums une base de 909", kit A of his 909 Lab): a new FM-1's and RESET's drums,
 * the preset each voice starts on: the 909s (the clap's is its second) */
const uint8_t PERC_DEF[PERC_VOICES] = {0u, 0u, 1u, 0u};
BRK_COLD void perc_defaults(perc_t *p)
{
    uint32_t k;
    for (k = 0; k < PERC_VOICES; k++)
        perc_preset(&p->v[k], k, PERC_DEF[k]);
    p->volume = 0.8f;
}
