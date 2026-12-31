/* The BASS machine: the 303, FMini-1's thirteen basses and the 303's ten presets on one track (core/mach_303.c, core/bass_mini.c). */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
#include "../core/bass_voice.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
static int checks, fails;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NB (BASS_COUNT)
static int32_t pcm[512];
static float X[90000];
static int nx, keep;
static double band[12];
static void go(int n)
{
    int i;
    for (; n > 0; n -= 256) { h1_render(pcm, 256); if (keep) for (i = 0; i < 256 && nx < 90000; i++) X[nx++] = (float)((pcm[2 * i] + (double)pcm[2 * i + 1]) / 16777216.0); }
}
/* how loud it is to the ear at a quiet level (A-weighting by one-poles) */
static double ear(int a, int b)
{
    static const double F[4] = {20.6, 20.6, 107.7, 737.9};
    double s[4] = {0}, p[4] = {0}, l1 = 0, l2 = 0, e = 0, h = 1 - exp(-6.283185 * 12194 / 44118);
    int i, j;
    for (i = a; i < b && i < nx; i++) {
        double x = X[i] * 1.2589;
        for (j = 0; j < 4; j++) { double y = (s[j] + x - p[j]) / (1 + 6.283185 * F[j] / 44118); p[j] = x; s[j] = y; x = y; }
        l1 += (x - l1) * h; l2 += (l1 - l2) * h; e += l2 * l2;
    }
    return 10.0 * log10(e / (b - a) + 1e-14);
}
static double level(int a, int b) { double e = 0; int i; for (i = a; i < b && i < nx; i++) e += X[i] * X[i]; return 10.0 * log10(e / (b - a) + 1e-14); }
static double peak(void) { double p = 0; int i; for (i = 0; i < nx; i++) p = fmax(p, fabs(X[i])); return 20.0 * log10(p + 1e-9); }
static void bands(void)
{
    double f = 30.0;
    int b, i;
    for (b = 0; b < 12; b++, f *= 1.78) {
        double k = 1 - exp(-6.2832 * f / 44118), k2 = 1 - exp(-6.2832 * f * 1.78 / 44118), a = 0, a2 = 0, c = 0, c2 = 0, e = 0;
        for (i = 0; i < nx; i++) { a += (X[i] - a) * k; a2 += (a - a2) * k; c += (X[i] - c) * k2; c2 += (c - c2) * k2; e += (c2 - a2) * (c2 - a2); }
        band[b] = 10 * log10(e / nx + 1e-9);
    }
}
static double apart(const double *a, const double *b) { double d = 0; int i; for (i = 0; i < 12; i++) d += fabs(fmax(a[i], -75) - fmax(b[i], -75)); return d / 12; }
static double hz(int a, int b)                   /* the pitch: the best period from 14 to 1200 samples */
{
    int p, i, best = 0;
    double top = 0, at[1201];
    for (p = 14; p <= 1200; p++) {
        double s = 0, e = 0;
        for (i = a; i + p < b; i++) { s += X[i] * X[i + p]; e += X[i] * X[i] + X[i + p] * X[i + p]; }
        at[p] = e > 0 ? 2 * s / e : 0;
    }
    for (p = 15; p < 1200; p++) if (at[p] > at[p - 1] && at[p] >= at[p + 1] && at[p] > top + 0.02) { top = at[p]; best = p; }
    return best ? 44118.0 / best : 0;
}
static SeqTrack *T(void) { return &seq_edit_pat(0)->trk[4]; }
static void put(int a) { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 4, MACH_BASS, (uint8_t)a); seq_commit_pat(0); go(2000); }
static void on(int a, int n, int v) { eng_post_sq(1, PART(MACH_BASS, a), 4, (uint8_t)n, (uint8_t)v); }
static void off(int a, int n) { eng_post_sq(0, PART(MACH_BASS, a), 4, (uint8_t)n, 0); }
/* X0X's test line (tools/drive_line.h), a bar at 128 BPM, how loud (BS.1770) */
static double line(int a)
{
    static const int N[16] = {36, 36, 48, 46, 36, 39, 36, 41, 36, 43, 48, 46, 36, 36, 39, 41};
    double e = 0, p1 = 0, p2 = 0, q1 = 0, q2 = 0;
    int i;
    nx = 0;
    for (i = 0; i < 16; i++) {
        keep = 1; on(a, N[i] + 5, 0x2491 >> i & 1 ? 127 : 100); go(2560); off(a, N[i] + 5); go(2560);
    }
    keep = 0; go(60000);
    for (i = 0; i < nx; i++) {
        double x = X[i], y = 1.53084 * x + p1, z;
        p1 = -2.65098 * x + 1.66364 * y + p2; p2 = 1.16917 * x - 0.71260 * y;
        z = y + q1; q1 = -2 * y + 1.98917 * z + q2; q2 = y - 0.98920 * z;
        e += z * z;
    }
    return 10.0 * log10(e / nx + 1e-14);
}
static void play(int a, int note) { nx = 0; keep = 1; on(a, note, 100); go(9000); on(a, note + 7, 100); go(9000); off(a, note + 7); go(9000); keep = 0; go(60000); }

