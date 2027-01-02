/* BOB-OS V08 Build C9 Gate:
 *   C9-1: Post-draw UI frame throttle (h1_frame_done + 28 ms / 65 ms quiet gaps even on 150 ms frames,
 *         h1_heavy_audio() flag for atomic send_rest(), instant 0 ms wake on knob/key/button/MIDI edit,
 *         MIDI Clock 0xF8 ignored).
 *   C9-2: jcap anti-pump & latch: zero oscillation on 85/114% heavy scenes, 1s->2s->4s->latch on repeated
 *         probe failure, clean unlatch on transport stop / pattern change / <76% load, and intact recovery
 *         on calm 83% (<94% peaks) scenes.
 *   C9-3: vcap 8-track floor & recovery: single H1_LOAD_CUT spike (<94% avg) holds vcap >= 8 (never crushes
 *         8-track pattern to 5..6), DUB STAB survives drum hits, and vcap < 8 recovers to 8 at <87% load
 *         while staying capped at 8 until <82%.
 *   C9-4: VMODE_CHORD1 (DUB STAB & MACH_STAB) reuses sounding slot under heavy load (load_s >= 78%) with
 *         max 1 concurrent voice and click-free Mid/Side declick; preserves 2-slot fade under <78% load.
 *   C9-5: ANALOG SAW (.c1_text Core-2 SRAM path at DRIVE=0, Core-0 fallback at DRIVE>0) & unified
 *         voice_channel_strip() (neutral bypass + all 5 filter modes + drive): clean, bit-exact 1c==2c.
 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/bass_voice.h"
#include "../core/drums.h"

void ui_seq_set_trk(uint8_t);
int bass_core0(int t, int algo);

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } \
} while (0)

static int32_t g_pcm[CTRL * 2];

static void render_turns(int n_turns, int pct)
{
    int t, b;
    for (t = 0; t < n_turns; t++) {
        for (b = 0; b < 8; b++) h1_render(g_pcm, CTRL);
        h1_load(pct);
    }
}

static void setup_pat(int pat, int load_pct)
{
    SeqChain *cw;
    h1_init(44100);
    cw = seq_chain_work();
    cw->start_pat = (uint8_t)pat;
    seq_chain_commit();
    eng_view_pat(pat);
    render_turns(25, load_pct);
}

/* ---- C9-1: Post-Draw UI Frame Throttle & Heavy Audio Atomic Flush Flag ---- */
static void test_c9_1_post_draw_ui_throttle(void)
{
    H1Perf hp;
    uint32_t ms = 100u;
    int i, throttled_150 = 0, throttled_med = 0;

    h1_init(44100);
    memset(&hp, 0, sizeof hp);
    for (i = 0; i < 4; i++) {
        ms += 16u;
        h1_frame(ms);
        h1_frame_done(ms + 4u);
    }

    /* Heavy audio (aud_avg = 82%, aud_max = 104%), idle >= 250 ms, 150 ms wall-clock frame */
    hp.aud_avg = 82u;
    hp.aud_max = 104u;
    h1_perf_set(&hp);
    CHECK(h1_heavy_audio() == 1, "C9-1: h1_heavy_audio()==1 at aud_avg=82%%");

    ms += 300u; /* idle > 250 ms */
    h1_frame(ms);
    CHECK(h1_frame_throttled() == 0, "C9-1: initial frame after idle draws");
    ms += 150u; /* simulate 150 ms audio-preempted draw + flush! */
    h1_frame_done(ms);

    /* Next 64 ms MUST be throttled (C8 had 0% throttling here because 151 >= 44!) */
    for (i = 1; i <= 64; i += 7) {
        h1_frame(ms + (uint32_t)i);
        if (h1_frame_throttled()) throttled_150++;
    }
    CHECK(throttled_150 == 10, "C9-1: all 10 polls inside 65 ms post-draw quiet window after 150 ms frame are throttled (got %d/10)",
          throttled_150);

    /* MIDI Clock (0xF8) MUST NOT wake throttle */
    h1_midi(0xF8u, 0u, 0u);
    h1_frame(ms + 50u);
    CHECK(h1_frame_throttled() == 1, "C9-1: MIDI Clock 0xF8 does NOT wake UI throttle");

    /* Exact 65 ms post-draw boundary wakes cleanly */
    h1_frame(ms + 65u);
    CHECK(h1_frame_throttled() == 0, "C9-1: frame draws cleanly at >= 65 ms post-draw quiet gap");
    ms += 65u + 120u;
    h1_frame_done(ms);

    /* Instant 0 ms wake on encoder touch mid-window */
    h1_frame(ms + 10u);
    CHECK(h1_frame_throttled() == 1, "C9-1: mid-window frame throttled before touch");
    h1_encoder(H1_ENC_K1, 1);
    h1_frame(ms + 11u);
    CHECK(h1_frame_throttled() == 0, "C9-1: encoder touch wakes UI immediately with 0 ms latency");
    ms += 11u + 20u;
    h1_frame_done(ms);

    /* Instant wake on MIDI CC 20 edit after idle returns */
    ms += 300u;
    h1_frame(ms);
    ms += 100u;
    h1_frame_done(ms);
    h1_frame(ms + 10u);
    CHECK(h1_frame_throttled() == 1, "C9-1: throttled again after 250 ms idle");
    h1_midi(0xB0u, 20u, 64u);
    h1_frame(ms + 12u);
    CHECK(h1_frame_throttled() == 0, "C9-1: MIDI CC 20 edit wakes UI immediately");
    ms += 12u + 10u;
    h1_frame_done(ms);

    /* Medium-high audio (aud_avg = 70%, aud_max = 88%): 28 ms post-draw gap, h1_heavy_audio() == 0 */
    hp.aud_avg = 70u;
    hp.aud_max = 88u;
    h1_perf_set(&hp);
    CHECK(h1_heavy_audio() == 0, "C9-1: h1_heavy_audio()==0 at aud_avg=70%% aud_max=88%%");
    ms += 300u;
    h1_frame(ms);
    ms += 50u; /* 50 ms frame */
    h1_frame_done(ms);
    for (i = 1; i <= 27; i += 4) {
        h1_frame(ms + (uint32_t)i);
        if (h1_frame_throttled()) throttled_med++;
    }
    CHECK(throttled_med == 7, "C9-1: aud_avg=70%% enforces 28 ms post-draw gap even after 50 ms frame (got %d/7)",
          throttled_med);
    h1_frame(ms + 28u);
    CHECK(h1_frame_throttled() == 0, "C9-1: aud_avg=70%% draws cleanly at +28 ms post-draw");
    ms += 28u + 10u;
    h1_frame_done(ms);

    /* Peak-triggered heavy audio: aud_avg = 60%, aud_max = 99% -> heavy + 65 ms gap */
    hp.aud_avg = 60u;
    hp.aud_max = 99u;
    h1_perf_set(&hp);
    CHECK(h1_heavy_audio() == 1, "C9-1: h1_heavy_audio()==1 when aud_max>=98%%");
    ms += 300u;
    h1_frame(ms);
    ms += 80u;
    h1_frame_done(ms);
    h1_frame(ms + 60u);
    CHECK(h1_frame_throttled() == 1, "C9-1: aud_max=99%% enforces 65 ms post-draw gap");
    h1_frame(ms + 65u);
    CHECK(h1_frame_throttled() == 0, "C9-1: aud_max=99%% draws at +65 ms");
}

