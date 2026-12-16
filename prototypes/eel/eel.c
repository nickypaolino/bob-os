/* EEL (FM, the 17th instrument) prototype, host only: not part of the firmware build. 4 operators, 8 wirings, feedback on op 4,
 * 8 sounds with the FM-1's four knobs. Build and render:  cc -O2 eel.c -o eel -lm && ./eel OUTDIR
 * Porting: replace sn() with dsp.h's sine, Voice with h1's voice state, render() with the InstDef hooks. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100.0f
#define NSIN 1024
static float SIN[NSIN + 1];
static float sn(float ph) { float x = (ph - floorf(ph)) * NSIN; int i = (int)x; return SIN[i] + (SIN[i + 1] - SIN[i]) * (x - i); }

typedef struct { float ratio, level, a, d, s; } Op;    /* ratio to the note; level (carrier: volume, modulator: turns); attack, decay s; sustain */
typedef struct { const char *name; uint8_t algo; float fb, rel, gain, detune; Op op[4]; } Preset;

/* wirings (op 0..3 = ops 1..4; 4 feeds itself):
 * 0 4>3>2>1   1 (4+3)>2>1   2 4>1 + 3>2>1   3 4>3>1 + 2>1   4 4>3 | 2>1   5 4>(1,2,3)   6 4>3 | 2 | 1   7 all heard */
static const uint8_t MOD[8][4] = {   /* MOD[algo][op] = bit mask of the ops that modulate it */
    {2, 4, 8, 0}, {2, 12, 0, 0}, {10, 4, 0, 0}, {6, 0, 8, 0}, {2, 0, 8, 0}, {8, 8, 8, 0}, {0, 0, 8, 0}, {0, 0, 0, 0} };
static const uint8_t CAR[8] = {1, 1, 1, 1, 5, 7, 7, 15};

static const Preset P[8] = {
    /* name    algo  fb     rel   gain detune   op1 (ratio level a d s)        op2                              op3                               op4 */
    {"EPIANO", 4, 0.06f, 0.25f, 0.92f, .0015f, {{1, 1, .002f, 2.6f, 0}, {1, .22f, .002f, 1.1f, .12f}, {1, .45f, .002f, 1.8f, 0}, {14, .16f, .001f, .12f, 0}}},
    {"BELL",   4, 0.00f, 1.40f, 1.08f, .0007f, {{1, 1, .002f, 3.5f, 0}, {3.5f, .30f, .001f, 2.2f, 0}, {2, .45f, .002f, 2.0f, 0}, {7.07f, .22f, .001f, .9f, 0}}},
    {"BASS",   0, 0.18f, 0.08f, 0.63f, 0,      {{1, 1, .002f, 1.8f, .6f}, {1, .42f, .001f, .30f, .12f}, {2, .28f, .001f, .16f, 0}, {1, .15f, .001f, .09f, 0}}},
    {"PAD",    4, 0.10f, 0.90f, 1.10f, .0070f, {{1, 1, .45f, 2, .85f}, {1, .45f, .9f, 3, .55f}, {1, .35f, .60f, 2, .85f}, {3.01f, .10f, 1.3f, 3, .4f}}},
    {"LEAD",   2, 0.28f, 0.15f, 0.74f, .0025f, {{1, 1, .006f, 1.5f, .8f}, {2, .24f, .01f, .9f, .55f}, {3, .10f, .02f, .7f, .45f}, {1, .16f, .01f, 1, .7f}}},
    {"BRASS",  3, 0.22f, 0.14f, 1.06f, .0030f, {{1, 1, .045f, 1.4f, .8f}, {1, .24f, .090f, .7f, .60f}, {1, .18f, .060f, .9f, .55f}, {3, .09f, .110f, .5f, .3f}}},
    {"PLUCK",  1, 0.05f, 0.20f, 0.86f, .0010f, {{1, 1, .001f, .9f, 0}, {1, .45f, .001f, .22f, 0}, {3, .20f, .001f, .11f, 0}, {5, .15f, .001f, .06f, 0}}},
    {"DRUM",   0, 0.55f, 0.05f, 1.24f, 0,      {{1, 1, .001f, .28f, 0}, {.73f, .55f, .001f, .07f, 0}, {2.31f, .45f, .001f, .04f, 0}, {5.17f, .5f, .001f, .025f, 0}}},
};

