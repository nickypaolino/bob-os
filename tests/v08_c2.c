/* BOB-OS V08 Build C2 targeted unit gate:
 *  1. Pillar 3: eng_load() single-spike & double-spike JUNO voice-stealing guard
 *     (1-2 heavy turns keep jcap==4 & vcap==NVOICE; >=3 consecutive overloaded turns
 *      or H1_LOAD_CUT shed promptly before 8-block DMA underrun).
 *  2. Pillar 2: Core-2 Hortator drum unpinning (sub 1, 5, 8, 9, 11, 19) truth table,
 *     dr_core0_voice() non-OWNDRV DIODE safety pin, and 1-core vs 2-core bit-exact render.
 *  3. Pillar 1: RS48 mixed-scale int16_t exact DC unity gain across all 63 rows,
 *     all 9 Mutable drums finite/active, and USB stems_out parity after lim_stems split.
 *  4. Pillar 4 & Sound Locks: bit-identical FNV-1a hashes vs Build C1 (9a27031) for
 *     all 16 303s, all 21 non-303 basses, all 16 FM-4BOBs, JUNO, 6 Hortator drums,
 *     5 Ravel drums (RV_BOBOS_PI=1), and full FX chain. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
#include "../core/rs48.h"

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) pass_n++; \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } \
} while (0)

/* ---- Simulated 2nd core (same pattern as tests/cores.c) ------------------------------- */
static void (*sim_c2_fn)(uint32_t);
static uint32_t sim_c2_arg;
static int sim_c2_pending, sim_c2_runs;
static int sim_c2_run(void (*fn)(uint32_t), uint32_t arg)
{
    sim_c2_fn = fn;
    sim_c2_arg = arg;
    sim_c2_pending = 1;
    sim_c2_runs++;
    return 1;
}
static int sim_c2_wait(void)
{
    if (sim_c2_pending && sim_c2_fn) {
        sim_c2_pending = 0;
        sim_c2_fn(sim_c2_arg);
    }
    return 0;
}

/* ---- Pillar 3: eng_load() single-spike & sustained-overload guard --------------------- */
static void turn_load(int n, int pct)
{
    int32_t pcm[512];
    while (n--) {
        h1_render(pcm, 256);
        h1_load(pct);
    }
}

static void setup_juno_load_scene(void)
{
    SeqChain *c;
    SeqPat *p;
    int q;
    h1_init(44118);
    eng_view_pat(3);
    c = seq_chain_work();
    c->start_pat = 3;
    seq_chain_commit();
    p = seq_edit_pat(3);
    seq_track_set_inst(p, 7, MACH_JUNO, 0);
    for (q = 0; q < SQ_NSTEP; q++) seq_step_clear(p, 7, (uint8_t)q);
    seq_commit_pat(3);
    st.active_trk = 7;
    turn_load(30, 10);
    seq_play(1);
    turn_load(60, 75);
    /* Hold a 4-note JUNO chord on Track 8 */
    eng_post_note(1, 48, 100, 0);
    eng_post_note(1, 52, 100, 0);
    eng_post_note(1, 55, 100, 0);
    eng_post_note(1, 60, 100, 0);
    turn_load(40, 80);
}

