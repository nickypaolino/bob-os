/* JUNO: PatttF's fm-106 (Juno-106; GPL-3.0-only), its voice, high-pass and chorus as published: third_party/fm106. The
 * second oscillator and the small differences between voices are Ultramaster KR-106's (third_party/kr106). This file sets
 * their panel from bobOS's, passes on notes, slides and accents, and copies the output. Its units are fm-106's: whole
 * numbers, 32768 = full scale. */
#include "juno.h"
#include "mathx.h"
#include "juno_patches.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wdeclaration-after-statement"
#endif
#ifdef H1_DEVICE
#define FM1_IRQ_TARGET 1         /* fm-106's tables that the voices read go to SRAM */
#endif
#define FM106_VCF_G1_RAM H1_POOL
#include "../third_party/fm106/fm106_tables.h"
#include "juno_g1.h"
#undef FM106_RAM_FUNC
#define FM106_RAM_FUNC H1_RAM_DSP
#define FM106_CHORUS_LEN 256u
#define FM106_KR_OSC JUNO_OSC_B
#include "../third_party/fm106/fm106_bus.h"

typedef struct JunoTrk {
    fm106_hpf_t hpf;
    fm106_chorus_t ch;
} JunoTrk;
typedef struct JunoSet { uint8_t hpf, chorus, level, lfo_rate, lfo_delay; } JunoSet;

static fm106_voice_t jv[JUNO_VSLOTS] H1_POOL;
static fm106_panel_t jp[JUNO_VSLOTS];
static kr106_variance_t jvar[JUNO_VSLOTS];
static int16_t jlfo[JUNO_BUS_SLOTS][CTRL];
static JunoTrk jt[JUNO_BUS_SLOTS] H1_POOL, jx H1_POOL;
static JunoSet js[NTRK];                         /* the track's settings; js_hpf, js_ch, js_vca: what the bus has now */
static uint8_t js_hpf[NTRK], js_ch[NTRK], jquiet[NTRK];
static f32 js_vca[NTRK], jtail[NTRK];
#define JX_BLOCKS 8u                             /* 6 ms */
static uint8_t jx_n, jx_t;
static uint32_t jl_ph[NTRK], jl_t[NTRK];
static uint8_t jkeys[NTRK];                      /* a key is down on the track: its LFO's delay runs */
static JunoKnobs jk_was[JUNO_VSLOTS];            /* what a voice's panel was last set from */
static uint16_t jk_id[JUNO_VSLOTS];
static uint8_t jkr, jrange[JUNO_VSLOTS];         /* the oscillator; a voice's DCO range */
static uint8_t jv_slot[NVOICE], jv_owner[JUNO_VSLOTS], jv_rr;
static uint8_t jb_slot[NTRK], jb_owner[JUNO_BUS_SLOTS], jb_rr;
static f32 jtune = 1.0f;
uint8_t juno_human = 1;                          /* 0: all voices the same (tests/juno) */

H1_INL int jv_acquire(int slot)
{
    int k;
    uint8_t s;
    if ((uint32_t)slot >= NVOICE) return 0;
    s = jv_slot[slot];
    if (s < JUNO_VSLOTS) return (int)s;
    for (k = 0; k < JUNO_VSLOTS; k++) {
        uint8_t cand = (uint8_t)((jv_rr + (uint8_t)k) % JUNO_VSLOTS);
        if (jv_owner[cand] == 0xFFu) {
            jv_rr = (uint8_t)((cand + 1u) % JUNO_VSLOTS);
            jv_slot[slot] = cand;
            jv_owner[cand] = (uint8_t)slot;
            return (int)cand;
        }
    }
    s = jv_rr;
    jv_rr = (uint8_t)((s + 1u) % JUNO_VSLOTS);
    if (jv_owner[s] < NVOICE) jv_slot[jv_owner[s]] = 0xFFu;
    jv_slot[slot] = s;
    jv_owner[s] = (uint8_t)slot;
    return (int)s;
}

SMALL int juno_vslot(int slot) { return jv_acquire(slot); }

SMALL void juno_free(int slot)
{
    uint8_t s;
    if ((uint32_t)slot >= NVOICE) return;
    s = jv_slot[slot];
    if (s < JUNO_VSLOTS) {
        jv_slot[slot] = 0xFFu;
        if (jv_owner[s] == (uint8_t)slot) jv_owner[s] = 0xFFu;
    }
}

static SMALL void jb_reset_slot(int b)
{
    fm106_hpf_init(&jt[b].hpf);
    fm106_chorus_init(&jt[b].ch);
}

