/* BOB-OS V08 Build C4 Comprehensive Gate:
 *   D1: 100% C2 bass revert + H1_VERSION=27 v25/v26 migration (flushes stale C3 state, keeps prefs)
 *   D2: Open-hat rapid-hit anti-clip (all 12 HATS) + Tom/Perc continuous DRIVE sweep anti-click (all 7 types)
 *   D3: Juno prefix-less names (128) + true 12-category JUNO_ORDER jump & Zone-2 toast
 *   D4: Unified !cut overload hysteresis (4B/4C) + 3-tier musical voice stealing (decayed tail -> chord -> tn==1)
 *   D5: 128 locked steps + 24 P-lock params + universal <0 CCW unlock + machine-swap badge clear +
 *       Song v26 compact lossless save/load (128 locks + v25 upgrade) + Hold REC+EDIT motion toggle +
 *       Hold REC+LFO 1-tap track motion clear with UNDO + OLED PPM renders.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/drums.h"
#include "../core/juno.h"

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

static void dump_ppm(const char *outdir, const char *name)
{
    char path[384];
    FILE *f;
    const uint8_t *fb;
    const uint16_t *pal;
    int i;
    if (!outdir) return;
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    f = fopen(path, "wb");
    if (!f) return;
    fb = h1_framebuffer();
    pal = h1_palette();
    fprintf(f, "P6\n%d %d\n255\n", H1_W, H1_H);
    for (i = 0; i < H1_W * H1_H; i++) {
        uint16_t c = pal[fb[i]];
        uint8_t rgb[3] = {
            (uint8_t)((c >> 11) * 255 / 31),
            (uint8_t)(((c >> 5) & 63) * 255 / 63),
            (uint8_t)((c & 31) * 255 / 31)
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void clear_pat_steps(SeqPat *ep)
{
    int t, s;
    for (t = 0; t < SQ_NTRK; t++)
        for (s = 0; s < SQ_NSTEP; s++)
            seq_step_clear(ep, (uint8_t)t, (uint8_t)s);
}

static void blk32(int32_t *out)
{
    h1_render(out, CTRL);
}

/* ---- Flash song stub for Song v26 & v25 round-trip tests ---- */
static uint8_t song_objs[SQ_STORE_OBJS][SQ_PART_MAX];
static int song_lens[SQ_STORE_OBJS];
static uint8_t song_io_buf[SQ_PART_MAX];

static int mem_rd(uint32_t obj, void *dst, uint32_t max)
{
    int n;
    if (obj >= SQ_STORE_OBJS || song_lens[obj] <= 0) return -1;
    n = song_lens[obj];
    if ((uint32_t)n > max) return -1;
    memcpy(dst, song_objs[obj], (size_t)n);
    return n;
}
static int mem_wr(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(song_objs[obj], src, (size_t)len);
    song_lens[obj] = (int)len;
    return 0;
}
static uint32_t crc32_local(uint32_t crc, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    int b;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
    }
    return crc;
}
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* ---- D1: C2 Bass Revert & v25/v26 -> v27 Migration ---- */
static void test_d1_bass_revert_and_v27_migration(void)
{
    static H1State blob;
    const SeqTrack *t5;
    int ver;

    h1_init(44118);
    CHECK(st.version == H1_VERSION && H1_VERSION >= 27u, "D1: H1_VERSION >= 27 (got %u)", st.version);
    CHECK(st.octave == 0, "D1: clean boot st.octave == 0 (got %d)", st.octave);
    t5 = &seq_live_pat(0)->trk[4];
    CHECK(t5->inst == MACH_BASS && t5->algo == 21u, "D1: INIT 1 T5 is MOOG BASS (inst=%u algo=%u)", t5->inst, t5->algo);
    CHECK(t5->strip.src[0] == (uint8_t)bass_def(21, 0) && t5->strip.amp[0] == 79u && t5->strip.amp[3] == 35u,
          "D1: INIT 1 T5 MOOG BASS matches C2 eeefc13 defaults (cut=%u sus=%u drv=%u)",
          t5->strip.src[0], t5->strip.amp[0], t5->strip.amp[3]);

    /* Both v25 (Build C1/C2) and v26 (Build C3) OBJ_STATE blobs migrate cleanly to v27 */
    for (ver = 25; ver <= 26; ver++) {
        h1_init(44118);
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
        st.trk[4].src[0] = 12u;
        st.trk[4].amp[0] = 0u; /* stale C3 zeroed sustain */
        st.trk[4].amp[3] = 0u; /* stale C3 zeroed drive */
        memcpy(&blob, h1_state(0), sizeof blob);
        blob.version = (uint32_t)ver;

        h1_init(44118);
        CHECK(h1_state_load(&blob, (uint32_t)sizeof blob) == 0,
              "D1: v%d OBJ_STATE migrates cleanly into v27", ver);
        t5 = &seq_live_pat(0)->trk[4];
        CHECK(st.version == H1_VERSION && st.octave == 0 && st.active_trk == 0u && st.trk_ov_mask == 0u,
              "D1: v%d->v27 clears stale octave/active_trk/trk_ov_mask (ver=%u oct=%d trk=%u mask=%u)",
              ver, st.version, st.octave, st.active_trk, st.trk_ov_mask);
        CHECK(t5->strip.src[0] == (uint8_t)bass_def(21, 0) && t5->strip.amp[0] == 79u && t5->strip.amp[3] == 35u,
              "D1: v%d->v27 flushes stale C3 bass strip back to C2 defaults (cut=%u sus=%u drv=%u)",
              ver, t5->strip.src[0], t5->strip.amp[0], t5->strip.amp[3]);
        CHECK(opt[OPT_MAXVOL] == 5u && opt[OPT_LEDS] == 2u && st.glo[0] == 136u &&
              st.midi_cfg[0] == MIDI_CFG_PACK(7u, MIDI_TRK_BOTH) && (st.midi_g[1] & MIDI_BLE_BOOT) != 0u,
              "D1: v%d->v27 preserves user prefs (MAXVOL/LEDS/BPM/MIDI/BLE_BOOT)", ver);
    }
}