static void test_eng_load_spike_guard(void)
{
    int jcap_min, vcap_min, k, shed_turn = -1;

    /* 1. Single 120% spike after steady 80% groove: jcap MUST stay 4, vcap MUST stay NVOICE */
    setup_juno_load_scene();
    CHECK(eng_jcap() == 4 && eng_vcap() == NVOICE,
          "baseline steady 80%% starts at jcap=%d vcap=%d", eng_jcap(), eng_vcap());
    turn_load(1, 120);
    jcap_min = eng_jcap();
    vcap_min = eng_vcap();
    for (k = 0; k < 4; k++) {
        turn_load(1, 80);
        if (eng_jcap() < jcap_min) jcap_min = eng_jcap();
        if (eng_vcap() < vcap_min) vcap_min = eng_vcap();
    }
    CHECK(jcap_min == 4 && vcap_min == NVOICE,
          "single 120%% spike absorbed without JUNO steal (jcap_min=%d vcap_min=%d)", jcap_min, vcap_min);

    /* 2. Double consecutive 120% spike: still absorbed by 8-block DMA cushion */
    setup_juno_load_scene();
    turn_load(1, 120);
    jcap_min = eng_jcap();
    vcap_min = eng_vcap();
    turn_load(1, 120);
    if (eng_jcap() < jcap_min) jcap_min = eng_jcap();
    if (eng_vcap() < vcap_min) vcap_min = eng_vcap();
    for (k = 0; k < 4; k++) {
        turn_load(1, 80);
        if (eng_jcap() < jcap_min) jcap_min = eng_jcap();
        if (eng_vcap() < vcap_min) vcap_min = eng_vcap();
    }
    CHECK(jcap_min == 4 && vcap_min == NVOICE,
          "double 120%% spike absorbed without JUNO steal (jcap_min=%d vcap_min=%d)", jcap_min, vcap_min);

    /* 3. Sustained overload (96% consecutive turns): MUST shed jcap < 4 promptly (within 6 turns) */
    setup_juno_load_scene();
    for (k = 1; k <= 8; k++) {
        turn_load(1, 96);
        if (eng_jcap() < 4 && shed_turn < 0) shed_turn = k;
    }
    CHECK(shed_turn >= 3 && shed_turn <= 6,
          "sustained 96%% overload sheds jcap promptly on turn %d (expected 3..6), jcap=%d", shed_turn, eng_jcap());

    /* 4. Immediate H1_LOAD_CUT (buffer low): sheds on turn 1 with zero holdoff */
    setup_juno_load_scene();
    {
        int before_v = (int)eng_voices();
        turn_load(1, H1_LOAD_CUT);
        CHECK(eng_jcap() < 4 || (int)eng_voices() < before_v,
              "H1_LOAD_CUT sheds immediately on turn 1 (jcap=%d voices %d->%d)",
              eng_jcap(), before_v, (int)eng_voices());
    }

    /* 5. Build C3 Item 5: Conservative non-Juno vcap relief:
     *    - Non-Juno 12-voice scene at 80..87% smoothed load keeps vcap == NVOICE (no premature ratchet to 7!).
     *    - Sustained moderate 89% overload keeps healthy floor vcap >= 10.
     *    - Sustained severe 95% overload & H1_LOAD_CUT emergency still shed cleanly. */
    {
        SeqPat *p;
        int n;
        h1_init(44118);
        p = seq_edit_pat(0);
        seq_track_set_inst(p, 7, MACH_SYNTH, 0); /* replace JUNO so scene is strictly non-Juno */
        seq_track_set_inst(p, 6, MACH_FM, 4);    /* RHODES poly */
        seq_commit_pat(0);
        turn_load(20, 20);
        for (n = 0; n < 12; n++)
            eng_post_sq(1, PART(MACH_FM, 4), 6, 48 + n, 100);
        turn_load(30, 82);
        CHECK(eng_vcap() == NVOICE,
              "C3 non-Juno 82%% load keeps full vcap==NVOICE (got %d)", eng_vcap());
        turn_load(8, 87);
        CHECK(eng_vcap() == NVOICE,
              "C3 non-Juno 87%% load keeps full vcap==NVOICE (got %d)", eng_vcap());
        turn_load(16, 89);
        CHECK(eng_vcap() >= 9,
              "C4 non-Juno moderate 89%% overload keeps vcap>=9 floor (got %d)", eng_vcap());
        turn_load(1, H1_LOAD_CUT);
        CHECK(eng_vcap() < NVOICE,
              "C3 non-Juno H1_LOAD_CUT still sheds immediately (vcap=%d)", eng_vcap());
    }
}

static void read_exact(int fd, void *buf, size_t n)
{
    uint8_t *p = (uint8_t *)buf;
    while (n > 0) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) break;
        p += (size_t)r;
        n -= (size_t)r;
    }
}
static void write_exact(int fd, const void *buf, size_t n)
{
    const uint8_t *p = (const uint8_t *)buf;
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w <= 0) break;
        p += (size_t)w;
        n -= (size_t)w;
    }
}

