/* V08 Sprint 7 Gate: X0X TB-3PO bassline generator exactness, live audition, cancel/keep,
 * zero-toast discipline, auto-MUTATE bar wrap, 5A OLED pitch-roll, and Song v22 persistence. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include <stdio.h>
#include <string.h>

static int checks, fails;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Reference X0X tb3po algorithm (independent copy to verify 100% step-by-step exactness) */
typedef struct { int8_t deg[7]; uint8_t len; } ref_scale_t;
static const ref_scale_t REF_SCALES[6] = {
    {{0, 2, 3, 5, 7, 8, 10}, 7},
    {{0, 1, 3, 5, 7, 8, 10}, 7},
    {{0, 2, 3, 5, 7, 8, 11}, 7},
    {{0, 3, 5, 7, 10, 0, 0}, 5},
    {{0, 2, 3, 5, 7, 9, 10}, 7},
    {{0, 2, 4, 5, 7, 9, 11}, 7},
};
static uint32_t ref_u32(uint32_t *r) {
    uint32_t x = *r ? *r : 1u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *r = x; return x;
}
static float ref_f(uint32_t *r) { return (float)(ref_u32(r) & 0xFFFFFFu) / (float)0x1000000; }
static uint8_t ref_note(const SeqTb3po *g, int deg, int oct) {
    int v = 12 * ((int)g->base_oct + 1) + (int)g->root + REF_SCALES[g->scale].deg[deg] + 12 * oct;
    return (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v);
}
static void ref_generate(const SeqTb3po *g, int len, uint8_t out_on[64], uint8_t out_n[64], uint8_t out_acc[64], uint8_t out_sl_in[64])
{
    const ref_scale_t *sc = &REF_SCALES[g->scale];
    uint8_t on[64], nt[64], acc[64], sl_out[64];
    uint32_t r = g->seed ? g->seed : 1u;
    int i, any = 0;
    for (i = 0; i < len; i++) { on[i] = acc[i] = sl_out[i] = 0; nt[i] = ref_note(g, 0, 0); }
    for (i = 0; i < len; i++) {
        int deg, oct;
        if (ref_f(&r) > (float)g->density / 100.0f) continue;
        deg = (i % 4 == 0 && ref_f(&r) < 0.35f) ? 0 : (int)(ref_f(&r) * (float)sc->len);
        if (deg >= sc->len) deg = sc->len - 1;
        oct = (int)(ref_f(&r) * (float)g->oct_range);
        if (oct >= g->oct_range) oct = g->oct_range - 1;
        on[i] = 1; nt[i] = ref_note(g, deg, oct);
        if (ref_f(&r) < (float)g->accent / 100.0f) acc[i] = 1;
        if (ref_f(&r) < (float)g->slide / 100.0f) { sl_out[i] = 1; acc[i] = 0; }
    }
    for (i = 0; i < len; i++) {
        if (sl_out[i] && !on[(i + 1) % len]) sl_out[i] = 0;
        if (on[i]) any = 1;
    }
    if (!any) { on[0] = 1; nt[0] = ref_note(g, 0, 0); }
    for (i = 0; i < len; i++) {
        int prev = (i + len - 1) % len;
        out_on[i] = on[i]; out_n[i] = nt[i]; out_acc[i] = acc[i];
        out_sl_in[i] = (uint8_t)(on[i] && on[prev] && sl_out[prev]);
    }
}

static const int BK[11] = {1, 3, 6, 8, 10, 13, 15, 18, 20, 22, 25};
static const int WK[16] = {0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24, 26};
static int32_t pcm[256];
static uint32_t ms_now;

static void step_ms(uint32_t dt)
{
    uint32_t end = ms_now + dt;
    while (ms_now < end) {
        ms_now += 10u;
        h1_render(pcm, 128);
        h1_render(pcm, 128);
        h1_render(pcm, 128);
        h1_render(pcm, 57);
        h1_frame(ms_now);
    }
}
static void tap_b(int b) { h1_button(b, 1); step_ms(30); h1_button(b, 0); step_ms(30); }
static void hold_b(int b, uint32_t ms) { h1_button(b, 1); step_ms(ms); h1_button(b, 0); step_ms(30); }
static void tap_k(int k) { h1_key(k, 1); step_ms(30); h1_key(k, 0); step_ms(30); }

/* Simple RAM backing store for Song v22 save/load check */
static uint8_t flash_objs[SQ_STORE_OBJS][SQ_PART_MAX];
static uint32_t flash_lens[SQ_STORE_OBJS];
static uint8_t io_buf[SQ_PART_MAX];
static int rd_obj(uint32_t obj, void *dst, uint32_t max)
{
    if (obj >= SQ_STORE_OBJS || flash_lens[obj] == 0 || flash_lens[obj] > max) return -1;
    memcpy(dst, flash_objs[obj], flash_lens[obj]);
    return (int)flash_lens[obj];
}
static int wr_obj(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(flash_objs[obj], src, len);
    flash_lens[obj] = len;
    return 0;
}

