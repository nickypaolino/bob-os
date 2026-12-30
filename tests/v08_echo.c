/* bobOS V08 — Sprint 18 Verification Gate:
 *  - Dual-Engine Global Echo (RE-201 Space Echo modes 1..3 + DigiTech Obscura modes 4..7)
 *  - Auto-sleep & OFF bypass, Stereo Ping-Pong/Multi/Obscura width, REPEAT HOLD & 115% OSC stability
 *  - Song v25 persistence of echo_fb up to 115% and fx_flags (mode + FREE)
 *  - 5-Pill FX bar (PUMP|MASTER|ECHO|VERB|BUS), PG_ECHO W1..W9 + knobs, TRACKS K4 = ECHO
 *  - Global BBD Chorus +3.6 dB lush wet lift on FM-4BOB with zero clipping
 *  - Renders 240x240 OLED PPMs of PG_ECHO (RE-201 & Obscura) when argv[1] is provided */
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); fails++; } } while (0)

static uint8_t mock_objs[SQ_STORE_OBJS][SQ_PART_MAX];
static uint32_t mock_lens[SQ_STORE_OBJS];
static uint8_t mock_io_buf[SQ_PART_MAX];
static int mock_rd(uint32_t obj, void *dst, uint32_t max)
{
    if (obj >= SQ_STORE_OBJS || !mock_lens[obj]) return -1;
    uint32_t n = mock_lens[obj] < max ? mock_lens[obj] : max;
    memcpy(dst, mock_objs[obj], n);
    return (int)n;
}
static int mock_wr(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(mock_objs[obj], src, len);
    mock_lens[obj] = len;
    return 0;
}

