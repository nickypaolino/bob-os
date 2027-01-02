/* BOB-OS V08 Build C6 Comprehensive Gate (Steps 1..4):
 *   S1: Drums & Hats — DIGI OPEN 50/68/60/30 + v28->v29 migration preserving basses/octave/opt/MIDI;
 *       606 switch-in 0.000000 click; 606 OPEN DIRT & DRIVE monotonic response;
 *       808 OPEN, DIGI OPEN, SHELL (40/100/0/0), DIGI CONGA long-DECAY single + 12 Hz rapid-hit 0 clip.
 *   S2: JUNO live takeover over simultaneous/ringing SEQ notes (0 slot collisions, clean resume after
 *       release, polyphonic sharing past 120 ms) + h1_taper (0->0.0, 25%->0.175, 50%->0.40, 100%->1.0).
 *   S3: UI fixes — TRACKS T5 lock diamond strictly under T5 (0 px under T7 FM-4BOB); 0 'o NO MOT' header
 *       pixels + 2.05 s motion toasts; SONGS SLOT 2 3s hold live progress bar + auto-fire via
 *       h1_song_poll + held release keeping "SONG SAVED" + wipe & reload round-trip.
 *   S4: Build C6 Persistent User Presets (16 slots in USER 1 / USER 2, OBJ_UPRESET):
 *       Save tweaked JUNO, 303, MOOG BASS, STAB, FM-4BOB, SYNTH patches via BK9+BK10/BK11+1s W1..W8 hold
 *       -> serialize h1_upresets() -> cold h1_init + H1_VERSION bump test + h1_upresets_load -> short-tap
 *       load back -> 100% parameter + rendered audio match, JUNO guard, cross-type 2-tap, empty slot
 *       safety, Hold REC+W1 clear, ALL RESET wipe.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/drums.h"
#include "../core/juno.h"
#include "../core/reverb.h"

void ui_seq_set_trk(uint8_t);

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } \
} while (0)

static const uint8_t WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11]   = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static uint32_t g_ms = 100;
static int32_t g_pcm[256 * 2];

static void step_ms(uint32_t dt)
{
    uint32_t end = g_ms + dt;
    while (g_ms < end) {
        h1_render(g_pcm, 256);
        g_ms += 16;
        h1_frame(g_ms);
    }
}
static void tap_btn(int b) { h1_button(b, 1); step_ms(32); h1_button(b, 0); step_ms(32); }
static void tap_key(int k) { h1_key(k, 1); step_ms(32); h1_key(k, 0); step_ms(32); }

/* ---- Mock Flash Store for SONGS S3 test ---- */
static uint8_t mock_song_mem[SQ_STORE_OBJS][4096];
static int     mock_song_len[SQ_STORE_OBJS];
static uint8_t mock_song_io_buf[4096];

static void mock_song_clear(void)
{
    memset(mock_song_mem, 0, sizeof mock_song_mem);
    memset(mock_song_len, 0, sizeof mock_song_len);
}
static int mock_song_rd(uint32_t obj, void *dst, uint32_t max)
{
    if (obj >= SQ_STORE_OBJS || mock_song_len[obj] <= 0) return -1;
    if ((uint32_t)mock_song_len[obj] > max) return -1;
    memcpy(dst, mock_song_mem[obj], (size_t)mock_song_len[obj]);
    return mock_song_len[obj];
}
static int mock_song_wr(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > sizeof mock_song_mem[0]) return -1;
    memcpy(mock_song_mem[obj], src, len);
    mock_song_len[obj] = (int)len;
    return 0;
}

/* ---- S1: Drums & Hats ---- */
static void setup_dry_drum_trk(int inst, int algo, int k0, int k1, int k2, int k3)
{
    SeqPat *ep;
    SeqChain *cw;
    int blk;
    int32_t b[2 * CTRL];

    h1_init(44100);
    g_ms = 100;
    cw = seq_chain_work();
    cw->rumble = 0u; cw->sc[0] = 0u; cw->chorus_mode = 0u; cw->fx_flags = 0u;
    seq_chain_commit();
    rvb_type = 0u;
    st.active_trk = 2u;
    ui_seq_set_trk(2u);
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 2u, (uint8_t)inst, (uint8_t)algo);
    ep->trk[2].level = 100u;
    ep->trk[2].rev_send = ep->trk[2].del_send = 0u;
    if (k0 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 0) = (uint8_t)k0;
    if (k1 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 1) = (uint8_t)k1;
    if (k2 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 2) = (uint8_t)k2;
    if (k3 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 3) = (uint8_t)k3;
    seq_commit_pat(0);
    for (blk = 0; blk < 12; blk++) h1_render(b, CTRL);
}

static void render_drum_single_and_12hz(int inst, int algo, int k0, int k1, int k2, int k3,
                                        float *single_pk, int *single_clips,
                                        float *rapid_pk, int *rapid_clips, double *out_rms)
{
    int32_t b[2 * CTRL];
    float spk = 0.0f, rpk = 0.0f;
    int sclip = 0, rclip = 0, blk, i, ns = 0;
    double sum2 = 0.0;

    /* Single hit */
    setup_dry_drum_trk(inst, algo, k0, k1, k2, k3);
    h1_key(0, 1);
    for (blk = 0; blk < (int)(0.45 * 44100 / CTRL); blk++) {
        if (blk == 6) h1_key(0, 0);
        h1_render(b, CTRL);
        for (i = 0; i < CTRL; i++) {
            float l = (float)b[2 * i] * (1.0f / 8388608.0f);
            float r = (float)b[2 * i + 1] * (1.0f / 8388608.0f);
            float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            if (a > spk) spk = a;
            if (a > 0.89f) sclip++;
            sum2 += (double)l * (double)l;
            ns++;
        }
    }

    /* 12 Hz rapid-hit (every ~83.3 ms = ~115 CTRL blocks) */
    setup_dry_drum_trk(inst, algo, k0, k1, k2, k3);
    for (blk = 0; blk < (int)(1.05 * 44100 / CTRL); blk++) {
        int ph = blk % 115;
        if (ph == 0) h1_key(0, 1);
        else if (ph == 4) h1_key(0, 0);
        h1_render(b, CTRL);
        for (i = 0; i < CTRL; i++) {
            float l = (float)b[2 * i] * (1.0f / 8388608.0f);
            float r = (float)b[2 * i + 1] * (1.0f / 8388608.0f);
            float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            if (a > rpk) rpk = a;
            if (a > 0.89f) rclip++;
        }
    }

    if (single_pk) *single_pk = spk;
    if (single_clips) *single_clips = sclip;
    if (rapid_pk) *rapid_pk = rpk;
    if (rapid_clips) *rapid_clips = rclip;
    if (out_rms) *out_rms = sqrt(sum2 / (double)(ns ? ns : 1));
}

