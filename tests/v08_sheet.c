/* docs/rebuild/TEST_SHEET_V08.html for the drums and the 303, step by step from a cold start, with keys and knobs only:
 * what the sheet tells its reader to do has to do what it says. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
static int pass_n, fail_n;
#define CHECK(c, ...) do { if (c) pass_n++; else { fail_n++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)
static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static uint32_t ms = 100;
static double pk, sq;
static long sn;
static void wait_ms(int t)
{
    static double left;
    int32_t b[64];
    int i;
    pk = sq = 0; sn = 0;
    for (left += t; left > 0; left -= 32.0 / 44.118) {
        static double f;
        h1_render(b, 32);
        for (i = 0; i < 64; i++) { double x = fabs(b[i] / 8388608.0); if (x > pk) pk = x; sq += x * x; sn++; }
        if ((f += 32.0 / 44.118) >= 16) { f -= 16; h1_frame(ms += 16); }
    }
}
static double loud(void) { return sqrt(sq / (sn ? sn : 1)); }
static void btn(int b) { h1_button(b, 1); wait_ms(40); h1_button(b, 0); wait_ms(40); }
static void key(int k) { h1_key(k, 1); wait_ms(60); h1_key(k, 0); wait_ms(40); }
static double hit(int k) { double p; h1_key(k, 1); wait_ms(250); p = pk; h1_key(k, 0); wait_ms(300); return p; }
static void turn(int e, int d) { int i; for (i = 0; i < (d < 0 ? -d : d); i++) { h1_encoder(e, d < 0 ? -1 : 1); wait_ms(16); } }
static void swap(int d) { h1_button(H1_BTN_EDIT, 1); wait_ms(30); turn(H1_ENC_PRESET, d); h1_button(H1_BTN_EDIT, 0); wait_ms(40); }
static const SeqTrack *tr(void) { return &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u]; }
static int is(int inst, const char *nm) { return tr()->inst == inst && !strcmp(h1_algo_name(tr()->inst, tr()->algo), nm); }
/* step through every algorithm of the track, a hit on each, and back to the first */
static void parade(int inst, int n, const char *last)
{
    int i;
    CHECK(tr()->inst == inst && tr()->algo == 0, "parade of %s starts on its first sound", insts[inst]->name);
    for (i = 0; i < n; i++) {
        CHECK(tr()->algo == i && hit(WK[0]) > 0.01, "%s %d %s is heard (%.4f)", insts[inst]->name, i, h1_algo_name(inst, i), pk);
        if (i < n - 1) turn(H1_ENC_ALGO, 1);
    }
    CHECK(is(inst, last), "%s ends on %s, not %s", insts[inst]->name, last, h1_algo_name(tr()->inst, tr()->algo));
    turn(H1_ENC_ALGO, 1 - n);
    CHECK(tr()->algo == 0, "and back");
}
static void pattern(int w) { btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); CHECK(ui_seq_mode() == UISQ_CHAIN, "SEQ twice is PATTERNS"); key(WK[w]); CHECK(ui_seq_pat() == w, "W%d picks pattern %c", w + 1, 'A' + w); }

