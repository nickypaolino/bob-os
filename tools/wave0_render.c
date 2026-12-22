/* bobOS V08 — Wave 0 Offline Audio Render & Objective Gain-Staging / Stereo Audit Harness.
 * Renders clean 44,118 Hz stereo 16-bit WAVs of every current (0424647) engine, preset, and
 * full demo jam, and writes objective audio + struct-size telemetry JSON.
 *
 * Build & run:
 *   cc -std=c99 -O2 -ffp-contract=off -Icore core/h1.c ... tools/wave0_render.c -o build/wave0_render -lm
 *   ./build/wave0_render <out_dir>
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"

#define W0_SR 44118u
#define W0_CHUNK 256u

typedef struct ClipStats {
    char id[40];
    char wave[16];
    char title[64];
    char engine[32];
    char desc[128];
    uint32_t frames;
    double peak_l_db, peak_r_db;
    double rms_l_db, rms_r_db;
    double lr_rms_diff_db;
    double dc_l, dc_r;
    double corr;
    uint32_t clips_l, clips_r;
    double crest_db;
} ClipStats;

static ClipStats g_stats[32];
static int g_nstats = 0;

static void write_wav_hdr(FILE *f, uint32_t frames, uint32_t sr)
{
    uint32_t data = frames * 4u, riff = 36u + data, br = sr * 4u;
    uint16_t pcm = 1u, ch = 2u, ba = 4u, bits = 16u;
    uint32_t fmtlen = 16u;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmtlen, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
    fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

typedef struct Rec {
    FILE *f;
    uint32_t frames;
    double pk_l, pk_r;
    double sq_l, sq_r;
    double sum_l, sum_r;
    double prod_lr;
    uint32_t cl_l, cl_r;
    uint32_t now_ms;
} Rec;

static void rec_open(Rec *rc, const char *outdir, const char *id)
{
    char path[512];
    memset(rc, 0, sizeof *rc);
    snprintf(path, sizeof path, "%s/%s.wav", outdir, id);
    rc->f = fopen(path, "wb");
    if (!rc->f) { perror(path); exit(1); }
    write_wav_hdr(rc->f, 0, W0_SR);
}

static void rec_step(Rec *rc, uint32_t frames)
{
    static int32_t buf[W0_CHUNK * 2];
    while (frames > 0) {
        uint32_t n = frames > W0_CHUNK ? W0_CHUNK : frames;
        uint32_t i;
        h1_render(buf, n);
        for (i = 0; i < n; i++) {
            int32_t l24 = buf[i * 2];
            int32_t r24 = buf[i * 2 + 1];
            int32_t l16 = l24 >> 8;
            int32_t r16 = r24 >> 8;
            if (l16 > 32767) { l16 = 32767; rc->cl_l++; }
            else if (l16 < -32768) { l16 = -32768; rc->cl_l++; }
            else if (l16 == 32767 || l16 == -32768) rc->cl_l++;
            if (r16 > 32767) { r16 = 32767; rc->cl_r++; }
            else if (r16 < -32768) { r16 = -32768; rc->cl_r++; }
            else if (r16 == 32767 || r16 == -32768) rc->cl_r++;

            {
                int16_t s[2] = {(int16_t)l16, (int16_t)r16};
                fwrite(s, 2, 2, rc->f);
            }
            {
                double fl = (double)l24 / 8388608.0;
                double fr = (double)r24 / 8388608.0;
                double al = fabs(fl), ar = fabs(fr);
                if (al > rc->pk_l) rc->pk_l = al;
                if (ar > rc->pk_r) rc->pk_r = ar;
                rc->sq_l += fl * fl;
                rc->sq_r += fr * fr;
                rc->sum_l += fl;
                rc->sum_r += fr;
                rc->prod_lr += fl * fr;
            }
        }
        rc->frames += n;
        frames -= n;
        rc->now_ms = (uint32_t)(((uint64_t)rc->frames * 1000u) / W0_SR);
    }
}

static void rec_ms(Rec *rc, uint32_t ms)
{
    uint32_t f = (uint32_t)(((uint64_t)ms * W0_SR) / 1000u);
    rec_step(rc, f);
}

static double to_db(double v)
{
    if (v <= 1e-9) return -99.0;
    return 20.0 * log10(v);
}

static void rec_close(Rec *rc, const char *id, const char *wave,
                      const char *title, const char *engine, const char *desc)
{
    ClipStats *cs = &g_stats[g_nstats++];
    double n = rc->frames > 0 ? (double)rc->frames : 1.0;
    double rms_l = sqrt(rc->sq_l / n);
    double rms_r = sqrt(rc->sq_r / n);
    double dc_l = rc->sum_l / n;
    double dc_r = rc->sum_r / n;
    double var_l = rc->sq_l / n - dc_l * dc_l;
    double var_r = rc->sq_r / n - dc_r * dc_r;
    double cov = rc->prod_lr / n - dc_l * dc_r;
    double denom = sqrt((var_l > 0 ? var_l : 0) * (var_r > 0 ? var_r : 0));
    double corr = denom > 1e-12 ? cov / denom : 1.0;
    double pk_max = rc->pk_l > rc->pk_r ? rc->pk_l : rc->pk_r;
    double rms_avg = sqrt(0.5 * (rc->sq_l + rc->sq_r) / n);

    write_wav_hdr(rc->f, rc->frames, W0_SR);
    fclose(rc->f);

    memset(cs, 0, sizeof *cs);
    snprintf(cs->id, sizeof cs->id, "%s", id);
    snprintf(cs->wave, sizeof cs->wave, "%s", wave);
    snprintf(cs->title, sizeof cs->title, "%s", title);
    snprintf(cs->engine, sizeof cs->engine, "%s", engine);
    snprintf(cs->desc, sizeof cs->desc, "%s", desc);
    cs->frames = rc->frames;
    cs->peak_l_db = to_db(rc->pk_l);
    cs->peak_r_db = to_db(rc->pk_r);
    cs->rms_l_db = to_db(rms_l);
    cs->rms_r_db = to_db(rms_r);
    cs->lr_rms_diff_db = cs->rms_l_db - cs->rms_r_db;
    cs->dc_l = dc_l;
    cs->dc_r = dc_r;
    cs->corr = corr;
    cs->clips_l = rc->cl_l;
    cs->clips_r = rc->cl_r;
    cs->crest_db = to_db(pk_max) - to_db(rms_avg);
}

/* Load a Sound Pool preset cleanly onto Track 0 and settle engine */
static void setup_pool_preset(int pool_idx, uint8_t echo, uint8_t space, uint8_t glue)
{
    const SoundPreset *sp = &sound_pool[pool_idx];
    SeqPat *p;
    SeqChain *ch;
    int k;
    static int32_t settle[64 * 2];

    h1_init(W0_SR);
    h1_master(850);
    p = seq_edit_pat(0);
    seq_track_set_inst(p, 0, sp->inst, sp->algo);
    for (k = 0; k < 4; k++) {
        p->trk[0].strip.src[k] = sp->src[k];
        p->trk[0].strip.flt[k] = sp->flt[k];
    }
    p->trk[0].strip.amp[1] = sp->amp_dec;
    p->trk[0].strip.amp[3] = sp->amp_drv;
    p->trk[0].level = 85;
    p->trk[0].pan = 0;
    p->trk[0].del_send = echo;
    p->trk[0].rev_send = space;
    seq_commit_pat(0);

    ch = seq_chain_work();
    ch->master_glue = glue;
    ch->pat_mfx[0][0] = echo > 0 ? 45 : 0;
    ch->pat_mfx[0][1] = 4; /* dotted 1/8 */
    ch->pat_mfx[0][2] = space > 0 ? 55 : 0;
    ch->pat_mfx[0][3] = 50; /* flat TONE */
    ch->pat_mfx_set = 1;
    seq_chain_commit();

    /* Select T1 as live instrument */
    st.inst = sp->inst;
    st.ip[sp->inst].algo = sp->algo;
    st.ip[sp->inst].fx[0] = ch->pat_mfx[0][0];
    st.ip[sp->inst].fx[1] = ch->pat_mfx[0][1];
    st.ip[sp->inst].fx[2] = ch->pat_mfx[0][2];
    st.ip[sp->inst].fx[3] = 50;
    h1_frame(20);
    h1_render(settle, 64);
}

