/* V08 recovery, flash 1: what was broken on the unit, checked the way it was found, with keys and knobs.
 * Drum-only effects, PUMP timing, silent track switching, key lights, the LOCKS banner, sampler loops. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) pass_n++; \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } \
} while (0)

static const uint8_t WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11]   = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
#define NB 6000
static int32_t pcm[NB * 32 * 2];
static uint32_t ms = 100;
static double fsamp;

/* n blocks of 32; a UI frame every 16 ms of audio */
static void run(int from, int n)
{
    int b;
    for (b = 0; b < n; b++) {
        h1_render(&pcm[(from + b) * 64], 32);
        fsamp += 32.0 / 44.11765;
        if (fsamp >= 16.0) { fsamp -= 16.0; ms += 16; h1_frame(ms); }
    }
}
static void wait_ms(int t) { while (t > 0) { int n = t * 44118 / 32000 + 1; if (n > NB) n = NB; run(0, n); t -= n * 32000 / 44118 + 1; } }
static void btn(int b) { h1_button(b, 1); wait_ms(32); h1_button(b, 0); wait_ms(32); }
static void key(int k) { h1_key(k, 1); wait_ms(32); h1_key(k, 0); wait_ms(32); }
static double rms(int from, int n)
{
    double e = 0;
    int i;
    for (i = from * 32; i < (from + n) * 32; i++) e += (double)pcm[i * 2] * pcm[i * 2] + (double)pcm[i * 2 + 1] * pcm[i * 2 + 1];
    return sqrt(e / (n * 64.0)) / 8388608.0;
}
static void fresh(void)
{
    SeqPat *ep;
    int t;
    h1_init(44100);
    ms += 100;
    ep = seq_edit_pat(0);
    for (t = 0; t < SQ_NTRK; t++) { int s; for (s = 0; s < 16; s++) seq_step_clear(ep, (uint8_t)t, (uint8_t)s); }
    seq_commit_pat(0);
    wait_ms(64);
}
static void step_on(int t, int s)
{
    SeqPat *ep = seq_edit_pat(0);
    SeqStep *st_ = seq_step_get_mut(ep, (uint8_t)t, (uint8_t)s);
    memset(st_, 0, sizeof *st_);
    st_->flags = SQF_NOTE; st_->notes[0] = 61; st_->vel = 127; st_->len = 1; st_->ratchet = 1;
    st_->cond = SQC_ALWAYS; st_->lock_idx = SQ_LOCK_NONE;
    seq_commit_pat(0);
}
static void pump(int amt, int trig, int len, int shape)
{
    SeqChain *ch = seq_chain_work();
    ch->sc[0] = (uint8_t)amt; ch->sc[1] = (uint8_t)trig; ch->sc[2] = (uint8_t)len; ch->sc[3] = (uint8_t)shape;
    seq_chain_commit();
}
/* the master FX page, by its own knobs: TONE ECHO SPACE TIME */
static void fx(int echo, int space)
{
    uint8_t m[5];
    btn(H1_BTN_HOME); btn(H1_BTN_FX);
    CHECK(ui_page() == PG_FX, "FX opens the FX page");
    h1_encoder(H1_ENC_K2, -100); h1_encoder(H1_ENC_K2, -100);
    h1_encoder(H1_ENC_K3, -100); h1_encoder(H1_ENC_K3, -100);
    if (echo)  { h1_encoder(H1_ENC_K2, 100); h1_encoder(H1_ENC_K2, 100); }
    if (space) { h1_encoder(H1_ENC_K3, 100); h1_encoder(H1_ENC_K3, 100); }
    wait_ms(400);
    eng_master_get(m); (void)m;
    btn(H1_BTN_HOME);
}
/* tail level 350..900 ms after one hit on track t, as heard at the output */
static double tail(int t)
{
    key(BK[t]);
    wait_ms(2500);
    h1_key(WKEY[4], 1); run(0, 40); h1_key(WKEY[4], 0);
    run(40, 1300);
    return rms(480, 760);
}