int main(void)
{
    int i;
    double a, b;
    h1_init(44100); wait_ms(500);
    /* 1 warm-up */
    for (i = 0; i < 5; i++) btn(H1_BTN_GLO);
    CHECK(ui_page() == PG_RESET, "GLO five times is RST");
    btn(H1_BTN_HOME); key(BK[0]); CHECK(is(MACH_KICK, "909") && hit(WK[0]) > 0.05, "BK1, W1: the 909 kick");
    pattern(1); btn(H1_BTN_PLAY); wait_ms(4000); CHECK(loud() > 0.02, "pattern B plays (%.3f)", loud());
    key(WK[2]); wait_ms(4000); CHECK(seq_cur_pat() == 2 && loud() > 0.02, "W3 while playing: pattern C (%.3f)", loud());
    btn(H1_BTN_PLAY); pattern(0); btn(H1_BTN_HOME); wait_ms(3000); CHECK(pk < 1e-3, "PLAY stops, all quiet (%.5f)", pk);
    /* 2 kicks */
    key(BK[0]); parade(MACH_KICK, 8, "606");
    a = tr()->strip.src[0]; turn(H1_ENC_K1, 10); CHECK(tr()->strip.src[0] > a, "K1 is TUNE");
    turn(H1_ENC_ALGO, 1); turn(H1_ENC_ALGO, -1); CHECK(tr()->strip.src[0] == a, "a kick comes back on its own settings");
    /* 3 claps and snares */
    key(BK[1]); parade(MACH_CLAP, 7, "DIGI RIM");
    swap(-1); parade(MACH_SNARE, 9, "SIMMONS");
    /* 4 hats and cymbals */
    key(BK[2]); parade(MACH_HATS, 12, "MODELLED");
    key(BK[3]); CHECK(is(MACH_HATS, "909 OPEN"), "BK4 is the open hat");
    h1_key(WK[0], 1); wait_ms(30); h1_key(WK[0], 0); wait_ms(60);
    key(BK[2]); h1_key(WK[0], 1); wait_ms(30); h1_key(WK[0], 0); wait_ms(20);
    { int v, open = 0; wait_ms(120); for (v = 0; v < NVOICE; v++) open += voices[v].stage && (voices[v].trk & 7u) == 3u; CHECK(!open, "the closed hat cuts the open one"); }
    key(BK[6]); swap(-6); parade(MACH_CYMBAL, 10, "SIZZLE");
    /* 5 toms and percussion, on T7 */
    swap(1); parade(MACH_TOM, 8, "SIMMONS");
    swap(1); parade(MACH_PERC, 13, "NOISE ZAP");
    turn(H1_ENC_ALGO, 3); CHECK(is(MACH_PERC, "BONGOS"), "three clicks is BONGOS"); turn(H1_ENC_ALGO, -3);
    /* 6 drive */
    key(BK[0]); btn(H1_BTN_ENV); btn(H1_BTN_ENV);
    CHECK(ui_page() == PG_ENV, "ENV twice is AMP");
    turn(H1_ENC_K4, 100); CHECK(tr()->strip.amp[3] == 100, "K4 is DRIVE (%d)", tr()->strip.amp[3]);
    for (i = 0; i < 7; i++) { CHECK(tr()->strip.amp[2] == i && hit(WK[0]) > 0.03, "TYPE %d is heard (%d, %.3f)", i, tr()->strip.amp[2], pk); if (i < 6) turn(H1_ENC_K3, 1); }
    btn(H1_BTN_HOME); swap(0); turn(H1_ENC_ALGO, 1); turn(H1_ENC_ALGO, -1); CHECK(tr()->strip.amp[3] == 0, "ALGORITHM away and back: clean again");
    /* 7 the 303 (INIT 1 starts T5 on MOOG BASS, scroll back to 303 SAW RAT) */
    key(BK[4]); CHECK(is(MACH_BASS, "MOOG BASS") && hit(WK[0]) > 0.02, "BK5 is MOOG BASS");
    turn(H1_ENC_ALGO, -21);
    CHECK(is(MACH_BASS, "303 SAW RAT") && hit(WK[0]) > 0.02, "BK5 scrolled to 303 SAW RAT");
    h1_key(WK[0], 1); wait_ms(200); a = loud(); turn(H1_ENC_K1, 40); wait_ms(100); CHECK(tr()->strip.src[0] > 70, "K1 is CUTOFF"); h1_key(WK[0], 0); turn(H1_ENC_K1, -40);
    h1_button(H1_BTN_EDIT, 1); wait_ms(40); a = hit(WK[0]); h1_button(H1_BTN_EDIT, 0); wait_ms(100); b = hit(WK[0]);
    CHECK(a > b && ui_seq_mode() == UISQ_NONE, "EDIT held: an accent (%.3f against %.3f), and stays on HOME", a, b);
    h1_key(WK[0], 1); wait_ms(200); h1_key(WK[4], 1); wait_ms(200);
    { int v, n = 0; for (v = 0; v < NVOICE; v++) n += voices[v].stage && voices[v].stage != 4; CHECK(n == 1, "two keys held: one voice, sliding (%d)", n); }
    h1_key(WK[0], 0); h1_key(WK[4], 0); wait_ms(400);
    for (i = 0; i < 6; i++) { CHECK(tr()->algo == i && hit(WK[0]) > 0.02, "303 %d is heard (%.3f)", i, pk); if (i < 5) turn(H1_ENC_ALGO, 1); }
    turn(H1_ENC_ALGO, -5); btn(H1_BTN_ENV); btn(H1_BTN_ENV);
    a = tr()->strip.amp[3]; turn(H1_ENC_K4, -100); CHECK(tr()->strip.amp[3] == 0 && a == 87, "AMP K4 is his DRIVE"); turn(H1_ENC_K4, 87);
    /* 8 stress: pattern D, everything up */
    pattern(3); btn(H1_BTN_PLAY); wait_ms(4000); CHECK(loud() > 0.03 && pk < 1.0, "pattern D plays (%.3f, peak %.2f)", loud(), pk);
    h1_button(H1_BTN_GLO, 1); wait_ms(60); btn(H1_BTN_EDIT); h1_button(H1_BTN_GLO, 0); wait_ms(60);
    btn(H1_BTN_HOME); btn(H1_BTN_FX); key(WK[0]); btn(H1_BTN_FX); turn(H1_ENC_K1, 60); key(WK[0]); wait_ms(4000); CHECK(pk <= 0.9001, "with PUMP, GLUE and RUMBLE up the limiter holds (%.3f)", pk);
    btn(H1_BTN_HOME); key(BK[4]); for (i = 0; i < 40; i++) turn(H1_ENC_K1, i & 1 ? -30 : 30); CHECK(seq_playing(), "still plays");
    btn(H1_BTN_HOME); btn(H1_BTN_FX); key(WK[0]); btn(H1_BTN_FX); turn(H1_ENC_K1, -100); key(WK[0]); btn(H1_BTN_PLAY); btn(H1_BTN_HOME); wait_ms(6000); wait_ms(6000); wait_ms(500);
    CHECK(pk < 2e-3, "stopped and quiet (%.5f)", pk);
    /* 9 the safety sheet: from switch-on */
    h1_init(44118); wait_ms(500);
    for (i = 0; i < 5; i++) btn(H1_BTN_GLO);
    CHECK(ui_page() == PG_RESET && opt[OPT_MAXVOL] == 3, "RST says MAX VOL 70%%");
    btn(H1_BTN_HOME); h1_button(H1_BTN_GLO, 1); wait_ms(60); { int was = ui_perf_on(); btn(H1_BTN_EDIT); CHECK(ui_perf_on() != was && strncmp(h1_toast_now(), "PERF", 4), "GLO + EDIT turns PERF, no toast (%s)", h1_toast_now()); } h1_button(H1_BTN_GLO, 0); wait_ms(60);
    for (i = 0; i < 8; i++) { key(BK[i]); CHECK(hit(WK[0]) > 0.005, "BK%d, W1 is heard (%.4f)", i + 1, pk); }
    CHECK(is(MACH_JUNO, "B24 BRIGHT PLUCK"), "BK8 is the JUNO");
    for (i = 0; i < 4; i++) h1_key(WK[2 * i], 1);
    wait_ms(500); { int v, n = 0; for (v = 0; v < NVOICE; v++) n += voices[v].stage && voices[v].stage != 4 && PART_INST(voices[v].part) == MACH_JUNO; CHECK(n == 4, "four notes (%d)", n); }
    for (i = 0; i < 4; i++) h1_key(WK[2 * i], 0);
    turn(H1_ENC_K4, -2); CHECK(tr()->strip.src[3] == 0, "CHORUS OFF"); turn(H1_ENC_K4, 1); CHECK(tr()->strip.src[3] == 50, "I"); turn(H1_ENC_K4, 1); CHECK(tr()->strip.src[3] == 100, "II");
    key(BK[6]); h1_button(H1_BTN_EDIT, 1); wait_ms(30); turn(H1_ENC_PRESET, 10); CHECK(strcmp(h1_toast_now(), "JUNO IS ON T8") != 0 && tr()->inst == MACH_FM, "to the end of the list cleanly: %s", h1_toast_now()); turn(H1_ENC_PRESET, -20); CHECK(tr()->inst == MACH_DT_SMP, "and back to its start"); h1_button(H1_BTN_EDIT, 0); wait_ms(40);
    key(BK[2]); turn(H1_ENC_K4, 60); CHECK(tr()->strip.amp[3] >= 60 && hit(WK[0]) > 0.01, "the hat's K4 is DRIVE (%d)", tr()->strip.amp[3]);
    for (i = 1; i < 4; i++) { pattern(i); btn(H1_BTN_PLAY); wait_ms(4000); CHECK(seq_playing() && loud() > 0.02 && pk < 0.9, "demo %c (%.3f, peak %.2f)", 'A' + i, loud(), pk); btn(H1_BTN_PLAY); CHECK(!seq_playing(), "one press stops it"); }
    /* the pattern page: the black keys are lit, and one goes to its track's HOME; on HOME they are lit and work, playing */
    pattern(3); btn(H1_BTN_PLAY); wait_ms(1500);
    { uint32_t all = 0; for (i = 0; i < 8; i++) all |= 1u << BK[i];
      CHECK((h1_key_leds_hi() >> BK[st.active_trk] & 1u) && ((h1_key_leds() | h1_key_leds_hi() | h1_key_leds_mid()) & all) == all, "pattern page: BK1..BK8 lit (%x)", h1_key_leds());
      key(BK[0]); CHECK(st.active_trk == 0 && !ui_seq_active() && seq_playing(), "BK1 there: the kick's HOME");
      pattern(3); btn(H1_BTN_HOME); CHECK(!ui_seq_active() && ((h1_key_leds() | h1_key_leds_hi() | h1_key_leds_mid()) & all) == all, "HOME: lit");
      for (i = 0; i < 8; i++) { key(BK[i]); CHECK(st.active_trk == i && (h1_key_leds_hi() >> BK[i] & 1u), "BK%d while D plays", i + 1); }
      btn(H1_BTN_PLAY); }
    printf("v08_sheet: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n != 0;
}
