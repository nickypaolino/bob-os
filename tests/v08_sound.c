/* What comes out, not what a meter says: PUMP, solo, mute and SPACE pressed as a player presses them, then measured at
 * the output, each on the headphones and on the built-in speaker. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/reverb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
f32 fx_sc_gr(void);
static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26}, BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static int32_t pcm[2 * CTRL];
static uint32_t ms;
static int checks, fails, frac;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double low_e, open_e;                             /* what came while PUMP was down, and while it was open */
static long low_n, open_n;
static double go(int t)                                  /* t ms; the level in dB */
{
    double e = 0;
    long n = 0;
    low_e = open_e = 0; low_n = open_n = 0;
    for (t = t * 1379 / 1000; t > 0; t--) {               /* 1378.7 blocks a second */
        double s = 0, g;
        int i;
        h1_render(pcm, CTRL);
        for (i = 0; i < 2 * CTRL; i++) s += (pcm[i] / 8388608.0) * (pcm[i] / 8388608.0);
        e += s; n += 2 * CTRL;
        g = fx_sc_gr();
        if (g < 0.35) { low_e += s; low_n += 2 * CTRL; }
        else if (g > 0.9) { open_e += s; open_n += 2 * CTRL; }
        if (++frac == 22) { frac = 0; h1_frame(ms += 16); }
    }
    return 10.0 * log10(e / (double)(n ? n : 1) + 1e-20);
}
static double lev(double e, long n) { return 10.0 * log10(e / (double)(n ? n : 1) + 1e-20); }
static void btn(int b) { h1_button(b, 1); go(32); h1_button(b, 0); go(32); }
static void key(int k) { h1_key(k, 1); go(32); h1_key(k, 0); go(32); }
static void start(int speaker, int pat)                  /* HOME, SEQ three times, the pattern's key, PLAY */
{
    h1_init(44118); h1_speaker(speaker); go(300);
    btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[pat]); btn(H1_BTN_PLAY); go(400);
}
static void alone(int pat, int trk)                      /* only this track is heard; the kick still strikes for PUMP */
{
    SeqPat *p = seq_edit_pat(pat);
    int i;
    for (i = 0; i < SQ_NTRK; i++) if (i != trk) p->trk[i].level = 0;
    seq_commit_pat(pat);
}