static void hit_note(Rec *rc, uint8_t note, uint8_t vel, uint32_t hold_ms, uint32_t gap_ms)
{
    h1_midi(0x90, note, vel);
    rec_ms(rc, hold_ms);
    h1_midi(0x80, note, 0);
    if (gap_ms) rec_ms(rc, gap_ms);
}

static void render_all(const char *outdir)
{
    Rec rc;
    int i;

    /* ---- WAVE 1: Master Bus / Demo Jams / Stereo Headphone Test ---- */
    /* 1. Full Demo Pattern B (Techno Groove) */
    h1_init(W0_SR);
    h1_master(850);
    {
        SeqChain *ch = seq_chain_work();
        ch->start_pat = 1;
        seq_chain_commit();
    }
    seq_queue(1);
    seq_play(1);
    rec_open(&rc, outdir, "w1_demo_pat_b");
    rec_ms(&rc, 4000);
    seq_play(0);
    rec_ms(&rc, 400);
    rec_close(&rc, "w1_demo_pat_b", "Wave 1", "Demo Pattern B (Techno Groove + Sidechain)",
              "MASTER BUS", "4s of factory Pattern B (kick, hats, 303 acid, dub stabs, master bus)");

    /* 2. Full Demo Pattern C (Club Acid + Dub Chord — M4-DEMO-01 / M4-PERF-01 repro) */
    h1_init(W0_SR);
    h1_master(850);
    {
        SeqChain *ch = seq_chain_work();
        ch->start_pat = 2;
        seq_chain_commit();
    }
    seq_queue(2);
    seq_play(1);
    rec_open(&rc, outdir, "w1_demo_pat_c");
    rec_ms(&rc, 4000);
    seq_play(0);
    rec_ms(&rc, 500);
    rec_close(&rc, "w1_demo_pat_c", "Wave 1", "Demo Pattern C (Dub Chord + 303 Mix Balance)",
              "MASTER BUS", "Repro of M4-DEMO-01 (dub chord drowning bass) + master FX tail");

    /* 3. SPACE + ECHO Master Tail Test (Dub Chord through SPACE + ECHO) */
    setup_pool_preset(48, 70, 75, 0); /* DUB MIN7 */
    rec_open(&rc, outdir, "w1_fx_space_echo");
    hit_note(&rc, 48, 105, 180, 1020);
    hit_note(&rc, 55, 100, 180, 2600);
    rec_close(&rc, "w1_fx_space_echo", "Wave 1", "Master SPACE Plate + Dub ECHO Tail",
              "FX BUS", "2 dub stabs into 22.05 kHz Clouds/Dattorro plate + tape-sat dub ECHO");

    /* 3b. Dedicated 2 KB Mono RUMBLE + PUMP Sidechain + Master GLUE */
    h1_init(W0_SR);
    h1_master(850);
    {
        SeqChain *ch = seq_chain_work();
        ScParams scp;
        ch->start_pat = 1;
        ch->master_glue = 55;
        seq_chain_commit();
        memset(&scp, 0, sizeof scp);
        scp.src = 0;
        scp.mode = 1;            /* PUMP mode: tempo-synced French-house curve */
        scp.thresh = 0.25f;
        scp.ratio = 10.0f;
        scp.attack_ms = 2.0f;
        scp.release_ms = 340.0f;
        scp.mix = 0.85f;
        eng_sc_set(&scp);
        eng_rumble_set(0.65f);
    }
    seq_queue(1);
    seq_play(1);
    rec_open(&rc, outdir, "w1_rumble_pump_glue");
    rec_ms(&rc, 4000);
    seq_play(0);
    rec_ms(&rc, 500);
    eng_rumble_set(0.0f);
    rec_close(&rc, "w1_rumble_pump_glue", "Wave 1", "Techno RUMBLE + PUMP Sidechain + RMS GLUE",
              "MASTER BUS", "Dedicated 2 KB /8 mono rumble + tempo-synced PUMP + 55% RMS glue");

    /* 3c. Wave 0/1 Headphone Width Test (Hardening #6: Mono Sine -> Anti-Phase Sine -> Wide Plate) */
    {
        char hpath[512];
        FILE *hf;
        uint32_t seg = W0_SR * 2u; /* 2s each segment = 6s total */
        uint32_t k;
        double ph = 0.0, dph = 2.0 * 3.14159265358979323846 * 440.0 / (double)W0_SR;
        double amp = 0.5 * 32767.0; /* exact -6 dBFS peak */
        snprintf(hpath, sizeof hpath, "%s/w0_headphone_stereo_test.wav", outdir);
        hf = fopen(hpath, "wb");
        if (hf) {
            write_wav_hdr(hf, seg * 2u, W0_SR);
            for (k = 0; k < seg; k++) {
                int16_t s = (int16_t)(sin(ph) * amp);
                int16_t lr[2] = {s, s}; /* 0..2s: exact mono -6 dBFS */
                fwrite(lr, 2, 2, hf);
                ph += dph;
            }
            for (k = 0; k < seg; k++) {
                int16_t s = (int16_t)(sin(ph) * amp);
                int16_t lr[2] = {s, (int16_t)(-s)}; /* 2..4s: exact anti-phase -6 dBFS */
                fwrite(lr, 2, 2, hf);
                ph += dph;
            }
            fclose(hf);
        }
    }

    /* ---- WAVE 2: Drums + Sampler ---- */
    /* 4. KICK 909 PUNCH + 808 DEEP */
    setup_pool_preset(0, 0, 0, 0); /* 909 PUNCH */
    rec_open(&rc, outdir, "w2_kick_909");
    for (i = 0; i < 4; i++) hit_note(&rc, 36, i == 0 ? 120 : 100, 120, 380);
    rec_close(&rc, "w2_kick_909", "Wave 2", "Kick: 909 Punch (4-on-the-floor)",
              "BD-ANALOG", "4 hits at 120 BPM (accent on 1), dry");

    setup_pool_preset(1, 0, 0, 0); /* 808 DEEP */
    rec_open(&rc, outdir, "w2_kick_808");
    for (i = 0; i < 4; i++) hit_note(&rc, 36, 110, 220, 480);
    rec_close(&rc, "w2_kick_808", "Wave 2", "Kick: 808 Deep Sub",
              "BD-ANALOG", "4 sub hits testing low-end weight and clipping");

    /* 5. SNARE & 909 CLAP */
    setup_pool_preset(8, 0, 15, 0); /* 909 SNARE */
    rec_open(&rc, outdir, "w2_snare_909");
    for (i = 0; i < 4; i++) hit_note(&rc, 38, (i & 1) ? 120 : 88, 120, 380);
    rec_close(&rc, "w2_snare_909", "Wave 2", "Snare: 909 Snare (ghost + accent)",
              "SD-CLAP", "Alternating vel 88 / 120 hits");

    setup_pool_preset(11, 0, 20, 0); /* 909 CLAP */
    rec_open(&rc, outdir, "w2_clap_909");
    for (i = 0; i < 4; i++) hit_note(&rc, 39, 112, 140, 360);
    rec_close(&rc, "w2_clap_909", "Wave 2", "Clap: 909 Handclap",
              "SD-CLAP", "4 hits testing multi-burst snap & tail");

    /* 6. METAL: 808 Hats + Shaker (M4-OLED-01 Step 2B shaker clipping check!) */
    setup_pool_preset(16, 0, 0, 0); /* 808 CH */
    rec_open(&rc, outdir, "w2_hat_808");
    for (i = 0; i < 8; i++) hit_note(&rc, 42, (i & 1) ? 75 : 115, 70, 180);
    rec_close(&rc, "w2_hat_808", "Wave 2", "Metal: 808 Closed Hat 8th Groove",
              "HH-METAL", "Current 6-osc metallic hat");

    setup_pool_preset(29, 0, 0, 0); /* SHAKER 16 */
    rec_open(&rc, outdir, "w2_shaker");
    for (i = 0; i < 8; i++) hit_note(&rc, 46, 115, 80, 170);
    rec_close(&rc, "w2_shaker", "Wave 2", "Metal: Shaker 16 (Clipping Repro)",
              "HH-METAL", "Repro of M4-OLED-01 Step 2B shaker clipping");

    /* 7. SAMPLER: 909 CH + Amen Chop */
    setup_pool_preset(30, 0, 0, 0); /* AMEN CHOP */
    rec_open(&rc, outdir, "w2_sampler_amen");
    for (i = 0; i < 4; i++) hit_note(&rc, (uint8_t)(48 + i * 2), 110, 360, 140);
    rec_close(&rc, "w2_sampler_amen", "Wave 2", "Sampler: Amen Break Chop",
              "DT-SMP", "4 pitched one-shots from current ADPCM ROM");

    /* ---- WAVE 3: Bass (ACID + MONO) ---- */
    /* 8. ACID 303 pattern with filter sweep */
    setup_pool_preset(32, 0, 0, 0); /* ACID 303 */
    rec_open(&rc, outdir, "w3_acid_303");
    {
        static const uint8_t notes[12] = {36, 36, 48, 36, 39, 43, 36, 46, 48, 43, 39, 36};
        static const uint8_t vels[12]  = {120, 85, 125, 80, 115, 90, 120, 100, 127, 90, 110, 100};
        for (i = 0; i < 12; i++) {
            /* sweep cutoff across phrase */
            h1_midi(0xB0, 21, (uint8_t)(28 + i * 7));
            hit_note(&rc, notes[i], vels[i], 130, 120);
        }
    }
    rec_close(&rc, "w3_acid_303", "Wave 3", "Acid: 303 Squelch Line + Cutoff Sweep",
              "BASS-303", "12-note acid sequence sweeping cutoff (M4-303-01 baseline)");

    /* 9. MOOG SAW */
    setup_pool_preset(36, 0, 0, 0); /* MOOG SAW */
    rec_open(&rc, outdir, "w3_mono_moog");
    {
        static const uint8_t notes[8] = {33, 33, 36, 40, 38, 36, 33, 31};
        for (i = 0; i < 8; i++) {
            h1_midi(0xB0, 21, (uint8_t)(30 + i * 8));
            hit_note(&rc, notes[i], 112, 240, 110);
        }
    }
    rec_close(&rc, "w3_mono_moog", "Wave 3", "Mono: Moog Saw Bass Phrase",
              "BASS-303", "8-note Moog bass baseline (Nick: 'nothing like a Moog')");

    /* 10. REESE BASS */
    setup_pool_preset(38, 0, 0, 0); /* DNB REESE */
    rec_open(&rc, outdir, "w3_mono_reese");
    hit_note(&rc, 33, 115, 1400, 150);
    hit_note(&rc, 36, 115, 1400, 250);
    rec_close(&rc, "w3_mono_reese", "Wave 3", "Mono: DnB Reese Bass Sustain",
              "BASS-303", "Long held low notes testing phasing & clipping");

    /* ---- WAVE 4: Harmony (VA-POLY, CHORD, FM) ---- */
    /* 11. VA-POLY JUNO SAW — Single Note Stereo Balance + Low 3-Note Chord (M4-STEREO-01 + M4-SYNTH-01 repro!) */
    setup_pool_preset(40, 0, 20, 0); /* JUNO SAW */
    rec_open(&rc, outdir, "w4_vapoly_juno_single");
    hit_note(&rc, 48, 105, 900, 300);
    hit_note(&rc, 55, 105, 900, 300);
    rec_close(&rc, "w4_vapoly_juno_single", "Wave 4", "VA-Poly: Juno Saw Single Note (Stereo Audit)",
              "VA-POLY", "Tests single-note stereo balance & Juno chorus center (M4-STEREO-01)");

    setup_pool_preset(40, 0, 25, 0); /* JUNO SAW low 3-note chord */
    rec_open(&rc, outdir, "w4_vapoly_juno_chord");
    h1_midi(0x90, 36, 115); h1_midi(0x90, 43, 115); h1_midi(0x90, 48, 115);
    rec_ms(&rc, 1200);
    h1_midi(0x80, 36, 0); h1_midi(0x80, 43, 0); h1_midi(0x80, 48, 0);
    rec_ms(&rc, 400);
    h1_midi(0x90, 41, 115); h1_midi(0x90, 48, 115); h1_midi(0x90, 53, 115);
    rec_ms(&rc, 1200);
    h1_midi(0x80, 41, 0); h1_midi(0x80, 48, 0); h1_midi(0x80, 53, 0);
    rec_ms(&rc, 600);
    rec_close(&rc, "w4_vapoly_juno_chord", "Wave 4", "VA-Poly: Juno Low-Octave 3-Note Chord (Clip Repro)",
              "VA-POLY", "Repro of M4-SYNTH-01 Step 1A (Juno clips at low octave w/ 3-note chord)");

    /* 12. VA-POLY PWM DREAM PAD */
    setup_pool_preset(56, 0, 45, 0); /* PWM DREAM */
    rec_open(&rc, outdir, "w4_vapoly_pad");
    h1_midi(0x90, 48, 96); h1_midi(0x90, 55, 96); h1_midi(0x90, 59, 96); h1_midi(0x90, 62, 96);
    rec_ms(&rc, 2200);
    h1_midi(0x80, 48, 0); h1_midi(0x80, 55, 0); h1_midi(0x80, 59, 0); h1_midi(0x80, 62, 0);
    rec_ms(&rc, 1200);
    rec_close(&rc, "w4_vapoly_pad", "Wave 4", "VA-Poly: PWM Dream 4-Voice Pad",
              "VA-POLY", "4-voice lush pad baseline");

    /* 13. DUB-CHORD */
    setup_pool_preset(48, 55, 45, 0); /* DUB MIN7 */
    rec_open(&rc, outdir, "w4_dub_chord");
    hit_note(&rc, 48, 105, 220, 580);
    hit_note(&rc, 51, 100, 220, 580);
    hit_note(&rc, 55, 105, 220, 1180);
    rec_close(&rc, "w4_dub_chord", "Wave 4", "Chord: Dub Min7 Paraphonic Stabs",
              "DUB-CHORD", "3 dub techno chord stabs into ECHO + SPACE");

    /* 14. FM E.PIANO */
    setup_pool_preset(59, 0, 30, 0); /* DX E.PIANO */
    rec_open(&rc, outdir, "w4_fm_epiano");
    h1_midi(0x90, 53, 95); h1_midi(0x90, 57, 92); h1_midi(0x90, 60, 96); h1_midi(0x90, 64, 98);
    rec_ms(&rc, 1100);
    h1_midi(0x80, 53, 0); h1_midi(0x80, 57, 0); h1_midi(0x80, 60, 0); h1_midi(0x80, 64, 0);
    rec_ms(&rc, 200);
    h1_midi(0x90, 55, 105); h1_midi(0x90, 59, 100); h1_midi(0x90, 62, 105); h1_midi(0x90, 67, 108);
    rec_ms(&rc, 1100);
    h1_midi(0x80, 55, 0); h1_midi(0x80, 59, 0); h1_midi(0x80, 62, 0); h1_midi(0x80, 67, 0);
    rec_ms(&rc, 600);
    rec_close(&rc, "w4_fm_epiano", "Wave 4", "FM: 4-Op E.Piano Chords",
              "FM-4OP", "4-voice Rhodes-style chord progression baseline");

    /* ---- WAVE 5: Sound Design (WAVE + MODAL baseline) ---- */
    setup_pool_preset(62, 0, 30, 0); /* PPG DIGITAL */
    rec_open(&rc, outdir, "w5_wave_ppg");
    for (i = 0; i < 4; i++) {
        h1_midi(0xB0, 20, (uint8_t)(15 + i * 28));
        hit_note(&rc, (uint8_t)(48 + i * 4), 100, 480, 120);
    }
    rec_ms(&rc, 500);
    rec_close(&rc, "w5_wave_ppg", "Wave 5", "Wave: PPG Wavetable Scan Baseline",
              "WAVE-SCW", "Current SCW baseline (to compare vs real 64 KB wavetable + MODAL)");
}