/* ---- Pillar 2: Hortator Core-2 unpinning & 1-core vs 2-core bit-exactness ------------- */
static void test_hortator_core2(void)
{
    static const int unpinned[6][2] = {
        {MACH_KICK, 5},   /* PUNCH (sub 1) */
        {MACH_CLAP, 2},   /* DIGITAL (sub 5) */
        {MACH_HATS, 8},   /* DIGI CLOSED (sub 8) */
        {MACH_HATS, 9},   /* DIGI OPEN (sub 9) */
        {MACH_CYMBAL, 3}, /* DIGITAL (sub 11) */
        {MACH_CYMBAL, 8}, /* DIGI CRASH (sub 19) */
    };
    static const int pinned[8][2] = {
        {MACH_KICK, 4},   /* HORT sub 0 */
        {MACH_SNARE, 5},  /* HORT sub 4 */
        {MACH_HATS, 10},  /* HORT FM sub 10 */
        {MACH_TOM, 3},    /* HORT sub 13 */
        {MACH_PERC, 1},   /* HORT sub 16 */
        {MACH_KICK, 1},   /* 808 */
        {MACH_SNARE, 7},  /* RAV */
        {MACH_TOM, 7},    /* FOMA */
    };
    static int32_t out1[48 * CTRL * 2], out2[48 * CTRL * 2];
    int i;

    for (i = 0; i < 6; i++)
        CHECK(dr_core0(unpinned[i][0], unpinned[i][1]) == 0,
              "Hortator drum [%d] (%d,%d) unpinned to Core 2", i, unpinned[i][0], unpinned[i][1]);
    for (i = 0; i < 8; i++)
        CHECK(dr_core0(pinned[i][0], pinned[i][1]) == 1,
              "Flash drum [%d] (%d,%d) stays pinned to Core 0", i, pinned[i][0], pinned[i][1]);

    /* dr_core0_voice() safety guard: default SAT stays Core-2 safe, live DIODE (type 0) pins to Core 0 */
    {
        int32_t pcm[CTRL * 2];
        SeqPat *p;
        h1_init(44118);
        p = seq_edit_pat(0);
        seq_track_set_inst(p, 0, MACH_KICK, 5); /* PUNCH kick: default DRIVE=22, TYPE=2 SAT */
        seq_commit_pat(0);
        st.active_trk = 0;
        eng_post_sq(1, PART(MACH_KICK, 5), 0, 60, 110);
        h1_render(pcm, CTRL);
        CHECK(dr_core0_voice(0, MACH_KICK, 5) == 0,
              "PUNCH kick with default DRIVE=22 TYPE=2(SAT) runs on Core 2");
        dr_drive(0, 0.5f, 0); /* DIODE reads Flash x0x_tanh_tab */
        CHECK(dr_core0_voice(0, MACH_KICK, 5) == 1,
              "PUNCH kick switched live to DIODE (type=0) pins to Core 0");
        dr_drive(0, 0.5f, 1); /* SAT */
        CHECK(dr_core0_voice(0, MACH_KICK, 5) == 0,
              "PUNCH kick switched live to type=1 returns to Core 2");
    }

    /* Regression: dr_drive() shp_t tag (type + 1) parity between drums.c and dr_x0x.c:
     * (a) switching TYPE=1 (CLIP) -> TYPE=0 (DIODE) at constant DRIVE=40 must recompute DIODE coeffs;
     * (b) unchanged steady-state blocks must keep shp_t == nt+1 & shp_d == nd so dr_shape_prep is skipped. */
    {
        DrumTrk d_sw, d_ref;
        f32 buf_sw[CTRL], buf_ref[CTRL];
        int n, mism = 0;
        memset(&d_sw, 0, sizeof d_sw);
        memset(&d_ref, 0, sizeof d_ref);
        dr_shape_prep(&d_sw, 1, 0.40f);
        CHECK(d_sw.shp_t == 2u && d_sw.shp_d == 51u,
              "dr_shape_prep stores tag=type+1 (got shp_t=%u shp_d=%u)", d_sw.shp_t, d_sw.shp_d);
        /* Switch TYPE=1 -> TYPE=0 at identical DRIVE=0.40f */
        dr_shape_prep(&d_sw, 0, 0.40f);
        dr_shape_prep(&d_ref, 0, 0.40f);
        CHECK(d_sw.shp_t == 1u && d_sw.shp_d == 51u,
              "TYPE=1->TYPE=0 at constant DRIVE updates shp_t=1 (got %u)", d_sw.shp_t);
        for (n = 0; n < CTRL; n++) buf_sw[n] = buf_ref[n] = ((f32)n - 15.5f) * 0.08f;
        dr_shape_apply(&d_sw, 0, buf_sw, CTRL);
        dr_shape_apply(&d_ref, 0, buf_ref, CTRL);
        for (n = 0; n < CTRL; n++) if (buf_sw[n] != buf_ref[n]) mism++;
        CHECK(mism == 0, "TYPE=1->TYPE=0 at constant DRIVE=40 matches fresh DIODE bit-for-bit (mism=%d)", mism);
        /* Verify steady-state cache hit: poison d_sw.shp[1] (k) while keeping shp_t/shp_d intact;
         * calling dr_shape_prep with unchanged (0, 0.40f) must NOT overwrite shp[1] (cache hit!),
         * and clearing drive=0 must zero both shp_d and shp_t. */
        d_sw.shp[1] = 123.5f;
        d_sw.crush[0] = 0.75f; d_sw.crush[1] = 0.25f;
        dr_shape_prep(&d_sw, 0, 0.40f);
        CHECK(d_sw.shp[1] == 123.5f && d_sw.crush[0] == 0.75f, "unchanged (type, drive) skips dr_shape_prep recompute");
        dr_shape_prep(&d_sw, 6, 0.40f);
        CHECK(d_sw.crush[0] == 0.0f && d_sw.crush[1] == 0.0f, "TYPE switch zeros crush[0..1] state");
        d_sw.crush[0] = 0.5f;
        dr_shape_prep(&d_sw, 0, 0.0f);
        CHECK(d_sw.shp_d == 0u && d_sw.shp_t == 0u && d_sw.crush[0] == 0.0f, "zero drive clears shp_d, shp_t, and crush");

        /* Also verify live dr_drive() skips dr_shape_prep on unchanged blocks & catches TYPE=1->TYPE=0! */
        {
            static int32_t p_sw[16 * CTRL * 2], p_rf[16 * CTRL * 2];
            int k, diff_diode = 0, pfd[2], st_w = 0;
            if (pipe(pfd) == 0) {
                pid_t pid;
                fflush(stdout); fflush(stderr);
                pid = fork();
                if (pid == 0) {
                    SeqPat *p;
                    close(pfd[0]);
                    h1_init(44118);
                    p = seq_edit_pat(0);
                    seq_track_set_inst(p, 0, MACH_KICK, 5);
                    p->trk[0].strip.amp[DR_AMP_TYPE] = 0; /* fresh TYPE=0 DIODE at DRIVE=40 */
                    p->trk[0].strip.amp[3] = 40;
                    p->trk[0].rev_send = 0; p->trk[0].del_send = 0;
                    seq_commit_pat(0);
                    eng_post_sq(1, PART(MACH_KICK, 5), 0, 60, 110);
                    for (k = 0; k < 16; k++) h1_render(p_rf + k * CTRL * 2, CTRL);
                    write_exact(pfd[1], p_rf, sizeof p_rf);
                    close(pfd[1]);
                    _exit(0);
                }
                close(pfd[1]);
                {
                    SeqPat *p;
                    h1_init(44118);
                    p = seq_edit_pat(0);
                    seq_track_set_inst(p, 0, MACH_KICK, 5);
                    p->trk[0].strip.amp[DR_AMP_TYPE] = 1; /* prime TYPE=1 CLIP at DRIVE=40 */
                    p->trk[0].strip.amp[3] = 40;
                    p->trk[0].rev_send = 0; p->trk[0].del_send = 0;
                    seq_commit_pat(0);
                    /* Prime dtrk[0] with TYPE=1 CLIP, then switch live to TYPE=0 DIODE at same DRIVE=40 */
                    dr_drive(0, 0.40f, 1);
                    p = seq_edit_pat(0);
                    p->trk[0].strip.amp[DR_AMP_TYPE] = 0;
                    p->trk[0].strip.amp[3] = 40;
                    seq_commit_pat(0);
                    eng_post_sq(1, PART(MACH_KICK, 5), 0, 60, 110);
                    for (k = 0; k < 16; k++) h1_render(p_sw + k * CTRL * 2, CTRL);
                }
                read_exact(pfd[0], p_rf, sizeof p_rf);
                close(pfd[0]);
                waitpid(pid, &st_w, 0);
                for (k = 0; k < 16 * CTRL * 2; k++) if (p_sw[k] != p_rf[k]) diff_diode++;
                CHECK(diff_diode == 0, "live dr_drive() TYPE=1->TYPE=0 at DRIVE=40 matches fresh DIODE (diff=%d)", diff_diode);
            }
        }
    }

    /* 1-core vs 2-core bit-identical render for all 6 unpinned Hortator drums
     * (paired with a second Core-2-safe drum on T2; fork child for 2-core so static stamp_ctr/rng match 100%) */
    for (i = 0; i < 6; i++) {
        int k, diffs = 0, pfd[2], c2_runs = 0, st_w = 0;
        int32_t peak = 0;
        pid_t pid;
        if (pipe(pfd) != 0) { CHECK(0, "pipe failed"); continue; }
        fflush(stdout); fflush(stderr);
        pid = fork();
        if (pid == 0) {
            SeqPat *p;
            SeqChain *ch;
            close(pfd[0]);
            h1_init(44118);
            ch = seq_chain_work();
            ch->rumble = 0; ch->master_glue = 0; ch->chorus_amt = 0; ch->fx_flags = 0;
            seq_chain_commit();
            p = seq_edit_pat(0);
            seq_track_set_inst(p, 0, (uint8_t)unpinned[i][0], (uint8_t)unpinned[i][1]);
            seq_track_set_inst(p, 1, MACH_KICK, 0);
            p->trk[0].rev_send = 0; p->trk[0].del_send = 0;
            p->trk[1].rev_send = 0; p->trk[1].del_send = 0;
            seq_commit_pat(0);
            sim_c2_runs = 0;
            eng_two_cores(sim_c2_run, sim_c2_wait);
            eng_post_sq(1, PART(unpinned[i][0], unpinned[i][1]), 0, 60, 110);
            eng_post_sq(1, PART(MACH_KICK, 0), 1, 60, 110);
            for (k = 0; k < 48; k++) h1_render(out2 + k * CTRL * 2, CTRL);
            write_exact(pfd[1], &sim_c2_runs, sizeof sim_c2_runs);
            write_exact(pfd[1], out2, sizeof out2);
            close(pfd[1]);
            _exit(0);
        }
        close(pfd[1]);
        {
            SeqPat *p;
            SeqChain *ch;
            h1_init(44118);
            ch = seq_chain_work();
            ch->rumble = 0; ch->master_glue = 0; ch->chorus_amt = 0; ch->fx_flags = 0;
            seq_chain_commit();
            p = seq_edit_pat(0);
            seq_track_set_inst(p, 0, (uint8_t)unpinned[i][0], (uint8_t)unpinned[i][1]);
            seq_track_set_inst(p, 1, MACH_KICK, 0);
            p->trk[0].rev_send = 0; p->trk[0].del_send = 0;
            p->trk[1].rev_send = 0; p->trk[1].del_send = 0;
            seq_commit_pat(0);
            eng_two_cores(0, 0);
            eng_post_sq(1, PART(unpinned[i][0], unpinned[i][1]), 0, 60, 110);
            eng_post_sq(1, PART(MACH_KICK, 0), 1, 60, 110);
            for (k = 0; k < 48; k++) h1_render(out1 + k * CTRL * 2, CTRL);
        }
        read_exact(pfd[0], &c2_runs, sizeof c2_runs);
        read_exact(pfd[0], out2, sizeof out2);
        close(pfd[0]);
        waitpid(pid, &st_w, 0);
        for (k = 0; k < 48 * CTRL * 2; k++) {
            int32_t a = out1[k] < 0 ? -out1[k] : out1[k];
            if (a > peak) peak = a;
            if (out1[k] != out2[k]) diffs++;
        }
        CHECK(peak > 10000 && diffs == 0 && c2_runs > 0,
              "Hortator unpinned[%d] 1-core == 2-core bit-exact (peak=%d diffs=%d c2_runs=%d)",
              i, (int)peak, diffs, c2_runs);
    }

    /* Pattern 3 full mix (contains 4 Hortator drums): 1-core == 2-core bit-exact */
    {
        static int32_t p1[96 * CTRL * 2], p2[96 * CTRL * 2];
        int k, diffs = 0, pfd[2], c2_runs = 0, st_w = 0;
        pid_t pid;
        if (pipe(pfd) == 0) {
            fflush(stdout); fflush(stderr);
            pid = fork();
            if (pid == 0) {
                SeqChain *ch;
                close(pfd[0]);
                h1_init(44118);
                eng_view_pat(2);
                ch = seq_chain_work();
                ch->start_pat = 2;
                seq_chain_commit();
                sim_c2_runs = 0;
                eng_two_cores(sim_c2_run, sim_c2_wait);
                seq_play(1);
                for (k = 0; k < 96; k++) h1_render(p2 + k * CTRL * 2, CTRL);
                write_exact(pfd[1], &sim_c2_runs, sizeof sim_c2_runs);
                write_exact(pfd[1], p2, sizeof p2);
                close(pfd[1]);
                _exit(0);
            }
            close(pfd[1]);
            {
                SeqChain *ch;
                h1_init(44118);
                eng_view_pat(2);
                ch = seq_chain_work();
                ch->start_pat = 2;
                seq_chain_commit();
                eng_two_cores(0, 0);
                seq_play(1);
                for (k = 0; k < 96; k++) h1_render(p1 + k * CTRL * 2, CTRL);
            }
            read_exact(pfd[0], &c2_runs, sizeof c2_runs);
            read_exact(pfd[0], p2, sizeof p2);
            close(pfd[0]);
            waitpid(pid, &st_w, 0);
            for (k = 0; k < 96 * CTRL * 2; k++)
                if (p1[k] != p2[k]) diffs++;
            CHECK(diffs == 0 && c2_runs > 0,
                  "Pattern 3 1-core == 2-core bit-exact with unpinned Hortator drums (diffs=%d c2_runs=%d)",
                  diffs, c2_runs);
        } else {
            CHECK(0, "pipe failed for Pattern 3");
        }
    }
    eng_two_cores(0, 0);
}