static void solo(int t) { int n = 0; h1_button(H1_BTN_EDIT, 1); go(32); h1_key(BK[t], 1); while (!strstr(h1_toast_now(), "SOLO") && n++ < 200) go(4); h1_key(BK[t], 0); h1_button(H1_BTN_EDIT, 0); }
int main(void)
{
    static const char *const ON[2] = {"headphones", "speaker"};
    int s, i, ty;
    for (s = 0; s < 2; s++) {
        /* PUMP on the kick goes down on the bass and on the JUNO, wherever you listen */
        for (i = 0; i < 2; i++) {
            const int trk = i ? 7 : 4;
            double d;
            SeqChain *c;
            start(s, 3);
            c = seq_chain_work(); c->sc[0] = 80; c->sc[1] = PUMP_KICK; seq_chain_commit();
            alone(3, trk); go(1000); go(6000);
            d = lev(open_e, open_n) - lev(low_e, low_n);
            printf("  %s: PUMP 80 takes T%d down %.1f dB\n", ON[s], trk + 1, d);
            CHECK(low_n && open_n && d > 6.0, "%s: PUMP ducks T%d (%.1f dB)", ON[s], trk + 1, d);
        }
        /* FILTER closed takes the kick and the bass away, wherever you listen */
        for (i = 0; i < 2; i++) {
            const int trk = i ? 4 : 0;
            double open, shut;
            start(s, 3); alone(3, trk); go(500); open = go(3000);
            mflt_knob[0] = 0; go(500); shut = go(3000); mflt_knob[0] = 50;
            printf("  %s: FILTER at 0 takes T%d from %.1f to %.1f dB\n", ON[s], trk + 1, open, shut);
            CHECK(open > -40.0 && shut < open - 20.0, "%s: FILTER reaches T%d (%.1f to %.1f dB)", ON[s], trk + 1, open, shut);
        }
        /* a punch-in filter (FX held, W2) reaches the kick, wherever you listen */
        {
            double open, shut;
            start(s, 3); alone(3, 0); go(500); open = go(3000);
            h1_button(H1_BTN_FX, 1); go(32); h1_key(WK[1], 1); go(500); shut = go(3000);
            h1_key(WK[1], 0); h1_button(H1_BTN_FX, 0); go(32);
            printf("  %s: the punch-in HPF takes T1 from %.1f to %.1f dB\n", ON[s], open, shut);
            CHECK(open > -40.0 && shut < open - 12.0, "%s: the punch-in HPF reaches T1 (%.1f to %.1f dB)", ON[s], open, shut);
        }
        /* the kick soloed: nothing else is left ringing */
        for (i = 0; i < 4; i++) {
            int n, left = 0;
            start(s, 3); go(3000 + 130 * i);
            btn(H1_BTN_HOME); btn(H1_BTN_SEL); solo(0); go(68);
            for (n = 0; n < NVOICE; n++) left += voices[n].stage && (voices[n].trk & 7u) != 0u;
            CHECK(seq_live_pat(3)->trk[0].solo, "EDIT + hold BK1 solos the kick");
            CHECK(!left, "%s: 100 ms after the kick's solo %d voices of other tracks still sound", ON[s], left);
            go(1500); solo(0); go(2500);
            for (n = 0, left = 0; n < NVOICE; n++) left += voices[n].stage && (voices[n].trk & 7u) != 0u;
            CHECK(left, "%s: and they come back when it goes", ON[s]);
        }
        /* muting the JUNO stops it as quickly */
        {
            int n, left = 0;
            SeqPat *p;
            start(s, 3); go(3000);
            p = seq_edit_pat(3); p->trk[7].mute = 1; seq_commit_pat(3); go(60);
            for (n = 0; n < NVOICE; n++) left += voices[n].stage && (voices[n].trk & 7u) == 7u;
            CHECK(!left, "%s: 60 ms after the JUNO's mute %d of its voices still sound", ON[s], left);
            /* but a mute that comes with the next pattern lets its last notes ring out */
            start(s, 3);
            p = seq_edit_pat(2); p->trk[7].mute = 1; seq_commit_pat(2);
            btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[2]);
            for (n = 0; n < 9000 && seq_cur_pat() != 2; n++) go(1);
            CHECK(seq_cur_pat() == 2, "the next pattern comes");
            go(100);
            for (n = 0, left = 0; n < NVOICE; n++) left += voices[n].stage == 4 && (voices[n].trk & 7u) == 7u;
            CHECK(left, "%s: the JUNO rings out into a pattern that mutes it", ON[s]);
        }
        /* RUMBLE goes with T1 when a mute or a solo silences it, rings out after STOP, and is all there for the next kick */
        for (i = 0; i < 6; i++) {
            static const char *const WHAT[6] = {"STOP", "T1's mute", "T5's solo", "a mute taken back at once", "a solo while a hand holds T1", "RUMBLE to 0 and back while it fades"};
            const double floor_ = s ? -85.0 : -75.0;
            double was, now;
            SeqChain *c;
            SeqPat *p;
            int n;
            start(s, 3); alone(3, 8);
            c = seq_chain_work(); c->rumble = 80; seq_chain_commit();
            go(2000); was = go(2000);
            if (i == 4) { btn(H1_BTN_HOME); key(BK[0]); h1_key(WK[0], 1); go(40); }
            p = seq_edit_pat(3);
            if (i == 2 || i == 4) p->trk[4].solo = 1; else if (i) p->trk[0].mute = 1;
            if (i) seq_commit_pat(3); else btn(H1_BTN_PLAY);
            if (i == 3) { go(20); p = seq_edit_pat(3); p->trk[0].mute = 0; seq_commit_pat(3); go(2000); now = go(2000); }
            else if (i == 5) {
                for (n = 0; n < 2; n++) { go(n ? 300 : 20); c = seq_chain_work(); c->rumble = n ? 80 : 0; seq_chain_commit(); }
                p = seq_edit_pat(3); p->trk[0].mute = 0; seq_commit_pat(3); go(2000); now = go(2000);
            } else { go(80); now = go(60); }
            if (i == 4) { h1_key(WK[0], 0); go(40); }
            printf("  %s: RUMBLE %.0f dB, after %s %.0f dB\n", ON[s], was, WHAT[i], now);
            if (i == 3 || i == 5) CHECK(fabs(now - was) < 1.0, "%s: RUMBLE is back after %s (%.1f, was %.1f)", ON[s], WHAT[i], now, was);
            else if (i == 1 || i == 2) CHECK(was > floor_ && now < was - 40.0, "%s: RUMBLE is gone after %s (%.1f, was %.1f)", ON[s], WHAT[i], now, was);
            else CHECK(now > was - 25.0, "%s: RUMBLE goes on after %s (%.1f, was %.1f)", ON[s], WHAT[i], now, was);
        }
        /* a kick that lands while it fades is not lost with it: a mute of 8 ms, over just before the kick,
         * against the same beat without a mute (i = 0) */
        double plain = 0;
        for (i = 0; i < 4; i++) {
            double now;
            SeqChain *c;
            SeqPat *p;
            int n, t;
            uint32_t was = 0;
            start(s, 3); alone(3, 8);
            c = seq_chain_work(); c->rumble = 80; seq_chain_commit();
            go(1500);
            for (t = 0; t < 2; t++) {                    /* from one kick to the next, 500 ms apart */
                uint32_t st = 0;
                for (n = 0; n < 1200; n++) {
                    int k;
                    go(1);
                    for (k = 0, st = 0; k < NVOICE; k++) if (voices[k].stage && !(voices[k].trk & 7u) && voices[k].stamp > st) st = voices[k].stamp;
                    if (st > was && was) break;
                    was = st ? st : was;
                }
                was = st;
            }
            go(487 - 5 * i);
            p = seq_edit_pat(3); p->trk[0].mute = i > 0; seq_commit_pat(3); go(8);
            p = seq_edit_pat(3); p->trk[0].mute = 0; seq_commit_pat(3); go(5 + 5 * i);
            now = go(200);
            if (!i) plain = now;
            printf("  %s: the 200 ms after a kick, RUMBLE %.1f dB%s\n", ON[s], now, i ? " (struck in its fade)" : "");
            CHECK(!i || fabs(now - plain) < 1.0, "%s: a kick %d ms into the fade keeps its RUMBLE (%.1f dB, without a mute %.1f)", ON[s], 13 + 5 * i, now, plain);
        }
        /* SPACE: with the sends up every TYPE rings on after STOP, OFF doesn't; with no send none is heard */
        {
            double off = 0, tail[RVB_NTYPE];
            start(s, 2); btn(H1_BTN_HOME); btn(H1_BTN_SEL);
            for (i = 0; i < 3; i++) { int k; key(BK[1 + 3 * i]); for (k = 0; k < 40; k++) { h1_encoder(H1_ENC_K3, 3); go(16); } }
            CHECK(seq_live_pat(2)->trk[1].rev_send == 100 && seq_live_pat(2)->trk[4].rev_send == 100 && seq_live_pat(2)->trk[7].rev_send == 100, "K3 on TRACKS turns SPACE to 100");
            btn(H1_BTN_FX); btn(H1_BTN_FX); btn(H1_BTN_FX);
            for (ty = 0; ty < RVB_NTYPE; ty++) {
                if (ty) h1_encoder(H1_ENC_K1, 1);
                go(1500); btn(H1_BTN_PLAY); go(300); tail[ty] = go(500); btn(H1_BTN_PLAY);
                CHECK(rvb_type == ty, "K1 on SPACE turns TYPE to %d (%d)", ty, rvb_type);
                if (!ty) off = tail[0];
                else CHECK(tail[ty] > off + 12.0 && tail[ty] > -65.0, "%s: TYPE %d rings on after STOP (%.1f dB, OFF %.1f)", ON[s], ty, tail[ty], off);
            }
            printf("  %s: 0.3 to 0.8 s after STOP: OFF %.1f dB, TYPE 1 to %d:", ON[s], off, RVB_NTYPE - 1);
            for (ty = 1; ty < RVB_NTYPE; ty++) printf(" %.1f", tail[ty]);
            printf("\n");
        }
    }
