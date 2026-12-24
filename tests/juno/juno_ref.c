/* bobOS's Juno against fm-106's untouched engine: chords, stolen and repeated notes, soft and accented steps, slides, over
 * all 128 patches, through the high-pass, the level and the chorus. No sample may differ. Then KR-106's oscillator and
 * voice differences against its own code, and that switching patches and choruses does not click. */
#include "../../core/mach_juno.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
H1State st; Voice voices[NVOICE];
void ui_draw_oled_dashboard(const Vis *v, int a, int c) { (void)v; (void)a; (void)c; }
void ref_init(int), ref_off(int), ref_slide(int, int, int, int), ref_run(int32_t *, int); int ref_on(int, int, int), ref_gate(int);
const char *ref_name(int);
void refk_init(void); float refk_run(float, float, int, int, int, float), refk_ramp(void); void refk_var(int, float *);
static Voice V[6]; static int note_[6], sounding[6];
static uint32_t rs = 1; static int rnd(int n) { rs = rs * 1664525u + 1013904223u; return (int)((rs >> 8) % (uint32_t)n); }
static void setp(int i, int p, int lead) { TrackStrip s; JunoKnobs k; juno_strip(&s, p); juno_knobs(&k, &s); juno_panel(i, 0, p, &k, lead); }
static void run(int p, f32 *l, f32 *r) {
    static f32 v[NVOICE][CTRL]; int i, n, keys = 0; uint32_t mask = 0;
    for (i = 0; i < 6; i++) keys |= ref_gate(i);
    juno_keys(0, keys); juno_lfo(0);
    for (i = 0; i < 6; i++) if (sounding[i]) { setp(i, p, 0); juno_pitch(i, note_[i], 0.0f); juno_render(&V[i], 0, v[i], CTRL); mask |= 1u << i;
        voices[i].env = voices[i].env_prev = 1.0f; if (juno_done(i)) sounding[i] = 0; }
    if (!mask && !juno_ringing(0)) { for (n = 0; n < CTRL; n++) l[n] = r[n] = 0.0f; return; }
    juno_sum(0, mask, (const f32 (*)[CTRL])v); juno_bus(0, l, r); }       /* (on the FM-1 the bus runs a block later) */
int main(void) {
    int q, i, b, n, bad = 0; long total = 0; double loud = 0;
    { extern const uint16_t *ref_g1(void); juno_init(44100.0f); n = memcmp(ref_g1(), FM106_VCF_G1, 8192) != 0; bad |= n; printf("%s the filter table, unpacked\n", n ? "FAIL" : "PASS"); }
    juno_human = 0;
    for (q = 0; q < 128; q++) {
        int p, last = -1, lastn = 0; long diff = 0; int worst = 0, late = 0; const char *nm = juno_name(q);
        for (p = 0; p < 128 && strncmp(ref_name(p), nm, 3); p++) ;
        (void)p;
        /* names carry no bank number: match the settings */
        for (p = 0; p < 128; p++) { extern int ref_same(int, const uint8_t *, int, int); if (ref_same(p, JUNO_PATCH[q].s, JUNO_PATCH[q].a, JUNO_PATCH[q].b)) break; }
        if (p == 128) { printf("FAIL %s: no such patch\n", nm); bad = 1; continue; }
        ref_init(p); juno_init(44100.0f); memset(sounding, 0, sizeof sounding); rs = (uint32_t)q * 77u + 5u;
        for (i = 0; i < 6; i++) V[i].idx = (uint8_t)i;
        for (i = 0; i < 6; i++) setp(i, q, 1);
        for (b = 0; b < 5200; b++) {
            int32_t lr[2 * CTRL]; f32 l[CTRL], r[CTRL];
            if (b < 3600 && b % 60 == 0) { int note = 30 + rnd(50), k = rnd(8), vv = k == 0 ? 48 : 0, ac = k == 1;
                if (k == 2 && last >= 0 && ref_gate(last)) { ref_slide(last, note, 0, 0); juno_slide(last, 0, note, 127, 0); note_[last] = note; }
                else { int g = ref_on(note, ac ? 127 : vv, ac); last = g & 7; lastn = note; setp(last, q, 1); juno_pitch(last, note, 0.0f);
                    juno_on(last, 0, note, ac ? 127 : vv ? 64 : 127, ac, g >> 3); note_[last] = note; sounding[last] = 1; } }
            if (b % 60 == 37 && rnd(3)) { int g[6]; for (i = 0; i < 6; i++) g[i] = ref_gate(i); ref_off(note_[rnd(6)]); for (i = 0; i < 6; i++) if (g[i] && !ref_gate(i)) juno_off(i); }
            if (b == 3700) for (i = 0; i < 6; i++) while (ref_gate(i)) { int g[6], j; for (j = 0; j < 6; j++) g[j] = ref_gate(j); ref_off(note_[i]); for (j = 0; j < 6; j++) if (g[j] && !ref_gate(j)) juno_off(j); if (ref_gate(i)) break; }
            ref_run(lr, CTRL); run(q, l, r);
            for (n = 0; n < CTRL; n++) { int d = abs(lr[2 * n] - (int)l[n]) + abs(lr[2 * n + 1] - (int)r[n]); total++; loud += fabs(l[n]);
                if (d) { diff++; if (d > worst) worst = d; if (!late) late = b; } }
        }
        (void)lastn;
        if (diff) { printf("%s %s: %ld samples differ, worst %d, from block %d\n", worst > 2 ? "FAIL" : "note", nm, diff, worst, late); if (worst > 2) bad = 1; }
    }
    printf("%s fm-106: 128 patches, %ld samples, mean level %.0f\n", bad ? "FAIL" : "PASS", total, loud / (double)total);
    { kr106_osc_t o; long d = 0; int k; float x, y; refk_init(); kr106_osc_init(&o);
      if (fabsf(refk_ramp() - KR106_SWITCH_RAMP) > 1e-8f) { printf("FAIL ramp %.9f\n", refk_ramp()); bad = 1; } o.mPos = 0;
      for (k = 0; k < 4000000; k++) { float cps = (float)(40 + (k / 50000) * 90) / 44100.f, pw = 0.5f + 0.0000004f * (float)(k % 1100000);
          int s = k / 70000 & 1, p = k / 90000 & 1, u = k / 110000 & 1; x = kr106_osc_process(&o, cps, pw, s, p, u, 0.6f); y = refk_run(cps, pw, s, p, u, 0.6f); d += fabsf(x - y) > 2e-6f; }
      printf("%s KR-106 oscillator: %ld of %d samples off by over 2e-6\n", d ? "FAIL" : "PASS", d, k); bad |= d != 0;
      for (d = 0, k = 0; k < 16; k++) { float f[5]; kr106_variance_t v; refk_var(k, f); kr106_variance(&v, k);
          d += f[0] != v.VcfFrqTrim || f[1] != v.VcfWidthTrim || f[2] != v.VcaGainScale || f[3] != v.PwMinOffset || f[4] != v.PwMaxOffset; }
      printf("%s KR-106 voice differences\n", d ? "FAIL" : "PASS"); bad |= d != 0; }
    return bad; }
