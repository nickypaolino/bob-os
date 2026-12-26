/* BASS: a track's one bass voice. Sounds 1..6 are the 303, the next FMini-1's (bass_mini.c), the last the 303 again
 * with other people's settings (PRE), all on the same knobs.
 * The 303: X0X's TB-303 (Charles Vestal, GPL-3.0-only; from Robin Schmidt's Open303, MIT, with schwung-303's Soft and RAT
 * drive), as published: third_party/x0x/bass303.c. This file sets his twelve pots from bobOS's panel, passes on notes,
 * slides and accents, and copies his output. One voice a track; its state is the track's (drums.h). */
#include "drums.h"
#include "bass_voice.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wshadow"
#endif
#define recip b303_recip
#define BASS303_PASS __attribute__((noinline)) H1_RAM_DSP      /* out of the flash cache's way */
#define BASS303_CALL(f) H1_FAR(f)
#define BASS303_LITE 0                       /* (X0X's guard, bobOS has its own: not built) */
#define FM_HOT inline __attribute__((always_inline))
#include "../third_party/x0x/bass303.c"
#undef recip
typedef struct { bass303_t b; f32 cut, g, drv; uint8_t note, bent; } st303_t;    /* cut: CUTOFF as his pot, between its steps too; g: the level it runs at; drv: DRIVE 0..1 */
_Static_assert(sizeof(st303_t) <= DR_STATE_BYTES, "303 state");

const DrumAlgo b303_mark = {.name = "303", .gain = 1.0f};   /* (whose the track's state is) */

/* X0X's acid sound (his starting song): the panel's default is exactly his pot, and 0..100 runs its whole range */
#define KN(nm, id, mid) {nm, id, 0, mid, 127, (uint8_t)(((mid) * 200 + 127) / 254)}
static const DrumKnob KB[8] = {
    KN("CUTOFF", BASS303_CUTOFF, 48), KN("RESO", BASS303_RESO, 100),
    KN("ENVMOD", BASS303_ENVMOD, 85), KN("DECAY", BASS303_DECAY, 64),
    KN("ACCENT", BASS303_ACCENT, 100), KN("A.DEC", BASS303_ACCDEC, 7),     /* the AMP page */
    KN("SLIDE", BASS303_SLIDE, 21), KN("DRIVE", BASS303_DRIVE, 110),
};
#define B303_VOLUME 110
static const uint8_t DRV[3] = {BASS303_DRV_RAT, BASS303_DRV_SOFT, BASS303_DRV_OFF};

/* The 303 set up by others, which Nick scored 4 or 5 (2026-12-26): its 303 (0..5), bobOS's knobs as heard then (the place
 * nearest to the published pot), and what brings it level with SAW RAT on X0X's test line (BS.1770), at DRIVE 0 and at
 * 100, as the drive makes a quiet setting loud by itself. RAGE and SQR:
 * Optimist's presets (w0ts/optimist 209c1f7, engines/acid/eng_acid.c, GPL-3.0-only). ACID to SQUELCH: X0X's own test
 * settings (tools/drive_line.h, GPL-3.0-only). The first three: bobOS's */
static const struct { const char *name; uint8_t of, k[8]; f32 g[2]; } PRE[BASS_NPRE] = {
    {"303 ROUND ACID", 2, {30, 20, 30, 40, 79, 6, 17, 87}, {2.32f, 2.32f}},
    {"303 SUB ACID",   3, {22, 10, 20, 30, 79, 6, 17, 87}, {2.35f, 2.35f}},
    {"303 OPEN RAT",   0, {60, 35, 40, 60, 79, 6, 17, 87}, {1.78f, 1.78f}},
    {"303 ACID SQR",   3, {24, 71, 47, 31, 55, 6, 17,  0}, {4.04f, 2.40f}},
    {"303 ACID RAGE",  2, {43, 91, 71, 47, 79, 6, 24, 55}, {2.40f, 2.40f}},
    {"303 ACID",       2, {36, 75, 67, 35, 71, 6, 17,  0}, {2.63f, 2.24f}},
    {"303 BRIGHT",     3, {71, 32, 39, 35, 32, 6, 17,  0}, {4.47f, 2.35f}},
    {"303 SQR DARK",   3, {28, 55, 47, 39, 55, 6, 17,  0}, {3.98f, 2.38f}},
    {"303 MELLOW",     2, {16, 24, 24, 47, 39, 6, 17,  0}, {3.35f, 2.29f}},
    {"303 SQUELCH",    2, {55, 95, 87, 23, 87, 6, 17,  0}, {2.19f, 2.09f}},
};
int bass_303_of(int algo) { return algo < BASS_PRE0 ? algo % BASS_N303 : PRE[(algo - BASS_PRE0) % BASS_NPRE].of; }

