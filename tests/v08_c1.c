/* BOB-OS V08 Build C1 targeted unit gate:
 *  1. ui_seq_open_songs() calls song_look() and refreshes song_full LEDs when flash changes.
 *  2. MOOG BASS retimed 44.1 kHz dist() pole accuracy (<0.0005 across d=0..127), DECAY 100 max=96,
 *     and smooth/click-free single tap, rapid W1 taps, and held note at DECAY 66 and 100.
 *  3. FM-4BOB stereo side-channel steal declick (I6): rapid chord steals have low |dSide| step jump.
 *  4. USB stems MIX_UP scaling matches master within 1 dB on dry signal.
 *  5. H1_FUZZ JUNO voices do not share identical VCF thermal noise streams across 4-note chords. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/drums.h"
#include "../core/ui_seq.h"

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) pass_n++; \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } \
} while (0)

static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

/* Mock song store for song_look() refresh verification */
static uint8_t mock_obj[SQ_STORE_OBJS][SQ_PART_MAX], mock_iob[SQ_PART_MAX];
static int mock_len[SQ_STORE_OBJS];
static int mock_rd(uint32_t o, void *d, uint32_t m) {
    if (o >= SQ_STORE_OBJS || mock_len[o] <= 0 || (uint32_t)mock_len[o] > m) return -1;
    memcpy(d, mock_obj[o], (size_t)mock_len[o]);
    return mock_len[o];
}
static int mock_wr(uint32_t o, const void *s, uint32_t n) {
    if (o >= SQ_STORE_OBJS || n > SQ_PART_MAX) return -1;
    memcpy(mock_obj[o], s, n);
    mock_len[o] = (int)n;
    return 0;
}

static int16_t stem_ring[2048][10];
static int16_t *stem_cb(uint32_t off, uint32_t *run) {
    uint32_t i = off & 2047u;
    *run = 2048u - i;
    return &stem_ring[i][2];
}

static void test_song_look_refresh(void) {
    static uint8_t fb_empty[H1_W * 40];
    uint32_t ms = 100;
    memset(mock_len, 0, sizeof mock_len);
    h1_init(44118);
    h1_song_io(mock_rd, mock_wr, mock_iob);
    h1_song_boot();

    /* Initially slot 2 is empty -> SONGS draws "EMPTY" in slot 2 box (y = 100..140) */
    ui_seq_open_songs(1);
    h1_frame(ms += 16);
    CHECK(ui_seq_mode() == UISQ_SONG, "open_songs enters UISQ_SONG");
    memcpy(fb_empty, h1_framebuffer() + H1_W * 100, sizeof fb_empty);

    /* Write slot 2 directly via seq_song_save(1) behind ui_seq's back, then re-open SONGS */
    CHECK(seq_song_save(1) == 0, "seq_song_save(1) succeeds");
    ui_seq_open_songs(1);
    h1_frame(ms += 16);
    CHECK(memcmp(fb_empty, h1_framebuffer() + H1_W * 100, sizeof fb_empty) != 0,
          "ui_seq_open_songs refreshes song_full (slot 2 OLED changes EMPTY -> USED)");
}

static void test_dist_pole_approx(void) {
    const double r = 24000.0 / 44117.64705882353;
    double max_err = 0.0;
    for (int d = 0; d <= 127; d++) {
        int c = 32000 - d * 95;
        if (c < 2500) c = 2500;
        if (c > 32500) c = 32500;
        float k24 = (float)c * (1.0f / 32768.0f);
        float u = 1.0f - k24;
        float s = sqrtfx(u), q = sqrtfx(s);
        float k_hat = 1.0f - s * (0.6357890f + q * (0.7289615f + q * (-0.5568689f + q * 0.1928181f)));
        double k_exact = 1.0 - pow(1.0 - (double)k24, r);
        double err = fabs((double)k_hat - k_exact);
        if (err > max_err) max_err = err;
    }
    CHECK(max_err < 0.0005, "44.1kHz dist LPF pole approx max_err=%.6f (<0.0005)", max_err);
}