/* ---- C9-2: jcap Anti-Pump, Probe Latch & Scene/Stop/Relief Reset ---- */
static void test_c9_2_jcap_no_pump_and_latch(void)
{
    int turn, prev_j, osc = 0, probes = 0, j_low, recovered;

    /* 2A: Realistic 85 / 114% heavy Pat 3 scene -> ZERO endless jcap oscillation */
    setup_pat(2, 85);
    seq_play(1);
    render_turns(84, 85);
    render_turns(1, H1_LOAD_CUT); /* drop jcap */
    prev_j = eng_jcap();
    CHECK(prev_j < 4, "C9-2A: setup cut dropped jcap < 4 (got %d)", prev_j);
    for (turn = 0; turn < 2500; turn++) {
        int pct = (turn % 21 == 0) ? 98 : 85; /* 85% steady + 98% step peaks */
        render_turns(1, pct);
        if (eng_jcap() != prev_j) {
            osc++;
            prev_j = eng_jcap();
        }
    }
    seq_play(0);
    CHECK(osc == 0, "C9-2A: 85/98%% heavy scene causes ZERO jcap oscillation over 2500 turns (osc=%d)", osc);

    /* 2B: Repeated 1s -> 2s -> 4s probe failure latches jcap indefinitely until stop / pattern change / <76% */
    setup_pat(2, 82);
    seq_play(1);
    render_turns(84, 82);
    render_turns(1, H1_LOAD_CUT);
    j_low = eng_jcap();
    CHECK(j_low < 4, "C9-2B: initial cut dropped jcap (got %d)", j_low);

    /* Fail 3 consecutive probes (1s, 2s, 4s): probe 3 failure must latch! */
    for (probes = 0; probes < 3; probes++) {
        int found = 0;
        for (turn = 1; turn <= 900; turn++) {
            render_turns(1, 82);
            if (eng_jcap() > j_low) { found = 1; break; }
        }
        CHECK(found == 1, "C9-2B: probe %d fired before latch (jcap=%d)", probes + 1, eng_jcap());
        /* Trigger cut inside 2s probe window */
        render_turns(25, 82);
        render_turns(1, H1_LOAD_CUT);
        j_low = eng_jcap();
    }

    /* Now latched: 2,000 turns (~11.6 s) at 82% MUST perform ZERO probes! */
    osc = 0;
    for (turn = 0; turn < 2000; turn++) {
        render_turns(1, 82);
        if (eng_jcap() != j_low) { osc++; break; }
    }
    CHECK(osc == 0, "C9-2B: after 3 failed probes (1s->2s->4s), jcap latches with ZERO probes over 2000 turns");

    /* Transport stop -> start MUST unlatch and allow recovery */
    seq_play(0);
    render_turns(2, 82);
    seq_play(1);
    recovered = 0;
    for (turn = 0; turn < 300; turn++) {
        render_turns(1, 82);
        if (eng_jcap() > j_low) { recovered = 1; break; }
    }
    CHECK(recovered == 1, "C9-2B: transport stop/start unlatches jcap cleanly");

    /* Re-latch via 3 failed probes, then verify load_s < 76% unlatches cleanly */
    render_turns(1, H1_LOAD_CUT);
    j_low = eng_jcap();
    for (probes = 0; probes < 3; probes++) {
        for (turn = 1; turn <= 900; turn++) {
            render_turns(1, 82);
            if (eng_jcap() > j_low) break;
        }
        render_turns(25, 82);
        render_turns(1, H1_LOAD_CUT);
        j_low = eng_jcap();
    }
    render_turns(250, 70); /* drop below ROOM_AT (76%) -> unlatches and recovers to 4! */
    CHECK(eng_jcap() == 4, "C9-2B: load < 76%% unlatches jcap and restores jcap==4 (got %d)", eng_jcap());

    /* Pattern change MUST also unlatch cleanly */
    render_turns(40, 82);
    render_turns(1, H1_LOAD_CUT);
    j_low = eng_jcap();
    for (probes = 0; probes < 3; probes++) {
        for (turn = 1; turn <= 900; turn++) {
            render_turns(1, 82);
            if (eng_jcap() > j_low) break;
        }
        render_turns(25, 82);
        render_turns(1, H1_LOAD_CUT);
        j_low = eng_jcap();
    }
    {
        SeqChain *cw = seq_chain_work();
        cw->start_pat = 3u;
        seq_chain_commit();
        seq_play(0);
        eng_view_pat(3);
        render_turns(2, 82);
        seq_play(1);
    }
    recovered = 0;
    for (turn = 0; turn < 300; turn++) {
        render_turns(1, 82);
        if (eng_jcap() > j_low) { recovered = 1; break; }
    }
    seq_play(0);
    CHECK(recovered == 1, "C9-2B: pattern switch unlatches jcap cleanly");

    /* 2C: Calm 83% with occasional 90% (<94%) peaks still recovers jcap -> 4 */
    setup_pat(2, 83);
    seq_play(1);
    render_turns(84, 83);
    render_turns(1, H1_LOAD_CUT);
    CHECK(eng_jcap() < 4, "C9-2C: single spike dropped jcap (got %d)", eng_jcap());
    for (turn = 0; turn < 1000; turn++) {
        int pct = (turn % 40 == 0) ? 90 : 82; /* avg ~82.2%, peaks 90 < 94 */
        render_turns(1, pct);
    }
    seq_play(0);
    CHECK(eng_jcap() == 4, "C9-2C: calm 82..90%% (<94%% peak) recovers jcap -> 4 (got %d)", eng_jcap());
}

