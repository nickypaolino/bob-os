/* BASS: a track's one bass voice. Sounds 1..6 are the 303, the rest SLOOP's basses (bass_slp.c), on the same knobs.
 * The 303: X0X's TB-303 (Charles Vestal, GPL-3.0-only; from Robin Schmidt's Open303, MIT, with schwung-303's Soft and RAT
 * drive), as published: third_party/x0x/bass303.c. This file sets his twelve pots from bobOS's panel, passes on notes,
 * slides and accents, and copies his output. One voice a track; its state is the track's (drums.h). */
#include "drums.h"
#include "bass_slp.h"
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
typedef struct { bass303_t b; f32 cut; uint8_t note, bent; } st303_t;    /* cut: CUTOFF as his pot, between its steps too */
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
    s->cut = -1.0f;
}
static void b303_hit(int t, int note, int accent, int slide)
{
    st303_t *s = (st303_t *)dr_state(t);
    s->note = (uint8_t)note;
    bass303_note_on(&s->b, note, accent, slide);
}
/* a silent 303 runs on, its oscillator and its envelopes, as in X0X */
void b303_rest(int t, int n) { idle_advance(&((st303_t *)dr_state(t))->b, n); }

/* SLOOP's basses: whose state it is, and how loud each is against the 303: by ear at a quiet level (A-weighted, notes 36 and 48,
 * headphones and speaker), not by energy, which makes a sine far too quiet. The deep ones stay a little under: they peak below the kick */
static const DrumAlgo bslp_mark = {.name = "SLOOP", .gain = 1.0f};
static const f32 BG[BSLP_N] = {
    5.02f, 3.74f, 6.29f, 5.43f, 5.48f, 2.78f, 3.71f, 3.20f, 3.01f, 2.95f, 4.01f, 3.57f, 3.29f, 5.24f};

const DrumAlgo *bass_mark(int algo) { return BASS_IS_303(algo) ? &b303_mark : &bslp_mark; }
int bass_same(int t, int algo) { return BASS_IS_303(algo) || bslp_preset(dr_state(t)) == algo - BASS_N303; }     /* (its mark fits) */
H1_RAM_DSP void bass_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend)
{
    if (BASS_IS_303(algo)) b303_panel(t, k, a, algo, bend);
    else bslp_panel(H1_FAR(dr_state)(t), k, a, bend);
}
void bass_open(int t, int ringing, int algo)
{
    if (BASS_IS_303(algo)) { b303_open(t, ringing); return; }
    if (dr_take(t, &bslp_mark, ringing) || !bass_same(t, algo)) bslp_open(dr_state(t), algo - BASS_N303);
}
void bass_hit(int t, int note, int vel, int slide, int algo)
{
    if (BASS_IS_303(algo)) b303_hit(t, note, vel >= 115, slide);
    else bslp_on(dr_state(t), note, (f32)vel * (1.0f / 127.0f), slide);
}

static void b303_block(const Blk *b) { (void)b; }
static void b303_note(Voice *v, const Blk *b) { (void)v; (void)b; }      /* (synth.c: bass_open, panel, hit) */
static void b303_render(Voice *v, const Blk *b, f32 *out, int n)
{
    st303_t *s = (st303_t *)dr_state(v->trk & 7);
    (void)b;
    if (!BASS_IS_303(v->sample)) {
        const f32 g = BG[(v->sample - BASS_N303) % BSLP_N];
        int i;
        if (!v->gate) bslp_off(s);
        H1_FAR(bslp_render)(s, out);
        for (i = 0; i < n; i++) out[i] *= g;
        if (bslp_done(s)) dr_ended(v);
        return;
    }
    if (!v->gate) bass303_note_off(&s->b);
    BASS303_CALL(bass303_render)(&s->b, out, n);
    if (v->sample < 2 || v->sample >= 4) {       /* level with SOFT: the RATs +3 and +1.5 dB, CLEAN (no drive to make it loud) +5 and +6 */
        const f32 g = v->sample == 0 ? 1.41f : v->sample == 1 ? 1.19f : v->sample == 4 ? 1.8f : 2.0f;
        int i;
        for (i = 0; i < n; i++) out[i] *= g;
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
