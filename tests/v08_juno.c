/* The JUNO in bobOS: voices, borrowed sounds, its own settings, silence, and that nothing done to it clicks. (Its sound
 * against its sources: tests/juno.) */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
#include "../core/juno.h"
#include "../core/ui_seq.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
void ui_seq_set_trk(uint8_t);
extern uint8_t juno_human;
static int32_t pcm[64];
static int checks, fails;
#define CHECK(x, m) do { checks++; if (!(x)) { fails++; printf("FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static double hpz[2][4], hpk, pk, rms, side;             /* what is over 9 kHz; level; L minus R */
static void go(int ms)
{
    int n = ms * 44118 / 1000 / 32, i, c;
    hpk = pk = rms = side = 0;
    while (n--) {
        h1_render(pcm, 32);
        for (i = 0; i < 32; i++) for (c = 0; c < 2; c++) {
            double x = pcm[2 * i + c] / 8388608.0, y = x;
            int k;
            for (k = 0; k < 4; k++) { double o = y - hpz[c][k]; hpz[c][k] += (y - hpz[c][k]) * 0.72; y = o; }
            if (fabs(y) > hpk) hpk = fabs(y);
            if (fabs(x) > pk) pk = fabs(x);
            rms += x * x;
            if (c) side += fabs(pcm[2 * i] - pcm[2 * i + 1]) / 8388608.0;
        }
    }
}
static int juno_n(int t) { int i, n = 0; for (i = 0; i < NVOICE; i++) n += voices[i].stage && PART_INST(voices[i].part) == MACH_JUNO && (t < 0 || (voices[i].trk & 7) == t); return n; }
static SeqTrack *trk(int t) { return &seq_edit_pat(0)->trk[t]; }
static void put(void) { seq_commit_pat(0); }
static void setup(int t, int patch)
{
    eng_post(EV_PANIC, 0); go(300);
    seq_track_set_inst(seq_edit_pat(0), (uint8_t)t, MACH_JUNO, (uint8_t)patch);
    trk(t)->level = 100; trk(t)->rev_send = trk(t)->del_send = 0;
    put(); ui_seq_set_trk((uint8_t)t); go(60);
}
/* a dark, still sound: its low-pass shut, so anything over 9 kHz is a click */
static void dark(int t) { setup(t, 1); trk(t)->strip.flt[0] = 40; trk(t)->strip.flt[1] = 0; trk(t)->strip.flt[2] = 50; trk(t)->strip.amp[0] = 20; trk(t)->strip.amp[2] = 100; trk(t)->strip.amp[3] = 40;
    trk(t)->strip.src[2] = 0; trk(t)->strip.src[3] = 0; put(); }
static void on(int t, int n) { eng_post_sq(1, PART(MACH_JUNO, trk(t)->algo), t, n, 127); }
static void off(int t, int n) { eng_post_sq(0, PART(MACH_JUNO, trk(t)->algo), t, n, 0); }