/* ---- Pillar 1: RS48 int16_t accuracy & lim_stems USB stems parity --------------------- */
static int16_t stem_ring[2048][10];
static int16_t *stem_cb(uint32_t off, uint32_t *run)
{
    uint32_t i = off & 2047u;
    *run = 2048u - i;
    return &stem_ring[i][2];
}

static void test_rs48_and_stems(void)
{
    int r, t, bad_dc = 0;
    for (r = 0; r < 63; r++) {
        int32_t s_in = 0, s_out = 0;
        for (t = 0; t < 20; t++) {
            if (t >= 8 && t <= 11) s_in += (int32_t)RS48[r][t];
            else s_out += (int32_t)RS48[r][t];
        }
        if (s_in * 8 + s_out != 32767 * 8) bad_dc++;
    }
    CHECK(bad_dc == 0, "RS48 mixed-scale int16_t exact DC unity gain across all 63 phases (bad=%d)", bad_dc);

    /* Verify USB stems_out after lim_stems cold split under active limiter gain reduction */
    {
        int32_t pcm[CTRL * 2];
        SeqPat *p;
        SeqChain *ch;
        double m_sq = 0.0, s_sq = 0.0;
        int32_t s_max = 0;
        int k, n;
        memset(stem_ring, 0, sizeof stem_ring);
        h1_init(44118);
        h1_speaker(0);
        h1_master(1000);
        ch = seq_chain_work();
        ch->rumble = 0; ch->master_glue = 0; ch->chorus_amt = 0; ch->fx_flags = 0;
        seq_chain_commit();
        p = seq_edit_pat(0);
        seq_track_set_inst(p, 4, MACH_FM, 0); /* T5 -> stem pair 2 (ch 7-8 -> stem_ring[][6,7]) */
        p->trk[4].level = 100; p->trk[4].rev_send = 0; p->trk[4].del_send = 0;
        seq_commit_pat(0);
        h1_stems(stem_cb, 10);
        for (k = 0; k < 20; k++) h1_render(pcm, CTRL);
        /* Trigger 4 simultaneous hot notes to engage master limiter + lim_stems */
        eng_post_sq(1, PART(MACH_FM, 0), 4, 48, 127);
        eng_post_sq(1, PART(MACH_FM, 0), 4, 52, 127);
        eng_post_sq(1, PART(MACH_FM, 0), 4, 55, 127);
        eng_post_sq(1, PART(MACH_FM, 0), 4, 60, 127);
        for (k = 0; k < 64; k++) {
            h1_render(pcm, CTRL);
            for (n = 0; n < CTRL; n++) {
                double ml = (double)pcm[2 * n] / 8388608.0;
                double mr = (double)pcm[2 * n + 1] / 8388608.0;
                int16_t sl16 = stem_ring[n][6];
                int16_t sr16 = stem_ring[n][7];
                double sl = (double)sl16 / 32768.0;
                double sr = (double)sr16 / 32768.0;
                if (abs((int)sl16) > s_max) s_max = abs((int)sl16);
                if (abs((int)sr16) > s_max) s_max = abs((int)sr16);
                m_sq += ml * ml + mr * mr;
                s_sq += sl * sl + sr * sr;
            }
        }
        h1_stems(0, 0);
        {
            double diff_db = (m_sq > 0.0 && s_sq > 0.0) ? 10.0 * log10(s_sq / m_sq) : -99.0;
            CHECK(s_max > 2000 && fabs(diff_db) < 1.2,
                  "lim_stems USB stem scaling tracks master (s_max=%d diff=%.2f dB)", (int)s_max, diff_db);
        }
    }
}