/* ---- C9-3: vcap 8-Track Floor & Recovery (DUB STAB Survival) ---- */
static void test_c9_3_vcap_8track_floor(void)
{
    SeqPat *ep;
    int i, dub_alive = 0;

    /* Put DUB STAB (MACH_FM algo 14) on T6 of Pattern 3, mute T8 JUNO so H1_LOAD_CUT hits !thin branch */
    setup_pat(2, 84);
    ep = seq_edit_pat(2);
    seq_track_set_inst(ep, 5, MACH_FM, 14); /* DUB STAB on T6 */
    ep->trk[7].mute = 1u;
    seq_commit_pat(2);

    /* Fire 5 voices (Kick, Clap, Hat, Bass, DUB STAB) at 84% load, then hit single H1_LOAD_CUT */
    eng_post_sq(1, PART(MACH_KICK, 5), 0, 60, 110);
    eng_post_sq(1, PART(MACH_CLAP, 2), 1, 60, 100);
    eng_post_sq(1, PART(MACH_HATS, 8), 2, 60, 100);
    eng_post_sq(1, PART(MACH_BASS, 26), 4, 34, 105);
    eng_post_sq(1, PART(MACH_FM, 14), 5, 57, 115);
    render_turns(2, 84);
    render_turns(1, H1_LOAD_CUT); /* pushes load_s to ~90% (<94%) */
    CHECK(eng_vcap() >= 8, "C9-3: single H1_LOAD_CUT at 84%% avg holds vcap >= 8 (got %d, C8 crashed to 5!)",
          eng_vcap());

    /* Fire DUB STAB + 5 drum/bass hits: DUB STAB MUST stay alive with vcap >= 8 */
    eng_post_sq(1, PART(MACH_FM, 14), 5, 57, 115);
    render_turns(1, 84);
    eng_post_sq(1, PART(MACH_HATS, 8), 2, 60, 100);
    eng_post_sq(1, PART(MACH_HATS, 9), 3, 60, 100);
    eng_post_sq(1, PART(MACH_CLAP, 2), 1, 60, 100);
    eng_post_sq(1, PART(MACH_TOM, 7), 6, 52, 100);
    render_turns(2, 84);
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].stage != 4 && (voices[i].trk & 7u) == 5u && PART_INST(voices[i].part) == MACH_FM)
            dub_alive++;
    CHECK(dub_alive == 1, "C9-3: DUB STAB survives rapid drum hits at 84%% load (dub_alive=%d)", dub_alive);

    /* Sustained 95% overload drops vcap <= 3; then 85% (<87%) recovers back to 8 and stops at 8 */
    render_turns(100, 95);
    CHECK(eng_vcap() <= 3, "C9-3: sustained 95%% overload still sheds vcap <= 3 (got %d)", eng_vcap());
    render_turns(500, 85);
    CHECK(eng_vcap() == 8, "C9-3: at 85%% (<87%%), vcap recovers to 8-track floor and waits below NVOICE (got %d)",
          eng_vcap());
    render_turns(450, 78);
    CHECK(eng_vcap() == NVOICE, "C9-3: at 78%% (<82%%), vcap recovers fully to NVOICE=%d (got %d)",
          NVOICE, eng_vcap());
}

