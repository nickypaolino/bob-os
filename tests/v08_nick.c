/* What Nick found on 849696f, pressed as a player presses it: mutes under a solo, the PUMP page's lights, a pattern key while
 * another plays, LIVE REC after STOP away from SEQ, the POOL's lights, two keys on a track with one voice, the ARP over a pattern. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26}, BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static int32_t pcm[2 * CTRL];
static uint32_t ms;
static int checks, fails, frac;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double sum;                               /* the squares of what heard() played */
static long nsum;
static int heard(int t)                          /* t ms; the tracks that struck a note in them */
{
    int m = 0, i;
    uint8_t f0[8];
    for (i = 0; i < 8; i++) f0[i] = eng_trk_fires(i);
    for (t = t * 1379 / 1000; t > 0; t--) {
        h1_render(pcm, CTRL);
        for (i = 0; i < 2 * CTRL; i++) { double x = pcm[i] / 8388608.0; sum += x * x; nsum++; }
        for (i = 0; i < 8; i++) if (eng_trk_fires(i) != f0[i]) { m |= 1 << i; f0[i] = eng_trk_fires(i); }
        if (++frac == 22) { frac = 0; h1_frame(ms += 16); }
    }
    return m;
}
static void btn(int b) { h1_button(b, 1); heard(40); h1_button(b, 0); heard(60); }
static void key(int k) { h1_key(k, 1); heard(40); h1_key(k, 0); heard(60); }
static void mute(int t) { h1_button(H1_BTN_EDIT, 1); heard(40); key(BK[t]); h1_button(H1_BTN_EDIT, 0); heard(40); }
static void start(int pat)
{
    h1_init(44118); ms = 0; frac = 0; heard(300);
    btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[pat]); btn(H1_BTN_PLAY); heard(500);
}

static int note_of(int trk)                      /* the note a held key keeps on the track, -1: none, -2: more than one */
{
    int i, n = -1;
    for (i = 0; i < NVOICE; i++) if (voices[i].stage && voices[i].gate && (voices[i].trk & 7u) == (unsigned)trk) n = n == -1 ? voices[i].note : -2;
    return n;
}
static uint32_t hits(void) { uint32_t n = 0; int i; for (i = 0; i < NVOICE; i++) n += voices[i].serial; return n; }
static void dn(int k) { h1_key(WK[k], 1); heard(60); }
static void up(int k) { h1_key(WK[k], 0); heard(60); }
/* trk by hand, chromatic: from HOME or from SEQ, stopped or while D plays */
static void hands_on(int trk, int seq, int plays)
{
    h1_init(44118); ms = 0; frac = 0; heard(300);
    btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[3]); btn(seq ? H1_BTN_SEQ : H1_BTN_HOME);
    key(BK[trk]); key(BK[10]); if (plays) btn(H1_BTN_PLAY); heard(300);
}