static void test_s1_drums_and_hats(void)
{
    /* 1. DIGI OPEN default 50/68/60/30 */
    {
        SeqPat *ep;
        int v0, v1, v2, v3;
        h1_init(44100);
        g_ms = 100;
        step_ms(48);
        st.active_trk = 2u; ui_seq_set_trk(2u);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 2u, MACH_HATS, 9u);
        seq_commit_pat(0);
        step_ms(32);
        v0 = h1_control(H1_ENC_K1, 0, 0, 0, 0);
        v1 = h1_control(H1_ENC_K2, 0, 0, 0, 0);
        v2 = h1_control(H1_ENC_K3, 0, 0, 0, 0);
        v3 = h1_control(H1_ENC_K4, 0, 0, 0, 0);
        CHECK(v0 == 50 && v1 == 68 && v2 == 60 && v3 == 30,
              "S1: DIGI OPEN HOME K1..K4 == 50/68/60/30 (got %d/%d/%d/%d)", v0, v1, v2, v3);
    }

    /* 2. v28 -> v29 migration preserves basses, st.octave, opt, MIDI while refreshing DIGI OPEN */
    {
        static H1State blob;
        const SeqTrack *t4, *t5;
        h1_init(44100);
        CHECK(H1_VERSION == 29u && st.version == 29u, "S1: H1_VERSION == 29");
        st.octave = -1;
        opt[OPT_MAXVOL] = 4u;
        opt[OPT_LEDS] = 2u;
        opt_pack();
        st.glo[0] = 136u;
        st.midi_cfg[2] = MIDI_CFG_PACK(9u, MIDI_TRK_BOTH);
        st.trk_ov_mask = (uint8_t)((1u << 3) | (1u << 4));
        st.trk_ov_inst[3] = MACH_HATS; st.trk_ov_algo[3] = 9u; /* DIGI OPEN stale C5 */
        st.trk[3].src[0] = 50u; st.trk[3].src[1] = 68u; st.trk[3].src[2] = 60u; st.trk[3].src[3] = 17u;
        st.trk[3].amp[3] = 17u;
        st.trk_ov_inst[4] = MACH_BASS; st.trk_ov_algo[4] = 21u; /* locked MOOG BASS */
        st.trk[4] = seq_live_pat(0)->trk[4].strip;
        st.trk[4].src[0] = 77u; /* user-tweaked bass knob */
        memcpy(&blob, h1_state(0), sizeof blob);
        blob.version = 28u;

        h1_init(44100);
        CHECK(h1_state_load(&blob, (uint32_t)sizeof blob) == 0 && st.version == 29u,
              "S1: v28 -> v29 state load succeeds");
        t4 = &seq_live_pat(0)->trk[3];
        t5 = &seq_live_pat(0)->trk[4];
        CHECK(t4->inst == MACH_HATS && t4->algo == 9u &&
              *h1_src_at((TrackStrip *)&t4->strip, MACH_HATS, 9, 0) == 50u &&
              *h1_src_at((TrackStrip *)&t4->strip, MACH_HATS, 9, 1) == 68u &&
              *h1_src_at((TrackStrip *)&t4->strip, MACH_HATS, 9, 2) == 60u &&
              *h1_src_at((TrackStrip *)&t4->strip, MACH_HATS, 9, 3) == 30u,
              "S1: v28->v29 refreshes DIGI OPEN to 50/68/60/30");
        CHECK(t5->inst == MACH_BASS && t5->algo == 21u && t5->strip.src[0] == 77u &&
              st.octave == -1 && opt[OPT_MAXVOL] == 4u && opt[OPT_LEDS] == 2u &&
              st.glo[0] == 136u && st.midi_cfg[2] == MIDI_CFG_PACK(9u, MIDI_TRK_BOTH),
              "S1: v28->v29 preserves basses, st.octave, opt, glo, MIDI");
    }

    /* 3. 606 switch-in 0.000000 click */
    {
        int32_t b[2 * CTRL];
        float max_click = 0.0f;
        int blk, i, a;
        h1_init(44100);
        rvb_type = 0u;
        for (a = 4; a <= 5; a++) { /* 606 CLOSED (4) & 606 OPEN (5) */
            SeqPat *ep = seq_edit_pat(0);
            seq_track_set_inst(ep, 2u, MACH_HATS, (uint8_t)a);
            seq_commit_pat(0);
            for (blk = 0; blk < 30; blk++) {
                h1_render(b, CTRL);
                for (i = 0; i < 2 * CTRL; i++) {
                    float v = fabsf((float)b[i] * (1.0f / 8388608.0f));
                    if (v > max_click) max_click = v;
                }
            }
        }
        CHECK(max_click == 0.0f, "S1: 606 CLOSED/OPEN switch-in produces 0.000000 click (got %.8f)", (double)max_click);
    }

    /* 4. 606 OPEN DIRT & DRIVE monotonic response */
    {
        enum { DN = 8192 };
        static float w0[DN], w50[DN], w100[DN];
        double l2_50 = 0.0, l2_100 = 0.0, r0, r50, r100, dr50 = 0.0, dr100 = 0.0;
        int pass, blk, i;
        for (pass = 0; pass < 3; pass++) {
            float *dst = pass == 0 ? w0 : pass == 1 ? w50 : w100;
            int32_t b[2 * CTRL];
            setup_dry_drum_trk(MACH_HATS, 5, 50, 68, pass * 50, 0);
            h1_key(0, 1);
            for (blk = 0; blk < DN / CTRL; blk++) {
                if (blk == 6) h1_key(0, 0);
                h1_render(b, CTRL);
                for (i = 0; i < CTRL; i++) dst[blk * CTRL + i] = (float)b[2 * i] * (1.0f / 8388608.0f);
            }
        }
        for (i = 0; i < DN; i++) {
            double a = (double)w50[i] - (double)w0[i];
            double c = (double)w100[i] - (double)w0[i];
            l2_50 += a * a; l2_100 += c * c;
        }
        l2_50 = sqrt(l2_50 / (double)DN);
        l2_100 = sqrt(l2_100 / (double)DN);
        CHECK(l2_50 > 0.0005 && l2_100 > l2_50,
              "S1: 606 OPEN DIRT (0/50/100) responds monotonically (L2_50=%.5f L2_100=%.5f)", l2_50, l2_100);

        for (pass = 0; pass < 3; pass++) {
            float *dst = pass == 0 ? w0 : pass == 1 ? w50 : w100;
            int32_t b[2 * CTRL];
            setup_dry_drum_trk(MACH_HATS, 5, 50, 68, 51, pass * 50);
            h1_key(0, 1);
            for (blk = 0; blk < DN / CTRL; blk++) {
                if (blk == 6) h1_key(0, 0);
                h1_render(b, CTRL);
                for (i = 0; i < CTRL; i++) dst[blk * CTRL + i] = (float)b[2 * i] * (1.0f / 8388608.0f);
            }
        }
        r0 = r50 = r100 = 0.0;
        for (i = 0; i < DN; i++) {
            double a = (double)w50[i] - (double)w0[i];
            double c = (double)w100[i] - (double)w0[i];
            r0 += (double)w0[i] * (double)w0[i];
            r50 += (double)w50[i] * (double)w50[i];
            r100 += (double)w100[i] * (double)w100[i];
            dr50 += a * a; dr100 += c * c;
        }
        r0 = sqrt(r0 / (double)DN); r50 = sqrt(r50 / (double)DN); r100 = sqrt(r100 / (double)DN);
        dr50 = sqrt(dr50 / (double)DN); dr100 = sqrt(dr100 / (double)DN);
        CHECK((r0 < r50 && r50 < r100) || (dr50 > 0.0005 && dr100 > dr50),
              "S1: 606 OPEN DRIVE (0/50/100) responds monotonically (rms=%.5f/%.5f/%.5f L2=%.5f/%.5f)",
              r0, r50, r100, dr50, dr100);
    }

    /* 5. 808 OPEN, DIGI OPEN, SHELL (40/100/0/0), DIGI CONGA long-DECAY single + 12 Hz rapid-hit 0 clip */
    {
        float spk, rpk;
        int sc, rc;
        render_drum_single_and_12hz(MACH_HATS, 3, 50, 100, 100,  0, &spk, &sc, &rpk, &rc, 0);
        CHECK(spk > 0.08f && sc == 0 && rc == 0,
              "S1: 808 OPEN long-DECAY single + 12 Hz rapid 0 clips (spk=%.4f rpk=%.4f sc=%d rc=%d)", (double)spk, (double)rpk, sc, rc);

        render_drum_single_and_12hz(MACH_HATS, 9, 50, 100,  60, 30, &spk, &sc, &rpk, &rc, 0);
        CHECK(spk > 0.08f && sc == 0 && rc == 0,
              "S1: DIGI OPEN long-DECAY single + 12 Hz rapid 0 clips (spk=%.4f rpk=%.4f sc=%d rc=%d)", (double)spk, (double)rpk, sc, rc);

        render_drum_single_and_12hz(MACH_TOM,  6, 40, 100,   0,  0, &spk, &sc, &rpk, &rc, 0);
        CHECK(spk > 0.08f && sc == 0 && rc == 0,
              "S1: SHELL (40/100/0/0) single + 12 Hz rapid 0 clips (spk=%.4f rpk=%.4f sc=%d rc=%d)", (double)spk, (double)rpk, sc, rc);

        render_drum_single_and_12hz(MACH_PERC, 1, 50, 100,  50, 50, &spk, &sc, &rpk, &rc, 0);
        CHECK(spk > 0.08f && sc == 0 && rc == 0,
              "S1: DIGI CONGA long-DECAY single + 12 Hz rapid 0 clips (spk=%.4f rpk=%.4f sc=%d rc=%d)", (double)spk, (double)rpk, sc, rc);
    }
}

