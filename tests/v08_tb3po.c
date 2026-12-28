/* V08 Sprint 8 Gate: X0X TB-3PO upstream exactness + 16-rank zero-dead-zone DENS, live-commit
 * on HOME/SEQ (MUTATE OFF stays OFF), REC / EDIT+OCT- surgical Undo/Redo, live header preset cue,
 * zero-toast discipline, auto-MUTATE bar wrap, 5A OLED pitch-roll, and Song v22 persistence. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../third_party/x0x/tb3po.h"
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

static const int BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static const int WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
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

    /* 1A. Upstream third_party/x0x/tb3po.c remains 100% untouched & step-exact across 24 configs & all 6 scales */
    for (i = 0; i < 24; i++) {
        SeqTb3po cfg;
        tb3po_part_t raw;
        uint8_t on[64], nt[64], acc[64], sl_in[64];
        memset(&raw, 0, sizeof(raw));
        cfg.density = (uint8_t)((i * 19 + 25) % 101);
        cfg.accent = (uint8_t)((i * 31 + 15) % 101);
        cfg.slide = (uint8_t)((i * 23 + 10) % 101);
        cfg.oct_range = (uint8_t)(1 + (i % 3));
        cfg.root = (uint8_t)(i % 12);
        cfg.scale = (uint8_t)(i % 6);
        cfg.base_oct = (uint8_t)(i % 4);
        cfg.mutate_bars = 0;
        cfg.seed = (uint32_t)(0x1234u + i * 0x9E3u) & 0xFFFFu;
        raw.len = 16;
        memcpy(&raw.gen, &cfg, sizeof(raw.gen));
        tb3po_generate(&raw);
        ref_generate(&cfg, 16, on, nt, acc, sl_in);
        for (s = 0; s < 16; s++) {
            int prev = (s + 15) % 16;
            int got_on = tb3po_gate(&raw.step[s]) != TB3PO_REST;
            int prev_on = tb3po_gate(&raw.step[prev]) != TB3PO_REST;
            int got_sl = got_on && prev_on && ((raw.step[prev].flags & TB3PO_SLIDE) != 0u);
            if (got_on != (int)on[s]) { exact_ok = 0; break; }
            if (got_on) {
                int got_n = (int)raw.step[s].note;
                int got_acc = (raw.step[s].flags & TB3PO_ACCENT) != 0;
                if (got_n != (int)nt[s] || got_acc != (int)acc[s] || got_sl != (int)sl_in[s]) {
                    exact_ok = 0; break;
                }
            }
        }
    }
    CHECK(exact_ok, "Untouched third_party/x0x/tb3po.c matches upstream step-for-step across 24 configs & all 6 scales");

    /* 1B. Sprint 8 16-rank stratified DENS: 0..16 active notes with ZERO dead clicks & stable pitches */
    {
        int zero_dead_ok = 1, pitch_stable_ok = 1;
        uint8_t seen_pitch[16];
        memset(seen_pitch, 0, sizeof(seen_pitch));
        ms_now = 0;
        h1_init(44118);
        seq_store_io(rd_obj, wr_obj, io_buf);
        step_ms(100);
        tap_k(BK[4]);
        hold_b(H1_BTN_SEQ, 450);
        h1_control_set(H1_ENC_K1, 0);
        step_ms(20);
        for (i = 0; i <= 16; i++) {
            int cnt = 0;
            const SeqPat *lp = seq_live_pat(0);
            for (s = 0; s < 16; s++) {
                const SeqStep *st_s = seq_step_get(lp, 4, (uint8_t)s);
                if (st_s && (st_s->flags & SQF_NOTE) && st_s->notes[0]) {
                    cnt++;
                    if (seen_pitch[s] && seen_pitch[s] != st_s->notes[0]) pitch_stable_ok = 0;
                    seen_pitch[s] = st_s->notes[0];
                }
            }
            if (cnt != i) zero_dead_ok = 0;
            if (i < 16) {
                h1_encoder(H1_ENC_K1, 1);
                step_ms(60); /* > 55 ms so accel stays 1x single-detent */
            }
        }
        CHECK(zero_dead_ok, "Turning K1 DENS 16 single detents steps 0 -> 1 -> 2 ... -> 16 notes with ZERO dead clicks");
        CHECK(pitch_stable_ok, "Turning K1 DENS never scrambles pitches of already-active steps");
    }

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

    /* 4. BASS track (T5 303 SAW RAT on Pattern B): live-commit, EDIT flip, SEQ -> GRID, REC/EDIT+OCT- Undo, live header cue */
    tap_k(BK[4]);
    {
        uint32_t orig_hash = hash_trk_steps(seq_live_pat(1), 4);
        uint32_t gen_hash, mut_hash;
        uint16_t seed0 = (uint16_t)(seq_tb3po_get(1, 4)->seed & 0xFFFFu);
        uint16_t seed1;

        hold_b(H1_BTN_SEQ, 450);
        CHECK(ui_seq_mode() == UISQ_TB3PO && h1_toast_now()[0] == 0,
              "Hold SEQ on T5 BASS opens UISQ_TB3PO with zero toast");
        CHECK(hash_trk_steps(seq_live_pat(1), 4) == orig_hash,
              "Merely opening TB-3PO leaves Pattern B's existing 303 line untouched");
        CHECK(fb_nonblack() > 1200, "5A OLED pitch-roll draws non-black frame (%d lit px)", fb_nonblack());

        /* EDIT tap flips GEN <-> KEY; SEQ tap exits straight back to UISQ_GRID */
        {
            const char *nm0 = 0, *nm1 = 0, *nm2 = 0;
            h1_control(H1_ENC_K1, 0, 0, &nm0, 0);
            tap_b(H1_BTN_EDIT);
            h1_control(H1_ENC_K1, 0, 0, &nm1, 0);
            tap_b(H1_BTN_EDIT);
            h1_control(H1_ENC_K1, 0, 0, &nm2, 0);
            CHECK(nm0 && nm1 && nm2 && !strcmp(nm0, "DENS") && !strcmp(nm1, "ROOT") && !strcmp(nm2, "DENS"),
                  "EDIT tap flips GEN <-> KEY cleanly (%s -> %s -> %s)",
                  nm0 ? nm0 : "?", nm1 ? nm1 : "?", nm2 ? nm2 : "?");
            /* Exact Sprint 9 SEQ cycle: Hold SEQ -> GEN, Tap SEQ -> KEY, Tap SEQ -> GEN, Hold SEQ -> SEQ GRID */
            tap_b(H1_BTN_SEQ);
            h1_control(H1_ENC_K1, 0, 0, &nm1, 0);
            tap_b(H1_BTN_SEQ);
            h1_control(H1_ENC_K1, 0, 0, &nm2, 0);
            CHECK(ui_seq_mode() == UISQ_TB3PO && nm1 && nm2 && !strcmp(nm1, "ROOT") && !strcmp(nm2, "DENS"),
                  "SEQ tap inside TB-3PO toggles GEN <-> KEY (%s -> %s)",
                  nm1 ? nm1 : "?", nm2 ? nm2 : "?");
            hold_b(H1_BTN_SEQ, 450);
            CHECK(ui_seq_mode() == UISQ_GRID, "Hold SEQ inside TB-3PO exits back to UISQ_GRID");
            hold_b(H1_BTN_SEQ, 450);
            CHECK(ui_seq_mode() == UISQ_TB3PO, "Hold SEQ re-enters UISQ_TB3PO on GEN from GRID");
        }

        /* Live bass preset cue in top-right header updates on ALGORITHM turn with zero toast */
        {
            uint8_t fb_before[FB_W * 24], prev_algo = seq_live_pat(1)->trk[4].algo;
            int hdr_diff = 0;
            memcpy(fb_before, g_fb, sizeof(fb_before));
            h1_encoder(H1_ENC_ALGO, 1);
            step_ms(30);
            for (i = 0; i < (int)sizeof(fb_before); i++) hdr_diff += fb_before[i] != g_fb[i];
            CHECK(seq_live_pat(1)->trk[4].algo == (uint8_t)((prev_algo + 1u) % NALGOS(MACH_BASS)) &&
                  hdr_diff > 20 && h1_toast_now()[0] == 0,
                  "Turning ALGORITHM inside TB-3PO updates header preset name live (%d px changed) with zero toast", hdr_diff);
            h1_encoder(H1_ENC_ALGO, -1);
            step_ms(30);
        }

        /* OCT+ rolls new seed; OCT- mutates; REC undoes (and redoes!) surgically; EDIT+OCT- also undoes */
        tap_b(H1_BTN_OCTUP);
        seed1 = (uint16_t)(seq_tb3po_get(1, 4)->seed & 0xFFFFu);
        gen_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(seed1 != seed0 && gen_hash != orig_hash && h1_toast_now()[0] == 0,
              "OCT+ rolls a new seed (%04X -> %04X) and commits live with zero toast", seed0, seed1);

        tap_b(H1_BTN_OCTDN);
        mut_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(mut_hash != gen_hash && h1_toast_now()[0] == 0,
              "OCT- mutates ~25%% of steps live with zero toast");

        /* REC tap inside TB-3PO undoes mutation while staying in TB-3PO; 2nd REC tap redoes! */
        tap_b(H1_BTN_REC);
        CHECK(ui_seq_mode() == UISQ_TB3PO && hash_trk_steps(seq_live_pat(1), 4) == gen_hash && h1_toast_now()[0] == 0,
              "REC inside TB-3PO undoes last OCT- mutate back to pre-mutate line with zero toast");
        tap_b(H1_BTN_REC);
        CHECK(ui_seq_mode() == UISQ_TB3PO && hash_trk_steps(seq_live_pat(1), 4) == mut_hash,
              "2nd REC tap toggles redo back to mutated line");

        /* Hold EDIT + OCT- also undoes without flipping GEN <-> KEY on EDIT release */
        {
            const char *nm_after = 0;
            h1_button(H1_BTN_EDIT, 1); step_ms(20);
            tap_b(H1_BTN_OCTDN);
            h1_button(H1_BTN_EDIT, 0); step_ms(30);
            h1_control(H1_ENC_K1, 0, 0, &nm_after, 0);
            CHECK(hash_trk_steps(seq_live_pat(1), 4) == gen_hash && nm_after && !strcmp(nm_after, "DENS"),
                  "Hold EDIT + OCT- undoes cleanly without flipping GEN <-> KEY");
        }

        /* Going HOME keeps the generated line, allows CUTOFF tone tweak, and surgical Undo preserves CUTOFF! */
        tap_b(H1_BTN_OCTDN); /* mutate -> mut_hash */
        tap_b(H1_BTN_HOME);
        CHECK(ui_seq_mode() == UISQ_NONE && hash_trk_steps(seq_live_pat(1), 4) == mut_hash,
              "Going HOME from TB-3PO keeps the generated bassline live (never wipes it!)");
        h1_control_set(H1_ENC_K1, 77); /* tweak T5 CUTOFF on HOME */
        step_ms(20);
        hold_b(H1_BTN_SEQ, 450);
        CHECK(ui_seq_mode() == UISQ_TB3PO, "Hold SEQ from HOME pops straight back into TB-3PO");
        tap_b(H1_BTN_REC); /* Undo mutation back to gen_hash */
        CHECK(hash_trk_steps(seq_live_pat(1), 4) == gen_hash && seq_live_pat(1)->trk[4].strip.src[0] == 77u,
              "Surgical TB-3PO Undo restores prior bassline while preserving HOME CUTOFF=77 tone tweak!");

        /* Regression check for Step 3D: turning MUTATE ON (1B), exiting, then turning MUTATE OFF stays OFF! */
        tap_b(H1_BTN_EDIT); /* KEY page */
        h1_encoder(H1_ENC_K2, 1); /* SCALE -> PHRY */
        h1_encoder(H1_ENC_K4, 1); /* MUTATE -> 1B */
        step_ms(30);
        gen_hash = hash_trk_steps(seq_live_pat(1), 4);
        seed1 = (uint16_t)(seq_tb3po_get(1, 4)->seed & 0xFFFFu);
        hold_b(H1_BTN_SEQ, 450);
        CHECK(ui_seq_mode() == UISQ_GRID && seq_tb3po_get(1, 4)->mutate_bars == 1u,
              "Hold SEQ exits to GRID keeping MUTATE=1B");

        /* Auto-MUTATE 1B mutates on bar wrap while playing! */
        tap_b(H1_BTN_PLAY);
        step_ms(2400); /* > 1 bar at 128 BPM (~1875 ms) */
        tap_b(H1_BTN_PLAY);
        mut_hash = hash_trk_steps(seq_live_pat(1), 4);
        CHECK(mut_hash != gen_hash, "Auto-MUTATE (1B) mutates line across bar boundary while playing");

        /* Now re-enter TB-3PO, turn MUTATE OFF (0), exit via HOME -> stays OFF! */
        hold_b(H1_BTN_SEQ, 450);
        tap_b(H1_BTN_EDIT); /* KEY page */
        h1_encoder(H1_ENC_K4, -1); /* MUTATE -> OFF */
        step_ms(30);
        tap_b(H1_BTN_HOME);
        CHECK(seq_tb3po_get(1, 4)->mutate_bars == 0u,
              "Turning MUTATE OFF and leaving via HOME keeps MUTATE OFF (fixes Step 3D sticky-MUTATE bug!)");
        tap_b(H1_BTN_PLAY);
        step_ms(2400);
        tap_b(H1_BTN_PLAY);
        CHECK(hash_trk_steps(seq_live_pat(1), 4) == mut_hash,
              "With MUTATE OFF, playing across bar boundary does not mutate the bassline");

        /* Song v22 save & load preserves TB-3PO config + STYLE + seed + steps, plus Sprint 9 STYLE + KEYS + LIVE REC checks! */
        hold_b(H1_BTN_SEQ, 450);
        h1_encoder(H1_ENC_K4, 2); /* STYLE -> FUNK (2) on GEN K4 */
        step_ms(30);
        mut_hash = hash_trk_steps(seq_live_pat(1), 4);
        tap_b(H1_BTN_SEQ); /* KEY page */
        h1_encoder(H1_ENC_K4, 2); /* MUTATE -> 2B for non-zero persistence check */
        step_ms(30);
        hold_b(H1_BTN_SEQ, 450);
        CHECK(seq_song_save(0) == 0, "Song v22 saves cleanly with STYLE=FUNK");
        h1_init(44118);
        seq_store_io(rd_obj, wr_obj, io_buf);
        CHECK(seq_song_load(0) == 0, "Song v22 loads cleanly");
        CHECK((seq_tb3po_get(1, 4)->seed & 0xFFFFu) == seed1 &&
              seq_tb3po_get(1, 4)->scale == 1u &&
              seq_tb3po_get(1, 4)->mutate_bars == 2u &&
              seq_tb3po_get_style(1, 4) == TB3PO_STYLE_FUNK &&
              hash_trk_steps(seq_live_pat(1), 4) == mut_hash,
              "Song v22 round-trips TB-3PO seed, scale, STYLE=FUNK, mutate_bars, and steps");

        /* Sprint 10: KEYS on SEL 2nd press (TRACKS | KEYS), ARP pure on ARP, ALGO changes preset, and syncs TB-3PO ROOT/SCALE */
        tap_b(H1_BTN_HOME);
        tap_k(BK[7]); /* T8 JUNO */
        tap_b(H1_BTN_ARP);
        CHECK(ui_page() == PG_ARP, "ARP tap 1 opens pure PG_ARP");
        tap_b(H1_BTN_ARP);
        CHECK(ui_page() == PG_HOME, "ARP tap 2 returns to PG_HOME");
        tap_b(H1_BTN_SEL);
        CHECK(ui_seq_mode() == UISQ_TRACKS, "SEL tap 1 opens TRACKS");
        tap_b(H1_BTN_SEL);
        CHECK(ui_page() == PG_KEYS && ui_seq_mode() == UISQ_NONE && !st.chromatic && st.active_trk == 7u,
              "SEL tap 2 opens PG_KEYS (TRACKS | KEYS)");
        {
            uint8_t p_cur = (uint8_t)ui_seq_pat();
            uint8_t was_algo = seq_live_pat(p_cur)->trk[7].algo;
            h1_encoder(H1_ENC_ALGO, 1);
            step_ms(20);
            CHECK(seq_live_pat(p_cur)->trk[7].algo != was_algo && !st.chromatic,
                  "Turning ALGO on PG_KEYS changes track preset instead of hijacking CHRM!");
        }
        h1_encoder(H1_ENC_K1, 5); /* ROOT -> F (5) */
        h1_encoder(H1_ENC_K2, 2); /* SCALE -> MINOR (2 -> TB3PO MIN 0) */
        step_ms(20);
        CHECK(seq_tb3po_get(ui_seq_pat(), 4)->root == 5u && seq_tb3po_get(ui_seq_pat(), 4)->scale == 0u,
              "Changing global KEYS ROOT/SCALE syncs TB-3PO ROOT=F SCALE=MIN");

        /* Sprint 10: TB-3PO bass-register anchor keeps F..B roots in deep chest-hitting bass register (F1..E2) */
        {
            SeqPat *epb = seq_edit_pat(0);
            SeqTb3po cfgb = *seq_tb3po_get(0, 4);
            int max_n = 0, min_n = 127;
            cfgb.root = 11u; /* B */
            cfgb.scale = 0u;
            cfgb.oct_range = 1u;
            cfgb.base_oct = 1u;
            cfgb.density = 100u;
            seq_tb3po_set_cfg(0, 4, &cfgb, 0u);
            seq_tb3po_generate(epb, 0, 4);
            for (s = 0; s < 16; s++) {
                const SeqStep *bs = seq_step_get(epb, 4, (uint8_t)s);
                if (bs && bs->notes[0]) {
                    int mn = (int)bs->notes[0] - 1;
                    if (mn < min_n) min_n = mn;
                    if (mn > max_n) max_n = mn;
                }
            }
            CHECK(min_n >= 28 && max_n <= 47, "TB-3PO anchors high roots (F..B) in true bass register (F1..B2)");
        }

        /* Sprint 10: PATTERNS K1..K2 BARS (1B..4B) & TRK LEN + Hold EDIT unlocked during LIVE REC + LIVE REC Overdub */
        tap_b(H1_BTN_HOME);
        tap_b(H1_BTN_SEQ);
        tap_b(H1_BTN_SEQ);
        CHECK(ui_seq_mode() == UISQ_CHAIN, "2nd SEQ tap opens PATTERNS");
        tap_k(WK[0]); /* Pattern A */
        h1_encoder(H1_ENC_K1, 1); /* 1B -> 2B (32 steps) */
        step_ms(20);
        CHECK(seq_live_pat(0)->mlen == 32u && seq_live_pat(0)->trk[7].len == 32u,
              "PATTERNS K1 (BARS) expands pattern & 16-step tracks cleanly from 1B (16) to 2B (32)");
        h1_encoder(H1_ENC_K1, -1); /* 2B -> 1B (16 steps) */
        h1_encoder(H1_ENC_K2, 8);  /* TRK LEN 16 -> 24 -> auto-grows mlen to 24! */
        step_ms(20);
        CHECK(seq_live_pat(0)->trk[7].len == 24u && seq_live_pat(0)->mlen >= 24u,
              "PATTERNS K2 (TRK LEN) adjusts active track length and auto-grows pattern mlen");
        h1_encoder(H1_ENC_K1, -1); /* reset to 1B (16) */
        step_ms(20);

        /* Seed an existing base note on T8 (JUNO) across steps 0..15, then LIVE REC Overdub a new harmony note! */
        {
            SeqPat *epo = seq_edit_pat(0);
            seq_track_set_inst(epo, 7, MACH_JUNO, 0);
            epo->mlen = 16u;
            epo->trk[7].len = 16u;
            for (s = 0; s < 16; s++) {
                SeqStep *st0 = seq_step_get_mut(epo, 7, (uint8_t)s);
                st0->flags = SQF_NOTE;
                st0->notes[0] = 49u; /* C3 + 1 */
                st0->notes[1] = st0->notes[2] = st0->notes[3] = 0u;
                st0->vel = 96u;
                st0->len = 4u;
            }
            seq_commit_pat(0);
        }
        tap_b(H1_BTN_SEQ); /* PATTERNS -> SEQ GRID */
        tap_k(BK[7]);      /* T8 JUNO */
        tap_b(H1_BTN_PLAY);
        step_ms(60);
        tap_b(H1_BTN_REC);
        CHECK(ui_seq_rec() == 2 && ui_seq_mode() == UISQ_GRID, "LIVE REC armed on SEQ GRID");
        /* Hold EDIT + K1 during LIVE REC adjusts track LEN without locking out! */
        h1_button(H1_BTN_EDIT, 1); step_ms(20);
        h1_encoder(H1_ENC_K1, 16); step_ms(20);
        h1_button(H1_BTN_EDIT, 0); step_ms(20);
        CHECK(seq_live_pat(0)->trk[7].len == 32u && seq_live_pat(0)->mlen >= 32u,
              "Hold EDIT + K1 on SEQ GRID works during LIVE REC and auto-grows mlen to 2 bars");
        /* Overdub a higher note on SEQ GRID and verify original C3 (49u) is preserved alongside new note! */
        h1_key(WK[4], 1);
        step_ms(180);
        h1_key(WK[4], 0);
        step_ms(40);
        {
            const SeqPat *lpo = seq_live_pat(0);
            int overdub_ok = 0;
            for (s = 0; s < 16; s++) {
                const SeqStep *sto = seq_step_get(lpo, 7, (uint8_t)s);
                if (sto && sto->notes[0] == 49u && sto->notes[1] != 0u) overdub_ok = 1;
            }
            CHECK(overdub_ok, "LIVE REC Overdub on SEQ GRID merges new melody/chord notes without deleting existing step notes");
        }
        tap_b(H1_BTN_PLAY);
        tap_b(H1_BTN_SEQ); tap_k(WK[1]); /* restore Pattern B for subsequent HOME test */

        /* Sprint 9/10: 1-tap LIVE REC on HOME records full 3-note chord + live CUTOFF P-lock + STOP disarms! */
        tap_b(H1_BTN_HOME);
        tap_b(H1_BTN_PLAY);
        step_ms(120);
        tap_b(H1_BTN_REC);
        CHECK(ui_seq_rec() == 2, "1-tap REC on HOME activates LIVE REC while playing");
        h1_key(WK[0], 1); h1_key(WK[2], 1); h1_key(WK[4], 1);
        step_ms(220);
        h1_encoder(H1_ENC_K1, 15); /* Live knob motion P-lock on HOME! */
        step_ms(80);
        h1_key(WK[0], 0); h1_key(WK[2], 0); h1_key(WK[4], 0);
        step_ms(60);
        {
            const SeqPat *lp_rec = seq_live_pat(seq_cur_pat());
            int chord_found = 0, lock_found = 0;
            uint8_t lv = 0u;
            for (s = 0; s < 16; s++) {
                const SeqStep *cst = seq_step_get(lp_rec, 7, (uint8_t)s);
                if (cst && cst->notes[0] && cst->notes[1] && cst->notes[2]) chord_found = 1;
                if (seq_lock_get(lp_rec, 7, (uint8_t)s, SQLP_CUTOFF, &lv) ||
                    seq_lock_get(lp_rec, 7, (uint8_t)s, SQLP_SRC0, &lv))
                    lock_found = 1;
            }
            CHECK(chord_found, "LIVE REC on HOME records full 3-note JUNO chord onto passing step");
            CHECK(lock_found, "Turning K1 on HOME during LIVE REC writes real-time step P-lock");
        }
        tap_b(H1_BTN_PLAY);
        CHECK(ui_seq_rec() == 0, "STOP cleanly disarms LIVE REC");
    }

    printf("v08_tb3po: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
