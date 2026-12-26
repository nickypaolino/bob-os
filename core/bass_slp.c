/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP 3's basses (isod89, GPL-3.0, github.com/isod89/sloop3-fm1 c49c4b9): its engines ANALOG, DIGITAL, PHASE and TRIO as
 * published (third_party/sloop3), and around them the lines of its engine/sound.c that play one MONO voice: the envelopes, the
 * glide, the pitch's fall, the LFO, DIST. It works in blocks of 64; bobOS takes them in halves. Its settings are its presets'; his
 * keys play them two octaves down (PX_TRANS), here a note is the note, as on the 303. */
#include "bass_slp.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wshadow"
#endif
#if defined(H1_DEVICE) && !defined(PLAT_HOST) && !defined(__PI32V2__)
#define __PI32V2__ 1                             /* (gb.h: no string.h on the device) */
#endif
#include "../third_party/sloop3/engine/engine.h"
#undef GB_HOT
#define GB_HOT H1_RAM_DSP
#define ED va_ED
#define knee va_knee
#include "../third_party/sloop3/engine/va.c"
#undef ED
#undef knee
#define ED fm_ED
#include "../third_party/sloop3/engine/fm.c"
#undef ED
#undef TURN
#define ED pd_ED
#define wave pd_wave
#define bend pd_bend
#include "../third_party/sloop3/engine/pd.c"
#undef ED
#undef wave
#undef bend
#define ED tr_ED
#define knee tr_knee
#define st tr_st
#include "../third_party/sloop3/engine/trio.c"
#undef ED
#undef knee
#undef st
#undef K

const gb_engine *const gb_engines[] = {&gb_eng_va, 0, &gb_eng_fm, 0, &gb_eng_pd, 0, 0, 0, &gb_eng_trio};