/* ---- C9-4: VMODE_CHORD1 Single-Slot Reuse Under Heavy Load (>=78%) ---- */
static void check_chord1_mode(int inst, int algo, const char *label)
{
    SeqPat *ep;
    int hit, blk, i, max_v_lo = 0, max_v_hi = 0, bad_nan = 0, stuck = 0, last_note = 55;
    float max_pk = 0.0f, max_bdj = 0.0f, prev_l = 0.0f;

    /* Low load (30%): preserves 2-slot fade */
    setup_pat(0, 30);
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 5, (uint8_t)inst, (uint8_t)algo);
    ep->trk[5].vmode = VMODE_CHORD1;
    ep->trk[5].rev_send = ep->trk[5].del_send = 0u;
    seq_commit_pat(0);
    for (hit = 0; hit < 4; hit++) {
        eng_post_sq(1, PART(inst, algo), 5, 57 + (hit & 1) * 3, 115);
        for (blk = 0; blk < 55; blk++) {
            int cnt = 0;
            h1_render(g_pcm, CTRL);
            if ((blk & 7) == 7) h1_load(30);
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage && (voices[i].trk & 7u) == 5u) cnt++;
            if (cnt > max_v_lo) max_v_lo = cnt;
        }
    }
    CHECK(max_v_lo == 2, "C9-4 (%s): load_s<78%% preserves 2-slot smooth fade (max_v=%d)", label, max_v_lo);

    /* Heavy load (82% >= 78%): reuses sounding slot cleanly (max 1 voice!) with zero click/DC */
    setup_pat(0, 82);
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 5, (uint8_t)inst, (uint8_t)algo);
    ep->trk[5].vmode = VMODE_CHORD1;
    ep->trk[5].rev_send = ep->trk[5].del_send = 0u;
    seq_commit_pat(0);
    for (hit = 0; hit < 12; hit++) {
        last_note = 55 + (hit % 4) * 2;
        eng_post_sq(1, PART(inst, algo), 5, last_note, 118);
        for (blk = 0; blk < 55; blk++) { /* ~40 ms rapid retriggers */
            int cnt = 0;
            h1_render(g_pcm, CTRL);
            if ((blk & 7) == 7) h1_load(82);
            for (i = 0; i < NVOICE; i++)
                if (voices[i].stage && (voices[i].trk & 7u) == 5u) cnt++;
            if (cnt > max_v_hi) max_v_hi = cnt;
            if (hit > 0 && blk == 0) {
                float s0 = (float)g_pcm[0] * (1.0f / 8388608.0f);
                float bdj = fabsf(s0 - prev_l);
                if (bdj > max_bdj) max_bdj = bdj;
            }
            for (i = 0; i < CTRL; i++) {
                float l = (float)g_pcm[2 * i] * (1.0f / 8388608.0f);
                float r = (float)g_pcm[2 * i + 1] * (1.0f / 8388608.0f);
                float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
                if (!isfinite(l) || !isfinite(r)) bad_nan++;
                if (a > max_pk) max_pk = a;
                prev_l = l;
            }
        }
    }
    eng_post_sq(0, PART(inst, algo), 5, last_note, 0);
    for (blk = 0; blk < 1800; blk++) h1_render(g_pcm, CTRL);
    for (i = 0; i < NVOICE; i++) if (voices[i].stage && (voices[i].trk & 7u) == 5u) stuck++;

    printf("  C9-4 %s: max_v(lo/hi)=%d/%d pk=%.3f max_bdj=%.4f nan=%d stuck=%d\n",
           label, max_v_lo, max_v_hi, (double)max_pk, (double)max_bdj, bad_nan, stuck);
    CHECK(max_v_hi == 1, "C9-4 (%s): load_s>=78%% reuses sounding slot with max 1 concurrent voice (got %d)",
          label, max_v_hi);
    CHECK(max_pk > 0.10f && max_pk < 0.90f && max_bdj < 0.12f && bad_nan == 0 && stuck == 0,
          "C9-4 (%s): heavy-load reuse is clean, unclipped, declicked, 0 stuck (pk=%.3f bdj=%.4f stuck=%d)",
          label, (double)max_pk, (double)max_bdj, stuck);
}