static SMALL int jb_acquire(int t)
{
    uint8_t b = 0xFFu;
    int k;
    t &= 7;
    if (jb_slot[t] < JUNO_BUS_SLOTS) return (int)jb_slot[t];
    for (k = 0; k < (int)JUNO_BUS_SLOTS; k++) {
        uint8_t cand = (uint8_t)((jb_rr + (uint8_t)k) % JUNO_BUS_SLOTS);
        if (jb_owner[cand] == 0xFFu) { b = cand; break; }
    }
    if (b >= JUNO_BUS_SLOTS) {
        for (k = 0; k < (int)JUNO_BUS_SLOTS; k++) {
            uint8_t cand = (uint8_t)((jb_rr + (uint8_t)k) % JUNO_BUS_SLOTS);
            if (jquiet[jb_owner[cand]] >= 12u) { b = cand; break; }
        }
    }
    if (b >= JUNO_BUS_SLOTS) b = jb_rr;
    jb_rr = (uint8_t)((b + 1u) % JUNO_BUS_SLOTS);
    if (jb_owner[b] < NTRK) {
        uint8_t old = jb_owner[b];
        if (jx_t == old) jx_n = 0u;
        jb_slot[old] = 0xFFu;
        jquiet[old] = 255u;
    }
    jb_slot[t] = b;
    jb_owner[b] = (uint8_t)t;
    jb_reset_slot((int)b);
    js_hpf[t] = jt[b].hpf.mode;
    js_ch[t] = jt[b].ch.mode;
    jquiet[t] = 255u;
    return (int)b;
}

const char *const juno_chorus_name[3] = {"OFF", "I", "II"};
const char *const juno_hpf_name[4] = {"BOOST", "FLAT", "236", "754"};

/* ---- the panel ------------------------------------------------------------------------ */
enum { JS_RATE, JS_DELAY, JS_DCOLFO, JS_PWM, JS_SUB, JS_NOISE, JS_HPF, JS_CUT, JS_RES, JS_ENV, JS_VCFLFO, JS_KBD, JS_LEVEL,
       JS_A, JS_D, JS_S, JS_R };
/* Curated producer order by musical role (Sprint 13):
 * 0..9 Pads | 10..27 Plucks & Stabs | 28..32 Leads | 33..45 E-Pianos & Keys | 46..56 Organs
 * 57..63 Strings | 64..82 Brass & Winds | 83..90 Bells | 91..95 Synth Bass | 96..104 Sweeps/Wah | 105..127 FX & Drums */
static const uint8_t JUNO_ORDER[JUNO_NPATCH] H1_HOT = {
      0,   1,  31,  30,   6,  33,  27,  32,  28,  29,
      4,  16,  17,   5,  15,  18,   3,  20,  12,  13,  14,  19,  21,  22,  23,  24,  25,  26,
     65,  66,  67,  68,  69,
     41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  52,  53,
     54,  55,  56,  58,  59,  57,  60,  61,  62,  63,  64,
     35,  34,  36,  37,  38,  39,  40,
      7,  70,  71,  72,  73,  74,  75,  76,  77,  78,  79,  80,  81,  82,  83,  84,  85,  86,  87,
     88,  89,  90,  91,  92,  93,  94,  95,
      2,   8,   9,  10,  11,
    103, 104, 105, 106, 107, 108, 109, 110, 111,
    112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127,
     96,  97,  98,  99, 100, 101, 102
};
H1_INL int juno_raw(int p) { return (int)JUNO_ORDER[p >= 0 && p < JUNO_NPATCH ? p : 0]; }
H1_INL const JunoPatch *patch_of(int p) { return &JUNO_PATCH[juno_raw(p)]; }

/* knob i as the patch has it, in the Juno's own units: PWM and SUB are 0 where the patch has that wave off */
static int mid_of(const JunoPatch *p, int i)
{
    static const uint8_t SL[12] = {JS_PWM, JS_SUB, JS_NOISE, 0, JS_CUT, JS_RES, JS_ENV, JS_HPF, JS_A, JS_D, JS_S, JS_R};
    int v = p->s[SL[i]];
    if (i == 0) return p->a & 1u ? v : 0;
    if (i == 1) return p->a & 4u ? v : 0;
    if (i == 3) return p->a >> 3 & 3;
    if (i == 6) return p->b & 2u ? -v : v;
    return v;
}
H1_INL int chorus_of(int knob) { return iclamp((knob + 25) / 50, 0, 2); }
int juno_chorus_of(int knob) { return chorus_of(knob); }
int juno_chorus_knob(int mode) { return mode <= 0 ? 0 : mode == 1 ? 50 : 100; }

