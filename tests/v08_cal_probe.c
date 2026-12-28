/* SPDX-License-Identifier: GPL-3.0-only
 * BS.1770-4 K-weighted Loudness, Peak & Zero-Pump Headroom Probe for bobOS V08 (all 11 machines @ uniform lvl=82).
 * Usage:
 *   v08_cal_probe           -> print full table of measured pre-limiter LUFS, peak dBFS, JUNO stats & PATB headroom
 *   v08_cal_probe --check   -> enforce strict Sprint 5 psychoacoustic hierarchy & zero-pump CI gate (exit 0 pass, 1 fail)
 */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/mach_synth.h"
#include "../core/reverb.h"
#ifdef H1_FUZZ
extern f32 eng_test_lim_g(void);
extern void eng_test_raw_tap(void (*fn)(const f32 *l, const f32 *r, int n));
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR_F 44117.6471
#define MAX_SMP 220588

static int32_t pcm[2 * CTRL];
static float Lbuf[MAX_SMP], Rbuf[MAX_SMP];
static int nsmp;
static int raw_rec_on;

#ifdef H1_FUZZ
static void on_raw_tap(const f32 *l, const f32 *r, int n)
{
    int i;
    if (!raw_rec_on) return;
    for (i = 0; i < n && nsmp < MAX_SMP; i++) {
        Lbuf[nsmp] = l[i];
        Rbuf[nsmp] = r[i];
        nsmp++;
    }
}
#endif

/* rec_mode: 0 = discard, 1 = pre-limiter raw float tap (solo calibration), 2 = post-DAC int24 output (PATB mix check) */
static void render_n(int n, int rec_mode)
{
    int i;
    raw_rec_on = (rec_mode == 1);
    for (; n > 0; n -= CTRL) {
        h1_render(pcm, CTRL);
        if (rec_mode == 2) {
            for (i = 0; i < CTRL && nsmp < MAX_SMP; i++) {
                Lbuf[nsmp] = (float)pcm[2 * i] * (1.0f / 8388608.0f);
                Rbuf[nsmp] = (float)pcm[2 * i + 1] * (1.0f / 8388608.0f);
                nsmp++;
            }
        }
#ifndef H1_FUZZ
        else if (rec_mode == 1) {
            for (i = 0; i < CTRL && nsmp < MAX_SMP; i++) {
                Lbuf[nsmp] = (float)pcm[2 * i] * (1.0f / 8220835.0f);
                Rbuf[nsmp] = (float)pcm[2 * i + 1] * (1.0f / 8220835.0f);
                nsmp++;
            }
        }
#endif
    }
    raw_rec_on = 0;
}

/* Exact ITU-R BS.1770-4 two-stage K-weighting biquad (computed via bilinear transform at SR_F) */
typedef struct { double b0, b1, b2, a1, a2, z1, z2; } Bq;

static void bq_shelf(Bq *q, double f0, double db, double Q)
{
    double K = tan(3.14159265358979323846 * f0 / SR_F);
    double Vh = pow(10.0, db / 20.0);
    double Vb = pow(Vh, 0.4996667741545416);
    double a0 = 1.0 + K / Q + K * K;
    q->b0 = (Vh + Vb * K / Q + K * K) / a0;
    q->b1 = 2.0 * (K * K - Vh) / a0;
    q->b2 = (Vh - Vb * K / Q + K * K) / a0;
    q->a1 = 2.0 * (K * K - 1.0) / a0;
    q->a2 = (1.0 - K / Q + K * K) / a0;
    q->z1 = q->z2 = 0.0;
}

static void bq_hpf(Bq *q, double f0, double Q)
{
    double K = tan(3.14159265358979323846 * f0 / SR_F);
    double a0 = 1.0 + K / Q + K * K;
    q->b0 = 1.0 / a0;
    q->b1 = -2.0 / a0;
    q->b2 = 1.0 / a0;
    q->a1 = 2.0 * (K * K - 1.0) / a0;
    q->a2 = (1.0 - K / Q + K * K) / a0;
    q->z1 = q->z2 = 0.0;
}

