/* SPDX-License-Identifier: GPL-3.0-only
 * FMini-1's basses (ruppert, GPL-3.0-only, github.com/ruppert/fmini-1 193f47f): its Minimoog voice and its patches as published
 * (third_party/fmini1), and around them the lines of its voice.c and fx.c that play one MONO voice: the loudness envelope, the
 * glide, the LFO, DIST. Whole numbers, blocks of 32. Its patches sound one or two octaves under the key (UP), here a note is the
 * note, as on the 303.
 * Its last steps rounded to 12 and 14 bits: a hiss under every note, until the voice was off (Nick, a3be9cf). Here the level and
 * DIST are the same sums in floats. BV_EXACT 1 builds the original's, to compare with it sample by sample. */
#include "bass_voice.h"
#include "drums.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshift-op-parentheses"
#endif
#define FMINI_HOT __attribute__((noinline)) H1_RAM_DSP
#define FMINI_RAM                                /* non-const TANH_Q15 already lives in .data SRAM */
#define FMINI_RO_HOT H1_HOT                      /* const tables stay in .data.hot SRAM: zero Core-2 Flash reads */
#define FMINI_ALL_WAVES 0
#ifndef BV_EXACT
#define BV_EXACT 0
#endif
#if !BV_EXACT
#define FMINI_HAS_SINE 1
static inline __attribute__((always_inline)) int32_t osc_sine(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = bv_sine[i], b = bv_sine[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}
#endif
#define CTL 32                                  /* (signed: the ramps count on it) */
#define CTL_LOG2 5
#define VOICE_FS 24000
#define FG_SIZE 32u
#undef NTRK
#define NTRK 1u
#define softclip fmini_softclip             /* (dsp.h has one too) */
_Static_assert(CTL == CTRL, "FMini-1's block is bobOS's");
/* its track_t and voice_t, as far as one voice reads them; its tables a track are here the track's own */
enum { P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_ATK, P_DEC, P_SUS, P_REL, P_DIST, P_GLIDE, P_LRATE, P_DET, P_N };
typedef struct { uint32_t ph[3]; int32_t s[8], env, env_out, pitch_cur; uint8_t gate, active, stage, vel; } voice_t;
typedef struct { int32_t pitch16, fine, cutoff, amp0, amp1; } vmod_t;
typedef struct {
    uint8_t pre;                                 /* offset 0: global bv preset (0..12), set by bass_voice.c */
    uint8_t mw, frel, sm_ok;
    voice_t v;
    int16_t p[P_N];
    struct { uint8_t p[FG_SIZE]; } eff[1];
    int32_t nst[1], mn[1], sm[1][3], lfo_val, lfo_fade;
#if BV_EXACT
    int32_t dist_hp, dist_lp1, dist_lp2;
#else
    f32 dist_hp, dist_lp1, dist_lp2, dist_k, *y, amp, damp;  /* y: the block, 1 is one step of 16 bits; its level, 0..32768, and a sample's way */
#endif
    uint32_t lfo_ph;
    int32_t at, to, step;                        /* the glide, 1/4096 semitone: the note, where it goes, a block's way */
#if !BV_EXACT
    int32_t punch;                               /* ROUND 808 attack pitch-envelope drop (1/4096 semitone) */
#endif
    f32 k[8], bend, lift;                        /* bobOS's knobs as set, 0..1; the pitch bend, semitones; an accent's level */
} track_t;
_Static_assert(sizeof(track_t) <= DR_STATE_BYTES, "FMini-1's voice fits a track's state");
#define trk t
#define fmini_eff (t->eff)
#define fmini_nst (t->nst)
#define fmini_mn (t->mn)
#define fmini_sm (t->sm)
#define FMINI_FREL(t) ((t)->p[P_E4] & 127)
static int32_t fmini_nbuf[1][CTL];               /* .bss SRAM zero buffer (zero Core-2 Flash reads) */
#define glo_tune_c 0
#if !BV_EXACT                                    /* (o has 8 bits below the original's; VOICE_FS; its shift of 3) */
#define FMINI_OUT(i, o, trim) (t->y[i] = (f32)(o) * (f32)(trim) * (t->amp + t->damp * (f32)(i)) * ((f32)VOICE_FS * 8.0f / (256.0f * 4096.0f * 32768.0f * 32768.0f)))
#endif
#define inline inline __attribute__((always_inline))              /* (RAM code calls nothing in the flash) */
#include "../third_party/fmini1/fmini_tables.h"
#include "../third_party/fmini1/fmini_voice.h"
#include "../third_party/fmini1/fmini_patches.h"
#undef inline
#undef trk

/* Export exact shared pointers so bass_mt.c reuses TANH_Q15 (514 B RAM) and PITCH_OCT (768 B Flash) without duplication */
const int16_t *const bv_tanh_p H1_HOT = TANH_Q15;
const uint32_t *const bv_poct_p H1_HOT = PITCH_OCT;

_Static_assert(sizeof FMINI_PATCH / sizeof FMINI_PATCH[0] == BASS_NFM && sizeof FMINI_PANEL / sizeof FMINI_PANEL[0] == BASS_NFM, "a patch each");
#if BV_EXACT
static const int8_t UP[BASS_NFM] = {24, 24, 24, 0, 24, 12, 12, 12, 12, 12, 0, 12, 12};
#else
/* Build C3 octave registers at OCT 0 (W1 = MIDI 60):
 * Subs 0..3 (ROUND 808, DUB SUB, SUB SINE, RUBBER SUB) -> -2 oct (C2 = 65.4 Hz)
 * Standard basses 4..12 (MOOG BASS..MINI WOBBLE)       -> -1 oct (C3 = 130.8 Hz, MOOG has warm C2 sub foundation) */
static const int8_t UP[BASS_NFM] = {0, 0, 0, -24, 0, 0, 0, 0, 0, 0, -12, 0, 0};
#endif

/* bobOS's eight knobs on its panel, 0..127 each: SRC K1..K4, then the AMP page's four. DECAY moves the loudness and the filter
 * together. A REESE has its detuning there, a WOBBLE its speed */
enum { BV_REESE = 11, BV_WOBBLE = 12 };
static const uint8_t KP[8] = {P_E0, P_E1, P_E2, P_DEC, P_SUS, P_REL, P_GLIDE, P_DIST};
static int kpar(int n, int i) { return i == 3 && n == BV_REESE ? P_DET : i == 3 && n == BV_WOBBLE ? P_LRATE : KP[i & 7]; }
SMALL const char *fm_bv_knob_name(int n, int i)
{
    static const char *const NM[8] = {"CUTOFF", "RESO", "ENVMOD", "DECAY", "SUS", "REL", "SLIDE", "DRIVE"};
    const int k = kpar(n, i);
    return k == P_DET ? "DETUNE" : k == P_LRATE ? "RATE" : NM[i & 7];
}
int fm_bv_knob_of(int n, int what) { return what ? 4 : kpar(n, 3) == P_DEC ? 3 : -1; }
#if !BV_EXACT
/* Warm, round, fat bobOS analog & sub oscillator patches (pure sine on ROUND 808 / DUB SUB / SUB SINE;
 * classic 2-saw + warm sub-tri Minimoog on MOOG BASS with subtle +5 ct analog detune) */
static const uint8_t BOBOS_PATCH[13][FG_SIZE] = {
    FGP(1, 1, 3, 6, 0, 0, 64, 64, 127,  42,   0, 0,  3, 0, 64, 0, 30, 0,  0, 0,  0, 0, 120, 0), /* 0 ROUND 808: pure sine + warm sub tri */
    FGP(1, 1, 3, 6, 0, 0, 64, 64, 120,  60,   0, 0,  3, 0, 64, 0,  0, 0,  0, 0,  0, 0, 120, 0), /* 1 DUB SUB: pure sine + round tri */
    FGP(1, 1, 3, 6, 6, 0, 64, 64, 127,  50,   0, 0,  3, 0, 64, 0,  0, 0,  0, 0,  0, 0, 120, 0), /* 2 SUB SINE: pure liquid sine sub */
    FGP(3, 3, 2, 0, 6, 0, 65, 64, 110, 110,  55, 0,  7, 0, 64, 0, 40, 0,  6, 0,  0, 0, 120, 0), /* 3 RUBBER SUB: round bouncy tri+sine */
    FGP(2, 2, 1, 2, 2, 0, 66, 64, 120, 105,  56, 0,  7, 0, 64, 0, 40, 0,  5, 0,  0, 0, 120, 0), /* 4 MOOG BASS: classic 2-saw (16') + warm 32' sub-tri */
    FGP(2, 2, 3, 2, 2, 0, 63, 64, 110, 100,  60, 0,  7, 0, 64, 0, 40, 0,  8, 8,  0, 0, 120, 0), /* 5 MINI BASS: classic 3-osc Mini (-8 ct) */
    FGP(2, 3, 2, 2, 3, 0, 64, 64, 105,  95,  72, 0,  7, 1, 64, 0, 55, 42, 0, 0,  0, 0, 120, 0), /* 6 WONDER BASS: funky vocal envelope */
    FGP(2, 3, 2, 3, 3, 2, 65, 63, 115,  95,  70, 0,  7, 0, 64, 0, 60, 0,  8, 0,  8, 8, 120, 0), /* 7 FUZZ BASS: warm saturated fuzz (+-8 ct) */
    FGP(2, 2, 2, 2, 2, 3, 65, 64, 110, 100,  65, 0,  7, 0, 64, 0, 55, 0,  8, 0,  0, 0, 120, 0), /* 8 SEQ BASS: tight punchy Moroder */
    FGP(2, 3, 3, 2, 0, 2, 64, 64, 110,  65,   0, 0,  3, 0, 64, 0, 45, 0,  0, 0,  0, 0, 120, 0), /* 9 TUBE BASS: warm driven tube */
    FGP(3, 3, 2, 0, 3, 0, 64, 64, 115,  80,  40, 0,  7, 0, 64, 0, 55, 0,  0, 0,  0, 0, 120, 0), /* 10 MINI PLUCK: clean analog pluck */
    FGP(2, 2, 3, 2, 2, 2, 66, 64, 105, 105,  60, 0, 71, 0, 64, 0, 40, 0, 18, 0,  0, 0, 120, 0), /* 11 MINI REESE: thick detuned reese */
    FGP(2, 2, 2, 2, 2, 0, 64, 64, 105, 105,  70, 0, 71, 0, 64, 0, 40, 0, 16, 8,  0, 0, 120, 0), /* 12 MINI WOBBLE: smooth LFO wobble (-16 ct) */
};
/* Clean, warm, fat bobOS panels: P_SUS=0 on all decay-shaped basses (zero infinite organ hold; AMP SUS raises sustain);
 * MOOG BASS has DIST=0, warm ladder reso=14, musical contour bounce=54, fat funky groove decay=89. */
static const fmini_panel_t BOBOS_PANEL[13] = {
    {{46, 12, 24, 0, 68,  0,   0}, { 0, 94,  0, 64},  0},   /* 0 ROUND 808: booming pitch-punched 808 sub */
    {{38,  8, 16, 0, 72, 10,   0}, { 4, 90,  0, 66},  0},   /* 1 DUB SUB: warm round dub sub */
    {{52,  0,  0, 0, 70,  0,   0}, { 0, 92,  0, 64},  0},   /* 2 SUB SINE: pure liquid sine sub */
    {{42, 26, 42, 0, 72,  0,   0}, { 0, 88,  0, 60},  0},   /* 3 RUBBER SUB: round bouncy sub */
    {{36, 14, 54, 0, 78, 10,   0}, { 0, 89,  0, 60},  0},   /* 4 MOOG BASS: fat round funky Minimoog, DIST=0 */
    {{38, 22, 46, 0, 78, 12,   0}, { 0, 89,  0, 60},  0},   /* 5 MINI BASS: classic 3-osc Mini */
    {{30, 42, 72, 0, 72,  8,   0}, { 0, 84,  0, 56},  0},   /* 6 WONDER BASS: funky vocal envelope bounce */
    {{50, 24, 28, 0, 76, 14,   0}, { 4, 88,  0, 60}, 72},   /* 7 FUZZ BASS: warm controlled fuzz grit */
    {{38, 34, 58, 0, 68,  0,   0}, { 0, 79,  0, 52}, 10},   /* 8 SEQ BASS: tight punchy Moroder 16th */
    {{44, 24, 42, 0, 78, 12,   0}, { 4, 89,  0, 60}, 34},   /* 9 TUBE BASS: warm driven tube bass */
    {{48, 26, 58, 0, 66,  0,   0}, { 0, 75,  0, 52},  0},   /* 10 MINI PLUCK: clean analog pluck */
    {{42, 22, 22, 0, 82, 26,  30}, {14, 88, 36, 68}, 24},   /* 11 MINI REESE: thick warm detuned reese */
    {{48, 24, 16, 0, 78, 24, 90}, {10, 86, 36, 64}, 20},   /* 12 MINI WOBBLE: smooth LFO wobble */
};
#define PATCH_OF(n) (BOBOS_PATCH[n])
#define PANEL_OF(n) (&BOBOS_PANEL[n])
#else
#define PATCH_OF(n) (FMINI_PATCH[n])
#define PANEL_OF(n) (&FMINI_PANEL[n])
#endif
SMALL static int own(int n, int k)               /* the patch's own value of parameter k */
{
    const fmini_panel_t *x = PANEL_OF(n);
    return k <= P_E6 ? x->e[k] : k <= P_REL ? x->env[k - P_ATK] : k == P_DIST ? x->dist : k == P_LRATE ? (n == BV_WOBBLE ? 70 : 31) : k == P_DET ? PATCH_OF(n)[FG_DC2L] : 0;
}
SMALL int fm_bv_def(int n, int i) { return (own(n, kpar(n, i)) * 200 + 127) / 254; }
SMALL static int kval_o(int n, int i, f32 v, int o)       /* knob i at v (0..1), o in its middle */
{
    const f32 df = (f32)fm_bv_def(n, i) * 0.01f;
    f32 off;
    v = clampf(v, 0.0f, 1.0f);
    off = v - df;
    if (absf(off) < 0.0001f) return o;
    if (off < 0.0f) return df > 0.0f ? (int)((f32)o * (v / df) + 0.5f) : 0;
    return df < 1.0f ? (int)((f32)o + (f32)(127 - o) * (off / (1.0f - df)) + 0.5f) : 127;
}
SMALL static int kval(int n, int i, f32 v) { return kval_o(n, i, v, own(n, kpar(n, i))); }
#if !BV_EXACT
/* Retime FMini-1's 24 kHz 2-pole post-clipper LPF pole to 44,117.65 Hz:
 * k_44 = 1 - (1 - k_24)^(24000/44117.65), <0.00015 error across d=0..127, zero libm, Flash-resident. */
SMALL static f32 dist_k44(int32_t d)
{
    const f32 k24 = (f32)clamp(32000 - d * 95, 2500, 32500) * (1.0f / 32768.0f);
    const f32 u = 1.0f - k24, s = sqrtfx(u), q = sqrtfx(s);
    return 1.0f - s * (0.6357890f + q * (0.7289615f + q * (-0.5568689f + q * 0.1928181f)));
}
#endif
SMALL void fm_bv_open(void *s, int n)
{
    track_t *t = s;
    int i;
    for (i = 0; i < (int)sizeof *t; i++) ((uint8_t *)s)[i] = 0;
    t->pre = (uint8_t)n;
    for (i = 0; i < (int)FG_SIZE; i++) t->eff[0].p[i] = PATCH_OF(n)[i];
    for (i = 0; i < P_N; i++) t->p[i] = (int16_t)own(n, i);
#if !BV_EXACT
    t->dist_k = dist_k44(t->p[P_DIST]);
#endif
    t->nst[0] = 0x2F6E2B1;
    t->lift = 1.0f / 32768.0f;
    for (i = 0; i < 8; i++) t->k[i] = -1.0f;
}
__attribute__((noinline)) SMALL static void turned(track_t *t, int i, f32 v)
{
    const int n = t->pre, k = kpar(n, i);
    int x = kval(n, i, v);
#if !BV_EXACT
    if (k == P_DEC) {
        /* Musical analog DECAY travel: 46 (~35 ms pluck) -> patch default -> 110 (~2.8 s boom) */
        const f32 d = (f32)fm_bv_def(n, 3) * 0.01f, w = clampf(v, 0.0f, 1.0f);
        const int o = own(n, P_DEC);
        x = w <= d ? (d > 0.0f ? 46 + (int)((f32)(o - 46) * (w / d) + 0.5f) : o)
                   : (d < 1.0f ? o + (int)((f32)(110 - o) * ((w - d) / (1.0f - d)) + 0.5f) : 110);
    }
#endif
    t->k[i] = v;
    t->p[k] = (int16_t)x;
#if !BV_EXACT
    if (k == P_DIST) t->dist_k = dist_k44(x);
#endif
    if (k == P_DEC) {
        t->p[P_E4] = (int16_t)iclamp(own(n, P_E4) + x - own(n, P_DEC), 32, 112);
#if !BV_EXACT
        {
            const int ro = own(n, P_REL);
            const int rl = iclamp(ro + (x - own(n, P_DEC)) / 2, 34, 80);
            t->p[P_REL] = (int16_t)kval_o(n, 5, t->k[5] < 0.0f ? (f32)fm_bv_def(n, 5) * 0.01f : t->k[5], rl);
        }
#endif
    }
    if (k == P_DET) t->eff[0].p[FG_DC2L] = (uint8_t)x;
}
/* before a note and before every block, core 0 */
SMALL void fm_bv_panel(void *s, const f32 k[4], const f32 a[4], f32 bend)
{
    track_t *t = s;
    int i;
    t->bend = bend;
    for (i = 0; i < 8; i++) {
        const f32 v = i < 4 ? k[i] : a[i - 4];
        if (v != t->k[i]) H1_FAR(turned)(t, i, v);
    }
}

/* (glide_set, TIME: the same time for any interval; in finer steps than its 1/16 semitone, which is there in 80 ms at the latest) */
static void glide_set(track_t *t, int glide)
{
#if !BV_EXACT
    const int32_t g = t->p[P_GLIDE] ? t->p[P_GLIDE] : 45, d = t->to - t->at;     /* ~44 ms seq slide; 0..100 -> ~16..178 ms Minimoog glide */
    if (!glide || !t->at) { t->at = t->to; return; }
    t->step = (d < 0 ? -d : d) / (1 + g + (g * g) / 136);
#else
    const int32_t g = t->p[P_GLIDE] ? t->p[P_GLIDE] : 22, d = t->to - t->at;     /* a slide with SLIDE at 0: 45 ms */
    if (!glide || !t->at) { t->at = t->to; return; }
    t->step = (d < 0 ? -d : d) / (1 + g * g / 8);
#endif
    if (t->step < 1) t->step = 1;
}
/* (fmini_note_on, voice_start) */
void fm_bv_on(void *s, int note, int vel, int slide)
{
    track_t *t = s;
    voice_t *v = &t->v;
    const int held = v->active && v->gate;
    t->to = iclamp(note + (int)UP[t->pre], 12, 127) * 4096;
#if !BV_EXACT
    if (slide && held && !t->p[P_GLIDE]) {       /* seq SQF_SLIDE / VOICE=LEGATO at SLIDE=0: true legato */
        if (vel > v->vel) v->vel = (uint8_t)vel;
        glide_set(t, 1);
        return;
    }
    if (!held) { t->lfo_ph = 0; t->lfo_fade = 0; }
    t->punch = (t->pre == 0) ? (10 * 4096) : 0;  /* ROUND 808: authentic ~18 ms +10 st kick-bass punch */
    glide_set(t, slide || t->p[P_GLIDE] != 0);   /* classic Minimoog glide: always glides & retriggers filter/amp */
#else
    if (slide && held) {                         /* legato: the new pitch, the same envelope */
        if (vel > v->vel) v->vel = (uint8_t)vel;
        glide_set(t, 1);
        return;
    }
    if (!held) { t->lfo_ph = 0; t->lfo_fade = 0; }
    glide_set(t, t->p[P_GLIDE] != 0);
#endif
    if (!v->active) {                            /* from silence: the ladder and the contour from 0 */
#if !BV_EXACT
        t->amp = t->damp = 0.0f;
#endif
        v->env = v->env_out = 0;
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = v->s[4] = v->s[7] = 0;
        if (t->p[P_E1] >= 96) v->s[0] = (noise32(&t->nst[0]) & 0x80000000u) ? 700 * 256 : -700 * 256;     /* it will sing: a nudge to start from */
        v->s[5] = (int32_t)(noise32(&t->nst[0]) >> 20) - 2048;
        v->s[6] = (int32_t)(noise32(&t->nst[0]) >> 20) - 2048;
    }
    v->s[7] = (int32_t)(1u << 24) | (v->s[7] & 0xFFFFFF);        /* the contour attacks from where it is */
    v->vel = (uint8_t)vel;
    v->gate = v->active = v->stage = 1;
}
void fm_bv_off(void *s) { voice_t *v = &((track_t *)s)->v; if (v->gate) { v->gate = 0; v->stage = 3; } }
int fm_bv_done(const void *s) { return !((const track_t *)s)->v.active; }

/* (env_tick) */
H1_INL int32_t env_tick(const int16_t *p, voice_t *v)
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
            v->env -= d > 0 || BV_EXACT ? d : 1;        /* (a long REL stood still just above the end: the note never ended) */
        }
        if (v->env < (1 << 12)) { v->env = 0; v->stage = 0; v->active = 0; }
        break;
    default: v->env = 0; break;
    }
    return v->env >> 9;
}
/* (track_dist, SOFT, its TONE in the middle) */
#if !BV_EXACT
H1_INL f32 softclipf(f32 x)                      /* (softclip, its table's lines not rounded) */
{
    const f32 a = absf(x) * (1.0f / 256.0f);
    const int i = a >= 256.0f ? 256 : (int)a;
    const f32 y = i >= 256 ? (f32)TANH_Q15[256] : (f32)TANH_Q15[i] + (f32)(TANH_Q15[i + 1] - TANH_Q15[i]) * (a - (f32)i);
    return x < 0.0f ? -y : y;
}
H1_INL void dist(track_t *t, f32 *b)
{
    const int32_t d = t->p[P_DIST];
    const f32 g = (f32)(4096 + d * d * 2) * (1.0f / 4096.0f), k = t->dist_k;
    const f32 hp_k = (24000.0f / 44117.65f) * (1.0f / 128.0f);   /* 29.8 Hz pre-clipper HPF at 44.1 kHz */
    const f32 mk = (f32)(30000 - d * 120) * (1.0f / 32768.0f), bias = 2400.0f, b0 = softclipf(bias);
    f32 hp = t->dist_hp, lp1 = t->dist_lp1, lp2 = t->dist_lp2;
    int i;
    if (!d) return;
    for (i = 0; i < CTL; i++) {
        f32 x = b[i];
        hp += (x - hp) * hp_k;
        x = clampf(x - hp, -230000.0f, 230000.0f);
        lp1 += (softclipf(x * g + bias) - b0 - lp1) * k;
        lp2 += (lp1 - lp2) * k;
        b[i] = lp2 * mk;
    }
    t->dist_hp = absf(hp) < 1.0e-6f ? 0.0f : hp;
    t->dist_lp1 = absf(lp1) < 1.0e-6f ? 0.0f : lp1;
    t->dist_lp2 = absf(lp2) < 1.0e-6f ? 0.0f : lp2;
}
#else
H1_INL void dist(track_t *t, int32_t *b)
{
    const int32_t d = t->p[P_DIST], g = 4096 + d * d * 2, k = clamp(32000 - d * 95, 2500, 32500), mk = 30000 - d * 120, bias = 2400, b0 = softclip(bias);
    int32_t hp = t->dist_hp, lp1 = t->dist_lp1, lp2 = t->dist_lp2;
    uint32_t i;
    if (!d) return;
    for (i = 0; i < CTL; i++) {
        int32_t x = b[i], y;
        hp += (x - hp + 64) >> 7;                       /* ~55 Hz low cut: keep the bass out of the clipper */
        x = clamp(x - hp, -230000, 230000);
        y = softclip((((x >> 2) * g) >> 10) + bias) - b0;
        lp1 += mulq15(y - lp1, k);
        lp2 += mulq15(lp1 - lp2, k);
        b[i] = mulq15(lp2, mk);
    }
    t->dist_hp = hp; t->dist_lp1 = lp1; t->dist_lp2 = lp2;
}
#endif
/* (track_render, fmini_block) */
FMINI_HOT void fm_bv_render(void *s, f32 *out)
{
    track_t *t = s;
    voice_t *v = &t->v;
    vmod_t m;
    int32_t env, j;
    uint32_t i;
#if BV_EXACT
    int32_t none[CTL];
    int32_t *b = none;
    for (i = 0; i < CTL; i++) b[i] = 0;
#else
    f32 b[CTL];
    for (i = 0; i < CTL; i++) b[i] = 0.0f;
    t->y = b;
#endif
    t->lfo_ph += LFO_INC[t->p[P_LRATE] & 127];
    for (j = 0; j < 3; j++) {                    /* the knobs' steps glide: 200 ms; silent = there at once */
        const int32_t want = (int32_t)clamp(t->p[P_E0 + j], 0, 127) << 16, d = want - t->sm[0][j];
        int32_t st;
        if (!v->active || !t->sm_ok) { t->sm[0][j] = want; continue; }
        st = d >= 0 ? (int32_t)(((int64_t)d * 238) >> 16) : -(int32_t)(((int64_t)-d * 238) >> 16);
        if (!st) st = d > 0 ? 1 : d < 0 ? -1 : 0;
        t->sm[0][j] += st;
    }
    t->sm_ok = v->active;
    if (v->active) {
        t->mn[0] = (int32_t)(noise32(&t->nst[0]) >> 17) - 16384;
        env = env_tick(t->p, v);
        m.amp1 = mulq15(env, v->vel * 258);
        m.amp0 = v->env_out;
        v->env_out = m.amp1;
#if !BV_EXACT
        {
            const f32 to = (f32)v->env * (f32)(v->vel * 258) * (1.0f / (512.0f * 32768.0f));
            t->amp += t->damp * (f32)CTL;        /* (where the last block ended) */
            t->damp = (to - t->amp) * (1.0f / (f32)CTL);
        }
#endif
        if (t->at != t->to) {
            const int32_t d = t->to - t->at, st = t->step;
            t->at += d > 0 ? (d < st ? d : st) : (-d < st ? d : -st);
        }
        v->pitch_cur = t->at >> 8;
        if (env || m.amp0 || v->stage != 2) {    /* (held at a silent sustain: nothing to render) */
#if !BV_EXACT
            int32_t at_p = t->at + t->punch;
            if (t->punch > 0) t->punch -= (t->punch >> 4) + 1;
            if (t->punch < 0) t->punch = 0;
            const int32_t q = clamp((at_p >> 4) + (int32_t)(t->bend * 256.0f), 0, 2047 * 16);
#else
            const int32_t q = clamp((t->at >> 4) + (int32_t)(t->bend * 256.0f), 0, 2047 * 16);
#endif
            m.pitch16 = q >> 4;
            m.fine = (q & 15) * 2367 / 2560;
            m.cutoff = 0;
#if BV_EXACT
            fmini_render(t, v, none, CTL, &m);
#else
            fmini_render(t, v, 0, CTL, &m);
#endif
        }
    }
    t->lfo_val = osc_tri(t->lfo_ph);             /* (after the voice, as there; both patches that move have the triangle) */
    t->lfo_fade = 32767;
    dist(t, b);
    {   /* an accent: 1.7 dB after DIST, which would swallow it */
        const f32 to = v->vel >= 115 ? 1.0f / 27000.0f : 1.0f / 32768.0f, d = (to - t->lift) * (1.0f / (f32)CTL);
        f32 g = t->lift;
        for (i = 0; i < CTL; i++) { g += d; out[i] = (f32)b[i] * g; }
        t->lift = to;
    }
}
FMINI_HOT int fm_bv_render_v(void *s, int gate, f32 *out)
{
    track_t *t = s;
    if (!gate) {
        t->v.gate = 0;
        if (t->v.stage == 1 || t->v.stage == 2) t->v.stage = 3;
    }
    fm_bv_render(s, out);
    return !t->v.active;
}