/* ---- S2: JUNO Live Takeover & VOLUME Taper ---- */
static void test_s2_juno_takeover_and_taper(void)
{
    /* 1. h1_taper exact checkpoints */
    CHECK(h1_taper(0.0f) == 0.0f &&
          fabsf(h1_taper(0.25f) - 0.175f) < 1e-5f &&
          fabsf(h1_taper(0.50f) - 0.400f) < 1e-5f &&
          fabsf(h1_taper(1.00f) - 1.000f) < 1e-5f,
          "S2: h1_taper(0/0.25/0.5/1.0) == 0.0 / 0.175 / 0.40 / 1.0 (got %.4f/%.4f/%.4f/%.4f)",
          (double)h1_taper(0.0f), (double)h1_taper(0.25f), (double)h1_taper(0.50f), (double)h1_taper(1.0f));

    /* 2. JUNO live takeover over simultaneous/ringing SEQ notes + resume + polyphonic sharing > 120 ms */
    {
        SeqPat *ep;
        int i, blk, seq_after_live = 0, live_found = 0, seq_resumed = 0, poly_both = 0, slot_collisions = 0;
        int32_t b[2 * CTRL];

        h1_init(44100);
        g_ms = 100;
        step_ms(32);

        /* Clear all tracks, put a repeating 16th-note sequence on T8 JUNO (SYNTH PAD algo 0) */
        ep = seq_edit_pat(0);
        for (i = 0; i < SQ_NTRK; i++) {
            int s;
            for (s = 0; s < SQ_NSTEP; s++) seq_step_clear(ep, (uint8_t)i, (uint8_t)s);
        }
        seq_track_set_inst(ep, 7u, MACH_JUNO, 0u);
        for (i = 0; i < 16; i += 2) {
            SeqStep *stp = seq_step_get_mut(ep, 7u, (uint8_t)i);
            stp->flags = SQF_NOTE;
            stp->notes[0] = (uint8_t)(48 + 1);
            stp->vel = 110u;
            stp->len = 6u;
        }
        seq_commit_pat(0);
        tap_key(BK[7]); /* Select T8 JUNO on HOME */
        seq_play(1);

        /* 2a. Already-sounding SEQ note (>25 ms, different pitch) + 1..2 live keys:
         * MUST share Juno's 4 voices polyphonically (0 V_SEQ voices stolen when free voices exist!) */
        for (blk = 0; blk < 140; blk++) h1_render(b, CTRL);
        h1_key(WKEY[4], 1);
        for (blk = 0; blk < 80; blk++) {
            int j, has_live = 0, has_seq = 0, j_act = 0;
            uint32_t idx_mask = 0u;
            h1_render(b, CTRL);
            for (j = 0; j < NVOICE; j++) {
                const Voice *v = &voices[j];
                if (!v->stage || PART_INST(v->part) != MACH_JUNO) continue;
                if (v->gate && v->stage != 4) j_act++;
                if (v->seq && v->gate) has_seq = 1;
                if (!v->seq && v->gate) { has_live = 1; live_found++; }
                if (idx_mask & (1u << v->idx)) slot_collisions++;
                idx_mask |= (1u << v->idx);
            }
            if (j_act > 4) slot_collisions++;
            if (has_live && has_seq) poly_both++;
        }
        CHECK(live_found > 0 && poly_both > 0 && slot_collisions == 0,
              "S2: JUNO 1 live key shares polyphonically with ringing SEQ w/ 0 collisions (live=%d poly=%d col=%d)",
              live_found, poly_both, slot_collisions);
        h1_key(WKEY[4], 0);
        for (blk = 0; blk < 60; blk++) h1_render(b, CTRL);

        /* 2b. Exact-same-pitch collision (live key hits same MIDI 48 as active SEQ step):
         * MUST cleanly take over the same-pitch SEQ voice with 0 slot collisions (C8 pure 4-voice sharing)! */
        seq_play(0);
        for (blk = 0; blk < 20; blk++) h1_render(b, CTRL);
        seq_play(1);
        for (blk = 0; blk < 12; blk++) h1_render(b, CTRL); /* ~8.7 ms after step 0 (MIDI 48) fired */
        eng_post_note(1, 48, 110, 0); /* Same pitch MIDI 48 */
        for (blk = 0; blk < 24; blk++) {
            int j;
            h1_render(b, CTRL);
            if (blk >= 12) {
                int j_act = 0;
                uint32_t idx_mask = 0u;
                for (j = 0; j < NVOICE; j++) {
                    const Voice *v = &voices[j];
                    if (!v->stage || PART_INST(v->part) != MACH_JUNO) continue;
                    if (v->gate && v->stage != 4) j_act++;
                    if (v->seq && v->gate) seq_after_live++;
                    if (idx_mask & (1u << v->idx)) slot_collisions++;
                    idx_mask |= (1u << v->idx);
                }
                if (j_act > 4) slot_collisions++;
            }
        }
        CHECK(seq_after_live == 0 && slot_collisions == 0,
              "S2: JUNO exact-same-pitch live strike takes over colliding SEQ note w/ 0 collisions (seq_held=%d col=%d)",
              seq_after_live, slot_collisions);

        /* Release live key and verify SEQ cleanly resumes firing T8 notes */
        eng_post_note(0, 48, 0, 0);
        for (blk = 0; blk < 420; blk++) {
            int j;
            h1_render(b, CTRL);
            for (j = 0; j < NVOICE; j++) {
                const Voice *v = &voices[j];
                if (v->stage && PART_INST(v->part) == MACH_JUNO && v->seq && v->gate) seq_resumed++;
            }
        }
        seq_play(0);
        CHECK(seq_resumed > 0, "S2: JUNO SEQ cleanly resumes after live release (seq_blks=%d)", seq_resumed);
    }
}