static int def_of(int i, int mid)
{
    if (i == 3) return juno_chorus_knob(mid);
    if (i == 7) return mid;
    if (i == 6) return 50 + (mid * 100 + (mid >= 0 ? 127 : -127)) / 254;
    return mid > 0 ? imax(1, (mid * 200 + 127) / 254) : 0;
}
/* 0..100 on the page runs the slider's whole travel and passes exactly through the patch's setting at its default */
static APART f32 knob_to(int i, int mid, f32 v)
{
    f32 d = (f32)def_of(i, mid), lo = i == 6 ? -127.0f : 0.0f, m = (f32)mid;
    if (absf(v - d) < 0.01f) return m;
    if (v < d) {
        v /= d;                                  /* CUTOFF: slower where it closes, as that is where most is heard */
        return lo + (m - lo) * (i == 4 ? v * sqrtfx(v) : v);
    }
    v = (v - d) / (100.0f - d);
    return m + (127.0f - m) * (i == 4 ? v * (0.4f + 0.6f * v) : v);
}
static uint8_t u7(f32 x) { return (uint8_t)iclamp((int)(x + 0.5f), 0, 127); }

/* Exact 12 contiguous category boundaries in JUNO_ORDER[128] (algo space, NOT raw JUNO_PATCH space!):
 * 0 Pads, 10 Plucks, 28 Leads, 33 Keys, 46 Organs, 57 Strings, 64 Brass, 74 Winds, 83 Bells, 91 Bass, 96 FX, 121 Drums */
static const uint8_t JUNO_CAT_OFF[12] = {0, 10, 28, 33, 46, 57, 64, 74, 83, 91, 96, 121};
static const char *const JUNO_CAT_NM[12] = {
    "PADS", "PLUCKS", "LEADS", "KEYS", "ORGANS", "STRINGS",
    "BRASS", "WINDS", "BELLS", "BASS", "FX", "DRUMS"
};
SMALL int juno_cat_jump(int cur, int dir)
{
    int c = 0, i;
    for (i = 11; i >= 0; i--)
        if (cur >= (int)JUNO_CAT_OFF[i]) { c = i; break; }
    if (dir > 0) c = (c + 1) % 12;
    else if (dir < 0) c = (c + 11) % 12;
    return (int)JUNO_CAT_OFF[c];
}
SMALL const char *juno_cat_name(int algo)
{
    int c = 0, i;
    for (i = 11; i >= 0; i--)
        if (algo >= (int)JUNO_CAT_OFF[i]) { c = i; break; }
    return JUNO_CAT_NM[c];
}
SMALL void juno_cat_toast(int algo)
{
    char tb[28];
    const char *cat = juno_cat_name(algo);
    const char *nm = juno_name(algo);
    int k = 0;
    while (*cat && k < 10) tb[k++] = *cat++;
    if (k < 22) { tb[k++] = ':'; tb[k++] = ' '; }
    while (*nm && k < 24) tb[k++] = *nm++;
    tb[k] = 0;
    h1_toast(tb);
}
SMALL void juno_strip(TrackStrip *ts, int patch)
{
    const JunoPatch *p = patch_of(patch);
    int i;
    for (i = 0; i < 4; i++) {
        ts->src[i] = (uint8_t)def_of(i, mid_of(p, i));
        ts->flt[i] = (uint8_t)def_of(i + 4, mid_of(p, i + 4));
        ts->amp[i] = (uint8_t)def_of(i + 8, mid_of(p, i + 8));
    }
}
H1_RAM_DSP void juno_knobs(JunoKnobs *k, const TrackStrip *ts)
{
    int i;
    for (i = 0; i < 4; i++) {
        k->v[i] = (f32)ts->src[i];
        k->v[i + 4] = (f32)ts->flt[i];
        k->v[i + 8] = (f32)ts->amp[i];
    }
}
SMALL const char *juno_name(int patch)
{
    const char *s = JUNO_NAMES;
    if (patch < 0 || patch >= JUNO_NPATCH) return "";
    patch = juno_raw(patch);
    while (patch--) while (*s++) ;
    return s;
}