/* ---- D2: Open-Hat Rapid-Hit Anti-Clip & Tom/Perc DRIVE Sweep Anti-Click ---- */
static void test_d2_hats_and_drive_sweep(void)
{
    int32_t b[2 * CTRL];
    int a, i, h, iv, ty;
    static const int IV_MS[3] = {15, 25, 40};

    /* 2A: All 12 HATS presets rapid bursts at DECAY=100, vel=127 (both seq track & hand keyboard) */
    h1_init(44118);
    for (a = 0; a < NALGOS(MACH_HATS); a++) {
        int hand;
        for (hand = 0; hand < 2; hand++) {
            double max_pk = 0.0;
            int clips = 0;
            SeqPat *p;
            eng_post(EV_PANIC, 0);
            for (i = 0; i < 40; i++) blk32(b);
            p = seq_edit_pat(0);
            seq_track_set_inst(p, 2, MACH_HATS, (uint8_t)a);
            p->trk[2].level = 82;
            p->trk[2].rev_send = p->trk[2].del_send = 0;
            p->trk[2].strip.amp[1] = 100; /* DECAY 100 */
            p->trk[2].strip.amp[3] = 0;
            seq_commit_pat(0);
            for (i = 0; i < 12; i++) blk32(b);
            for (iv = 0; iv < 3; iv++) {
                int blks = (int)(IV_MS[iv] * 44.118 / (double)CTRL + 0.5);
                if (blks < 1) blks = 1;
                for (h = 0; h < 8; h++) {
                    if (hand) eng_post_note(1, PART(MACH_HATS, a), 60, 127);
                    else      eng_post_sq(1, PART(MACH_HATS, a), 2, 60, 127);
                    for (i = 0; i < blks; i++) {
                        int k;
                        blk32(b);
                        for (k = 0; k < 2 * CTRL; k++) {
                            double y = fabs((double)b[k] / 8388608.0);
                            if (y > max_pk) max_pk = y;
                            if (abs(b[k]) >= 8380000) clips++;
                        }
                    }
                }
                if (hand) eng_post_note(0, PART(MACH_HATS, a), 60, 0);
                else      eng_post_sq(0, PART(MACH_HATS, a), 2, 60, 0);
                for (i = 0; i < 40; i++) blk32(b);
            }
            CHECK(clips == 0 && max_pk < 0.90,
                  "D2A HATS %s (%s) rapid DECAY=100 burst clean (pk=%.3f clips=%d)",
                  h1_algo_name(MACH_HATS, a), hand ? "HAND" : "SEQ", max_pk, clips);
        }
    }

    /* 2B/2C: Continuous DRIVE sweep 0 -> 100 -> 0 across SHELL + all 8 TOM & 13 PERC presets (types 0..6) */
    {
        /* Measure steady-body block-edge d2 ratio vs mid-block d2 on SHELL across all 7 drive types */
        for (ty = 0; ty < 7; ty++) {
            SeqPat *p;
            double prev1 = 0.0, prev2 = 0.0, blk_d2 = 0.0, mid_d2 = 0.0;
            int idx = 0, bl;
            eng_post(EV_PANIC, 0);
            for (i = 0; i < 40; i++) blk32(b);
            p = seq_edit_pat(0);
            seq_track_set_inst(p, 3, MACH_TOM, 6); /* SHELL */
            p->trk[3].level = 82;
            p->trk[3].rev_send = p->trk[3].del_send = 0;
            p->trk[3].strip.amp[1] = 100; /* long decay */
            p->trk[3].strip.amp[2] = (uint8_t)ty;
            p->trk[3].strip.amp[3] = 0;
            seq_commit_pat(0);
            for (i = 0; i < 16; i++) blk32(b);
            eng_post_sq(1, PART(MACH_TOM, 6), 3, 60, 127);
            for (bl = 0; bl < 240; bl++) {
                int k;
                /* Sweep DRIVE 0 -> 100 -> 0 smoothly during ringing body */
                if (bl >= 20 && bl < 220) {
                    int pos = bl - 20;
                    int dv = pos < 100 ? pos : (199 - pos);
                    p = seq_edit_pat(0);
                    p->trk[3].strip.amp[3] = (uint8_t)dv;
                    seq_commit_pat(0);
                }
                blk32(b);
                for (k = 0; k < CTRL; k++, idx++) {
                    double y = (double)b[2 * k] / 8388608.0;
                    if (bl >= 25 && bl < 215) {
                        double d2 = fabs(y - 2.0 * prev1 + prev2);
                        if (k == 0 || k == 1) { if (d2 > blk_d2) blk_d2 = d2; }
                        else if (k >= 4 && k <= 28) { if (d2 > mid_d2) mid_d2 = d2; }
                    }
                    prev2 = prev1;
                    prev1 = y;
                }
            }
            CHECK(blk_d2 <= mid_d2 * 1.55 + 0.0025,
                  "D2B TOM:SHELL drive sweep type=%d click-free (blk_d2=%.5f mid_d2=%.5f ratio=%.2f)",
                  ty, blk_d2, mid_d2, mid_d2 > 1e-9 ? blk_d2 / mid_d2 : 0.0);
        }

        /* Sweep all 8 TOM & 13 PERC presets at their default drive type for 0<->2 zero-crossing smoothness */
        {
            static const int TP[2] = {MACH_TOM, MACH_PERC};
            int ti;
            for (ti = 0; ti < 2; ti++) {
                int inst = TP[ti];
                for (a = 0; a < NALGOS(inst); a++) {
                    SeqPat *p;
                    double prev1 = 0.0, prev2 = 0.0, blk_d2 = 0.0, mid_d2 = 0.0;
                    int bl;
                    eng_post(EV_PANIC, 0);
                    for (i = 0; i < 30; i++) blk32(b);
                    p = seq_edit_pat(0);
                    seq_track_set_inst(p, 3, (uint8_t)inst, (uint8_t)a);
                    p->trk[3].level = 82;
                    p->trk[3].rev_send = p->trk[3].del_send = 0;
                    p->trk[3].strip.amp[3] = 0;
                    seq_commit_pat(0);
                    for (i = 0; i < 12; i++) blk32(b);
                    eng_post_sq(1, PART(inst, a), 3, 60, 127);
                    for (bl = 0; bl < 120; bl++) {
                        int k;
                        if (bl >= 24 && bl < 104) {
                            int dv = (bl - 24) < 40 ? ((bl - 24) * 2) : ((103 - bl) * 2);
                            if (dv > 100) dv = 100;
                            p = seq_edit_pat(0);
                            p->trk[3].strip.amp[3] = (uint8_t)dv;
                            seq_commit_pat(0);
                        }
                        blk32(b);
                        for (k = 0; k < CTRL; k++) {
                            double y = (double)b[2 * k] / 8388608.0;
                            if (bl >= 28 && bl < 100) {
                                double d2 = fabs(y - 2.0 * prev1 + prev2);
                                if (k == 0 || k == 1) { if (d2 > blk_d2) blk_d2 = d2; }
                                else if (k >= 4 && k <= 28) { if (d2 > mid_d2) mid_d2 = d2; }
                            }
                            prev2 = prev1;
                            prev1 = y;
                        }
                    }
                    CHECK(blk_d2 <= mid_d2 * 1.85 + 0.0035,
                          "D2C %s:%s drive sweep click-free (blk_d2=%.5f mid_d2=%.5f)",
                          insts[inst]->name, h1_algo_name(inst, a), blk_d2, mid_d2);
                }
            }
        }
    }
}