#ifdef H1_FUZZ
    /* RUMBLE sleeps once it has rung out, and nobody can hear that it did: random kicks and gaps, against one that never sleeps */
    {
        extern uint8_t fx_test_awake;
        extern int fx_test_asleep(void);
        extern void fx_init(f32), fx_begin(void);
        enum { NB = 40 * 1379 };
        static f32 ref[NB * CTRL];
        double worst = 0;
        int run, pass, k, n, slept = 0;
        for (run = 0; run < 3; run++)
            for (pass = 0; pass < 2; pass++) {
                f32 ph = 0, env = 0;
                uint32_t rnd = 12345u + (uint32_t)run;
                int left = 0;
                fx_init(44118.0f); fx_test_awake = !pass;
                for (k = 0; k < NB; k++) {
                    f32 l[CTRL] = {0}, r[CTRL] = {0}, t1[CTRL];
                    if (left-- <= 0) { f32 u; rnd = rnd * 1664525u + 1013904223u; u = (f32)(rnd >> 16) / 65536.0f; env = 1.0f; ph = 0; left = (int)((0.1f + u * u * 7.9f) * 1379.0f); }
                    for (n = 0; n < CTRL; n++) { ph += (45.0f + 120.0f * env * env) / 44118.0f; ph -= (f32)(int)ph; t1[n] = env > 1e-5f ? (f32)(0.8 * env * sin(6.2831853 * ph)) : 0.0f; env *= 0.99985f; }
                    fx_begin(); fx_rumble_block(l, r, 0, t1, run == 1 ? 1.0f : 0.3f, 0.5f * (f32)run, 1.0f);
                    for (n = 0; n < CTRL; n++) { if (!pass) ref[k * CTRL + n] = l[n]; else if (fabs((double)l[n] - ref[k * CTRL + n]) > worst) worst = fabs((double)l[n] - ref[k * CTRL + n]); }
                    slept += pass && fx_test_asleep();
                }
            }
        printf("  RUMBLE asleep in %d of %d blocks, at most %.0f dB from one that never sleeps\n", slept, 3 * NB, 20.0 * log10(worst + 1e-20));
        CHECK(slept > NB / 4 && worst < 1.2e-4, "RUMBLE sleeps (%d blocks) unheard (%.1e)", slept, worst);
    }
#endif
    printf("v08_sound: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