/* his presets, as published: E0..E7, ATK DEC SUS REL, ENV > FILTER, (mono), DIST .., (arp), pairs, gain in 1/1000 */
typedef struct { uint8_t engine; int8_t e[8]; uint8_t env[4]; int8_t fenv; uint8_t mono, fx[4], arp[4]; int8_t x[8]; uint16_t gain; } BPre;
enum { PX_TRANS = 100 };
const char *const bslp_name[BSLP_N] = {"808 BOOM", "808 DIRTY", "SUB BASS", "PLUGG BASS", "REESE", "WOBBLE", "FUNK BASS", "MONO BASS", "FAT BASS", "CZ BASS", "FM BASS", "BASS GTR", "SAW BASS", "808 SLIDE"};
static const BPre PRE[BSLP_N] = {
    {ENG_VA, { 3, 0, 0, 0, 127, 0, 48, 0 }, { 0, 112, 0, 52 }, 0, 1, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { SP_GLIDE, 59, SP_GLMODE, 1, SP_EPIT, 18, PX_TRANS, -24 }, 629},
    {ENG_VA, { 3, 0, 0, 0, 96, 12, 118, 30 }, { 0, 108, 0, 46 }, 0, 1, { 24, 0, 0, 0 }, { 0, 0, 0, 0 }, { SP_GLIDE, 56, SP_GLMODE, 1, SP_EPIT, 24, PX_TRANS, -24 }, 453},
    {ENG_VA, { 3, 0, 0, 0, 127, 0, 10, 0 }, { 0, 60, 118, 24 }, 0, 1, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { SP_GLIDE, 40, PX_TRANS, -24, -1, -1, -1, -1 }, 579},
    {ENG_VA, { 2, 0, 0, 0, 92, 0, 30, 0 }, { 0, 96, 92, 34 }, 0, 1, { 0, 0, 0, 6 }, { 0, 0, 0, 0 }, { SP_GLIDE, 52, SP_GLMODE, 1, PX_TRANS, -24, -1, -1 }, 748},
    {ENG_VA, { 0, 22, 64, 0, 56, 22, 36, 40 }, { 0, 70, 118, 28 }, 0, 1, { 0, 22, 0, 6 }, { 0, 0, 0, 0 }, { SP_LRATE, 22, SP_LFLT, 10, PX_TRANS, -24, -1, -1 }, 830},
    {ENG_VA, { 0, 9, 64, 0, 38, 72, 62, 30 }, { 0, 64, 127, 22 }, 0, 1, { 10, 0, 0, 4 }, { 0, 0, 0, 0 }, { SP_LRATE, 74, SP_LFLT, 40, PX_TRANS, -24, -1, -1 }, 741},
    {ENG_VA, { 1, 6, 50, 0, 50, 30, 22, 64 }, { 0, 55, 62, 20 }, 30, 1, { 0, 0, 0, 4 }, { 0, 0, 0, 0 }, { SP_GLIDE, 50, SP_GLMODE, 1, PX_TRANS, -24, -1, -1 }, 1168},
    {ENG_VA, { 0, 4, 64, 0, 48, 36, 30, 64 }, { 0, 60, 70, 20 }, 44, 1, { 10, 0, 0, 4 }, { 0, 0, 0, 0 }, { PX_TRANS, -24, -1, -1, -1, -1, -1, -1 }, 1476},
    {ENG_TRIO, { 0, 0, -12, 9, 0, 72, 45, 64 }, { 0, 64, 80, 25 }, 40, 1, { 22, 0, 0, 6 }, { 0, 0, 0, 0 }, { PX_TRANS, -24, -1, -1, -1, -1, -1, -1 }, 1434},
    {ENG_PD, { 5, 0, 36, 70, 0, 0, 72, 0 }, { 0, 64, 64, 22 }, 0, 1, { 5, 0, 0, 4 }, { 0, 0, 0, 0 }, { SP_GLIDE, 36, PX_TRANS, -24, -1, -1, -1, -1 }, 1731},
    {ENG_FM, { 0, 1, 1, 1, 34, 40, 8, 0 }, { 0, 60, 70, 25 }, 0, 1, { 0, 0, 0, 6 }, { 0, 0, 0, 0 }, { SP_GLIDE, 36, PX_TRANS, -24, -1, -1, -1, -1 }, 1882},
    {ENG_FM, { 4, 1, 1, 2, 40, 30, 6, 0 }, { 0, 76, 40, 22 }, 0, 1, { 0, 0, 0, 6 }, { 0, 0, 0, 0 }, { PX_TRANS, -24, -1, -1, -1, -1, -1, -1 }, 2493},
    {ENG_VA, { 0, 6, 64, 0, 52, 30, 40, 64 }, { 0, 60, 60, 20 }, 30, 1, { 8, 0, 0, 4 }, { 0, 0, 0, 0 }, { PX_TRANS, -24, -1, -1, -1, -1, -1, -1 }, 1692},
    {ENG_VA, { 3, 0, 0, 0, 127, 0, 72, 0 }, { 0, 118, 0, 60 }, 0, 1, { 30, 0, 0, 0 }, { 0, 0, 0, 0 }, { SP_GLIDE, 82, SP_GLMODE, 1, SP_EPIT, 12, PX_TRANS, -24 }, 427},
};