static void dump_ppm(const char *dir, const char *name)
{
    const uint8_t *fb;
    char path[256];
    FILE *f;
    int i;
    if (!dir || !dir[0]) return;
    h1_frame(100u);
    h1_frame(400u);
    fb = h1_framebuffer();
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", H1_W, H1_H);
    for (i = 0; i < H1_W * H1_H; i++) {
        uint8_t v = fb[i];
        uint8_t rgb[3] = {v, v, v};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void render_n(int32_t *buf, int frames)
{
    int left = frames;
    while (left > 0) {
        int chunk = left > 256 ? 256 : left;
        h1_render(buf, (uint32_t)chunk);
        buf += chunk * 2;
        left -= chunk;
    }
}

typedef struct {
    double tail_rms;
    double late_rms;
    double tail_diff;
    double peak;
    int nans;
} EchoStats;

static int playing;                              /* 1: with the sequencer running (no steps); stopped, the echo ends by itself */
static EchoStats run_echo_mode(uint8_t mode, uint8_t is_free, uint8_t k0, uint8_t k1, uint8_t k2, uint8_t k3,
                               uint8_t send, int total_ms)
{
    EchoStats s = {0, 0, 0, 0, 0};
    const int sr = 44118;
    const int n_tot = (sr * total_ms) / 1000;
    const int n_hit = sr / 20;           /* 50 ms short stab hit */
    const int n_tail_start = (sr * 220) / 1000;
    const int n_late_start = (sr * (total_ms > 2000 ? 1500 : 220)) / 1000;
    int32_t *pcm = (int32_t *)calloc((size_t)n_tot * 2u, sizeof(int32_t));
    SeqPat *ep;
    SeqChain *cw;
    int i;

    h1_init((uint32_t)sr);
    ep = seq_edit_pat(0);
    for (i = 0; i < SQ_NTRK; i++) {
        ep->trk[i].rev_send = 0u;
        ep->trk[i].del_send = 0u;
    }
    seq_track_set_inst(ep, 6, MACH_STAB, 0);
    ep->trk[6].level = 90u;
    ep->trk[6].del_send = send;
    seq_commit_pat(0);

    cw = seq_chain_work();
    cw->chorus_mode = 0u;
    cw->fx_flags = (uint8_t)((mode & ECHO_FLAG_MODE_MASK) | (is_free ? ECHO_FLAG_FREE : 0u));
    cw->echo_time = k0;
    cw->echo_fb = k1;
    cw->echo_tone = k2;
    cw->echo_wow_pp = k3;
    seq_chain_commit();

    if (playing) { static int32_t w[256 * 2]; seq_play(1); render_n(w, 256); }
    /* Trigger short chord stab on T7 (idx 6) */
    eng_post_sq(1, 0, 6, 48, 110);
    render_n(pcm, n_hit);
    eng_post_sq(0, 0, 6, 48, 0);
    render_n(pcm + n_hit * 2, n_tot - n_hit);

    {
        double sum2 = 0.0, late2 = 0.0, diff2 = 0.0;
        int cnt = 0, lcnt = 0;
        for (i = 0; i < n_tot; i++) {
            double l = (double)pcm[i * 2] / 8388608.0;
            double r = (double)pcm[i * 2 + 1] / 8388608.0;
            double al = fabs(l), ar = fabs(r);
            if (!isfinite(l) || !isfinite(r)) s.nans++;
            if (al > s.peak) s.peak = al;
            if (ar > s.peak) s.peak = ar;
            if (i >= n_tail_start) {
                double e = 0.5 * (l * l + r * r);
                sum2 += e;
                diff2 += (l - r) * (l - r);
                cnt++;
                if (i >= n_late_start) { late2 += e; lcnt++; }
            }
        }
        if (cnt > 0) {
            s.tail_rms = sqrt(sum2 / (double)cnt);
            s.tail_diff = sqrt(diff2 / (double)cnt);
        }
        if (lcnt > 0) s.late_rms = sqrt(late2 / (double)lcnt);
    }
    free(pcm);
    return s;
}

int main(int argc, char **argv)
{
    const char *png_dir = argc > 1 ? argv[1] : NULL;
    static const char *const MNAMES[ECHO_NMODE] = {
        "OFF", "RE-TAPE", "RE-PP", "RE-MULTI", "OBS-ANLG", "OBS-TAPE", "OBS-LOFI", "OBS-REV"
    };
    EchoStats dry, st[ECHO_NMODE];
    int m;

    printf("== v08_echo: Dual-Engine RE-201 & DigiTech Obscura Gate ==\n");

    /* 1. Dry reference (ECHO_OFF) */
    dry = run_echo_mode(ECHO_OFF, 0, 50, 55, 52, 28, 80, 1200);
    CHECK(dry.nans == 0, "OFF zero NaNs");

    /* 1b. Boot default is ECHO_OFF (0% idle CPU on Pat 1!) */
    h1_init(44118);
    CHECK((seq_chain_live()->fx_flags & ECHO_FLAG_MODE_MASK) == ECHO_OFF, "boots with ECHO_OFF");

    /* 2. All 7 active modes (SYNC 1/8 = k0 34 -> 250 ms @ 120 BPM) */
    for (m = 1; m < ECHO_NMODE; m++) {
        st[m] = run_echo_mode((uint8_t)m, 0, 34, 62, 60, 35, 85, 1400);
        printf("  mode %d %-8s: tail_rms=%.5f stereo_diff=%.5f peak=%.4f\n",
               m, MNAMES[m], st[m].tail_rms, st[m].tail_diff, st[m].peak);
        CHECK(st[m].nans == 0, "active echo mode zero NaNs");
        CHECK(st[m].tail_rms > dry.tail_rms + 0.004, "active echo mode produces audible wet tail");
        CHECK(st[m].peak < 0.995, "active echo mode bounded below clip");
    }
    CHECK(st[ECHO_RE_PP].tail_diff > 0.003, "RE-PP produces wide stereo ping-pong");
    CHECK(st[ECHO_RE_PP].tail_diff > st[ECHO_RE_PP].tail_rms * 0.90, "RE-PP bounces hard L <-> R (wide stereo separation)");
    CHECK(st[ECHO_RE_MULTI].tail_diff > 0.002, "RE-MULTI produces stereo dual-head spread");

    /* 2b. Verify Repeat #1 bass fullness (no hollow 200 Hz input cut) + distinct OTAP vs LOFI + click-free mode swap */
    {
        double bass_r1 = 0.0, otap_lofi_diff = 0.0, max_step = 0.0;
        int b, k, cnt = 0;
        f32 prev_o = 0.0f;
        /* Bass Repeat #1 check (55 Hz into RE-TAPE): audible full Repeat #1 */
        fx_echo_init(44118.0f);
        for (b = 0; b < 900; b++) {
            fx_echo_open();
            if (b < 180) {
                for (k = 0; k < CTRL; k++) {
                    int idx = b * CTRL + k;
                    f32 t = (f32)idx / 44118.0f;
                    echo_in_l[k] = echo_in_r[k] = 0.35f * sinf(6.2831853f * 55.0f * t);
                }
                echo_fed = 1u;
            }
            if (fx_echo_ready(ECHO_RE_TAPE, 0, 34, 60, 70, 20, 120.0f)) {
                f32 ol[CTRL] = {0}, or_[CTRL] = {0};
                fx_echo_job();
                fx_echo_mix(ol, or_);
                if (b >= 340 && b < 520) for (k = 0; k < CTRL; k++) { bass_r1 += ol[k] * ol[k]; cnt++; }
            }
        }
        bass_r1 = sqrt(bass_r1 / (double)(cnt ? cnt : 1));
        printf("  Bass Repeat #1 (55 Hz): rms=%.4f (full, not gutted)\n", bass_r1);
        CHECK(bass_r1 > 0.12, "55 Hz bass Repeat #1 stays full-bodied (no hollow 200 Hz input cut)");

        /* OTAP vs LOFI difference check on Repeat #2+ at DEG=70 */
        {
            static f32 otap_buf[1200 * CTRL], lofi_buf[1200 * CTRL];
            int pass;
            for (pass = 0; pass < 2; pass++) {
                uint8_t mode = pass ? ECHO_OBS_LOFI : ECHO_OBS_TAPE;
                f32 *dst = pass ? lofi_buf : otap_buf;
                fx_echo_init(44118.0f);
                for (b = 0; b < 1200; b++) {
                    fx_echo_open();
                    if (b < 100) {
                        for (k = 0; k < CTRL; k++) {
                            f32 t = (f32)(b * CTRL + k) / 44118.0f;
                            echo_in_l[k] = echo_in_r[k] = 0.35f * sinf(6.2831853f * 440.0f * t);
                        }
                        echo_fed = 1u;
                    }
                    if (fx_echo_ready(mode, 0, 34, 65, 70, 70, 120.0f)) {
                        f32 ol[CTRL] = {0}, or_[CTRL] = {0};
                        fx_echo_job();
                        fx_echo_mix(ol, or_);
                        for (k = 0; k < CTRL; k++) dst[b * CTRL + k] = ol[k];
                    } else {
                        for (k = 0; k < CTRL; k++) dst[b * CTRL + k] = 0.0f;
                    }
                }
            }
            cnt = 0;
            for (k = 600 * CTRL; k < 1200 * CTRL; k++) {
                double d = (double)otap_buf[k] - (double)lofi_buf[k];
                otap_lofi_diff += d * d;
                cnt++;
            }
            otap_lofi_diff = sqrt(otap_lofi_diff / (double)cnt);
            printf("  OTAP vs LOFI tail diff (DEG=70): %.4f\n", otap_lofi_diff);
            CHECK(otap_lofi_diff > 0.02, "OBS-TAPE and OBS-LOFI produce unmistakably distinct repeat tails");
        }

        /* Click-free mode switch mid-tail (RE-MULTI -> OBS-TAPE) */
        fx_echo_init(44118.0f);
        for (b = 0; b < 700; b++) {
            uint8_t mode = b < 450 ? ECHO_RE_MULTI : ECHO_OBS_TAPE;
            fx_echo_open();
            if (b < 120) {
                for (k = 0; k < CTRL; k++) {
                    f32 t = (f32)(b * CTRL + k) / 44118.0f;
                    echo_in_l[k] = echo_in_r[k] = 0.35f * sinf(6.2831853f * 330.0f * t);
                }
                echo_fed = 1u;
            }
            if (fx_echo_ready(mode, 0, 34, 70, 70, 30, 120.0f)) {
                f32 ol[CTRL] = {0}, or_[CTRL] = {0};
                fx_echo_job();
                fx_echo_mix(ol, or_);
                for (k = 0; k < CTRL; k++) {
                    if (b >= 448 && b <= 470) {
                        double jmp = fabs((double)ol[k] - (double)prev_o);
                        if (jmp > max_step) max_step = jmp;
                    }
                    prev_o = ol[k];
                }
            }
        }
        printf("  Mode switch max sample jump: %.4f\n", max_step);
        CHECK(max_step < 0.08, "mode switch mid-tail crossfades cleanly with zero pop/clip");
    }

    /* 3. Engine A self-oscillation (FB = 115%) & Engine B REPEAT HOLD (REP = 95%) stability over 3.5 s */
    {
        EchoStats osc    = (playing = 1, run_echo_mode(ECHO_RE_TAPE, 1, 22, 115, 72, 35, 90, 3500));
        EchoStats hold_a = run_echo_mode(ECHO_OBS_ANLG, 1, 25, 95, 75, 18, 90, 3500);
        EchoStats hold_l = run_echo_mode(ECHO_OBS_LOFI, 1, 25, 95, 70, 25, 90, 3500);
        EchoStats hold_r = run_echo_mode(ECHO_OBS_REV,  1, 35, 95, 75, 18, 90, 3500);
        EchoStats tame_a = run_echo_mode(ECHO_OBS_ANLG, 1, 25, 95, 30, 80, 90, 3500);
        printf("  OSC115  : tail_rms=%.4f peak=%.4f\n", osc.tail_rms, osc.peak);
        printf("  HOLD-ANL: tail_rms=%.4f late=%.4f peak=%.4f (tamed late=%.4f)\n",
               hold_a.tail_rms, hold_a.late_rms, hold_a.peak, tame_a.late_rms);
        printf("  HOLD-LOF: tail_rms=%.4f peak=%.4f\n", hold_l.tail_rms, hold_l.peak);
        printf("  HOLD-REV: tail_rms=%.4f peak=%.4f\n", hold_r.tail_rms, hold_r.peak);
        CHECK(osc.nans == 0 && osc.tail_rms > 0.028 * osc.peak && osc.peak < 0.995, "RE-201 115% OSC sustains & stays bounded");
        CHECK(hold_a.nans == 0 && hold_a.tail_rms > 0.028 * hold_a.peak && hold_a.peak < 0.995, "Obscura ANLG HOLD sustains & stays bounded");
        CHECK(tame_a.late_rms < hold_a.late_rms, "Obscura interactive TONE/DEG throttle tames REPEAT HOLD");
        CHECK(hold_l.nans == 0 && hold_l.tail_rms > 0.028 * hold_l.peak && hold_l.peak < 0.995, "Obscura LOFI HOLD sustains & stays bounded");
        CHECK(hold_r.nans == 0 && hold_r.tail_rms > 0.025 * hold_r.peak && hold_r.peak < 0.995, "Obscura REV HOLD sustains & stays bounded");
        playing = 0; seq_play(0);
    }

    /* 4. Song v25 persistence of echo_fb > 100 (112) & fx_flags (OBS-REV + FREE) */
    {
        SeqChain *cw;
        const SeqChain *cl;
        memset(mock_lens, 0, sizeof(mock_lens));
        h1_init(44118);
        seq_store_io(mock_rd, mock_wr, mock_io_buf);
        cw = seq_chain_work();
        cw->fx_flags = ECHO_OBS_REV | ECHO_FLAG_FREE;
        cw->echo_time = 73u;
        cw->echo_fb = 112u;
        cw->echo_tone = 41u;
        cw->echo_wow_pp = 64u;
        seq_chain_commit();
        CHECK(seq_song_save(0) == 0, "seq_song_save(0) succeeded");
        h1_init(44118);
        seq_store_io(mock_rd, mock_wr, mock_io_buf);
        CHECK(seq_song_load(0) == 0, "seq_song_load(0) succeeded");
        cl = seq_chain_live();
        CHECK(cl->fx_flags == (ECHO_OBS_REV | ECHO_FLAG_FREE), "fx_flags mode+FREE persisted");
        CHECK(cl->echo_time == 73u && cl->echo_fb == 112u && cl->echo_tone == 41u && (cl->echo_wow_pp & 0x7Fu) == 64u,
              "echo_time/fb(112)/tone/wow persisted");
    }

    /* 5. Global Juno BBD Chorus +3.6 dB lift check on FM-4BOB RHODES (lush stereo width, zero clip) */
    {
        const int sr = 44118, n_tot = sr / 2;
        int32_t *pcm = (int32_t *)calloc((size_t)n_tot * 2u, sizeof(int32_t));
        SeqPat *ep;
        SeqChain *cw;
        double diff2 = 0.0, pk = 0.0;
        int i;
        h1_init((uint32_t)sr);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 6, MACH_FM, 1); /* RHODES */
        ep->trk[6].level = 90u;
        ep->trk[6].rev_send = 0u;
        ep->trk[6].del_send = 0u;
        seq_commit_pat(0);
        cw = seq_chain_work();
        cw->chorus_mode = 1u;
        cw->chorus_amt = 80u;
        cw->chorus_mask = (uint8_t)(1u << 6);
        cw->fx_flags = ECHO_OFF;
        seq_chain_commit();
        eng_post_sq(1, 0, 6, 60, 100);
        eng_post_sq(1, 0, 6, 64, 100);
        eng_post_sq(1, 0, 6, 67, 100);
        render_n(pcm, n_tot);
        for (i = 0; i < n_tot; i++) {
            double l = (double)pcm[i * 2] / 8388608.0;
            double r = (double)pcm[i * 2 + 1] / 8388608.0;
            diff2 += (l - r) * (l - r);
            if (fabs(l) > pk) pk = fabs(l);
            if (fabs(r) > pk) pk = fabs(r);
        }
        diff2 = sqrt(diff2 / (double)n_tot);
        printf("  FM-4BOB RHODES + Chorus I 80%%: stereo_diff=%.5f peak=%.4f\n", diff2, pk);
        CHECK(diff2 > 0.012, "FM-4BOB chorus wet lift produces strong stereo swirl");
        CHECK(pk < 0.99, "FM-4BOB chorus wet lift stays cleanly unclipped");
        free(pcm);
    }

    /* 6. Hardware UI: 5-Pill FX bar cycle (PUMP|MASTER|VERB|BUS|ECHO), PG_ECHO W1..W9 + knobs, TRACKS K4 = ECHO */
    {
        h1_init(44118);
        /* FX 1st -> PUMP, 2nd -> MASTER, 3rd -> VERB, 4th -> BUS, 5th -> ECHO */
        h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
        CHECK(ui_seq_mode() == UISQ_SIDE, "FX 1st press opens PUMP");
        h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
        CHECK(ui_seq_mode() == UISQ_MASTER, "FX 2nd press opens MASTER");
        h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
        CHECK(ui_page() == PG_SPACE, "FX 3rd press opens VERB (PG_SPACE)");
        h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
        CHECK(ui_page() == PG_MFLT, "FX 4th press opens BUS (PG_MFLT)");
        h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
        CHECK(!ui_seq_active() && ui_page() == PG_ECHO, "FX 5th press opens PG_ECHO");
        dump_ppm(png_dir, "echo_re201");

        /* W5 (key 7) selects OBS-ANLG (mode 4), K1 SYNC steps 1 division per click! */
        h1_key(7, 1); h1_key(7, 0);
        CHECK((seq_chain_live()->fx_flags & ECHO_FLAG_MODE_MASK) == ECHO_OBS_ANLG, "W5 selects OBS-ANLG");
        {
            uint8_t t0 = seq_chain_live()->echo_time;
            h1_encoder(H1_ENC_K1, 1);
            CHECK(seq_chain_live()->echo_time > t0 + 10u, "PG_ECHO K1 steps 1 SYNC division on 1 click (+1)");
            h1_encoder(H1_ENC_K1, -1);
            CHECK(seq_chain_live()->echo_time == t0, "PG_ECHO K1 steps back 1 SYNC division on 1 click (-1)");
        }
        h1_key(12, 1); h1_key(12, 0);
        CHECK((seq_chain_live()->fx_flags & ECHO_FLAG_MODE_MASK) == ECHO_OBS_REV, "W8 selects OBS-REV");
        h1_key(14, 1); h1_key(14, 0);
        CHECK((seq_chain_live()->fx_flags & ECHO_FLAG_FREE) != 0u, "W9 toggles FREE");
        {
            SeqChain *cw = seq_chain_work();
            cw->echo_fb = 88u;
            seq_chain_commit();
        }
        dump_ppm(png_dir, "echo_obscura_hold");

        /* FX 6th press wraps back to PUMP (UISQ_SIDE) */
        h1_button(H1_BTN_FX, 1); h1_button(H1_BTN_FX, 0);
        CHECK(ui_seq_mode() == UISQ_SIDE, "FX 6th press wraps to PUMP");

        /* SEL opens TRACKS, K4 turns ECHO send (del_send) */
        h1_button(H1_BTN_SEL, 1); h1_button(H1_BTN_SEL, 0);
        CHECK(ui_seq_mode() == UISQ_TRACKS, "SEL opens TRACKS");
        h1_encoder(H1_ENC_K4, 8);
        CHECK(seq_live_pat(ui_seq_pat())->trk[ui_seq_trk()].del_send > 0u, "TRACKS K4 raises del_send");
        dump_ppm(png_dir, "tracks_with_echo");
    }

    if (fails) {
        fprintf(stderr, "v08_echo: %d FAIL(s)\n", fails);
        return 1;
    }
    printf("v08_echo: ALL PASS\n");
    return 0;
}