/* ---- The test sheet (docs/rebuild/TEST_SHEET_V08.html), step by step from a cold start, keys and knobs only ---- */
static int gr_dips(int blocks, float *lo)
{
    int b, dips = 0, low = 0;
    *lo = 1.0f;
    for (b = 0; b < blocks; b++) {
        float g;
        run(b % NB, 1);
        g = eng_sc_gr();
        if (g < *lo) *lo = g;
        if (!low && g < 0.6f) { low = 1; dips++; }
        else if (low && g > 0.85f) low = 0;
    }
    return dips;
}
static double level_now(int t_ms) { int n = t_ms * 44118 / 32000; if (n > NB) n = NB; run(0, n); return rms(0, n); }
static void sheet(void)
{
    const SeqPat *pat;
    double a, b_, e;
    float lo;
    int i, d;
    h1_init(44100); ms += 100; wait_ms(500);
    /* 1A build number */
    for (i = 0; i < 5; i++) btn(H1_BTN_GLO);
    CHECK(ui_page() == PG_RESET, "sheet 1A: GLO five times is RST");
    btn(H1_BTN_HOME);
    CHECK(ui_page() == PG_HOME && st.active_trk == 0, "sheet 1A: HOME, T1");
    /* 1B kick on W1 */
    h1_key(WKEY[0], 1); a = level_now(200);
    CHECK(a > 0.005 && (h1_key_leds() & 1u << WKEY[0]) && !(h1_key_leds() & 1u << WKEY[4]), "sheet 1B: W1 plays the kick, W1 lights, W5 does not");
    h1_key(WKEY[0], 0); wait_ms(1500);
    /* 1C silent tracks, original names */
    for (i = 1; i < 4; i++) {
        h1_key(BK[i], 1); a = level_now(150); h1_key(BK[i], 0); wait_ms(50);
        CHECK(a < 1e-4 && st.active_trk == i, "sheet 1C: BK%d is silent (%.6f)", i + 1, a);
    }
    pat = seq_live_pat(0);
    CHECK(!strcmp(h1_algo_name(pat->trk[0].inst, pat->trk[0].algo), "909") &&
          !strcmp(h1_algo_name(pat->trk[1].inst, pat->trk[1].algo), "909") &&
          !strcmp(h1_algo_name(pat->trk[2].inst, pat->trk[2].algo), "909 CLOSED"), "sheet 1C: names %s, %s, %s",
          h1_algo_name(pat->trk[0].inst, pat->trk[0].algo), h1_algo_name(pat->trk[1].inst, pat->trk[1].algo), h1_algo_name(pat->trk[2].inst, pat->trk[2].algo));
    /* 1D all eight sounds of the three drum tracks, and back to the first */
    for (i = 0; i < 3; i++) {
        int k, nk = imin(8, NALGOS(seq_live_pat(0)->trk[i].inst));
        key(BK[i]);
        for (k = 0; k < nk; k++) {
            CHECK(seq_live_pat(0)->trk[i].algo == k, "sheet 1D: T%d sound %d (%d)", i + 1, k, seq_live_pat(0)->trk[i].algo);
            h1_key(WKEY[0], 1); a = level_now(200); h1_key(WKEY[0], 0); wait_ms(1200);
            CHECK(a > 0.0005, "sheet 1D: T%d sound %d is heard (%.5f)", i + 1, k, a);
            if (k < nk - 1) { h1_encoder(H1_ENC_ALGO, 1); wait_ms(50); }
        }
        for (k = 0; k < nk - 1; k++) { h1_encoder(H1_ENC_ALGO, -1); wait_ms(50); }
        CHECK(seq_live_pat(0)->trk[i].algo == 0, "sheet 1D: T%d back on the first sound", i + 1);
    }
    key(BK[0]);
    /* 2A a beat, without REC */
    btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID, "sheet 2A: SEQ is the grid");
    pat = seq_live_pat(0);
    d = 0;
    for (i = 0; i < 16; i++) d += seq_step_get(pat, 0, (uint8_t)i) && (seq_step_get(pat, 0, (uint8_t)i)->flags & SQF_NOTE);
    printf("  sheet: pattern A starts with %d kicks\n", d);
    key(BK[0]); for (i = 0; i < 16; i += 4) key(WKEY[i]);
    key(BK[1]); key(WKEY[4]); key(WKEY[12]);
    key(BK[2]); for (i = 2; i < 16; i += 4) key(WKEY[i]);
    pat = seq_live_pat(0);
    for (i = 0, d = 0; i < 16; i++) {
        const SeqStep *k = seq_step_get(pat, 0, (uint8_t)i), *sn = seq_step_get(pat, 1, (uint8_t)i), *h = seq_step_get(pat, 2, (uint8_t)i);
        d += (k && (k->flags & SQF_NOTE)) == ((i & 3) == 0);
        d += (sn && (sn->flags & SQF_NOTE)) == (i == 4 || i == 12);
        d += (h && (h->flags & SQF_NOTE)) == ((i & 3) == 2);
    }
    CHECK(d == 48, "sheet 2A: the beat is what was tapped (%d of 48)", d);
    {   /* 2B a tapped step goes on and off with no banner; a held one shows it */
        static uint8_t was[H1_W * 18];
        const uint8_t *bar = h1_framebuffer() + H1_W * 24;
        wait_ms(1500); memcpy(was, bar, sizeof was);
        key(WKEY[1]); wait_ms(60);
        CHECK(!memcmp(was, bar, sizeof was) && seq_step_get(seq_live_pat(0), 2, 1), "sheet 2B: a tap sets the step, no LOCKS");
        key(WKEY[1]); wait_ms(60);
        CHECK(!memcmp(was, bar, sizeof was), "sheet 2B: off again, no LOCKS");
        h1_key(WKEY[3], 1); wait_ms(900);
        CHECK(memcmp(was, bar, sizeof was) != 0, "sheet 2B: held, LOCKS shows");
        h1_key(WKEY[3], 0); wait_ms(300);
        CHECK(!memcmp(was, bar, sizeof was), "sheet 2B: let go, it is gone");
        { const SeqStep *x = seq_step_get(seq_live_pat(0), 2, 3); printf("  sheet: a held empty step ends up %s\n", x && (x->flags & SQF_NOTE) ? "ON" : "off"); }
    }
    btn(H1_BTN_PLAY); wait_ms(100);
    CHECK(level_now(2000) > 0.004, "sheet 2C: the beat plays");
    for (i = 0; i < 8; i++) { key(BK[i]); CHECK(st.active_trk == i && ui_seq_mode() == UISQ_GRID, "sheet 2C: BK%d while playing", i + 1); }
    for (i = 3; i < 8; i++) { int k, on = 0; for (k = 0; k < 16; k++) { const SeqStep *x = seq_step_get(seq_live_pat(0), i, (uint8_t)k); on += x && (x->flags & SQF_NOTE); } CHECK(on == 0, "sheet 2C: nothing recorded on T%d (%d)", i + 1, on); }
    /* 2 effects on the beat alone: stop, and listen to what is left */
    btn(H1_BTN_HOME); btn(H1_BTN_FX);
    CHECK(ui_page() == PG_FX, "sheet 3A: FX page");
    a = level_now(4000);
    h1_encoder(H1_ENC_K2, 100); h1_encoder(H1_ENC_K2, 100); wait_ms(2000); e = level_now(4000);
    btn(H1_BTN_PLAY); wait_ms(700); b_ = level_now(500);
    CHECK(b_ > 5e-4, "sheet 3A: ECHO rings on after stop (%.5f)", b_);
    h1_encoder(H1_ENC_K2, -100); h1_encoder(H1_ENC_K2, -100); wait_ms(3000);
    btn(H1_BTN_PLAY);
    h1_encoder(H1_ENC_K3, 100); h1_encoder(H1_ENC_K3, 100); wait_ms(3000);
    btn(H1_BTN_PLAY); wait_ms(700); b_ = level_now(500);
    CHECK(b_ > 5e-4, "sheet 3B: SPACE rings on after stop (%.5f)", b_);
    h1_encoder(H1_ENC_K3, -100); h1_encoder(H1_ENC_K3, -100); wait_ms(3000);
    (void)e; (void)a;
    /* 3 PUMP with a held chord */
    btn(H1_BTN_HOME); btn(H1_BTN_GLO); btn(H1_BTN_GLO);
    CHECK(ui_page() == PG_PLAY, "sheet 3A: GLO twice is PLAY");
    h1_encoder(H1_ENC_K2, 1); wait_ms(50);
    CHECK(st.keys[3] == 1, "sheet 3A: HOLD ON");
    { SeqPat *ep = seq_edit_pat(0); seq_track_set_inst(ep, 5, MACH_JUNO, 0); seq_commit_pat(0); }
    btn(H1_BTN_HOME); key(BK[5]); key(WKEY[4]);
    wait_ms(1500);
    CHECK(level_now(1000) > 0.002, "sheet 3A: the note keeps sounding on T6");
    btn(H1_BTN_PLAY);
    btn(H1_BTN_FX); btn(H1_BTN_FX);
    CHECK(ui_seq_mode() == UISQ_SIDE, "sheet 3B: FX twice is PUMP");
    key(WKEY[0]);
    CHECK(seq_chain_live()->sc[0] == 80u, "sheet 3B: W1 is PUMP ON, 80%%");
    wait_ms(300);
    d = gr_dips(5514, &lo); CHECK(d >= 7 && d <= 9, "sheet 3B: 1/4 pumps every beat (%d in 4 s)", d);
    key(WKEY[1]); wait_ms(300); d = gr_dips(5514, &lo); CHECK(d >= 15 && d <= 17, "sheet 3C: 1/8 (%d)", d);
    key(WKEY[1]); wait_ms(300); d = gr_dips(5514, &lo); CHECK(d >= 3 && d <= 5, "sheet 3C: 1/2 (%d)", d);
    key(WKEY[1]); wait_ms(300); d = gr_dips(5514, &lo); CHECK(d >= 7 && d <= 9, "sheet 3C: KICK (%d)", d);
    i = seq_chain_live()->sc[2]; h1_encoder(H1_ENC_K3, -20); wait_ms(50);
    CHECK(seq_chain_live()->sc[2] < i, "sheet 4D: LENGTH");
    i = seq_chain_live()->sc[3]; h1_encoder(H1_ENC_K4, 1); wait_ms(50);
    CHECK(seq_chain_live()->sc[3] != i, "sheet 4D: SHAPE");
    key(BK[0]);
    CHECK(st.active_trk == 0 && ui_seq_mode() == UISQ_SIDE, "sheet 3D: BK1 picks T1, still on PUMP");
    for (i = 0; i < 40; i++) h1_encoder(H1_ENC_SELECT, -3);
    wait_ms(100);
    CHECK(seq_live_pat(0)->trk[0].level == 0, "sheet 3D: SELECT takes T1 to 0 (%d)", seq_live_pat(0)->trk[0].level);
    d = gr_dips(5514, &lo); CHECK(d >= 7 && d <= 9 && level_now(1000) > 0.001, "sheet 3D: a silent kick still pumps the held note (%d)", d);
    for (i = 0; i < 27; i++) h1_encoder(H1_ENC_SELECT, 3);
    key(WKEY[0]); CHECK(seq_chain_live()->sc[0] == 0, "sheet 3E: PUMP OFF");
    btn(H1_BTN_FX); CHECK(ui_seq_mode() == UISQ_MASTER, "sheet 3E: FX once more is MASTER");
    key(WKEY[0]); CHECK(seq_chain_live()->rumble > 0, "sheet 3E: W1 is RUMBLE ON");
    key(WKEY[0]); CHECK(seq_chain_live()->rumble == 0, "sheet 3E: and OFF");
    btn(H1_BTN_PLAY);
    btn(H1_BTN_HOME); btn(H1_BTN_GLO); btn(H1_BTN_GLO); h1_encoder(H1_ENC_K2, -1); btn(H1_BTN_HOME); wait_ms(3000);
    CHECK(level_now(500) < 2e-4, "sheet 3E: HOLD OFF ends the note");
    /* 4 CHRM, sampler */
    key(BK[5]); btn(H1_BTN_ARP); btn(H1_BTN_ARP);
    CHECK(ui_page() == PG_KEYS, "sheet 4A: ARP twice is KEYS");
    h1_encoder(H1_ENC_ALGO, 1); wait_ms(50); btn(H1_BTN_HOME);
    CHECK(st.chromatic == 1, "sheet 4A: CHRM ON");
    h1_key(BK[0], 1); a = level_now(200); h1_key(BK[0], 0); wait_ms(1500);
    CHECK(a > 0.001 && st.active_trk == 5, "sheet 4A: BK1 plays a note on T6");
    btn(H1_BTN_ARP); btn(H1_BTN_ARP); h1_encoder(H1_ENC_ALGO, -1); btn(H1_BTN_HOME);
    { SeqPat *ep = seq_edit_pat(0); seq_track_set_inst(ep, 3, MACH_DT_SMP, 2); seq_commit_pat(0); }
    key(BK[3]); CHECK(st.chromatic == 0 && st.active_trk == 3, "sheet 4B: CHRM OFF, BK4 picks T4");
    key(BK[10]); CHECK(st.chromatic == 1 && st.active_trk == 3, "sheet 4B: BK11 turns CHRM on, the track stays");
    key(BK[10]); CHECK(st.chromatic == 0 && st.active_trk == 3, "sheet 4B: and off");
    h1_encoder(H1_ENC_K3, 100); wait_ms(50);
    CHECK(seq_live_pat(0)->trk[3].strip.src[2] == 100, "sheet 4C: K3 right is LOOP (%d)", seq_live_pat(0)->trk[3].strip.src[2]);
    h1_key(WKEY[0], 1); wait_ms(2500);
    CHECK(level_now(500) > 5e-4, "sheet 4C: held, it loops");
    h1_key(WKEY[0], 0); wait_ms(1500);
    i = seq_live_pat(0)->trk[3].algo; h1_encoder(H1_ENC_ALGO, 1); wait_ms(50);
    CHECK(seq_live_pat(0)->trk[3].algo != i && st.active_trk == 3, "sheet 6A: ALGORITHM picks another sample");
    for (i = 0; i < 4; i++) {
        h1_encoder(H1_ENC_K4, 25); wait_ms(50);
        h1_key(WKEY[0], 1); a = level_now(200); h1_key(WKEY[0], 0); wait_ms(1000);
        CHECK(a > 5e-4, "sheet 6B: BIT step %d is heard (%.5f)", i, a);
    }
    CHECK(seq_live_pat(0)->trk[3].strip.src[3] == 100, "sheet 6B: K4 right is BIT 100 (%d)", seq_live_pat(0)->trk[3].strip.src[3]);
}

