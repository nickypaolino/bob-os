/* SPDX-License-Identifier: GPL-3.0-only
 * T5's bass octave and the note a new step gets: at power-on, in Patterns 1 to 4, after a reset, a machine swap, a song's
 * load, sub-bass auto-sync, and while a chain plays. INIT 1 & subs start at OCT 0; Pat 2/3 std BASS at OCT -1. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include <stdio.h>
#include <string.h>
static int bad, n;
#define T(c, ...) do { n++; if (!(c)) { bad++; printf("FAIL "); printf(__VA_ARGS__); puts(""); } } while (0)
static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static uint8_t obj[SQ_STORE_OBJS][SQ_PART_MAX], iob[SQ_PART_MAX]; static int olen[SQ_STORE_OBJS];
static int rd(uint32_t o, void *d, uint32_t m) { if (o >= SQ_STORE_OBJS || olen[o] <= 0 || (uint32_t)olen[o] > m) return -1; memcpy(d, obj[o], (size_t)olen[o]); return olen[o]; }
static int wr(uint32_t o, const void *s, uint32_t k) { if (o >= SQ_STORE_OBJS || k > SQ_PART_MAX) return -1; memcpy(obj[o], s, k); olen[o] = (int)k; return 0; }
static uint32_t ms; static int32_t pcm[2 * CTRL];
static void go(int t) { while (t-- > 0) { if (++ms % 16u == 0u) { h1_frame(ms); h1_song_poll(h1_silent() && !h1_voices_active() && !h1_seq_playing()); } h1_render(pcm, CTRL); } }
static void btn(int b) { h1_button(b, 1); go(60); h1_button(b, 0); go(120); }
static void key(int k) { h1_key(k, 1); go(60); h1_key(k, 0); go(120); }
static void pattern(int p) { btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[p]); btn(H1_BTN_HOME); go(100); }
static int oct(int t) { ui_seq_set_trk((uint8_t)t); return st.octave; }
/* a new step's note on track t of the pattern on the screen: a free step is set in the grid, read and taken out again */
static int fresh(int t)
{
    int s, note = -1; const SeqStep *q; const int p = ui_seq_pat();
    ui_seq_set_trk((uint8_t)t); ui_seq_enter_grid(); go(50);
    for (s = 0; s < 16; s++) { q = seq_step_get(seq_live_pat(p), t, s); if (!q || !(q->flags & SQF_NOTE)) break; }
    if (s == 16) { SeqPat *e = seq_edit_pat((uint8_t)p); seq_step_clear(e, (uint8_t)t, 15u); seq_commit_pat((uint8_t)p); s = 15; go(50); }
    key(WK[s]); q = seq_step_get(seq_live_pat(p), t, s); if (q && q->notes[0]) note = q->notes[0] - 1;
    { SeqPat *e = seq_edit_pat((uint8_t)p); seq_step_clear(e, (uint8_t)t, (uint8_t)s); seq_commit_pat((uint8_t)p); go(50); }
    return note;
}
static void machine(int t, int inst) { SeqPat *e; ui_seq_set_trk((uint8_t)t); e = seq_edit_pat((uint8_t)ui_seq_pat()); seq_track_set_inst(e, t, inst, 0); ui_trk_oct_inst((uint8_t)t, (uint8_t)inst); seq_commit_pat((uint8_t)ui_seq_pat()); go(50); }
static void boot(void) { h1_init(44118); h1_song_io(rd, wr, iob); h1_speaker(1); h1_master(300); go(500); }
int main(void)
{
    static const int O[4] = {0, -1, -1, 0};
    int p, k;
    boot();
    T(oct(4) == 0, "power-on: T5's octave %d", oct(4)); T(oct(5) == 0, "power-on: T6's octave %d", oct(5));
    k = fresh(4); T(k >= 36 && k <= 60, "power-on: a new bass step is note %d", k);
    k = fresh(5); T(k == 60, "power-on: a new step on T6 is note %d", k);
    for (p = 1; p < 4; p++) { pattern(p); T(ui_seq_pat() == p, "Pattern %d is not up", p + 1); T(oct(4) == (seq_live_pat(p)->trk[4].inst == MACH_BASS ? O[p] : 0), "Pattern %d: T5's octave %d", p + 1, oct(4));
        k = fresh(4); T(k >= 36 && k <= 60, "Pattern %d: a new bass step is note %d", p + 1, k); }
    /* Pat 2 (ACID): browsing T5 from 303 (-1 oct) -> ROUND 808 (-2 oct sub) auto-syncs OCT -1 -> 0 and back,
     * while respecting a manual user octave override */
    pattern(1); ui_seq_set_trk(4); T(st.octave == -1, "Pat 2 303 starts at OCT -1 (%d)", st.octave);
    h1_encoder(H1_ENC_ALGO, 16); go(40);
    T(seq_live_pat(1)->trk[4].algo == 16 && st.octave == 0, "Pat 2 T5 -> ROUND 808 sub auto-syncs OCT 0 (algo=%d oct=%d)", seq_live_pat(1)->trk[4].algo, st.octave);
    h1_encoder(H1_ENC_ALGO, 5); go(40);
    T(seq_live_pat(1)->trk[4].algo == 21 && st.octave == -1, "Pat 2 T5 -> MOOG BASS auto-syncs back to OCT -1 (algo=%d oct=%d)", seq_live_pat(1)->trk[4].algo, st.octave);
    ui_trk_oct_set(1); h1_encoder(H1_ENC_ALGO, -5); go(40);
    T(seq_live_pat(1)->trk[4].algo == 16 && st.octave == 1, "Pat 2 T5 manual OCT +1 preserved across sub switch (%d)", st.octave);
    h1_encoder(H1_ENC_ALGO, -16); ui_trk_oct_set(-1); go(40);
    /* T5 with another machine on Pat 2: no bass octave, and back */
    pattern(0); pattern(1); machine(4, MACH_STAB); T(oct(4) == 0, "T5 to STAB: octave %d", oct(4)); k = fresh(4); T(k == 60, "T5 to STAB: a new step is note %d", k);
    { static const int M[2] = {MACH_DT_SMP, MACH_KICK}; for (p = 0; p < 2; p++) { machine(4, MACH_BASS); T(oct(4) == -1, "T5 to BASS again: octave %d", oct(4)); machine(4, M[p]); T(oct(4) == 0, "T5 from BASS to machine %d: octave %d", M[p], oct(4)); } machine(4, MACH_STAB); }
    pattern(0); pattern(1); T(oct(4) == 0, "T5 STAB, there and back: octave %d", oct(4));
    machine(4, MACH_BASS); T(oct(4) == -1, "T5 back to BASS: octave %d", oct(4)); k = fresh(4); T(k >= 36 && k <= 60, "T5 back to BASS: a new bass step is note %d", k);
    /* the octave saved with another track selected */
    pattern(0); ui_seq_set_trk(5); ui_trk_oct_set(1); ui_init(); T(oct(4) == 0, "T6 saved at +1: T5's octave %d", oct(4)); T(oct(5) == 1, "T6 saved at +1: it is %d", oct(5));
    /* a song saved with a BASS, loaded over one with a STAB */
    boot(); ui_trk_oct_set(0); T(seq_song_save(0) == 0, "the song is not saved"); go(3000);
    machine(4, MACH_STAB); k = fresh(4); btn(H1_BTN_HOME); btn(H1_BTN_SAVE); T(ui_seq_mode() == UISQ_SONG, "SONGS is not up (%d)", ui_seq_mode());
    for (p = 0; p < 2 && seq_live_pat(0)->trk[4].inst != MACH_BASS; p++) { h1_key(WK[0], 1); go(1500); h1_key(WK[0], 0); go(300); }
    T(seq_live_pat(0)->trk[4].inst == MACH_BASS, "the song is not loaded"); T(oct(4) == 0, "song loaded: T5's octave %d", oct(4));
    btn(H1_BTN_HOME); k = fresh(4); T(k >= 36 && k <= 60, "song loaded: a new bass step is note %d", k);
    /* a chain of Patterns 1 to 4 plays */
    { SeqChain *c = seq_chain_work(); seq_chain_push(c, 0); seq_chain_push(c, 1); seq_chain_push(c, 2); seq_chain_push(c, 3); c->chain_on = 1; seq_chain_commit(); }
    ui_seq_set_trk(5); ui_trk_oct_set(1);        /* the player's own octave on T6 lives through the chain */
    btn(H1_BTN_HOME); btn(H1_BTN_PLAY);
    { int seen = 0, i; for (i = 0; i < 60 && seen != 15; i++) { int q = ui_seq_pat(); if (!(seen >> q & 1)) { const int bass = seq_live_pat(q)->trk[4].inst == MACH_BASS; seen |= 1 << q; k = oct(4); T(k == (bass ? O[q] : 0), "chain, Pattern %d: T5's octave %d", q + 1, k); k = oct(5); T(k == 1, "chain, Pattern %d: T6's own octave is %d", q + 1, k);
        if (bass) { k = fresh(4); T(k >= 36 && k <= 60, "chain, Pattern %d: a new bass step is note %d", q + 1, k); } } go(400); } T(seen == 15, "the chain did not go round (%d)", seen); }
    ui_seq_set_trk(4); ui_trk_oct_set(1);        /* and one chosen on T5 itself */
    { int i, was = ui_seq_pat(); for (i = 0; i < 30 && ui_seq_pat() == was; i++) go(400); T(ui_seq_pat() != was, "the chain stands still"); T(oct(4) == 1, "chain: T5's own octave became %d", oct(4)); }
    btn(H1_BTN_PLAY);
    printf("v08_oct: %d of %d failed\n", bad, n);
    return bad != 0;
}