H1_INL f32 pot_of(int i, f32 k)
{
    f32 off = k * 100.0f - (f32)KB[i].def;
    return absf(off) < 0.01f ? (f32)KB[i].mid : dr_kmap(&KB[i], k);
}
H1_INL void pot(bass303_t *b, int i, int v) { if (b->pot[i] != v) H1_FAR(bass303_set)(b, i, v); }

/* the panel, before a note and before every block (core 0): k SRC K1..K4, a the AMP page's four, each 0..1 */
static __attribute__((noinline)) H1_RAM_DSP void b303_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend)
{
    st303_t *s = (st303_t *)H1_FAR(dr_state)(t);
    bass303_t *b = &s->b;
    f32 c = pot_of(0, k[0]);
    int i;
    for (i = 1; i < 8; i++) pot(b, KB[i].id, (int)(pot_of(i, i < 4 ? k[i] : a[i - 4]) + 0.5f));
    s->drv = a[3];
    pot(b, BASS303_WAVE, algo & 1);
    pot(b, BASS303_DRVTYPE, DRV[(algo >> 1) % 3]);
    if (c != s->cut) {
        int r = (int)(c + 0.5f);
        s->cut = c;
        H1_FAR(bass303_set)(b, BASS303_CUTOFF, r);
        if (absf(c - (f32)r) > 0.001f) {             /* (bass303_set's own lines, between two pot steps) */
            b->cutoff = 314.0f * H1_FAR(c_exp2f)(c * (1.0f / 127.0f) * 2.930586688f);
            H1_FAR(calc_envmod)(b);
        }
    }
    if (absf(bend) > 0.001f || s->bent) {            /* (bass303_note_on's own line, with the bend) */
        s->bent = absf(bend) > 0.001f;
        b->osc_freq = b->tuning * H1_FAR(c_exp2f)(((f32)(s->note - 69) + (s->bent ? bend : 0.0f)) * (1.0f / 12.0f));
    }
}

/* before a note: the track's 303, as it runs, or a new one */
static void b303_open(int t, int ringing)
{
    st303_t *s = (st303_t *)dr_state(t);
    if (!dr_take(t, &b303_mark, ringing)) return;
    bass303_init(&s->b);
    bass303_set(&s->b, BASS303_VOLUME, B303_VOLUME);
    s->cut = s->g = -1.0f;
}
static void b303_hit(int t, int note, int accent, int slide)
{
    st303_t *s = (st303_t *)dr_state(t);
    s->note = (uint8_t)note;
    bass303_note_on(&s->b, note, accent, slide);
}
/* a silent 303 runs on, its oscillator and its envelopes, as in X0X */
void b303_rest(int t, int n) { idle_advance(&((st303_t *)dr_state(t))->b, n); }

/* Non-303 basses (FMini-1 0..12, Bigorna 13..16, Mini-Tone 17..20): whose state it is, and per-preset level */
static const DrumAlgo bv_mark = {.name = "BVOX", .gain = 1.0f};
static const f32 BG[BV_N] = {
    3.54f, 2.45f, 1.94f, 3.93f, 3.47f, 3.47f, 4.65f, 2.30f, 3.97f, 4.08f, 5.52f, 2.47f, 2.79f,
    7.43f, 6.40f, 9.68f, 8.73f, 4.92f, 5.83f, 3.40f, 6.62f,
};