/* a voice's panel anew: a knob, a lock or the LFO moved one of its settings, or it has another patch */
static SMALL void panel_new(int slot, int patch, const JunoKnobs *k)
{
    const JunoPatch *p = patch_of(patch);
    fm106_panel_t *e = &jp[slot];
    fm106_voice_t *v = &jv[slot];
    const kr106_variance_t *h = &jvar[slot];
    f32 x[12];
    int i;
    jk_was[slot] = *k;
    for (i = 0; i < 12; i++) x[i] = i == 3 || i == 7 ? k->v[i] : knob_to(i, mid_of(p, i), k->v[i]);
    e->dco_pwm_depth = u7(x[0]);
    v->dco.saw_on = p->a >> 1 & 1u;
    v->dco.pulse_on = (uint8_t)((p->a & 1u) || x[0] >= 0.5f);     /* PWM up from 0 brings the pulse in where the patch has none */
    v->dco.sub_level = u7(x[1]);
    v->dco.sub_on = v->dco.sub_level > 0u;
    v->dco.noise_level = u7(x[2]);
    e->vcf_cutoff14 = (uint16_t)iclamp((int)(x[4] * 128.0f + 0.5f), 0, 127 * 128);
    e->vcf_resonance = u7(x[5]);
    e->vcf_env_mod = u7(absf(x[6]));
    e->vcf_env_polarity = x[6] < 0.0f;
    e->vcf_lfo_mod = p->s[JS_VCFLFO];
    e->vcf_kbd_track = p->s[JS_KBD];
    e->dco_lfo_depth = p->s[JS_DCOLFO];
    e->dco_pwm_mode = p->b & 1u;
    e->vca_mode = p->a >> 7;
    e->osc_kr = jkr;
    fm106_adsr_params(&v->adsr, u7(x[8]), u7(x[9]), u7(x[10]), u7(x[11]));
    e->trim_vca = e->trim_width = 1.0f;
    e->trim_freq = 0.0f;
    e->trim_pw_lo = 0;
    e->pw_step = FM106_PW_STEP;
    if (juno_human) {                            /* KR106Voice: pw = pwMin + pw * (pwMax - pwMin), 50..95% */
        e->trim_vca = h->VcaGainScale;
        e->trim_width = h->VcfWidthTrim;
        e->trim_freq = h->VcfFrqTrim;
        e->trim_pw_lo = (int32_t)(h->PwMinOffset * 4294967296.0f);
        e->pw_step = (uint32_t)((0.45f + h->PwMaxOffset - h->PwMinOffset) * (4294967296.0f / 105.0f));
    }
    jrange[slot] = p->a >> 5 & 3u;
}
/* every voice, every block: fast path in RAM, cold panel_new / knob_to in Flash */
APART H1_RAM_DSP void juno_panel(int slot, int t, int patch, const JunoKnobs *k, int lead)
{
    const int s = jv_acquire(slot);
    const JunoPatch *p = patch_of(patch);
    const uint16_t id = (uint16_t)(1u + (uint32_t)patch + ((uint32_t)jkr << 8) + ((uint32_t)juno_human << 9));
    int i, same = jk_id[s] == id;
    if (lead) {
        js[t].hpf = (uint8_t)iclamp((int)(k->v[7] + 0.5f), 0, 3);
        js[t].chorus = (uint8_t)chorus_of((int)(k->v[3] + 0.5f));
        js[t].level = p->s[JS_LEVEL];
        js[t].lfo_rate = p->s[JS_RATE];
        js[t].lfo_delay = p->s[JS_DELAY];
    }
    if (same) {                                  /* an LFO on CUTOFF moves this one setting, every block */
        for (i = 0; i < 12 && same; i++) same = i == 4 || k->v[i] == jk_was[s].v[i];
        if (same) {
            if (k->v[4] != jk_was[s].v[4]) {
                jk_was[s].v[4] = k->v[4];
                jp[s].vcf_cutoff14 = (uint16_t)iclamp((int)(H1_FAR(knob_to)(4, p->s[JS_CUT], k->v[4]) * 128.0f + 0.5f), 0, 127 * 128);
            }
            return;
        }
    }
    jk_id[s] = id;
    H1_FAR(panel_new)(s, patch, k);
}

APART H1_RAM_DSP void juno_pitch(int slot, int note, f32 semis)
{
    const int s = jv_acquire(slot);
    fm106_voice_t *v = &jv[s];
    uint32_t inc = fm106_calc_inc((uint32_t)note, 0, jrange[s]);
    if (jtune != 1.0f || absf(semis) > 0.0005f) {
        f32 f = (f32)inc * jtune;
        if (absf(semis) > 0.0005f) f *= exp2fx(semis * (1.0f / 12.0f));
        inc = (uint32_t)minf(f, 2.1e9f);
    }
    v->base_inc = inc;
    if (!v->gliding) v->curr_inc = inc;
}

