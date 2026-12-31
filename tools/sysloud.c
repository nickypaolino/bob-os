/* SPDX-License-Identifier: GPL-3.0-only
 * tools/loud.c's player and meters: how a sound of any machine is played, K weighting (BS.1770), before the limiter,
 * LEVEL 82, sends off, default knobs. */
#include "internal.h"
#include "seq.h"
#include "h1.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void eng_test_raw_tap(void (*fn)(const f32 *l, const f32 *r, int n));
#define FS 44117.6471
#define MAXN 400000
static float Lb[MAXN], Rb[MAXN]; static double KL[MAXN], KR[MAXN];
static int ns, rec; static int32_t pcm[2 * CTRL];
static void tap(const f32 *l, const f32 *r, int n)
{ int i; if (rec) for (i = 0; i < n && ns < MAXN; i++) { Lb[ns] = l[i]; Rb[ns++] = r[i]; } }
static void run(double s, int on) { int b = (int)(s * FS / CTRL + 0.5); rec = on; while (b-- > 0) h1_render(pcm, CTRL); rec = 0; }
typedef struct { double b0, b1, b2, a1, a2, x, y; } Bq;
static double bq(Bq *q, double v) { double o = q->b0 * v + q->x; q->x = q->b1 * v - q->a1 * o + q->y; q->y = q->b2 * v - q->a2 * o; return o; }
static Bq shelf(void) { double K = tan(M_PI * 1681.974450955533 / FS), Q = 0.7071752369554196, V = pow(10, 3.999843853973347 / 20), B = pow(V, 0.4996667741545416), a = 1 + K / Q + K * K;
  Bq q = {(V + B * K / Q + K * K) / a, 2 * (K * K - V) / a, (V - B * K / Q + K * K) / a, 2 * (K * K - 1) / a, (1 - K / Q + K * K) / a, 0, 0}; return q; }
static Bq hp(double f, double Q, int norm) { double K = tan(M_PI * f / FS), a = 1 + K / Q + K * K, g = norm ? 1 / a : 1;
  Bq q = {g, -2 * g, g, 2 * (K * K - 1) / a, (1 - K / Q + K * K) / a, 0, 0}; return q; }
static double winmax(double sec) { int w = (int)(sec * FS), a, i; double best = 1e-12;
  if (w > ns) w = ns;
  for (a = 0; a + w <= ns; a += 441) { double e = 0; for (i = a; i < a + w; i++) e += KL[i] * KL[i] + KR[i] * KR[i]; if (e / w > best) best = e / w; }
  return -0.691 + 10 * log10(best); }
static int cut_to = -1;                          /* CUTOFF, or the sound's own */
static void load(int trk, int inst, int algo)
{ SeqPat *p; eng_post(EV_PANIC, 0); run(0.1, 0); p = seq_edit_pat(0);
  seq_track_set_inst(p, trk, inst == MACH_KICK ? MACH_SNARE : MACH_KICK, 0); seq_track_set_inst(p, trk, inst, algo);
  if (cut_to >= 0) p->trk[trk].strip.flt[0] = (uint8_t)cut_to;
  p->trk[trk].level = 82; p->trk[trk].rev_send = p->trk[trk].del_send = 0; p->trk[trk].pan = 0; seq_commit_pat(0); run(0.05, 0); }
static void hit(int on, int pt, int trk, int n, int v) { eng_post_sq(on, pt, trk, n, on ? v : 0); }
/* As played: a drum = one hit at 127; the bass = a one-bar line round C2; everything else = its chord held 0.7 s, four roots.
 * STAB makes its own chord from one key. Voice caps thin the triad themselves (SYNTH, FM mono presets play its last note). */
#define FMBASS (inst == MACH_FM && (algo < 4 || algo == 15))   /* LATELY, ORG, DONK, SUB GRIT, 2-STEP */
static void play(int inst, int algo)
{
  static const uint8_t bl[16] = {36,0,36,48,36,0,39,36,0,36,48,0,36,34,46,36}, rt[4] = {60,63,55,58};
  int trk = inst == MACH_JUNO ? 7 : inst == MACH_BASS ? 4 : 6, pt = PART(inst, algo), i, j; 
  load(trk, inst, algo); ns = 0;
  if (DR_IS(inst)) { hit(1, pt, trk, 60, 127); run(0.6, 1); hit(0, pt, trk, 60, 0); run(0.6, 0); }
  else if (inst == MACH_BASS || FMBASS) {
    int sh = (inst == MACH_BASS) ? ((algo >= 16 && algo <= 20) ? 24 : 12) : 12;
    for (i = 0; i < 16; i++) { if (bl[i]) hit(1, pt, trk, bl[i] + sh, 100); run(0.08, 1); if (bl[i]) hit(0, pt, trk, bl[i] + sh, 0); run(0.045, 1); }
  }
  else {
    int nn = 3, ch[4] = {0, 3, 7, 10};
    if (inst == MACH_JUNO) nn = 4;
    if (inst == MACH_STAB || (inst == MACH_FM && algo == 14)) nn = 1;     /* (DUB STAB too) */
    for (i = 0; i < 4; i++) { for (j = 0; j < nn; j++) hit(1, pt, trk, rt[i] + ch[j], 100); run(0.7, 1);
      for (j = 0; j < nn; j++) hit(0, pt, trk, rt[i] + ch[j], 0); run(0.2, 1); }
  }
  run(1.0, 0);
}