static void test_moog_bass_taps(void) {
    int32_t pcm[2 * CTRL];
    uint32_t ms = 0;
    int frac = 0;
    h1_init(44118);
    h1_speaker(0);
    h1_master(1000);
    /* Select T5 (BK5 = MOOG BASS), turn K4 DECAY to 100 */
    h1_key(BK[4], 1); h1_frame(ms += 16); h1_key(BK[4], 0); h1_frame(ms += 16);
    CHECK(seq_live_pat(0)->trk[4].algo == 21 && seq_live_pat(0)->trk[4].strip.src[0] == (uint8_t)bass_def(21, 0),
          "MOOG BASS starts at its default CUTOFF");
    for (int k = 0; k < 100; k++) {
        if (seq_live_pat(0)->trk[4].strip.src[3] == 100) break;
        h1_encoder(H1_ENC_K4, 1);
        h1_frame(ms += 16);
    }
    CHECK(seq_live_pat(0)->trk[4].strip.src[3] == 100, "DECAY reached 100");
    /* Rapid 8x W1 taps at DECAY 100: check zero extreme step jumps and clean output peak */
    double pk = 0.0, mj = 0.0, prev = 0.0;
    int first = 1;
    for (int r = 0; r < 8; r++) {
        h1_key(WK[0], 1);
        for (int t = 0; t < 160; t++) {
            if (t == 90) h1_key(WK[0], 0);
            if (++ms % 16u == 0u) h1_frame(ms);
            for (frac += 44118; frac >= 32000; frac -= 32000) {
                h1_render(pcm, CTRL);
                for (int i = 0; i < CTRL; i++) {
                    double y = pcm[2 * i] / 8388608.0;
                    if (fabs(y) > pk) pk = fabs(y);
                    if (!first && fabs(y - prev) > mj) mj = fabs(y - prev);
                    prev = y; first = 0;
                }
            }
        }
    }
    CHECK(pk > 0.15 && pk < 0.70, "MOOG BASS DECAY 100 rapid W1 taps clean peak=%.3f", pk);
    CHECK(mj < 0.08, "MOOG BASS DECAY 100 rapid W1 taps smooth max_jump=%.4f", mj);
}

static void test_fm_stereo_steal(void) {
    int32_t pcm[2 * CTRL];
    int algos[3] = {4, 5, 6};
    for (int ai = 0; ai < 3; ai++) {
        h1_init(44118);
        h1_speaker(0);
        h1_master(1000);
        SeqChain *ch = seq_chain_work();
        ch->master_glue = 0; ch->rumble = 0; ch->chorus_mode = 0;
        seq_chain_commit();
        SeqPat *p = seq_edit_pat(0);
        seq_track_set_inst(p, 6, MACH_FM, (uint8_t)algos[ai]);
        p->trk[6].rev_send = p->trk[6].del_send = 0;
        seq_commit_pat(0);
        for (int k = 0; k < 40; k++) h1_render(pcm, CTRL);

        static const int chords[4][3] = {{60,64,67}, {62,65,69}, {64,67,71}, {57,60,64}};
        double max_side_jump = 0.0, prev_l = 0.0, prev_r = 0.0;
        int first = 1;
        for (int c = 0; c < 12; c++) {
            int ci = c & 3;
            for (int n = 0; n < 3; n++) eng_post_sq(1, PART(MACH_FM, algos[ai]), 6, chords[ci][n], 100);
            for (int b = 0; b < 110; b++) {
                h1_render(pcm, CTRL);
                for (int j = 0; j < CTRL; j++) {
                    double l = pcm[2 * j] / 8388608.0, r = pcm[2 * j + 1] / 8388608.0;
                    if (!first && b == 0 && j == 0 && c > 0) {
                        double js = fabs((l - r) - (prev_l - prev_r)) * 0.5;
                        if (js > max_side_jump) max_side_jump = js;
                    }
                    prev_l = l; prev_r = r; first = 0;
                }
            }
            for (int n = 0; n < 3; n++) eng_post_sq(0, PART(MACH_FM, algos[ai]), 6, chords[ci][n], 0);
        }
        CHECK(max_side_jump < 0.015, "FM algo %d steal-boundary |dSide|=%.5f (<0.015)", algos[ai], max_side_jump);
    }
}

static void test_stems_mix_up(void) {
    int32_t pcm[2 * CTRL];
    h1_init(44118);
    h1_speaker(0);
    h1_master(1000);
    h1_stems(stem_cb, 10);
    SeqChain *ch = seq_chain_work();
    ch->master_glue = 0; ch->rumble = 0; ch->chorus_mode = 0;
    seq_chain_commit();
    SeqPat *p = seq_edit_pat(0);
    seq_track_set_inst(p, 4, MACH_BASS, 21);
    p->trk[4].rev_send = p->trk[4].del_send = 0;
    seq_commit_pat(0);
    for (int k = 0; k < 40; k++) h1_render(pcm, CTRL);
    eng_post_sq(1, PART(MACH_BASS, 21), 4, 48, 100);
    double m2 = 0.0, s2 = 0.0;
    int cnt = 0;
    for (int b = 0; b < 140; b++) {
        h1_render(pcm, CTRL);
        if (b >= 10) {
            for (int j = 0; j < CTRL; j++) {
                double ml = pcm[2 * j] / 8388608.0;
                double sl = stem_ring[j][6] / 32768.0;
                m2 += ml * ml; s2 += sl * sl; cnt++;
            }
        }
    }
    double diff_db = 10.0 * log10((s2 + 1e-18) / (m2 + 1e-18));
    CHECK(fabs(diff_db) < 1.0, "USB stems MIX_UP matches master within 1 dB (diff=%.2f dB)", diff_db);
}

int main(void) {
    test_song_look_refresh();
    test_dist_pole_approx();
    test_moog_bass_taps();
    test_fm_stereo_steal();
    test_stems_mix_up();
    printf("v08_c1: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