/* ---- S3: UI Fixes (TRACKS T5 diamond, 0 NO MOT, SONGS SLOT 2 3s hold + round-trip) ---- */
static void test_s3_ui_fixes(void)
{
    /* 1. TRACKS T5 lock diamond strictly under T5 (0 px under T7 FM-4BOB) — hardware steps 7a-7c */
    {
        static uint8_t fb_clean_t5[H1_W * H1_H], fb_t5[H1_W * H1_H];
        static uint8_t fb_clean_t7[H1_W * H1_H], fb_t7[H1_W * H1_H];
        SeqPat *ep;
        uint8_t lv = 0u;
        int x, y, it, t5_px = 0, t5_under_t7 = 0, t7_px = 0, overlap = 0;
        int t5_minx = 999, t5_maxx = -1, t7_minx = 999, t7_maxx = -1;

        h1_init(44100);
        g_ms = 100;
        step_ms(48);
        /* Clear all locks on Pattern A */
        ep = seq_edit_pat(0);
        for (x = 0; x < SQ_NTRK; x++) seq_track_clear_locks(ep, (uint8_t)x);
        seq_commit_pat(0);

        /* Hardware steps 7a-7c: SEQ -> T5 (BK5) -> Hold W1 + SEL into TRACKS -> K3 VERB = 60 */
        tap_btn(H1_BTN_SEQ);
        tap_key(BK[4]);      /* T5 */
        h1_key(WKEY[0], 1);  /* Hold W1 (S01) */
        step_ms(32);
        tap_btn(H1_BTN_SEL); /* Hold W1 + SEL -> UISQ_TRACKS with hold_step = 0 */
        CHECK(ui_seq_mode() == UISQ_TRACKS, "S3: Hold W1 + SEL enters UISQ_TRACKS");
        step_ms(2200);
        memcpy(fb_clean_t5, h1_framebuffer(), sizeof fb_clean_t5);

        for (it = 0; it < 120; it++) {
            int has = seq_lock_get(seq_live_pat(0), 4u, 0u, SQLP_SEND_RV, &lv);
            if (has && lv == 60u) break;
            h1_encoder(H1_ENC_K3, (!has || lv < 60u) ? 1 : -1);
            step_ms(256);
        }
        CHECK(seq_lock_get(seq_live_pat(0), 4u, 0u, SQLP_SEND_RV, &lv) && lv == 60u,
              "S3: Hold W1 + K3 VERB locks T5 S01 to 60 (got %u)", lv);
        step_ms(2200);
        memcpy(fb_t5, h1_framebuffer(), sizeof fb_t5);
        h1_key(WKEY[0], 0);
        step_ms(32);

        /* Repeat on T7 (FM-4BOB) from clean init to confirm disjoint diamond geometry */
        h1_init(44100);
        g_ms = 100;
        step_ms(48);
        ep = seq_edit_pat(0);
        for (x = 0; x < SQ_NTRK; x++) seq_track_clear_locks(ep, (uint8_t)x);
        seq_commit_pat(0);
        tap_btn(H1_BTN_SEQ);
        tap_key(BK[6]);      /* T7 (FM-4BOB) */
        h1_key(WKEY[0], 1);  /* Hold W1 */
        step_ms(32);
        tap_btn(H1_BTN_SEL); /* Hold W1 + SEL -> UISQ_TRACKS on T7 */
        step_ms(2200);
        memcpy(fb_clean_t7, h1_framebuffer(), sizeof fb_clean_t7);

        for (it = 0; it < 120; it++) {
            int has = seq_lock_get(seq_live_pat(0), 6u, 0u, SQLP_SEND_RV, &lv);
            if (has && lv == 60u) break;
            h1_encoder(H1_ENC_K3, (!has || lv < 60u) ? 1 : -1);
            step_ms(256);
        }
        step_ms(2200);
        memcpy(fb_t7, h1_framebuffer(), sizeof fb_t7);
        h1_key(WKEY[0], 0);
        step_ms(32);

        for (y = 45; y < 181; y++) {
            for (x = 0; x < H1_W; x++) {
                int d5 = fb_t5[y * H1_W + x] != fb_clean_t5[y * H1_W + x];
                int d7 = fb_t7[y * H1_W + x] != fb_clean_t7[y * H1_W + x];
                if (d5) {
                    t5_px++;
                    if (x < t5_minx) t5_minx = x;
                    if (x > t5_maxx) t5_maxx = x;
                    if (x >= 121 && x <= 175) t5_under_t7++;
                }
                if (d7) {
                    t7_px++;
                    if (x < t7_minx) t7_minx = x;
                    if (x > t7_maxx) t7_maxx = x;
                }
                if (d5 && d7) overlap++;
            }
        }
        CHECK(t5_px > 0 && t5_under_t7 == 0 && t7_px > 0 && overlap == 0 &&
              t5_minx >= 5 && t5_maxx <= 59 && t7_minx >= 121 && t7_maxx <= 175,
              "S3: TRACKS T5 lock diamond strictly under T5 with 0 px under T7 FM-4BOB (t5=%d [%d..%d] under_t7=%d t7=%d [%d..%d] ov=%d)",
              t5_px, t5_minx, t5_maxx, t5_under_t7, t7_px, t7_minx, t7_maxx, overlap);
    }

    /* 2. Zero 'o NO MOT' header pixels + 2.05 s motion toasts */
    {
        const uint8_t *fb;
        int nomot_px = 0, x, y;
        h1_init(44100);
        g_ms = 100;
        step_ms(48);
        tap_btn(H1_BTN_SEQ);
        tap_btn(H1_BTN_PLAY);
        tap_btn(H1_BTN_REC);
        step_ms(1400);
        h1_button(H1_BTN_REC, 1); step_ms(24);
        h1_button(H1_BTN_EDIT, 1); step_ms(24);
        h1_button(H1_BTN_EDIT, 0);
        h1_button(H1_BTN_REC, 0);
        step_ms(16);
        CHECK(strcmp(h1_toast_now(), "MOTION REC OFF") == 0, "S3: Hold REC+EDIT -> MOTION REC OFF");
        step_ms(1800);
        CHECK(strcmp(h1_toast_now(), "MOTION REC OFF") == 0, "S3: MOTION REC OFF persists past 1.8 s");
        step_ms(350);
        CHECK(h1_toast_now()[0] == '\0', "S3: MOTION REC OFF clears after ~2.05 s");
        fb = h1_framebuffer();
        for (x = 104; x <= 126; x++)
            for (y = 4; y <= 20; y++)
                if (fb[y * H1_W + x] > 16u) nomot_px++;
        CHECK(nomot_px == 0, "S3: 0 'o NO MOT' pixels in header (got %d)", nomot_px);
        seq_play(0);
    }

    /* 3. SONGS SLOT 2 3s hold live progress bar + auto-fire via h1_song_poll + held release keeps SONG SAVED + wipe & reload */
    {
        SeqPat *ep;
        int bar_0 = 0, bar_500 = 0, bar_2000 = 0, x, y;
        const uint8_t *fb;

        h1_init(44100);
        mock_song_clear();
        h1_song_io(mock_song_rd, mock_song_wr, mock_song_io_buf);
        g_ms = 100;
        step_ms(48);

        /* Put distinctive steps on Pattern A */
        ep = seq_edit_pat(0);
        for (x = 0; x < SQ_NTRK; x++)
            for (y = 0; y < SQ_NSTEP; y++)
                seq_step_clear(ep, (uint8_t)x, (uint8_t)y);
        {
            SeqStep *s0 = seq_step_get_mut(ep, 0u, 3u);
            SeqStep *s1 = seq_step_get_mut(ep, 4u, 7u);
            s0->flags = SQF_NOTE; s0->notes[0] = 61u; s0->vel = 127u; s0->len = 4u;
            s1->flags = SQF_NOTE; s1->notes[0] = 46u; s1->vel = 111u; s1->len = 6u;
        }
        seq_commit_pat(0);

        tap_btn(H1_BTN_SAVE); /* Open SONGS */
        CHECK(ui_seq_mode() == UISQ_SONG, "S3: SAVE opens UISQ_SONG");
        tap_key(WKEY[1]);     /* Select SLOT 2 (short tap < 1s) */
        step_ms(32);

        fb = h1_framebuffer();
        for (y = 158; y < 168; y++)
            for (x = 18; x < 222; x++)
                if (fb[y * H1_W + x] > 128u) bar_0++;

        h1_button(H1_BTN_SAVE, 1);
        step_ms(512);
        fb = h1_framebuffer();
        for (y = 158; y < 168; y++)
            for (x = 18; x < 222; x++)
                if (fb[y * H1_W + x] > 128u) bar_500++;

        step_ms(1504); /* total ~2016 ms */
        fb = h1_framebuffer();
        for (y = 158; y < 168; y++)
            for (x = 18; x < 222; x++)
                if (fb[y * H1_W + x] > 128u) bar_2000++;

        CHECK(bar_0 == 0 && bar_500 > 100 && bar_2000 > bar_500 * 2,
              "S3: SONGS SLOT 2 3s hold shows growing live progress bar (0=%d 500ms=%d 2000ms=%d)",
              bar_0, bar_500, bar_2000);

        /* Hold past 3000 ms -> auto-fire save while STILL holding SAVE */
        step_ms(1120); /* total ~3136 ms */
        for (x = 0; x < 40 && strcmp(h1_toast_now(), "SONG SAVED") != 0; x++) {
            step_ms(16);
            h1_song_poll(1);
        }
        CHECK(strcmp(h1_toast_now(), "SONG SAVED") == 0,
              "S3: SONGS 3s hold auto-fires via h1_song_poll -> SONG SAVED (got '%s')", h1_toast_now());

        /* Release SAVE after auto-fire: MUST keep "SONG SAVED" (never clobber with HOLD SAVE 3S!) */
        h1_button(H1_BTN_SAVE, 0);
        step_ms(64);
        CHECK(strcmp(h1_toast_now(), "SONG SAVED") == 0,
              "S3: releasing SAVE after auto-fire keeps SONG SAVED (got '%s')", h1_toast_now());

        /* Wipe Pattern A completely, then reload SLOT 2 via 1s hold on W2 */
        ep = seq_edit_pat(0);
        for (x = 0; x < SQ_NTRK; x++)
            for (y = 0; y < SQ_NSTEP; y++)
                seq_step_clear(ep, (uint8_t)x, (uint8_t)y);
        seq_commit_pat(0);
        CHECK(seq_live_pat(0)->step_used == 0u, "S3: Pattern A wiped before reload");

        /* Hold W2 >= 1000 ms (if dirty guard triggers UNSAVED - HOLD AGAIN, release & hold once more) */
        h1_key(WKEY[1], 1);
        step_ms(1100);
        h1_key(WKEY[1], 0);
        step_ms(48);
        if (strcmp(h1_toast_now(), "UNSAVED - HOLD AGAIN") == 0) {
            h1_key(WKEY[1], 1);
            step_ms(1100);
            h1_key(WKEY[1], 0);
            step_ms(48);
        }
        CHECK(strcmp(h1_toast_now(), "LOADED SONG 2") == 0,
              "S3: SLOT 2 reloads cleanly (toast='%s')", h1_toast_now());
        {
            const SeqPat *lp = seq_live_pat(0);
            const SeqStep *r0 = seq_step_get(lp, 0u, 3u);
            const SeqStep *r1 = seq_step_get(lp, 4u, 7u);
            CHECK(r0 && r0->notes[0] == 61u && r1 && r1->notes[0] == 46u && r1->vel == 111u && r1->len == 6u,
                  "S3: SLOT 2 reload restores exact saved steps on T1 & T5");
        }
    }
}