/* ---- C9-5: ANALOG SAW Core-2 SRAM Path & Unified voice_channel_strip ---- */
static int fake_c2_run(void (*fn)(uint32_t), uint32_t arg) { fn(arg); return 1; }
static int fake_c2_wait(void) { return 0; }

static uint64_t render_a4_fork(int two_cores, int drv_val, int *out_core0)
{
    int pfd[2];
    pid_t pid;
    uint64_t res[2] = {0u, 0u};
    if (pipe(pfd) != 0) return 0u;
    pid = fork();
    if (pid == 0) {
        SeqPat *ep;
        int blk, i;
        uint64_t h = 1469598103934665603ull;
        int c0 = -1;
        close(pfd[0]);
        h1_two_cores(two_cores ? fake_c2_run : 0, two_cores ? fake_c2_wait : 0);
        h1_init(44100);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 4, MACH_BASS, 26); /* ANALOG SAW */
        ep->trk[4].strip.amp[3] = (uint8_t)drv_val;
        ep->trk[4].rev_send = ep->trk[4].del_send = 0u;
        seq_commit_pat(0);
        eng_post_sq(1, PART(MACH_KICK, 0), 0, 60, 100);
        eng_post_sq(1, PART(MACH_BASS, 26), 4, 36, 118);
        for (blk = 0; blk < 200; blk++) {
            if (blk == 120) eng_post_sq(0, PART(MACH_BASS, 26), 4, 36, 0);
            h1_render(g_pcm, CTRL);
            if (blk == 2) c0 = bass_core0(4, 26);
            for (i = 0; i < CTRL * 2; i++) {
                uint32_t v = (uint32_t)g_pcm[i];
                h ^= v & 0xFFu; h *= 1099511628211ull;
                h ^= (v >> 8) & 0xFFu; h *= 1099511628211ull;
                h ^= (v >> 16) & 0xFFu; h *= 1099511628211ull;
                h ^= (v >> 24) & 0xFFu; h *= 1099511628211ull;
            }
        }
        res[0] = h;
        res[1] = (uint64_t)(uint32_t)c0;
        (void)write(pfd[1], res, sizeof res);
        close(pfd[1]);
        _exit(0);
    }
    close(pfd[1]);
    (void)read(pfd[0], res, sizeof res);
    close(pfd[0]);
    waitpid(pid, 0, 0);
    if (out_core0) *out_core0 = (int)(int32_t)res[1];
    return res[0];
}