int main(void)
{
    int all, i, pg;
    start(3); all = heard(9000);
    CHECK((all & 0x11) == 0x11, "D plays kick and bass (%02x)", all);
    /* every track soloed: a mute still silences its track, from every FX page */
    for (pg = 0; pg < 4; pg++) {
        int m;
        start(3); btn(H1_BTN_HOME); btn(H1_BTN_SEL);
        for (i = 8; i < 16; i++) key(WK[i]);
        CHECK(!strcmp(h1_toast_now(), "T8 SOLO"), "W16 says T8 SOLO (%s)", h1_toast_now());
        btn(H1_BTN_HOME); for (i = 0; i <= pg; i++) btn(H1_BTN_FX);
        mute(4); heard(200); m = heard(9000);
        CHECK(m == (all & ~0x10), "FX page %d: T5 soloed and muted is silent, the others play (%02x of %02x)", pg, m, all);
        CHECK(!(h1_key_leds_hi() >> BK[4] & 1u) && !(h1_key_leds() >> BK[4] & 1u) && !(h1_key_leds_mid() >> BK[4] & 1u), "FX page %d: T5's key is dark", pg);
        CHECK((h1_key_leds() | h1_key_leds_hi()) >> BK[1] & 1u, "FX page %d: T2's key is lit as on HOME", pg);
        mute(4); heard(200); m = heard(9000);
        CHECK(m == all, "FX page %d: and back (%02x)", pg, m);
    }
    /* one solo: the others stay silent, and the mute of the soloed one too */
    start(3); btn(H1_BTN_HOME); btn(H1_BTN_SEL); key(WK[8]); heard(200);
    CHECK(heard(5000) == 1, "only the kick"); mute(0); heard(200); CHECK(heard(5000) == 0, "the kick soloed and muted: nothing");
    /* a pattern key: it blinks, and comes in at the next bar, not at the end of a pattern of four bars */
    for (i = 0; i < 6; i++) {
        SeqPat *p;
        uint32_t bar = 16u * SQ_PPQ16, tk;
        int n, on = 0, off = 0, shown = -1;
        start(0);
        p = seq_edit_pat(0); p->mlen = 64; seq_commit_pat(0);
        btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); heard(150 + 330 * i);
        CHECK(ui_seq_mode() == UISQ_CHAIN && seq_cur_pat() == 0, "PATTERNS, A plays");
        h1_key(WK[1], 1); heard(20); h1_key(WK[1], 0); tk = seq_pat_pos_ticks();
        for (n = 0; n < 4000 && seq_cur_pat() == 0; n++) {
            uint32_t p0 = seq_pat_pos_ticks();
            heard(5);
            if (seq_cur_pat() == 0) { if (h1_key_leds() >> WK[1] & 1u) on++; else off++; }
            else shown = (int)(p0 % bar);
        }
        CHECK(seq_cur_pat() == 1 && shown >= (int)bar - 8, "B comes in at a bar line (it left at tick %d of %u)", shown, bar);
        CHECK((uint32_t)n * 5u < 2300u, "and at the next one (%d ms, pressed at %u)", n * 5, tk % bar);
        if (n > 80) CHECK(on > 10 && off > 10, "W2 blinks while it waits (%d on, %d off)", on, off);
        heard(100); CHECK((h1_key_leds() >> WK[1] & 1u) && !(h1_key_leds() >> WK[0] & 1u), "then only W2 is lit");
        heard(3000); CHECK(seq_cur_pat() == 1, "and B stays");
    }
    /* two keys within a bar: the last one counts */
    start(0); h1_key(WK[1], 1); heard(20); h1_key(WK[1], 0); heard(20); h1_key(WK[2], 1); heard(20); h1_key(WK[2], 0); heard(2500);
    CHECK(seq_cur_pat() == 2, "B then C: C (%d)", seq_cur_pat());
    /* the same key as what plays takes a waiting one back */
    start(0); h1_key(WK[1], 1); heard(20); h1_key(WK[1], 0); heard(20); h1_key(WK[0], 1); heard(20); h1_key(WK[0], 0); heard(4500);
    CHECK(seq_cur_pat() == 0, "B then A: A stays (%d)", seq_cur_pat());
    /* LIVE REC ends with STOP on every page */
    {
        static const int PG[6] = {H1_BTN_ENV, H1_BTN_LFO, H1_BTN_FX, H1_BTN_GLO, H1_BTN_ARP, H1_BTN_SEL};
        for (i = 0; i < 6; i++) {
            start(3); btn(H1_BTN_SEQ); key(BK[4]); key(BK[10]); btn(H1_BTN_REC); btn(H1_BTN_REC); heard(100);
            CHECK(ui_seq_rec() == 2, "LIVE REC is on (%d)", ui_seq_rec()); btn(PG[i]); btn(H1_BTN_PLAY); heard(200);
            CHECK(!seq_playing() && !ui_seq_rec(), "STOP on page %d ends LIVE REC (plays %d, rec %d)", i, seq_playing(), ui_seq_rec());
        }
    }
    /* the POOL: W13 to W16 light while held, and not after */
    start(3); btn(H1_BTN_HOME); key(BK[7]); key(BK[8]);
    CHECK(ui_seq_mode() == UISQ_POOL, "BK9 opens the POOL");
    for (i = 12; i < 16; i++) {
        h1_key(WK[i], 1); heard(100); CHECK(h1_key_leds_hi() >> WK[i] & 1u, "W%d lights", i + 1);
        h1_key(WK[i], 0); heard(100); CHECK(!(h1_key_leds_hi() >> WK[i] & 1u), "W%d goes dark", i + 1);
    }
    /* two keys on the 303 (one voice): the last wins, letting it go goes back to the one before */
    for (i = 0; i < 4; i++) {
        int a, b, c;
        hands_on(4, i & 1, i >> 1);
        dn(2); a = note_of(4); dn(5); b = note_of(4);
        CHECK(a > 0 && b > a, "%s%s: a key, then a second one (%d, %d)", i & 1 ? "SEQ" : "HOME", i >> 1 ? ", D plays" : "", a, b);
        up(5); CHECK(note_of(4) == a, "the second let go: the first is back (%d of %d)", note_of(4), a);
        heard(1500); CHECK(note_of(4) == a, "and stays while it is held (%d)", note_of(4));
        dn(5);
        if (!(i >> 1)) { uint32_t h = hits(); up(2); CHECK(hits() == h, "the first let go: nothing is struck again"); } else up(2);
        CHECK(note_of(4) == b, "the first let go: the second stays (%d of %d)", note_of(4), b);
        dn(9); a = note_of(4); dn(2); up(2); CHECK(note_of(4) == a, "three keys, the last let go: the middle one is back (%d of %d)", note_of(4), a); up(9);
        dn(2); dn(7); c = note_of(4); up(2); up(7); CHECK(c > b && note_of(4) == b, "three keys, the middle one gone first (%d, %d of %d)", c, note_of(4), b);
        up(5);
        if (!(i >> 1)) { CHECK(note_of(4) == -1, "all let go: silence (%d)", note_of(4)); }
        else { int m = heard(4000); CHECK(m & 0x10, "all let go: the pattern's bass is back (%02x)", m); }
    }
    /* chords and drums have nothing to go back to */
    for (i = 0; i < 4; i++) {
        uint32_t h;
        hands_on(i >> 1 ? 7 : 0, i & 1, 0); dn(2); dn(5); h = hits(); up(5); heard(200);
        CHECK(hits() == h, "T%d: letting go strikes nothing", i >> 1 ? 8 : 1);
        if (i >> 1) CHECK(note_of(7) > 0, "the chord's other note goes on");
        up(2);
    }
    /* HOLD: the kept notes end together, and none of them is struck again */
    hands_on(4, 0, 0); st.keys[3] = 1;
    { uint32_t h = hits(); dn(5); dn(2); up(5); up(2); dn(9); CHECK(hits() == h + 3, "HOLD: three keys, three notes (%u)", hits() - h); up(9); }
    /* a 303 set to POLY still has one voice */
    for (i = 0; i < 2; i++) {
        int a;
        hands_on(4, i, 0); { SeqPat *p = seq_edit_pat(3); p->trk[4].vmode = VMODE_POLY; seq_commit_pat(3); } heard(50);
        dn(2); a = note_of(4); dn(5); up(5); CHECK(note_of(4) == a, "a 303 in POLY: the first key is back (%d of %d)", note_of(4), a); up(2);
    }
    /* the ARP over a pattern: the pattern's notes on that track wait until the key is let go */
    for (i = 0; i < 2; i++) {
        const int t = i ? 4 : 7;
        int before, held, after;
        hands_on(t, 0, 1); btn(H1_BTN_ARP);
        if (ui_page() != PG_ARP) btn(H1_BTN_ARP);
        h1_encoder(H1_ENC_K1, 1); heard(100);
        CHECK(st.ip[st.inst].arp[0] != 0, "the ARP is on");
        before = heard(5000); h1_key(WK[4], 1); heard(100); held = heard(5000); h1_key(WK[4], 0); heard(100); after = heard(5000);
        CHECK(before >> t & 1, "T%d's pattern plays (%02x)", t + 1, before);
        CHECK(!(held >> t & 1) && (held | 1 << t) == before, "a key held: T%d's pattern waits, the others play (%02x)", t + 1, held);
        CHECK(after == before, "let go: it is back (%02x)", after);
    }
    /* a new song's low end: kick 100, bass 82, PUMP and RUMBLE off; RUMBLE at 100 is 3 to 6 dB under the kick, on both outputs */
    start(0);
    CHECK(seq_live_pat(0)->trk[0].level == 100 && seq_live_pat(0)->trk[4].level == 82 && !seq_chain_live()->sc[0] && !seq_chain_live()->rumble,
          "kick 100, bass 82, PUMP off, RUMBLE off");
    for (i = 0; i < 2; i++) {
        double db[2];
        int k;
        for (k = 0; k < 2; k++) {
            SeqPat *p;
            start(3); h1_speaker(i); btn(H1_BTN_HOME);
            p = seq_edit_pat(3); p->trk[0].solo = 1; p->trk[0].level = k ? 0 : 100; seq_commit_pat(3);
            seq_chain_work()->rumble = k ? 100 : 0; seq_chain_commit();
            heard(1500); sum = 0.0; nsum = 0; heard(6000); db[k] = 10.0 * log10(sum / (double)nsum + 1e-20);
        }
        CHECK(db[0] - db[1] > 3.0 && db[0] - db[1] < 6.0, "%s: the kick %.1f dB, RUMBLE 100 by itself %.1f dB", i ? "speaker" : "headphones", db[0], db[1]);
    }
    printf("v08_nick: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
