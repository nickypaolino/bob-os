/* The knobs' travel (core/fit.c), the drums' free knobs, the CLEAN 303s' level, and the built-in speaker (core/speaker.h). */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
static int32_t pcm[512];
static int checks, fails;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double rms, hi, jump, last, lp1, lp2;             /* the level, the level over 300 Hz, the biggest step */
static void go(int blocks)
{
    int i, n = 0;
    double a = 0, b = 0;
    jump = 0;
    while (blocks--) {
        h1_render(pcm, 256);
        for (i = 0; i < 256; i++, n++) {
            double x = (pcm[2 * i] + (double)pcm[2 * i + 1]) / 16777216.0, y;
            lp1 += (x - lp1) * 0.0418; y = x - lp1; lp2 += (y - lp2) * 0.0418; y -= lp2;
            a += x * x; b += y * y;
            if (fabs(x - last) > jump) jump = fabs(x - last);
            last = x;
        }
    }
    rms = sqrt(a / n); hi = sqrt(b / n);
}
static double db(double a, double b) { return 20.0 * log10((a + 1e-12) / (b + 1e-12)); }
static void hit(int inst, int algo, int note, int blocks)
{
    SeqPat *p;
    eng_post(EV_PANIC, 0); go(120);
    p = seq_edit_pat(0);
    seq_track_set_inst(p, 0, (uint8_t)inst, (uint8_t)algo);
    p->trk[0].level = 100; p->trk[0].rev_send = p->trk[0].del_send = 0;
    seq_commit_pat(0); go(4);
    eng_post_sq(1, PART(inst, algo), 0, (uint8_t)note, 100); go(blocks);
    eng_post_sq(0, PART(inst, algo), 0, (uint8_t)note, 0);
}