/* ---- notes ---------------------------------------------------------------------------- */
/* A hand's or a step's velocity: 127 is the plain Juno, which has none; under it fm-106's own step velocity */
static void vel_of(fm106_voice_t *v, int vel, int accent)
{
    v->seq_accent = accent != 0;
    v->seq_vel = (uint8_t)(accent ? 127 : vel >= 127 ? 0 : imax(1, vel * 96 / 127));
}
static SMALL f32 juno_vca_scale(uint8_t seq_vel, uint8_t seq_accent)
{
    if (seq_vel == 0u) return 1.0f;
    if (seq_accent) return 1.22f;
    if (seq_vel < 96u) return 0.25f + 0.75f * ((f32)seq_vel * (1.0f / 96.0f));
    if (seq_vel > 100u) return 1.0f + 0.16f * ((f32)(seq_vel - 100u) * (1.0f / 27.0f));
    return 1.0f;
}
/* after juno_panel and juno_pitch */
SMALL void juno_on(int slot, int t, int note, int vel, int accent, int ringing)
{
    const int s = jv_acquire(slot);
    fm106_voice_t *v = &jv[s];
    if (!ringing) {                                          /* fresh note or different patch: clear stale ADSR/VCA/VCF energy! */
        v->adsr.stage = FM106_ENV_IDLE;
        v->adsr.env14 = v->adsr.env_prev = v->adsr.env_next = 0;
        v->vca_slew = 0.0f;
        v->vcf_slew = 0;
        v->dc_post_osc = 0.0f;
        v->dc_post_vcf = 0.0f;
        fm106_vcf_init(&v->vcf);
#ifdef H1_FUZZ
        v->vcf.noise_seed = 123456789u + (uint32_t)s * 2654435761u;
#endif
    }
    if (ringing == 2 && v->vca_slew > 0.0f) {                /* exact-same-pitch cross-source takeover: preserve VCA continuity */
        f32 g0 = juno_vca_scale(v->seq_vel, v->seq_accent);
        vel_of(v, vel, accent);
        {
            f32 g1 = juno_vca_scale(v->seq_vel, v->seq_accent);
            if (g0 != g1) v->vca_slew = clampf(v->vca_slew * (g0 / g1), 0.0f, 32767.0f);
        }
    } else {
        vel_of(v, vel, accent);
    }
    jl_t[t] = 0;
    fm106_voice_on(v, &jp[s], (uint32_t)note, ringing != 0);
}
SMALL void juno_slide(int slot, int t, int note, int vel, int accent)
{
    const int s = jv_acquire(slot);
    fm106_voice_t *v = &jv[s];
    uint32_t to;
    vel_of(v, vel, accent);
    to = v->base_inc;                            /* (juno_pitch sets the new one; the slide starts from the old) */
    if (!v->gliding) v->curr_inc = to;
    v->gliding = 1;
    H1_FAR(juno_pitch)(slot, note, 0.0f);
    fm106_voice_slide(v, &jp[s], (uint32_t)note, v->base_inc, (uint8_t)(accent != 0));
    (void)t;
}
SMALL void juno_off(int slot)
{
    uint8_t s = (uint32_t)slot < NVOICE ? jv_slot[slot] : 0xFFu;
    if (s >= JUNO_VSLOTS || !jv[s].gate) return;
    jv[s].gate = 0;
    fm106_adsr_gate_off(&jv[s].adsr);
}
SMALL int juno_done(int slot)
{
    uint8_t s = (uint32_t)slot < NVOICE ? jv_slot[slot] : 0xFFu;
    const fm106_voice_t *v;
    if (s >= JUNO_VSLOTS) return 1;
    v = &jv[s];
    return v->adsr.stage == FM106_ENV_IDLE && !v->gate && v->vca_slew <= 0.1f;
}
#include "cal.h"
H1_RAM_DSP f32 juno_trim(int p) { return p >= 0 && p < JUNO_NPATCH ? cal_lin(cal_tab[CAL_AT_JUNO + p]) : 1.0f; }
f32 juno_level(int slot)
{
    uint8_t s = (uint32_t)slot < NVOICE ? jv_slot[slot] : 0xFFu;
    return s < JUNO_VSLOTS ? (f32)jv[s].vca_slew * (1.0f / 32768.0f) : 0.0f;
}
APART void juno_osc(int kr)
{
#if JUNO_OSC_B
    int i;
    if (jkr == (kr != 0)) return;
    jkr = kr != 0;
    for (i = 0; i < JUNO_VSLOTS; i++) {          /* the other one goes on from the same phase */
        if (jkr) kr106_osc_reset(&jv[i].kr, &jv[i].dco);
        else { jv[i].dco.ph = (uint32_t)(jv[i].kr.mPos * 16777216.0f) << 8; jv[i].dco.sub_state = jv[i].kr.mSubState; }
    }
#else
    (void)kr;
#endif
}

