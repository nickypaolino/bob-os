/* SPDX-License-Identifier: GPL-3.0-only
 * Sprint 17 Gate: M12 FM-4BOB (16 Digitone x TX81Z presets, TX81Z W3, Mode B grit,
 * 3v poly + Mid/Side autopan, 4-note DUB FM STB chord, 1-core == 2-core) +
 * M11 BOB STAB rapid-retrigger zero-clip + per-track octave + OLED screenshots. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/mach_stab.h"
#include "../core/mach_fm.h"

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL: " __VA_ARGS__); fprintf(stderr, "\n"); } \
} while (0)

static const uint8_t BK[8] = {1, 3, 6, 8, 10, 13, 15, 18};
static const uint8_t WK[8] = {0, 2, 4, 5, 7, 9, 11, 12};

static int32_t abuf[512 * 2];
static uint32_t g_ms;

static void step_audio(int blocks, f32 *out_pk, f32 *out_mid_rms, f32 *out_side_rms, f32 *out_max_jump)
{
    double sum_m = 0.0, sum_s = 0.0;
    f32 pk = 0.0f, mj = 0.0f, pl = 0.0f, pr = 0.0f;
    int b, i, total = blocks * CTRL;
    for (b = 0; b < blocks; b++) {
        eng_render(abuf, CTRL);
        for (i = 0; i < CTRL; i++) {
            f32 l = (f32)abuf[2 * i] * (1.0f / 8388608.0f);
            f32 r = (f32)abuf[2 * i + 1] * (1.0f / 8388608.0f);
            f32 m = 0.5f * (l + r);
            f32 s = 0.5f * (l - r);
            f32 al = fabsf(l), ar = fabsf(r);
            if (al > pk) pk = al;
            if (ar > pk) pk = ar;
            if (b > 0 || i > 0) {
                f32 jl = fabsf(l - pl), jr = fabsf(r - pr);
                if (jl > mj) mj = jl;
                if (jr > mj) mj = jr;
            }
            pl = l; pr = r;
            sum_m += (double)m * (double)m;
            sum_s += (double)s * (double)s;
        }
        g_ms += 1u;
    }
    if (out_pk) *out_pk = pk;
    if (out_mid_rms) *out_mid_rms = (f32)sqrt(sum_m / (double)total);
    if (out_side_rms) *out_side_rms = (f32)sqrt(sum_s / (double)total);
    if (out_max_jump) *out_max_jump = mj;
}

static void save_ppm(const char *path)
{
    const uint8_t *fb;
    FILE *f;
    int i;
    h1_frame(g_ms);
    fb = h1_framebuffer();
    f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", H1_W, H1_H);
    for (i = 0; i < H1_W * H1_H; i++) {
        uint8_t p = fb[i];
        uint8_t rgb[3] = { p, p, p };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* Mock 2-core runner matching tests/cores.c */
static void (*c2_fn)(uint32_t);
static uint32_t c2_arg;
static int c2_run(void (*fn)(uint32_t), uint32_t arg) { c2_fn = fn; c2_arg = arg; return 1; }
static int c2_wait(void) { if (c2_fn) { c2_fn(c2_arg); c2_fn = 0; } return 0; }

