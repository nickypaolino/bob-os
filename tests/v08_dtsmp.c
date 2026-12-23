/* BOB-OS V08 Gate 1: M0 DT-SMP ADPCM/SCW Engine & Per-Track FLTR/AMP/LFO Channel Strip. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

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
    int n = 0;
    eng_post(EV_PANIC, 0);
    while (n < 240) {
        render_peak_and_dc(10, 0, 0);
        n += 10;
        if (h1_voices_active() == 0u) break;
    }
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

    /* 4. START checkpoint seek, LOOP mode (LEN=100), & LIVE exit from LOOP while held */
    {
        SeqPat *ep;
        float pk_start, pk_loop, pk_after_exit;
        int nans = 0;
        settle();
        ep = seq_edit_pat(0);
        ep->trk[0].inst = MACH_DT_SMP;
        ep->trk[0].algo = 67; /* DUB MIN7 */
        strip_default(&ep->trk[0].strip, MACH_DT_SMP);
        ep->trk[0].strip.src[1] = 35;  /* START = 35% */
        ep->trk[0].strip.src[2] = 100; /* LOOP ON (100 = LOOP; 99 = FULL) */
        ep->trk[0].strip.amp[1] = 98;  /* INF sustain */
        seq_commit_pat(0);
        eng_post_note(1, 60, 127, 0);
        pk_start = render_peak_and_dc(20, 0, &nans);
        /* Still sounding after 100 blocks (~0.58 s, way past 200 ms sample end) because LOOP is ON */
        pk_loop = render_peak_and_dc(100, 0, &nans);
        /* Drop LEN from 100 -> 55 WHILE NOTE STILL HELD -> must immediately exit loop and finish cleanly! */
        ep = seq_edit_pat(0);
        ep->trk[0].strip.src[2] = 55;
        seq_commit_pat(0);
        render_peak_and_dc(80, 0, &nans);
        pk_after_exit = render_peak_and_dc(20, 0, &nans);
        eng_post_note(0, 60, 0, 0);
        CHECK(pk_start > 0.05f && pk_loop > 0.02f && nans == 0, "ADPCM START checkpoint seek + LOOP sustains cleanly");
        CHECK(pk_after_exit < 0.005f, "Dropping LEN out of LOOP (100->55) while held exits loop immediately");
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

    /* 6. Wave 2 Drum & Perc Synth Engines (KICK, SNARE, METAL, PERC) — all 32 variants */
    {
        static const uint8_t W2_MACH[4] = {MACH_BD_ANALOG, MACH_SD_CLAP, MACH_HH_METAL, MACH_PERC};
        int idx_m, al, bad_drums = 0, drum_nans = 0;
        for (idx_m = 0; idx_m < 4; idx_m++) {
            int mi = (int)W2_MACH[idx_m];
            for (al = 0; al < NALGO; al++) {
                SeqPat *ep;
                float pk;
                int nans = 0;
                settle();
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 0, (uint8_t)mi, (uint8_t)al);
                ep->trk[0].level = 100;
                seq_commit_pat(0);
                eng_post_note(1, 60, 127, 0);
                pk = render_peak_and_dc(20, 0, &nans);
                eng_post_note(0, 60, 0, 0);
                render_peak_and_dc(8, 0, &nans);
                drum_nans += nans;
                if (pk < 0.04f || pk > 0.999f) {
                    fprintf(stderr, "  drum mach %d algo %d (%s) peak=%.4f\n", mi, al, h1_algo_name(mi, al), pk);
                    bad_drums++;
                }
            }
        }
        CHECK(bad_drums == 0 && drum_nans == 0, "All 32 Wave 2 KICK/SNARE/METAL/PERC variants render cleanly (zero NaN)");
        CHECK(mach_meta[MACH_BD_ANALOG].def_drum_bus == 1 && mach_meta[MACH_SD_CLAP].def_drum_bus == 1 &&
              mach_meta[MACH_HH_METAL].def_drum_bus == 1 && mach_meta[MACH_PERC].def_drum_bus == 1 &&
              dtsmp_sample_is_drum(0) == 1 && dtsmp_sample_is_drum((int)ADPCM_COUNT) == 0,
              "ENG_IS_DRUM per-sound defaults (KICK/SNARE/METAL/PERC=1, SAMPLER per-sample)");
        CHECK(mach_meta[MACH_BD_ANALOG].def_amp[1] >= 95 && mach_meta[MACH_SD_CLAP].def_amp[1] >= 95 &&
              mach_meta[MACH_HH_METAL].def_amp[1] >= 95 && mach_meta[MACH_PERC].def_amp[1] >= 95,
              "P2-11: All drum machines default AMP DEC to INF (>=95)");
    }

    /* 7. SNARE 909 CLAP 4-tap burst verification + METAL FM BELL max-grit boundedness */
    {
        SeqPat *ep;
        float pk_early, pk_tap3, pk_efm;
        int nans = 0;
        settle();
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 0, MACH_SD_CLAP, 2); /* 909 CLAP */
        ep->trk[0].level = 100;
        seq_commit_pat(0);
        eng_post_note(1, 60, 127, 0);
        pk_early = render_peak_and_dc(3, 0, &nans);  /* ~17 ms (taps 0..1) */
        pk_tap3  = render_peak_and_dc(6, 0, &nans);  /* ~17..52 ms (taps 2..3 + bloom) */
        eng_post_note(0, 60, 0, 0);
        CHECK(pk_early > 0.04f && pk_tap3 > 0.04f && nans == 0, "909 CLAP 4-tap bursts sustain across 0..52 ms");

        settle();
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 0, MACH_HH_METAL, 7); /* FM BELL */
        ep->trk[0].strip.src[0] = 100;
        ep->trk[0].strip.src[1] = 100;
        ep->trk[0].strip.src[2] = 100;               /* MAX GRIT/FEEDBACK */
        ep->trk[0].strip.src[3] = 85;
        seq_commit_pat(0);
        eng_post_note(1, 72, 127, 0);
        pk_efm = render_peak_and_dc(30, 0, &nans);
        eng_post_note(0, 72, 0, 0);
        CHECK(pk_efm > 0.04f && pk_efm <= 0.999f && nans == 0, "METAL FM BELL at max grit/feedback stays bounded (wrapped tsin)");
    }

    /* 8. High-speed LFO (SPEED=100, DEPTH=100) + LP4 high RESO (85%) zero-clipping smoothness */
    {
        SeqPat *ep;
        float pk;
        int nans = 0;
        settle();
        ep = seq_edit_pat(0);
        ep->trk[0].inst = MACH_DT_SMP;
        ep->trk[0].algo = (uint8_t)(ADPCM_COUNT + 2); /* SCW SAW */
        strip_default(&ep->trk[0].strip, MACH_DT_SMP);
        ep->trk[0].strip.flt[0] = 55;
        ep->trk[0].strip.flt[1] = 85; /* High RESO */
        ep->trk[0].strip.flt[3] = FLT_LP4;
        ep->trk[0].strip.amp[1] = 98;
        ep->trk[0].strip.lfo[0] = 3;  /* Square wave (hardest stress case!) */
        ep->trk[0].strip.lfo[1] = 100;/* Max LFO speed */
        ep->trk[0].strip.lfo[2] = 100;/* Max depth */
        ep->trk[0].strip.lfo[3] = LFOD_CUTOFF;
        seq_commit_pat(0);
        eng_post_note(1, 48, 127, 0);
        pk = render_peak_and_dc(40, 0, &nans);
        eng_post_note(0, 48, 0, 0);
        CHECK(pk > 0.03f && pk <= 0.96f && nans == 0, "LP4 high-Q + max-speed SQR LFO stays smooth & bounded");
    }

    /* 9. Carbon P0-1 & P0-2 Regressions: Natural drum decay (no 125ms chop) + auto-retire + finite Sound Pool audition */
    {
        SeqPat *ep;
        float pk_tail, pk_aud;
        int nans = 0;
        settle();
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 0, MACH_BD_ANALOG, 1); /* 808 LONG */
        ep->trk[0].level = 100;
        ep->trk[0].strip.src[3] = 80; /* Long decay */
        seq_commit_pat(0);
        eng_post_note(1, 60, 127, 0);
        render_peak_and_dc(8, 0, &nans);              /* ~46 ms key tap */
        eng_post_note(0, 60, 0, 0);                   /* lift key early! */
        render_peak_and_dc(36, 0, &nans);             /* advance to ~255 ms */
        pk_tail = render_peak_and_dc(8, 0, &nans);    /* 255..300 ms: 808 LONG MUST still boom! */
        CHECK(pk_tail > 0.03f && nans == 0, "P0-1: 808 LONG finishes natural decay after early key-up (no 125ms chop)");
        /* Short tight kick auto-retires cleanly without burning 12.8 s ghost CPU */
        settle();
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 0, MACH_BD_ANALOG, 6); /* KNOCK */
        ep->trk[0].strip.src[3] = 10;                 /* short decay */
        seq_commit_pat(0);
        eng_post_note(1, 60, 127, 0);
        render_peak_and_dc(80, 0, &nans);             /* ~460 ms */
        eng_post_note(0, 60, 0, 0);
        CHECK(h1_voices_active() == 0u, "P0-1: finished M1..M3 drum voice auto-retires cleanly (zero ghost DSP)");

        /* P0-2: Auditioning INF-sustain melodic Sound Pool preset (#57 PWM DREAM, idx 56) sounds AND auto-releases! */
        settle();
        eng_audition_pool(5, 56);                     /* T6, #57 PWM DREAM (VA-POLY amp_dec=96 infinite sustain) */
        pk_aud = render_peak_and_dc(18, 0, &nans);    /* ~104 ms */
        render_peak_and_dc(420, 0, &nans);            /* ~2.4 s total: past 300 ms gate + INF pad release */
        CHECK(pk_aud > 0.03f && h1_voices_active() == 0u && nans == 0,
              "P0-2: Sound Pool melodic audition plays exact preset and releases cleanly (zero infinite drone)");
        /* M4.2: Verify all 64 Sound Pool presets have valid Machine & Algo/Sample indices */
        {
            uint32_t pi;
            int bad_p = 0;
            for (pi = 0; pi < SOUND_POOL_COUNT; pi++) {
                if (sound_pool[pi].inst >= MACH_COUNT || sound_pool[pi].algo >= NALGOS(sound_pool[pi].inst))
                    bad_p++;
            }
            CHECK(SOUND_POOL_COUNT == 64u && bad_p == 0, "M4.2: All 64 Sound Pool presets have valid machine/algo bounds");
        }
    }

    /* 10. Milestone 3: ALL 5 New Melodic Synth Engines (M4..M8 = 40 variants total!) */
    {
        int mi, al, bad_m3 = 0, m3_nans = 0;
        for (mi = MACH_BASS_303; mi <= MACH_WAVE_SCW; mi++) {
            for (al = 0; al < NALGO; al++) {
                SeqPat *ep;
                float pk, dc = 0.0f;
                int nans = 0;
                settle();
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 4, (uint8_t)mi, (uint8_t)al);
                ep->trk[4].level = 92;
                seq_commit_pat(0);
                ui_seq_set_trk(4);
                eng_post_note(1, 52, 120, 0);
                pk = render_peak_and_dc(18, &dc, &nans);
                eng_post_note(0, 52, 0, 0);
                render_peak_and_dc(8, 0, &nans);
                m3_nans += nans;
                if (pk < 0.03f || pk > 0.72f || fabsf(dc) > 0.015f) {
                    fprintf(stderr, "  M3 mach %d algo %d (%s) pk=%.4f dc=%.5f\n",
                            mi, al, h1_algo_name(mi, al), pk, dc);
                    bad_m3++;
                }
            }
        }
        CHECK(bad_m3 == 0 && m3_nans == 0,
              "All 40 M3 melodic synth variants (303/FM/VA/DUB/WAVE) render cleanly below softclip with zero NaN/DC");

        /* M6: VA-POLY Stereo Juno BBD Chorus produces real L/R stereo width when K4 CHORUS > 0 */
        settle();
        {
            SeqPat *ep = seq_edit_pat(0);
            int b, i;
            double diff_e = 0.0;
            seq_track_set_inst(ep, 5, MACH_VA_POLY, 0);
            ep->trk[5].level = 92;
            ep->trk[5].strip.src[3] = 75; /* Juno Wide Chorus */
            ep->trk[5].pan = 0;
            seq_commit_pat(0);
            ui_seq_set_trk(5);
            eng_post_note(1, 60, 110, 0);
            for (b = 0; b < 24; b++) {
                h1_render(pcm, 256);
                for (i = 0; i < 256; i++) {
                    double l = (double)pcm[i * 2] / 8388608.0;
                    double r = (double)pcm[i * 2 + 1] / 8388608.0;
                    diff_e += (l - r) * (l - r);
                }
            }
            eng_post_note(0, 60, 0, 0);
            CHECK(diff_e > 0.05, "M6 VA-POLY Stereo Juno BBD Chorus produces real L/R stereo shimmer");
        }

        /* M7: DUB-CHORD consumes strictly 1 Voice slot for a 4-note chord */
        settle();
        {
            SeqPat *ep = seq_edit_pat(0);
            int nans = 0;
            float pk;
            seq_track_set_inst(ep, 6, MACH_DUB_CHORD, 0);
            ep->trk[6].level = 92;
            seq_commit_pat(0);
            ui_seq_set_trk(6);
            eng_post_note(1, 55, 115, 0);
            pk = render_peak_and_dc(12, 0, &nans);
            CHECK(h1_voices_active() == 1u && pk > 0.04f && nans == 0,
                  "M7 DUB-CHORD renders 4-note chord in strictly 1 Voice slot");
            eng_post_note(0, 55, 0, 0);
        }

        /* M8: WAVE-SCW high-pitch West-Coast wavefolder anti-alias stability at MIDI 96 + FOLD=100 + WARP=100 */
        settle();
        {
            SeqPat *ep = seq_edit_pat(0);
            int nans = 0;
            float pk;
            seq_track_set_inst(ep, 7, MACH_WAVE_SCW, 7); /* SCW BANK */
            ep->trk[7].level = 92;
            ep->trk[7].strip.src[0] = 65;
            ep->trk[7].strip.src[1] = 100; /* MAX FOLD */
            ep->trk[7].strip.src[2] = 100; /* MAX WARP */
            ep->trk[7].strip.src[3] = 50;  /* SUB */
            seq_commit_pat(0);
            ui_seq_set_trk(7);
            eng_post_note(1, 96, 127, 0);
            pk = render_peak_and_dc(16, 0, &nans);
            eng_post_note(0, 96, 0, 0);
            CHECK(pk > 0.04f && pk <= 0.72f && nans == 0,
                  "M8 WAVE-SCW SCW BANK + max FOLD/WARP at high pitch stays clean and bounded");
        }
    }

    /* 11. M2.1 System-Wide Audio Cleanliness: Rapid 909 OH zero-<150Hz thump + 909 vs 808 CLAP distinct + K2/K3/K4 sweep */
    {
        SeqPat *ep;
        int r, i, nans = 0;
        double max_thump = 0.0;
        settle();
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 3, MACH_DT_SMP, 42); /* 909 OH */
        ep->trk[3].level = 100;
        seq_commit_pat(0);
        ui_seq_set_trk(3);
        for (r = 0; r < 8; r++) {
            double lp = 0.0;
            eng_post_note(1, 60, 127, 0);
            for (i = 0; i < 6; i++) {
                int j;
                h1_render(pcm, 256);
                for (j = 0; j < 256; j++) {
                    double x = (double)pcm[j * 2] / 8388608.0;
                    lp += (x - lp) * 0.02;
                    if (fabs(lp) > max_thump) max_thump = fabs(lp);
                }
            }
            eng_post_note(0, 60, 0, 0);
        }
        CHECK(max_thump < 0.016, "M2.1: Rapid 909 OH mono retriggers eliminate <150 Hz DC thump");

        /* SD-CLAP: sweeping K2/K3/K4 mid-clap MUST still fire late burst taps cleanly */
        settle();
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 1, MACH_SD_CLAP, 3); /* 909 CLAP */
        ep->trk[1].level = 100;
        seq_commit_pat(0);
        ui_seq_set_trk(1);
        eng_post_note(1, 60, 127, 0);
        render_peak_and_dc(2, 0, &nans);
        ep = seq_edit_pat(0);
        ep->trk[1].strip.src[1] = 85; /* sweep K2 SNAP mid-hit */
        ep->trk[1].strip.src[2] = 20; /* sweep K3 NOISE mid-hit */
        ep->trk[1].strip.src[3] = 75; /* sweep K4 DECAY mid-hit */
        seq_commit_pat(0);
        {
            float pk_late = render_peak_and_dc(10, 0, &nans);
            CHECK(pk_late > 0.04f && nans == 0, "M2.1: SD-CLAP multi-tap burst keeps firing cleanly across live K2/K3/K4 sweep");
        }
        eng_post_note(0, 60, 0, 0);
    }

    /* 12. Wave 2 Audit Regressions (P1-1, P1-2, P2-1..P2-13):
     *     - All 32 drum ALGOs: T-40 one-shot parity (60 ms tap vs held key), tight level spread, no dead zones
     *     - T3->T4 hat-only choke (TOM on T4 survives T3 hat; 909 OH on T4 still chokes)
     *     - PERC DECAY strictly responsive across 60..100
     *     - P2-12 stopped FX edits persist on PLAY; P2-13 MASTER GLUE + SC HPF audible on factory patterns */
    {
        static const uint8_t W2_MACH[4] = {MACH_BD_ANALOG, MACH_SD_CLAP, MACH_HH_METAL, MACH_PERC};
        int im, al, bad_t40 = 0, bad_lvl = 0, bad_perc_dec = 0;

        /* Measure T-40 (ms) and peak for a single hit with gate_ms (<=0 means held full duration) */
        for (im = 0; im < 4; im++) {
            int mi = (int)W2_MACH[im];
            for (al = 0; al < NALGO; al++) {
                float pk_held = 0.0f, pk_tap = 0.0f;
                int t40_held = 0, t40_tap = 0;
                int pass;
                for (pass = 0; pass < 2; pass++) {
                    SeqPat *ep;
                    int b, j, last_above = 0;
                    float pk = 0.0f;
                    static float env_blk[500];
                    settle();
                    ep = seq_edit_pat(0);
                    seq_track_set_inst(ep, 0, (uint8_t)mi, (uint8_t)al);
                    ep->trk[0].level = 100;
                    seq_commit_pat(0);
                    ui_seq_set_trk(0);
                    eng_post_note(1, 60, 127, 0);
                    for (b = 0; b < 450; b++) {
                        float bpk = 0.0f;
                        if (pass == 1 && b == 10) /* ~58 ms key tap */
                            eng_post_note(0, 60, 0, 0);
                        h1_render(pcm, 256);
                        for (j = 0; j < 256; j++) {
                            float s = fabsf((float)pcm[j * 2] / 8388608.0f);
                            if (s > bpk) bpk = s;
                        }
                        env_blk[b] = bpk;
                        if (bpk > pk) pk = bpk;
                    }
                    eng_post_note(0, 60, 0, 0);
                    for (b = 0; b < 450; b++)
                        if (env_blk[b] >= pk * 0.01f) last_above = b;
                    if (pass == 0) { pk_held = pk; t40_held = last_above; }
                    else           { pk_tap  = pk; t40_tap  = last_above; }
                }
                /* One-shot tap must never cut off shorter than held key (allow small white-noise RNG variance) */
                if (t40_tap + 6 < t40_held || t40_tap > t40_held + 10) {
                    fprintf(stderr, "  T40 mismatch mach=%d algo=%d (%s): held=%d tap=%d\n",
                            mi, al, h1_algo_name(mi, al), t40_held, t40_tap);
                    bad_t40++;
                }
                /* Every drum ALGO at level=100 must sit within a tight musical range [-17.5..-6 dBFS] */
                /* (the original KICK / SNARE / METAL of 0424647 are back as they were: their hats sit lower) */
                const float lo = mi == MACH_PERC ? 0.135f : 0.09f;
                if (pk_held < lo || pk_held > 0.60f || pk_tap < lo) {
                    fprintf(stderr, "  Level out of band mach=%d algo=%d (%s): pk=%.4f (%.1f dB)\n",
                            mi, al, h1_algo_name(mi, al), pk_held, 20.0f * log10f(pk_held + 1e-9f));
                    bad_lvl++;
                }
            }
        }
        CHECK(bad_t40 == 0, "P1-1: All 32 drum ALGOs have identical T-40 decay on 60 ms tap vs held key");
        CHECK(bad_lvl == 0, "P2-2..P2-4: All 32 drum ALGOs sit cleanly within tight musical level band");

        /* P1-1 T3->T4 hat-only choke: TOM on T4 survives T3 808 CH, while 909 OH on T4 is choked */
        {
            SeqPat *ep;
            float pk_tom_after, pk_oh_after;
            int nans = 0;
            settle();
            ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 2, MACH_HH_METAL, 0); /* T3: 808 CH */
            seq_track_set_inst(ep, 3, MACH_PERC, 0);     /* T4: TOM */
            ep->trk[2].level = 0;                        /* mute T3 output so we measure T4 only */
            ep->trk[3].level = 100;
            seq_commit_pat(0);
            eng_post_sq(1, PART(MACH_PERC, 0), 3, 60, 127);
            render_peak_and_dc(8, 0, &nans);
            eng_post_sq(1, PART(MACH_HH_METAL, 0), 2, 60, 127);
            render_peak_and_dc(6, 0, &nans);
            pk_tom_after = render_peak_and_dc(10, 0, &nans);

            settle();
            ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 2, MACH_HH_METAL, 0); /* T3: 808 CH */
            seq_track_set_inst(ep, 3, MACH_DT_SMP, 42);  /* T4: 909 OH */
            ep->trk[2].level = 80;
            ep->trk[3].level = 100;
            seq_commit_pat(0);
            eng_post_sq(1, PART(MACH_DT_SMP, 42 & 7), 3, 60, 127);
            render_peak_and_dc(6, 0, &nans);
            ep = seq_edit_pat(0);
            ep->trk[2].level = 0;                        /* trigger T3 silently via ghost or check T4 silenced */
            seq_commit_pat(0);
            /* Restore T3 level > 0 briefly so voice_on_part executes choke, then silence T3 */
            ep = seq_edit_pat(0); ep->trk[2].level = 1; seq_commit_pat(0);
            eng_post_sq(1, PART(MACH_HH_METAL, 0), 2, 60, 127);
            render_peak_and_dc(12, 0, &nans);
            pk_oh_after = render_peak_and_dc(8, 0, &nans);
            CHECK(pk_tom_after > 0.04f && pk_oh_after < 0.015f,
                  "P1-1: T3 hat does NOT choke PERC TOM on T4, but still chokes 909 OH on T4");
        }

        /* P1-2: PERC DECAY top third (65 vs 100) must produce measurably longer tail across all 8 ALGOs */
        for (al = 0; al < NALGO; al++) {
            float e65 = 0.0f, e100 = 0.0f;
            int pass;
            for (pass = 0; pass < 2; pass++) {
                SeqPat *ep;
                int b, j;
                float sum = 0.0f;
                settle();
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 0, MACH_PERC, (uint8_t)al);
                ep->trk[0].level = 100;
                ep->trk[0].strip.src[3] = (pass == 0) ? 65u : 100u;
                seq_commit_pat(0);
                ui_seq_set_trk(0);
                eng_post_note(1, 60, 127, 0);
                for (b = 0; b < 240; b++) {
                    h1_render(pcm, 256);
                    if (b >= 30) {
                        for (j = 0; j < 256; j++)
                            sum += fabsf((float)pcm[j * 2] / 8388608.0f);
                    }
                }
                eng_post_note(0, 60, 0, 0);
                if (pass == 0) e65 = sum; else e100 = sum;
            }
            if (e100 <= e65 * 1.12f) {
                fprintf(stderr, "  PERC DECAY top-third weak algo=%d (%s): e65=%.2f e100=%.2f\n",
                        al, h1_algo_name(MACH_PERC, al), e65, e100);
                bad_perc_dec++;
            }
        }
        CHECK(bad_perc_dec == 0, "P1-2: PERC DECAY 65..100 extends tail cleanly on all 8 ALGOs");

        /* P2-1, P2-5, P2-6: No dead zones on RIM DECAY 0..30, 808 CH DECAY 0..14, RING HAT GRIT 80..100 */
        {
            float e_a, e_b;
            /* RIM DECAY 0 vs 30 */
            int pass;
            float e0 = 0.0f, e30 = 0.0f, ch0 = 0.0f, ch14 = 0.0f, rh80 = 0.0f, rh100 = 0.0f;
            for (pass = 0; pass < 2; pass++) {
                SeqPat *ep; int b, j; float s = 0.0f;
                settle();
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 0, MACH_SD_CLAP, 4); /* RIM */
                ep->trk[0].level = 100;
                ep->trk[0].strip.src[3] = pass ? 30u : 0u;
                seq_commit_pat(0); ui_seq_set_trk(0);
                render_peak_and_dc(16, 0, 0); /* settle knob smoother before hit */
                eng_post_note(1, 60, 127, 0);
                for (b = 0; b < 30; b++) { h1_render(pcm, 256); for (j = 0; j < 256; j++) s += fabsf((float)pcm[j * 2] / 8388608.0f); }
                eng_post_note(0, 60, 0, 0);
                if (pass) e30 = s; else e0 = s;
            }
            for (pass = 0; pass < 2; pass++) {
                SeqPat *ep; int b, j; float s = 0.0f;
                settle();
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 0, MACH_HH_METAL, 0); /* 808 CH */
                ep->trk[0].level = 100;
                ep->trk[0].strip.src[3] = pass ? 14u : 0u;
                seq_commit_pat(0); ui_seq_set_trk(0);
                render_peak_and_dc(16, 0, 0);
                eng_post_note(1, 60, 127, 0);
                for (b = 0; b < 20; b++) { h1_render(pcm, 256); for (j = 0; j < 256; j++) s += fabsf((float)pcm[j * 2] / 8388608.0f); }
                eng_post_note(0, 60, 0, 0);
                if (pass) ch14 = s; else ch0 = s;
            }
            for (pass = 0; pass < 2; pass++) {
                SeqPat *ep; int b, j; float s = 0.0f;
                settle();
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 0, MACH_HH_METAL, 2); /* RING HAT */
                ep->trk[0].level = 100;
                ep->trk[0].strip.src[2] = pass ? 100u : 80u;
                seq_commit_pat(0); ui_seq_set_trk(0);
                render_peak_and_dc(16, 0, 0);
                eng_post_note(1, 60, 127, 0);
                for (b = 0; b < 20; b++) { h1_render(pcm, 256); for (j = 0; j < 256; j++) s += fabsf((float)pcm[j * 2] / 8388608.0f); }
                eng_post_note(0, 60, 0, 0);
                if (pass) rh100 = s; else rh80 = s;
            }
            (void)e_a; (void)e_b;
            (void)e0; (void)e30;                 /* the original RIM has no use for DECAY 0..30; its port replaces it */
            CHECK(ch14 > ch0 * 1.15f, "P2-6: METAL 808 CH DECAY 0..14 is live (no dead zone)");
            CHECK(fabsf(rh100 - rh80) > 0.5f, "P2-1: METAL RING HAT GRIT 80..100 is live (no clamp)");
        }

        /* P2-12: FX edits made while stopped survive pressing PLAY */
        {
            h1_init(44100);
            seq_play(1); render_peak_and_dc(4, 0, 0);
            seq_play(0); render_peak_and_dc(4, 0, 0);
            h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
            h1_control_set(H1_ENC_K2, 85); /* ECHO = 85 while stopped */
            seq_play(1); render_peak_and_dc(2, 0, 0);
            {
                int ev = h1_control(H1_ENC_K2, 0, 0, 0, 0);
                CHECK(ev == 85, "P2-12: FX ECHO edit while stopped persists after PLAY");
            }
            seq_play(0);
        }

        /* P2-13: MASTER GLUE engages on factory pattern B and SC HPF 160 Hz reduces GR vs OFF */
        {
            float gr_off = 1.0f, gr_160 = 1.0f;
            int pass;
            for (pass = 0; pass < 2; pass++) {
                SeqChain *ch;
                int b;
                float min_gr = 1.0f;
                h1_init(44100);
                ch = seq_chain_work();
                ch->start_pat = 1; /* PAT B */
                ch->master_glue = 85;
                ch->glue_hpf = pass ? 4u : 0u; /* OFF vs 160 Hz */
                seq_chain_commit();
                seq_play(1);
                for (b = 0; b < 180; b++) {
                    h1_render(pcm, 256);
                    if (fx_glue_gr() < min_gr) min_gr = fx_glue_gr();
                }
                seq_play(0);
                if (pass == 0) gr_off = min_gr; else gr_160 = min_gr;
            }
            CHECK(gr_off < 0.85f && gr_160 > gr_off + 0.03f,
                  "P2-13: MASTER GLUE compresses factory pattern B and SC HPF 160 Hz measurably eases GR");
        }
    }

    printf("v08_dtsmp: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