/* ---- the LFO, as fm106_audio_render has it --------------------------------------------- */
APART H1_RAM_DSP void juno_lfo(int t)
{
    const int b = H1_FAR(jb_acquire)(t);
    const uint32_t step = (uint32_t)js[t].lfo_rate * 12000u;
    const uint32_t delay_samples = (uint32_t)js[t].lfo_delay * 520u, ramp_samples = 11025u;
    uint32_t ph = jl_ph[t], at = jl_t[t];
    int16_t *o = jlfo[b];
    int i;
    FM106_UNROLL
    for (i = 0; i < CTRL; i++) {
        int32_t tri;
        ph += step;
        tri = (int32_t)(ph >> 16) - 32768;
        if (tri < 0) tri = -tri;
        o[i] = (int16_t)((tri - 16384) << 1);
    }
    jl_ph[t] = ph;
    if (js[t].lfo_delay == 0u) return;
    if (!jkeys[t] || at + CTRL <= delay_samples) {       /* not begun */
        for (i = 0; i < CTRL; i++) o[i] = 0;
        if (jkeys[t]) jl_t[t] = at + CTRL;
        return;
    }
    for (i = 0; i < CTRL; i++) {
        int32_t amp = 32767;
        if (at < delay_samples) amp = 0;
        else if (at < delay_samples + ramp_samples) amp = (int32_t)(((at - delay_samples) * 194783u) >> 16);
        if (at < 0xFFFFFFFFu) at++;
        o[i] = (int16_t)(((int32_t)o[i] * amp) >> 15);
    }
    jl_t[t] = at;
}

/* ---- the voice ------------------------------------------------------------------------ */
H1_RAM_DSP void juno_render(Voice *v, const Blk *b, f32 *out, int n)
{
    uint8_t s = v->idx < NVOICE ? jv_slot[v->idx] : 0xFFu;
    uint8_t bs = jb_slot[v->trk & 7u];
    (void)b;
    if (s >= JUNO_VSLOTS || bs >= JUNO_BUS_SLOTS) {
        int i;
        for (i = 0; i < n; i++) out[i] = 0.0f;
        return;
    }
    fm106_render_voice(&jp[s], &jv[s], jlfo[bs], out);
}

/* ---- the track: high-pass, VCA level, chorus, as fm106_audio_render has them ------------- */
void juno_cut(int t, f32 last) { jtail[t] += last; }

#if CTRL != 32
#error "fm106_voice.h and fm106_bus.h work in blocks of 32"
#endif
static const uint32_t CH_INC[4] = {0u, 50098u, 84114u, 950112u};         /* as in fm106_chorus_process */
SMALL int juno_ringing(int t)
{
    uint8_t b = jb_slot[t & 7];
    if (b >= JUNO_BUS_SLOTS) return 0;
    if (jquiet[t] < 12u) return 1;
    if (jquiet[t] == 12u) {
        uint32_t k;
        for (k = 0; k < FM106_CHORUS_LEN; k++) jt[b].ch.buf[k] = 0;
        fm106_bbd_filter_init(&jt[b].ch.filt_in);
        fm106_bbd_filter_init(&jt[b].ch.filt_l);
        fm106_bbd_filter_init(&jt[b].ch.filt_r);
        jt[b].ch.line_l.s = jt[b].ch.line_r.s = 0.0f;
        jquiet[t] = 13u;
    }
    if (jx_t == t) jx_n = 0u;
    js_vca[t] = (f32)FM106_VCA_LAW[js[t].level & 127u] * (1.0f / 4096.0f);
    jl_ph[t] += (uint32_t)js[t].lfo_rate * 12000u * CTRL;
    jt[b].ch.lfo_ph += CH_INC[jt[b].ch.mode & 3u] * CTRL;
    return 0;
}

/* A track's block for its bus: its voices together (and what was taken away, fading), with the settings it was made with.
 * The bus runs in the next block, beside the voices, on whichever core has room (synth.c) */
static f32 jraw[JUNO_BUS_SLOTS][CTRL];
static uint8_t jany[NTRK];
static JunoSet jset[NTRK];
APART H1_RAM_DSP void juno_sum(int t, uint32_t vmask, const f32 (*made)[CTRL], int ref_patch)
{
    const int b = H1_FAR(jb_acquire)(t);
    f32 tail = jtail[t];
    const f32 ref_g = juno_trim(ref_patch) * (f32)FM106_VCA_LAW[patch_of(ref_patch)->s[JS_LEVEL] & 127u];
    f32 *raw = jraw[b];
    int k, n, any = 0;
    for (k = 0; k < NVOICE; k++) {
        const f32 *x = made[k];
        f32 e, de, rel = 1.0f;
        if (!(vmask >> k & 1u)) continue;
        if ((int)voices[k].sample != ref_patch) {
            f32 vg = juno_trim(voices[k].sample) * (f32)FM106_VCA_LAW[patch_of(voices[k].sample)->s[JS_LEVEL] & 127u];
            rel = clampf(vg / maxf(1.0f, ref_g), 0.04f, 2.0f);
        }
        e = voices[k].env_prev * rel;            /* 1 but for a voice being cut or cross-patch trim match */
        de = (voices[k].env * rel - e) * (1.0f / (f32)CTRL);
        if (!any) for (n = 0; n < CTRL; n++) { raw[n] = x[n] * e; e += de; }
        else for (n = 0; n < CTRL; n++) { raw[n] += x[n] * e; e += de; }
        any = 1;
    }
    if (!any) for (n = 0; n < CTRL; n++) raw[n] = 0.0f;
    if (tail != 0.0f) {
        f32 q = tail;
        for (n = 0; n < CTRL; n++) { raw[n] += q; q *= 0.945f; }
        tail *= 0.1637f;                         /* 0.945 ^ 32 */
        jtail[t] = absf(tail) < 0.01f ? 0.0f : tail;
    }
    jany[t] = (uint8_t)any;
    jset[t].hpf = js[t].hpf;
    jset[t].chorus = js[t].chorus;
    jset[t].level = js[t].level;
}