static uint32_t run_hash_scenario(int two_cores)
{
    uint32_t h = 2166136261u;
    SeqPat *ep;
    int i;
    h1_init(44118);
    if (two_cores) eng_two_cores(c2_run, c2_wait);
    ep = seq_edit_pat(0);
    /* T7 = FM-4BOB preset 4 (FM RHODES stereo autopan) + T6 = DUB FM STB + T5 = 2-STEP SUB + T4 = BOB STAB RAVE */
    seq_track_set_inst(ep, 6, MACH_FM, 4);
    seq_track_set_inst(ep, 5, MACH_FM, 14);
    seq_track_set_inst(ep, 4, MACH_FM, 15);
    seq_track_set_inst(ep, 3, MACH_STAB, STAB_RAVE);
    seq_commit_pat(0);

    eng_post_sq(1, PART(MACH_FM, 4), 6, 60, 108);
    eng_post_sq(1, PART(MACH_FM, 4), 6, 64, 100);
    eng_post_sq(1, PART(MACH_FM, 4), 6, 67, 104);
    eng_post_sq(1, PART(MACH_FM, 14), 5, 57, 112);
    eng_post_sq(1, PART(MACH_FM, 15), 4, 36, 120);
    eng_post_sq(1, PART(MACH_STAB, STAB_RAVE), 3, 55, 120);
    for (i = 0; i < 60; i++) {
        int j;
        if (i == 20) eng_post_sq(1, PART(MACH_STAB, STAB_RAVE), 3, 57, 122);
        if (i == 35) eng_post_sq(1, PART(MACH_FM, 14), 5, 60, 118);
        eng_render(abuf, CTRL);
        for (j = 0; j < CTRL * 2; j++) {
            h ^= (uint32_t)abuf[j];
            h *= 16777619u;
        }
    }
    return h;
}