int main(void)
{
    int t, p, i, b;
    sheet();

    /* 1. Effects on drums alone, PUMP off and PUMP on, every drum track */
    for (p = 0; p < 2; p++) {
        double dry[4], echo[4], space[4];
        fresh();
        { SeqPat *ep = seq_edit_pat(0);
          for (t = 0; t < 4; t++) { ep->trk[t].strip.src[3] = t == 2 ? 38 : 20; ep->trk[t].rev_send = 0; ep->trk[t].del_send = 0; ep->trk[t].strip.amp[1] = 20; }
          seq_commit_pat(0); }
        if (p) pump(70, PUMP_KICK, 40, 1);
        fx(0, 0);   for (t = 0; t < 4; t++) dry[t]   = tail(t);
        fx(1, 0);   for (t = 0; t < 4; t++) echo[t]  = tail(t);
        fx(0, 1);   for (t = 0; t < 4; t++) space[t] = tail(t);
        for (t = 0; t < 4; t++) {
            printf("  pump %d T%d tail: dry %.6f echo %.6f space %.6f\n", p, t + 1, dry[t], echo[t], space[t]);
            CHECK(echo[t]  > dry[t] * 3.0 + 2e-4, "ECHO is heard on drum track %d (pump %d)", t + 1, p);
            CHECK(space[t] > dry[t] * 3.0 + (t == 2 ? 1e-5 : 2e-4),  /* SPACE is dark: a hat leaves little */
                  "SPACE is heard on drum track %d (pump %d)", t + 1, p);
        }
    }

    /* 2. PUMP: how often it dips, against the trigger, and drums are never ducked */
    for (p = 0; p < 4; p++) {
        static const int WANT[4] = {8, 16, 4, 3};    /* dips in 4 s at 120 BPM; T1 has 1.5 hits a bar here */
        int dips = 0, low = 0;
        float lo = 1.0f;
        fresh();
        { SeqPat *ep = seq_edit_pat(0); ep->trk[0].level = 0; seq_commit_pat(0); }   /* silent kick still triggers */
        step_on(0, 0);
        step_on(0, 6);
        pump(90, p, 40, 1);
        btn(H1_BTN_PLAY);
        wait_ms(50);
        for (b = 0; b < 5514; b++) {
            float g;
            run(0, 1);
            g = eng_sc_gr();
            if (g < lo) lo = g;
            if (!low && g < 0.5f) { low = 1; dips++; }
            else if (low && g > 0.8f) low = 0;
        }
        btn(H1_BTN_PLAY);
        printf("  PUMP trig %d: %d dips in 4 s, deepest %.2f\n", p, dips, lo);
        CHECK(p == 3 ? (dips == 3 || dips == 4) : abs(dips - WANT[p]) <= 1, "PUMP trigger %d dips %d times", p, dips);
        CHECK(lo < 0.25f, "PUMP trigger %d is deep (%.2f)", p, lo);
    }
    {
        double a[2], s[2];
        for (p = 0; p < 2; p++) {
            fresh();
            fx(0, 0);
            pump(p ? 100 : 0, PUMP_EIGHTH, 100, 3);
            btn(H1_BTN_PLAY);
            wait_ms(300);
            eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127);
            run(0, 300);
            a[p] = rms(0, 300);
            eng_post(EV_PANIC, 0); wait_ms(500);
            eng_post_sq(1, PART(MACH_JUNO, 0), 5, 60, 110);
            run(0, 1400);
            s[p] = rms(200, 1200);
            btn(H1_BTN_PLAY);
        }
        printf("  drums %.4f -> %.4f, synth %.4f -> %.4f with PUMP 100\n", a[0], a[1], s[0], s[1]);
        CHECK(fabs(a[1] / a[0] - 1.0) < 0.05, "PUMP leaves the kick alone");
        CHECK(s[1] < s[0] * 0.6, "PUMP ducks the synth");
    }

    /* 3. BK1..BK8 pick tracks on every screen, playing or not, and make no sound */
    for (p = 0; p < 2; p++) {
        static const int PAGES[10][3] = {
            {H1_BTN_HOME, 1, UISQ_NONE}, {H1_BTN_FX, 1, UISQ_NONE}, {H1_BTN_FX, 2, UISQ_SIDE}, {H1_BTN_FX, 3, UISQ_MASTER},
            {H1_BTN_ENV, 1, UISQ_NONE}, {H1_BTN_LFO, 1, UISQ_NONE}, {H1_BTN_SEQ, 1, UISQ_GRID}, {H1_BTN_SEQ, 2, UISQ_EUCLID},
            {H1_BTN_SEQ, 3, UISQ_CHAIN}, {H1_BTN_ARP, 1, UISQ_NONE}};
        for (i = 0; i < 10; i++) {
            fresh();
            if (p) btn(H1_BTN_PLAY);
            for (b = 0; b < PAGES[i][1]; b++) btn(PAGES[i][0]);
            CHECK(ui_seq_mode() == PAGES[i][2], "page %d opens (mode %d)", i, ui_seq_mode());
            for (t = 7; t >= 0; t--) {
                double loud;
                int again;
                for (again = 0; again < 2; again++) {      /* a quick double tap is silent too */
                    h1_key(BK[t], 1); run(0, 30); h1_key(BK[t], 0); run(30, 30);
                    loud = rms(0, 60);
                    CHECK(st.active_trk == t && ui_seq_trk() == t, "page %d BK%d picks track %d", i, t + 1, t + 1);
                    CHECK(loud < 1e-4, "page %d BK%d is silent, playing %d (%.5f)", i, t + 1, p, loud);
                }
            }
            CHECK(ui_seq_mode() == PAGES[i][2], "page %d still open after picking tracks", i);
        }
    }

    /* 4. The key under the finger is the one that lights, on drums, synths and with a scale */
    fresh();
    for (t = 0; t < 8; t++) {
        key(BK[t]);
        for (i = 0; i < 16; i += 5) {
            uint32_t was = h1_key_leds() | h1_key_leds_hi(), m, want = 1u << WKEY[i];
            h1_key(WKEY[i], 1); wait_ms(40);
            m = h1_key_leds() | h1_key_leds_hi();
            h1_key(WKEY[i], 0); wait_ms(40);
            CHECK((m & want) != 0u, "T%d W%d lights", t + 1, i + 1);
            m &= ~was & ~want;
            for (b = 0; b < 8; b++) m &= ~(1u << BK[b]);
            CHECK(m == 0u, "T%d W%d lights nothing else (%x)", t + 1, i + 1, m);
        }
    }
    st.keys[1] = 3;                                  /* PENTA: the strip moves the notes */
    key(BK[5]);
    h1_key(WKEY[6], 1); wait_ms(40);
    { uint32_t m = h1_key_leds(); for (b = 0; b < 8; b++) m &= ~(1u << BK[b]);
      CHECK(m == 1u << WKEY[6], "with a scale only the held key lights (%x)", m); }
    h1_key(WKEY[6], 0);

    /* 5. The LOCKS banner: never on a tap, there after a hold or as soon as a knob is turned */
    fresh();
    btn(H1_BTN_SEQ);
    {
        static uint8_t idle[H1_W * 45], now_[H1_W * 45];
        const uint8_t *fb = h1_framebuffer();
        int diff;
#define TOPBAR(d) memcpy(d, fb + H1_W * 24, sizeof d)
#define DIFF() (TOPBAR(now_), diff = memcmp(idle, now_, H1_W * 18) != 0, diff)
        wait_ms(1500);
        TOPBAR(idle);
        h1_key(WKEY[2], 1); wait_ms(120);
        CHECK(!DIFF(), "a tap on a step shows no LOCKS banner");
        wait_ms(400);
        CHECK(DIFF(), "holding the step shows it");
        h1_key(WKEY[2], 0); wait_ms(200);
        CHECK(!DIFF(), "and it goes when the step is let go");
        h1_key(WKEY[4], 1); wait_ms(48);
        h1_encoder(H1_ENC_K1, 3); wait_ms(48);
        CHECK(DIFF(), "a knob turned on a held step shows it at once");
        h1_key(WKEY[4], 0); wait_ms(64);
    }

    /* 6. RUMBLE is made from T1 whatever the pump does */
    for (p = 0; p < 2; p++) {
        double e[2];
        for (i = 0; i < 2; i++) {
            fresh();
            fx(0, 0);
            { SeqPat *ep = seq_edit_pat(0); ep->trk[0].strip.src[3] = 15; ep->trk[0].strip.amp[1] = 20; seq_commit_pat(0); }
            { SeqChain *ch = seq_chain_work(); ch->rumble = i ? 80 : 0; ch->rumble_tail = 80; seq_chain_commit(); }
            pump(p ? 80 : 0, PUMP_KICK, 40, 1);
            wait_ms(100);
            eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 127);
            run(0, 700);
            e[i] = rms(250, 400);
        }
        CHECK(e[1] > e[0] * 2.0 + 1e-3, "RUMBLE follows T1 (pump %d: %.5f -> %.5f)", p, e[0], e[1]);
    }

    printf("v08_flash1: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
