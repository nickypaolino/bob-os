/* FilM (core/inst_film.c, docs/rebuild/FILM_PLAN.md section 3): each of its eight sounds in the real engine.
 *   pitch   the played note's period, 3 octaves, the pitched sounds (not BELL, inharmonic; not DRUM, it drops)
 *   level   each sound's loudness (its loudest 50 ms, four notes) against the eight's mean, and the eight's against URCHIN's
 *   click   the largest sample step in the 3 ms after a note starts and after it is let go, against the steps
 *           of the sound itself
 *   free    a note let go frees its voice within 4 s (the sound's own release ends it)
 *   cpu     host time per voice of the dearest sound against URCHIN's dearest, best of 5 (TILT's was 1.52x)
 * With a directory argument it also writes film_sounds.wav and film_knobs.wav there (the prototype's two
 * renders, played through the engine). */
#include "gate_common.h"

#define FILM 14
#define URCHIN 7
static float buf[44100 * 4];

static void on(int n, int v) { h1_midi(0x90, (uint8_t)n, (uint8_t)v); }
static void off(int n) { h1_midi(0x80, (uint8_t)n, 0); }

static double rms(const float *x, int n)
{
    double s = 0;
    int i;
    for (i = 0; i < n; i++) s += (double)x[i] * x[i];
    return 10 * log10(s / n + 1e-20);
}

/* cents between the note and the period found by autocorrelation, near the note's */
static double cents_off(int note, int algo)
{
    double want = SRATE / (440.0 * pow(2.0, (note - 69) / 12.0)), b = -1e30, c[3], d, fr;
    int L, i, best = 0, W = 16384;
    gate_select(FILM, algo);
    on(note, 127);
    gate_render(buf, 0, 4410);
    gate_render(buf, 0, (uint32_t)(W + 2 * (int)want + 4));
    for (L = (int)(want * 0.8); L <= (int)(want * 1.25) + 1; L++) {
        double s = 0;
        for (i = 0; i < W; i++) s += (double)buf[i] * buf[i + L];
        if (s > b) b = s, best = L;
    }
    for (L = -1; L <= 1; L++) {
        double s = 0;
        for (i = 0; i < W; i++) s += (double)buf[i] * buf[i + best + L];
        c[L + 1] = s;
    }
    d = c[0] - 2 * c[1] + c[2];
    fr = d != 0 ? 0.5 * (c[0] - c[2]) / d : 0;
    return 1200 * log2(want / (best + fr));
}

/* how loud a sound is: the loudest 50 ms of each of four 1 s notes, power-averaged (a pluck and a pad alike) */
static double level(int inst, int algo)
{
    static const int PH[4] = {60, 64, 67, 72};
    int i, w;
    double e = 0;
    gate_select(inst, algo);
    for (i = 0; i < 4; i++) {
        double m = -200;
        on(PH[i], 127);
        gate_render(buf, 0, 44100);
        for (w = 0; w + 2205 <= 44100; w += 1102)
            if (rms(buf + w, 2205) > m) m = rms(buf + w, 2205);
        e += pow(10, m / 10);
        off(PH[i]);
        gate_render(buf, 0, 22050);
    }
    return 10 * log10(e / 4);
}

static double maxstep(const float *x, int n)
{
    double m = 0;
    int i;
    for (i = 1; i < n; i++)
        if (fabs(x[i] - x[i - 1]) > m) m = fabs(x[i] - x[i - 1]);
    return m;
}

static double cost(int inst, int algo)
{
    static const int N[4] = {48, 55, 60, 64};
    double best = 1e30, idle = 1e30, t;
    int r, i;
    for (r = 0; r < 5; r++) {
        gate_select(inst, algo);
        gate_render(0, 0, 2048);
        t = now_ns(); gate_render(0, 0, 22050); t = now_ns() - t;
        if (t < idle) idle = t;
        gate_select(inst, algo);
        for (i = 0; i < 4; i++) on(N[i], 127);
        gate_render(0, 0, 2048);
        t = now_ns(); gate_render(0, 0, 22050); t = now_ns() - t;
        if (t < best) best = t;
    }
    return (best - idle) / 4;
}