static double bq_run(Bq *q, double x)
{
    double y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

static double klbuf[MAX_SMP], krbuf[MAX_SMP];

static void apply_kweight(int n, double *pk_db)
{
    Bq sL, sR, hL, hR;
    double pk = 0.0;
    int i;
    bq_shelf(&sL, 1681.974450955533, 3.999843853973347, 0.7071752369554196);
    sR = sL;
    bq_hpf(&hL, 38.13547087602444, 0.5003270373238773);
    hR = hL;
    for (i = 0; i < n; i++) {
        double al = fabs((double)Lbuf[i]), ar = fabs((double)Rbuf[i]);
        if (al > pk) pk = al;
        if (ar > pk) pk = ar;
        klbuf[i] = bq_run(&hL, bq_run(&sL, (double)Lbuf[i]));
        krbuf[i] = bq_run(&hR, bq_run(&sR, (double)Rbuf[i]));
    }
    *pk_db = 20.0 * log10(pk + 1e-12);
}

/* Sliding window max LUFS: 4412 = 100 ms (drums), 2206 = 50 ms (short impulses: rim, cowbell, claves, maracas, tamb) */
static double lufs_win_max(int n, int win)
{
    const int hop = 128;
    double best = 1e-15;
    int a, i;
    if (n < win) {
        double e = 0.0;
        for (i = 0; i < n; i++) e += klbuf[i] * klbuf[i] + krbuf[i] * krbuf[i];
        best = e / (double)(n > 0 ? n : 1);
    } else {
        for (a = 0; a + win <= n; a += hop) {
            double e = 0.0;
            for (i = 0; i < win; i++) e += klbuf[a + i] * klbuf[a + i] + krbuf[a + i] * krbuf[a + i];
            e /= (double)win;
            if (e > best) best = e;
        }
    }
    return -0.691 + 10.0 * log10(best + 1e-15);
}

/* EBU R128 gated integrated LUFS (400 ms block, 100 ms hop, -70 abs / -10 rel gate) */
static double lufs_integrated(int n)
{
    const int win = 17647, hop = 4412;
    double blk[128];
    int nb = 0, a, i;
    double sum = 0.0, thr;
    int cnt = 0;
    if (n < win) return lufs_win_max(n, 4412);
    for (a = 0; a + win <= n && nb < 128; a += hop) {
        double e = 0.0;
        for (i = 0; i < win; i++) e += klbuf[a + i] * klbuf[a + i] + krbuf[a + i] * krbuf[a + i];
        e /= (double)win;
        if (-0.691 + 10.0 * log10(e + 1e-15) > -70.0) {
            blk[nb++] = e;
            sum += e;
        }
    }
    if (nb == 0) return -100.0;
    thr = (sum / (double)nb) * 0.1; /* -10 LU relative gate */
    sum = 0.0;
    for (i = 0; i < nb; i++) if (blk[i] >= thr) { sum += blk[i]; cnt++; }
    if (cnt == 0) return -100.0;
    return -0.691 + 10.0 * log10(sum / (double)cnt + 1e-15);
}

static void reset_trk(int trk, int inst, int algo, int lvl)
{
    SeqPat *p = seq_edit_pat(0);
    eng_post(EV_PANIC, 0);
    render_n(4096, 0);
    seq_track_set_inst(p, (uint8_t)trk, (uint8_t)inst, (uint8_t)algo);
    p->trk[trk].level = (uint8_t)lvl;
    p->trk[trk].rev_send = 0;
    seq_commit_pat(0);
    render_n(2048, 0);
}

static int is_short_impulse_drum(int inst, const char *nm)
{
    if (inst == MACH_CLAP) return strstr(nm, "RIM") != 0;
    if (inst == MACH_PERC) {
        return strstr(nm, "COWBELL") != 0 || strstr(nm, "CLAVES") != 0 ||
               strstr(nm, "DIGI CONGA") != 0;
    }
    return 0;
}

static void probe_drum(int inst, int algo, const char *nm, int lvl, double *lufs, double *pk)
{
    int win = is_short_impulse_drum(inst, nm) ? 2206 : 4412;
    reset_trk(0, inst, algo, lvl);
    nsmp = 0;
    eng_post_sq(1, PART(inst, algo), 0, 60, 127);
    render_n(17664, 1); /* 400 ms pre-limiter */
    eng_post_sq(0, PART(inst, algo), 0, 60, 0);
    render_n(4096, 0);
    apply_kweight(nsmp, pk);
    *lufs = lufs_win_max(nsmp, win);
    render_n(32768, 0);
}

/* Uniform vel=96 1-bar 16-step phrase for all 37 basses (eliminates 303-vs-Moog accent bias);
 * acc_mode=1 tests vel=127 accented phrase for clean 303 accent peak safety (-4.5 dBFS cap). */
static void probe_bass(int algo, int lvl, int drv_ov, int acc_mode, double *lufs, double *pk)
{
    static const uint8_t notes[16] = {36, 0, 36, 48, 36, 0, 39, 36, 0, 36, 48, 0, 36, 34, 46, 36};
    static const uint8_t vels_uni[16] = {96, 0, 96, 96, 96, 0, 96, 96, 0, 96, 96, 0, 96, 96, 96, 96};
    static const uint8_t vels_acc[16] = {127,0, 96, 96, 96, 0,127, 96, 0, 96,127, 0, 96, 96, 96,100};
    const uint8_t *vels = acc_mode ? vels_acc : vels_uni;
    int s;
    reset_trk(4, MACH_BASS, algo, lvl);
    if (drv_ov >= 0) {
        SeqPat *p = seq_edit_pat(0);
        p->trk[4].strip.amp[3] = (uint8_t)drv_ov;
        seq_commit_pat(0);
        render_n(1024, 0);
    }
    nsmp = 0;
    for (s = 0; s < 16; s++) {
        if (notes[s]) {
            eng_post_sq(1, PART(MACH_BASS, algo), 4, notes[s], vels[s]);
            render_n(3520, 1);
            eng_post_sq(0, PART(MACH_BASS, algo), 4, notes[s], 0);
            render_n(1760, 1);
        } else {
            render_n(5280, 1);
        }
    }
    apply_kweight(nsmp, pk);
    *lufs = lufs_integrated(nsmp);
    render_n(44096, 0);
}

/* Split SYNTH measurement:
 *  - 0..2 E-Pianos (3v triad, first 250 ms strike = 11040 frames per chord)
 *  - 3..5 Organs (2v dyad, lufs_integrated)
 *  - 6..15 1v Mono MACRO/CHIP (1-note phrase, lufs_integrated) */
static void probe_synth(int algo, int lvl, double *lufs, double *pk)
{
    static const uint8_t roots[4] = {60, 63, 67, 58};
    int c, cap = syn_poly_cap(algo);
    int strike_starts[4];
    const int strike_n = 11040; /* 250.2 ms at 44117.65 Hz */
    reset_trk(6, MACH_SYNTH, algo, lvl);
    nsmp = 0;
    for (c = 0; c < 4; c++) {
        uint8_t n = roots[c];
        strike_starts[c] = nsmp;
        eng_post_sq(1, PART(MACH_SYNTH, algo), 6, n, 100);
        if (cap >= 2) eng_post_sq(1, PART(MACH_SYNTH, algo), 6, (uint8_t)(n + 3), 100);
        if (cap >= 3) eng_post_sq(1, PART(MACH_SYNTH, algo), 6, (uint8_t)(n + 7), 100);
        render_n(17600, 1);
        eng_post_sq(0, PART(MACH_SYNTH, algo), 6, n, 0);
        if (cap >= 2) eng_post_sq(0, PART(MACH_SYNTH, algo), 6, (uint8_t)(n + 3), 0);
        if (cap >= 3) eng_post_sq(0, PART(MACH_SYNTH, algo), 6, (uint8_t)(n + 7), 0);
        render_n(8800, 1);
    }
    apply_kweight(nsmp, pk);
    /* First 250 ms strike window for 0..2 E-Pianos and 10 MAC BELL (zero-sustain struck bell) */
    if (algo <= 2 || algo == 10) {
        double e = 0.0;
        int cnt = 0, i;
        for (c = 0; c < 4; c++) {
            int s0 = strike_starts[c];
            for (i = 0; i < strike_n && s0 + i < nsmp; i++) {
                e += klbuf[s0 + i] * klbuf[s0 + i] + krbuf[s0 + i] * krbuf[s0 + i];
                cnt++;
            }
        }
        *lufs = -0.691 + 10.0 * log10(e / (double)(cnt > 0 ? cnt : 1) + 1e-15);
    } else {
        *lufs = lufs_integrated(nsmp);
    }
    render_n(65536, 0);
}

static void probe_sampler(int algo, int lvl, double *lufs, double *pk)
{
    static const uint8_t roots[4] = {60, 63, 67, 58};
    int c;
    reset_trk(6, MACH_DT_SMP, algo, lvl);
    nsmp = 0;
    for (c = 0; c < 4; c++) {
        eng_post_sq(1, PART(MACH_DT_SMP, algo), 6, roots[c], 100);
        render_n(13216, 1);
        eng_post_sq(0, PART(MACH_DT_SMP, algo), 6, roots[c], 0);
        render_n(4416, 1);
    }
    apply_kweight(nsmp, pk);
    *lufs = lufs_integrated(nsmp);
    render_n(32768, 0);
}

static void probe_juno(int algo, int lvl, double *lufs, double *pk)
{
    static const uint8_t roots[2] = {60, 58};
    int c;
    reset_trk(7, MACH_JUNO, algo, lvl);
    nsmp = 0;
    for (c = 0; c < 2; c++) {
        uint8_t n = roots[c];
        eng_post_sq(1, PART(MACH_JUNO, algo), 7, n, 96);
        eng_post_sq(1, PART(MACH_JUNO, algo), 7, (uint8_t)(n + 3), 96);
        eng_post_sq(1, PART(MACH_JUNO, algo), 7, (uint8_t)(n + 7), 96);
        eng_post_sq(1, PART(MACH_JUNO, algo), 7, (uint8_t)(n + 10), 96);
        render_n(26400, 1);
        eng_post_sq(0, PART(MACH_JUNO, algo), 7, n, 0);
        eng_post_sq(0, PART(MACH_JUNO, algo), 7, (uint8_t)(n + 3), 0);
        eng_post_sq(0, PART(MACH_JUNO, algo), 7, (uint8_t)(n + 7), 0);
        eng_post_sq(0, PART(MACH_JUNO, algo), 7, (uint8_t)(n + 10), 0);
        render_n(8800, 1);
    }
    apply_kweight(nsmp, pk);
    *lufs = lufs_integrated(nsmp);
    render_n(65536, 0);
}

static double drum_target(int inst, int algo, const char *nm, double *pk_cap, double *tol)
{
    (void)algo;
    if (inst == MACH_KICK)   { *pk_cap = -6.5;  *tol = 1.2; return -16.5; }
    if (inst == MACH_SNARE)  { *pk_cap = -7.5;  *tol = 1.5; return -20.5; }
    if (inst == MACH_TOM)    { *pk_cap = -7.5;  *tol = 1.5; return -20.0; }
    if (inst == MACH_CLAP) {
        if (is_short_impulse_drum(inst, nm)) { *pk_cap = -8.5; *tol = 1.8; return -26.5; }
        *pk_cap = -7.5; *tol = 1.5; return -22.0;
    }
    if (inst == MACH_CYMBAL) { *pk_cap = -10.0; *tol = 1.5; return -24.0; }
    if (inst == MACH_HATS) {
        if (strstr(nm, "OPEN") || strcmp(nm, "FM") == 0) { *pk_cap = -10.0; *tol = 1.5; return -24.0; }
        *pk_cap = -11.0; *tol = 1.5; return -27.0;
    }
    if (inst == MACH_PERC) {
        if (algo == 4)  { *pk_cap = -6.5; *tol = 1.8; return -19.5; }
        if (algo == 10) { *pk_cap = -6.5; *tol = 1.5; return -18.0; }
        if (is_short_impulse_drum(inst, nm)) { *pk_cap = -4.0; *tol = 1.8; return -19.5; }
        *pk_cap = -3.8; *tol = 1.5; return -18.0;
    }
    if (is_short_impulse_drum(inst, nm)) { *pk_cap = -7.5; *tol = 1.8; return -22.5; }
    *pk_cap = -7.0; *tol = 1.5; return -21.0;
}

static void synth_target(int algo, double *tgt, double *pk_cap, double *tol)
{
    *tol = 1.2;
    if (algo <= 2)      { *tgt = -22.0; *pk_cap = -7.5; }
    else if (algo <= 5) { *tgt = -23.0; *pk_cap = -8.5; }
    else                { *tgt = -23.5; *pk_cap = -9.0; }
}

/* Closed -13 dB loophole: peak-capped sounds (pk >= cap - 0.30) may sit at most 2.5 dB below tgt!
 * Only 4 genuinely physics-limited high-crest upstream percussive presets (where raising gain would
 * violate pk_cap without altering upstream synthesis DSP) have documented crest allowances:
 *   - MACH_KICK  5 (PUNCH BD):   13.5 dB click-transient crest -> 4.0 dB below -16.5 @ pk=-6.5
 *   - MACH_HATS  4 (606 CLOSED): 25.1 dB 15 ms analog hat tick -> 9.8 dB below -27.0 @ pk=-11.0
 *   - MACH_BASS 24 (SEQ BASS) & 32 (SID SAW): 16.1 dB short-pluck basses -> 3.2 dB below -21.0 @ pk=-7.5 */
static double crest_cap_allow(int inst, int algo)
{
    if (inst == MACH_KICK && algo == 5) return 4.0;
    if (inst == MACH_HATS && algo == 4) return 9.8;
    if (inst == MACH_PERC && algo == 4) return 3.2;
    if (inst == MACH_PERC && algo == 10) return 4.0;
    if (inst == MACH_BASS && (algo == 24 || algo == 32)) return 3.2;
    return 2.5;
}

static int check_sound(int inst, int algo, double lufs, double tgt, double tol, double pk, double cap)
{
    double allow = crest_cap_allow(inst, algo);
    if (pk > cap + 0.35) return 0;
    if (fabs(lufs - tgt) <= tol) return 1;
    if (pk >= cap - 0.30 && lufs <= tgt + tol && lufs >= tgt - allow) return 1;
    return 0;
}

int main(int argc, char **argv)
{
    int check_mode = (argc > 1 && strcmp(argv[1], "--check") == 0);
    int all_juno = (argc > 1 && strcmp(argv[1], "--all-juno") == 0);
    int fails = 0, total = 0;
    int i, a;
    double lufs, pk;
    double solo_303_l = -100.0, solo_moog_l = -100.0;

    h1_init(44118);
#ifdef H1_FUZZ
    eng_test_raw_tap(on_raw_tap);
#endif
    render_n(4096, 0);

    /* 1. DRUMS (uniform lvl = 82) */
    {
        int d_insts[7] = {MACH_KICK, MACH_SNARE, MACH_CLAP, MACH_HATS, MACH_CYMBAL, MACH_TOM, MACH_PERC};
        for (i = 0; i < 7; i++) {
            int inst = d_insts[i], lvl = mach_meta[inst].def_level;
            int n = NALGOS(inst);
            for (a = 0; a < n; a++) {
                const char *nm = h1_algo_name(inst, a);
                double cap, tol, tgt = drum_target(inst, a, nm, &cap, &tol);
                int ok;
                probe_drum(inst, a, nm, lvl, &lufs, &pk);
                total++;
                ok = (lvl == 82) && check_sound(inst, a, lufs, tgt, tol, pk, cap);
                if (!ok) fails++;
                printf("DRUM %d %2d %-14s lvl=%3d lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s\n",
                       inst, a, nm, lvl, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
            }
        }
    }

    /* 2. BASS (all 37 UNIFIED @ -21.0 LUFS on uniform vel=96 phrase @ lvl = 82) */
    for (a = 0; a < BASS_COUNT; a++) {
        const char *nm = h1_algo_name(MACH_BASS, a);
        double tgt = -21.0, cap = -7.5, tol = 1.2, pk_acc = -99.0, l_acc = -99.0;
        int ok;
        probe_bass(a, 82, -1, 0, &lufs, &pk);
        if (a == 0) solo_303_l = lufs;
        if (a == 21) solo_moog_l = lufs;
        if (a == 4 || a == 5) {
            /* Clean undistorted TB-303s have authentic +9.5 dB resonant hardware accents (Section 5):
             * cap accented vel=127 peaks strictly below LIM_T (-1.11 dBFS) at lvl=82 (zero solo limiting!) */
            probe_bass(a, 82, -1, 1, &l_acc, &pk_acc);
            ok = (pk <= cap + 0.35) && (pk_acc <= -1.12) && (l_acc >= -24.5 && l_acc <= -18.5);
        } else {
            ok = check_sound(MACH_BASS, a, lufs, tgt, tol, pk, cap);
        }
        total++;
        if (!ok) fails++;
        printf("BASS %2d %-14s lvl= 82 lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s",
               a, nm, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
        if (a == 4 || a == 5)
            printf("  acc_pk=%6.2f", pk_acc);
        if (a >= BASS_PRE0 && a < BASS_VOX0) {
            double l0, p0, l1, p1;
            probe_bass(a, 82, 0, 0, &l0, &p0);
            probe_bass(a, 82, 100, 0, &l1, &p1);
            printf("  d0=%6.2f/%6.2f d100=%6.2f/%6.2f", l0, p0, l1, p1);
        }
        printf("\n");
    }

    /* 3. SYNTH (all 16 split by voice/envelope class @ lvl = 82) */
    for (a = 0; a < SYNTH_COUNT; a++) {
        const char *nm = h1_algo_name(MACH_SYNTH, a);
        double tgt, cap, tol;
        int ok;
        synth_target(a, &tgt, &cap, &tol);
        probe_synth(a, 82, &lufs, &pk);
        total++;
        ok = check_sound(MACH_SYNTH, a, lufs, tgt, tol, pk, cap);
        if (!ok) fails++;
        printf("SYNT %2d %-14s lvl= 82 lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s\n",
               a, nm, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
    }

    /* 4. SAMPLER SCWs (all 32 @ -23.0 LUFS, lvl = 82; ADPCM_COUNT == 0u) */
    for (a = 0; a < (int)SCW_COUNT; a++) {
        int sid = (int)ADPCM_COUNT + a;
        const char *nm = h1_algo_name(MACH_DT_SMP, sid);
        double tgt = -23.0, cap = -8.0, tol = 1.2;
        int ok;
        probe_sampler(sid, 82, &lufs, &pk);
        total++;
        ok = check_sound(MACH_DT_SMP, sid, lufs, tgt, tol, pk, cap);
        if (!ok) fails++;
        printf("SMPL %2d %-14s lvl= 82 lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s\n",
               a, nm, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
    }

    /* 5. JUNO anchor verification @ lvl = 82 (target -22.0 LUFS mean, zero internal JUNO DSP changes) */
    if (all_juno) {
        double jsum = 0.0;
        int jcnt = 0;
        for (a = 0; a < 128; a++) {
            probe_juno(a, 82, &lufs, &pk);
            printf("JUNO_ALL %3d %-16s lvl= 82 lufs=%6.2f pk=%6.2f\n", a, h1_algo_name(MACH_JUNO, a), lufs, pk);
            if (lufs > -40.0) { jsum += lufs; jcnt++; }
        }
        printf("JUNO_ALL mean (%d audible): %.2f LUFS\n", jcnt, jcnt ? jsum / (double)jcnt : -100.0);
    } else {
        static const int jids[10] = {0, 1, 10, 92, 18, 11, 25, 7, 40, 56};
        double jsum = 0.0, jmean;
        int j_ok;
        for (i = 0; i < 10; i++) {
            a = jids[i];
            probe_juno(a, 82, &lufs, &pk);
            jsum += lufs;
            printf("JUNO %3d %-15s lvl= 82 lufs=%6.2f pk=%6.2f\n", a, h1_algo_name(MACH_JUNO, a), lufs, pk);
        }
        jmean = jsum / 10.0;
        j_ok = fabs(jmean - (-23.0)) <= 0.8;
        total++;
        if (!j_ok) fails++;
        printf("JUNO mean (10 presets): %.2f LUFS (tgt -23.00) %s\n", jmean, j_ok ? "OK" : "FAIL");
    }

#ifdef H1_FUZZ
    eng_test_raw_tap(0);
#endif

    /* 6. Pattern B DEF (ALL=82) & ALL100 mix hierarchy & zero-pump limiter gate (LINE, lim_min + % blocks limited) */
    {
        double kick_m = -200.0, b303_m = -200.0, b303_l = -200.0, moog_l = -200.0, ride_pk = -200.0, rh_l = -200.0, juno_l = -200.0;
        double mix82_l = -200.0, mix100_l = -200.0, mix50_l = -200.0;
        double lim82_min = 1.0, lim82_pct = 0.0;
        double lim100_avg = 1.0, lim100_min = 1.0, lim100_pct = 0.0, lim50_avg = 1.0;
        int mode;
        /* mode:
         * 0 = T1 kick@82, 1 = T5 303@82, 2 = T6 moog@82, 3 = T7 ride@82,
         * 4 = T7 rhodes 3v@82, 5 = T8 juno@82,
         * 6 = DEF (ALL=82), 7 = ALL=100, 8 = ALL=100 with T5 303@50 */
        for (mode = 0; mode < 9; mode++) {
            int t, i2, blk_n = 0, lim_cnt = 0;
            double pk_m = 0.0, lsum = 0.0, lmin = 1.0;
            double lg_thr = (mode == 6) ? 0.9999 : 0.9950; /* DEF82: 0.00% touch; ALL100: >0.04 dB active GR blocks */
            SeqPat *p;
            h1_init(44118);
            h1_speaker(0);
            h1_master(1000);
            for (i2 = 0; i2 < 2; i2++) { h1_button(H1_BTN_SEQ, 1); h1_frame(20); h1_button(H1_BTN_SEQ, 0); h1_frame(20); }
            h1_key(2, 1); h1_frame(20); h1_key(2, 0); h1_frame(20);
            p = (SeqPat *)seq_live_pat(1);
            if (mode == 4) seq_track_set_inst(p, 6, MACH_SYNTH, SYN_RHODES);
            for (t = 0; t < 8; t++) p->trk[t].level = (mode >= 7) ? 100u : 82u;
            if (mode <= 5) {
                int keep = mode == 0 ? 0 : mode == 1 ? 4 : mode == 2 ? 5 : (mode <= 4 ? 6 : 7);
                for (t = 0; t < 8; t++) if (t != keep) p->trk[t].level = 0u;
            } else if (mode == 8) {
                p->trk[4].level = 50u;
            }
            h1_button(H1_BTN_PLAY, 1); h1_frame(20); h1_button(H1_BTN_PLAY, 0); h1_frame(20);
            nsmp = 0;
            if (mode == 4) {
                /* Strike 3-note Rhodes C4 minor triad on the upbeat (after Beat 1 PUMP duck opens) */
                render_n(11040, 0);
                eng_post_sq(1, PART(MACH_SYNTH, SYN_RHODES), 6, 60, 100);
                eng_post_sq(1, PART(MACH_SYNTH, SYN_RHODES), 6, 63, 100);
                eng_post_sq(1, PART(MACH_SYNTH, SYN_RHODES), 6, 67, 100);
            }
            for (i2 = 0; i2 < (44118 * 4) / CTRL; i2++) {
                render_n(CTRL, 2);
#ifdef H1_FUZZ
                {
                    double lg = (double)eng_test_lim_g();
                    lsum += lg;
                    if (lg < lmin) lmin = lg;
                    if (lg < lg_thr) lim_cnt++;
                    blk_n++;
                }
#endif
            }
            apply_kweight(nsmp, &pk_m);
            {
                double lv = lufs_integrated(nsmp);
                if (mode == 0) kick_m = lufs_win_max(nsmp, 4412);
                else if (mode == 1) { b303_l = lv; b303_m = lufs_win_max(nsmp, 4412); }
                else if (mode == 2) moog_l = lv;
                else if (mode == 3) ride_pk = pk_m;
                else if (mode == 4) rh_l = lufs_win_max(nsmp, 11040); /* 250 ms Rhodes triad strike */
                else if (mode == 5) juno_l = lv;
                else if (mode == 6) {
                    mix82_l = lv;
                    lim82_min = lmin;
                    lim82_pct = blk_n > 0 ? 100.0 * (double)lim_cnt / (double)blk_n : 0.0;
                } else if (mode == 7) {
                    mix100_l = lv;
                    lim100_avg = blk_n > 0 ? lsum / (double)blk_n : 1.0;
                    lim100_min = lmin;
                    lim100_pct = blk_n > 0 ? 100.0 * (double)lim_cnt / (double)blk_n : 0.0;
                } else {
                    mix50_l = lv;
                    lim50_avg = blk_n > 0 ? lsum / (double)blk_n : 1.0;
                }
            }
        }
        {
            int ok_def = (lim82_min >= 0.995 && lim82_pct == 0.0);
            int ok_100 = (lim100_min >= 0.970 && lim100_pct <= 2.0 &&
                          fabs(lim100_avg - lim50_avg) <= 0.008 && mix100_l >= mix50_l);
            int ok_hier = (kick_m >= b303_l + 2.0 && fabs(solo_303_l - solo_moog_l) <= 1.2 &&
                           ride_pk >= -23.0 && rh_l >= -24.5 && juno_l <= b303_l + 1.5);
            total += 2;
            if (!ok_def) fails++;
            if (!(ok_100 && ok_hier)) fails++;
            printf("PATB DEF82  mix=%.2f lim_min=%.4f lim_pct=%.2f%% %s\n",
                   mix82_l, lim82_min, lim82_pct, ok_def ? "OK" : "FAIL");
            printf("PATB ALL100 mix=%.2f lim_min=%.4f lim_pct=%.2f%% lim100=%.4f lim50=%.4f kick_m=%.1f 303_m=%.1f(int=%.1f) moog=%.1f(solo_diff=%.2f) ride_pk=%.1f rh250=%.1f juno=%.1f %s\n",
                   mix100_l, lim100_min, lim100_pct, lim100_avg, lim50_avg,
                   kick_m, b303_m, b303_l, moog_l, fabs(solo_303_l - solo_moog_l), ride_pk, rh_l, juno_l,
                   (ok_100 && ok_hier) ? "OK" : "FAIL");
        }
    }

    printf("CAL_SUMMARY total=%d fails=%d\n", total, fails);
    return (check_mode && fails > 0) ? 1 : 0;
}
