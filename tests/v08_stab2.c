/* SPDX-License-Identifier: GPL-3.0-only
 * STAB and FM-4BOB repairs after 8122d05, one check each (each fails on 8122d05):
 *  A DUBWISE keeps its level when the track filter closes    B four ADPCM voices, each with its own sound
 *  C ADPCM stabs play at true pitch                          D only WHEEL takes a stereo place
 *  E a third DUB STAB chord: the oldest fades out in a few ms, the two newest stay whole */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/mach_stab.h"
#include "../core/mach_fm.h"

static int fails;
#define CHECK(c, ...) do { int ok_ = (c); printf("%s ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); puts(""); if (!ok_) fails++; } while (0)
static int32_t lr[2 * CTRL];
static void run(int blocks) { while (blocks--) h1_render(lr, CTRL); }

static double dubwise_db(int algo, int cut)
{
    SeqPat *q; double e = 0.0; int k, i;
    h1_init(44118u);
    q = seq_edit_pat(0);
    seq_track_set_inst(q, 5, MACH_STAB, algo);
    q->trk[5].strip.flt[0] = (uint8_t)cut; q->trk[5].rev_send = 0;
    seq_commit_pat(0); st.active_trk = 5;
    run(150);
    eng_post_note(1, 60, 110, 0);
    for (k = 0; k < 300; k++) { run(1); for (i = 0; i < CTRL; i++) { double x = lr[2 * i] / 8388608.0; e += x * x; } }
    return 10.0 * log10(e / (300.0 * CTRL) + 1e-20);
}
static void strike(Voice *v, Blk *b, const InstDef *d, int fm, int algo, int note, int idx)
{
    TrackStrip t; int j;
    memset(v, 0, sizeof *v); memset(b, 0, sizeof *b); memset(&t, 0, sizeof t);
    if (fm) fm_strip(&t, algo); else stab_strip(&t, algo);
    b->isr = 1.0f / 44118.0f; b->algo = algo;
    for (j = 0; j < 4; j++) b->k[j] = (f32)t.src[j] * 0.01f;
    v->idx = (uint8_t)idx; v->sample = (uint8_t)algo; v->pitch = (f32)note; v->vel = 110; v->gate = 1; v->stage = 2; v->env = 1.0f;
    v->r1 = 0.1f + 0.2f * (f32)idx; v->stamp = 100u + (uint32_t)idx;
    d->note(v, b);
    v->u[2] = (uint32_t)t.amp[0] | (uint32_t)t.amp[1] << 8 | (uint32_t)t.amp[2] << 16 | (uint32_t)t.amp[3] << 24;
}
int main(void)
{
    static const int DW[3] = { STAB_DUBWISE_HALF, STAB_DUBWISE_WIDE, STAB_DUBWISE_RAVE }, PC[2] = { STAB_RAVE93_ADPCM, STAB_UKG_ADPCM };
    static Blk b[4], sb; static Voice v[4], s; f32 o[CTRL], a[CTRL];
    int i, j, k, n;

    for (i = 0; i < 3; i++) {
        double open = dubwise_db(DW[i], 100), shut = dubwise_db(DW[i], 60);
        CHECK(fabs(shut - open) < 2.0, "A %s: CUTOFF 100 %.1f dB, 60 %.1f dB", stab_name(DW[i]), open, shut);
    }
    h1_init(44118u);
    memset(eng_vside_slot, -1, NVOICE);
    {
        double e = 0.0, d = 0.0;
        for (i = 0; i < 4; i++) strike(&v[i], &b[i], &mach_stab, 0, PC[i & 1], 48 + 5 * i, i);
        strike(&s, &sb, &mach_stab, 0, PC[0], 58, 2);
        for (k = 0; k < 60; k++) {
            stab_begin_block();
            for (i = 0; i < 4; i++) stab_pcm_prefetch(&v[i], &b[i]);
            for (i = 0; i < 4; i++) mach_stab.render(&v[i], &b[i], i == 2 ? o : a, CTRL);
            stab_begin_block(); stab_pcm_prefetch(&s, &sb); mach_stab.render(&s, &sb, a, CTRL);
            for (j = 0; j < CTRL; j++) { e += a[j] * a[j]; d += (o[j] - a[j]) * (o[j] - a[j]); }
        }
        CHECK(e > 0.0 && d < e * 1e-9, "B four ADPCM voices: the third differs from itself alone by %.1f dB", 10.0 * log10(d / e + 1e-20));
    }
    for (i = 0; i < 2; i++) for (n = 48; n <= 84; n += 12) {
        double want, off;
        strike(&s, &sb, &mach_stab, 0, PC[i], n, 0);
        for (k = 0; k < 100; k++) { stab_begin_block(); stab_pcm_prefetch(&s, &sb); }
        want = 22050.0 / 44118.0 * pow(2.0, (n - 57) / 12.0) * CTRL * 100.0;
        off = 12.0 * log2((double)s.q[0] / want);
        CHECK(fabs(off) < 0.05, "C %s note %d: %+.2f semitones", stab_name(PC[i]), n, off);
    }
    {
        SeqPat *q; int st3 = 0, wh = 0;
        h1_init(44118u);
        q = seq_edit_pat(0);
        seq_track_set_inst(q, 5, MACH_FM, 4); seq_track_set_inst(q, 6, MACH_STAB, STAB_DUB1_SAWS); seq_track_set_inst(q, 4, MACH_STAB, STAB_DUB1_WHEEL);
        seq_commit_pat(0); st.active_trk = 5; run(60);
        for (i = 0; i < 3; i++) eng_post_note(1, 60 + 4 * i, 110, 0);
        run(100); st.active_trk = 6;
        eng_post_note(1, 48, 110, 0); run(20); eng_post_note(1, 55, 110, 0); run(20);
        for (i = 0; i < NVOICE; i++) st3 += voices[i].stage && PART_INST(voices[i].part) == MACH_FM && (voices[i].flags2 & VF2_STEREO) && eng_vside_slot[i] >= 0;
        CHECK(st3 == 3, "D RHODES chord held, two DUB-1 SAWS after it: %d of 3 notes still stereo", st3);
        st.active_trk = 4; eng_post_note(1, 60, 110, 0); run(20);
        for (i = 0; i < NVOICE; i++) wh += voices[i].stage && voices[i].sample == STAB_DUB1_WHEEL && PART_INST(voices[i].part) == MACH_STAB && eng_vside_slot[i] >= 0;
        CHECK(wh == 1, "D WHEEL still has its rotor");
    }
    {
        double p0 = 0.0, p1 = 0.0, last = 0.0, step = 0.0, jump, late = 0.0;
        h1_init(44118u);
        memset(eng_vside_slot, -1, NVOICE);
        for (i = 0; i < 2; i++) strike(&voices[i], &b[i], &mach_fm, 1, 14, 48 + 7 * i, i);
        for (k = 0; k < 40; k++) for (i = 0; i < 2; i++) {
            mach_fm.render(&voices[i], &b[i], o, CTRL);
            if (i == 0) for (j = 0; j < CTRL; j++) { if (k > 20) { p0 = fmax(p0, fabs(o[j])); step = fmax(step, fabs(o[j] - last)); } last = o[j]; }
        }
        strike(&voices[2], &b[2], &mach_fm, 1, 14, 62, 2);
        mach_fm.render(&voices[0], &b[0], o, CTRL);
        jump = fabs(o[0] - last);
        for (k = 0; k < 12; k++) {               /* 9 ms */
            for (j = 0; j < CTRL; j++) p1 = fmax(p1, fabs(o[j]));
            if (k >= 8) for (j = 0; j < CTRL; j++) late = fmax(late, fabs(o[j]));
            if (voices[0].stage != 4) mach_fm.render(&voices[0], &b[0], o, CTRL); else memset(o, 0, sizeof o);
        }
        CHECK(voices[0].stage == 4 && late < 1e-3, "E the oldest DUB STAB has ended after 9 ms (what is left: %.4f)", late);
        CHECK(p1 < p0 * 1.1, "E and got no louder on its way out (%.3f, before %.3f)", p1, p0);
        CHECK(jump < step * 1.5, "E without a click (step %.4f, its own largest %.4f)", jump, step);
        CHECK(voices[1].stage != 4 && voices[2].stage != 4, "E the two newest play on");
    }
    printf("v08_stab2: %d failed\n", fails);
    return fails != 0;
}