static void test_c9_5_analog_saw_and_strip(void)
{
    int drv_mode, mode, blk, i;

    /* ANALOG SAW (algo 26): DRIVE=0 -> bass_core0()==0 (Core 2); DRIVE=50 -> bass_core0()==1 (Core 0); 1c==2c */
    for (drv_mode = 0; drv_mode < 2; drv_mode++) {
        int c0_1 = -1, c0_2 = -1;
        uint64_t h1 = render_a4_fork(0, drv_mode ? 50 : 0, &c0_1);
        uint64_t h2 = render_a4_fork(1, drv_mode ? 50 : 0, &c0_2);
        CHECK(c0_1 == drv_mode && c0_2 == drv_mode, "C9-5: ANALOG SAW DRIVE=%d has bass_core0()==%d (got %d/%d)",
              drv_mode ? 50 : 0, drv_mode, c0_1, c0_2);
        CHECK(h1 != 0u && h1 == h2,
              "C9-5: ANALOG SAW DRIVE=%d is 1-core == 2-core bit-identical (%016llx vs %016llx)",
              drv_mode ? 50 : 0, (unsigned long long)h1, (unsigned long long)h2);
    }

    /* Unified voice_channel_strip: neutral fast-path + all 5 filter modes + drive */
    for (mode = 0; mode < FLT_NTYPES; mode++) {
        SeqPat *ep;
        float pk = 0.0f;
        int nan_n = 0;
        h1_init(44100);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 5, MACH_STAB, 1);
        ep->trk[5].strip.flt[0] = (mode == FLT_DJ) ? 35u : 65u;
        ep->trk[5].strip.flt[1] = 35u;
        ep->trk[5].strip.flt[3] = (uint8_t)mode;
        ep->trk[5].rev_send = ep->trk[5].del_send = 0u;
        seq_commit_pat(0);
        eng_post_sq(1, PART(MACH_STAB, 1), 5, 57, 115);
        for (blk = 0; blk < 80; blk++) {
            h1_render(g_pcm, CTRL);
            for (i = 0; i < CTRL * 2; i++) {
                float x = (float)g_pcm[i] * (1.0f / 8388608.0f);
                if (!isfinite(x)) nan_n++;
                if (fabsf(x) > pk) pk = fabsf(x);
            }
        }
        CHECK(pk > 0.02f && pk < 0.95f && nan_n == 0,
              "C9-5: unified voice_channel_strip mode=%d clean & active (pk=%.4f nan=%d)",
              mode, (double)pk, nan_n);
    }
}

int main(void)
{
    printf("== v08_c9: Build C9 Real-Time Overrun, DUB STAB & UI Throttle Gate ==\n");
    test_c9_1_post_draw_ui_throttle();
    test_c9_2_jcap_no_pump_and_latch();
    test_c9_3_vcap_8track_floor();
    check_chord1_mode(MACH_FM, 14, "DUB STAB");
    check_chord1_mode(MACH_STAB, 1, "DUB-1 SAWS");
    test_c9_5_analog_saw_and_strip();
    printf("v08_c9: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n != 0;
}
