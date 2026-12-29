/* VERB (core/reverb.c): OFF is as if it was not there, HALL, SPRING and ELEK sound, going from one to another never clicks
 * and leaves nothing of the last one, a silent one sleeps, PUMP leaves it alone, the page and the sends do what they say. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/reverb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
static int32_t pcm[512];
static int checks, fails;
#define CHECK(x, m) do { checks++; if (!(x)) { fails++; printf("FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static uint32_t ms;
static double pk, jump, last[2], en;
static void look(void)
{
    int i, c;
    for (i = 0; i < 256; i++) for (c = 0; c < 2; c++) {
        double x = pcm[2 * i + c] / 8388608.0;
        if (fabs(x) > pk) pk = fabs(x);
        if (fabs(x - last[c]) > jump) jump = fabs(x - last[c]);
        en += x * x;
        last[c] = x;
    }
}
static void turn(int n) { pk = jump = en = 0; while (n--) { h1_render(pcm, 256); look(); } }
static void step(int n) { while (n--) { h1_render(pcm, 256); h1_frame(ms += 17); } }
static void tap(int b) { h1_button(b, 1); step(2); h1_button(b, 0); step(20); }
static const char *shown(int enc) { const char *n = "", *t = ""; int a, b; h1_control(enc, &a, &b, &n, &t); return t; }
static const char *label(int enc) { const char *n = "", *t = ""; int a, b; h1_control(enc, &a, &b, &n, &t); return n; }
static void sends(int p, int v)
{
    SeqPat *ep = seq_edit_pat((uint8_t)p);
    int i;
    for (i = 1; i < 8; i++) ep->trk[i].rev_send = (uint8_t)v;
    seq_commit_pat((uint8_t)p);
}
static void demo(int p, int v)
{
    SeqChain *c;
    h1_init(44118); eng_view_pat((uint8_t)p);
    c = seq_chain_work(); c->start_pat = (uint8_t)p; seq_chain_commit();
    sends(p, v);
    turn(20); seq_play(1); turn(200);
}
static void shot(const char *dir, const char *name)
{
    char path[512]; FILE *f; int i;
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    if (!(f = fopen(path, "wb"))) return;
    fprintf(f, "P6\n240 240\n255\n");
    for (i = 0; i < FB_W * FB_H; i++) { uint8_t v = g_fb[i]; fputc(v, f); fputc(v, f); fputc(v, f); }
    fclose(f);
}
/* a clap alone on T2 of an empty pattern */
static void clap(int v)
{
    h1_init(44118);
    { SeqPat *p = seq_edit_pat(0); int i; for (i = 0; i < 8; i++) p->trk[i].rev_send = (uint8_t)v; seq_commit_pat(0); }
    turn(20);
}
static void hit(void) { eng_post_sq(1, PART(MACH_CLAP, 0), 1, 60, 120); }

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : 0;
    int t, i, k;
    double dry;
    /* OFF: the sends change nothing (each in a process of its own: what runs free starts the same) */
    { uint64_t h[2] = {0, 1}; int fd[2];
      fflush(stdout);
      for (k = 0; k < 2; k++) {
          if (pipe(fd)) return 1;
          if (!fork()) {
              uint64_t x = 1469598103934665603ull;
              demo(3, k ? 100 : 0);
              for (i = 0; i < 600; i++) { h1_render(pcm, 256); for (t = 0; t < 512; t++) { x ^= (uint32_t)pcm[t]; x *= 1099511628211ull; } }
              _exit(write(fd[1], &x, sizeof x) != sizeof x || rvb_type != 0u);
          }
          close(fd[1]); if (read(fd[0], &h[k], sizeof h[k]) != sizeof h[k]) h[k] = (uint64_t)k; close(fd[0]);
          { int st = 1; wait(&st); CHECK(st == 0, "OFF at switch-on"); }
      }
      CHECK(h[0] == h[1], "OFF: the sends change nothing"); }
    /* each, after a clap, DECAY 50 and DAMP 40: a tail about as loud as the others', about 2 s long, that ends in silence and sleep */
    clap(100); hit(); turn(60); turn(20); dry = en;
    { double e[RVB_NTYPE] = {0}, lo = 1e9, hi = 0;
      for (t = 1; t < RVB_NTYPE; t++) {
          double e1, e2;
          clap(100); rvb_type = (uint8_t)t; rvb_knob[t][RVB_DECAY] = 50u; rvb_knob[t][RVB_DAMP] = 40u; turn(10); hit();
          turn(60); turn(20); e[t] = en;         /* 0.35 .. 0.46 s after */
          e1 = en; turn(66); turn(20); e2 = en;  /* half a second later: a quarter of 60 dB in 2 s */
          CHECK(e[t] > dry * 20 + 1e-9, "a number has a tail");
          printf("  %d: %.1f dB, half a second later %.1f less\n", t, 10 * log10(e[t]), 10 * log10(e1 / e2));
          CHECK(10 * log10(e1 / e2) > 10 && 10 * log10(e1 / e2) < 20, "and it is about 2 s long");
          if (e[t] < lo) lo = e[t];
          if (e[t] > hi) hi = e[t];
          turn(2200); turn(20); CHECK(pk == 0.0, "it ends in silence");
          CHECK(rvb_ready() == 0, "and sleeps");
          hit(); turn(60); turn(20); CHECK(en > e[t] * 0.5 && en < e[t] * 2, "and wakes with the next hit");
      }
      printf("  loudest to quietest %.1f dB\n", 10 * log10(hi / lo));
      CHECK(10 * log10(hi / lo) < 4, "none is much louder on a clap"); }
    CHECK(RVB_NTYPE == 4, "OFF, HALL, SPRING, ELEK");
    /* as each starts: HALL is the longest, SPRING the shortest */
    { double len[RVB_NTYPE];
      for (t = 1; t < RVB_NTYPE; t++) {
          double e1;
          clap(100); rvb_type = (uint8_t)t; turn(10); hit(); turn(60); turn(20); e1 = en; turn(66); turn(20);
          len[t] = 60.0 * 0.4993 / (10 * log10(e1 / en));
          printf("  %s starts %.1f s long\n", t == 1 ? "HALL" : t == 2 ? "SPRING" : "ELEK", len[t]);
      }
      CHECK(len[RVB_HALL] > len[RVB_ELEK] && len[RVB_ELEK] > len[RVB_SPRING] && len[RVB_SPRING] > 0.8, "HALL starts the longest, SPRING the shortest"); }
    /* SPRING's RATE: a steady tone wavers, slowly at 0, fast at 100 (turns of its loudness, counted over 24 s) */
    { int turns[3];
      static const uint8_t AT[3] = {0, RVB_RATE0, 100};
      for (k = 0; k < 3; k++) {
          double lo = 1e9, hi = 0, mid; static double e[33000]; int up = 0;
          h1_init(44118); rvb_type = RVB_SPRING; rvb_knob[RVB_SPRING][RVB_LOWCUT] = AT[k]; turns[k] = 0;
          for (i = 0; i < 37000; i++) {
              f32 L[CTRL] = {0}, R[CTRL] = {0};
              double x = 0;
              rvb_open();
              for (t = 0; t < CTRL; t++) rvb_in[t] = 0.05f * (f32)sin(2 * 3.14159265358979 * t / CTRL);
              rvb_fed = 1u;
              if (rvb_ready()) rvb_job();
              rvb_mix(L, R);
              for (t = 0; t < CTRL; t++) x += (double)L[t] * L[t];
              if (i >= 4000) { e[i - 4000] = x; if (x < lo) lo = x; if (x > hi) hi = x; }
          }
          mid = (lo + hi) / 2;
          for (i = 0; i < 33000; i++) { if (!up && e[i] > mid + (hi - mid) * 0.2) { up = 1; turns[k]++; } if (up && e[i] < mid - (mid - lo) * 0.2) up = 0; }
          printf("  SPRING RATE %d: %d turns in 24 s, %.1f dB\n", AT[k], turns[k], 10 * log10(hi / (lo + 1e-20)));
      }
      CHECK(turns[0] < turns[1] && turns[1] * 4 < turns[2], "RATE: from slow to fast"); }
    /* a bass's return does not lean to one side: SUB SINE, 20 notes, with VERB less without (Nick heard them louder on the right) */
    fflush(stdout);
    if (!(k = fork())) {
        static float dry[2][25600]; int note, ty, bad = 0; double sq[RVB_NTYPE] = {0}, all[RVB_NTYPE][2] = {{0}};
        for (note = 29; note < 49; note++) for (ty = 0; ty < RVB_NTYPE; ty++) {
            double e[2] = {0, 0};
            h1_init(44118); { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 4, MACH_BASS, 18); p->trk[4].rev_send = 100; seq_commit_pat(0); }
            rvb_type = (uint8_t)ty; turn(20); eng_post_sq(1, PART(MACH_BASS, 18), 4, note, 100);
            for (i = 0; i < 100; i++) { h1_render(pcm, 256); for (t = 0; t < 512; t++) {
                const float x = (float)pcm[t] / 8388608.0f;
                if (!ty) dry[t & 1][i * 256 + t / 2] = x; else { double d = x - dry[t & 1][i * 256 + t / 2]; e[t & 1] += d * d; } } }
            if (ty) { double d = 10 * log10((e[0] + 1e-15) / (e[1] + 1e-15)); sq[ty] += d * d / 20; all[ty][0] += e[0]; all[ty][1] += e[1]; if (e[0] < 1e-9) bad++; }
        }
        for (ty = 1; ty < RVB_NTYPE; ty++) {                 /* (a sine's returns differ a little note by note; all of them together do not lean) */
            const double lean = 10 * log10(all[ty][0] / all[ty][1]);
            printf("  %d: SUB SINE's return leans by %.1f dB a note (rms of 20), %.2f dB all together\n", ty, sqrt(sq[ty]), lean);
            bad += fabs(lean) > 1.0 || sq[ty] > 7.0;
        }
        fflush(stdout);
        _exit(bad != 0); }
    { int st = 1; waitpid(k, &st, 0); CHECK(st == 0, "a bass's return stays in the middle"); }
    /* a song keeps it: what rvb_put wrote comes back, nonsense does not, and a song without it has VERB as at switch-on */
    { uint8_t b[RVB_SAVE_N], was[RVB_SAVE_N];
      h1_init(44118); rvb_put(was); rvb_type = RVB_SPRING; rvb_knob[1][0] = 91u; rvb_knob[2][2] = 77u; rvb_knob[3][1] = 3u; rvb_put(b);
      rvb_defaults(); rvb_get(b);
      CHECK(rvb_type == RVB_SPRING && rvb_knob[1][0] == 91 && rvb_knob[2][2] == 77 && rvb_knob[3][1] == 3, "the song's VERB comes back");
      b[0] = 9u; b[1] = 200u; b[3] = 10u; rvb_get(b); CHECK(rvb_type == 0u && rvb_knob[1][0] == was[1] && rvb_knob[1][2] == was[3], "nonsense is left out");
      rvb_get(0); rvb_put(b); CHECK(!memcmp(b, was, sizeof b), "a song without it: as at switch-on"); }
    /* the sends to 0 in the middle of a pattern, then stop: digital silence, and asleep (the low cut once ran on its own
     * output for ever) */
    fflush(stdout);
    if (!(k = fork())) {                         /* (a process of its own: a pattern leaves state behind) */
      double worst = 0; int awake = 0;
      for (t = 1; t < RVB_NTYPE; t++) for (k = 0; k < 6; k++) {
          demo(3, 100); rvb_type = (uint8_t)t; rvb_knob[t][RVB_DECAY] = 0u; rvb_knob[t][RVB_LOWCUT] = 9u;
          turn(120 + 7 * k); sends(3, 0); turn(20); seq_play(0); turn(1100); turn(10);
          if (pk > worst) worst = pk;
          awake += rvb_ready() != 0;
      }
      printf("  sends to 0, then stop: %.6f left, %d of %d awake\n", worst, awake, 6 * (RVB_NTYPE - 1));
      fflush(stdout);
      _exit(worst != 0.0 || awake); }
    { int st = 1; waitpid(k, &st, 0); CHECK(st == 0, "sends to 0 while it plays: silence, and it sleeps"); }
    /* from any number to any other, while a pad of noise holds: no step in the sound, nothing left of the last one */
    { double worst = 0;
      for (t = 0; t < RVB_NTYPE; t++) for (k = 0; k < RVB_NTYPE; k++) if (k != t) {
          double still;
          clap(100); rvb_type = (uint8_t)t; turn(10); hit(); turn(40);
          turn(8); still = jump;
          rvb_type = (uint8_t)k; turn(8);
          if (jump - still > worst) worst = jump - still;
          turn(20); if (k == 0) CHECK(pk < 1e-3, "OFF: the tail is gone at once");
          turn(400); turn(400); turn(1500);
          turn(10); CHECK(pk == 0.0, "nothing of the last one comes back");
      }
      printf("  the largest step a change of number adds: %.5f\n", worst);
      CHECK(worst < 0.004, "a change of number does not click"); }
    /* the knobs, turned about under a pattern, at every number: finite, never over */
    { uint32_t r = 7; int over = 0;
      for (t = 1; t < RVB_NTYPE; t++) {
          demo(t & 1 ? 3 : 1, 100); rvb_type = (uint8_t)t;
          for (i = 0; i < 700; i++) {
              if (!(i % 3)) { r = r * 1103515245u + 12345u; rvb_knob[t][(r >> 16) % 2u] = (uint8_t)((r >> 20) % 101u); rvb_knob[t][RVB_LOWCUT] = (uint8_t)((r >> 8) % (t == RVB_SPRING ? 101u : 10u)); }
              turn(1); if (!(pk <= 1.0)) over++;
          }
      }
      CHECK(!over, "every knob anywhere: never over full scale"); }
    /* PUMP leaves the tail alone (Nick: "the pump kills the reverb") */
    { double e[2] = {0, 0}, lo = 1e9, hi = 0; SeqChain *c;      /* (the clap's noise is another each time: eight of each) */
      for (k = 0; k < 16; k++) {
          clap(100); rvb_type = 2;
          c = seq_chain_work(); c->sc[0] = k & 1 ? 100 : 0; c->sc[1] = 0; seq_chain_commit();
          seq_play(1); turn(20); hit(); turn(90); turn(86);
          e[k & 1] += en;
          if (!(k & 1)) { if (en < lo) lo = en; if (en > hi) hi = en; }
      }
      printf("  PUMP 100: the tail is %+.2f dB (without PUMP they differ by %.2f dB)\n", 10.0 * log10(e[1] / e[0]), 10.0 * log10(hi / lo));
      CHECK(fabs(10.0 * log10(e[1] / e[0])) < 0.5, "PUMP leaves SPACE alone"); }
    /* a step's lock sends, its neighbours do not */
    { double with, without; SeqPat *p;
      for (k = 0; k < 2; k++) {
          clap(0); p = seq_edit_pat(0);
          seq_track_set_inst(p, 1, MACH_CLAP, 0);
          for (i = 0; i < SQ_NSTEP; i++) seq_step_clear(p, 1, (uint8_t)i);
          { SeqStep *q = seq_step_get_mut(p, 1, 0); q->flags = SQF_NOTE; q->notes[0] = 61; q->vel = 110; q->len = 1; }
          if (k) seq_lock_set(p, 1, 0, SQLP_SEND_RV, 100);
          seq_commit_pat(0); rvb_type = 2; seq_play(1); turn(90); turn(20);
          if (k) with = en; else without = en;
      }
      CHECK(with > without * 4 + 1e-9, "a step's SPACE lock sends"); }
    /* the master's FILTER: off it is not there (the null tests); closing takes the top, thinning takes the bottom, and
     * neither it nor its going on and off clicks or gets much louder, RESO up */
    { double full, shut, thin, was, worst = 0, high = 0;
      demo(1, 0); turn(172); full = jump; was = pk;
      mflt_knob[0] = 20u; turn(40); turn(172); shut = jump;          /* 300 Hz: no fast steps left */
      mflt_knob[0] = 90u; turn(40); turn(172); thin = pk;            /* 5 kHz and up: the hats are left */
      CHECK(shut < full * 0.35, "to the left it closes"); CHECK(thin < was * 0.6, "to the right it thins out");
      mflt_knob[1] = 100u;
      for (i = 0; i <= 100; i++) { mflt_knob[0] = (uint8_t)i; turn(9); if (pk > high) high = pk; }
      CHECK(high <= 1.0, "RESO at 100 over its whole way: never over full scale");
      clap(0); { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_JUNO, 0); seq_commit_pat(0); }
      eng_post_sq(1, PART(MACH_JUNO, 0), 7, 48, 110); turn(170);
      for (i = 0; i < 24; i++) { double still; turn(12); still = jump; mflt_knob[0] = (uint8_t)(i & 1 ? 50 : i & 2 ? 35 : 62); turn(12); if (jump - still > worst) worst = jump - still; }
      printf("  FILTER: the largest step going on or off adds: %.5f, loudest %.2f\n", worst, high);
      CHECK(worst < 0.01, "FILTER on and off: no click"); }
    /* the page: FX is PUMP, MASTER, SPACE, FILTER, ECHO and round; from the GRID too */
    h1_init(44118); step(20);
    tap(H1_BTN_FX); CHECK(ui_seq_mode() == UISQ_SIDE, "FX is PUMP");
    tap(H1_BTN_FX); CHECK(ui_seq_mode() == UISQ_MASTER, "then MASTER");
    tap(H1_BTN_FX); CHECK(h1_page() == PG_SPACE && ui_seq_mode() == UISQ_NONE, "then SPACE");
    CHECK(!strcmp(label(H1_ENC_K1), "TYPE") && !strcmp(shown(H1_ENC_K1), "OFF") && !strcmp(shown(H1_ENC_K2), "-"), "TYPE OFF, the rest a dash");
    h1_encoder(H1_ENC_K1, 1); step(4);
    { static const char *const N[4][5] = {{0}, {"HALL", "70", "50", "90", "LOW CUT"}, {"SPRING", "42", "25", "38", "RATE"}, {"ELEK", "48", "15", "120", "LOW CUT"}};
      for (k = 1; k < RVB_NTYPE; k++) {
          CHECK(rvb_type == k && !strcmp(shown(H1_ENC_K1), N[k][0]) && !strcmp(shown(H1_ENC_K2), N[k][1]) && !strcmp(shown(H1_ENC_K3), N[k][2])
                && !strcmp(shown(H1_ENC_K4), N[k][3]) && !strcmp(label(H1_ENC_K4), N[k][4]), "each by its name, with its own start");
          h1_encoder(H1_ENC_K1, k + 1 < RVB_NTYPE ? 1 : 1 - k); step(4);
      } }
    CHECK(rvb_type == RVB_HALL && !strcmp(shown(H1_ENC_K1), "HALL"), "back at HALL");
    h1_encoder(H1_ENC_K4, 1); step(4); CHECK(!strcmp(shown(H1_ENC_K4), "120"), "LOW CUT turns");
    h1_encoder(H1_ENC_K1, 1); step(4); CHECK(!strcmp(shown(H1_ENC_K4), "38"), "SPRING has its own knobs");
    h1_encoder(H1_ENC_K4, 5); step(4); CHECK(rvb_knob[RVB_SPRING][2] > RVB_RATE0, "RATE turns");
    h1_encoder(H1_ENC_K1, -1); step(4); CHECK(!strcmp(shown(H1_ENC_K4), "120"), "and HALL kept its");
    step(120);
    if (dir) shot(dir, "v08_space");
    tap(H1_BTN_FX); CHECK(h1_page() == PG_MFLT && !strcmp(label(H1_ENC_K1), "FILTER") && !strcmp(shown(H1_ENC_K1), "OFF"), "then FILTER, off");
    h1_encoder(H1_ENC_K1, -8); step(4); CHECK(mflt_knob[0] < 50u && shown(H1_ENC_K1)[0] == '-', "it closes to the left");
    h1_encoder(H1_ENC_K2, 30); step(120); CHECK(mflt_knob[1] > 0u, "RESO");
    if (dir) shot(dir, "v08_mfilter");
    tap(H1_BTN_FX); CHECK(h1_page() == PG_ECHO && ui_seq_mode() == UISQ_NONE, "then ECHO");
    tap(H1_BTN_FX); CHECK(ui_seq_mode() == UISQ_SIDE, "and PUMP again");
    tap(H1_BTN_HOME); tap(H1_BTN_SEQ); tap(H1_BTN_FX); tap(H1_BTN_FX); tap(H1_BTN_FX);
    CHECK(h1_page() == PG_SPACE && ui_seq_away(), "from the GRID too");
    tap(H1_BTN_SEQ); CHECK(ui_seq_mode() == UISQ_GRID && !ui_seq_away(), "and SEQ goes back to it");
    for (i = 0; i < 4; i++) tap(H1_BTN_FX);
    CHECK(h1_page() == PG_MFLT && ui_seq_away(), "FILTER from the GRID");
    tap(H1_BTN_FX); CHECK(h1_page() == PG_ECHO && ui_seq_away(), "ECHO from the GRID");
    tap(H1_BTN_FX); CHECK(ui_seq_mode() == UISQ_SIDE && !ui_seq_away(), "FX goes round there");
    tap(H1_BTN_SEQ); tap(H1_BTN_HOME);
    /* the send: TRACKS, K3 */
    tap(H1_BTN_SEL); CHECK(ui_seq_mode() == UISQ_TRACKS && !strcmp(label(H1_ENC_K3), "VERB"), "SEL K3 is VERB");
    { int was = seq_live_pat(ui_seq_pat())->trk[ui_seq_trk()].rev_send;
      h1_encoder(H1_ENC_K3, 5); step(2);
      CHECK(seq_live_pat(ui_seq_pat())->trk[ui_seq_trk()].rev_send > was, "and it turns the track's send"); }
    printf("v08_space: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