const DrumAlgo *bass_mark(int algo) { if ((uint32_t)algo >= BASS_COUNT) algo = 0; return BASS_IS_303(algo) ? &b303_mark : &bv_mark; }
int bass_same(int t, int algo) { if ((uint32_t)algo >= BASS_COUNT) algo = 0; return BASS_IS_303(algo) || bv_preset(dr_state(t)) == BASS_VOX_IDX(algo); }     /* (its mark fits) */
H1_RAM_DSP void bass_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend)
{
    if ((uint32_t)algo >= BASS_COUNT) algo = 0;
    if (BASS_IS_303(algo)) b303_panel(t, k, a, H1_FAR(bass_303_of)(algo), bend);
    else H1_FAR(bv_panel)(H1_FAR(dr_state)(t), k, a, bend);
}
void bass_open(int t, int ringing, int algo)
{
    if ((uint32_t)algo >= BASS_COUNT) algo = 0;
    if (BASS_IS_303(algo)) { b303_open(t, ringing); return; }
    if (dr_take(t, &bv_mark, ringing) || !bass_same(t, algo)) bv_open(dr_state(t), BASS_VOX_IDX(algo));
}
void bass_hit(int t, int note, int vel, int slide, int algo)
{
    if ((uint32_t)algo >= BASS_COUNT) algo = 0;
    if (BASS_IS_303(algo)) b303_hit(t, note, vel >= 115, slide);
    else bv_on(dr_state(t), note, vel, slide);
}

static const f32 G303[BASS_N303] = {1.41f, 1.19f, 1.0f, 1.0f, 1.8f, 2.0f};   /* level with SOFT: the RATs +3 and +1.5 dB, CLEAN (no drive to make it loud) +5 and +6 */
int bass_def(int algo, int k)
{
    if ((uint32_t)algo >= BASS_COUNT) algo = 0;
    if (algo >= BASS_PRE0 && algo < BASS_NEW0) return PRE[(algo - BASS_PRE0) % BASS_NPRE].k[k];
    if (!BASS_IS_303(algo)) return bv_def(BASS_VOX_IDX(algo), k);
    return k < 4 ? mach_bass.def.knob0[k] : mach_meta[MACH_BASS].def_amp[k - 4];
}
const char *bass_name(int algo)
{
    if ((uint32_t)algo >= BASS_COUNT) algo = 0;
    if (algo >= BASS_PRE0 && algo < BASS_NEW0) return PRE[(algo - BASS_PRE0) % BASS_NPRE].name;
    if (!BASS_IS_303(algo)) return bv_name[BASS_VOX_IDX(algo)];
    return mach_bass.algo[algo];
}

static void b303_block(const Blk *b) { (void)b; }
static void b303_note(Voice *v, const Blk *b) { (void)v; (void)b; }      /* (synth.c: bass_open, panel, hit) */
static void b303_render(Voice *v, const Blk *b, f32 *out, int n)
{
    st303_t *s = (st303_t *)dr_state(v->trk & 7);
    const int algo = (uint32_t)v->sample < BASS_COUNT ? v->sample : 0;
    (void)b;
    if (!BASS_IS_303(algo)) {
        const f32 g = BG[BASS_VOX_IDX(algo) % BV_N];
        int i;
        if (!v->gate) bv_off(s);
        H1_FAR(bv_render)(s, out);
        for (i = 0; i < n; i++) out[i] *= g;
        if (bv_done(s)) dr_ended(v);
        return;
    }
    if (!v->gate) bass303_note_off(&s->b);
    BASS303_CALL(bass303_render)(&s->b, out, n);
    {
        const f32 *q = algo < BASS_N303 ? 0 : PRE[(algo - BASS_PRE0) % BASS_NPRE].g;
        const f32 g = q ? q[0] + (q[1] - q[0]) * s->drv : G303[algo];
        const f32 d = s->g < 0.0f ? 0.0f : (g - s->g) / (f32)n;      /* another 303 on a note that still sounds: no step */
        f32 at = g - d * (f32)n;
        int i;
        if (d != 0.0f) for (i = 0; i < n; i++) out[i] *= at += d;
        else for (i = 0; i < n; i++) out[i] *= g;
        s->g = g;
    }
    if (s->b.idle) dr_ended(v);
}
static void b303_draw(const Vis *vis) { ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic); }

const InstDef mach_bass = {
    "BASS", {240, 240, 240},
    {"CUTOFF", "RESO", "ENVMOD", "DECAY"},
    {"303 SAW RAT", "303 SQR RAT", "303 SAW SOFT", "303 SQR SOFT", "303 SAW CLN", "303 SQR CLN"},
    {{38, 79, 67, 50}, 0, {79, 6, 17, 87}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, b303_block, b303_note, b303_render, 0, b303_draw, 0
};