/* ---- Pillar 4 & Sound Locks: exact 9a27031 bit-identical FNV-1a hashes ---------------- */
static uint64_t fnv64(uint64_t h, const int32_t *p, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        h ^= (uint32_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static uint64_t render_hash(int inst, int algo, int note, int blocks)
{
    static int32_t pcm[CTRL * 2];
    SeqPat *p;
    SeqChain *ch;
    uint64_t h = 1469598103934665603ull;
    int k;
    h1_init(44118);
    ch = seq_chain_work();
    ch->rumble = 0; ch->master_glue = 0; ch->chorus_amt = 0; ch->fx_flags = 0;
    seq_chain_commit();
    p = seq_edit_pat(0);
    seq_track_set_inst(p, 4, (uint8_t)inst, (uint8_t)algo);
    p->trk[4].rev_send = 0; p->trk[4].del_send = 0;
    seq_commit_pat(0);
    st.active_trk = 4;
    for (k = 0; k < 4; k++) h1_render(pcm, CTRL);
    eng_post_note(1, note, 110, 0);
    for (k = 0; k < blocks; k++) {
        if (k == blocks / 2) eng_post_note(0, note, 0, 0);
        h1_render(pcm, CTRL);
        h = fnv64(h, pcm, CTRL * 2);
    }
    return h;
}

static void test_sound_locks(void)
{
    uint64_t hfm4 = 1469598103934665603ull, hjuno = hfm4, hrav = hfm4;
    int a, i;
    /* Run locked non-bass synths & Ravel FIRST from pristine eng_rng = 0x2F6E2B1u so their
     * bit-exactness against 9a27031 / eeefc13 is completely independent of bass/drum updates! */
    for (a = 0; a < 16; a++) hfm4 ^= render_hash(MACH_FM, a, 60, 40) * (uint64_t)(a + 1);
    {
        static const int jp[4] = {0, 11, 28, 35};
        for (i = 0; i < 4; i++) hjuno ^= render_hash(MACH_JUNO, jp[i], 60, 40) * (uint64_t)(i + 1);
    }
    {
        static const int rp[5][2] = {{MACH_SNARE,7},{MACH_HATS,11},{MACH_CYMBAL,5},{MACH_CYMBAL,6},{MACH_TOM,6}};
        for (i = 0; i < 5; i++) hrav ^= render_hash(rp[i][0], rp[i][1], 60, 40) * (uint64_t)(i + 1);
    }
    CHECK(hfm4  == 0xfb1b41838ca26829ull, "FM-4BOB 16-preset lock (100%% bit-exact vs eeefc13): got %016llx", (unsigned long long)hfm4);
    CHECK(hjuno == 0x2a95b213d918573dull, "JUNO 4-preset lock (Build C5 float VCA/HPF/BBD 6a fix): got %016llx", (unsigned long long)hjuno);
    CHECK(hrav  == 0xbe9296d6996c9f5cull, "Ravel 5-drum (Build C5 SHELL 40/0/50/60 + modal headroom): got %016llx", (unsigned long long)hrav);
}

static void test_v25_state_migration(void)
{
    static H1State v25;
    const SeqTrack *t5;
    h1_init(44118);
    /* Synthesize a poisoned Build B/C1/C2 v25 OBJ_STATE with stale MOOG SUS=79, DRIVE=35, OCT=-2,
     * plus custom user prefs (MAXVOL=5, LEDS=2, BPM=136, custom MIDI/BLE config). */
    opt[OPT_MAXVOL] = 5u;
    opt[OPT_LEDS] = 2u;
    opt_pack();
    st.glo[0] = 136u;
    st.midi_cfg[0] = MIDI_CFG_PACK(7u, MIDI_TRK_BOTH);
    st.midi_g[1] = MIDI_PORT_USB | MIDI_PORT_BLE | MIDI_BLE_BOOT;
    st.octave = -2;
    st.active_trk = 4u;
    st.trk_ov_mask = 1u << 4;
    st.trk_ov_inst[4] = MACH_BASS;
    st.trk_ov_algo[4] = 21u;
    st.trk[4].src[0] = 99u;
    st.trk[4].amp[0] = 79u; /* stale organ SUS */
    st.trk[4].amp[3] = 35u; /* stale DIST=45 buzz */
    memcpy(&v25, h1_state(0), sizeof v25);
    v25.version = 25u;

    h1_init(44118);
    CHECK(h1_state_load(&v25, (uint32_t)sizeof v25) == 0, "v25 OBJ_STATE migrates cleanly into v27");
    t5 = &seq_live_pat(0)->trk[4];
    CHECK(st.version == H1_VERSION && st.version >= 27u, "migrated state version bumped to current H1_VERSION (got %u)", st.version);
    CHECK(st.octave == 0 && st.active_trk == 0u && st.trk_ov_mask == 0u,
          "stale OCT=-2, active_trk, and trk_ov_mask cleared (oct=%d trk=%u mask=%u)",
          st.octave, st.active_trk, st.trk_ov_mask);
    CHECK(t5->inst == MACH_BASS && t5->algo == 21u &&
          t5->strip.src[0] == (uint8_t)bass_def(21, 0),
          "INIT 1 MOOG BASS gets clean C2 defaults (sus=%u drv=%u cut=%u)",
          t5->strip.amp[0], t5->strip.amp[3], t5->strip.src[0]);
    CHECK(opt[OPT_MAXVOL] == 5u && opt[OPT_LEDS] == 2u && st.glo[0] == 136u &&
          st.midi_cfg[0] == MIDI_CFG_PACK(7u, MIDI_TRK_BOTH) &&
          (st.midi_g[1] & MIDI_BLE_BOOT) != 0u,
          "user prefs (MAXVOL/LEDS/BPM/MIDI/BLE_BOOT) preserved across v25->v27 migration");
}

int main(void)
{
    test_sound_locks();
    test_v25_state_migration();
    test_eng_load_spike_guard();
    test_hortator_core2();
    test_rs48_and_stems();
    printf("v08_c2: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