typedef struct { int on, held, pre; float f, t, rt, ph[2][4], fbz[2], env[4], amp, last, click; } Voice;
#define NV 8
static Voice V[NV];
static float K[4] = {.5f, .5f, .5f, .5f};          /* RATIO DEPTH FEEDBK DECAY, 0..1; .5 = the preset as written */

static void on(int i, int pre, int note) { Voice *v = &V[i]; float l = v->on ? v->last : 0; memset(v, 0, sizeof *v); v->click = l; v->on = v->held = 1; v->pre = pre; v->f = 440.0f * powf(2.0f, (note - 69) / 12.0f); v->amp = 1; }
static void off(int i) { V[i].held = 0; }

static float render(Voice *v)
{
    const Preset *p = &P[v->pre];
    float out = 0, tdec = powf(4.0f, K[3] * 2 - 1), depth = K[1] < .5f ? 4 * K[1] * K[1] : K[1] * 2;
    static const float RZ[8] = {.25f, .5f, .75f, 1, 1.5f, 2, 3, 4};
    float mr = RZ[(int)(K[0] * 7.999f)], fb = fminf(fmaxf(p->fb + (K[2] - .5f) * .6f, 0), .7f);
    float bright = v->f > 500 ? 500 / v->f : 1;                  /* less modulation high up: less aliasing */
    float pitch = v->pre == 7 ? 1 + 2.5f * expf(-v->t / .03f) : 1;  /* the drum's pitch drop */
    int i, m, u, nu = p->detune > 0 ? 2 : 1;
    for (i = 0; i < 4; i++) {
        const Op *o = &p->op[i];
        float e = v->t < o->a ? v->t / o->a : o->s + (1 - o->s) * expf(-4.6f * (v->t - o->a) / (o->d * tdec));
        v->env[i] = e;
    }
    for (u = 0; u < nu; u++) {
        float y[4] = {0}, f = v->f * pitch * (1 + (u ? p->detune : -p->detune));
        for (i = 3; i >= 0; i--) {                                /* op 4 first: modulators before what they drive */
            int car = CAR[p->algo] >> i & 1;
            float pm = 0, r = p->op[i].ratio * (car ? 1 : mr);
            for (m = i + 1; m < 4; m++)
                if (MOD[p->algo][i] >> m & 1) pm += y[m] * p->op[m].level * depth * bright;
            if (i == 3) pm += v->fbz[u] * fb * bright;
            v->ph[u][i] += f * r / SR; v->ph[u][i] -= floorf(v->ph[u][i]);
            y[i] = sn(v->ph[u][i] + pm) * v->env[i];
            if (f * r > 16000) y[i] *= f * r > 20000 ? 0 : (20000 - f * r) / 4000;
            if (i == 3) v->fbz[u] = (v->fbz[u] + y[i]) * .5f;
            if (car) out += y[i] * p->op[i].level;
        }
    }
    if (!v->held) v->rt += 1 / SR;
    v->amp = v->held ? 1 : expf(-4.6f * v->rt / fmaxf(p->rel * tdec, .015f));
    v->t += 1 / SR;
    { int nc = 0; for (i = 0; i < 4; i++) nc += CAR[p->algo] >> i & 1; out *= p->gain * v->amp / (nu * (nc > 1 ? sqrtf((float)nc) * 1.2f : 1)); }
    { float m2 = 0; for (i = 0; i < 4; i++) if (CAR[p->algo] >> i & 1) m2 = fmaxf(m2, v->env[i]);
      if (v->amp < .001f || (m2 < .001f && v->t > .1f)) v->on = 0; }
    out += v->click; v->click *= .97f; v->last = out;
    return out;
}

