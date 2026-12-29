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
static void solo(int t) { h1_button(H1_BTN_EDIT, 1); heard(40); h1_key(BK[t], 1); heard(500); h1_key(BK[t], 0); heard(60); h1_button(H1_BTN_EDIT, 0); heard(40); }
static int lit(int t) { return (int)((h1_key_leds() | h1_key_leds_hi() | h1_key_leds_mid()) >> BK[t] & 1u); }
static int on_mask(int all) { int i, m = 0; heard(60); for (i = 0; i < 8; i++) m |= !seq_trk_silent(seq_live_pat(seq_cur_pat()), i) << i; return m & all; }
/* the bass band between T1's kicks (the 2nd to the 4th sixteenth), in dB */
static void start(int pat);
static double between(int pat, int rmb)
{
    const double kl = 1 - exp(-6.28318531 * 150 / 44118), kh = 1 - exp(-6.28318531 * 35 / 44118);
    double l1 = 0, l2 = 0, h1 = 0, h2 = 0, e = 0;
    long k = 0;
    int i, n;
    SeqChain *ch;
    SeqPat *p;
    start(pat);
    p = seq_edit_pat((uint8_t)pat); for (i = 0; i < 8; i++) p->trk[i].mute = i != 0 && i != 4; seq_commit_pat((uint8_t)pat);
    ch = seq_chain_work(); ch->rumble = (uint8_t)rmb; ch->sc[0] = 0; seq_chain_commit(); heard(3000);
    for (i = 0; i < 6 * 1379; i++) {
        h1_render(pcm, CTRL); if (++frac == 22) { frac = 0; h1_frame(ms += 16); }
        for (n = 0; n < CTRL; n++) {
            double x = pcm[2 * n] / 8388608.0, y;
            l1 += (x - l1) * kl; l2 += (l1 - l2) * kl; h1 += (l2 - h1) * kh; y = l2 - h1; h2 += (y - h2) * kh; y -= h2;
            if ((seq_pat_tick() / SQ_PPQ16) & 3) { e += y * y; k++; }
        }
    }
    return 10 * log10(e / (double)k + 1e-20);
}
static void start(int pat)
{
    h1_init(44118); ms = 0; frac = 0; heard(300);
    btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[pat]); btn(H1_BTN_PLAY); heard(500);
}

static int note_of(int trk)                      /* the note a held key keeps on the track, -1: none, -2: more than one */
{
    int i, n = -1;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && (voices[i].trk & 7u) == (unsigned)trk &&
            (!voices[i].seq || ui_seq_note_held(voices[i].part, trk, voices[i].note)))
            n = n == -1 ? voices[i].note : -2;
    return n;
}
static uint32_t hits(void) { uint32_t n = 0; int i; for (i = 0; i < NVOICE; i++) n += voices[i].serial; return n; }
static void dn(int k) { h1_key(WK[k], 1); heard(60); }
static void up(int k) { h1_key(WK[k], 0); heard(60); }
/* trk by hand, chromatic: from HOME or from SEQ, stopped or while D plays */
static void hands_on(int trk, int seq, int plays)
{
    h1_init(44118); ms = 0; frac = 0; heard(300);
    btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[3]); btn(seq ? H1_BTN_SEQ : H1_BTN_HOME);
    key(BK[trk]); key(BK[10]); if (plays) btn(H1_BTN_PLAY); heard(300);
}