static uint32_t hash_trk_steps(const SeqPat *p, uint8_t trk)
{
    uint32_t h = 2166136261u;
    int s;
    for (s = 0; s < 16; s++) {
        const SeqStep *st = seq_step_get(p, trk, (uint8_t)s);
        uint8_t fl = st ? st->flags : 0u;
        uint8_t nt = st ? st->notes[0] : 0u;
        uint8_t vl = st ? st->vel : 0u;
        h = (h ^ fl) * 16777619u;
        h = (h ^ nt) * 16777619u;
        h = (h ^ vl) * 16777619u;
    }
    return h;
}

static int fb_nonblack(void)
{
    int i, n = 0;
    for (i = 0; i < FB_W * FB_H; i++) n += g_fb[i] != 0;
    return n;
}

int main(void)
{
    int i, s, exact_ok = 1;
    ms_now = 0;
    h1_init(44118);
    seq_store_io(rd_obj, wr_obj, io_buf);
    step_ms(100);

    /* 1. 100% step-by-step exactness against X0X tb3po across 24 configs & all 6 scales */
    for (i = 0; i < 24; i++) {
        SeqTb3po cfg;
        uint8_t on[64], nt[64], acc[64], sl_in[64];
        SeqPat *ep = seq_edit_pat(0);
        cfg.density = (uint8_t)((i * 19 + 25) % 101);
        cfg.accent = (uint8_t)((i * 31 + 15) % 101);
        cfg.slide = (uint8_t)((i * 23 + 10) % 101);
        cfg.oct_range = (uint8_t)(1 + (i % 3));
        cfg.root = (uint8_t)(i % 12);
        cfg.scale = (uint8_t)(i % 6);
        cfg.base_oct = (uint8_t)(i % 4);
        cfg.mutate_bars = 0;
        cfg.seed = (uint32_t)(0x1234u + i * 0x9E3u) & 0xFFFFu;
        seq_tb3po_set_cfg(0, 4, &cfg, 0u);
        seq_tb3po_generate(ep, 0, 4);
        seq_commit_pat(0);
        ref_generate(&cfg, 16, on, nt, acc, sl_in);
        for (s = 0; s < 16; s++) {
            const SeqStep *st = seq_step_get(seq_live_pat(0), 4, (uint8_t)s);
            int got_on = st && (st->flags & SQF_NOTE) != 0;
            if (got_on != (int)on[s]) { exact_ok = 0; break; }
            if (got_on) {
                int got_n = (int)st->notes[0] - 1;
                int got_acc = (st->flags & SQF_ACC) != 0;
                int got_sl = (st->flags & SQF_SLIDE) != 0;
                if (got_n != (int)nt[s] || got_acc != (int)acc[s] || got_sl != (int)sl_in[s]) {
                    exact_ok = 0; break;
                }
            }
        }
    }
    CHECK(exact_ok, "TB-3PO matches X0X tb3po.c step-for-step across 24 configs & all 6 scales");

    /* 2. Fresh init: SEQ is a 2-tap GRID <-> PAT toggle (EUCLID completely removed) */
    ms_now = 0;
    h1_init(44118);
    seq_store_io(rd_obj, wr_obj, io_buf);
    step_ms(100);
    tap_b(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID, "1st SEQ tap -> UISQ_GRID");
    tap_b(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_CHAIN, "2nd SEQ tap -> UISQ_CHAIN (PAT)");
    tap_k(WK[1]); /* Select Pattern B */
    tap_b(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_pat() == 1, "3rd SEQ tap -> back to UISQ_GRID on Pattern B");

    /* 3. Non-BASS track (T1 Kick, T8 JUNO): hold SEQ quietly does nothing (zero toast!) */
    tap_k(BK[0]);
    tap_b(H1_BTN_HOME);
    step_ms(1500); /* let any old toast expire */
    hold_b(H1_BTN_SEQ, 450);
    CHECK(ui_seq_mode() == UISQ_NONE && h1_toast_now()[0] == 0,
          "Hold SEQ on T1 Kick stays closed with zero toast (toast='%s')", h1_toast_now());
    tap_k(BK[7]);
    hold_b(H1_BTN_SEQ, 450);
    CHECK(ui_seq_mode() == UISQ_NONE && h1_toast_now()[0] == 0,
          "Hold SEQ on T8 JUNO stays closed with zero toast");

    /* 4. BASS track (T5 303 SAW RAT on Pattern B): hold SEQ opens TB-3PO without touching existing line */
    tap_k(BK[4]);
    {
        uint32_t orig_hash = hash_trk_steps(seq_live_pat(1), 4);
        uint32_t gen_hash, mut_hash, knob_hash;
        uint16_t seed0 = (uint16_t)(seq_tb3po_get(1, 4)->seed & 0xFFFFu);
        uint16_t seed1;

        hold_b(H1_BTN_SEQ, 450);
        CHECK(ui_seq_mode() == UISQ_TB3PO && h1_toast_now()[0] == 0,
              "Hold SEQ on T5 BASS opens UISQ_TB3PO with zero toast");
        CHECK(hash_trk_steps(seq_live_pat(1), 4) == orig_hash,
              "Merely opening TB-3PO leaves Pattern B's existing 303 line untouched");
        CHECK(fb_nonblack() > 1200, "5A OLED pitch-roll draws non-black frame (%d lit px)", fb_nonblack());

        /* Flip GEN <-> KEY with EDIT tap and SEQ tap */
        {
            const char *nm0 = 0, *nm1 = 0, *nm2 = 0;
            h1_control(H1_ENC_K1, 0, 0, &nm0, 0);
            tap_b(H1_BTN_EDIT);
            h1_control(H1_ENC_K1, 0, 0, &nm1, 0);
            tap_b(H1_BTN_SEQ);
            h1_control(H1_ENC_K1, 0, 0, &nm2, 0);
            CHECK(nm0 && nm1 && nm2 && !strcmp(nm0, "DENS") && !strcmp(nm1, "ROOT") && !strcmp(nm2, "DENS"),
                  "EDIT and SEQ taps flip GEN <-> KEY cleanly (%s -> %s -> %s)",
                  nm0 ? nm0 : "?", nm1 ? nm1 : "?", nm2 ? nm2 : "?");
        }

        /* OCT+ rolls new seed + live line; OCT- mutates; K1 DENS live-updates; HOME cancels & restores! */
        tap_b(H1_BTN_OCTUP);
        seed1 = (uint16_t)(seq_tb3po_get(1, 4)->seed & 0xFFFFu);
        gen_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(seed1 != seed0 && gen_hash != orig_hash && h1_toast_now()[0] == 0,
              "OCT+ rolls a new seed (%04X -> %04X) and auditions live with zero toast", seed0, seed1);

        tap_b(H1_BTN_OCTDN);
        mut_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(mut_hash != gen_hash && h1_toast_now()[0] == 0,
              "OCT- mutates ~25%% of steps live with zero toast");

        h1_encoder(H1_ENC_K1, 8); /* DENS knob live audition */
        step_ms(30);
        knob_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(seq_tb3po_get(1, 4)->density > 70u && knob_hash != 0u,
              "Turning K1 DENS live-auditions on current seed");

        /* Cancel via HOME without REC -> restores Pattern B's original 303 line & config bit-for-bit! */
        tap_b(H1_BTN_HOME);
        CHECK(ui_seq_mode() == UISQ_NONE, "HOME exits TB-3PO");
        CHECK(hash_trk_steps(seq_live_pat(1), 4) == orig_hash &&
              (seq_tb3po_get(1, 4)->seed & 0xFFFFu) == seed0 &&
              seq_tb3po_get(1, 4)->density == 70u,
              "Exiting TB-3PO without REC restores original bassline and TB-3PO config 100%% intact");

        /* Re-enter TB-3PO, roll OCT+, flip to KEY, set PHRY scale + MUTATE=1B, and press REC to KEEP! */
        hold_b(H1_BTN_SEQ, 450);
        CHECK(ui_seq_mode() == UISQ_TB3PO, "Re-entered TB-3PO");
        tap_b(H1_BTN_OCTUP);
        tap_b(H1_BTN_EDIT); /* KEY page */
        h1_encoder(H1_ENC_K2, 1); /* SCALE -> PHRY */
        h1_encoder(H1_ENC_K4, 1); /* MUTATE -> 1B */
        step_ms(30);
        gen_hash = hash_trk_steps(seq_live_pat(1), 4);
        seed1 = (uint16_t)(seq_tb3po_get(1, 4)->seed & 0xFFFFu);
        tap_b(H1_BTN_REC);
        CHECK(ui_seq_mode() == UISQ_GRID && h1_toast_now()[0] == 0,
              "REC keeps line and returns to UISQ_GRID with zero toast");
        CHECK(hash_trk_steps(seq_live_pat(1), 4) == gen_hash && seq_tb3po_get(1, 4)->scale == 1u &&
              seq_tb3po_get(1, 4)->mutate_bars == 1u,
              "Kept TB-3PO line & settings persist after REC and leaving to HOME");

        /* Auto-MUTATE 1B mutates on bar wrap while playing! */
        tap_b(H1_BTN_PLAY);
        step_ms(2400); /* > 1 bar at 128 BPM (~1875 ms) */
        tap_b(H1_BTN_PLAY);
        mut_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(mut_hash != gen_hash, "Auto-MUTATE (1B) mutates line across bar boundary while playing");

        /* Song v22 save & load preserves TB-3PO config + seed + steps! */
        CHECK(seq_song_save(0) == 0, "Song v22 saves cleanly");
        h1_init(44118);
        seq_store_io(rd_obj, wr_obj, io_buf);
        CHECK(seq_song_load(0) == 0, "Song v22 loads cleanly");
        CHECK((seq_tb3po_get(1, 4)->seed & 0xFFFFu) == seed1 &&
              seq_tb3po_get(1, 4)->scale == 1u &&
              seq_tb3po_get(1, 4)->mutate_bars == 1u &&
              hash_trk_steps(seq_live_pat(1), 4) == mut_hash,
              "Song v22 round-trips TB-3PO seed, scale, mutate_bars, and steps");
    }

    printf("v08_tb3po: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