/* ---- the renders for the owner ---- */
static int16_t *pcm;
static int plen, pcap;
static void rec(double sec)
{
    int n = (int)(sec * SRATE);
    while (n > 0) {
        int k = n > 4096 ? 4096 : n, i;
        gate_render(buf, 0, (uint32_t)k);
        if (plen + k > pcap) pcm = realloc(pcm, (size_t)(pcap = (plen + k) * 2) * sizeof *pcm);
        for (i = 0; i < k; i++) pcm[plen++] = (int16_t)lrint(fmax(-1, fmin(1, buf[i] / CEIL)) * 32000);
        n -= k;
    }
}
static void wav(const char *dir, const char *name)
{
    char path[1024];
    uint32_t h[11] = {0x46464952, 0, 0x45564157, 0x20746d66, 16, 0x00010001, 44100, 88200, 0x00100002, 0x61746164, 0};
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!(f = fopen(path, "wb"))) { perror(path); return; }
    h[10] = (uint32_t)plen * 2; h[1] = 36 + h[10];
    fwrite(h, 4, 11, f); fwrite(pcm, 2, (size_t)plen, f); fclose(f);
    printf("INFO film:wrote %s (%.1f s)\n", path, plen / (double)SRATE);
    plen = 0;
}
static void renders(const char *dir)
{
    static const int ROOT[8] = {60, 72, 36, 55, 67, 58, 64, 43}, STEP[6] = {0, 3, 7, 12, 10, 7};
    int p, i, k;
    for (p = 0; p < 8; p++) {                    /* every sound: a line, then a chord (as eel.c) */
        gate_select(FILM, p);
        for (i = 0; i < 6; i++) {
            int n = ROOT[p] + (p == 7 ? 0 : STEP[i]);
            on(n, 127); rec(p == 3 ? .7 : .22); off(n); rec(.06);
        }
        if (p != 7 && p != 2) {
            for (i = 0; i < 4; i++) on(ROOT[p] + (i == 0 ? 0 : i == 1 ? 3 : i == 2 ? 7 : 10), 127);
            rec(1.4);
            for (i = 0; i < 4; i++) off(ROOT[p] + (i == 0 ? 0 : i == 1 ? 3 : i == 2 ? 7 : 10));
        }
        rec(1.0);
    }
    wav(dir, "film_sounds.wav");
    for (p = 0; p < 3; p += 2)                   /* EPIANO then BASS, each knob at 0, half, full */
        for (k = 0; k < 4; k++) {
            gate_select(FILM, p);
            for (i = 0; i < 3; i++) {
                h1_control_set(H1_ENC_K1 + k, i * 50);
                gate_render(buf, 0, 2048);
                on(ROOT[p], 127); rec(.5); off(ROOT[p]); rec(.25);
            }
            rec(.6);
        }
    wav(dir, "film_knobs.wav");
}

int main(int argc, char **argv)
{
    static const int NOTE[3] = {48, 60, 72};
    double lv[8], mean = 0, um = 0, worst, fc = 0, uc = 0;
    int a, i;
    char it[64];

    gate_result(insts[FILM] == &inst_film && NALGOS(FILM) == 8, "film", "in_tilts_slot", "ok", insts[FILM] == &inst_film);

    for (a = 0; a < 8; a++) {                    /* pitch */
        if (a == 1 || a == 7) continue;
        worst = 0;
        for (i = 0; i < 3; i++) {
            double c = fabs(cents_off(NOTE[i] - (a == 2 ? 12 : 0), a));
            if (c > worst) worst = c;
        }
        snprintf(it, sizeof it, "pitch/%s", inst_film.algo[a]);
        gate_result(worst <= 5.0, "film", it, "cents", worst);
    }

    for (a = 0; a < 8; a++) { lv[a] = level(FILM, a); mean += lv[a] / 8; }
    for (a = 0; a < 8; a++) um += level(URCHIN, a) / 8;
    for (a = 0; a < 8; a++) {
        printf("INFO film:level %s %.2f dBFS\n", inst_film.algo[a], lv[a]);
        snprintf(it, sizeof it, "level/%s", inst_film.algo[a]);
        gate_result(fabs(lv[a] - mean) <= 1.5, "film", it, "dB_from_mean", fabs(lv[a] - mean));
    }
    gate_result(fabs(mean - um) <= 2.0, "film", "level/against_URCHIN", "dB", fabs(mean - um));
    printf("INFO film:level mean %.2f dBFS, URCHIN %.2f dBFS\n", mean, um);

    for (a = 0; a < 8; a++) {                    /* clicks at the start and the end of a note */
        double steady, s_on, s_off;
        int at = 132;                            /* 3 ms */
        gate_select(FILM, a);
        on(60, 127);
        gate_render(buf, 0, 22050);
        s_on = maxstep(buf, at);
        steady = maxstep(buf, 22050);
        off(60);
        gate_render(buf, 0, (uint32_t)at);
        s_off = maxstep(buf, at);
        snprintf(it, sizeof it, "click/%s", inst_film.algo[a]);
        gate_result(s_off <= steady * 1.05 + 1e-6 && s_on <= steady * 1.05 + 1e-6, "film", it, "step_over_sound", fmax(s_on, s_off) / (steady + 1e-9));
    }

    for (a = 0; a < 8; a++) {                    /* a let-go note frees its voice */
        int k = 0;
        gate_select(FILM, a);
        for (i = 0; i < 4; i++) on(60 + 3 * i, 127);
        gate_render(buf, 0, 22050);
        for (i = 0; i < 4; i++) off(60 + 3 * i);
        while (eng_active_voices() > 0 && k < 4 * 44100) { gate_render(0, 0, 441); k += 441; }
        snprintf(it, sizeof it, "free/%s", inst_film.algo[a]);
        gate_result(eng_active_voices() == 0, "film", it, "seconds", k / 44100.0);
    }

    for (a = 0; a < 8; a++) { double c = cost(FILM, a); if (c > fc) fc = c; }
    for (a = 0; a < 8; a++) { double c = cost(URCHIN, a); if (c > uc) uc = c; }
    gate_result(fc <= 1.5 * uc, "film", "cpu/dearest_against_URCHIN", "ratio", fc / uc);
    printf("INFO film:cpu host ns per voice-second FILM %.0f URCHIN %.0f (dearest sounds)\n", fc / 0.5, uc / 0.5);

    if (argc > 1)
        renders(argv[1]);
    return 0;
}