static int juno_n(int t);
/* its pages, by hand */
static uint32_t ms;
static const char *outdir;
static void step(int n) { static int32_t b[512]; while (n-- > 0) { h1_render(b, 256); ms += 16; h1_frame(ms); } }
static void tap(int b) { h1_button(b, 1); step(2); h1_button(b, 0); step(20); }
static void shot(const char *name)
{
    char path[512];
    FILE *f;
    int i;
    step(90);                                    /* (the toast goes) */
    if (!outdir) return;
    snprintf(path, sizeof path, "%s/juno_%s.ppm", outdir, name);
    f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", H1_W, H1_H);
    for (i = 0; i < H1_W * H1_H; i++) {
        uint16_t c = h1_palette()[h1_framebuffer()[i]];
        fputc((c >> 11) * 255 / 31, f); fputc((c >> 5 & 63) * 255 / 63, f); fputc((c & 31) * 255 / 31, f);
    }
    fclose(f);
}
static const char *shown(int enc) { const char *n = "", *t = ""; int a, b; h1_control(enc, &a, &b, &n, &t); return t; }
static const char *label(int enc) { const char *n = "", *t = ""; int a, b; h1_control(enc, &a, &b, &n, &t); return n; }
static void pages_by_hand(void)
{
    int t = 4, i;
    h1_init(44118); step(20);
    seq_track_set_inst(seq_edit_pat(0), 7, MACH_KICK, 0);          /* (one JUNO a pattern: T8 has it at switch-on) */
    seq_track_set_inst(seq_edit_pat(0), (uint8_t)t, MACH_JUNO, 0); put(); ui_seq_set_trk((uint8_t)t); tap(H1_BTN_HOME);
    CHECK(!strcmp(label(H1_ENC_K1), "PWM") && !strcmp(label(H1_ENC_K4), "CHORUS") && !strcmp(shown(H1_ENC_K4), "II"), "HOME: PWM SUB NOISE CHORUS, the patch's II");
    CHECK(!strcmp(shown(H1_ENC_ALGO), "SYNTH PAD"), "ALGORITHM shows the clean patch name without Roland bank prefix");
    shot("home");
    h1_encoder(H1_ENC_K4, 1); step(2); CHECK(!strcmp(shown(H1_ENC_K4), "II"), "II is the last");
    h1_encoder(H1_ENC_K4, -1); step(2); CHECK(!strcmp(shown(H1_ENC_K4), "I"), "one back: I");
    for (i = 0; i < 2; i++) { h1_encoder(H1_ENC_K4, -1); step(2); }
    CHECK(!strcmp(shown(H1_ENC_K4), "OFF"), "another: OFF, and it stops there");
#if JUNO_OSC_B
    h1_button(H1_BTN_EDIT, 1); step(2); h1_encoder(H1_ENC_K4, 1); step(2);
    CHECK(opt[OPT_JOSC] == 1 && !strcmp(h1_toast_now(), "OSC B: KR-106"), "EDIT + CHORUS right: oscillator B");
    h1_encoder(H1_ENC_K4, -1); step(2); CHECK(opt[OPT_JOSC] == 0 && !strcmp(h1_toast_now(), "OSC A: FM-106"), "and left: A");
    h1_button(H1_BTN_EDIT, 0); step(20);
#endif
    CHECK(!strcmp(shown(H1_ENC_K4), "OFF") && h1_page() == PG_HOME, "the chorus and the page stay as they were");
    h1_encoder(H1_ENC_ALGO, 1); step(2); CHECK(!strcmp(shown(H1_ENC_ALGO), "DARK SYNTH") && !strcmp(shown(H1_ENC_K4), "II"), "the next patch brings its own chorus");
    h1_encoder(H1_ENC_ALGO, -2); step(2); CHECK(!strcmp(shown(H1_ENC_ALGO), "DRUM BOOMS"), "before the first is the last");
    h1_encoder(H1_ENC_ALGO, 2); step(2);
    tap(H1_BTN_ENV); CHECK(h1_page() == PG_FLTR && !strcmp(label(H1_ENC_K4), "HPF") && !strcmp(shown(H1_ENC_K4), "BOOST"), "FLTR: K4 is HPF, the patch's BOOST"); shot("fltr");
    h1_encoder(H1_ENC_K4, 5); step(2); CHECK(!strcmp(shown(H1_ENC_K4), "754"), "HPF has four positions"); h1_encoder(H1_ENC_K4, -5); step(2); CHECK(!strcmp(shown(H1_ENC_K4), "BOOST"), "BOOST is the first");
    tap(H1_BTN_ENV); CHECK(h1_page() == PG_ENV && !strcmp(label(H1_ENC_K3), "SUS") && !strcmp(label(H1_ENC_K4), "REL"), "AMP: ATK DEC SUS REL"); shot("amp");
    tap(H1_BTN_HOME); h1_key(0, 1); h1_key(4, 1); h1_key(7, 1); shot("playing"); CHECK(juno_n(4) == 3, "three keys, three notes"); h1_key(0, 0); h1_key(4, 0); h1_key(7, 0); step(20);

    /* Build C4 Deliverable 3: Hold EDIT + turn ALGORITHM jumps all 12 true JUNO_ORDER categories on HOME and SEQ */
    {
        static const uint8_t CAT[12] = {0, 10, 28, 33, 46, 57, 64, 74, 83, 91, 96, 121};
        int c, ok_cw = 1, ok_ccw = 1;
        /* HOME CW full loop & release EDIT stays on PG_HOME */
        seq_track_set_inst(seq_edit_pat(0), (uint8_t)t, MACH_JUNO, 0); put(); ui_seq_set_trk((uint8_t)t); tap(H1_BTN_HOME);
        h1_button(H1_BTN_EDIT, 1); step(2);
        for (c = 0; c < 12; c++) {
            h1_encoder(H1_ENC_ALGO, 1); step(2);
            if (seq_live_pat(0)->trk[t].algo != CAT[(c + 1) % 12]) ok_cw = 0;
        }
        h1_button(H1_BTN_EDIT, 0); step(4);
        CHECK(ok_cw && seq_live_pat(0)->trk[t].algo == 0 && h1_page() == PG_HOME,
              "C4: HOME EDIT+ALGO CW jumps all 12 categories and wraps cleanly without leaving HOME");
        /* HOME CCW wrap & Zone-2 category+patch toast */
        h1_button(H1_BTN_EDIT, 1); step(2);
        for (c = 11; c >= 0; c--) {
            h1_encoder(H1_ENC_ALGO, -1); step(2);
            if (seq_live_pat(0)->trk[t].algo != CAT[c]) ok_ccw = 0;
            if (c == 6) CHECK(!strcmp(h1_toast_now(), "BRASS: BRASS"), "C4: Zone-2 toast shows BRASS: BRASS");
            if (c == 11) CHECK(!strcmp(h1_toast_now(), "DRUMS: SNARE DRUM"), "C4: Zone-2 toast shows DRUMS: SNARE DRUM");
        }
        h1_button(H1_BTN_EDIT, 0); step(4);
        CHECK(ok_ccw && seq_live_pat(0)->trk[t].algo == 0 && h1_page() == PG_HOME,
              "C4: HOME EDIT+ALGO CCW wraps through all 12 categories cleanly");
        /* Mid-category (algo 15 in PLUCKS): +1 -> 28 (LEADS), then -1 -> 10 (PLUCKS), normal ALGO +1 -> 11 */
        seq_track_set_inst(seq_edit_pat(0), (uint8_t)t, MACH_JUNO, 15); put(); step(2);
        h1_button(H1_BTN_EDIT, 1); step(2);
        h1_encoder(H1_ENC_ALGO, 1); step(2);
        CHECK(seq_live_pat(0)->trk[t].algo == 28, "C4: mid-category 15 EDIT+ALGO +1 lands on 28 (LEADS)");
        h1_encoder(H1_ENC_ALGO, -1); step(2);
        CHECK(seq_live_pat(0)->trk[t].algo == 10, "C4: 28 EDIT+ALGO -1 lands on 10 (PLUCKS)");
        h1_button(H1_BTN_EDIT, 0); step(4);
        h1_encoder(H1_ENC_ALGO, 1); step(2);
        CHECK(seq_live_pat(0)->trk[t].algo == 11, "C4: normal ALGO +1 steps to 11 from landed category");
        /* SEQ GRID: Hold EDIT + ALGO jumps categories and releasing EDIT NEVER opens UISQ_SOUND! */
        seq_track_set_inst(seq_edit_pat(0), (uint8_t)t, MACH_JUNO, 0); put(); ui_seq_set_trk((uint8_t)t);
        tap(H1_BTN_SEQ);
        CHECK(ui_seq_mode() == UISQ_GRID, "C4: entered SEQ GRID for Juno category jump");
        h1_button(H1_BTN_EDIT, 1); step(2);
        h1_encoder(H1_ENC_ALGO, 1); step(2);
        h1_encoder(H1_ENC_ALGO, 1); step(2);
        h1_button(H1_BTN_EDIT, 0); step(4);
        CHECK(seq_live_pat(0)->trk[t].algo == 28 && ui_seq_mode() == UISQ_GRID,
              "C4: SEQ GRID EDIT+ALGO jumps 0->10->28 and releasing EDIT stays in GRID (never opens SOUND)");
        /* SEQ TRIG & TRACKS: Hold EDIT + ALGO jumps categories cleanly too */
        tap(H1_BTN_EDIT);
        CHECK(ui_seq_mode() == UISQ_TRIG, "C4: tap EDIT opens SEQ TRIG");
        h1_button(H1_BTN_EDIT, 1); step(2);
        h1_encoder(H1_ENC_ALGO, 1); step(2);
        h1_button(H1_BTN_EDIT, 0); step(4);
        CHECK(seq_live_pat(0)->trk[t].algo == 33 && ui_seq_mode() == UISQ_TRIG,
              "C4: SEQ TRIG EDIT+ALGO jumps 28->33 (KEYS) cleanly without advancing trig page");
        tap(H1_BTN_SEL);
        CHECK(ui_seq_mode() == UISQ_TRACKS, "C4: tap SEL opens SEQ TRACKS");
        h1_button(H1_BTN_EDIT, 1); step(2);
        h1_encoder(H1_ENC_ALGO, 1); step(2);
        h1_button(H1_BTN_EDIT, 0); step(4);
        CHECK(seq_live_pat(0)->trk[t].algo == 46 && ui_seq_mode() == UISQ_TRACKS,
              "C4: SEQ TRACKS EDIT+ALGO jumps 33->46 (ORGANS) cleanly");
        tap(H1_BTN_HOME);
    }
}

