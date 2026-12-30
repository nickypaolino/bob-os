/* SPDX-License-Identifier: GPL-3.0-only
 * loud gen      measures every sound as its role is played and writes core/cal_tab.h
 * loud check    fails (exit 1) when a sound is more than 0.5 dB off its role, or a machine has no role
 *               lower than its role only where one of three limits holds it: its peak, +9 dB, or CUTOFF at 100 (named in the list)
 *               Each sound is measured in a process of its own: no noise, LFO or voice left from the one before.
 * loud hear     how much of each part is still heard in the four patterns (headphones, speaker)
 * loud pat      the patterns: loudness, peaks, what the limiter does   (MIXUP=dB, GLUE=0..100) */
#include "sysloud.c"
#include "cal.h"
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
extern f32 eng_test_lim_g(void);
static const uint16_t AT[MACH_COUNT + 1] = CAL_OFF;
static double Lint(void) { int w = 17647, a, n = 0, i; double b[900], s = 0, t; for (a = 0; a + w <= ns && n < 900; a += 4412) { double e = 0; for (i = a; i < a + w; i++) e += KL[i]*KL[i]+KR[i]*KR[i]; e /= w; if (e > 1e-7) { b[n++] = e; s += e; } }
  if (!n) return -99; t = s / n * .1; s = 0; a = 0; for (i = 0; i < n; i++) if (b[i] >= t) { s += b[i]; a++; } return -.691 + 10 * log10(s / a); }
static void kw(void) { Bq a = shelf(), b = a, c = hp(38.13547087602444, 0.5003270373238773, 0), d = c; int i; for (i = 0; i < ns; i++) { KL[i] = bq(&c, bq(&a, Lb[i])); KR[i] = bq(&d, bq(&b, Rb[i])); } }
/* ROLES, dB at LEVEL 82 on the bus. Drums: the loudest 0.1 s of a hit. The others: BS.1770 integrated over their phrase. */
enum { R_KICK, R_SNARE, R_CLAP, R_RIM, R_HHC, R_HHO, R_CYM, R_TOM, R_PERC, R_BELL, R_BASS, R_KEYS, R_JUNO, R_N };
static const char *RN[R_N] = {"kick","snare","clap","rim","hat closed","hat open","cymbal","tom","perc","cowbell/clave","bass","keys/stab/lead","juno"};
static double RT[R_N] = {-16.3,-20.3,-21.8,-24.8,-27,-24.5,-24.5,-20.5,-20,-23.5, -20.5,-22.5,-22.5};
static double RM[R_N];     /* measured spread, for the report */
static int role(int i, int a)
{ const char *n = h1_algo_name(i, a);
  switch (i) { case MACH_KICK: return R_KICK; case MACH_SNARE: return R_SNARE; case MACH_CLAP: return strstr(n, "RIM") ? R_RIM : R_CLAP; case MACH_HATS: return strstr(n, "OPEN") ? R_HHO : R_HHC;
  case MACH_CYMBAL: return R_CYM; case MACH_TOM: return R_TOM; case MACH_PERC: return strstr(n, "COWBELL") || strstr(n, "CLAVE") ? R_BELL : R_PERC; case MACH_BASS: return R_BASS; case MACH_FM: return a < 4 || a == 15 ? R_BASS : R_KEYS;
  case MACH_SYNTH: case MACH_STAB: case MACH_DT_SMP: return R_KEYS; case MACH_JUNO: return R_JUNO; } return -1; }
typedef struct { double l, pk, open; } Lv;      /* as it comes; its peak; its loudness with CUTOFF at 100 */
static double level_1(int i, int a, double *pk) { double q = 0; int j; play(i, a); kw(); for (j = 0; j < ns; j++) q = fmax(q, fmax(fabs(Lb[j]), fabs(Rb[j]))); *pk = 20 * log10(q + 1e-9); return DR_IS(i) ? winmax(.1) : Lint(); }
#define NJOB 6
static Lv lv[CAL_N];
static void levels(void)                         /* all of them, NJOB processes at a time */
{ int i, a, k, n = 0, b; struct { int k; Lv v; } m; int p[2]; if (pipe(p)) exit(3); fcntl(p[0], F_SETFL, O_NONBLOCK); fflush(stdout); for (i = 0; i < CAL_N; i++) lv[i].l = -200;   /* (each child's answer is read as soon as it ends: the pipe never fills) */
  for (i = k = 0; i < MACH_COUNT; i++) for (a = 0; a < NALGOS(i); a++, k++) { if (n == NJOB) { wait(&b); n--; while (read(p[0], &m, sizeof m) == sizeof m) lv[m.k] = m.v; } if (fork() == 0) { double x; m.k = k; m.v.l = level_1(i, a, &m.v.pk); m.v.open = -99; if (!DR_IS(i)) { cut_to = 100; m.v.open = level_1(i, a, &x); } _exit(write(p[1], &m, sizeof m) != sizeof m); } n++; }
  while (n--) wait(&b); close(p[1]); while (read(p[0], &m, sizeof m) == sizeof m) lv[m.k] = m.v; close(p[0]); }