int main(void)
{
    int all, i, pg;
    start(3); all = heard(9000);
    CHECK((all & 0x11) == 0x11, "D plays kick and bass (%02x)", all);
    /* EDIT + BK on every page: a tap mutes and unmutes, a hold solos, one track at a time */
    for (pg = 0; pg < 13; pg++) {
        static const char *const NM[13] = {"HOME", "FLTR", "AMP", "LFO", "KEYS", "ARP", "PUMP", "MASTER", "SPACE", "FILTER", "SEL", "SEQ", "GLO"};
        const int hear = pg == 0 || pg == 9 || pg >= 10;      /* the others: by their mutes and solos, which these three prove */
        int m;
        start(3); btn(H1_BTN_HOME); heard(300);
        for (i = 0; i < (pg == 2 ? 2 : pg == 1); i++) btn(H1_BTN_ENV);
        if (pg == 3) btn(H1_BTN_LFO);
        for (i = 0; i < pg - 3 && pg < 6; i++) btn(H1_BTN_ARP);
        for (i = 0; i < pg - 5 && pg < 10; i++) btn(H1_BTN_FX);
        if (pg >= 10) btn(pg == 10 ? H1_BTN_SEL : pg == 11 ? H1_BTN_SEQ : H1_BTN_GLO);
        mute(4); CHECK(!strcmp(h1_toast_now(), "T5 MUTED"), "%s: %s", NM[pg], h1_toast_now());
        m = hear ? heard(4500) : on_mask(all); CHECK(m == (all & ~0x10), "%s: T5 muted (%02x of %02x)", NM[pg], m, all);
        CHECK(!lit(4) && lit(0), "%s: T5's key is dark, T1's lit", NM[pg]);
        solo(4); CHECK(!strcmp(h1_toast_now(), "T5 SOLO"), "%s: %s", NM[pg], h1_toast_now());
        m = hear ? heard(4500) : on_mask(all); CHECK(m == 0x10, "%s: the solo plays a muted track, alone (%02x)", NM[pg], m);
        CHECK(lit(4) && !lit(1), "%s: T5's key is lit, T2's dark", NM[pg]);
        solo(0); m = hear ? heard(4500) : on_mask(all); CHECK(m == 1, "%s: the solo goes to T1 (%02x)", NM[pg], m);
        mute(4); CHECK(!strcmp(h1_toast_now(), "T5 ON"), "%s: %s", NM[pg], h1_toast_now());
        m = hear ? heard(4500) : on_mask(all); CHECK(m == all, "%s: a tap on a silent track ends the solo (%02x)", NM[pg], m);
        mute(1); solo(0); solo(0); CHECK(!strcmp(h1_toast_now(), "T1 SOLO OFF"), "%s: %s", NM[pg], h1_toast_now());
        m = hear ? heard(4500) : on_mask(all); CHECK(m == (all & ~2), "%s: after the solo the mutes are as before (%02x)", NM[pg], m);
        solo(0); mute(0); m = hear ? heard(4500) : on_mask(all); CHECK(m == (all & ~2), "%s: a tap on the soloed track un-solos without muting it (%02x)", NM[pg], m);
    }
    /* SEL: all sixteen white keys play the picked track, the note and the sound HOME plays, and light while they are down */
    for (pg = 0; pg < 4; pg++) {
        static const int TR[4] = {4, 5, 6, 0};
        int home[16][2], k, same = 1, glow = 1, quiet = 1, one = 0;
        uint32_t lamp[16][2], white = 0u;
        for (i = 0; i < 16; i++) white |= 1u << WK[i];
        for (k = 0; k < 2; k++) {
            start(0); btn(H1_BTN_PLAY); heard(3000); btn(H1_BTN_HOME); if (k) btn(H1_BTN_SEL);
            key(BK[TR[pg]]); btn(H1_BTN_OCTDN);
            for (i = 0; i < 16; i++) {
                int n, v = -1, j; const uint32_t was = hits();
                dn(i); n = note_of(TR[pg]);
                for (j = 0; j < NVOICE; j++) if (voices[j].stage && voices[j].gate && (voices[j].trk & 7u) == (unsigned)TR[pg]) v = voices[j].part << 8 | voices[j].sample;
                if (!k) { home[i][0] = n; home[i][1] = v; lamp[i][0] = h1_key_leds() & white; }
                else {
                    same &= home[i][0] == n && home[i][1] == v; one += hits() != was;
                    glow &= (int)(h1_key_leds() >> WK[i] & 1u) && (h1_key_leds() & white) == lamp[i][0];
                }
                up(i); heard(600);
                if (!k) lamp[i][1] = h1_key_leds() & white;
                else quiet &= (h1_key_leds() & white) == lamp[i][1] && !((h1_key_leds_hi() | h1_key_leds_mid()) & white) && (pg > 1 || note_of(TR[pg]) == -1);     /* (a drum rings to its end) */
            }
        }
        CHECK(same && one == 16, "SEL, T%d: W1 to W16 play what they play on HOME (%d of 16 sound)", TR[pg] + 1, one);
        CHECK(glow && quiet, "SEL, T%d: a key is lit while it is down, and all lights are HOME's (%d %d)", TR[pg] + 1, glow, quiet);
        CHECK(on_mask(0xFF) == 0xFF && ui_seq_mode() == UISQ_TRACKS, "SEL, T%d: they mute nothing", TR[pg] + 1);
    }
    start(0); btn(H1_BTN_PLAY); heard(3000); btn(H1_BTN_HOME); btn(H1_BTN_SEL); key(BK[4]);     /* a key held while SEL closes, or another track is picked */
    dn(0); btn(H1_BTN_SEL); btn(H1_BTN_SEL); up(0); heard(600); CHECK(note_of(4) == -1, "held out of SEL, a note ends with its key");
    btn(H1_BTN_SEL); dn(0); key(BK[5]); up(0); heard(600); CHECK(note_of(4) == -1 && note_of(5) == -1, "and when another track is picked");
    h1_button(H1_BTN_EDIT, 1); heard(60); dn(2); up(2); h1_button(H1_BTN_EDIT, 0); heard(300);
    CHECK(ui_seq_mode() == UISQ_TRACKS, "EDIT + a white key is an accent on SEL and opens nothing");
    start(3); btn(H1_BTN_HOME); btn(H1_BTN_SEL); h1_button(H1_BTN_REC, 1); heard(60); key(BK[4]); CHECK(!strcmp(h1_toast_now(), "T5 CLEARED"), "REC + BK5 on SEL: %s", h1_toast_now());
    key(BK[4]); CHECK(!strcmp(h1_toast_now(), "T5 RESTORED"), "and again: %s", h1_toast_now()); h1_button(H1_BTN_REC, 0); heard(300);
    CHECK(heard(9000) == all, "and T5 plays as before");
    /* CHRM leaves the lights on: the steps, the tracks and the playhead, on the grid and on HOME (Nick: "it kills all lights") */
    { int home, k; uint32_t a[3], b[3], dark = 0, ph = 0;
      for (home = 0; home < 2; home++) {
          h1_init(44118); heard(300); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[1]); btn(H1_BTN_SEQ); if (home) btn(H1_BTN_HOME);
          heard(300); a[0] = h1_key_leds(); a[1] = h1_key_leds_mid(); a[2] = h1_key_leds_hi();
          key(BK[10]); CHECK(st.chromatic, "CHRM is on"); heard(1500);
          b[0] = h1_key_leds(); b[1] = h1_key_leds_mid(); b[2] = h1_key_leds_hi();
          dark = (a[0] | a[1] | a[2]) & ~(b[0] | b[1] | b[2]);
          CHECK(!dark && (b[2] >> BK[10] & 1u), "CHRM on %s: no light goes out (%x)", home ? "HOME" : "the grid", dark);
          btn(H1_BTN_PLAY); for (ph = 0, k = 0; k < 2000; k += 20) { heard(20); ph |= h1_key_leds_hi(); }
          CHECK(ph & (1u << WK[4] | 1u << WK[9]), "and the playhead runs on %s", home ? "HOME" : "the grid");
          btn(H1_BTN_PLAY); heard(1500); h1_key(WK[6], 1); heard(40); CHECK((h1_key_leds_hi() | h1_key_leds()) >> WK[6] & 1u, "a played key lights"); h1_key(WK[6], 0); heard(100);
          key(BK[10]);
      } }
    /* the picked track's steps glow on HOME, SEL, PUMP, MASTER, VERB; BUS lights W1..W8 Chorus track switches */
    { static const int GO[5] = {H1_BTN_HOME, H1_BTN_SEL, H1_BTN_FX, H1_BTN_FX, H1_BTN_FX};
      int k, i2, t2;
      h1_init(44118); heard(300);
      { SeqPat *p = seq_edit_pat(0); for (i2 = 0; i2 < 16; i2++) { seq_step_clear(p, 0, (uint8_t)i2); seq_step_clear(p, 1, (uint8_t)i2); }
        for (i2 = 0; i2 < 2; i2++) { SeqStep *q = seq_step_get_mut(p, (uint8_t)i2, (uint8_t)(i2 ? 9 : 5)); q->flags = SQF_NOTE; q->notes[0] = 60; q->vel = 100; q->len = 1; } seq_commit_pat(0); }
      for (k = 0; k < 5; k++) {
          btn(GO[k]); heard(100);
          for (t2 = 0; t2 < 2; t2++) {
              key(BK[t2]); heard(700);
              CHECK((h1_key_leds_mid() >> WK[t2 ? 9 : 5] & 1u) && !((h1_key_leds() | h1_key_leds_mid() | h1_key_leds_hi()) >> WK[t2 ? 5 : 9] & 1u), "place %d, T%d: its step glows, the other's does not", k, t2 + 1);
          }
      }
      btn(H1_BTN_FX); heard(100);
      CHECK(h1_page() == PG_MFLT && (h1_key_leds() >> WK[5] & 1u) && (h1_key_leds() >> WK[6] & 1u) && (h1_key_leds() >> WK[7] & 1u) && !(h1_key_leds() >> WK[0] & 1u),
            "BUS: enabled Chorus track switches W6..W8 glow bright");
      key(WK[0]); heard(100);
      CHECK((seq_chain_live()->chorus_mask & 1u) && (h1_key_leds() >> WK[0] & 1u), "BUS: W1 toggles T1 Chorus ON");
      key(WK[0]); heard(100);
      btn(H1_BTN_FX); heard(100); CHECK(h1_page() == PG_ECHO, "ECHO: 5th FX pill");
      btn(H1_BTN_FX); heard(100); CHECK((h1_key_leds() >> WK[0] & 1u) && (h1_key_leds() >> WK[1] & 1u), "PUMP: its two switches are brighter"); }
    /* CHRM from SEL, PUMP and MASTER; with it on, HOME's black keys stay notes, with EDIT too (Nick has not decided) */
    for (pg = 0; pg < 3; pg++) {
        start(3); btn(H1_BTN_HOME); btn(pg ? H1_BTN_FX : H1_BTN_SEL); if (pg == 2) btn(H1_BTN_FX);
        key(BK[10]); CHECK(st.chromatic && !strcmp(h1_toast_now(), "CHRM ON"), "page %d: CHRM ON (%s)", pg, h1_toast_now());
        btn(H1_BTN_HOME); CHECK(st.chromatic, "and on HOME it still is"); mute(4); CHECK(!seq_live_pat(3)->trk[4].mute, "a note, no mute");
        key(BK[10]); CHECK(!st.chromatic, "CHRM OFF");
    }
    /* 1-tap REC: stays active across HOME and pages; 2nd REC tap ends it cleanly anywhere */
    {
        start(3); btn(H1_BTN_HOME); btn(H1_BTN_REC);
        CHECK(ui_seq_rec() == 2, "1-tap REC on HOME starts LIVE REC (%d)", ui_seq_rec());
        btn(H1_BTN_ARP); CHECK(ui_seq_rec() == 2, "LIVE REC stays on KEYS/ARP (%d)", ui_seq_rec());
        btn(H1_BTN_REC); CHECK(!ui_seq_rec() && !(h1_button_leds() >> H1_BTN_REC & 1u), "2nd REC tap ends it there (%d)", ui_seq_rec());
        btn(H1_BTN_SEQ); btn(H1_BTN_REC); btn(H1_BTN_HOME); CHECK(ui_seq_rec() == 2, "HOME keeps LIVE REC active (%d)", ui_seq_rec());
        btn(H1_BTN_REC); CHECK(!ui_seq_rec(), "REC on HOME ends it (%d)", ui_seq_rec());
    }
    /* RUMBLE is heard with the 303 playing (it is 3 dB louder since 6c542c2), not only by itself */
    for (i = 0; i < 2; i++) {
        const int pat = i ? 3 : 2;
        const double off = between(pat, 0), on = between(pat, 100);
        CHECK(on - off > 5.0, "pattern %c: RUMBLE adds %.1f dB between the kicks", 'A' + pat, on - off);
    }
    /* a pattern key: it blinks, and comes in at the next bar, not at the end of a pattern of four bars */
    for (i = 0; i < 6; i++) {
        SeqPat *p;
        uint32_t bar = 16u * SQ_PPQ16, tk;
        int n, on = 0, off = 0, shown = -1;
        start(0);
        p = seq_edit_pat(0); p->mlen = 64; seq_commit_pat(0);
        btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); heard(150 + 330 * i);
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
            start(3); btn(H1_BTN_SEQ); key(BK[4]); key(BK[10]); btn(H1_BTN_REC); heard(100);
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
    /* a new song's low end: uniform level 82, PUMP and RUMBLE off; RUMBLE at 100 by itself is 1 to 5 dB over the kick at 100 */
    start(0);
    CHECK(seq_live_pat(0)->trk[0].level == 82 && seq_live_pat(0)->trk[4].level == 82 && !seq_chain_live()->sc[0] && !seq_chain_live()->rumble,
          "kick 82, bass 82, PUMP off, RUMBLE off");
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
        CHECK(db[1] - db[0] > 1.0 && db[1] - db[0] < 5.0, "%s: the kick %.1f dB, RUMBLE 100 by itself %.1f dB", i ? "speaker" : "headphones", db[0], db[1]);
    }
    printf("v08_nick: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