static __attribute__((noinline)) H1_RAM_DSP void juno_bus(int t, f32 *l, f32 *r)
{
    uint8_t bs = jb_slot[t & 7];
    JunoTrk *j;
    const JunoSet *s = &jset[t];
    const f32 *raw;
    f32 v1 = (f32)FM106_VCA_LAW[s->level > 127u ? 127u : s->level] * (1.0f / 4096.0f), dv, pk = 0.0f;
    int i;
    if (bs >= JUNO_BUS_SLOTS) {
        for (i = 0; i < CTRL; i++) l[i] = r[i] = 0.0f;
        return;
    }
    j = &jt[bs];
    raw = jraw[bs];
    if (!jany[t] && jtail[t] == 0.0f) {          /* no voices left: bleed sub-Hz DC cap charge smoothly (~6 ms tau) */
        j->hpf.dc_state *= 0.88f;
        j->hpf.bb_s1 *= 0.88f;
        j->hpf.bb_s2 *= 0.88f;
        if (absf(j->hpf.dc_state) < 1.0e-4f) j->hpf.dc_state = 0.0f;
        if (absf(j->hpf.bb_s1) < 1.0e-4f) j->hpf.bb_s1 = 0.0f;
        if (absf(j->hpf.bb_s2) < 1.0e-4f) j->hpf.bb_s2 = 0.0f;
    }
    if (jquiet[t] >= 12u) {                      /* from silence there is nothing to fade */
        if (jx_t == t) jx_n = 0u;
        j->hpf.mode = js_hpf[t] = s->hpf;
        j->ch.mode = js_ch[t] = s->chorus;
        j->ch.line_l.s = j->ch.line_r.s = 0.0f;
        js_vca[t] = v1;
    }
    dv = v1 == js_vca[t] ? 0.0f : (v1 - js_vca[t]) * (1.0f / (f32)CTRL);
    if (jx_n == 0u && (js_hpf[t] != s->hpf || js_ch[t] != s->chorus)) {
        uint32_t k, *a = (uint32_t *)&jx, *b = (uint32_t *)j;            /* another switch position: the old one runs on in jx */
        for (k = 0; k < sizeof(JunoTrk) / 4u; k++) a[k] = b[k];
        j->hpf.mode = js_hpf[t] = s->hpf;
        j->ch.mode = js_ch[t] = s->chorus;
        jx_n = JX_BLOCKS;
        jx_t = (uint8_t)t;
    }
    fm106_bus_block(&j->hpf, &j->ch, raw, js_vca[t], dv, l, r);
    if (jx_n != 0u && jx_t == t) {               /* and crosses to the new one: no click */
        f32 ol[CTRL], or_[CTRL], x = (f32)(JX_BLOCKS - jx_n) * (1.0f / (f32)JX_BLOCKS);
        fm106_bus_block(&jx.hpf, &jx.ch, raw, js_vca[t], dv, ol, or_);
        for (i = 0; i < CTRL; i++) {
            f32 y = x * x * (3.0f - 2.0f * x);
            l[i] = ol[i] + (l[i] - ol[i]) * y;
            r[i] = or_[i] + (r[i] - or_[i]) * y;
            x += 1.0f / (f32)(JX_BLOCKS * CTRL);
        }
        jx_n--;
    }
    js_vca[t] = v1;
    for (i = 0; i < CTRL; i++) pk = maxf(pk, maxf(absf(l[i]), absf(r[i])));
    jquiet[t] = jany[t] || pk > 1.5f ? 0u : (uint8_t)(jquiet[t] < 250u ? jquiet[t] + 1u : 250u);
}
/* what that will take, as mach_meta's cost has it */
SMALL int juno_bus_cost(int t) { return jset[t].chorus || js_ch[t] ? 6 : 2; }

void juno_keys(int t, int down) { jkeys[t] = (uint8_t)down; }

