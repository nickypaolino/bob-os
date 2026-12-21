/* BOB-OS V08 Gate 1: M0 DT-SMP ADPCM/SCW Engine & Per-Track FLTR/AMP/LFO Channel Strip. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"

static int pass_n, fail_n;
#define CHECK(cond, msg) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } \
} while (0)

static int32_t pcm[256 * 2];

static float render_peak_and_dc(int blocks, float *out_dc, int *out_nan)
{
    int b, i;
    double sum = 0.0;
    float pk = 0.0f;
    int nans = 0;
    int total = blocks * 256;
    for (b = 0; b < blocks; b++) {
        h1_render(pcm, 256);
        for (i = 0; i < 256; i++) {
            float l = (float)pcm[i * 2] / 8388608.0f;
            float r = (float)pcm[i * 2 + 1] / 8388608.0f;
            if (l != l || r != r) nans++;
            if (fabsf(l) > pk) pk = fabsf(l);
            if (fabsf(r) > pk) pk = fabsf(r);
            sum += 0.5 * (double)(l + r);
        }
    }
    if (out_dc) *out_dc = (float)(sum / (double)total);
    if (out_nan) *out_nan = nans;
    return pk;
}

static void settle(void)
{
    eng_post(EV_PANIC, 0);
    render_peak_and_dc(40, 0, 0);
}

int main(void)
{
    int sid, mode;
    h1_init(44100);

    /* 1. Verify all 85 ADPCM samples + 32 SCWs trigger cleanly with real audio, zero NaN */
    {
        int bad_samples = 0, total_nan = 0;
        for (sid = 0; sid < (int)SMP_COUNT; sid++) {
            SeqPat *ep = seq_edit_pat(0);
            float dc = 0.0f, pk;
            int nans = 0;
            ep->trk[0].inst = MACH_DT_SMP;
            ep->trk[0].algo = (uint8_t)sid;
            ep->trk[0].level = 100;
            strip_default(&ep->trk[0].strip, MACH_DT_SMP);
            seq_commit_pat(0);
            h1_frame(10);
            eng_post_note(1, 60, 127, 0);
            pk = render_peak_and_dc(12, &dc, &nans);
            eng_post_note(0, 60, 0, 0);
            render_peak_and_dc(8, 0, &nans);
            total_nan += nans;
            if (pk < 0.04f || pk > 0.999f) {
                fprintf(stderr, "  sample %d (%s) peak=%.4f\n", sid, dtsmp_sample_name(sid), pk);
                bad_samples++;
            }
        }
        CHECK(bad_samples == 0, "all 117 ADPCM+SCW samples play cleanly in range [0.04, 0.999]");
        CHECK(total_nan == 0, "zero NaNs across all 117 samples");
    }

    /* 2. Exact SCW pitch accuracy (A4 = MIDI 69 = 440.0 Hz, zero 2x pitch bug!) */
    {
        SeqPat *ep;
        int b, i, crossings = 0;
        float prev = 0.0f;
        int32_t sbuf[256 * 2];
        double est_hz;
        settle();
        ep = seq_edit_pat(0);
        ep->trk[0].inst = MACH_DT_SMP;
        ep->trk[0].algo = (uint8_t)ADPCM_COUNT; /* SCW SINE */
        ep->trk[0].level = 100;
        strip_default(&ep->trk[0].strip, MACH_DT_SMP);
        ep->trk[0].strip.flt[0] = 100; /* filter wide open */
        ep->trk[0].strip.amp[1] = 98;  /* INF sustain */
        seq_commit_pat(0);
        eng_post_note(1, 69, 127, 0);  /* A4 = 440 Hz */
        /* Skip first 4 blocks of attack/limiter warm-up, measure 80 blocks = 20480 samples */
        for (b = 0; b < 4; b++) h1_render(sbuf, 256);
        for (b = 0; b < 80; b++) {
            h1_render(sbuf, 256);
            for (i = 0; i < 256; i++) {
                float cur = (float)sbuf[i * 2];
                if (prev <= 0.0f && cur > 0.0f) crossings++;
                prev = cur;
            }
        }
        eng_post_note(0, 69, 0, 0);
        est_hz = (double)crossings * 44100.0 / (80.0 * 256.0);
        CHECK(fabs(est_hz - 440.0) < 3.0, "SCW SINE at MIDI 69 pitches at exact 440 Hz (no 2x error)");
    }

    /* 3. SRR transient priming: with BIT/SRR at 80%, first block sample 0..15 must be non-zero */
    {
        SeqPat *ep;
        int i, nonzero_head = 0;
        settle();
        ep = seq_edit_pat(0);
        ep->trk[0].inst = MACH_DT_SMP;
        ep->trk[0].algo = 0; /* 909 PUNCH */
        strip_default(&ep->trk[0].strip, MACH_DT_SMP);
        ep->trk[0].strip.src[3] = 80; /* heavy BIT/SRR */
        seq_commit_pat(0);
        eng_post_note(1, 60, 127, 0);
        h1_render(pcm, 256); /* block 1 warms 1-block lookahead limiter */
        h1_render(pcm, 256); /* block 2 has the fresh attack transient */
        for (i = 0; i < 32; i++)
            if (abs(pcm[i * 2]) > 2000) nonzero_head++;
        CHECK(nonzero_head > 0, "DT-SMP srr_phase primed to 1.0f (no stale silent transient under BIT/SRR)");
    }

    /* 4. START checkpoint seek & LOOP mode */
    {
        SeqPat *ep;
        float pk_start, pk_loop;
        int nans = 0;
        settle();
        ep = seq_edit_pat(0);
        ep->trk[0].inst = MACH_DT_SMP;
        ep->trk[0].algo = 67; /* DUB MIN7 */
        strip_default(&ep->trk[0].strip, MACH_DT_SMP);
        ep->trk[0].strip.src[1] = 35; /* START = 35% */
        ep->trk[0].strip.src[2] = 95; /* LOOP ON */
        ep->trk[0].strip.amp[1] = 98; /* INF sustain */
        seq_commit_pat(0);
        eng_post_note(1, 60, 127, 0);
        pk_start = render_peak_and_dc(20, 0, &nans);
        /* Still sounding after 120 blocks (~0.7 s, way past 200 ms sample end) because LOOP is ON */
        pk_loop = render_peak_and_dc(100, 0, &nans);
        eng_post_note(0, 60, 0, 0);
        CHECK(pk_start > 0.05f && pk_loop > 0.02f && nans == 0, "ADPCM START checkpoint seek + LOOP sustains cleanly");
    }

    /* 5. Unified Per-Track FLTR (all 5 modes incl. click-free DJ sweep) + AMP Drive + LFO */
    {
        float max_dj_step = 0.0f, prev_s = 0.0f;
        int nans = 0;
        for (mode = 0; mode < FLT_NTYPES; mode++) {
            SeqPat *ep;
            float pk;
            settle();
            ep = seq_edit_pat(0);
            ep->trk[0].inst = MACH_DT_SMP;
            ep->trk[0].algo = (uint8_t)(ADPCM_COUNT + 2); /* SCW SAW */
            strip_default(&ep->trk[0].strip, MACH_DT_SMP);
            ep->trk[0].strip.flt[0] = 45;
            ep->trk[0].strip.flt[1] = 35;
            ep->trk[0].strip.flt[2] = 75;
            ep->trk[0].strip.flt[3] = (uint8_t)mode;
            ep->trk[0].strip.amp[1] = 98;
            ep->trk[0].strip.amp[3] = 55; /* Overdrive */
            ep->trk[0].strip.lfo[0] = 0;
            ep->trk[0].strip.lfo[1] = 55;
            ep->trk[0].strip.lfo[2] = 80; /* positive LFO depth */
            ep->trk[0].strip.lfo[3] = LFOD_CUTOFF;
            ep->trk[0].strip.lfo_mode = LFO_TRIG;
            seq_commit_pat(0);
            eng_post_note(1, 48, 127, 0);
            pk = render_peak_and_dc(24, 0, &nans);
            eng_post_note(0, 48, 0, 0);
            CHECK(pk > 0.05f && pk <= 0.999f, "Track SVF mode + Drive + LFO produces clean bounded audio");
        }
        /* Sweep DJ filter slowly across 44..56 to verify ZERO deadband hard-switch click */
        settle();
        {
            SeqPat *ep = seq_edit_pat(0);
            int c, i;
            ep->trk[0].inst = MACH_DT_SMP;
            ep->trk[0].algo = (uint8_t)ADPCM_COUNT; /* SCW SINE (smooth signal exposes any click) */
            strip_default(&ep->trk[0].strip, MACH_DT_SMP);
            ep->trk[0].strip.flt[0] = 44;
            ep->trk[0].strip.flt[1] = 10;
            ep->trk[0].strip.flt[3] = FLT_DJ;
            ep->trk[0].strip.amp[1] = 98;
            seq_commit_pat(0);
            eng_post_note(1, 48, 127, 0);
            render_peak_and_dc(6, 0, &nans);
            for (c = 44; c <= 56; c++) {
                ep = seq_edit_pat(0);
                ep->trk[0].strip.flt[0] = (uint8_t)c;
                seq_commit_pat(0);
                h1_render(pcm, 256);
                for (i = 0; i < 256; i++) {
                    float s = (float)pcm[i * 2] / 8388608.0f;
                    float d = fabsf(s - prev_s);
                    if (c > 44 && d > max_dj_step) max_dj_step = d;
                    prev_s = s;
                }
            }
            eng_post_note(0, 48, 0, 0);
        }
        CHECK(max_dj_step < 0.08f && nans == 0, "DJ filter sweep across 44..56 is click-free (no deadband pop)");
    }

    printf("v08_dtsmp: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