static double PKMAX = -5, UPMAX = 9, OPENMAX = 9;     /* a peak; a gain; CUTOFF at 100 over the role, dB */
static void header(const char *fn)
{ static const char *N[MACH_COUNT] = {"SAMPLER","KICK","SNARE","CLAP","HATS","CYMBAL","TOM","PERC","BASS","SYNTH","JUNO","STAB","FM"}; FILE *f = fopen(fn, "w"); int i, a, k = 0;
  fputs("/* SPDX-License-Identifier: GPL-3.0-only\n * Written by tools/loud.c (loud gen). Do not type in it. One gain a sound, steps of 0.25 dB. */\n#pragma once\n", f);
  fprintf(f, "#define CAL_MACHINES %d\n", MACH_COUNT); for (i = 0; i < MACH_COUNT; i++) { fprintf(f, "#define CAL_NR_%s %d\n#define CAL_AT_%s %d\n", N[i], NALGOS(i), N[i], k); k += NALGOS(i); }
  fprintf(f, "#define CAL_N %d\n#define CAL_OFF {", k); for (i = k = 0; i < MACH_COUNT; i++) { fprintf(f, "%d, ", k); k += NALGOS(i); } fprintf(f, "%d}\n#define CAL_TAB { \\\n", k);
  for (i = k = 0; i < MACH_COUNT; i++) { fprintf(f, "    /* %s */ ", N[i]); for (a = 0; a < NALGOS(i); a++, k++) fprintf(f, "%d,%s", cal_tab[k], a % 24 == 23 && a + 1 < NALGOS(i) ? " \\\n        " : ""); fputs(" \\\n", f); } fputs("}\n", f); fclose(f); }
static void btn(int b) { h1_button(b, 1); h1_frame(20); h1_button(b, 0); h1_frame(20); }
/* pattern n; 0 is a groove of all 8 tracks. extra 1: STAB, 2: FM RHODES chords on T7 */
static SeqPat *start(int n, int extra)
{ SeqPat *p; int t, s; static const int W[4] = {0, 2, 4, 6}; h1_init(44118); h1_speaker(0); h1_master(1000); eng_test_raw_tap(tap); if (getenv("MIXUP")) mix_up = pow(10, atof(getenv("MIXUP")) / 20);
  if (n) { btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); h1_key(W[n], 1); h1_frame(20); h1_key(W[n], 0); h1_frame(20); }
  p = (SeqPat *)seq_live_pat(n);
  if (!n) { static const char *r[4] = {"x...x...x...x...", "....x.......x...", "x.x.x.x.x.x.x.x.", "..x...x...x...x."};
    for (t = 0; t < 8; t++) for (s = 0; s < 16; s++) { SeqStep *q; int on = t < 4 ? r[t][s] == 'x' : t == 4 ? s % 4 == 3 || s == 6 : t == 5 ? s == 2 || s == 10 : t == 6 ? s == 7 : s % 4 == 1; if (!on) continue; q = seq_step_get_mut(p, t, s); q->flags = SQF_NOTE; q->vel = t < 4 ? 127 : 100; q->notes[0] = t == 4 ? 37 : 61; if (t >= 6) { q->notes[1] = 64; q->notes[2] = 68; } } }
  if (extra) { int fm = extra == 2; seq_track_set_inst(p, 6, fm ? MACH_FM : MACH_STAB, fm ? 4 : 1); p->trk[6].level = 82; for (s = 0; s < 16; s++) { int on = fm ? s == 2 || s == 10 : s % 4 == 2; SeqStep *q = seq_step_get(p, 6, s) || on ? seq_step_get_mut(p, 6, s) : 0; if (!q) continue; q->flags = on ? SQF_NOTE : 0; q->notes[0] = 61; q->notes[1] = fm ? 64 : 0; q->notes[2] = fm ? 68 : 0; q->notes[3] = 0; q->vel = 100; q->len = fm ? 20 : 4; q->ratchet = 1; } }
  if (getenv("GLUE")) { SeqChain *w = seq_chain_work(); w->master_glue = atoi(getenv("GLUE")); seq_chain_commit(); }
  return p; }