typedef struct {
    gb_voice v;
    gb_patch p;
    float att_inc, att, dec_k, sus, rel_k, last, dist_st;
    uint32_t lfo_ph;
    float lfo, buf[GB_BLOCK];
    float k[8], bend;                            /* the knobs as set, 0..1; the pitch bend, semitones */
    uint8_t half, age, pre;
} BSlp;
_Static_assert(sizeof(BSlp) <= 1024u, "SLOOP's voice fits a track's state");
int16_t gb_sine[1025];
__attribute__((noinline)) H1_RAM_DSP float gb_flush(float x) { return (x < GB_TINY && x > -GB_TINY) ? 0.0f : x; }
__attribute__((noinline)) H1_RAM_DSP void gb_svf_set(gb_svf *f, float hz, float k)
{
    float g = gb_tan_pi(gb_clampf(hz * GB_ISR, 0.0001f, 0.47f));
    f->k = k;
    f->a1 = 1.0f / (1.0f + g * (g + k)); f->a2 = g * f->a1; f->a3 = g * f->a2;
}
SMALL void bslp_init(void)
{
    for (int i = 0; i <= 1024; i++) gb_sine[i] = (int16_t)(gb_sin_turn((float)(i & 1023) * (1.0f / 1024.0f)) * 32767.0f + (i < 512 ? 0.5f : -0.5f));
}
/* the voice's own parameters (his gb_sp: the ones a bass uses) */
const gb_pd gb_sp[SP_N] = {
    [SP_ATK] = {0, 127, 10}, [SP_DEC] = {0, 127, 70}, [SP_SUS] = {0, 127, 90}, [SP_REL] = {0, 127, 60}, [SP_EFLT] = {-64, 63, 0},
    [SP_EPIT] = {-64, 63, 0}, [SP_ESHP] = {-64, 63, 0}, [SP_LRATE] = {0, 127, 60}, [SP_LPIT] = {-64, 63, 0}, [SP_LFLT] = {-64, 63, 0},
    [SP_LSHP] = {-64, 63, 0}, [SP_GLIDE] = {0, 127, 0}, [SP_GLMODE] = {0, 1, 0}, [SP_FTYPE] = {0, 2, 0}, [SP_DIST] = {0, 127, 0},
};
static float gb_round(float x) { return x < 0.0f ? x - 0.5f : x + 0.5f; }
static void set(gb_patch *p, int k, int v)
{
    const gb_pd *d = k < 8 ? &gb_engines[p->engine]->ed[k] : &gb_sp[k];
    p->p[k] = gb_nv(v < d->min ? d->min : v > d->max ? d->max : v, d->min, d->max);
}
static float seg_k(float n) { return n < 1.0f ? 0.0f : gb_exp2f(-6.6365f / n); }
static float seg(const BSlp *b, int k) { return gb_time_ms((float)gb_pv(b->p.p, k)) * (0.001f * GB_SR); }
/* bobOS's eight knobs on his values: SRC K1..K4, then the AMP page's four. A knob's default is where the preset has it, 0 and
 * 100 are the ends of his range. The 303's CUTOFF RESO ENVMOD DECAY where the sound has something for them to do: a sine has
 * no resonance and nothing to sweep, and a sound that holds its level has no decay to hear */