f32 juno_out[JUNO_BUS_SLOTS][2][CTRL];
SMALL const f32 *juno_bus_out(int t, int ch)
{
    uint8_t b = jb_slot[t & 7];
    return b < JUNO_BUS_SLOTS ? juno_out[b][ch & 1] : 0;
}
APART H1_RAM_DSP void juno_job(uint32_t tracks)
{
    int t;
    for (t = 0; t < NTRK; t++)
        if ((tracks >> t & 1u) && jb_slot[t] < JUNO_BUS_SLOTS)
            juno_bus(t, juno_out[jb_slot[t]][0], juno_out[jb_slot[t]][1]);
}

SMALL void juno_init(f32 sr)
{
    int i;
    {
        const int8_t *odd = JUNO_G1_ODD;
        int32_t a = JUNO_G1_FIRST, d = 0;
        int32_t was = 0;
        for (i = 0; i < 128; i++) fm106_g1r[i] = 0u;
        for (i = 0; i < 4096; i++) {
            int c = (int)(JUNO_G1_DD[i >> 4] >> 2 * (i & 15) & 3u);
            d += c == 3 ? *odd++ : c == 2 ? -1 : c;
            a += d;
            if (i == 2047) fm106_g1x[0] = (uint16_t)a;
            if (i == 3379) fm106_g1x[1] = (uint16_t)a;
            if (i == 3071) fm106_g1x[2] = (uint16_t)a;
            if (i & 1) was = a;
            else {
                fm106_g1e[i >> 1] = (uint16_t)a;
                if (i) {                         /* (& 3: the three jumps do not fit, fm106_g1x has them) */
                    const int h = (i >> 1) - 1;
                    fm106_g1r[h >> 4] |= ((uint32_t)(was - ((fm106_g1e[h] + a) >> 1) + 1) & 3u) << (2 * (h & 15));
                }
            }
        }
        fm106_g1e[2048] = (uint16_t)was;         /* (after the last: so that one needs no more than its 2 bits) */
        fm106_g1r[127] |= ((uint32_t)(was - ((fm106_g1e[2047] + was) >> 1) + 1) & 3u) << 30;
    }
    jx_n = 0u;
    jv_rr = jb_rr = 0u;
    jtune = 44100.0f / sr;                       /* fm-106's tables are for 44,100 Hz: only the pitch needs it */
    for (i = 0; i < NVOICE; i++) jv_slot[i] = 0xFFu;
    for (i = 0; i < JUNO_VSLOTS; i++) {
        uint8_t *p = (uint8_t *)&jv[i];
        uint32_t k;
        jv_owner[i] = 0xFFu;
        for (k = 0; k < sizeof jv[i]; k++) p[k] = 0;
        jv[i].note = 255u;
        jk_id[i] = 0u;
        fm106_dco_init(&jv[i].dco, (uint32_t)i);
#if JUNO_OSC_B
        kr106_osc_init(&jv[i].kr);
#endif
        fm106_vcf_init(&jv[i].vcf);
#ifdef H1_FUZZ
        jv[i].vcf.noise_seed = 123456789u + (uint32_t)i * 2654435761u;
#else
        jv[i].vcf.noise_seed = 123456789u + (uint32_t)i * 7919u;
#endif
        fm106_adsr_init(&jv[i].adsr);
        kr106_variance(&jvar[i], i);
    }
    for (i = 0; i < (int)JUNO_BUS_SLOTS; i++) {
        jb_owner[i] = 0xFFu;
        fm106_hpf_init(&jt[i].hpf);
        fm106_chorus_init(&jt[i].ch);
    }
    for (i = 0; i < NTRK; i++) {
        jb_slot[i] = 0xFFu;
        js_hpf[i] = 1u;
        js_ch[i] = 0u;
        js[i].hpf = 1; js[i].chorus = 0; js[i].level = 0; js[i].lfo_rate = js[i].lfo_delay = 0;
        js_vca[i] = jtail[i] = 0.0f;
        jl_ph[i] = jl_t[i] = 0u;
        jkeys[i] = 0u;
        jquiet[i] = 255u;
    }
}

static void juno_block(const Blk *b) { (void)b; }
static void juno_note(Voice *v, const Blk *b) { (void)v; (void)b; }       /* (synth.c: juno_panel, pitch, on) */
static void juno_draw(const Vis *vis) { ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic); }

const InstDef mach_juno = {
    "JUNO", {240, 240, 240},
    {"PWM", "SUB", "NOISE", "CHORUS"},
    {0},                                         /* 128 patches: juno_name */
    {{34, 29, 0, 100}, 0, {0, 67, 59, 49}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    (0.9f * 1.5649483f) / 32768.0f, juno_block, juno_note, juno_render, 0, juno_draw, 0
};