int main(int argc, char **argv)
{
    const char *outdir = argc > 1 ? argv[1] : ".";
    char jpath[512];
    FILE *jf;
    int i;

    render_all(outdir);

    /* Write JSON telemetry */
    snprintf(jpath, sizeof jpath, "%s/metrics.json", outdir);
    jf = fopen(jpath, "wb");
    if (!jf) { perror(jpath); return 1; }
    fprintf(jf, "{\n");
    fprintf(jf, "  \"sample_rate\": %u,\n", W0_SR);
    fprintf(jf, "  \"structs\": {\n");
    fprintf(jf, "    \"Voice\": %zu,\n", sizeof(Voice));
    fprintf(jf, "    \"Voice_x16\": %zu,\n", sizeof(Voice) * 16u);
    fprintf(jf, "    \"VJob\": %zu,\n", sizeof(VJob));
    fprintf(jf, "    \"VJob_x16\": %zu,\n", sizeof(VJob) * 16u);
    fprintf(jf, "    \"TrackStrip\": %zu,\n", sizeof(TrackStrip));
    fprintf(jf, "    \"SeqLockEntry\": %zu,\n", sizeof(SeqLockEntry));
    fprintf(jf, "    \"SeqPat\": %zu,\n", sizeof(SeqPat));
    fprintf(jf, "    \"SeqChain\": %zu\n", sizeof(SeqChain));
    fprintf(jf, "  },\n");
    fprintf(jf, "  \"clips\": [\n");
    for (i = 0; i < g_nstats; i++) {
        const ClipStats *c = &g_stats[i];
        fprintf(jf,
            "    {\"id\":\"%s\",\"wave\":\"%s\",\"title\":\"%s\",\"engine\":\"%s\",\"desc\":\"%s\","
            "\"frames\":%u,\"dur_s\":%.2f,"
            "\"peak_l_db\":%.2f,\"peak_r_db\":%.2f,\"rms_l_db\":%.2f,\"rms_r_db\":%.2f,"
            "\"lr_diff_db\":%.2f,\"dc_l\":%.5f,\"dc_r\":%.5f,\"corr\":%.3f,"
            "\"clips_l\":%u,\"clips_r\":%u,\"crest_db\":%.2f}%s\n",
            c->id, c->wave, c->title, c->engine, c->desc,
            c->frames, (double)c->frames / (double)W0_SR,
            c->peak_l_db, c->peak_r_db, c->rms_l_db, c->rms_r_db,
            c->lr_rms_diff_db, c->dc_l, c->dc_r, c->corr,
            c->clips_l, c->clips_r, c->crest_db,
            (i + 1 < g_nstats) ? "," : "");
    }
    fprintf(jf, "  ]\n}\n");
    fclose(jf);

    /* Print crisp human-readable summary table */
    printf("STRUCTS: Voice=%zuB (x16=%zuB)  VJob=%zuB (x16=%zuB)  SeqPat=%zuB  SeqChain=%zuB\n",
           sizeof(Voice), sizeof(Voice)*16u, sizeof(VJob), sizeof(VJob)*16u, sizeof(SeqPat), sizeof(SeqChain));
    printf("%-22s %-10s %7s %7s %7s %7s %7s %6s %6s %5s\n",
           "CLIP", "ENGINE", "PkL(dB)", "PkR(dB)", "RmL(dB)", "RmR(dB)", "L-R(dB)", "ClipL", "ClipR", "Corr");
    for (i = 0; i < g_nstats; i++) {
        const ClipStats *c = &g_stats[i];
        printf("%-22s %-10s %7.2f %7.2f %7.2f %7.2f %+7.2f %6u %6u %+5.2f\n",
               c->id, c->engine, c->peak_l_db, c->peak_r_db, c->rms_l_db, c->rms_r_db,
               c->lr_rms_diff_db, c->clips_l, c->clips_r, c->corr);
    }
    return 0;
}