enum { KS_FILTER, KS_SINE, KS_SUB, KS_REESE, KS_WOBBLE, KS_FM, KS_PD, KS_TRIO, KS_N };
typedef struct { uint8_t par; char nm[7]; } KSet;
static const KSet KSETS[KS_N][5] = {             /* K1..K4, and AMP K1 (then REL SLIDE DRIVE, all of them) */
    {{4, "CUTOFF"}, {5, "RESO"}, {SP_EFLT, "ENVMOD"}, {SP_DEC, "DECAY"}, {SP_SUS, "SUS"}},
    {{4, "CUTOFF"}, {6, "DIRT"}, {SP_EPIT, "PUNCH"}, {SP_DEC, "DECAY"}, {SP_SUS, "SUS"}},
    {{4, "CUTOFF"}, {6, "DIRT"}, {SP_EPIT, "PUNCH"}, {SP_SUS, "SUS"}, {SP_DEC, "DEC"}},
    {{4, "CUTOFF"}, {5, "RESO"}, {SP_EFLT, "ENVMOD"}, {1, "DETUNE"}, {SP_SUS, "SUS"}},
    {{4, "CUTOFF"}, {5, "RESO"}, {SP_EFLT, "ENVMOD"}, {SP_LRATE, "RATE"}, {SP_SUS, "SUS"}},
    {{4, "BRIGHT"}, {6, "FBACK"}, {SP_EFLT, "ENVMOD"}, {SP_DEC, "DECAY"}, {SP_SUS, "SUS"}},
    {{2, "BRIGHT"}, {6, "SUB"}, {SP_EFLT, "ENVMOD"}, {SP_DEC, "DECAY"}, {SP_SUS, "SUS"}},
    {{5, "CUTOFF"}, {6, "RESO"}, {SP_EFLT, "ENVMOD"}, {SP_DEC, "DECAY"}, {SP_SUS, "SUS"}},
};
static const uint8_t KS[BSLP_N] = {KS_SINE, KS_SINE, KS_SUB, KS_SINE, KS_REESE, KS_WOBBLE, KS_FILTER, KS_FILTER, KS_TRIO, KS_PD, KS_FM, KS_FM, KS_FILTER, KS_SINE};
static const KSet KREST[3] = {{SP_REL, "REL"}, {SP_GLIDE, "SLIDE"}, {SP_DIST, "DRIVE"}};
static const KSet *kset(int n, int i) { return i < 5 ? &KSETS[KS[n]][i] : &KREST[i - 5]; }
static int kpar(int n, int i) { return kset(n, i)->par; }
SMALL const char *bslp_knob_name(int n, int i) { return kset(n, i)->nm; }
int bslp_peak(int n) { return (kset(n, 1)->nm[0] == 'R') | (kpar(n, 2) == SP_EFLT) << 1 | (kset(n, 1)->nm[0] == 'D' || kset(n, 1)->nm[0] == 'F') << 2; }   /* its picture: 1 K2 is RESO, 2 K3 is ENVMOD (else PUNCH), 4 K2 is DIRT or FBACK */
int bslp_knob_of(int n, int what)                /* which knob is its DECAY (0) or its SUSTAIN (1), for the picture: -1 none */
{
    int i;
    for (i = 0; i < 5; i++) if (kpar(n, i) == (what ? SP_SUS : SP_DEC)) return i;
    return -1;
}
static const gb_pd FM_EMOD = {-12, 24, 0};       /* ENVMOD on the FM sounds: it is how much they modulate, and past these they are a sine or a buzz */
static const gb_pd *kpd(int n, int k) { return k == SP_EFLT && KS[n] == KS_FM ? &FM_EMOD : k < 8 ? &gb_engines[PRE[n].engine]->ed[k] : &gb_sp[k]; }
static int own(int n, int k)                     /* the preset's own value of parameter k */
{
    const BPre *x = &PRE[n];
    if (k < 8) return x->e[k];
    if (k >= SP_ATK && k <= SP_REL) return x->env[k - SP_ATK];
    if (k == SP_EFLT) return x->fenv;
    if (k == SP_DIST) return x->fx[0];
    for (int j = 0; j + 1 < 8 && (uint8_t)x->x[j] != 0xFF; j += 2) if (x->x[j] == k) return x->x[j + 1];
    return gb_sp[k].def;
}
SMALL int bslp_def(int n, int i)
{
    const gb_pd *d = kpd(n, kpar(n, i));
    return ((own(n, kpar(n, i)) - d->min) * 200 + (d->max - d->min)) / (2 * (d->max - d->min));
}
static int kval(int n, int i, float v)            /* knob i at v (0..1): his value */
{
    const int k = kpar(n, i), o = own(n, k);
    const gb_pd *d = kpd(n, k);
    const float df = (float)bslp_def(n, i) * 0.01f, off = v - df;
    return gb_absf(off) < 0.0001f ? o : (int)gb_round(off < 0.0f ? (float)d->min + (float)(o - d->min) * (v / df)
                                                                 : (float)o + (float)(d->max - o) * (off / (1.0f - df)));
}
SMALL const char *bslp_text(int n, int i, int v)
{
    static char s[4][5];                         /* (a page draws its four at once) */
    char *p = s[i & 3];
    int x, a;
    if (i > 3 || kpd(n, kpar(n, i))->min >= 0) return "";
    x = kval(n, i, (float)v * 0.01f);
    a = x < 0 ? -x : x;
    if (x) *p++ = x < 0 ? '-' : '+';
    if (a > 9) *p++ = (char)('0' + a / 10);
    *p++ = (char)('0' + a % 10);
    *p = 0;
    return s[i & 3];
}
static void hold(BSlp *b) { b->dec_k = seg_k(seg(b, SP_DEC)); b->sus = (float)gb_pv(b->p.p, SP_SUS) * (1.0f / 128.0f); }
SMALL void bslp_open(void *s, int n)
{
    BSlp *b = s;
    const BPre *x = &PRE[n];
    memset(b, 0, sizeof *b);
    b->pre = (uint8_t)n;
    b->p.engine = x->engine;
    for (int k = 0; k < SP_N; k++) if (k >= 8 || gb_engines[x->engine]->ed[k].max) set(&b->p, k, own(n, k));
    b->p.gain = (float)x->gain * 0.001f;
    b->last = -1.0f;
    for (int i = 0; i < 8; i++) b->k[i] = -1.0f;
    float na = seg(b, SP_ATK);
    b->att_inc = na < 1.0f ? 1.0f : 1.0f / na;
    hold(b);
}
__attribute__((noinline)) SMALL static void turned(BSlp *b, int i, float v)
{
    const int k = kpar(b->pre, i);
    b->k[i] = v;
    set(&b->p, k, kval(b->pre, i, v));
    if (k == SP_REL) b->rel_k = seg_k(seg(b, SP_REL));
    if (k == SP_DEC || k == SP_SUS) hold(b);
}
/* before a note and before every block, core 0 */
GB_HOT void bslp_panel(void *s, const f32 k[4], const f32 a[4], f32 bend)
{
    BSlp *b = s;
    b->bend = bend;
    for (int i = 0; i < 8; i++) {
        const float v = i < 4 ? k[i] : a[i - 4];
        if (v != b->k[i]) H1_FAR(turned)(b, i, v);
    }
}
int bslp_preset(const void *s) { return ((const BSlp *)s)->pre; }
static uint32_t mix32(uint32_t h) { h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16; return h; }
static void glide_to(BSlp *b, float from, int slide)
{
    gb_voice *v = &b->v;
    const float *q = b->p.p;
    int g = gb_pv(q, SP_GLIDE);
    if (from < 0.0f || (!g && !slide)) { v->pitch = v->pitch_tgt; v->gstep = 0.0f; return; }
    v->pitch = from;
    float blocks = gb_time_ms((float)(g ? g : 54)) * (0.001f * GB_SR / (float)GB_BLOCK), d = gb_absf(v->pitch_tgt - from);
    v->gstep = (g && !gb_pv(q, SP_GLMODE) ? 12.0f : d) / gb_maxf(blocks, 1.0f);
    if (v->gstep <= 0.0f) v->pitch = v->pitch_tgt;
}
void bslp_on(void *s, int note, f32 vel, int slide)
{
    BSlp *b = s;
    gb_voice *v = &b->v;
    const int fresh = v->state == V_FREE;
    if (slide && v->state == V_ON) {                             /* legato: the new pitch, the same envelope */
        float from = v->pitch;
        v->pitch_tgt = (float)note;
        if (vel > v->vel) v->vel = vel;
        glide_to(b, from, 1);
        b->last = (float)note;
        return;
    }
    if (v->state != V_ON) b->lfo_ph = 0;
    if (fresh) {
        memset(v, 0, sizeof *v);
        v->seed = mix32(((uint32_t)b->age + 1u) * 0x9E3779B9u ^ (uint32_t)note * 0x85EBCA6Bu) | 1u;
        v->pitch = -1.0f;
        b->half = 0;
    }
    float from = fresh ? b->last : v->pitch;
    v->state = V_ON; v->note = (uint8_t)note; v->eng = b->p.engine; b->age++;
    v->vel = vel; v->penv = 1.0f; v->eg = EG_ATT;
    b->att = fresh || b->att_inc < 1.0f / 64.0f ? b->att_inc : 1.0f / 64.0f;     /* onto a sound: 1.5 ms up from where it is, no click */
    v->pitch_tgt = (float)note;
    v->pan_l = 0.70710678f * b->p.gain;
    /* onto a sound that still rings, the oscillators run on: MONO, FAT and CZ start theirs at 0 again, a click each time */
    if (fresh || v->env < 1.0f / 512.0f || KS[b->pre] == KS_FM) gb_engines[b->p.engine]->start(v, &b->p, fresh);
    glide_to(b, from, slide);
    b->last = (float)note;
}
void bslp_off(void *s) { BSlp *b = s; if (b->v.state == V_ON) { b->v.state = V_REL; b->v.eg = EG_REL; } }
int bslp_done(const void *s) { return ((const BSlp *)s)->v.state == V_FREE; }