int main(void)
{
    int i, a, k, n;
    h1_init(44118); go(20);

    /* the maps: a row for every sound, 0 at 0, all the way open at 100, never backwards, no step */
    for (i = 0; i <= MACH_BASS; i++)
        for (a = 0; a < NALGOS(i); a++) {
            const Fit *f = fit_of(i, a);
            f32 was = 0.0f;
            int bad = 0;
            CHECK(f != fit_of(i, NALGOS(i)), "%s %s has its own travel", insts[i]->name, h1_algo_name(i, a));
            CHECK(fit_cut(f->cut, 0.0f) == 0.0f && fit_cut(f->cut, 1.0f) >= 0.9999f, "%s %s: CUTOFF's ends", insts[i]->name, h1_algo_name(i, a));
            for (n = 0; n <= 1000; n++) {
                f32 x = fit_cut(f->cut, (f32)n * 0.001f);
                if (x < was || x > was + 0.02f) bad++;
                was = x;
            }
            CHECK(fit_dec(f->dec, 0) == 0.0f && absf(fit_dec(f->dec, 94) - (f32)f->dec[3]) < 0.001f, "%s %s: DEC's ends", insts[i]->name, h1_algo_name(i, a));
            for (n = 1; n <= 94; n++) if (fit_dec(f->dec, n) <= fit_dec(f->dec, n - 1)) bad++;
            CHECK(!bad, "%s %s: always onwards (%d)", insts[i]->name, h1_algo_name(i, a), bad);
        }
    CHECK(fit_atk(0) == 0.0f && fit_atk(100) == 100.0f, "ATK's ends");
    for (n = 1, k = 0; n <= 100; n++) k += fit_atk(n) <= fit_atk(n - 1);
    CHECK(!k, "ATK: always onwards");

    /* the drums' knobs: none is a second LEVEL, a free one is another page's, and it is the same value */
    for (i = MACH_KICK; i < MACH_BASS; i++)
        for (a = 0; a < NALGOS(i); a++)
            for (k = 0; k < 4; k++) {
                const DrumKnob *q = &dr_algo(i, a)->k[k];
                TrackStrip s;
                uint8_t *at = h1_src_at(&s, i, a, k);
                CHECK(strcmp(q->nm, "LEVEL"), "%s %s K%d is not a LEVEL", insts[i]->name, h1_algo_name(i, a), k + 1);
                CHECK(at == (q->id == DR_ID_CUT ? &s.flt[0] : q->id == DR_ID_DEC ? &s.amp[1] : q->id == DR_ID_DRIVE ? &s.amp[3] : q->id == DR_ID_TYPE ? &s.amp[2] : &s.src[k]),
                      "%s %s K%d %s turns what it says", insts[i]->name, h1_algo_name(i, a), k + 1, q->nm);
                CHECK(DR_ID_PAGE(q->id) || (q->lo <= q->mid && q->mid <= q->hi), "%s %s %s: its default is on its travel", insts[i]->name, h1_algo_name(i, a), q->nm);
            }
    for (a = 0, n = 0; a < NALGOS(MACH_CLAP); a++) for (k = 0; k < 4; k++) if (dr_algo(MACH_CLAP, a)->k[k].id == DR_ID_DEC) {
        n++;
        CHECK(!strcmp(h1_src_text(MACH_CLAP, a, k, 96), "INF") && !*h1_src_text(MACH_CLAP, a, k, 50), "the RIM's DECAY says INF as the AMP page does");
    }
    CHECK(n == 1, "(one RIM has DECAY: %d)", n);

    /* the CLEAN 303s are as loud as the SOFT ones (the RATs, all buzz, have more energy for the same loudness) */
    {
        double r[6];
        for (a = 0; a < 6; a++) { hit(MACH_BASS, a, 36, 60); r[a] = rms; }
        for (a = 4; a < 6; a++) CHECK(fabs(db(r[a], r[a - 2])) < 3.0, "303 %s: %.1f dB from %s", h1_algo_name(MACH_BASS, a), db(r[a], r[a - 2]), h1_algo_name(MACH_BASS, a - 2));
    }

    /* the speaker: a kick is heard on it, a hat stays as it is, headphones hear none of it */
    {
        double k0, k1, k2, h0, h1;
        hit(MACH_KICK, 0, 60, 60); k0 = hi;
        hit(MACH_HATS, 0, 60, 60); h0 = hi;
        h1_speaker(1); go(20);
        hit(MACH_KICK, 0, 60, 60); k1 = hi;
        CHECK(!memcmp(&pcm[0], &pcm[1], 4), "one speaker: left is right");
        hit(MACH_HATS, 0, 60, 60); h1 = hi;
        h1_speaker(0); go(20);
        hit(MACH_KICK, 0, 60, 60); k2 = hi;
        printf("  over 300 Hz: kick %+.1f dB on the speaker, hat %+.1f dB\n", db(k1, k0), db(h1, h0));
        CHECK(db(k1, k0) > 8.0, "a kick comes through the speaker (%+.1f dB)", db(k1, k0));
        CHECK(fabs(db(h1, h0)) < 1.0, "a hat stays as it is (%+.1f dB)", db(h1, h0));
        CHECK(fabs(db(k2, k0)) < 0.5, "headphones: the kick as before (%+.2f dB)", db(k2, k0));
    }
    /* headphones in and out over a held 303 and a held JUNO: no click */
    for (i = MACH_BASS; i <= MACH_JUNO; i++) {
        double still, most = 0;
        hit(i, 0, 40, 30);
        eng_post_sq(1, PART(i, 0), 0, 40, 100); go(60); go(60); still = jump;
        for (n = 0; n < 8; n++) { h1_speaker(~n & 1); go(7); if (jump > most) most = jump; }
        CHECK(still > 1e-4 && most < still * 1.6, "%s: headphones in and out, no click (%.4f, still %.4f)", insts[i]->name, most, still);
        eng_post(EV_PANIC, 0);
    }
    /* and it comes to rest: a song is only written when all is silent */
    h1_speaker(1); hit(MACH_KICK, 0, 60, 60); go(1500); go(60);   /* (the tail, then what is left) */
    CHECK(rms < 1e-6 && h1_silent(), "the speaker on, and silent again (%.8f)", rms);

    printf("v08_fit: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