/* ---- S4: Build C6 Persistent User Presets (16 Slots in USER 1 / USER 2) ---- */
typedef struct SavedPatchSpec {
    const char *label;
    uint8_t trk;        /* track to tweak & save from, and reload onto */
    uint8_t bank_bk;    /* BK[9] = USER 1, BK[10] = USER 2 */
    uint8_t slot_wi;    /* 0..7 -> W1..W8 */
    uint8_t u_idx;      /* 0..15 */
    uint8_t inst;
    uint8_t algo;
    uint8_t src[4];
    uint8_t flt[4];
    uint8_t amp[4];
    uint8_t lfo[4];
    uint8_t lfo_mode;
    uint8_t rev_send;
    uint8_t del_send;
    uint8_t level;
    int8_t  pan;
    uint8_t vmode;
    uint8_t chorus_bit;
} SavedPatchSpec;

static void apply_spec_to_track(const SavedPatchSpec *sp)
{
    SeqPat *ep = seq_edit_pat(0);
    SeqTrack *tr = &ep->trk[sp->trk];
    SeqChain *cw = seq_chain_work();
    int k;
    seq_track_set_inst(ep, sp->trk, sp->inst, sp->algo);
    for (k = 0; k < 4; k++) {
        tr->strip.src[k] = sp->src[k];
        tr->strip.flt[k] = sp->flt[k];
        tr->strip.amp[k] = sp->amp[k];
        tr->strip.lfo[k] = sp->lfo[k];
    }
    tr->strip.lfo_mode = sp->lfo_mode;
    tr->rev_send = sp->rev_send;
    tr->del_send = sp->del_send;
    tr->level = sp->level;
    tr->pan = sp->pan;
    tr->vmode = sp->vmode;
    seq_commit_pat(0);
    cw->rumble = 0u; cw->sc[0] = 0u; cw->fx_flags = 0u;
    cw->chorus_mode = 1u; cw->chorus_amt = 65u;
    if (sp->chorus_bit) cw->chorus_mask |= (uint8_t)(1u << sp->trk);
    else                cw->chorus_mask &= (uint8_t)~(1u << sp->trk);
    seq_chain_commit();
}