/* ---- output --------------------------------------------------------------------------------- */
static int16_t *buf; static int len, cap; static float peak, dc, dcx;
static void run(float sec)
{
    int n = (int)(sec * SR), i, k;
    while (n--) {
        float s = 0, y;
        for (i = 0; i < NV; i++) if (V[i].on) s += render(&V[i]);
        y = s - dcx + .999f * dc; dcx = s; dc = y; s = y;        /* (h1's mixer blocks DC too) */
        s = tanhf(s * .35f * .9f);                                       /* soft limit */
        if (fabsf(s) > peak) peak = fabsf(s);
        k = (int)(s * 30000);
        if (len == cap) buf = realloc(buf, (cap = cap ? cap * 2 : 1 << 20) * sizeof *buf);
        buf[len++] = (int16_t)k;
    }
}
static void note(int pre, int n, float hold, float gap) { on(0, pre, n); run(hold); off(0); run(gap); }
static float loud(int pre, int n)
{
    int i; float s = 0;
    memset(V, 0, sizeof V); on(0, pre, n);
    for (i = 0; i < 8820; i++) { float x = render(&V[0]); s += x * x; }
    memset(V, 0, sizeof V);
    return 10 * log10f(s / 8820 + 1e-12f);
}
static void save(const char *dir, const char *name)
{
    char path[512]; FILE *f; uint32_t h[11] = {0x46464952, 0, 0x45564157, 0x20746d66, 16, 0x00010001, 44100, 88200, 0x00100002, 0x61746164, 0};
    snprintf(path, sizeof path, "%s/%s", dir, name); f = fopen(path, "wb"); if (!f) { perror(path); exit(1); }
    h[10] = len * 2; h[1] = 36 + len * 2; fwrite(h, 4, 11, f); fwrite(buf, 2, len, f); fclose(f); len = 0; memset(V, 0, sizeof V); dc = dcx = 0;
}

/* the period nearest the played note's, by autocorrelation, as cents off */
static float cents(int pre, int n)
{
    static float x[8192]; int i, L, best = 0; float want, b = -1e30f, c[3];
    memset(V, 0, sizeof V); on(0, pre, n); for (i = 0; i < 2000; i++) render(&V[0]); for (i = 0; i < 8192; i++) x[i] = render(&V[0]);
    want = SR / V[0].f;
    for (L = (int)(want * .7f); L <= (int)(want * 1.4f) + 1; L++) { float s = 0; for (i = 0; i < 4000; i++) s += x[i] * x[i + L]; if (s > b) b = s, best = L; }
    for (L = -1; L <= 1; L++) { float s = 0; for (i = 0; i < 4000; i++) s += x[i] * x[i + best + L]; c[L + 1] = s; }
    { float d = c[0] - 2 * c[1] + c[2], fr = d ? .5f * (c[0] - c[2]) / d : 0; return 1200 * log2f(want / (best + fr)); }
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    static const int ROOT[8] = {60, 72, 36, 55, 67, 58, 64, 43}, STEP[6] = {0, 3, 7, 12, 10, 7};
    int p, i, k;
    for (i = 0; i <= NSIN; i++) SIN[i] = sinf(6.2831853f * i / NSIN);
    printf("sound    peak   level dB   cents off (low / mid / high)\n");
    for (p = 0; p < 8; p++) {                                     /* 1: every sound, a line then a chord */
        peak = 0;
        for (i = 0; i < 6; i++) note(p, ROOT[p] + (p == 7 ? 0 : STEP[i]), p == 3 ? .7f : .22f, .06f);
        if (p != 7 && p != 2) { for (i = 0; i < 4; i++) on(i, p, ROOT[p] + (i == 0 ? 0 : i == 1 ? 3 : i == 2 ? 7 : 10)); run(1.4f); for (i = 0; i < 4; i++) off(i); }
        run(1.0f);
        printf("%-7s  %.2f   %6.1f", P[p].name, peak, loud(p, ROOT[p]));
        if (p != 7 && p != 1) { int L = len; printf("   %+5.1f / %+5.1f / %+5.1f", cents(p, ROOT[p] - 12), cents(p, ROOT[p]), cents(p, ROOT[p] + 12)); len = L; memset(V, 0, sizeof V); }
        if (p == 1) printf("   inharmonic by design");
        printf("\n");
    }
    save(dir, "eel_sounds.wav");
    for (p = 0; p < 3; p += 2)                                    /* 2: EPIANO then BASS, each knob at 0, half, full */
        for (k = 0; k < 4; k++) { for (i = 0; i < 3; i++) { K[k] = i * .5f; note(p, ROOT[p], .5f, .25f); } K[k] = .5f; run(.6f); }
    save(dir, "eel_knobs.wav");
    return 0;
}