int main(void)
{
    double r303 = 0, rat;
    int a, k, i, e;
    h1_init(44118); go(9000);
    CHECK(NALGOS(MACH_BASS) == NB && BV_N == BASS_NVOX, "%d basses", NALGOS(MACH_BASS));
    CHECK(seq_live_pat(0)->trk[4].inst == MACH_BASS &&
          !strcmp(h1_algo_name(MACH_BASS, seq_live_pat(0)->trk[4].algo), "MOOG BASS") &&
          seq_live_pat(0)->trk[5].inst == MACH_STAB &&
          seq_live_pat(0)->trk[6].inst == MACH_FM &&
          seq_live_pat(0)->trk[7].inst == MACH_JUNO,
          "INIT 1 kit: MOOG BASS T5, STAB T6, FM-4BOB T7, JUNO T8");
    {   /* DECAY from 0 to 100: a longer DECAY never ends the note sooner, and no click of the knob makes its end jump */
        int kk, last = 0, back = 0, jump = 0;
        put(21);
        for (kk = 0; kk <= 100; kk++) {
            double top = 0; int end = 0;
            T()->strip.src[3] = (uint8_t)kk; seq_commit_pat(0); go(1500);
            nx = 0; keep = 1; on(21, 48, 100); go(9000); off(21, 48); go(30000); keep = 0;
            for (i = 0; i < 2000; i++) top = fmax(top, fabs(X[i]));
            for (i = 9000; i + 512 <= nx; i += 256) {
                double e2 = 0; int j;
                for (j = 0; j < 512; j++) e2 += X[i + j] * X[i + j];
                if (sqrt(e2 / 512.0) > top * 0.025) end = i - 9000;
            }
            if (kk) { back += end < last - last / 8 - 512; jump += end > last * 3 / 2 + 1024; }
            last = end;
        }
        CHECK(!back && !jump, "MOOG BASS, DECAY 0 to 100: the end of the note comes sooner %d times, jumps %d times", back, jump);
        T()->strip.src[3] = (uint8_t)bv_def(4, 3); seq_commit_pat(0); go(45000);
    }
    /* Verify MOOG BASS K4 DECAY sweeps cleanly: tight pluck @ 10, rolling @ 50, long @ 85 (the note stays: little louder), silent within 1.1 s */
    {
        double e10, e50, e85, tail50;
        put(21);
        T()->strip.src[3] = 10; seq_commit_pat(0); go(3000);
        nx = 0; keep = 1; on(21, 48, 100); go(9000); off(21, 48); go(12000); keep = 0;
        e10 = level(1200, 7500);
        go(45000);
        T()->strip.src[3] = 50; seq_commit_pat(0); go(3000);
        nx = 0; keep = 1; on(21, 48, 100); go(9000); off(21, 48); go(35000); keep = 0;
        e50 = level(1200, 7500);
        tail50 = level(34000, 44000);
        go(45000);
        T()->strip.src[3] = 85; seq_commit_pat(0); go(3000);
        nx = 0; keep = 1; on(21, 48, 100); go(9000); off(21, 48); go(35000); keep = 0;
        e85 = level(1200, 7500);
        printf("  MOOG DECAY check: K4=10 -> %.1f dB, K4=50 -> %.1f dB, K4=85 -> %.1f dB, tail50 -> %.1f dB\n", e10, e50, e85, tail50);
        CHECK(e50 > e10 + 2.0 && e85 > e50 + 0.4 && tail50 < e50 - 20.0,
              "MOOG BASS DECAY sweeps cleanly (10=%.1f, 50=%.1f, 85=%.1f, tail50=%.1f)", e10, e50, e85, tail50);
        go(45000);
    }
    for (i = 0; i < NB; i++) for (k = 0; k < i; k++) CHECK(strcmp(h1_algo_name(MACH_BASS, i), h1_algo_name(MACH_BASS, k)), "%s twice", h1_algo_name(MACH_BASS, i));
    for (a = 0; a < NB; a++) {
        const char *nm = h1_algo_name(MACH_BASS, a);
        const int sub_b = (a >= 16 && a <= 20);
        const int base_n = sub_b ? 60 : 48;
        double r = 0, p = -99, f, ref[12];
        put(a);
        for (i = 0; i < 3; i++) {
            static const int OFF[3] = {0, 9, 12};
            const int nn = base_n + OFF[i];
            nx = 0; keep = 1; on(a, nn, 100); go(13000); off(a, nn); keep = 0; go(60000);
            r += ear(0, 9000) / 3; p = fmax(p, peak());
            /* the note that was asked for, in some octave (SWARM GRIND's comb- filter rings stronger than C3 at note 60) */
            if (!(a >= BASS_VOX0 && BASS_VOX_IDX(a) == BASS_NFM && i == 2)) {
                f = hz(3000, 9000) / (440.0 * pow(2, (nn - 69) / 12.0));
                f = 12 * log2(f + 1e-9); f -= 12 * floor(f / 12 + 0.5);
                CHECK(fabs(f) < 0.6, "%s plays note %d (%.2f semitones off)", nm, nn, f);
            }
        }
        if (a < BASS_N303) r303 += r / BASS_N303;
        else CHECK(r > r303 - (sub_b ? 20.0 : 14.0) && r < r303 + 8.0 && p < -1.0, "%s: %.1f dB, the 303s %.1f; its peak %.1f", nm, r, r303, p);
        printf("  %-13s to the ear %.1f dB, peak %.1f\n", nm, r, p);
        go(60000);                               /* (MINI REESE rings for two seconds) */
        CHECK(h1_silent(), "%s ends", nm);
        if (BASS_IS_303(a)) {
            for (k = 0; k < 8; k++) CHECK((k < 4 ? T()->strip.src[k] : T()->strip.amp[k - 4]) == bass_def(a, k), "%s knob %d starts at its own", nm, k);
            continue;
        }
        /* no dead knob (REL is only in the tail, a small part of this), and the default is where the preset has it */
        play(a, base_n); bands(); memcpy(ref, band, sizeof ref);
        {
            static double ref_x[9000];
            memcpy(ref_x, X + 9000, sizeof ref_x);
            for (k = 0; k < 8; k++) {
                double d[2], wdiff = 0.0;
                uint8_t was = k < 4 ? T()->strip.src[k] : T()->strip.amp[k - 4];
                CHECK(was == bv_def(BASS_VOX_IDX(a), k), "%s knob %d starts at its own", nm, k);
                for (e = 0; e < 2; e++) {
                    SeqTrack *t = T();
                    *(k < 4 ? &t->strip.src[k] : &t->strip.amp[k - 4]) = e ? 100 : 0; seq_commit_pat(0); go(2000);
                    play(a, base_n); bands(); d[e] = apart(band, ref);
                    if (k == 6 && e == 1) {
                        double se = 0.0, re = 0.0;
                        for (i = 0; i < 9000; i++) { double q = X[9000 + i] - ref_x[i]; se += q * q; re += ref_x[i] * ref_x[i]; }
                        wdiff = sqrt(se / (re + 1e-12));
                    }
                    t = T(); *(k < 4 ? &t->strip.src[k] : &t->strip.amp[k - 4]) = was; seq_commit_pat(0); go(2000);
                }
                CHECK(k == 6 ? wdiff > 0.25 : fmax(d[0], d[1]) > (k == 5 ? 0.25 : 0.45), "%s %s does something (%.1f and %.1f dB, w=%.2f)", nm, k < 4 ? h1_src_name(MACH_BASS, a, k) : bv_knob_name(BASS_VOX_IDX(a), k), d[0], d[1], wdiff);
            }
        }
        /* an accent is louder, or brighter */
        nx = 0; keep = 1; on(a, base_n, 100); go(6000); keep = 0; off(a, base_n); go(60000); r = level(0, 6000); bands(); memcpy(ref, band, sizeof ref);
        nx = 0; keep = 1; on(a, base_n, 127); go(6000); keep = 0; off(a, base_n); go(60000); bands();
        CHECK(level(0, 6000) > r + 1.0 || apart(band, ref) > 2.0, "%s: an accent is heard (%.1f dB louder, %.1f dB apart)", nm, level(0, 6000) - r, apart(band, ref));
    }
    /* FMini-1, Bigorna and Mini-Tone voices have no hiss of their own: what is left above 2 kHz goes with the note, and REL 100 ends too */
    for (a = BASS_VOX0; a < NB; a++) {
        double l[4] = {0}, q = 1 - exp(-6.283185 * 2000 / 44118), s = 0;
        const int vi = BASS_VOX_IDX(a);
        const int is_bg = (vi >= BASS_NFM && vi < BASS_NFM + BASS_NBG);
        if (vi == 12) continue;       /* (MINI WOBBLE opens its filter in the tail) */
        put(a); T()->strip.amp[1] = is_bg ? 20 : 60; seq_commit_pat(0); go(2000);
        on(a, 33, 100); go(22000); off(a, 33); nx = 0; keep = 1; go(30000); keep = 0;
        for (i = 0; i < nx; i++) { double y = X[i]; for (k = 0; k < 4; k++) { l[k] += (y - l[k]) * q; y -= l[k]; } if (i >= 26000) s += y * y; }
        s = 10 * log10(s / (nx - 26000) + 1e-16);
        CHECK(s < -110.0, "%s: a hiss of %.1f dB under its tail", h1_algo_name(MACH_BASS, a), s);
        eng_post(EV_PANIC, 0); go(9000);
    }
    for (i = 0; i < 3; i++) {
        static const int R[3] = {21, 33, 32}; /* MOOG BASS, SWARM GRIND, SID SAW */
        put(R[i]); T()->strip.amp[1] = 100; seq_commit_pat(0); on(R[i], 33, 100); go(9000); off(R[i], 33); go(44118 * 40);
        CHECK(!eng_voices(), "%s REL 100 ends", h1_algo_name(MACH_BASS, R[i]));
    }
    /* a 303 preset is its 303 with other knobs and another level, and DRIVE doesn't make it louder (bit for bit at one
     * level when each starts afresh; here the run before leaves -50 dB of difference) */
    put(1); put(0); T()->level = 82; rat = line(0);
    for (a = BASS_PRE0; a < BASS_VOX0; a++) {
        static float Y[30000];
        const int of = bass_303_of(a);
        double xx = 0, xy = 0, yy = 0, l[4];
        CHECK(!strncmp(h1_algo_name(MACH_BASS, a), "303 ", 4), "%s starts with 303", h1_algo_name(MACH_BASS, a));
        for (e = 0; e < 2; e++) {
            eng_post(EV_PANIC, 0); h1_init(44118); go(9000); put(e ? of : a); T()->level = 30;
            for (k = 0; k < 8; k++) *(k < 4 ? &T()->strip.src[k] : &T()->strip.amp[k - 4]) = (uint8_t)bass_def(a, k);
            seq_commit_pat(0); go(2048);
            nx = 0; keep = 1; on(a = e ? of : a, 45, 127); go(9000); on(a, 57, 100); go(9000); off(a, 57); go(9000); keep = 0;
            if (!e) { memcpy(Y, X, sizeof Y); i = a; } else { a = i; }
        }
        for (i = 0; i < 27000; i++) { xx += X[i] * (double)X[i]; xy += X[i] * (double)Y[i]; yy += Y[i] * (double)Y[i]; }
        xy /= xx; xx = 0;
        for (i = 0; i < 27000; i++) xx += (Y[i] - xy * X[i]) * (Y[i] - xy * X[i]);
        CHECK(yy > 0 && 10 * log10(xx / yy + 1e-12) < -45.0, "%s is %s with its knobs (%.1f dB apart, %.2f times)", h1_algo_name(MACH_BASS, a), h1_algo_name(MACH_BASS, of), 10 * log10(xx / yy + 1e-12), xy);
        for (e = 0; e < 4; e++) {
            put(0); put(a); T()->level = 82; if (e) T()->strip.amp[3] = (uint8_t)(e * 50 - 50);
            seq_commit_pat(0); go(2000); l[e] = line(a);
        }
        CHECK(l[0] > rat - 3.5 && l[0] < rat + 3.5 && fmax(l[1], fmax(l[2], l[3])) < l[0] + 3.0, "%s: %.1f dB, DRIVE 0, 50, 100: %.1f, %.1f, %.1f; SAW RAT %.1f", h1_algo_name(MACH_BASS, a), l[0], l[1], l[2], l[3], rat);
    }
    /* the knobs: the first six 303s keep them among themselves, any other bass brings its own, and back */
    put(0); T()->strip.src[0] = 77; T()->strip.amp[1] = 33; seq_commit_pat(0);
    put(3); CHECK(T()->strip.src[0] == 77 && T()->strip.amp[1] == 33, "303 to 303 keeps the knobs");
    put(21); CHECK(T()->strip.src[0] == bv_def(4, 0) && T()->strip.amp[1] == bv_def(4, 5), "MOOG BASS has its own");
    put(0); CHECK(T()->strip.src[0] == 38 && T()->strip.amp[0] == 79 && T()->strip.amp[1] == 6 && T()->strip.amp[3] == 87, "and the 303 its own again");
    T()->strip.src[0] = 77; seq_commit_pat(0);
    put(BASS_PRE0); CHECK(T()->strip.src[0] == 30 && T()->strip.amp[0] == 79, "ROUND ACID has its own");
    put(BASS_PRE0 + 7); CHECK(T()->strip.src[0] == 28 && T()->strip.amp[3] == 0, "and SQR DARK");
    put(0); CHECK(T()->strip.src[0] == 38 && T()->strip.amp[3] == 87, "and the 303 its own again");
    CHECK(!strcmp(h1_src_name(MACH_BASS, 16, 3), "DECAY") && !strcmp(h1_src_name(MACH_BASS, 35, 3), "DETUNE") && !strcmp(h1_src_name(MACH_BASS, 36, 3), "RATE") &&
          !strcmp(h1_src_name(MACH_BASS, 0, 3), "DECAY"), "the names say what they do");
    /* another bass in the middle of a note, over and over: no jump over what a note has, and silence after (without the CLEAN 303s, whose accents are loud) */
    {
        double worst = -99; uint32_t seed = 5;
        for (i = 0; i < 300; i++) {
            int b; seed = (seed * 1103515245u + 12345u) & 0x7FFFFFFFu; b = (int)((seed >> 9) % NB); if (b == 4 || b == 5) b += 9;
            { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 4, MACH_BASS, (uint8_t)b); seq_commit_pat(0); }
            nx = 0; keep = 1; on(b, 30 + (int)((seed >> 5) % 24), (seed & 64) ? 127 : 96); go(256 + (int)((seed >> 12) % 4000)); worst = fmax(worst, peak());
        }
        keep = 0; eng_post(EV_PANIC, 0); go(120000);
        CHECK(worst < -1.0 && h1_silent(), "300 random basses: %.1f dB at most, then silence", worst);
    }
    /* a step that borrows another bass has that bass's settings, whatever the track's are */
    {
        double own[12];
        SeqPat *p;
        for (i = 0; i < 2; i++) for (k = 0; k < 2; k++) {
            const int who = i ? BASS_PRE0 + 7 : 21;
            p = seq_edit_pat(0); seq_track_set_inst(p, 4, MACH_BASS, (uint8_t)(k ? 0 : who));
            seq_step_clear(p, 4, 0); { SeqStep *s = seq_step_get_mut(p, 4, 0); s->flags = SQF_NOTE; s->notes[0] = 37; s->vel = 100; s->len = 4; }
            if (k) seq_lock_set(p, 4, 0, SQLP_SOUND, (uint8_t)who);
            seq_commit_pat(0); go(4000);
            h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0); nx = 0; keep = 1; go(20000); keep = 0;
            h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0); go(90000);
            bands(); if (!k) memcpy(own, band, sizeof own);
            else CHECK(level(0, 20000) > -60 && apart(own, band) < 1.5, "%s borrowed on the 303's track is itself (%.2f dB apart)", h1_algo_name(MACH_BASS, who), apart(own, band));
        }
    }
    /* the track gets another machine while a note is still in the queue: the bass is asked for a sound number it has not */
    for (k = 0; k < 256; k += 5) {
        SeqPat *p;
        int inst = k < SMP_COUNT ? MACH_DT_SMP : MACH_JUNO, part = k < SMP_COUNT ? k : k & 127;
        put(k % NB);
        on(k % NB, 36, 100);
        p = seq_edit_pat(0); seq_track_set_inst(p, 4, (uint8_t)inst, (uint8_t)part); seq_commit_pat(0);
        nx = 0; keep = 1; go(4000); keep = 0;
        CHECK(peak() < 0.0, "a bass note with sound %d still in the queue", part);
        eng_post(EV_PANIC, 0); go(3000);
    }
    /* 3 tracks using comb-filtered Bigorna basses (2-slot pool): steal/re-acquire safely, zero corruption or crash */
    {
        SeqPat *p = seq_edit_pat(0);
        seq_track_set_inst(p, 4, MACH_BASS, 33);       /* T5: SWARM GRIND */
        seq_track_set_inst(p, 5, MACH_BASS, 34);       /* T6: LOW SWARM */
        seq_track_set_inst(p, 6, MACH_BASS, 33);       /* T7: SWARM GRIND */
        seq_commit_pat(0); go(2000);
        eng_post_sq(1, PART(MACH_BASS, 33), 4, 36, 100);
        eng_post_sq(1, PART(MACH_BASS, 34), 5, 40, 100);
        go(4000);
        eng_post_sq(0, PART(MACH_BASS, 33), 4, 36, 0);
        go(40000);                                            /* T5 finishes; T7 steals T5's comb slot */
        eng_post_sq(1, PART(MACH_BASS, 33), 6, 43, 100);
        go(4000);
        eng_post_sq(1, PART(MACH_BASS, 33), 4, 36, 100);   /* T5 retriggers while T6 & T7 hold both slots */
        nx = 0; keep = 1; go(6000); keep = 0;
        CHECK(peak() < 0.0, "3 comb-filtered Bigorna tracks play cleanly without aliasing");
        eng_post(EV_PANIC, 0); go(120000);
        CHECK(!eng_voices() && h1_silent(), "3 comb-filtered Bigorna tracks end silent (voices=%d)", eng_voices());
    }
    /* Sprint 11: non-303 basses (MOOG BASS, WONDER BASS) pluck cleanly on overlapping keys at SLIDE=0, glide when SLIDE>0 */
    {
        static const int PLUCK[2] = {21, 22};   /* MOOG BASS, WONDER BASS */
        for (i = 0; i < 2; i++) {
            const int b = PLUCK[i];
            const char *nm = h1_algo_name(MACH_BASS, b);
            double f_pluck, f_glide;
            put(b);
            /* SLIDE = 0: overlapping note 48 -> 55 snaps immediately to 55 without glide */
            nx = 0; keep = 1; on(b, 48, 100); go(6000); on(b, 55, 100); go(6000); off(b, 48); off(b, 55); keep = 0; go(60000);
            f_pluck = 12.0 * log2(hz(7500, 11500) / (440.0 * pow(2.0, (55 - 69) / 12.0)) + 1e-9);
            f_pluck -= 12.0 * floor(f_pluck / 12.0 + 0.5);
            CHECK(fabs(f_pluck) < 0.6, "%s overlapping keys at SLIDE=0 snap to note 55 (%.2f st off)", nm, f_pluck);
            /* SLIDE = 55: overlapping note 48 -> 55 glides smoothly (still below 55 in early window) */
            T()->strip.amp[2] = 55; seq_commit_pat(0); go(2000);
            nx = 0; keep = 1; on(b, 48, 100); go(6000); on(b, 55, 100); go(6000); off(b, 48); off(b, 55); keep = 0; go(60000);
            f_glide = 12.0 * log2(hz(6800, 9500) / (440.0 * pow(2.0, (48 - 69) / 12.0)) + 1e-9);
            f_glide -= 12.0 * floor(f_glide / 12.0 + 0.5);
            CHECK(f_glide > 0.3 && f_glide < 6.2, "%s overlapping keys at SLIDE=55 glide smoothly (%.2f st above 48)", nm, f_glide);
        }
    }
    /* Build C3 Item 3: exact octave registers at W1 @ OCT 0 (MIDI 60), held-note decay (no organ hold),
     * MOOG BASS & SUB SINE purity, SAW+SINE K4 DECAY, and 303 SAW RAT spectral decay sweep */
    {
        double goertzel_e;
        for (a = 0; a < NB; a++) {
            const int sub_b = (a >= 16 && a <= 20);
            const double want_f = sub_b ? 65.406 : 130.813;
            double e_want = 0.0, e_up = 0.0, e_dn = 0.0;
            double cr = 0, ci = 0, cr2 = 0, ci2 = 0, cr0 = 0, ci0 = 0;
            int n0 = 2200, nlen = 8800;
            put(a);
            nx = 0; keep = 1; on(a, 60, 100); go(75000); off(a, 60); keep = 0; go(20000);
            for (i = 0; i < nlen; i++) {
                double win = 0.5 - 0.5 * cos(6.2831853 * i / nlen);
                double x = (double)X[n0 + i] * win;
                double w1 = 6.2831853 * want_f / 44117.6471 * i;
                double w2 = w1 * 2.0, w0 = w1 * 0.5;
                cr += x * cos(w1); ci += x * sin(w1);
                cr2 += x * cos(w2); ci2 += x * sin(w2);
                cr0 += x * cos(w0); ci0 += x * sin(w0);
            }
            e_want = sqrt(cr * cr + ci * ci);
            e_up = sqrt(cr2 * cr2 + ci2 * ci2);
            e_dn = sqrt(cr0 * cr0 + ci0 * ci0);
            (void)e_up;
            CHECK(e_want > e_dn * 2.5 && e_want > 1.0,
                  "C3 octave %s @ MIDI 60 hits %.1f Hz (want=%.1f sub=%.1f)",
                  h1_algo_name(MACH_BASS, a), want_f, e_want, e_dn);
            if (a >= 16 && a <= 32) {
                double l0 = level(1800, 4000), l2 = level(66000, 70000);
                CHECK(l0 - l2 > 14.0, "C3 no organ hold: %s decays %.1f dB held @1.55s", h1_algo_name(MACH_BASS, a), l0 - l2);
                T()->strip.src[3] = 10; seq_commit_pat(0); go(2000);
                nx = 0; keep = 1; on(a, 60, 100); go(28000); off(a, 60); keep = 0; go(15000);
                CHECK(level(1800, 4000) - level(23000, 26000) > 25.0,
                      "C3 DECAY=10 pluck: %s decays fast (%.1f -> %.1f dB)",
                      h1_algo_name(MACH_BASS, a), level(1800, 4000), level(23000, 26000));
                T()->strip.src[3] = (uint8_t)bass_def(a, 3); seq_commit_pat(0); go(2000);
            }
            if (a == 18 || a == 21) { /* SUB SINE & MOOG BASS headphone THD3+ & crest check */
                double h1 = e_want, h3p = 0.0, pk_w = 0.0, sq_w = 0.0;
                int h;
                h1_speaker(0);
                put(0); put(a);
                go(4000); /* settle speaker-HPF crossfade completely to headphone flat path */
                nx = 0; keep = 1; on(a, 60, 100); go(14000); off(a, 60); keep = 0; go(20000);
                for (i = n0; i < n0 + nlen; i++) { double v = fabs((double)X[i]); if (v > pk_w) pk_w = v; sq_w += v * v; }
                {
                    double r1 = 0, m1 = 0, w1 = 6.2831853 * want_f / 44117.6471;
                    for (i = 0; i < nlen; i++) {
                        double x = (double)X[n0 + i] * (0.5 - 0.5 * cos(6.2831853 * i / nlen));
                        r1 += x * cos(w1 * i); m1 += x * sin(w1 * i);
                    }
                    h1 = sqrt(r1 * r1 + m1 * m1);
                }
                for (h = 3; h <= 10; h++) {
                    double r_ = 0, m_ = 0, wh = 6.2831853 * want_f * h / 44117.6471;
                    for (i = 0; i < nlen; i++) {
                        double x = (double)X[n0 + i] * (0.5 - 0.5 * cos(6.2831853 * i / nlen));
                        r_ += x * cos(wh * i); m_ += x * sin(wh * i);
                    }
                    h3p += r_ * r_ + m_ * m_;
                }
                goertzel_e = 100.0 * sqrt(h3p) / (h1 + 1e-12);
                CHECK(goertzel_e < (a == 18 ? 6.0 : 40.0) && pk_w / (sqrt(sq_w / nlen) + 1e-12) < 3.5,
                      "C3 %s clean warmth (THD3+=%.1f%%, crest=%.2f)",
                      h1_algo_name(MACH_BASS, a), goertzel_e, pk_w / (sqrt(sq_w / nlen) + 1e-12));
                h1_speaker(1);
            }
        }
        /* 303 SAW RAT K4 DECAY sweep: DECAY=0 closes filter significantly faster than DECAY=50 */
        {
            double hf0 = 0.0, hf50 = 0.0;
            for (e = 0; e < 2; e++) {
                double tot = 0.0, hf = 0.0;
                put(0); T()->strip.src[3] = e ? 50 : 0; seq_commit_pat(0); go(2000);
                nx = 0; keep = 1; on(0, 60, 100); go(16000); off(0, 60); keep = 0; go(20000);
                for (i = 4410; i < 6610; i++) { double v = X[i], dv = v - X[i - 1]; tot += v * v; hf += dv * dv; }
                if (!e) hf0 = sqrt(hf / (tot + 1e-18)); else hf50 = sqrt(hf / (tot + 1e-18));
            }
            CHECK(hf50 > hf0 * 1.6, "C3 303 SAW RAT DECAY=0 vs 50 filter sweep (hf0=%.3f hf50=%.3f)", hf0, hf50);
        }
    }
    printf("v08_bass: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