static void render_track_signature(uint8_t trk, uint8_t note, int32_t *out, int nframes)
{
    int pos = 0;
    const SeqTrack *tr = &seq_live_pat(0)->trk[trk];
    uint8_t part = PART(tr->inst, tr->algo);
    while (pos < nframes) {
        if (pos == 0) eng_post_sq(1, (int)part, (int)trk, (int)note, 110);
        if (pos == 1024) eng_post_sq(0, (int)part, (int)trk, (int)note, 0);
        h1_render(out + 2 * pos, CTRL);
        pos += CTRL;
    }
}

static void fork_render_sig(const SavedPatchSpec *sp, const SeqTrack *loaded_tr,
                            uint8_t loaded_cmask, int32_t *out, int nframes)
{
    int pfd[2];
    pid_t pid;
    uint8_t note = sp->inst == MACH_BASS ? 36u : 60u;
    if (pipe(pfd) != 0) {
        h1_init(44100);
        rvb_type = 0u;
        if (!loaded_tr) {
            apply_spec_to_track(sp);
        } else {
            SeqPat *ep = seq_edit_pat(0);
            SeqChain *cw = seq_chain_work();
            ep->trk[sp->trk] = *loaded_tr;
            seq_commit_pat(0);
            cw->rumble = 0u; cw->sc[0] = 0u; cw->fx_flags = 0u;
            cw->chorus_mode = 1u; cw->chorus_amt = 65u;
            cw->chorus_mask = loaded_cmask;
            seq_chain_commit();
        }
        render_track_signature(sp->trk, note, out, nframes);
        return;
    }
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        size_t left = (size_t)(2 * nframes) * sizeof(int32_t);
        const uint8_t *p = (const uint8_t *)out;
        close(pfd[0]);
        h1_init(44100);
        rvb_type = 0u;
        if (!loaded_tr) {
            apply_spec_to_track(sp);
        } else {
            SeqPat *ep = seq_edit_pat(0);
            SeqChain *cw = seq_chain_work();
            ep->trk[sp->trk] = *loaded_tr;
            seq_commit_pat(0);
            cw->rumble = 0u; cw->sc[0] = 0u; cw->fx_flags = 0u;
            cw->chorus_mode = 1u; cw->chorus_amt = 65u;
            cw->chorus_mask = loaded_cmask;
            seq_chain_commit();
        }
        render_track_signature(sp->trk, note, out, nframes);
        while (left > 0) {
            ssize_t w = write(pfd[1], p, left);
            if (w <= 0) break;
            p += (size_t)w; left -= (size_t)w;
        }
        close(pfd[1]);
        _exit(0);
    }
    close(pfd[1]);
    {
        size_t left = (size_t)(2 * nframes) * sizeof(int32_t);
        uint8_t *p = (uint8_t *)out;
        while (left > 0) {
            ssize_t r = read(pfd[0], p, left);
            if (r <= 0) break;
            p += (size_t)r; left -= (size_t)r;
        }
    }
    close(pfd[0]);
    waitpid(pid, NULL, 0);
}