/* ---- D3: Juno Prefix-Less Names & True 12-Category Jump ---- */
static void test_d3_juno_names_and_12_cats(const char *outdir)
{
    static const uint8_t WANT[12] = {0, 10, 28, 33, 46, 57, 64, 74, 83, 91, 96, 121};
    static const char *const WCAT[12] = {
        "PADS", "PLUCKS", "LEADS", "KEYS", "ORGANS", "STRINGS",
        "BRASS", "WINDS", "BELLS", "BASS", "FX", "DRUMS"
    };
    int i;

    for (i = 0; i < 128; i++) {
        const char *nm = juno_name(i);
        int has_prefix = (nm && nm[0] && nm[1] && nm[2] && nm[3] == ' ' &&
                          (nm[0] == 'A' || nm[0] == 'B') &&
                          nm[1] >= '1' && nm[1] <= '8' && nm[2] >= '1' && nm[2] <= '8');
        CHECK(nm && nm[0] != ' ' && nm[0] != '\0' && !has_prefix,
              "D3: JUNO_NAMES[%d] clean without Roland bank prefix (got '%s')", i, nm ? nm : "");
    }

    h1_init(44118);
    step_ms(64);
    /* Select T8 (JUNO) on HOME */
    tap_key(BK[7]);
    CHECK(seq_live_pat(0)->trk[7].inst == MACH_JUNO, "D3: T8 is JUNO");
    /* Reset algo to 0 */
    {
        SeqPat *ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 7, MACH_JUNO, 0);
        seq_commit_pat(0);
        step_ms(32);
    }
    /* Hold EDIT + turn ALGORITHM across all 12 categories on HOME */
    h1_button(H1_BTN_EDIT, 1); step_ms(32);
    for (i = 1; i <= 12; i++) {
        int exp = i % 12;
        const char *tst;
        h1_encoder(H1_ENC_ALGO, 1); step_ms(32);
        tst = h1_toast_now();
        CHECK(seq_live_pat(0)->trk[7].algo == WANT[exp],
              "D3 HOME cat jump #%d -> algo %u (got %u)", i, WANT[exp], seq_live_pat(0)->trk[7].algo);
        CHECK(tst && strncmp(tst, WCAT[exp], strlen(WCAT[exp])) == 0,
              "D3 HOME cat toast starts with '%s' (got '%s')", WCAT[exp], tst ? tst : "");
        if (i == 1) dump_ppm(outdir, "c4_juno_cat");
    }
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(h1_page() == PG_HOME && !ui_seq_active(), "D3: releasing EDIT after jump keeps PG_HOME");

    /* Verify Hold EDIT + ALGORITHM on SEQ GRID does not open UISQ_SOUND on release */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_active() && ui_seq_mode() == UISQ_GRID, "D3: entered SEQ GRID");
    h1_button(H1_BTN_EDIT, 1); step_ms(32);
    h1_encoder(H1_ENC_ALGO, -1); step_ms(32);
    CHECK(seq_live_pat(0)->trk[7].algo == 121u, "D3 SEQ GRID wrap backward -> DRUMS (121), got %u", seq_live_pat(0)->trk[7].algo);
    h1_button(H1_BTN_EDIT, 0); step_ms(32);
    CHECK(ui_seq_mode() == UISQ_GRID, "D3: releasing EDIT on SEQ GRID stays on GRID (no UISQ_SOUND hijack)");
}

/* ---- D4: Unified !cut Hysteresis (4B/4C) & Musical 3-Tier Voice Stealing ---- */
static void turn_load_c4(int n, uint32_t pct)
{
    int32_t b[2 * CTRL];
    int i;
    for (i = 0; i < n; i++) {
        eng_load(pct);
        blk32(b);
    }
}

static void test_d4_hysteresis_and_musical_steal(void)
{
    int32_t b[2 * CTRL];
    SeqPat *p;
    int i, jn;

    /* 4B: 78/96 non-cut spike on non-Juno tracks keeps vcap==NVOICE; sustained moderate 89% keeps vcap>=9 */
    h1_init(44118);
    p = seq_edit_pat(0);
    seq_track_set_inst(p, 7, MACH_SYNTH, 0);
    seq_track_set_inst(p, 6, MACH_FM, 4);
    seq_commit_pat(0);
    turn_load_c4(30, 25);
    for (i = 0; i < 12; i++) eng_post_sq(1, PART(MACH_FM, 4), 6, 48 + i, 100);
    blk32(b);
    /* Alternating 78% average with isolated 96% spikes (below H1_LOAD_CUT=98) */
    for (i = 0; i < 16; i++) {
        turn_load_c4(1, 96);
        turn_load_c4(4, 74);
    }
    CHECK(eng_vcap() == NVOICE, "D4 4B: 78/96 spikes keep vcap==NVOICE (got %d)", eng_vcap());
    turn_load_c4(30, 90);
    CHECK(eng_vcap() >= 9, "D4 4B: sustained 90%% non-cut keeps vcap>=9 (got %d)", eng_vcap());

    /* 4C: 77/92 peaks with 4-voice JUNO chord keep jcap==4 and all 4 JUNO voices active */
    h1_init(44118);
    turn_load_c4(30, 25);
    eng_post_sq(1, PART(MACH_JUNO, 0), 7, 60, 110);
    eng_post_sq(1, PART(MACH_JUNO, 0), 7, 64, 110);
    eng_post_sq(1, PART(MACH_JUNO, 0), 7, 67, 110);
    eng_post_sq(1, PART(MACH_JUNO, 0), 7, 71, 110);
    blk32(b);
    for (i = 0; i < 16; i++) {
        turn_load_c4(1, 92);
        turn_load_c4(4, 73);
    }
    jn = 0;
    for (i = 0; i < NVOICE; i++) if (voices[i].stage && PART_INST(voices[i].part) == MACH_JUNO) jn++;
    CHECK(eng_jcap() == 4 && jn == 4, "D4 4C: 77/92 peaks keep jcap==4 and 4 JUNO voices (jcap=%d jn=%d)", eng_jcap(), jn);

    /* H1_LOAD_CUT still sheds immediately */
    turn_load_c4(1, H1_LOAD_CUT);
    CHECK(eng_jcap() < 4 || eng_vcap() < NVOICE, "D4: H1_LOAD_CUT sheds immediately (jcap=%d vcap=%d)", eng_jcap(), eng_vcap());

    /* Musical 3-Tier Voice Stealing:
     * Fill all 16 voices:
     *  - 1 decayed short rim/perc tail on T0 (aged >100 ms so audible level < 0.05, still stage==2 if ringing, or short snare)
     *  - 4-note chord on T6 (MACH_FM, tn=4)
     *  - 4-note chord on T5 (MACH_STAB, tn=4)
     *  - 4-note chord on T7 (MACH_JUNO, tn=4)
     *  - 3 loud sole voices on T1, T2, T3 (tn=1 each: SYNTH, FM, STAB held loud)
     * Verify: new note steals from multi-voice chord (or decayed tail) and NEVER blanks any loud tn==1 track!
     */
    h1_init(44118);
    p = seq_edit_pat(0);
    seq_track_set_inst(p, 0, MACH_SNARE, 0);
    p->trk[0].strip.amp[1] = 2; /* ultra-short decay so it decays to near silence */
    seq_track_set_inst(p, 1, MACH_SYNTH, 0);
    seq_track_set_inst(p, 2, MACH_FM, 4);
    seq_track_set_inst(p, 3, MACH_STAB, 0);
    seq_track_set_inst(p, 5, MACH_SYNTH, 0);
    seq_track_set_inst(p, 6, MACH_FM, 4);
    seq_track_set_inst(p, 7, MACH_JUNO, 0);
    seq_commit_pat(0);
    turn_load_c4(30, 20);

    /* Trigger T0 short drum and let it decay 60 ms while still allocated */
    eng_post_sq(1, PART(MACH_SNARE, 0), 0, 60, 100);
    for (i = 0; i < 80; i++) blk32(b);

    /* Loud tn==1 tracks T1, T2, T3 */
    eng_post_sq(1, PART(MACH_SYNTH, 0), 1, 52, 120);
    eng_post_sq(1, PART(MACH_FM, 4),    2, 55, 120);
    eng_post_sq(1, PART(MACH_STAB, 0),  3, 57, 120);
    /* Multi-voice chords on T5 (4), T6 (4), T7 (4) -> 15 + 1 = 16 voices */
    for (i = 0; i < 4; i++) {
        eng_post_sq(1, PART(MACH_SYNTH, 0), 5, 60 + i * 3, 105);
        eng_post_sq(1, PART(MACH_FM, 4),    6, 62 + i * 3, 105);
        eng_post_sq(1, PART(MACH_JUNO, 0),  7, 64 + i * 3, 105);
    }
    for (i = 0; i < 4; i++) blk32(b);

    /* Trigger 2 new notes on T4 -> must NEVER blank T1, T2, or T3 (tn==1 loud tracks) */
    eng_post_sq(1, PART(MACH_BASS, 21), 4, 48, 120);
    blk32(b);
    eng_post_sq(1, PART(MACH_BASS, 21), 4, 50, 120);
    blk32(b);
    {
        int t1 = 0, t2 = 0, t3 = 0, t7 = 0;
        for (i = 0; i < NVOICE; i++) {
            if (!voices[i].stage) continue;
            if ((voices[i].trk & 7) == 1) t1++;
            if ((voices[i].trk & 7) == 2) t2++;
            if ((voices[i].trk & 7) == 3) t3++;
            if ((voices[i].trk & 7) == 7) t7++;
        }
        CHECK(t1 >= 1 && t2 >= 1 && t3 >= 1,
              "D4 Steal: loud tn==1 tracks T1/T2/T3 never blanked (t1=%d t2=%d t3=%d)", t1, t2, t3);
        CHECK(t7 == 4, "D4 Steal: JUNO 4-voice chord preserved ahead of non-JUNO chord thinning (t7=%d)", t7);
    }
}