#define NF 160
#define NB 20
static void fft(double *re, double *im, int n) { int i, j = 0, k, m; for (i = 1; i < n; i++) { for (k = n >> 1; j & k; k >>= 1) j ^= k; j ^= k; if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
  for (m = 2; m <= n; m <<= 1) { double w = -2 * M_PI / m; for (k = 0; k < m / 2; k++) { double c = cos(w * k), s = sin(w * k); for (i = k; i < n; i += m) { int q = i + m / 2; double x = re[q] * c - im[q] * s, y = re[q] * s + im[q] * c; re[q] = re[i] - x; im[q] = im[i] - y; re[i] += x; im[i] += y; } } } }
static float EB[2][8][NF][NB];
static void bands(float o[NF][NB], int spk) { static double re[2048], im[2048]; Bq g = hp(250, .7071, 1), g2 = g; int f, i; static double X[MAXN]; for (i = 0; i < ns; i++) X[i] = spk ? bq(&g2, bq(&g, .5 * (KL[i] + KR[i]))) : 0;
  for (f = 0; f < NF; f++) { memset(o[f], 0, sizeof o[f]); if (f * 1024 + 2048 > ns) continue; for (i = 0; i < 2048; i++) { double w = .5 - .5 * cos(2 * M_PI * i / 2048); re[i] = w * (spk ? X[f * 1024 + i] : KL[f * 1024 + i]); im[i] = w * (spk ? 0 : KR[f * 1024 + i]); } fft(re, im, 2048);
    for (i = 1; i < 2047; i++) { int k = i < 1024 ? i : 2048 - i; double hz = k * FS / 2048, e = 21.4 * log10(1 + .00437 * hz); int b = (int)(e / 34. * NB); if (b < NB) o[f][b] += re[i] * re[i] + im[i] * im[i]; } } }
int main(int c, char **v)
{ int i, a, k, bad = 0, tot = 0; double pk; const char *m = c > 1 ? v[1] : "check"; if (getenv("ROLES") && *getenv("ROLES")) { char *q = getenv("ROLES"); for (i = 0; i < R_N; i++) RT[i] = strtod(q, &q), q++; }
  if (!strcmp(m, "gen") || !strcmp(m, "check") || !strcmp(m, "table")) { int gen = m[0] == 'g', pass; h1_init(44118); h1_speaker(0); eng_test_raw_tap(tap); run(.1, 0);
    for (pass = 0; pass < (gen ? 2 : 1); pass++) { double lo[R_N], hi[R_N], pm[R_N]; int nn[R_N] = {0}, capped = 0; double worst = 0; for (i = 0; i < R_N; i++) lo[i] = 99, hi[i] = pm[i] = -99; tot = bad = 0;
      levels();
      for (i = k = 0; i < MACH_COUNT; i++) for (a = 0; a < NALGOS(i); a++, k++) { int r = role(i, a); const char *by = 0; double l = lv[k].l, d; pk = lv[k].pk; tot++; if (r < 0 || l < -150) { bad++; printf("%s %s %d\n", r < 0 ? "NO ROLE" : "NOT MEASURED", insts[i]->name, a); continue; }
        d = RT[r] - l; if (d > PKMAX - pk) d = PKMAX - pk, by = "its peak"; if (d > UPMAX - cal_tab[k] * .25) d = UPMAX - cal_tab[k] * .25, by = "+9 dB"; if (d > RT[r] + OPENMAX - lv[k].open) d = RT[r] + OPENMAX - lv[k].open, by = "CUTOFF at 100"; if (by) capped++;
        if (gen && !pass) { int q = (int)floor(cal_tab[k] + d * 4 + (by ? 0 : .5)); cal_tab[k] = q < -127 ? -127 : q; continue; }
        if (m[0] == 't') printf("%s\t%d\t%s\t%s\t%.2f\t%.2f\t%.2f\t%.2f\n", insts[i]->name, a, h1_algo_name(i, a), RN[r], l, pk, cal_tab[k] * .25, lv[k].open);
        if (fabs(d) > .5) { bad++; if (m[0] != 't') printf("OFF %s %d %s: %.1f, role %s %.1f, peak %.1f, open %.1f, still %.1f to go\n", insts[i]->name, a, h1_algo_name(i, a), l, RN[r], RT[r], pk, lv[k].open, d); }
        if (by && m[0] != 't') printf("held by %s: %s %s %.1f (role %.1f)\n", by, insts[i]->name, h1_algo_name(i, a), l, RT[r]);
        worst = fmax(worst, fabs(d)); nn[r]++; lo[r] = fmin(lo[r], l); hi[r] = fmax(hi[r], l); pm[r] = fmax(pm[r], pk); }
      if (gen && !pass) { header(c > 2 ? v[2] : "cal_tab.h"); continue; }
      if (m[0] != 't') { for (i = 0; i < R_N; i++) printf("%-15s %3d sounds  role %.1f  measured %.1f .. %.1f  peak at most %.1f\n", RN[i], nn[i], RT[i], lo[i], hi[i], pm[i]); printf("LOUD: %d sounds, %d off by more than 0.5 dB, %d held lower by a limit\n", tot, bad, capped); } }
    return bad != 0; }
  if (!strcmp(m, "hear") || !strcmp(m, "pat")) { int n, ex, t, sp, f, b; for (n = 0; n < 4; n++) for (ex = 0; ex < (n ? 3 : 1); ex++) { if (fork() == 0) { SeqPat *p; double lu[8]; char nm[8][40];
      if (m[0] == 'p') { double g, mg = 1, q = 0; int h = 0, big = 0; SeqPat *pp = start(n, ex); if (c > 2) for (t = 0; t < 8; t++) pp->trk[t].level = atoi(v[2]); btn(H1_BTN_PLAY); run(4, 0); ns = 0; rec = 1; for (b = 0; b < 11000; b++) { h1_render(pcm, CTRL); g = eng_test_lim_g(); mg = fmin(mg, g); h += g < .9999; big += g < .7943; for (i = 0; i < 2 * CTRL; i++) q = fmax(q, fabs(pcm[i] / 8388608.)); } kw(); lu[0] = Lint(); 
        printf("P%d%s bus %.1f LUFS | out about %.1f, peak %.1f dBFS, limiter at most %.1f dB, working %.0f%% of the time, over 2 dB %.1f%%\n", n + 1, ex == 1 ? "+STAB" : ex == 2 ? "+FM  " : "     ", lu[0], lu[0] + 20 * log10(mix_up * .98), 20 * log10(q), 20 * log10(mg), h / 110., big / 110.); fflush(stdout); _exit(0); }
      for (t = 0; t < 8; t++) { int j; setenv("GLUE", "0", 1); p = start(n, ex); for (j = 0; j < 8; j++) if (j != t) p->trk[j].level = 0; snprintf(nm[t], 40, "%s", h1_algo_name(p->trk[t].inst, p->trk[t].algo)); btn(H1_BTN_PLAY); ns = 0; run(3.8, 1); kw(); lu[t] = Lint(); bands(EB[0][t], 0); bands(EB[1][t], 1); }
      printf("P%d%s", n + 1, ex == 1 ? "+STAB" : ex == 2 ? "+FM" : ""); for (t = 0; t < 8; t++) { if (lu[t] < -60) continue; printf(" | %s %.1f", nm[t], lu[t]); for (sp = 0; sp < 2; sp++) { double mx = 0, top = 0, bot = 0; for (f = 0; f < NF; f++) { double e = 0; for (b = 0; b < NB; b++) e += EB[sp][t][f][b]; mx = fmax(mx, e); }
          for (f = 0; f < NF; f++) { double e = 0; for (b = 0; b < NB; b++) e += EB[sp][t][f][b]; if (e < mx * .01 || e <= 0) continue; for (b = 0; b < NB; b++) { double S = EB[sp][t][f][b], N = 1e-6; for (i = 0; i < 8; i++) if (i != t) N += EB[sp][i][f][b]; top += pow(S + N, .23) - pow(N, .23); bot += pow(S + 1e-6, .23) - pow(1e-6, .23); } } printf(sp ? "/%.0f%%" : " %.0f%%", 100 * top / (bot + 1e-12)); } } puts(""); fflush(stdout); _exit(0); } else wait(0); }
    return 0; }
  return 2; }