GB_HOT static void env_run(gb_voice *v, const BSlp *k, float *eb)
{
    int n = 0;
    float e = v->env;
    while (n < GB_BLOCK) {
        switch (v->eg) {
        case EG_ATT: {
            float inc = k->att;
            int run = (int)((1.0f - e) / inc) + 1, end = n + run < GB_BLOCK ? n + run : GB_BLOCK;
            for (; n < end; n++) { e += inc; eb[n] = e < 1.0f ? e : 1.0f; }
            if (e >= 1.0f) { e = 1.0f; v->eg = EG_DEC; }
            break; }
        case EG_DEC: {
            float kk = k->dec_k, su = k->sus;
            GB_UNROLL4
            for (; n < GB_BLOCK; n++) { e = su + (e - su) * kk; eb[n] = e; }
            { float d = e - su; if (d < 1e-6f && d > -1e-6f) e = su; }
            break; }
        case EG_REL: {
            float kk = k->rel_k;
            GB_UNROLL4
            for (; n < GB_BLOCK; n++) { e *= kk; eb[n] = e; }
            if (e < (1.0f / 4096.0f)) { e = 0.0f; v->eg = EG_IDLE; }
            break; }
        default: for (; n < GB_BLOCK; n++) eb[n] = 0.0f; e = 0.0f; break;
        }
    }
    v->env = e;
}
GB_HOT static void dist(float *l, int v, float *st)
{
    float g = gb_exp2f((float)v * (3.0f / 127.0f)), mk = 1.0f / (1.0f + (g - 1.0f) * 0.35f), bias = 0.12f;
    float c0 = gb_softclip(bias), a = 0.0028f, hl = *st;
    for (int n = 0; n < GB_BLOCK; n++) {
        hl += (l[n] - hl) * a;
        l[n] = (gb_softclip((l[n] - hl) * g + bias) - c0) * mk;
    }
    *st = gb_flush(hl);
}
GB_HOT static void block64(BSlp *b, float bnd)
{
    gb_voice *v = &b->v;
    const gb_patch *p = &b->p;
    const float *q = p->p;
    float *vb = b->buf, eb[GB_BLOCK];
    int n;
    if (v->state == V_FREE) { for (n = 0; n < GB_BLOCK; n++) vb[n] = 0.0f; return; }
    if (v->pitch != v->pitch_tgt) {
        float d = v->pitch_tgt - v->pitch;
        v->pitch = gb_absf(d) <= v->gstep || v->gstep <= 0.0f ? v->pitch_tgt : v->pitch + (d > 0.0f ? v->gstep : -v->gstep);
    }
    gb_mod m;
    float penv = v->penv, lfo = b->lfo;
    v->penv = gb_flush(penv * 0.9653f);
    m.env0 = v->env;
    env_run(v, b, eb);
    m.env1 = v->env;
    if (v->eg == EG_DEC && v->env < 1e-6f && m.env0 < 1e-6f && b->sus <= 0.0f) { for (n = 0; n < GB_BLOCK; n++) vb[n] = 0.0f; return; }
    m.lfo = lfo;
    m.pitch = v->pitch + v->fine + bnd + 0.1875f * (lfo * (float)gb_pv(q, SP_LPIT) + penv * (float)gb_pv(q, SP_EPIT));
    m.dt = gb_minf(gb_note_hz(m.pitch) * GB_ISR, 0.45f);
    float ef = (float)gb_pv(q, SP_EFLT) + (v->vel > (110.0f / 127.0f) ? 24.0f : 0.0f), lf = lfo * (float)gb_pv(q, SP_LFLT);
    m.cut0 = lf + m.env0 * ef;
    m.cut = lf + m.env1 * ef;
    m.shape = 64.0f + lfo * (float)gb_pv(q, SP_LSHP) + m.env1 * (float)gb_pv(q, SP_ESHP);
    gb_engines[v->eng]->render(v, p, &m, vb);
    float g = v->vel, pl = v->pan_l;
    GB_UNROLL4
    for (n = 0; n < GB_BLOCK; n++) { vb[n] *= eb[n] * g; vb[n] *= pl; }
    if (gb_pv(q, SP_DIST)) dist(vb, gb_pv(q, SP_DIST), &b->dist_st);
    if (v->eg == EG_IDLE) v->state = V_FREE;
}
GB_HOT void bslp_render(void *s, f32 *out)
{
    BSlp *b = s;
    int n;
    if (!b->half) {
        block64(b, b->bend);
        b->lfo_ph += (uint32_t)(gb_lfo_hz((float)gb_pv(b->p.p, SP_LRATE)) * (float)GB_BLOCK * GB_ISR * 4294967296.0f);
        b->lfo = gb_sin_turn((float)b->lfo_ph * (1.0f / 4294967296.0f));
    }
    for (n = 0; n < CTRL; n++) out[n] = b->buf[n + (b->half ? CTRL : 0)];
    b->half ^= 1u;
}