/* one JUNO a pattern: turning past it, or loading one of its presets, says where it is */
static void one_juno(void)
{
    int i, t, n = 0;
    h1_init(44118); step(20); ui_seq_set_trk(2); tap(H1_BTN_HOME);
    CHECK(seq_live_pat(0)->trk[7].inst == MACH_JUNO, "T8 is the JUNO at switch-on");
    for (i = 0; i < 30; i++) {
        h1_button(H1_BTN_EDIT, 1);
        h1_encoder(H1_ENC_PRESET, 1); step(4);
        h1_button(H1_BTN_EDIT, 0);
        for (t = n = 0; t < 8; t++) n += seq_live_pat(0)->trk[t].inst == MACH_JUNO;
        if (n != 1) break;
    }
    CHECK(n == 1 && seq_live_pat(0)->trk[2].inst == MACH_FM && strcmp(h1_toast_now(), "JUNO IS ON T8") != 0,
          "a second track skips occupied JUNO cleanly past STAB to FM-4BOB without JUNO toast");
}

int main(int argc, char **argv)
{
    int i, t;
    double still;
    char m[80];
    outdir = argc > 1 ? argv[1] : 0;
    pages_by_hand();
    one_juno();
    h1_init(44118);

    /* voices */
    setup(4, 0);
    for (i = 0; i < 6; i++) { on(4, 48 + 3 * i); go(20); }
    CHECK(juno_n(4) == 4, "4 notes at once on a track, the oldest goes first");
    on(4, 60); go(20);
    CHECK(juno_n(4) == 4, "the same note again takes its own voice");
    setup(5, 0); setup(6, 0);
    for (t = 4; t < 7; t++) for (i = 0; i < 4; i++) { on(t, 48 + 3 * i); go(5); }
    CHECK(juno_n(-1) == 4, "4 Juno voices on all tracks together");
    CHECK(juno_n(6) == 4, "the newest track has its chord");
    eng_post(EV_PANIC, 0); go(400);
    CHECK(h1_voices_active() == 0, "HUSH silences it at once, however long its release");
    go(50); CHECK(pk < 1e-4, "and its chorus after it");

    /* the patch's own chorus and nothing else's: OFF is mono */
    for (t = 0; t < 8; t++) trk(t)->pan = 0;
    setup(4, 0); trk(4)->strip.src[3] = 0; put(); go(6000); on(4, 48); on(4, 55); go(1500);
    CHECK(pk > 0.01 && side == 0.0, "CHORUS OFF is dry: left and right are the same");
    trk(4)->strip.src[3] = 50; put(); go(500);
    CHECK(side > 1.0, "CHORUS I is wide");
    setup(3, 0); seq_track_set_inst(seq_edit_pat(0), 3, MACH_TOM, 0); trk(3)->rev_send = trk(3)->del_send = 0; put(); go(20);
    eng_post_sq(1, PART(MACH_TOM, 0), 3, 60, 127); go(500);
    CHECK(pk > 0.01 && side == 0.0, "and no other machine goes through it");
    eng_post_sq(0, PART(MACH_TOM, 0), 3, 60, 0);

    /* settings */
    {
        TrackStrip s; JunoKnobs k; int p, bad = 0;
        for (p = 0; p < 128; p++) { strip_default(&s, MACH_JUNO, p); juno_knobs(&k, &s); for (i = 0; i < 12; i++) bad += k.v[i] < 0 || k.v[i] > (i == 7 ? 3 : 100); bad += !*h1_algo_name(MACH_JUNO, p) || strlen(h1_algo_name(MACH_JUNO, p)) > 17; }
        CHECK(!bad, "128 patches, each with a name and settings in range");
        for (i = 0, bad = 0; i < SOUND_POOL_COUNT; i++) if (sound_pool[i].inst == MACH_JUNO) { uint8_t src[4], d; int j; strip_default(&s, MACH_JUNO, sound_pool[i].algo); sound_preset_src(&sound_pool[i], src, &d); for (j = 0; j < 4; j++) bad += src[j] != s.src[j]; bad += d != s.amp[3]; }
        CHECK(!bad, "a Juno preset is the patch itself");
    }
    /* borrowed by another track's step or an audition: the patch as it is, whatever the track's pages say */
    {
        double a, b;
        int p = -1; for (i = 0; i < SOUND_POOL_COUNT && p < 0; i++) if (sound_pool[i].inst == MACH_JUNO && sound_pool[i].algo == 91) p = i;
        eng_post(EV_PANIC, 0); go(600);
        seq_track_set_inst(seq_edit_pat(0), 1, MACH_KICK, 0); trk(1)->level = 100; trk(1)->rev_send = trk(1)->del_send = 0; put(); go(50);
        juno_human = 0;                          /* (or two voices are as unlike as two are) */
        eng_audition_pool(1, (uint8_t)p); go(250); a = rms;
        eng_post(EV_PANIC, 0); go(600);
        setup(4, 91); on(4, 60); go(250); b = rms; off(4, 60);
        CHECK(a > 0 && fabs(10 * log10(a / b)) < 0.8, "a Juno borrowed on a drum track sounds as on its own");
        juno_human = 1;
        go(3000);
    }

    /* nothing clicks */
    dark(4); on(4, 36); go(1500); go(500); still = hpk;
#define QUIET(what, lim) do { snprintf(m, sizeof m, "no click: %s (%.5f, still %.5f)", what, hpk, still); CHECK(hpk < still * 1.5 + (lim), m); } while (0)
    CHECK(pk > 0.005, "(a dark note sounds)");
    for (i = 0; i < 3; i++) { trk(4)->strip.src[3] = (uint8_t)juno_chorus_knob(i); put(); go(60); QUIET("CHORUS turned", 0.0006); }
    trk(4)->strip.src[3] = 0; put(); go(60); QUIET("CHORUS off", 0.0006);
    go(200);
    for (i = 0; i < 4; i++) { trk(4)->strip.flt[3] = (uint8_t)i; put(); go(60); QUIET("HPF turned", 0.0006); }
    trk(4)->strip.flt[3] = 1; put(); go(200);
    trk(4)->level = 20; put(); go(60); QUIET("LEVEL jumps", 0.0006); trk(4)->level = 100; put(); go(100);
    trk(4)->pan = -50; put(); go(200); trk(4)->pan = 0; put(); go(200);
    on(4, 36); go(60); QUIET("the same note again", 0.0006);
    for (i = 0; i < 8; i++) { on(4, 40 + i); go(60); QUIET("a fifth note takes the oldest voice", 0.0010); }
    setup(6, 1); go(100);
    dark(4); for (i = 0; i < 4; i++) on(4, 36 + 3 * i); dark(5); for (i = 0; i < 4; i++) { on(4, 36 + 3 * i); } for (i = 0; i < 4; i++) on(5, 38 + 3 * i); go(1500);
    dark(6); /* (panics) */ for (i = 0; i < 4; i++) { on(4, 36 + 3 * i); on(5, 38 + 3 * i); } go(1500);
    for (i = 0; i < 4; i++) { on(6, 37 + 3 * i); go(60); QUIET("a third track takes a voice", 0.0030); }
    CHECK(juno_n(-1) == 4, "(still 4)");
    eng_post(EV_PANIC, 0); go(60); QUIET("HUSH", 0.0010);
    go(400);
    dark(4); on(4, 36); go(1000);
    seq_track_set_inst(seq_edit_pat(0), 4, MACH_TOM, 0); put(); go(100); QUIET("another machine on its track, the note rings on", 0.0006);
    off(4, 36); go(3000);

    /* the other oscillator, and that a saved setting keeps it */
    dark(4); on(4, 36); go(1200);
#if JUNO_OSC_B
    { double a = rms, b; go(1000); a = rms; opt[OPT_JOSC] = 1; go(60); QUIET("the other oscillator", 0.0010); go(1000); b = rms;
        CHECK(fabs(10 * log10(a / b)) < 2.0, "both oscillators are as loud"); }
    opt_pack(); opt[OPT_JOSC] = 0; opt_unpack(); CHECK(opt[OPT_JOSC] == 1, "the oscillator is saved"); opt[OPT_JOSC] = 0; opt_pack(); go(60);
#endif
    off(4, 36);
    for (i = 0; i < 60 && h1_voices_active(); i++) go(100);
    CHECK(h1_voices_active() == 0, "it ends"); go(100); CHECK(pk < 1e-4, "in silence");

    /* a slide in the pattern glides, LEGATO too */
    dark(4); trk(4)->vmode = VMODE_MONO_LEGATO; put(); on(4, 36); go(300); on(4, 48); go(300);
    CHECK(juno_n(4) == 1, "LEGATO slides one voice"); off(4, 48); trk(4)->vmode = VMODE_POLY; put();
    /* a kept state with a JUNO on two tracks: the selected one stays, the other is the 303 */
    { int n = 0, t; h1_init(44118); st.active_trk = 5; st.trk_ov_mask = 1u << 2 | 1u << 5;
      st.trk_ov_inst[2] = st.trk_ov_inst[5] = MACH_JUNO; st.trk_ov_algo[2] = 3; st.trk_ov_algo[5] = 4; h1_state_apply_ov();
      for (t = 0; t < NTRK; t++) n += trk(t)->inst == MACH_JUNO;
      CHECK(n == 1 && trk(5)->inst == MACH_JUNO && trk(5)->algo == 4 && trk(2)->inst == MACH_BASS, "one JUNO a pattern, whatever was kept"); }

    /* Sprint 17B: Switching between extreme-trim Juno patches while a chord rings never causes a loudness blast! */
    {
        double pk_lo_to_hi = 0.0, pk_hi_to_lo = 0.0, alone = 0.0;
        for (t = 0; t < 2; t++) {                /* each one alone first: the measure */
            setup(4, t ? 1 : 26); on(4, 60); on(4, 64); on(4, 67); go(400); alone = fmax(alone, pk); off(4, 60); off(4, 64); off(4, 67); go(3000);
        }
        /* Patch 12 (raw 17 -> trim +11) vs Patch 1 (raw 1 -> trim -19) = 15 dB trim swing! */
        setup(4, 1);                             /* -9.5 dB trim patch */
        on(4, 60); on(4, 64); on(4, 67);
        go(400);
        off(4, 60); off(4, 64); off(4, 67);
        /* Immediately switch to +9 dB trim patch (index 26 -> raw 25, trim +18) while old chord releases! */
        seq_track_set_inst(seq_edit_pat(0), 4, MACH_JUNO, 26); put();
        on(4, 60); on(4, 64); on(4, 67);
        go(400); pk_lo_to_hi = pk;
        off(4, 60); off(4, 64); off(4, 67);
        /* Immediately switch back to -9.5 dB trim patch (index 1 -> raw 1, trim -19) while +9 dB chord releases! */
        seq_track_set_inst(seq_edit_pat(0), 4, MACH_JUNO, 1); put();
        on(4, 60); on(4, 64); on(4, 67);
        go(400); pk_hi_to_lo = pk;
        off(4, 60); off(4, 64); off(4, 67);
        CHECK(pk_lo_to_hi < alone * 1.12 && pk_hi_to_lo < alone * 1.12,
              "S17B: a JUNO preset switch under a chord is at most 1 dB over the louder one alone");
    }

    printf("v08_juno: %d passed, %d failed\n", checks - fails, fails);
    return fails != 0;
}