static void test_s4_persistent_user_presets(void)
{
    static const SavedPatchSpec SPECS[6] = {
        { "JUNO",      7, 9,  0, 0, MACH_JUNO,  11, {62, 44, 71, 50}, {64, 33, 62, 0u}, {12, 58, 40, 22}, {1, 35, 64, 0}, LFO_TRIG, 18, 24, 86, -15, VMODE_POLY,   0 },
        { "303",       4, 9,  1, 1, MACH_BASS,   0, {55, 78, 81, 38}, {48, 72, 74, 1u}, { 4, 42, 18, 65}, {2, 22, 58, 0}, LFO_FREE, 12, 31, 92,  10, VMODE_MONO, 1 },
        { "MOOG BASS", 4, 9,  2, 2, MACH_BASS,  21, {61, 45, 70, 33}, {52, 28, 66, 1u}, { 8, 64, 29, 44}, {0, 19, 55, 1}, LFO_ONE,   5, 15, 88,  -8, VMODE_MONO,   0 },
        { "STAB",      5, 9,  3, 3, MACH_STAB,   1, {40, 63, 52, 77}, {71, 41, 59, 2u}, { 6, 48, 35, 30}, {3, 47, 68, 2}, LFO_TRIG, 32, 40, 82,  22, VMODE_CHORD1, 1 },
        { "FM-4BOB",   6, 10, 0, 8, MACH_FM,     2, {73, 29, 66, 41}, {80, 19, 54, 0u}, {14, 72, 46, 18}, {4, 60, 61, 0}, LFO_FREE, 25, 19, 79, -24, VMODE_POLY,   1 },
        { "SYNTH",     5, 10, 1, 9, MACH_SYNTH,  3, {34, 82, 49, 58}, {69, 37, 63, 0u}, {16, 61, 52, 27}, {5, 41, 70, 3}, LFO_TRIG, 28, 36, 84,  18, VMODE_POLY,   0 },
    };
    enum { SIG_N = 2048 };
    static uint8_t saved_blob[1024];
    uint32_t up_sz = 0u;
    int i, k;

    /* 1. Save all 6 tweaked patches into USER 1 (U01..U04) & USER 2 (U09..U10) via BK9 + BK10/BK11 + 1s W1..W8 hold */
    h1_init(44100);
    g_ms = 100;
    step_ms(48);
    CHECK(h1_upresets_dirty() == 0, "S4: fresh boot has h1_upresets_dirty() == 0");

    for (i = 0; i < 6; i++) {
        const SavedPatchSpec *sp = &SPECS[i];
        char exp_toast[16];
        apply_spec_to_track(sp);
        tap_key(BK[sp->trk]); /* Select target track */
        tap_key(BK[8]);       /* BK9 opens UISQ_POOL */
        CHECK(ui_seq_mode() == UISQ_POOL, "S4[%s]: BK9 opens UISQ_POOL", sp->label);

        /* BK10 jumps to USER 1, BK11 jumps to USER 2 */
        tap_key(BK[sp->bank_bk]);
        CHECK(strcmp(h1_toast_now(), sp->bank_bk == 9 ? "USER 1" : "USER 2") == 0,
              "S4[%s]: BK%d jumps to %s (toast='%s')",
              sp->label, sp->bank_bk + 1, sp->bank_bk == 9 ? "USER 1" : "USER 2", h1_toast_now());

        /* Hold W1..W8 for >= 1000 ms to save! */
        h1_key(WKEY[sp->slot_wi], 1);
        step_ms(400);
        /* Still holding (<1000ms): must NOT have saved yet */
        CHECK(upresets.slot[sp->u_idx].valid == 0u,
              "S4[%s]: slot U%02u not saved before 1.0s hold completes", sp->label, sp->u_idx + 1u);
        step_ms(660); /* >= 1060 ms -> auto-fire in ui_seq_tick! */
        snprintf(exp_toast, sizeof exp_toast, "SAVED U%02u", sp->u_idx + 1u);
        CHECK(upresets.slot[sp->u_idx].valid == 1u && strcmp(h1_toast_now(), exp_toast) == 0,
              "S4[%s]: 1s hold auto-saves %s (valid=%u toast='%s')",
              sp->label, exp_toast, upresets.slot[sp->u_idx].valid, h1_toast_now());

        /* Release W1..W8: MUST NOT trigger load, MUST preserve SAVED Uxx toast for 2.05 s! */
        h1_key(WKEY[sp->slot_wi], 0);
        step_ms(64);
        CHECK(strcmp(h1_toast_now(), exp_toast) == 0,
              "S4[%s]: release keeps %s toast (got '%s')", sp->label, exp_toast, h1_toast_now());
        if (i == 0) {
            step_ms(1750); /* ~1.81 s: still visible! */
            CHECK(strcmp(h1_toast_now(), exp_toast) == 0,
                  "S4[%s]: %s toast persists past 1.8 s (2.05s duration)", sp->label, exp_toast);
        }
        tap_key(BK[8]); /* Close POOL */
    }
    CHECK(h1_upresets_dirty() == 1, "S4: saving user presets sets h1_upresets_dirty() == 1");

    /* 3. Test empty user slot short-tap safety + OCT-/+ 10-bank scroll + K1 empty slot safety */
    {
        const SeqTrack before = seq_live_pat(0)->trk[5];
        tap_key(BK[5]); /* T6 */
        tap_key(BK[8]); /* POOL */
        tap_key(BK[9]); /* USER 1 */
        tap_key(WKEY[7]); /* Short-tap empty U08 */
        CHECK(strcmp(h1_toast_now(), "HOLD 1S TO SAVE") == 0 &&
              seq_live_pat(0)->trk[5].inst == before.inst &&
              seq_live_pat(0)->trk[5].algo == before.algo,
              "S4: short-tap empty U08 shows HOLD 1S TO SAVE without wiping active track (toast='%s')",
              h1_toast_now());
        /* OCT+ from USER 1 (bank 8) -> USER 2 (bank 9) -> wraps to KICKS (bank 0) */
        tap_btn(H1_BTN_OCTUP);
        CHECK(h1_control(H1_ENC_K2, 0, 0, 0, 0) == 9, "S4: OCT+ from USER 1 -> bank 10 (USER 2)");
        tap_btn(H1_BTN_OCTUP);
        CHECK(h1_control(H1_ENC_K2, 0, 0, 0, 0) == 0, "S4: OCT+ from USER 2 wraps to bank 1 (KICKS)");
        tap_btn(H1_BTN_OCTDN);
        CHECK(h1_control(H1_ENC_K2, 0, 0, 0, 0) == 9, "S4: OCT- from KICKS wraps to bank 10 (USER 2)");
        /* Scroll K1 onto empty U16: active track MUST NOT be wiped */
        tap_key(BK[9]); /* USER 1 */
        h1_encoder(H1_ENC_K1, 7); /* U01 -> U08 (empty) */
        step_ms(32);
        CHECK(seq_live_pat(0)->trk[5].inst == before.inst && seq_live_pat(0)->trk[5].algo == before.algo,
              "S4: K1 scrolling onto empty user slot preserves active track");
        tap_key(BK[8]); /* Close POOL */
    }

    /* 4. Serialize h1_upresets() blob + mark saved */
    {
        const void *p = h1_upresets(&up_sz);
        CHECK(p != 0 && up_sz > 0u && up_sz <= sizeof saved_blob,
              "S4: h1_upresets() returns compact %u B blob (<= 1024 B)", up_sz);
        memcpy(saved_blob, p, up_sz);
        h1_upresets_saved();
        CHECK(h1_upresets_dirty() == 0, "S4: h1_upresets_saved() clears dirty flag");
    }

    /* 5. Corrupt blob rejection + Cold Power Cycle + H1_VERSION bump resilience! */
    {
        static uint8_t bad_blob[1024];
        static H1State future_state;
        memcpy(bad_blob, saved_blob, up_sz);
        bad_blob[0] ^= 0xFFu; /* corrupt magic */
        CHECK(h1_upresets_load(bad_blob, up_sz) != 0, "S4: corrupt magic blob rejected");
        CHECK(h1_upresets_load(saved_blob, up_sz - 4u) != 0, "S4: wrong size blob rejected");

        /* Simulate cold power cycle + incompatible future H1_VERSION state blob */
        h1_init(44100);
        g_ms = 100;
        step_ms(32);
        CHECK(upresets.slot[0].valid == 0u && upresets.slot[8].valid == 0u,
              "S4: cold h1_init starts with empty user preset slots");
        memcpy(&future_state, h1_state(0), sizeof future_state);
        future_state.version = 99u; /* future H1_VERSION rejected by h1_state_load */
        CHECK(h1_state_load(&future_state, (uint32_t)sizeof future_state) != 0,
              "S4: incompatible H1_VERSION state fails cleanly");
        CHECK(h1_upresets_load(saved_blob, up_sz) == 0 && h1_upresets_dirty() == 0,
              "S4: h1_upresets_load succeeds independently after cold boot + H1_VERSION bump");
    }

    /* 6. Test JUNO 1-track guard when loading U01 (JUNO) onto T5 while JUNO is on T8 */
    {
        tap_key(BK[4]); /* T5 */
        tap_key(BK[8]); /* POOL */
        tap_key(BK[9]); /* USER 1 */
        tap_key(WKEY[0]); /* Short-tap U01 (JUNO) onto T5 */
        CHECK(strcmp(h1_toast_now(), "JUNO ON T8") == 0 && seq_live_pat(0)->trk[4].inst != MACH_JUNO,
              "S4: JUNO 1-track guard blocks loading U01 onto T5 while JUNO is on T8 (toast='%s')",
              h1_toast_now());
        tap_key(BK[8]); /* Close POOL */
    }

    /* 7. Load EACH of the 6 saved presets back via short-tap W1..W8 -> verify 100% params AND audio! */
    for (i = 0; i < 6; i++) {
        const SavedPatchSpec *sp = &SPECS[i];
        static int32_t got_pcm[2 * SIG_N];
        const SeqTrack *tr;
        int match = 1;

        /* Fresh cold boot + reload upresets blob -> clean zero-tail engine state! */
        h1_init(44100);
        g_ms = 100;
        rvb_type = 0u;
        {
            SeqChain *cw = seq_chain_work();
            cw->rumble = 0u; cw->sc[0] = 0u; cw->fx_flags = 0u;
            cw->chorus_mode = 1u; cw->chorus_amt = 65u;
            seq_chain_commit();
        }
        CHECK(h1_upresets_load(saved_blob, up_sz) == 0, "S4[%s]: reload upresets blob", sp->label);
        step_ms(32);

        /* Put a DIFFERENT machine/strip on target track first so we prove load overwrites everything */
        {
            SeqPat *ep = seq_edit_pat(0);
            uint8_t alt_inst = (sp->inst == MACH_JUNO) ? MACH_JUNO : MACH_SYNTH;
            seq_track_set_inst(ep, sp->trk, alt_inst, 0u);
            ep->trk[sp->trk].level = 50u;
            ep->trk[sp->trk].pan = 0;
            ep->trk[sp->trk].rev_send = 0u;
            ep->trk[sp->trk].del_send = 0u;
            seq_commit_pat(0);
        }

        /* Select track -> BK9 POOL -> BK10/BK11 USER 1/2 -> Short-tap W1..W8 (< 1s) */
        tap_key(BK[sp->trk]);
        tap_key(BK[8]);
        tap_key(BK[sp->bank_bk]);
        tap_key(WKEY[sp->slot_wi]);
        step_ms(32);
        tap_key(BK[8]); /* Close POOL */

        tr = &seq_live_pat(0)->trk[sp->trk];
        if (tr->inst != sp->inst || tr->algo != sp->algo ||
            tr->rev_send != sp->rev_send || tr->del_send != sp->del_send ||
            tr->level != sp->level || tr->pan != sp->pan ||
            tr->vmode != sp->vmode || tr->strip.lfo_mode != sp->lfo_mode ||
            (((seq_chain_live()->chorus_mask >> sp->trk) & 1u) != sp->chorus_bit))
            match = 0;
        for (k = 0; k < 4; k++) {
            if (tr->strip.src[k] != sp->src[k] || tr->strip.flt[k] != sp->flt[k] ||
                tr->strip.amp[k] != sp->amp[k] || tr->strip.lfo[k] != sp->lfo[k])
                match = 0;
        }
        CHECK(match,
              "S4[%s]: 100%% parameter round-trip match (inst=%u/%u algo=%u/%u lvl=%u/%u pan=%d/%d rv=%u/%u ec=%u/%u)",
              sp->label, tr->inst, sp->inst, tr->algo, sp->algo,
              tr->level, sp->level, tr->pan, sp->pan, tr->rev_send, sp->rev_send, tr->del_send, sp->del_send);

        /* Compare reference vs restored track in twin fork() children with identical initial static DSP/RNG state */
        {
            static int32_t ref_pcm[2 * SIG_N];
            SeqTrack saved_tr = *tr;
            uint8_t cmask = seq_chain_live()->chorus_mask;
            int32_t pk = 0;
            int n;
            fork_render_sig(sp, NULL, 0u, ref_pcm, SIG_N);
            fork_render_sig(sp, &saved_tr, cmask, got_pcm, SIG_N);
            for (n = 0; n < 2 * SIG_N; n++) {
                int32_t v = got_pcm[n] < 0 ? -got_pcm[n] : got_pcm[n];
                if (v > pk) pk = v;
            }
            CHECK(pk > 0 && memcmp(got_pcm, ref_pcm, sizeof got_pcm) == 0,
                  "S4[%s]: rendered audio matches pre-save reference 100%% bit-for-bit (pk=%d)", sp->label, pk);
        }
    }

    /* 8. Cross-type 2-tap confirmation (loading synth U02 onto drum T1 requires 2 taps) */
    {
        h1_init(44100);
        g_ms = 100;
        h1_upresets_load(saved_blob, up_sz);
        step_ms(32);
        tap_key(BK[0]); /* T1 (KICK drum) */
        tap_key(BK[8]); /* POOL */
        tap_key(BK[9]); /* USER 1 */
        tap_key(WKEY[1]); /* 1st tap on U02 (303 synth) -> arm confirmation */
        CHECK(strcmp(h1_toast_now(), "TAP AGAIN: LOAD") == 0 && seq_live_pat(0)->trk[0].inst == MACH_KICK,
              "S4: cross-type Drum<-Synth user preset prompts TAP AGAIN: LOAD on 1st tap (toast='%s')", h1_toast_now());
        tap_key(WKEY[1]); /* 2nd tap -> loads 303 onto T1 */
        CHECK(seq_live_pat(0)->trk[0].inst == MACH_BASS && seq_live_pat(0)->trk[0].algo == 0u,
              "S4: 2nd tap completes cross-type user preset load onto T1");
        tap_key(BK[8]);
    }

    /* 9. Hold REC + Tap W1 clears U01, shows 2.05s CLEARED U01 toast, does NOT toggle REC */
    {
        int rec_before = ui_seq_rec();
        tap_key(BK[8]); /* POOL */
        tap_key(BK[9]); /* USER 1 */
        CHECK(upresets.slot[0].valid == 1u, "S4: U01 occupied before Hold REC+W1");
        h1_button(H1_BTN_REC, 1);
        step_ms(32);
        tap_key(WKEY[0]);
        h1_button(H1_BTN_REC, 0);
        step_ms(32);
        CHECK(upresets.slot[0].valid == 0u && h1_upresets_dirty() == 1 &&
              strcmp(h1_toast_now(), "CLEARED U01") == 0 && ui_seq_rec() == rec_before,
              "S4: Hold REC+W1 clears U01, sets dirty, keeps REC state, shows CLEARED U01 (valid=%u toast='%s')",
              upresets.slot[0].valid, h1_toast_now());
        step_ms(1750);
        CHECK(strcmp(h1_toast_now(), "CLEARED U01") == 0,
              "S4: CLEARED U01 toast persists past 1.8 s (2.05s duration)");
    }

    /* 10. ALL RESET (PG_RESET mode 3) wipes all 16 user presets and marks upresets_dirty == 1 */
    {
        h1_upresets_saved();
        CHECK(upresets.slot[1].valid == 1u && h1_upresets_dirty() == 0, "S4: U02 still valid before ALL RESET");
        h1_upresets_clear_all(); /* also verify UI path via PG_RESET below */
        CHECK(upresets.slot[1].valid == 0u && h1_upresets_dirty() == 1, "S4: h1_upresets_clear_all wipes slots & dirties");

        /* Verify UI ALL RESET path (GLO -> SETUP -> RESET -> K1=ALL -> hold SAVE 3s) */
        h1_upresets_load(saved_blob, up_sz);
        CHECK(upresets.slot[0].valid == 1u && upresets.slot[8].valid == 1u && h1_upresets_dirty() == 0,
              "S4: reloaded presets before UI ALL RESET");
        tap_btn(H1_BTN_HOME);
        for (k = 0; k < 8 && h1_page() != PG_RESET; k++) tap_btn(H1_BTN_GLO);
        CHECK(h1_page() == PG_RESET, "S4: reached PG_RESET (page=%d)", h1_page());
        for (k = 0; k < 3; k++) { h1_encoder(H1_ENC_K1, 1); step_ms(32); }
        h1_button(H1_BTN_SAVE, 1);
        step_ms(3200);
        h1_button(H1_BTN_SAVE, 0);
        step_ms(32);
        {
            int any_valid = 0;
            for (k = 0; k < (int)H1_UPRESET_N; k++) if (upresets.slot[k].valid) any_valid++;
            CHECK(any_valid == 0 && h1_upresets_dirty() == 1,
                  "S4: UI ALL RESET wipes all 16 user presets & marks dirty (any_valid=%d dirty=%d)",
                  any_valid, h1_upresets_dirty());
        }
    }
}

int main(void)
{
    test_s1_drums_and_hats();
    test_s2_juno_takeover_and_taper();
    test_s3_ui_fixes();
    test_s4_persistent_user_presets();
    printf("v08_c6: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