int main(int argc, char **argv)
{
    const char *png_dir = argc > 1 ? argv[1] : 0;
    SeqPat *ep;
    int a;

    /* 1. Registration & Naming */
    h1_init(44118);
    CHECK(MACH_FM == 12 && MACH_COUNT == 13, "MACH_FM registered at index 12 (MACH_COUNT=13)");
    CHECK(strcmp(insts[MACH_FM]->name, "FM-4BOB") == 0, "M12 display name is FM-4BOB (%s)", insts[MACH_FM]->name);
    CHECK(NALGOS(MACH_FM) == 16, "FM-4BOB exposes all 16 presets (%d)", NALGOS(MACH_FM));
    CHECK(strcmp(fm_name(15), "2-STEP SUB") == 0, "Slot #16 locked to 2-STEP SUB (%s)", fm_name(15));

    /* 2. All 16 FM-4BOB presets render clean, audible, non-clipping audio */
    for (a = 0; a < FM_COUNT; a++) {
        f32 pk = 0.0f, mrms = 0.0f, srms = 0.0f;
        int note = (a <= 3 || a == 15) ? 40 : 60;
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 6, MACH_FM, (uint8_t)a);
        seq_commit_pat(0);
        eng_post(EV_PANIC, 0);
        step_audio(8, 0, 0, 0, 0);
        eng_post_sq(1, PART(MACH_FM, a), 6, note, 110);
        step_audio(90, &pk, &mrms, &srms, 0);
        eng_post_sq(0, PART(MACH_FM, a), 6, note, 0);
        step_audio(30, 0, 0, 0, 0);
        CHECK(isfinite(pk) && pk > 0.04f && pk <= 0.99f && mrms > 0.008f,
              "FM preset %d (%s) healthy audio: pk=%.4f mrms=%.4f", a, fm_name(a), pk, mrms);
    }

    /* 3. Harmonic Snap Morph (K1 RATIO) stepped turns & text */
    CHECK(strcmp(h1_src_text(MACH_FM, 0, 0, 50), "PRESET") == 0, "K1 RATIO center 50 = PRESET");
    CHECK(h1_src_turn(MACH_FM, 0, 0, 50, 1) == 60 && strcmp(h1_src_text(MACH_FM, 0, 0, 60), "+DET") == 0,
          "K1 RATIO +1 -> 60 (+DET)");
    CHECK(h1_src_turn(MACH_FM, 0, 0, 50, -1) == 40 && strcmp(h1_src_text(MACH_FM, 0, 0, 40), "-DET") == 0,
          "K1 RATIO -1 -> 40 (-DET)");

    /* 4. Mode B Raw TX81Z Grit & Warm Post-SVF Parity:
     *    (a) K4 FDBK=100 adds clear harmonic bite vs K4 FDBK=0 at default DEPTH=50
     *    (b) FM RHODES & DUB FM STB stay silky-warm (post-SVF HF ratio bounded, never harsh white-noise hash!) */
    {
        f32 rms_clean = 0.0f, rms_grit = 0.0f, hf_clean = 0.0f, hf_grit = 0.0f;
        int pass;
        for (pass = 0; pass < 2; pass++) {
            double hf = 0.0, sm = 0.0;
            int b, i;
            f32 prev = 0.0f;
            ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_FM, 0); /* LATELY BASS (ALG2 2x2: op3 feedback drives op2 carrier!) */
            ep->trk[6].strip.src[1] = 50;          /* exact 1.00x preset depth */
            ep->trk[6].strip.src[3] = pass ? 100 : 0;
            seq_commit_pat(0);
            eng_post(EV_PANIC, 0); step_audio(8, 0, 0, 0, 0);
            eng_post_sq(1, PART(MACH_FM, 0), 6, 40, 115);
            for (b = 0; b < 50; b++) {
                eng_render(abuf, CTRL);
                for (i = 0; i < CTRL; i++) {
                    f32 m = 0.5f * ((f32)abuf[2 * i] + (f32)abuf[2 * i + 1]) * (1.0f / 8388608.0f);
                    if (b >= 4) {
                        f32 d = m - prev;
                        hf += (double)d * (double)d;
                        sm += (double)m * (double)m;
                    }
                    prev = m;
                }
            }
            eng_post_sq(0, PART(MACH_FM, 0), 6, 40, 0); step_audio(12, 0, 0, 0, 0);
            if (!pass) { rms_clean = (f32)sqrt(sm / (46.0 * CTRL)); hf_clean = (f32)sqrt(hf / (46.0 * CTRL)); }
            else       { rms_grit  = (f32)sqrt(sm / (46.0 * CTRL)); hf_grit  = (f32)sqrt(hf / (46.0 * CTRL)); }
        }
        CHECK(hf_grit > hf_clean * 1.15f && rms_clean > 0.02f && rms_grit > 0.02f,
              "Mode B TX81Z grit responds clearly to K4 FDBK (hf clean=%.4f grit=%.4f)", hf_clean, hf_grit);
        /* Warmth parity check on FM RHODES (4) & DUB FM STB (14): HF/RMS ratio stays musical & warm */
        {
            int wp[2] = { 4, 14 }, wi;
            for (wi = 0; wi < 2; wi++) {
                double hf = 0.0, sm = 0.0;
                f32 prev = 0.0f;
                int b, i;
                ep = seq_edit_pat(0);
                seq_track_set_inst(ep, 6, MACH_FM, (uint8_t)wp[wi]);
                seq_commit_pat(0);
                eng_post(EV_PANIC, 0); step_audio(8, 0, 0, 0, 0);
                eng_post_sq(1, PART(MACH_FM, wp[wi]), 6, 60, 108);
                for (b = 0; b < 60; b++) {
                    eng_render(abuf, CTRL);
                    for (i = 0; i < CTRL; i++) {
                        f32 m = 0.5f * ((f32)abuf[2 * i] + (f32)abuf[2 * i + 1]) * (1.0f / 8388608.0f);
                        if (b >= 4) {
                            f32 d = m - prev;
                            hf += (double)d * (double)d;
                            sm += (double)m * (double)m;
                        }
                        prev = m;
                    }
                }
                eng_post_sq(0, PART(MACH_FM, wp[wi]), 6, 60, 0); step_audio(12, 0, 0, 0, 0);
                {
                    f32 ratio = (f32)sqrt(hf / (sm + 1.0e-12));
                    CHECK(ratio > 0.02f && ratio < 0.45f,
                          "FM-4BOB preset %d (%s) warm post-SVF spectrum (hf/rms=%.4f)", wp[wi], fm_name(wp[wi]), ratio);
                }
            }
        }
    }

    /* 5. 3v Polyphony Cap (tcap = 3) + Mid/Side Stereo Autopan on FM RHODES */
    {
        f32 pk = 0.0f, mrms = 0.0f, srms = 0.0f;
        int i, active = 0;
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 6, MACH_FM, 4); /* FM RHODES */
        seq_commit_pat(0);
        eng_post(EV_PANIC, 0); step_audio(8, 0, 0, 0, 0);
        eng_post_sq(1, PART(MACH_FM, 4), 6, 60, 104);
        eng_post_sq(1, PART(MACH_FM, 4), 6, 64, 104);
        eng_post_sq(1, PART(MACH_FM, 4), 6, 67, 104);
        eng_post_sq(1, PART(MACH_FM, 4), 6, 71, 104); /* 4th note -> enforces tcap = 3 */
        step_audio(120, &pk, &mrms, &srms, 0);
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && (voices[i].trk & 7u) == 6u && PART_INST(voices[i].part) == MACH_FM)
                active++;
        CHECK(active <= 3 && active >= 2, "FM RHODES enforces 3-voice poly cap (%d active)", active);
        CHECK(srms > 0.012f && mrms > 0.04f, "FM RHODES produces wide Mid/Side autopan (mid=%.4f side=%.4f)", mrms, srms);
        eng_post(EV_PANIC, 0); step_audio(10, 0, 0, 0, 0);
    }

    /* 6. DUB FM STB (preset 14): 4-note FmChordState + stereo spread + clean rapid retrigger */
    {
        f32 pk = 0.0f, mrms = 0.0f, srms = 0.0f;
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 6, MACH_FM, 14);
        seq_commit_pat(0);
        eng_post(EV_PANIC, 0); step_audio(8, 0, 0, 0, 0);
        eng_post_sq(1, PART(MACH_FM, 14), 6, 57, 118);
        step_audio(45, &pk, &mrms, &srms, 0);
        eng_post_sq(1, PART(MACH_FM, 14), 6, 60, 122); /* fast retrigger into 2nd FmChordState slot */
        step_audio(45, &pk, &mrms, &srms, 0);
        CHECK(pk <= 0.99f && mrms > 0.03f && srms > 0.008f,
              "DUB FM STB 4-note chord stereo + rapid retrigger clean (pk=%.4f mid=%.4f side=%.4f)", pk, mrms, srms);
        eng_post(EV_PANIC, 0); step_audio(10, 0, 0, 0, 0);
    }

    /* 7. Sprint 17 BOB STAB rapid-retrigger zero-clip verification (RAVE STAB & UKG BRASS) */
    {
        int modes[2] = { STAB_RAVE, STAB_UKG_BRASS };
        int mi;
        for (mi = 0; mi < 2; mi++) {
            f32 pk_max = 0.0f, jump_max = 0.0f;
            int hit;
            ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 6, MACH_STAB, (uint8_t)modes[mi]);
            seq_commit_pat(0);
            eng_post(EV_PANIC, 0); step_audio(8, 0, 0, 0, 0);
            for (hit = 0; hit < 6; hit++) {
                f32 pk = 0.0f, mj = 0.0f;
                eng_post_sq(1, PART(MACH_STAB, modes[mi]), 6, 55 + (hit % 3) * 2, 122);
                step_audio(24, &pk, 0, 0, &mj); /* ~17 ms rapid-fire hits! */
                if (pk > pk_max) pk_max = pk;
                if (mj > jump_max) jump_max = mj;
            }
            CHECK(pk_max <= 0.99f && jump_max < 0.72f,
                  "BOB STAB mode %d rapid accented hits click/clip-free (pk=%.4f max_jump=%.4f)", modes[mi], pk_max, jump_max);
        }
    }

    /* 8. Per-track octave check: Pattern B (-2 OCT on T5) never drags T7 BOB STAB / FM-4BOB down to -2! */
    {
        h1_init(44118);
        h1_button(H1_BTN_SEQ, 1); h1_button(H1_BTN_SEQ, 0);
        h1_button(H1_BTN_SEQ, 1); h1_button(H1_BTN_SEQ, 0); /* PATTERNS */
        h1_key(WK[1], 1); h1_key(WK[1], 0);                 /* Pattern B (TECHNO/ACID: T5 OCT -1) */
        h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
        h1_key(BK[4], 1); h1_key(BK[4], 0);                 /* T5 BASS */
        CHECK(st.octave == -1, "Pattern B T5 BASS loads at -1 OCT (%d)", st.octave);
        h1_key(BK[6], 1); h1_key(BK[6], 0);                 /* T7 melodic/stab track */
        CHECK(st.octave == 0 && (h1_button_leds() & (1u << H1_BTN_OCTDN)) == 0u,
              "Pattern B T7 stays clean at 0 OCT with OCT- LED off (%d)", st.octave);
        /* Pick BOB STAB & FM-4BOB on T7 while Pattern B active -> stays 0 OCT! */
        h1_button(H1_BTN_EDIT, 1);
        h1_encoder(H1_ENC_PRESET, 12);
        h1_button(H1_BTN_EDIT, 0);
        CHECK(seq_live_pat(ui_seq_pat())->trk[6].inst == MACH_FM && st.octave == 0,
              "Picking FM-4BOB on T7 lands at 0 OCT (inst=%d oct=%d)",
              seq_live_pat(ui_seq_pat())->trk[6].inst, st.octave);
    }

    /* 9. Export OLED PPMs for visual verification (BOB STAB unified curve + FM-4BOB Digitone diagram) */
    if (png_dir) {
        char path[256];
        uint8_t pcur = ui_seq_pat();
        ep = seq_edit_pat(pcur);
        seq_track_set_inst(ep, 6, MACH_STAB, STAB_DUB_MIN7);
        ep->trk[6].strip.src[0] = 18; /* MIN9 */
        ep->trk[6].strip.src[1] = 48; /* CUTOFF */
        ep->trk[6].strip.src[2] = 68; /* RESO */
        seq_commit_pat(pcur);
        h1_key(BK[6], 1); h1_key(BK[6], 0);
        h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
        eng_post_sq(1, PART(MACH_STAB, STAB_DUB_MIN7), 6, 60, 115);
        step_audio(12, 0, 0, 0, 0);
        snprintf(path, sizeof(path), "%s/v08_stab_unified.ppm", png_dir);
        save_ppm(path);

        ep = seq_edit_pat(pcur);
        seq_track_set_inst(ep, 6, MACH_FM, 12); /* ACID FM (ALG1 SERIAL w/ high FDBK) */
        seq_commit_pat(pcur);
        h1_key(BK[6], 1); h1_key(BK[6], 0);
        eng_post_sq(1, PART(MACH_FM, 12), 6, 60, 118);
        step_audio(12, 0, 0, 0, 0);
        snprintf(path, sizeof(path), "%s/v08_fm4bob_alg1.ppm", png_dir);
        save_ppm(path);

        ep = seq_edit_pat(pcur);
        seq_track_set_inst(ep, 6, MACH_FM, 4); /* FM RHODES (ALG2 2X2, 3V POLY) */
        seq_commit_pat(pcur);
        h1_key(BK[6], 1); h1_key(BK[6], 0);
        eng_post_sq(1, PART(MACH_FM, 4), 6, 60, 112);
        step_audio(12, 0, 0, 0, 0);
        snprintf(path, sizeof(path), "%s/v08_fm4bob_alg2.ppm", png_dir);
        save_ppm(path);
    }

    /* 10. 1-Core vs 2-Core Bit-Identical Verification (via fork for clean static engine state) */
    {
        int pfd[2];
        pid_t pid;
        uint32_t h1 = 0, h2 = 0;
        if (pipe(pfd) == 0 && (pid = fork()) == 0) {
            uint32_t hc = run_hash_scenario(1);
            close(pfd[0]);
            if (write(pfd[1], &hc, sizeof(hc)) != (ssize_t)sizeof(hc)) _exit(2);
            close(pfd[1]);
            _exit(0);
        } else {
            int stw = 0;
            h1 = run_hash_scenario(0);
            close(pfd[1]);
            if (read(pfd[0], &h2, sizeof(h2)) != (ssize_t)sizeof(h2)) h2 = ~h1;
            close(pfd[0]);
            waitpid(pid, &stw, 0);
        }
        CHECK(h1 == h2 && h1 != 2166136261u, "FM-4BOB + BOB STAB 1-core == 2-core bit-identical (0x%08x vs 0x%08x)", h1, h2);
    }

    printf("v08_fm4: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n != 0;
}