/* ---- D5: Full P-Lock Overhaul (5A..5F) + OLED Proof PPMs ---- */
static void test_d5_plocks_song_v26_and_motion(const char *outdir)
{
    SeqPat *ep;
    const SeqPat *lp;
    uint8_t lv = 0;
    int t, s, p;

    /* 5A: 128 distinct locked steps + LOCKS FULL 128/128 toast + 24 simultaneous params on 1 step */
    h1_init(44118);
    step_ms(64);
    ep = seq_edit_pat(0);
    clear_pat_steps(ep);
    for (t = 0; t < SQ_NTRK; t++) {
        for (s = 0; s < 16; s++) {
            int rc = seq_lock_set(ep, (uint8_t)t, (uint8_t)s, SQLP_CUTOFF, (uint8_t)((t * 10 + s * 3) % 101));
            CHECK(rc == 0, "D5A: lock step t=%d s=%d ok (rc=%d)", t, s, rc);
        }
    }
    CHECK(seq_lock_used(ep) == 128, "D5A: seq_lock_used == 128 (got %d)", seq_lock_used(ep));
    CHECK(seq_lock_set(ep, 0, 16, SQLP_CUTOFF, 50) == -2, "D5A: 129th locked step returns -2 (head full)");
    seq_commit_pat(0);

    /* Open SEQ -> GRID, set track length to 32, advance page to 2 (steps 16..31), hold step 0 (step 16) + turn K1 -> LOCKS FULL 128/128! */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_active() && ui_seq_mode() == UISQ_GRID, "D5A: on SEQ GRID");
    ep = seq_edit_pat(0);
    ep->trk[0].len = 32;
    seq_commit_pat(0);
    step_ms(32);
    tap_btn(H1_BTN_OCTUP); /* page 1 -> steps 16..31 */
    h1_key(WKEY[0], 1); step_ms(32);
    h1_encoder(H1_ENC_K1, 2); step_ms(32);
    CHECK(strcmp(h1_toast_now(), "LOCKS FULL 128/128") == 0,
          "D5A: 129th lock via UI flashes 'LOCKS FULL 128/128' (got '%s')", h1_toast_now());
    dump_ppm(outdir, "c4_locks_full");
    h1_key(WKEY[0], 0); step_ms(32);
    tap_btn(H1_BTN_OCTDN); /* back to page 0 */

    /* Test all 24 params simultaneously on step (0, 0) + cell pool saturation (-3) */
    ep = seq_edit_pat(0);
    clear_pat_steps(ep);
    for (p = 0; p < SQLP_COUNT; p++) {
        uint8_t val = (uint8_t)((p == SQLP_FTYPE || p == SQLP_DTYPE) ? 2 :
                                (p == SQLP_LFO_WAVE || p == SQLP_LFO_DEST) ? 1 :
                                (p == SQLP_LFO_MODE || p == SQLP_CHORUS) ? 1 :
                                (p == SQLP_PAN) ? 10 : (p * 3 + 7) % 100);
        CHECK(seq_lock_set(ep, 0, 0, (uint8_t)p, val) == 0, "D5A: set param %d on single step", p);
    }
    for (p = 0; p < SQLP_COUNT; p++) {
        uint8_t want = (uint8_t)((p == SQLP_FTYPE || p == SQLP_DTYPE) ? 2 :
                                 (p == SQLP_LFO_WAVE || p == SQLP_LFO_DEST) ? 1 :
                                 (p == SQLP_LFO_MODE || p == SQLP_CHORUS) ? 1 :
                                 (p == SQLP_PAN) ? 10 : (p * 3 + 7) % 100);
        CHECK(seq_lock_get(ep, 0, 0, (uint8_t)p, &lv) && lv == want,
              "D5A: readback param %d == %u (got %u)", p, want, lv);
    }
    CHECK(seq_lock_used(ep) == 1, "D5A: 24 params on 1 step count as 1 locked step");

    /* Fill cell pool to saturation across steps (224 cells * 2 params = 448 params -> 19 steps * 24 > 448) */
    {
        int saw_cell_full = 0;
        for (s = 1; s < 30 && !saw_cell_full; s++) {
            for (p = 0; p < SQLP_COUNT; p++) {
                int rc = seq_lock_set(ep, 0, (uint8_t)s, (uint8_t)p, (uint8_t)(p + 1));
                if (rc == -3) { saw_cell_full = 1; break; }
            }
        }
        CHECK(saw_cell_full == 1, "D5A: cell pool exhaustion cleanly returns -3 (never silently drops)");
    }

    /* 5B: Engine playback of new P-locks (PAN, LEVEL, CHORUS, FTYPE, ATTACK, LFO) + clean base restore */
    {
        int32_t b[2 * CTRL];
        double l_sum = 0.0, r_sum = 0.0, base_rms = 0.0, lk_rms = 0.0;
        int i;
        h1_init(44118);
        ep = seq_edit_pat(0);
        clear_pat_steps(ep);
        seq_track_set_inst(ep, 5, MACH_SYNTH, 0);
        ep->trk[5].level = 80;
        ep->trk[5].pan = 0;
        ep->trk[5].rev_send = ep->trk[5].del_send = 0;
        ep->trk[5].strip.amp[0] = 0;   /* ATK 0 */
        ep->trk[5].strip.amp[1] = 25;  /* short decay */
        ep->trk[5].strip.flt[0] = 80;
        ep->trk[5].strip.flt[3] = FLT_LP2;
        /* Step 0: note C4 with PAN=100 (hard right, 0..100 -> -50..+50) + LEVEL=100 */
        {
            SeqStep *s0 = seq_step_get_mut(ep, 5, 0);
            s0->flags = SQF_NOTE; s0->notes[0] = 60; s0->vel = 110; s0->len = 2;
        }
        CHECK(seq_lock_set(ep, 5, 0, SQLP_PAN, 100) == 0, "D5B: lock PAN=100 (hard right)");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_LEVEL, 100) == 0, "D5B: lock LEVEL=100");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_CHORUS, 1) == 0, "D5B: lock CHORUS=1");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_FTYPE, FLT_LP4) == 0, "D5B: lock FTYPE=LP4");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_FENV, 60) == 0, "D5B: lock FENV=60");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_ATTACK, 5) == 0, "D5B: lock ATTACK=5");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_DTYPE, 2) == 0, "D5B: lock DTYPE=2");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_LFO_WAVE, 1) == 0, "D5B: lock LFO_WAVE=1");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_LFO_SPD, 60) == 0, "D5B: lock LFO_SPD=60");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_LFO_DEP, 40) == 0, "D5B: lock LFO_DEP=40");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_LFO_DEST, 1) == 0, "D5B: lock LFO_DEST=1");
        CHECK(seq_lock_set(ep, 5, 0, SQLP_LFO_MODE, 1) == 0, "D5B: lock LFO_MODE=1");
        /* Step 4: unlocked note C4 -> must restore center pan (0) & base level (80)! */
        {
            SeqStep *s4 = seq_step_get_mut(ep, 5, 4);
            s4->flags = SQF_NOTE; s4->notes[0] = 60; s4->vel = 110; s4->len = 2;
        }
        /* Step 8: note C4 with LEVEL=15 (much quieter!) */
        {
            SeqStep *s8 = seq_step_get_mut(ep, 5, 8);
            s8->flags = SQF_NOTE; s8->notes[0] = 60; s8->vel = 110; s8->len = 2;
        }
        CHECK(seq_lock_set(ep, 5, 8, SQLP_LEVEL, 15) == 0, "D5B: lock LEVEL=15");
        seq_commit_pat(0);
        /* Disable chorus globally first? No, turn global chorus mode=1 so SQLP_CHORUS works cleanly too */
        seq_play(1);
        /* Step 0 window (~125 ms at 120 BPM = ~172 blocks of 32) */
        for (i = 0; i < 120; i++) {
            int k; blk32(b);
            for (k = 0; k < CTRL; k++) {
                double xl = (double)b[2 * k] / 8388608.0;
                double xr = (double)b[2 * k + 1] / 8388608.0;
                l_sum += xl * xl; r_sum += xr * xr;
            }
        }
        CHECK(r_sum > l_sum * 3.0 && r_sum > 1e-4,
              "D5B: PAN=+63 lock pans step 0 hard right (L=%.5f R=%.5f)", l_sum, r_sum);
        /* Advance to step 4 (at 120 BPM, 1 step = 125 ms = 5515 samples = 172.3 blks -> 4 steps = 689 blks) */
        for (i = 120; i < 700; i++) blk32(b);
        l_sum = r_sum = 0.0;
        for (i = 0; i < 120; i++) {
            int k; blk32(b);
            for (k = 0; k < CTRL; k++) {
                double xl = (double)b[2 * k] / 8388608.0;
                double xr = (double)b[2 * k + 1] / 8388608.0;
                l_sum += xl * xl; r_sum += xr * xr;
            }
        }
        base_rms = sqrt((l_sum + r_sum) * 0.5);
        CHECK(fabs(l_sum - r_sum) < (l_sum + r_sum) * 0.15 && base_rms > 0.05,
              "D5B: unlocked step 4 cleanly restores center pan=0 (L=%.5f R=%.5f)", l_sum, r_sum);
        /* Advance to step 8 (8 steps = 1378 blks; currently at 820) */
        for (i = 820; i < 1390; i++) blk32(b);
        l_sum = r_sum = 0.0;
        for (i = 0; i < 120; i++) {
            int k; blk32(b);
            for (k = 0; k < CTRL; k++) {
                double xl = (double)b[2 * k] / 8388608.0;
                double xr = (double)b[2 * k + 1] / 8388608.0;
                l_sum += xl * xl; r_sum += xr * xr;
            }
        }
        lk_rms = sqrt((l_sum + r_sum) * 0.5);
        CHECK(lk_rms < base_rms * 0.45 && lk_rms > 1e-4,
              "D5B: LEVEL=15 lock attenuates step 8 vs base LEVEL=80 (lk=%.5f base=%.5f)", lk_rms, base_rms);
        seq_play(0);
        /* Confirm track base values were NEVER mutated */
        lp = seq_live_pat(0);
        CHECK(lp->trk[5].pan == 0 && lp->trk[5].level == 80 && lp->trk[5].strip.flt[3] == FLT_LP2,
              "D5B: track base pan/level/flt untouched after locked playback");

        /* Audit Bug A proof: fresh boot (chorus_mode == 0) + SQLP_CHORUS = 1 on centered mono voice
         * produces real audible stereo |L - R| BBD chorus on Step 0, then ramps back dry on unlocked Step 4! */
        {
            double side_on = 0.0, mid_on = 0.0, side_off = 0.0, mid_off = 0.0;
            h1_init(44118);
            CHECK(seq_chain_live()->chorus_mode == 0u, "D5B Chorus: fresh boot has chorus_mode == 0");
            ep = seq_edit_pat(0);
            clear_pat_steps(ep);
            seq_track_set_inst(ep, 4, MACH_BASS, 21); /* mono bass centered pan=0 */
            ep->trk[4].level = 85;
            ep->trk[4].pan = 0;
            ep->trk[4].rev_send = ep->trk[4].del_send = 0;
            {
                SeqStep *s0 = seq_step_get_mut(ep, 4, 0);
                SeqStep *s4 = seq_step_get_mut(ep, 4, 4);
                s0->flags = SQF_NOTE; s0->notes[0] = 48; s0->vel = 115; s0->len = 2;
                s4->flags = SQF_NOTE; s4->notes[0] = 48; s4->vel = 115; s4->len = 2;
            }
            CHECK(seq_lock_set(ep, 4, 0, SQLP_CHORUS, 1) == 0, "D5B Chorus: lock SQLP_CHORUS=1 on step 0");
            seq_commit_pat(0);
            seq_play(1);
            for (i = 0; i < 160; i++) {
                int k; blk32(b);
                if (i >= 24) {
                    for (k = 0; k < CTRL; k++) {
                        double xl = (double)b[2 * k] / 8388608.0;
                        double xr = (double)b[2 * k + 1] / 8388608.0;
                        side_on += fabs(xl - xr);
                        mid_on  += fabs(xl + xr);
                    }
                }
            }
            CHECK(mid_on > 1.0 && side_on > mid_on * 0.04,
                  "D5B Chorus: SQLP_CHORUS=1 blooms audible stereo |L-R| even with chorus_mode==0 (side=%.3f mid=%.3f)",
                  side_on, mid_on);
            for (i = 160; i < 710; i++) blk32(b);
            for (i = 0; i < 120; i++) {
                int k; blk32(b);
                for (k = 0; k < CTRL; k++) {
                    double xl = (double)b[2 * k] / 8388608.0;
                    double xr = (double)b[2 * k + 1] / 8388608.0;
                    side_off += fabs(xl - xr);
                    mid_off  += fabs(xl + xr);
                }
            }
            seq_play(0);
            CHECK(mid_off > 1.0 && side_off < side_on * 0.25,
                  "D5B Chorus: unlocked step 4 returns dry (side_off=%.4f vs side_on=%.4f)", side_off, side_on);
        }
    }

    /* 5B/5C: Hold-Step locking across FLTR/AMP/LFO/TRACKS + Universal <0 CCW unlock clears SQF_LOCK & empty lock-only step */
    {
        h1_init(44118);
        step_ms(64);
        ep = seq_edit_pat(0);
        clear_pat_steps(ep);
        seq_commit_pat(0);
        tap_btn(H1_BTN_SEQ); /* enter SEQ GRID on T1 */
        /* Hold step 2 (empty lock-only step) -> jump to FLTR (ENV) -> turn K3 (F.ENV) -> lock set! */
        h1_key(WKEY[2], 1); step_ms(32);
        tap_btn(H1_BTN_ENV); /* PG_FLTR */
        CHECK(h1_page() == PG_FLTR, "D5B: ENV opens PG_FLTR while step held");
        h1_encoder(H1_ENC_K3, 5); step_ms(32); /* lock FENV */
        CHECK(seq_lock_get(seq_live_pat(0), 0, 2, SQLP_FENV, &lv), "D5B: Hold-Step on PG_FLTR locks SQLP_FENV (val=%u)", lv);
        CHECK((seq_step_get(seq_live_pat(0), 0, 2)->flags & SQF_LOCK) != 0u, "D5B: SQF_LOCK set on lock-only step 2");
        /* Turn K3 CCW below 0 -> universal <0 unlock clears lock & SQF_LOCK while preserving the note step */
        h1_encoder(H1_ENC_K3, -120); step_ms(32);
        h1_encoder(H1_ENC_K3, -1); step_ms(32);
        CHECK(!seq_lock_get(seq_live_pat(0), 0, 2, SQLP_FENV, &lv), "D5C: CCW <0 on PG_FLTR clears SQLP_FENV lock");
        CHECK(seq_step_get(seq_live_pat(0), 0, 2) != 0 &&
              (seq_step_get(seq_live_pat(0), 0, 2)->flags & SQF_LOCK) == 0u,
              "D5C: note step loses SQF_LOCK badge when last lock cleared");
        CHECK(strcmp(h1_toast_now(), "LOCK CLEARED") == 0, "D5C: toast is 'LOCK CLEARED' (got '%s')", h1_toast_now());

        /* Also verify a LOCK-ONLY step (no note) is completely removed when its last lock is cleared CCW <0! */
        h1_key(WKEY[2], 0); step_ms(32);
        tap_btn(H1_BTN_SEQ); /* back to GRID */
        h1_button(H1_BTN_EDIT, 1); step_ms(16);
        tap_key(WKEY[3]); /* Hold EDIT + WKEY[3] -> lock-only step 3 */
        h1_button(H1_BTN_EDIT, 0); step_ms(16);
        h1_key(WKEY[3], 1); step_ms(32);
        tap_btn(H1_BTN_ENV); /* PG_FLTR */
        h1_encoder(H1_ENC_K3, 5); step_ms(32);
        CHECK(seq_lock_get(seq_live_pat(0), 0, 3, SQLP_FENV, &lv), "D5C: lock-only step 3 locked");
        h1_encoder(H1_ENC_K3, -120); step_ms(32);
        h1_encoder(H1_ENC_K3, -1); step_ms(32);
        CHECK(seq_step_get(seq_live_pat(0), 0, 3) == 0, "D5C: empty lock-only step removed when last lock cleared");
        h1_key(WKEY[3], 0); step_ms(32);
        tap_btn(H1_BTN_SEQ);
        h1_key(WKEY[2], 1); step_ms(32);
        tap_btn(H1_BTN_ENV); /* PG_FLTR */

        /* Still holding step 2: tap ENV -> PG_ENV (AMP), lock K1 (ATTACK) and K3 (DTYPE) */
        tap_btn(H1_BTN_ENV);
        CHECK(h1_page() == PG_ENV, "D5B: 2nd ENV tap opens PG_ENV while step held");
        h1_encoder(H1_ENC_K1, 10); step_ms(32);
        CHECK(seq_lock_get(seq_live_pat(0), 0, 2, SQLP_ATTACK, &lv), "D5B: Hold-Step on PG_ENV locks SQLP_ATTACK (val=%u)", lv);
        /* Jump to PG_LFO, lock K1 (WAVE) and K2 (SPD) */
        tap_btn(H1_BTN_LFO);
        CHECK(h1_page() == PG_LFO, "D5B: LFO opens PG_LFO while step held");
        h1_encoder(H1_ENC_K2, 4); step_ms(32);
        CHECK(seq_lock_get(seq_live_pat(0), 0, 2, SQLP_LFO_SPD, &lv), "D5B: Hold-Step on PG_LFO locks SQLP_LFO_SPD (val=%u)", lv);
        /* Turn SELECT while holding step 2 -> locks SQLP_LEVEL! */
        h1_encoder(H1_ENC_SELECT, 3); step_ms(32);
        CHECK(seq_lock_get(seq_live_pat(0), 0, 2, SQLP_LEVEL, &lv), "D5B: Hold-Step + SELECT locks SQLP_LEVEL (val=%u)", lv);
        /* Audit Polish C: PG_HOME Hold-Step knob readout reflects locked value live, then base value on release! */
        tap_btn(H1_BTN_HOME);
        {
            int lo_c, hi_c, base_k0 = seq_live_pat(0)->trk[0].strip.src[0], disp_v;
            const char *nm_c, *tx_c;
            h1_encoder(H1_ENC_K1, 10); step_ms(32);
            CHECK(seq_lock_get(seq_live_pat(0), 0, 2, SQLP_SRC0, &lv) && lv != (uint8_t)base_k0,
                  "D5B Polish C: Hold-Step on PG_HOME locks SQLP_SRC0 (lv=%u base=%d)", lv, base_k0);
            disp_v = h1_control(H1_ENC_K1, &lo_c, &hi_c, &nm_c, &tx_c);
            CHECK(disp_v == (int)lv, "D5B Polish C: PG_HOME h1_control(K1) shows live hold-lock value %u (got %d)", lv, disp_v);
            h1_key(WKEY[2], 0); step_ms(32);
            disp_v = h1_control(H1_ENC_K1, &lo_c, &hi_c, &nm_c, &tx_c);
            CHECK(disp_v == base_k0, "D5B Polish C: releasing step restores PG_HOME base readout %d (got %d)", base_k0, disp_v);
        }

        /* Also verify LOCKS page OLED with 6 banks (OCT-/+ cycles banks) */
        tap_btn(H1_BTN_SEQ); /* back to SEQ GRID */
        /* Put a note on step 0 + lock 3 params so LOCKS page looks rich */
        ep = seq_edit_pat(0);
        {
            SeqStep *s0 = seq_step_get_mut(ep, 0, 0);
            s0->flags = SQF_NOTE; s0->notes[0] = 60; s0->vel = 110; s0->len = 4;
        }
        seq_lock_set(ep, 0, 0, SQLP_CUTOFF, 45);
        seq_lock_set(ep, 0, 0, SQLP_PAN, 30);
        seq_lock_set(ep, 0, 0, SQLP_CHORUS, 1);
        seq_commit_pat(0);
        /* Enter UISQ_TRIG Tab 2 (LOCKS): 3x EDIT taps from GRID -> TRIG -> COND -> LOCKS, then select Step 0 */
        tap_btn(H1_BTN_EDIT); /* TRIG */
        tap_btn(H1_BTN_EDIT); /* COND */
        tap_btn(H1_BTN_EDIT); /* LOCKS */
        if (ui_seq_mode() == UISQ_TRIG) {
            tap_key(WKEY[0]); /* select Step 0 */
            dump_ppm(outdir, "c4_locks_128");
            /* Cycle through all 6 banks via OCT+ (Bank 1=ENV+, Bank 2=SRC, Bank 3=LFO, Bank 4=TRK, Bank 5=MOD) */
            tap_btn(H1_BTN_OCTUP); step_ms(16); /* Bank 1: ENV+ (FENV, FTYPE, ATTACK, DTYPE) */
            CHECK(strcmp(h1_toast_now(), "LOCKS 2/6 ENV+") == 0,
                  "D5B Audit Bug B: OCT+ on LOCKS flashes 'LOCKS 2/6 ENV+' (got '%s')", h1_toast_now());
            h1_encoder(H1_ENC_K1, 10); step_ms(16); /* SQLP_FENV */
            CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_FENV, &lv), "D5B: LOCKS Bank 1 K1 locks FENV");
            tap_btn(H1_BTN_OCTUP); step_ms(16); /* Bank 2: SRC */
            tap_btn(H1_BTN_OCTUP); step_ms(16); /* Bank 3: LFO (WAVE, SPD, DEP, DEST) */
            h1_encoder(H1_ENC_K3, 15); step_ms(16); /* SQLP_LFO_DEP */
            CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_LFO_DEP, &lv), "D5B: LOCKS Bank 3 K3 locks LFO_DEP");
            tap_btn(H1_BTN_OCTUP); step_ms(16); /* Bank 4: TRK (LEVEL, PAN, VERB, ECHO) */
            h1_encoder(H1_ENC_K3, 12); step_ms(16); /* SQLP_SEND_RV */
            CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_SEND_RV, &lv), "D5B: LOCKS Bank 4 K3 locks SEND_RV");
            tap_btn(H1_BTN_OCTUP); step_ms(16); /* Bank 5: MOD (LMODE, CHORUS, SOUND, RETRIG) */
            h1_encoder(H1_ENC_K2, -1); step_ms(16); /* SQLP_CHORUS -> 0 */
            CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CHORUS, &lv) && lv == 0u, "D5B: LOCKS Bank 5 K2 edits CHORUS -> 0");
        } else {
            CHECK(0, "D5B: expected UISQ_TRIG LOCKS mode (got %d)", ui_seq_mode());
        }
    }

    /* 5D: Machine swap clears stale locks AND SQF_LOCK badge (zero ghost dot!) */
    {
        const SeqStep *st0;
        h1_init(44118);
        step_ms(64);
        ep = seq_edit_pat(0);
        clear_pat_steps(ep);
        {
            SeqStep *s0 = seq_step_get_mut(ep, 0, 0);
            s0->flags = SQF_NOTE; s0->notes[0] = 60; s0->vel = 110; s0->len = 4;
        }
        CHECK(seq_lock_set(ep, 0, 0, SQLP_CUTOFF, 30) == 0, "D5D: set cutoff lock on note step");
        CHECK(seq_lock_set(ep, 0, 3, SQLP_DRIVE, 80) == 0, "D5D: set lock-only step 3");
        CHECK((seq_step_get(ep, 0, 0)->flags & SQF_LOCK) != 0u, "D5D: SQF_LOCK set before machine swap");
        seq_track_set_inst(ep, 0, MACH_SNARE, 0);
        seq_commit_pat(0);
        st0 = seq_step_get(seq_live_pat(0), 0, 0);
        CHECK(st0 != 0 && (st0->flags & SQF_NOTE) != 0u && (st0->flags & SQF_LOCK) == 0u,
              "D5D: machine swap keeps note step & clears SQF_LOCK badge (flags=0x%x)", st0 ? st0->flags : 0u);
        CHECK(seq_step_get(seq_live_pat(0), 0, 3) == 0, "D5D: machine swap clears empty lock-only step");
        CHECK(seq_lock_used(seq_live_pat(0)) == 0, "D5D: machine swap leaves 0 stale locks");
    }

    /* 5E: Song v26 dense 128-locked-step round-trip (zero dropped locks!) + v25 lossless upgrade */
    {
        int expect_locks = 0, got_locks = 0;
        memset(song_lens, 0, sizeof song_lens);
        h1_init(44118);
        h1_song_io(mem_rd, mem_wr, song_io_buf);
        ep = seq_edit_pat(0);
        clear_pat_steps(ep);
        /* Build a dense 128-locked-step pattern on Pattern 0:
         *  - Track 0 step 0: chord + micro/cond + ALL 24 param locks
         *  - Track 0 steps 1..15: mono notes + 2 locks each
         *  - Tracks 1..7 steps 0..15: mix of mono notes & lock-only steps, 1..2 locks each -> 128 locked steps! */
        {
            SeqStep *s0 = seq_step_get_mut(ep, 0, 0);
            s0->flags = SQF_NOTE | SQF_SLIDE;
            s0->notes[0] = 48; s0->notes[1] = 52; s0->notes[2] = 55; s0->notes[3] = 59;
            s0->vel = 115; s0->len = 8; s0->micro = -3; s0->cond = 2;
            for (p = 0; p < SQLP_COUNT; p++) {
                uint8_t v = (uint8_t)((p == SQLP_PAN) ? 35 : (p * 3 + 5) % 95);
                if (p == SQLP_FTYPE || p == SQLP_DTYPE) v = 2;
                if (p == SQLP_LFO_WAVE || p == SQLP_LFO_DEST || p == SQLP_LFO_MODE || p == SQLP_CHORUS) v = 1;
                CHECK(seq_lock_set(ep, 0, 0, (uint8_t)p, v) == 0, "D5E: dense step(0,0) param %d", p);
                expect_locks++;
            }
        }
        for (t = 0; t < SQ_NTRK; t++) {
            for (s = 0; s < 16; s++) {
                if (t == 0 && s == 0) continue;
                if ((s & 1) == 0) {
                    SeqStep *stx = seq_step_get_mut(ep, (uint8_t)t, (uint8_t)s);
                    stx->flags = SQF_NOTE;
                    stx->notes[0] = (uint8_t)(48 + t * 2 + (s & 7));
                    stx->vel = 100; stx->len = 4;
                }
                CHECK(seq_lock_set(ep, (uint8_t)t, (uint8_t)s, SQLP_CUTOFF, (uint8_t)((t * 7 + s * 5) % 101)) == 0,
                      "D5E: dense lock1 t=%d s=%d", t, s);
                expect_locks++;
                if ((s & 3) == 0) {
                    CHECK(seq_lock_set(ep, (uint8_t)t, (uint8_t)s, SQLP_PAN, (uint8_t)(20 + s * 4)) == 0,
                          "D5E: dense lock2 t=%d s=%d", t, s);
                    expect_locks++;
                }
            }
        }
        CHECK(seq_lock_used(ep) == 128, "D5E: dense pattern has 128 locked steps");
        seq_commit_pat(0);
        CHECK(seq_song_save(0) == 0, "D5E: dense 128-locked-step Song v26 saves inside SQ_PART_MAX (part0=%d B)", song_lens[0]);
        CHECK(song_lens[0] <= (int)SQ_PART_MAX, "D5E: part 0 fits SQ_PART_MAX (%d <= %d)", song_lens[0], (int)SQ_PART_MAX);

        seq_init();
        CHECK(seq_song_load(0) == 0, "D5E: dense 128-locked-step Song v26 loads cleanly");
        lp = seq_live_pat(0);
        CHECK(seq_lock_used(lp) == 128, "D5E: reloaded dense pattern keeps all 128 locked steps (got %d)", seq_lock_used(lp));
        for (p = 0; p < SQLP_COUNT; p++) {
            uint8_t want = (uint8_t)((p == SQLP_PAN) ? 35 : (p * 3 + 5) % 95);
            if (p == SQLP_FTYPE || p == SQLP_DTYPE) want = 2;
            if (p == SQLP_LFO_WAVE || p == SQLP_LFO_DEST || p == SQLP_LFO_MODE || p == SQLP_CHORUS) want = 1;
            if (seq_lock_get(lp, 0, 0, (uint8_t)p, &lv) && lv == want) got_locks++;
        }
        for (t = 0; t < SQ_NTRK; t++) {
            for (s = 0; s < 16; s++) {
                if (t == 0 && s == 0) continue;
                if (seq_lock_get(lp, (uint8_t)t, (uint8_t)s, SQLP_CUTOFF, &lv) &&
                    lv == (uint8_t)((t * 7 + s * 5) % 101)) got_locks++;
                if ((s & 3) == 0 && seq_lock_get(lp, (uint8_t)t, (uint8_t)s, SQLP_PAN, &lv) &&
                    lv == (uint8_t)(20 + s * 4)) got_locks++;
            }
        }
        CHECK(got_locks == expect_locks, "D5E: zero dropped locks on 128-step Song v26 round-trip (%d/%d)", got_locks, expect_locks);
        {
            const SeqStep *s0 = seq_step_get(lp, 0, 0);
            CHECK(s0 && s0->notes[0] == 48 && s0->notes[3] == 59 && s0->micro == -3 && s0->cond == 2,
                  "D5E: chord + micro + cond preserved in Song v26");
        }
    }

    /* 5F: Hold REC + EDIT toggles MOTION REC ON/OFF; Hold REC + LFO clears track motion with UNDO */
    {
        int had_note;
        h1_init(44118);
        step_ms(64);
        ep = seq_edit_pat(0);
        clear_pat_steps(ep);
        {
            SeqStep *s0 = seq_step_get_mut(ep, 0, 0);
            s0->flags = SQF_NOTE; s0->notes[0] = 60; s0->vel = 112; s0->len = 5; s0->micro = 2; s0->cond = 1;
        }
        seq_lock_set(ep, 0, 0, SQLP_CUTOFF, 22);
        seq_lock_set(ep, 0, 2, SQLP_DRIVE, 77); /* lock-only step */
        seq_commit_pat(0);

        tap_btn(H1_BTN_SEQ);
        tap_btn(H1_BTN_PLAY);
        tap_btn(H1_BTN_REC); /* enter LIVE REC */
        CHECK(ui_seq_rec() == 2 && ui_seq_motion_rec() == 1, "D5F: LIVE REC enters with MOTION REC ON");

        /* Hold REC + tap EDIT -> toggles MOTION REC OFF, releasing REC keeps LIVE REC active! */
        h1_button(H1_BTN_REC, 1); step_ms(32);
        tap_btn(H1_BTN_EDIT);
        CHECK(ui_seq_motion_rec() == 0, "D5F: Hold REC+EDIT turns MOTION REC OFF");
        CHECK(strcmp(h1_toast_now(), "MOTION REC OFF") == 0, "D5F: toast 'MOTION REC OFF' (got '%s')", h1_toast_now());
        h1_button(H1_BTN_REC, 0); step_ms(32);
        CHECK(ui_seq_rec() == 2 && ui_seq_motion_rec() == 0,
              "D5F: releasing REC after combo keeps LIVE REC active & MOTION OFF (rec=%d mot=%d)",
              ui_seq_rec(), ui_seq_motion_rec());
        dump_ppm(outdir, "c4_no_mot");

        /* Also capture HOME with NO MOT indicator */
        tap_btn(H1_BTN_HOME);
        dump_ppm(outdir, "c4_home_no_mot");
        /* With MOTION REC OFF, turning K1 adjusts live track without writing a P-lock! */
        {
            int before_lk = seq_lock_used(seq_live_pat(0));
            h1_encoder(H1_ENC_K1, 4); step_ms(32);
            CHECK(seq_lock_used(seq_live_pat(0)) == before_lk,
                  "D5F: knob tweak with MOTION REC OFF does NOT write new P-locks (%d -> %d)",
                  before_lk, seq_lock_used(seq_live_pat(0)));
        }
        /* Keys STILL record notes while MOTION REC OFF! */
        tap_btn(H1_BTN_SEQ);
        h1_key(WKEY[4], 1); step_ms(64); h1_key(WKEY[4], 0); step_ms(32);
        {
            int notes_n = 0;
            for (s = 0; s < 16; s++) {
                const SeqStep *stx = seq_step_get(seq_live_pat(0), 0, (uint8_t)s);
                if (stx && (stx->flags & SQF_NOTE)) notes_n++;
            }
            CHECK(notes_n >= 1, "D5F: keys still record notes with MOTION REC OFF (notes=%d)", notes_n);
        }

        /* Hold REC + tap LFO -> 1-tap Track Motion Clear (keeps notes/vel/len/micro/cond, wipes locks & lock-only steps, pushes UNDO!) */
        h1_button(H1_BTN_REC, 1); step_ms(32);
        tap_btn(H1_BTN_LFO);
        CHECK(strcmp(h1_toast_now(), "MOTION CLEARED") == 0,
              "D5F: Hold REC+LFO flashes 'MOTION CLEARED' (got '%s')", h1_toast_now());
        h1_button(H1_BTN_REC, 0); step_ms(32);
        CHECK(ui_seq_rec() == 2, "D5F: releasing REC after Hold REC+LFO keeps LIVE REC active (rec=%d)", ui_seq_rec());
        lp = seq_live_pat(0);
        had_note = (seq_step_get(lp, 0, 0) != 0 && (seq_step_get(lp, 0, 0)->flags & SQF_NOTE) != 0u &&
                    seq_step_get(lp, 0, 0)->vel == 112 && seq_step_get(lp, 0, 0)->len == 5 &&
                    seq_step_get(lp, 0, 0)->micro == 2 && seq_step_get(lp, 0, 0)->cond == 1);
        CHECK(had_note, "D5F: Hold REC+LFO preserves step 0 note/vel/len/micro/cond");
        CHECK(!seq_lock_get(lp, 0, 0, SQLP_CUTOFF, &lv) && (seq_step_get(lp, 0, 0)->flags & SQF_LOCK) == 0u,
              "D5F: Hold REC+LFO clears step 0 cutoff lock & SQF_LOCK badge");
        CHECK(seq_step_get(lp, 0, 2) == 0, "D5F: Hold REC+LFO removes empty lock-only step 2");

        /* UNDO restores all cleared track motion! (seq_undo_pop returns 1 on success) */
        CHECK(seq_undo_pop(0) == 1, "D5F: UNDO succeeds after Hold REC+LFO");
        seq_commit_pat(0);
        lp = seq_live_pat(0);
        CHECK(seq_lock_get(lp, 0, 0, SQLP_CUTOFF, &lv) && lv == 22 &&
              seq_lock_get(lp, 0, 2, SQLP_DRIVE, &lv) && lv == 77,
              "D5F: UNDO restores all cleared P-locks & lock-only step 2");

        /* Second Hold REC + EDIT turns MOTION REC back ON */
        h1_button(H1_BTN_REC, 1); step_ms(32);
        tap_btn(H1_BTN_EDIT);
        h1_button(H1_BTN_REC, 0); step_ms(32);
        CHECK(ui_seq_motion_rec() == 1 && ui_seq_rec() == 2, "D5F: second Hold REC+EDIT turns MOTION REC ON");
        tap_btn(H1_BTN_PLAY);
    }
}

int main(int argc, char **argv)
{
    const char *outdir = argc > 1 ? argv[1] : 0;
    test_d1_bass_revert_and_v27_migration();
    test_d2_hats_and_drive_sweep();
    test_d3_juno_names_and_12_cats(outdir);
    test_d4_hysteresis_and_musical_steal();
    test_d5_plocks_song_v26_and_motion(outdir);
    printf("v08_c4: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
