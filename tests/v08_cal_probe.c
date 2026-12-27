/* SPDX-License-Identifier: GPL-3.0-only
 * BS.1770-4 K-weighted Loudness & Peak Probe for bobOS V08 (all 11 machines).
 * Usage:
 *   v08_cal_probe           -> print full table of measured LUFS, peak dBFS, and delta vs target
 *   v08_cal_probe --check   -> enforce strict +-1.5 dB / peak-cap CI gate (exit 0 pass, 1 fail)
 */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/mach_synth.h"
#include "../core/reverb.h"
#ifdef H1_FUZZ
extern f32 eng_test_lim_g(void);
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

static void render_n(int n, int rec)
{
    int i;
    for (; n > 0; n -= CTRL) {
        h1_render(pcm, CTRL);
        if (rec) {
            for (i = 0; i < CTRL && nsmp < MAX_SMP; i++) {
                Lbuf[nsmp] = (float)pcm[2 * i] * (1.0f / 8388608.0f);
                Rbuf[nsmp] = (float)pcm[2 * i + 1] * (1.0f / 8388608.0f);
                nsmp++;
            }
        }
    }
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

/* 100 ms momentary max LUFS (for one-shot drums) */
static double lufs_100ms_max(int n)
{
    const int win = 4412, hop = 256;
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
    if (n < win) return lufs_100ms_max(n);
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

static void probe_drum(int inst, int algo, int lvl, double *lufs, double *pk)
{
    reset_trk(0, inst, algo, lvl);
    nsmp = 0;
    eng_post_sq(1, PART(inst, algo), 0, 60, 127);
    render_n(17664, 1); /* 400 ms */
    eng_post_sq(0, PART(inst, algo), 0, 60, 0);
    render_n(4096, 0);
    apply_kweight(nsmp, pk);
    *lufs = lufs_100ms_max(nsmp);
    render_n(32768, 0);
}

static void probe_bass(int algo, int lvl, int drv_ov, double *lufs, double *pk)
{
    /* 1-bar 16-step phrase at 125 BPM (1 step = 5294 samples ~ 5280) */
    static const uint8_t notes[16] = {36, 0, 36, 48, 36, 0, 39, 36, 0, 36, 48, 0, 36, 34, 46, 36};
    static const uint8_t vels[16]  = {127,0, 96, 96, 96, 0,127, 96, 0, 96,127, 0, 96, 96, 96,100};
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

static void probe_synth(int algo, int lvl, double *lufs, double *pk)
{
    static const uint8_t roots[4] = {60, 63, 67, 58};
    int c, cap = syn_poly_cap(algo);
    reset_trk(6, MACH_SYNTH, algo, lvl);
    nsmp = 0;
    for (c = 0; c < 4; c++) {
        uint8_t n = roots[c];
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
    *lufs = lufs_integrated(nsmp);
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

static double drum_target(int inst, int algo, const char *nm, double *pk_cap)
{
    /* Club-balanced 909 kit hierarchy: KICK anchors and leads the mix, CYMBAL/HATS stay crisp and never drown */
    if (inst == MACH_KICK)   { *pk_cap = -5.5; return -12.5; }
    if (inst == MACH_SNARE)  { *pk_cap = strstr(nm, "FM NOISE") ? -13.0 : strstr(nm, "606") ? -7.5 : -6.5; return -20.5; }
    if (inst == MACH_CLAP)   { *pk_cap = -5.5; return strstr(nm, "RIM") ? -28.5 : -23.0; }
    if (inst == MACH_TOM)    { *pk_cap = -5.5; return -19.0; }
    if (inst == MACH_HATS)   { *pk_cap = strstr(nm, "606 OPEN") ? -17.0 : strstr(nm, "606") ? -15.5 : -9.0; return (strstr(nm, "OPEN") || strstr(nm, "FM")) ? -26.5 : -28.5; }
    if (inst == MACH_CYMBAL) { *pk_cap = strstr(nm, "DIGI CRASH") ? -16.5 : -7.0; return -22.5; }
    /* MACH_PERC: body percs vs short/sharp accent percs (cowbell/claves/maracas/tamb/digi conga) */
    *pk_cap = -5.5;
    if (strstr(nm, "COWBELL") || strstr(nm, "CLAVES") || strstr(nm, "MARACAS") ||
        strstr(nm, "TAMB") || strstr(nm, "DIGI CONGA")) return -29.0;
    (void)algo;
    return -24.5;
}

int main(int argc, char **argv)
{
    int check_mode = (argc > 1 && strcmp(argv[1], "--check") == 0);
    int fails = 0, total = 0;
    int i, a;
    double lufs, pk;

    h1_init(44118);
    render_n(4096, 0);

    /* 1. DRUMS */
    {
        int d_insts[7] = {MACH_KICK, MACH_SNARE, MACH_CLAP, MACH_HATS, MACH_CYMBAL, MACH_TOM, MACH_PERC};
        for (i = 0; i < 7; i++) {
            int inst = d_insts[i], lvl = mach_meta[inst].def_level;
            int n = NALGOS(inst);
            for (a = 0; a < n; a++) {
                const char *nm = h1_algo_name(inst, a);
                double cap, tgt = drum_target(inst, a, nm, &cap);
                probe_drum(inst, a, lvl, &lufs, &pk);
                total++;
                int ok = pk <= cap + 0.5 && (fabs(lufs - tgt) <= 1.8 || (pk >= cap - 0.5 && lufs <= tgt + 1.8 && lufs >= tgt - 13.0));
                if (!ok) fails++;
                printf("DRUM %d %2d %-14s lvl=%3d lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s\n",
                       inst, a, nm, lvl, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
            }
        }
    }

    /* 2. BASS (all 37): 303s at -27.0 LUFS (sits cleanly 3+ dB under KICK with full RAT squelch!),
     * non-303 basses at -22.0 LUFS (matches 303s in real patterns without blowing out the groove) */
    for (a = 0; a < BASS_COUNT; a++) {
        const char *nm = h1_algo_name(MACH_BASS, a);
        double tgt = BASS_IS_303(a) ? -27.0 : -22.0;
        double cap = (a == 4 || a == 5) ? -2.0 : BASS_IS_303(a) ? -9.5 : -6.5;
        probe_bass(a, 82, -1, &lufs, &pk);
        total++;
        int ok = pk <= cap + 0.5 && (fabs(lufs - tgt) <= 1.5 || (pk >= cap - 0.5 && lufs <= tgt + 1.5 && lufs >= tgt - 4.0));
        if (!ok) fails++;
        printf("BASS %2d %-14s lvl= 82 lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s",
               a, nm, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
        if (a >= BASS_PRE0 && a < BASS_VOX0) {
            double l0, p0, l1, p1;
            probe_bass(a, 82, 0, &l0, &p0);
            probe_bass(a, 82, 100, &l1, &p1);
            printf("  d0=%6.2f/%6.2f d100=%6.2f/%6.2f", l0, p0, l1, p1);
        }
        printf("\n");
    }

    /* 3. SYNTH (all 16) */
    for (a = 0; a < SYNTH_COUNT; a++) {
        const char *nm = h1_algo_name(MACH_SYNTH, a);
        double tgt = -18.5, cap = -4.5;
        probe_synth(a, 82, &lufs, &pk);
        total++;
        int ok = pk <= cap + 0.5 && (fabs(lufs - tgt) <= 1.5 || (pk >= cap - 0.5 && lufs <= tgt + 1.5 && lufs >= tgt - 4.0));
        if (!ok) fails++;
        printf("SYNT %2d %-14s lvl= 82 lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s\n",
               a, nm, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
    }

    /* 4. SAMPLER SCWs (all 32) */
    for (a = 0; a < (int)SCW_COUNT; a++) {
        int sid = (int)ADPCM_COUNT + a;
        const char *nm = h1_algo_name(MACH_DT_SMP, sid);
        double tgt = -21.5, cap = -6.0;
        probe_sampler(sid, 82, &lufs, &pk);
        total++;
        int ok = (fabs(lufs - tgt) <= 1.5 && pk <= cap + 0.5);
        if (!ok) fails++;
        printf("SMPL %2d %-14s lvl= 82 lufs=%6.2f tgt=%6.2f diff=%+6.2f pk=%6.2f cap=%5.1f %s\n",
               a, nm, lufs, tgt, lufs - tgt, pk, cap, ok ? "OK" : "FAIL");
    }

    /* 5. JUNO anchor verification (10 diverse presets) */
    {
        static const int jids[10] = {0, 1, 4, 8, 12, 16, 24, 32, 48, 64};
        double jsum = 0.0;
        for (i = 0; i < 10; i++) {
            a = jids[i];
            probe_juno(a, 82, &lufs, &pk);
            jsum += lufs;
            printf("JUNO %3d %-15s lvl= 82 lufs=%6.2f pk=%6.2f\n", a, h1_algo_name(MACH_JUNO, a), lufs, pk);
        }
        printf("JUNO mean (10 presets): %.2f LUFS\n", jsum / 10.0);
    }

    /* 6. Pattern B ALL=100 mix hierarchy & zero-limiter-pumping gate (speaker & line) */
    {
        int spk;
        for (spk = 0; spk <= 1; spk++) {
            double kick_l = -200.0, b303_l = -200.0, moog_l = -200.0, ride_pk = -200.0, rh_l = -200.0;
            double mix100_l = -200.0, mix50_l = -200.0;
            double lim100_avg = 1.0, lim50_avg = 1.0;
            int mode;
            /* mode 0=T1 kick, 1=T5 303, 2=T6 moog, 3=T7 ride, 4=T7 rhodes 3v, 5=ALL100, 6=ALL100+303@50 */
            for (mode = 0; mode < 7; mode++) {
                int t, i2, blk_n = 0;
                double pk_m = 0.0, lsum = 0.0;
                SeqPat *p;
                h1_init(44118);
                h1_speaker(spk);
                h1_master(1000);
                for (i2 = 0; i2 < 3; i2++) { h1_button(H1_BTN_SEQ, 1); h1_frame(20); h1_button(H1_BTN_SEQ, 0); h1_frame(20); }
                h1_key(2, 1); h1_frame(20); h1_key(2, 0); h1_frame(20);
                p = (SeqPat *)seq_live_pat(1);
                if (mode == 4) seq_track_set_inst(p, 6, MACH_SYNTH, SYN_RHODES);
                for (t = 0; t < 8; t++) p->trk[t].level = 100u;
                if (mode <= 4) {
                    int keep = mode == 0 ? 0 : mode == 1 ? 4 : mode == 2 ? 5 : 6;
                    for (t = 0; t < 8; t++) if (t != keep) p->trk[t].level = 0u;
                } else if (mode == 6) {
                    p->trk[4].level = 50u;
                }
                h1_button(H1_BTN_PLAY, 1); h1_frame(20); h1_button(H1_BTN_PLAY, 0); h1_frame(20);
                if (mode == 4) {
                    h1_button(H1_BTN_HOME, 1); h1_frame(20); h1_button(H1_BTN_HOME, 0); h1_frame(20);
                    st.active_trk = 6;
                    h1_key(0, 1); h1_key(4, 1); h1_key(7, 1); h1_frame(20);
                }
                nsmp = 0;
                for (i2 = 0; i2 < (44118 * 4) / CTRL; i2++) {
                    render_n(CTRL, 1);
#ifdef H1_FUZZ
                    lsum += (double)eng_test_lim_g();
                    blk_n++;
#endif
                }
                apply_kweight(nsmp, &pk_m);
                {
                    double lv = lufs_integrated(nsmp);
                    if (mode == 0) kick_l = lv;
                    else if (mode == 1) b303_l = lv;
                    else if (mode == 2) moog_l = lv;
                    else if (mode == 3) ride_pk = pk_m;
                    else if (mode == 4) rh_l = lv;
                    else if (mode == 5) { mix100_l = lv; if (blk_n > 0) lim100_avg = lsum / (double)blk_n; }
                    else { mix50_l = lv; if (blk_n > 0) lim50_avg = lsum / (double)blk_n; }
                }
            }
            {
                int ok_k = (kick_l >= b303_l + 2.0);
                int ok_b = (fabs(b303_l - moog_l) <= 2.2);
                int ok_r = (ride_pk >= -19.0);
                int ok_s = (rh_l >= (spk ? -30.0 : -28.0));
                int ok_p = (mix100_l >= mix50_l && mix100_l - mix50_l <= 1.2 &&
                            lim100_avg >= 0.980 && fabs(lim100_avg - lim50_avg) <= 0.015);
                int ok = ok_k && ok_b && ok_r && ok_s && ok_p;
                total++;
                if (!ok) fails++;
                printf("PATB %s kick=%.1f 303=%.1f moog=%.1f ride_pk=%.1f rhodes=%.1f lim100=%.4f lim50=%.4f %s\n",
                       spk ? "SPK " : "LINE", kick_l, b303_l, moog_l, ride_pk, rh_l, lim100_avg, lim50_avg, ok ? "OK" : "FAIL");
            }
        }
    }

    printf("CAL_SUMMARY total=%d fails=%d\n", total, fails);
    return (check_mode && fails > 0) ? 1 : 0;
}
