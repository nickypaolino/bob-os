/* BOB-OS V08 — Elektron Digitakt + Syntakt Sequencer UI & Keybed Matrix (core/ui_seq.c).
 * Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *
 * V08 Digitakt Ergonomics (Q1, Q2, M1.3):
 *  - BK1..BK8 = Digitakt [TRK 1..8] select / audition (1st tap select; 2nd tap or stopped/LIVE REC audition),
 *    Hold EDIT + BK1..BK8: a tap mutes or unmutes, a hold solos (one track at a time), on every page,
 *    Hold REC  + BK1..BK8 = instant Track Clear / toggle-Restore via undo.
 *  - BK9 = SOUND POOL / LOCK (M2 hook; clears step Sound Lock w/ Hold EDIT + Step + BK9).
 *  - BK10 = RETRIG rolls (M2 hook).
 *  - BK11 = CHRM: the keys as a piano, on or off with a tap (also ARP | KEYS, ALGORITHM knob). BK11 itself is never a note.
 *  - W1..W16 = Steps 1..16 (tap toggle, hold inline P-lock inspector, Hold EDIT+W = lock-only trig).
 *  - 4-Tier Additive LED Ladder: hi = additive playhead + selected BK track;
 *    mid/normal = active steps + populated tracks; dim = beat guides + empty unmuted tracks;
 *    ulow = utility black keys BK9, BK10, BK11 (muted tracks DARK); BK11 = hi while CHRM is on.
 *  - Zero legacy 12-lane BONK/TILT wall; bounded trk_swap_inst() across all 9 universal machines. */
#include "ui_seq.h"
#include "mach_synth.h"
#include "internal.h"
#include "drums.h"
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute push (__attribute__((minsize)), apply_to = function)
#endif
#include "gfx.h"
#include "ui_font.h"

/* Physical FM-1 keybed mapping: 16 white keys (W1..W16) + 11 black keys (BK1..BK11) */
static const uint8_t SQ_WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK_KEY[11]  = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static int white_idx(int k)
{
    int i;
    for (i = 0; i < 16; i++) if (SQ_WKEY[i] == k) return i;
    return -1;
}
static int black_idx(int k)
{
    int i;
    for (i = 0; i < 11; i++) if (BK_KEY[i] == k) return i;
    return -1;
}

static const char *const SPD_NM[SQ_NSPEED] = {"1/8", "1/4", "1/2", "3/4", "1X", "3/2", "2X"};
static const char *const NOTE_NM[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const uint8_t COND_LIST[] = {
    SQC_ALWAYS, SQC_FILL, SQC_NOT_FILL, SQC_PRE, SQC_NOT_PRE, SQC_FIRST, SQC_NOT_FIRST,
    SQC_PROB(10), SQC_PROB(25), SQC_PROB(50), SQC_PROB(75), SQC_PROB(90),
    SQC_RATIO(1, 2), SQC_RATIO(2, 2), SQC_RATIO(1, 3), SQC_RATIO(2, 3), SQC_RATIO(3, 3),
    SQC_RATIO(1, 4), SQC_RATIO(2, 4), SQC_RATIO(3, 4), SQC_RATIO(4, 4)
};
#define NCOND ((int)(sizeof COND_LIST / sizeof COND_LIST[0]))

/* ---- tiny formatting & drawing helpers (zero unsupported glyphs) ---------------------- */
static char *u_puts(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static char *u_puti(char *d, int v)
{
    char b[10]; int n = 0;
    if (v < 0) { *d++ = '-'; v = -v; }
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 9);
    while (n) *d++ = b[--n];
    *d = 0;
    return d;
}
static void fmt_note(char *d, uint8_t note)
{
    d = u_puts(d, NOTE_NM[note % 12u]);
    u_puti(d, (int)(note / 12u) - 1);
}
static void cond_name(char *d, uint8_t c)
{
    if (c == SQC_ALWAYS) u_puts(d, "ALL");
    else if (c == SQC_FILL) u_puts(d, "FILL");
    else if (c == SQC_NOT_FILL) u_puts(d, "!FIL");
    else if (c == SQC_PRE) u_puts(d, "PRE");
    else if (c == SQC_NOT_PRE) u_puts(d, "!PRE");
    else if (c == SQC_FIRST) u_puts(d, "1ST");
    else if (c == SQC_NOT_FIRST) u_puts(d, "!1ST");
    else if (c >= SQC_PROB_BASE && c < SQC_PROB_BASE + 100)
        u_puts(u_puti(d, (int)(c - SQC_PROB_BASE + 1)), "%");
    else if (c >= SQC_RATIO_BASE) {
        int code = c - SQC_RATIO_BASE;
        d = u_puti(d, (code >> 3) + 1);
        d = u_puts(d, ":");
        u_puti(d, (code & 7) + 1);
    } else u_puts(d, "ALL");
}
static void draw_fit(f32 x, f32 y, const char *s, f32 sz, f32 maxw, f32 a, int align)
{
    f32 w = g_text_w(s, sz);
    if (w > maxw && w > 0.1f) { f32 ns = sz * maxw / w; y += (sz - ns) * 0.5f; sz = ns; }
    g_text(x, y, s, sz, maxf(1.2f, sz * 0.13f), a, align);
}
static void draw_box(f32 x, f32 y, f32 w, f32 h, f32 lw, f32 a)
{
    f32 t = maxf(1.0f, lw);
    g_rect(x, y, w, t, a);
    g_rect(x, y + h - t, w, t, a);
    g_rect(x, y, t, h, a);
    g_rect(x + w - t, y, t, h, a);
}
static void draw_diamond(f32 cx, f32 cy, f32 r, f32 a)
{
    g_line(cx, cy - r, cx + r, cy, 1.4f, a);
    g_line(cx + r, cy, cx, cy + r, 1.4f, a);
    g_line(cx, cy + r, cx - r, cy, 1.4f, a);
    g_line(cx - r, cy, cx, cy - r, 1.4f, a);
}
static void draw_strip4_lk(const char *l0, const char *v0, const char *l1, const char *v1,
                           const char *l2, const char *v2, const char *l3, const char *v3,
                           uint8_t lock_mask, int step_held)
{
    const char *lbl[4] = {l0, l1, l2, l3};
    const char *val[4] = {v0, v1, v2, v3};
    ui_draw_strip4(lbl, val, lock_mask, step_held, -1);
}
static void draw_strip4(const char *l0, const char *v0, const char *l1, const char *v1,
                        const char *l2, const char *v2, const char *l3, const char *v3)
{
    draw_strip4_lk(l0, v0, l1, v1, l2, v2, l3, v3, 0u, 0);
}
static void draw_tab_msg(const char *msg)
{
    g_mode(G_PAINT);
    g_rect_i(0, 46, 240, 1, G_G2);
    g_mode(G_MAX);
    g_color(G_ACCENT);
    draw_fit(120.0f, 33.5f, msg, 10.0f, 224.0f, 1.0f, 1);
    g_color(G_WHITE);
}

static const char *const RETRIG_RATE_NM[7] = {"1/8", "1/12", "1/16", "1/24", "1/32", "1/48", "1/64"};
static const char *const RETRIG_CRV_NM[4]  = {"FLAT", "UP", "DN", "ACC"};
static const char *const POOL_TAG_NM[] = {"SM", "BD", "SD", "CP", "HH", "CY", "TM", "PR", "BA", "SY", "JU", "ST", "FM"};
_Static_assert(sizeof(POOL_TAG_NM) / sizeof(POOL_TAG_NM[0]) == MACH_COUNT, "POOL_TAG_NM size mismatch");

/* ---- sequencer UI state --------------------------------------------------------------- */
static UiSeqView uisq;
static uint32_t seq_now_ms;
static uint8_t  away, edit_down, fill_down, armed, picked, chromatic;
static uint32_t edit_down_ms;
static uint8_t  pool_arm_pid = 0xFFu, pool_aud_held, pat_prev_sw = 0xFFu;
static uint8_t  side_from_home, tracks_from_home, songs_from_home, pool_from_home;
static uint8_t  sq_punch_held, page_down, sq_brush[NTRK], sq_brush_m[NTRK];     /* the last note of a track (+1), and the machine it was for */
static uint8_t  rmb_last = 55u, pump_last = 80u;
/* EDIT + BK1..BK8 */
#define SOLO_HOLD_MS 400u
static uint8_t ms_key, ms_done;                  /* the key down, from 1; 1: its hold has soloed */
static uint32_t ms_at;
static f32      master_gr_pk, side_gr_pk;
static uint32_t master_pk_ms, side_pk_ms;
static uint32_t side_flash_on_ms, side_flash_trig_ms, master_flash_rmb_ms;
#define LOCK_BANNER_MS 300u                      /* a held step shows its locks after this, never on a tap */
#define STEP_TAP_MS   550u
static uint8_t  rec_down, rec_clr_valid, rec_clr_pat, rec_clr_trk, rec_undo_armed;
static uint8_t  live_chord_trk = 0xFFu, live_chord_step = 0xFFu;
static uint32_t live_chord_tick;
static uint8_t  live_lk_val[SQ_NTRK][SQLP_COUNT];
static uint16_t live_lk_ms[SQ_NTRK][SQLP_COUNT];
static uint8_t  live_motion = 1u;                /* 1 = LIVE REC writes P-locks; Hold REC+EDIT toggles */
static uint8_t  lock_bank;                       /* UISQ_TRIG Tab 2 (LOCKS) sub-bank 0..5 (all 24 settings) */
static uint32_t rec_clr_gen;
static uint8_t  pool_cur, pool_lock_arm;
static uint8_t  bk10_down, retrig_edit, roll_rate = 2u, roll_curve = 2u;
static int8_t   roll_trk = -1;
static uint8_t  clip_valid, clip_has_lk;
static SeqStep  clip_step;
static SeqLockEntry clip_lk;
static uint8_t  chain_cur;
static int8_t   chain_add_key = -1, song_hold = -1;
static uint8_t  chain_add_done, song_hold_done;
static uint32_t chain_add_ms, song_hold_ms, song_stop_ms;
static f32      chain_add_frac, song_hold_frac;
static uint8_t  song_slot, song_full, song_want, song_ask, song_save_prog, song_save_fired, song_hold_need2;
static int8_t   song_load_arm = -1;
static uint32_t song_save_ms, song_load_arm_ms;
static uint8_t  ctl_no_accel;
static uint16_t held_keys, held_fresh, held_used;
static uint8_t  full_seen;                       /* seq_full_count as last told */
static uint8_t  page_pin, was_playing;           /* Elektron bar auto-follow vs manual OCT-/+ pin */
static uint8_t  hold_page, hold_trk, hold_pat;
static uint32_t held_ms[16];
static uint8_t  act_seen[SQ_NTRK], act_ttl[SQ_NTRK];
#define ACT_FRAMES 12u
static uint8_t  orig_val[4];
static uint8_t  fx_sync_pat = 0xFFu, fx_base_valid, fx_save_undo, fx_save_had;
static uint8_t  fx_base[4], fx_song[4];
static uint32_t unlock_ccw_mask, unlock_zero_mask;
static uint8_t  unlock_trk = 0xFFu, unlock_step = 0xFFu;

static void unlock_latch_reset(void)
{
    unlock_ccw_mask = unlock_zero_mask = 0u;
    unlock_trk = unlock_step = 0xFFu;
}
static void unlock_latch_sync(uint8_t trk, uint8_t step)
{
    if (trk != unlock_trk || step != unlock_step) {
        unlock_ccw_mask = unlock_zero_mask = 0u;
        unlock_trk = trk;
        unlock_step = step;
    }
}

#define SQ_NHELD 8
typedef struct SqHeld {
    uint8_t key, part, trk, note, step, fresh, vel;
    uint32_t tick, ord;                          /* when, on the song's clock; which came after which */
} SqHeld;
static SqHeld sq_held[SQ_NHELD];
volatile uint8_t ui_seq_held_cnt;                /* SRAM fast-path counter: 0 skips Flash ui_seq_note_held_slow() */

static void sq_held_recount(void)
{
    int h;
    uint8_t n = 0u;
    for (h = 0; h < SQ_NHELD; h++)
        if (sq_held[h].key) n++;
    ui_seq_held_cnt = n;
}
static uint32_t sq_ord;

static int seq_accel(int enc, int d) { return ctl_no_accel ? d : h1_ui_accel(enc, d); }
static int held_here(void) { return held_keys != 0u && hold_pat == uisq.pat && hold_trk == uisq.trk && hold_page == uisq.page; }

static void clamp_seq_page(void)
{
    const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk < SQ_NTRK ? uisq.trk : 0];
    int npg = iclamp(((int)tr->len + 15) >> 4, 1, 4);
    if ((int)uisq.page >= npg) uisq.page = (uint8_t)(npg - 1);
}

/* ---- Compatibility & Telemetry Exports ------------------------------------------------ */
SMALL const char *ui_seq_lane_name(int inst, int algo, int lane) { (void)lane; return h1_algo_name(inst, algo); }
SMALL const char *ui_seq_lane_full(int lane) { (void)lane; return "TRK"; }
SMALL uint8_t ui_seq_lane(void) { return 0u; }
SMALL uint8_t ui_seq_trk(void) { return uisq.trk; }
SMALL void ui_seq_set_trk(uint8_t trk)
{
    uint8_t nt = trk < SQ_NTRK ? trk : 0u;
    if (nt != uisq.trk) { live_chord_step = 0xFFu; page_pin = 0u; }
    uisq.trk = nt;
    st.active_trk = nt;
    ui_trk_oct_sync(nt);
    clamp_seq_page();
    if (uisq.mode == UISQ_TB3PO && seq_live_pat(uisq.pat)->trk[nt].inst != MACH_BASS)
        uisq.mode = UISQ_GRID;
}
SMALL void ui_seq_sync_pat_from_song(uint8_t pat) { if (pat < SQ_NPAT) { uisq.pat = pat; fx_sync_pat = 0xFFu; } }
SMALL uint8_t ui_seq_mode(void) { return uisq.mode; }
SMALL int ui_seq_active(void) { return uisq.mode != UISQ_NONE && !away; }
SMALL int ui_seq_away(void) { return uisq.mode != UISQ_NONE && away; }
SMALL int ui_seq_chromatic(void) { return chromatic != 0u; }
SMALL void ui_seq_set_chromatic(int on) { chromatic = on ? 1u : 0u; st.chromatic = chromatic; }
/* BK11 on the grid, TRACKS, PUMP and MASTER, and on HOME, FLTR, AMP, LFO, FX and ARP, with no button held: CHRM on or off, never a note.
 * 1 if the key is that; *on: what it asks for */
SMALL int ui_seq_chrm_key(int key, uint32_t btn_held, int *on)
{
    const int grid = uisq.mode == UISQ_GRID && !away;
    if (black_idx(key) != 10 || (ui_seq_active() && !grid && uisq.mode != UISQ_TRACKS && uisq.mode != UISQ_SIDE && uisq.mode != UISQ_MASTER)) return 0;
    *on = btn_held || (grid && held_here()) ? -1 : grid ? !chromatic : !st.chromatic;
    return 1;
}
SMALL void ui_seq_show_steps(void) { chromatic = 0u; }   /* the grid back to steps; KEYS keeps its setting */
/* the step lock behind SRC knob k; SQLP_COUNT: it has none */
SMALL static uint8_t src_lock(const SeqTrack *tr, int k)
{
    int a = h1_src_amp(tr->inst, tr->algo, k);
    return a == 3 ? (uint8_t)SQLP_DRIVE : a == SRC_CUT ? (uint8_t)SQLP_CUTOFF : a == 1 ? (uint8_t)SQLP_DECAY
         : a == DR_AMP_TYPE ? (uint8_t)SQLP_DTYPE : a ? (uint8_t)SQLP_COUNT : (uint8_t)k;
}
SMALL static const char *src_knob(const SeqTrack *tr, int k)
{
    return h1_src_name(tr->inst, tr->algo, k);
}
SMALL int ui_seq_rec(void) { return uisq.rec_mode == 2 ? (armed ? 3 : 2) : (int)uisq.rec_mode; }
SMALL int ui_seq_motion_rec(void) { return live_motion != 0u; }
SMALL int ui_seq_punching(void) { return sq_punch_held; }
SMALL int ui_seq_songs_from_home(void) { return uisq.mode == UISQ_SONG && songs_from_home; }
SMALL int ui_seq_saving(void) { return song_save_prog != 0u; }
SMALL uint8_t ui_seq_orig(int k) { return k >= 0 && k < 4 ? orig_val[k] : 0u; }
SMALL uint8_t ui_seq_act(int trk) { return trk >= 0 && trk < SQ_NTRK ? act_ttl[trk] : 0u; }
SMALL uint8_t ui_seq_pat(void) { return seq_playing() ? seq_cur_pat() : uisq.pat; }
SMALL void ui_seq_edit_used(void) { if (edit_down) edit_down = 2; }
SMALL void ui_seq_cancel_side_home(void)         /* FX was held for a punch-in: PUMP, opened by the press, goes again */
{
    if (side_from_home && uisq.mode == UISQ_SIDE) { uisq.mode = UISQ_NONE; away = 0; }
    side_from_home = 0;
}
SMALL uint32_t ui_seq_away_lane_leds(uint32_t *hits, uint32_t *bk_mask)
{
    if (hits) *hits = 0u;
    if (bk_mask) *bk_mask = 0u;
    return 0u;
}
SMALL void ui_seq_sync_track_strip(uint8_t trk)
{
    if (trk < SQ_NTRK) {
        st.trk[trk] = seq_live_pat(ui_seq_pat())->trk[trk].strip;
    }
}
SMALL void ui_seq_sync_inst_vol(uint8_t inst, int vol) { (void)inst; (void)vol; }
SMALL void ui_seq_pull_inst_vols(void) {}

SMALL void ui_seq_track(uint8_t *inst, uint8_t *algo)
{
    const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[uisq.trk < SQ_NTRK ? uisq.trk : 0];
    if (inst) *inst = tr->inst;
    if (algo) *algo = tr->algo;
}
SMALL void ui_seq_pick(uint8_t inst) { (void)inst; }

SMALL int ui_seq_note_held_slow(int part, int trk, int note)
{
    int h;
    for (h = 0; h < SQ_NHELD; h++)
        if (sq_held[h].key && sq_held[h].part == (uint8_t)part &&
            sq_held[h].trk == (uint8_t)trk && sq_held[h].note == (uint8_t)note)
            return 1;
    return 0;
}

/* ---- Per-pattern Master FX Sync & Undo (V07 019addd preserved) ------------------------ */
SMALL void ui_seq_pat_fx_sync(void)
{
    uint8_t p = ui_seq_pat();
    const SeqChain *ch = seq_chain_live();
    uint8_t *m = eng_master_fx();
    int k;
    if (!m || p == fx_sync_pat) return;
    fx_sync_pat = p;
    if (ch->pat_mfx_set >> p & 1u) {
        for (k = 0; k < 4; k++) { m[k] = ch->pat_mfx[p][k]; fx_base[k] = m[k]; }
        fx_base_valid = 1;
    } else {
        for (k = 0; k < 4; k++) { fx_song[k] = m[k]; fx_base[k] = m[k]; }
        fx_base_valid = 0;
    }
}
SMALL void ui_seq_pat_fx_save(void)
{
    uint8_t p = ui_seq_pat();
    SeqChain *ch = seq_chain_work();
    uint8_t *m = eng_master_fx();
    int k;
    if (!m) return;
    fx_save_had = (uint8_t)((ch->pat_mfx_set >> p) & 1u);
    if (fx_save_had)
        for (k = 0; k < 4; k++) fx_song[k] = ch->pat_mfx[p][k];
    for (k = 0; k < 4; k++) { ch->pat_mfx[p][k] = m[k]; fx_base[k] = m[k]; }
    ch->pat_mfx_set |= (uint8_t)(1u << p);
    fx_base_valid = 1;
    fx_save_undo = 1;
    seq_chain_commit();
    h1_toast("PAT FX SAVED");
}
SMALL void ui_seq_pat_fx_reload(void)
{
    uint8_t p = ui_seq_pat();
    SeqChain *ch = seq_chain_work();
    uint8_t *m = eng_master_fx();
    int k;
    if (!m) return;
    if (fx_save_undo) {
        if (fx_save_had) {
            for (k = 0; k < 4; k++) { ch->pat_mfx[p][k] = fx_song[k]; m[k] = fx_song[k]; fx_base[k] = fx_song[k]; }
        } else {
            ch->pat_mfx_set &= (uint8_t)~(1u << p);
            fx_base_valid = 0;
        }
        fx_save_undo = 0;
        seq_chain_commit();
        h1_toast("FX SAVE UNDONE");
    } else if (fx_base_valid) {
        for (k = 0; k < 4; k++) m[k] = fx_base[k];
        h1_toast("PAT FX RELOADED");
    }
}
SMALL int ui_seq_pat_fx_base(int k) { return (fx_base_valid && k >= 0 && k < 4) ? (int)fx_base[k] : -1; }
SMALL int ui_seq_pat_fx_dirty(void)
{
    uint8_t *m = eng_master_fx();
    int k;
    if (!m || !fx_base_valid) return 0;
    for (k = 0; k < 4; k++) if (m[k] != fx_base[k]) return 1;
    return 0;
}

/* ---- Song Store Helpers --------------------------------------------------------------- */
static void song_look(void)
{
    int i;
    song_full = 0;
    for (i = 0; i < (int)SQ_NSLOTS; i++)
        if (seq_song_gen(i)) song_full |= (uint8_t)(1u << i);
}
SMALL void h1_song_io(int (*rd)(uint32_t, void *, uint32_t), int (*wr)(uint32_t, const void *, uint32_t), uint8_t *buf)
{
    seq_store_io(rd, wr, buf);
    song_look();
}
SMALL void h1_song_boot(void)
{
    int s = seq_song_boot();
    if (s >= 0) song_slot = (uint8_t)s;
    {
        uint8_t t = st.active_trk & 7u;
        const SeqTrack *tr = &seq_live_pat(0)->trk[t];
        uisq.trk = t;
        st.inst = tr->inst < NINST ? tr->inst : 0u;
        st.ip[st.inst].algo = tr->algo;
        st.trk[t] = tr->strip;
        eng_post(EV_INST, st.inst);
    }
    song_look();
}
SMALL void h1_song_poll(int quiet)
{
    if (!song_want) return;
    if (!quiet) {                                /* the flash stops the sound: after STOP, and 5 s for what still rings */
        if (seq_playing()) { song_want = 1; return; }
        if (song_want == 3) {
            if (seq_now_ms < song_stop_ms) song_stop_ms = seq_now_ms;
            if ((uint32_t)(seq_now_ms - song_stop_ms) < 400u) return;
        } else {
            if (song_want == 1) { song_want = 2; song_stop_ms = seq_now_ms; }
            if (seq_now_ms < song_stop_ms) song_stop_ms = seq_now_ms;
            if ((uint32_t)(seq_now_ms - song_stop_ms) < 5000u) return;
        }
    }
    if (seq_song_save(song_slot) == 0) {
        song_look();
        h1_toast("SONG SAVED");
    } else {
        h1_toast("SAVE FAILED");
    }
    song_want = 0;
    song_save_prog = 0;
}

/* ---- Live Note Audition / Record Helpers ---------------------------------------------- */
static int hand_note(int key, uint8_t pat_idx, int note, int vel)
{
    uint8_t trk = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
    const SeqTrack *tr = &seq_live_pat(pat_idx)->trk[trk];
    int part = PART(tr->inst, tr->algo), h, slot = -1;
    for (h = 0; h < SQ_NHELD; h++) {
        if (sq_held[h].key == (uint8_t)(key + 1)) { slot = h; break; }
        if (!sq_held[h].key && slot < 0) slot = h;
    }
    if (slot < 0) slot = 0;
    if (sq_held[slot].key) {
        /* P0-5: cleanly release displaced held slot before reusing so no voice leaks forever! */
        eng_post_sq(0, sq_held[slot].part, sq_held[slot].trk, sq_held[slot].note, 0);
        sq_held[slot].key = 0;
        __asm__ volatile ("" ::: "memory");
    }
    sq_held[slot].part = (uint8_t)part;
    sq_held[slot].trk = trk;
    sq_held[slot].note = (uint8_t)note;
    sq_held[slot].step = 0xFFu;
    sq_held[slot].fresh = 0;
    sq_held[slot].tick = seq_master_tick();
    sq_held[slot].vel = (uint8_t)vel;
    sq_held[slot].ord = ++sq_ord;
    __asm__ volatile ("" ::: "memory");
    sq_held[slot].key = (uint8_t)(key + 1);      /* last: the sound's interrupt reads the slot (ui_seq_note_held) */
    sq_held_recount();
    eng_view_pat(pat_idx);
    eng_post_sq(1, part, trk, note, vel);
    return slot;
}

static void live_release(int h, int all)        /* all: every key goes, so none comes back */
{
    int i, back = -1;
    if (!sq_held[h].key) return;
    if (!all && eng_one_voice(sq_held[h].trk)) {         /* the key before it comes back (a newer one keeps the voice) */
        for (i = 0; i < SQ_NHELD; i++)
            if (i != h && sq_held[i].key && sq_held[i].trk == sq_held[h].trk && sq_held[i].part == sq_held[h].part &&
                (back < 0 || sq_held[i].ord > sq_held[back].ord)) back = i;
        if (back >= 0 && sq_held[back].ord < sq_held[h].ord)
            eng_post_sq(1, sq_held[back].part, sq_held[back].trk, sq_held[back].note, sq_held[back].vel);
    }
    eng_post_sq(0, sq_held[h].part, sq_held[h].trk, sq_held[h].note, 0);
    if (sq_held[h].step != 0xFFu && seq_playing()) {
        uint8_t p = seq_cur_pat();
        const SeqPat *lp = seq_live_pat(p);
        uint32_t dt = seq_master_tick() - sq_held[h].tick;
        uint32_t st_ticks = seq_speed_ticks(lp->trk[sq_held[h].trk].speed);
        int qlen = iclamp((int)((dt * 4u + st_ticks / 2u) / (st_ticks ? st_ticks : 24u)), 1, 64);
        SeqPat *ep = seq_edit_pat(p);
        SeqStep *stp = seq_step_get(ep, sq_held[h].trk, sq_held[h].step)
                       ? seq_step_get_mut(ep, sq_held[h].trk, sq_held[h].step) : 0;
        if (stp && sq_held[h].part == PART(ep->trk[sq_held[h].trk].inst, ep->trk[sq_held[h].trk].algo)) {
            if (sq_held[h].fresh && qlen < (int)stp->len)
                qlen = (int)stp->len;
            stp->len = (uint8_t)qlen;
            seq_commit_pat(p);
        }
    }
    sq_held[h].key = 0;
    sq_held[h].step = 0xFFu;
    sq_held_recount();
}

static uint8_t live_write(uint8_t pat_idx, uint8_t trk, int note, int vel, uint8_t *chord_add)
{
    SeqPat *ep = seq_edit_pat(pat_idx);
    const SeqTrack *tr = &ep->trk[trk];
    uint32_t st_ticks = seq_speed_ticks(tr->speed);
    uint32_t len = tr->len ? tr->len : 16u;
    uint32_t tpos = seq_pat_tick() % (len * st_ticks);
    uint8_t step = (uint8_t)((tpos + st_ticks / 2u) / st_ticks % len);
    int32_t micro = (int32_t)(tpos - (uint32_t)step * st_ticks);
    uint32_t mt = seq_master_tick();
    int is_drum = (tr->inst == MACH_DT_SMP) ? dtsmp_sample_is_drum(tr->algo) : (tr->drum_bus != 0u);
    int is_mono = is_drum || tr->vmode != VMODE_POLY || (!is_drum && opt[OPT_VOICE] != VOICE_POLY);
    int same_chord = 0, other_held = 0;
    uint8_t prev_held_step = 0xFFu;
    SeqStep *stp;
    int i, at = 0;

    if (micro > (int32_t)(st_ticks / 2u)) micro -= (int32_t)(len * st_ticks);
    micro = iclamp(micro, -23, 23);

    for (i = 0; i < SQ_NHELD; i++) {
        if (!sq_held[i].key || sq_held[i].trk != trk || sq_held[i].step == 0xFFu) continue;
        if (sq_held[i].step == step) same_chord = 1;
        else { other_held = 1; prev_held_step = sq_held[i].step; }
    }
    if (!same_chord && live_chord_trk == trk && live_chord_step == step &&
        (uint32_t)(mt - live_chord_tick) <= (st_ticks > 2u ? st_ticks / 2u : 12u))
        same_chord = 1;
    if (is_mono) same_chord = 0;

    if (rec_undo_armed) {
        seq_undo_push(pat_idx);
        rec_undo_armed = 0u;
    }
    stp = seq_step_get_mut(ep, trk, step);
    if (!stp) return 0xFFu;

    if (is_mono || !(stp->flags & SQF_NOTE)) {
        /* Mono/drum track (or empty poly step): write note cleanly while preserving any step P-locks */
        stp->flags |= SQF_NOTE;
        stp->notes[0] = (uint8_t)(note + 1);
        stp->notes[1] = stp->notes[2] = stp->notes[3] = 0u;
        at = 0;
        stp->vel = (uint8_t)iclamp(vel, 1, 127);
        stp->micro = (int8_t)micro;
        stp->len = 4u;
        if (!is_drum && tr->inst < NINST && mach_meta[tr->inst].has_accent && vel >= 115)
            stp->flags |= SQF_ACC;
        else
            stp->flags &= (uint8_t)~SQF_ACC;
        if (!is_drum && is_mono && other_held) {
            SeqStep *pst = prev_held_step < SQ_NSTEP ? seq_step_get_mut(ep, trk, prev_held_step) : 0;
            stp->flags |= SQF_SLIDE;
            if (pst && pst->len < 5u) pst->len = 5u;
        } else {
            stp->flags &= (uint8_t)~SQF_SLIDE;
        }
        live_chord_trk = trk;
        live_chord_step = step;
        live_chord_tick = mt;
        if (chord_add) *chord_add = 0u;
    } else {
        /* Polyphonic OVERDUB: stack/merge up to 4 voices without deleting existing seq notes on this step! */
        stp->flags |= SQF_NOTE;
        at = -1;
        for (i = 0; i < SQ_NPOLY; i++) {
            if (stp->notes[i] == (uint8_t)(note + 1)) { at = i; break; }
            if (!stp->notes[i]) { at = i; break; }
        }
        if (at < 0) {
            for (i = 0; i < SQ_NPOLY - 1; i++) stp->notes[i] = stp->notes[i + 1];
            at = SQ_NPOLY - 1;
        }
        stp->notes[at] = (uint8_t)(note + 1);
        if ((uint8_t)iclamp(vel, 1, 127) > stp->vel)
            stp->vel = (uint8_t)iclamp(vel, 1, 127);
        if (!stp->len) stp->len = 4u;
        live_chord_trk = trk;
        live_chord_step = step;
        live_chord_tick = mt;
        if (chord_add) *chord_add = 1u;
    }
    seq_skip_set(trk, step, 1u << at, st_ticks);
    seq_commit_pat(pat_idx);
    h1_state_touch();
    return step;
}

SMALL void ui_seq_rec_stop(void)
{
    int h;
    for (h = 0; h < SQ_NHELD; h++)
        if (sq_held[h].key) live_release(h, 1);
    uisq.rec_mode = 0u;
    armed = 0u;
    rec_undo_armed = 0u;
    live_chord_step = 0xFFu;
}

SMALL void ui_seq_rec_toggle(void)
{
    if (uisq.rec_mode) {
        ui_seq_rec_stop();
    } else {
        uisq.rec_mode = 2u;
        live_motion = 1u;                        /* default ON when entering LIVE REC */
        armed = (uint8_t)!seq_playing();
        rec_undo_armed = 1u;
        live_chord_step = 0xFFu;
        if (st.chromatic) chromatic = 1u;
    }
}

SMALL void ui_seq_on_play(void)
{
    if (rec_down == 1u) {
        if (!uisq.rec_mode) {
            uisq.rec_mode = 2u;
            live_motion = 1u;
            rec_undo_armed = 1u;
            live_chord_step = 0xFFu;
            if (st.chromatic) chromatic = 1u;
        }
        armed = (uint8_t)seq_playing();
        rec_down = 4u;
    }
    if (seq_playing()) {
        seq_play(0);
        ui_seq_rec_stop();
    } else {
        armed = 0u;
        seq_play(1);
    }
}

SMALL int ui_seq_live_undo(void)
{
    uint8_t p = ui_seq_pat();
    if (seq_undo_pat() == (int)p && seq_undo_pop(p)) {
        rec_undo_armed = 1u;
        live_chord_step = 0xFFu;
        h1_state_touch();
        return 1;
    }
    return 0;
}

static void lock_full_toast(int rc)
{
    if (rc == -2) h1_toast("LOCKS FULL 128/128");
    else if (rc == -3) h1_toast("LOCKS FULL");
}

static void toggle_motion_rec(void)
{
    live_motion ^= 1u;
    h1_toast(live_motion ? "MOTION REC ON" : "MOTION REC OFF");
}

static void clear_track_motion(void)
{
    uint8_t p = ui_seq_pat();
    uint8_t t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
    SeqPat *ep = seq_edit_pat(p);
    int j;
    seq_undo_push_trk(p, t);
    seq_track_clear_locks(ep, t);
    seq_commit_pat(p);
    eng_post_trk_lock((int)t, 31, 0);
    for (j = 0; j < SQLP_COUNT; j++) live_lk_ms[t][j] = 0u;
    h1_state_touch();
    h1_toast("MOTION CLEARED");
}

SMALL int ui_seq_step_held(void)
{
    uint8_t cur_t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
    return held_keys != 0u && hold_pat == ui_seq_pat() && hold_trk == cur_t;
}
SMALL int ui_seq_hold_step(void)
{
    int i;
    if (!ui_seq_step_held()) return -1;
    for (i = 0; i < 16; i++)
        if ((held_keys >> i & 1u) && ((held_used >> i & 1u) || seq_now_ms - held_ms[i] >= LOCK_BANNER_MS))
            return (int)(hold_page * 16u + (uint8_t)i);
    return (int)uisq.step;
}

SMALL int ui_seq_hold_lock_val(uint8_t trk, uint8_t slot)
{
    uint8_t lk = 0u;
    if (!held_keys || hold_trk != (trk & 7u) || slot >= SQLP_COUNT) return -1;
    if (seq_lock_get(seq_live_pat(hold_pat), hold_trk, uisq.step, slot, &lk))
        return (int)lk;
    return -1;
}

SMALL int ui_seq_hold_lock_set(uint8_t slot, uint8_t val)
{
    SeqPat *ep;
    int wi_k, rc = 0;
    if (!ui_seq_step_held() || slot >= SQLP_COUNT) return 0;
    ep = seq_edit_pat(hold_pat);
    for (wi_k = 0; wi_k < 16; wi_k++) {
        if (!(held_keys >> wi_k & 1u)) continue;
        {
            int r = seq_lock_set(ep, hold_trk, (uint8_t)(hold_page * 16u + (uint8_t)wi_k), slot, val);
            if (r < 0 && rc == 0) rc = r;
        }
    }
    held_used |= held_keys;
    seq_commit_pat(hold_pat);
    if (rc < 0) lock_full_toast(rc);
    h1_state_touch();
    return 1;
}

SMALL int ui_seq_hold_lock(int enc, uint8_t slot, int base_v, int lo, int hi, int d, int coarse, int src_k, int is_enum)
{
    static const int PCT_M[5] = {0, 25, 50, 75, 100};
    static const int LEN_M[6] = {0, 25, 50, 75, 99, 100};
    SeqPat *ep;
    const SeqTrack *tr;
    uint8_t lk = 0u;
    int has, cur, nv, wi_k, rc = 0;
    uint32_t sbit;
    if (!ui_seq_step_held() || slot >= SQLP_COUNT || d == 0) return 0;
    sbit = 1u << slot;
    unlock_latch_sync(hold_trk, uisq.step);
    ep = seq_edit_pat(hold_pat);
    tr = &ep->trk[hold_trk];
    has = seq_lock_get(ep, hold_trk, uisq.step, slot, &lk);
    if (d > 0) unlock_ccw_mask &= ~sbit;
    else if (!has && (unlock_ccw_mask & sbit)) return 1;
    cur = has ? (int)lk : ((d > 0 && (unlock_zero_mask & sbit)) ? lo : base_v);
    unlock_zero_mask &= ~sbit;
    /* Build C4/C5: Universal < 0 CCW unlock across ALL pages (clamps at unlocked '--', never wraps to 99!) */
    if (has && cur <= lo && d < 0) {
        for (wi_k = 0; wi_k < 16; wi_k++)
            if (held_keys >> wi_k & 1u)
                seq_lock_del(ep, hold_trk, (uint8_t)(hold_page * 16u + (uint8_t)wi_k), slot);
        held_used |= held_keys;
        unlock_ccw_mask |= sbit;
        unlock_zero_mask |= sbit;
        seq_commit_pat(hold_pat);
        h1_state_touch();
        h1_toast("LOCK CLEARED");
        return 1;
    }
    if (src_k >= 0 && src_k < 4 && h1_src_turn(tr->inst, tr->algo, src_k, cur, d) >= 0) {
        nv = iclamp(h1_src_turn(tr->inst, tr->algo, src_k, cur, d), lo, hi);
    } else if (is_enum || ctl_no_accel) {
        nv = iclamp(cur + d, lo, hi);
    } else {
        int is_smp_len = (src_k == 2 && tr->inst == MACH_DT_SMP);
        if (lo == 0 && hi == 100)
            nv = h1_ui_step_snap(enc, cur, d, 0, 100, coarse, is_smp_len ? LEN_M : PCT_M, is_smp_len ? 6 : 5);
        else
            nv = iclamp(cur + (coarse ? d * 10 : seq_accel(enc, d)), lo, hi);
    }
    for (wi_k = 0; wi_k < 16; wi_k++) {
        if (!(held_keys >> wi_k & 1u)) continue;
        {
            int r = seq_lock_set(ep, hold_trk, (uint8_t)(hold_page * 16u + (uint8_t)wi_k), slot, (uint8_t)nv);
            if (r < 0 && rc == 0) rc = r;
        }
    }
    held_used |= held_keys;
    seq_commit_pat(hold_pat);
    if (rc < 0) lock_full_toast(rc);
    h1_state_touch();
    return 1;
}

SMALL int ui_seq_live_lock_set(uint8_t slot, uint8_t val)
{
    uint8_t p, t, s;
    SeqPat *ep;
    const SeqTrack *tr;
    uint32_t st_ticks, len;
    int rc;
    if (uisq.rec_mode != 2u || !live_motion || !seq_playing() || slot >= SQLP_COUNT)
        return 0;
    p = seq_cur_pat();
    t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
    ep = seq_edit_pat(p);
    tr = &ep->trk[t];
    st_ticks = seq_speed_ticks(tr->speed);
    len = tr->len ? tr->len : 16u;
    s = (uint8_t)((seq_pat_tick() / (st_ticks ? st_ticks : 24u)) % len);
    if (rec_undo_armed) {
        seq_undo_push_trk(p, t);
        rec_undo_armed = 0u;
    }
    live_lk_val[t][slot] = val;
    live_lk_ms[t][slot] = (uint16_t)(seq_now_ms ? (seq_now_ms | 1u) : 1u);
    rc = seq_lock_set(ep, t, s, slot, val);
    seq_commit_pat(p);
    if (rc < 0) lock_full_toast(rc);
    else eng_post_trk_lock((int)t, (int)slot, (int)val);
    h1_state_touch();
    return 1;
}

SMALL int ui_seq_live_lock_ex(int enc, uint8_t slot, int base_v, int lo, int hi, int d, int coarse, int src_k, int is_enum)
{
    static const int PCT_M[5] = {0, 25, 50, 75, 100};
    static const int LEN_M[6] = {0, 25, 50, 75, 99, 100};
    uint8_t p, t, s, lk = 0u;
    SeqPat *ep;
    const SeqTrack *tr;
    uint32_t st_ticks, len;
    int cur, nv, pos = -1, rc;
    if (uisq.rec_mode != 2u || !live_motion || !seq_playing() || slot >= SQLP_COUNT || d == 0)
        return 0;
    p = seq_cur_pat();
    t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
    ep = seq_edit_pat(p);
    tr = &ep->trk[t];
    st_ticks = seq_speed_ticks(tr->speed);
    len = tr->len ? tr->len : 16u;
    s = (uint8_t)((seq_pat_tick() / (st_ticks ? st_ticks : 24u)) % len);
    if (live_lk_ms[t][slot] && (uint16_t)((uint16_t)seq_now_ms - live_lk_ms[t][slot]) < 450u)
        cur = (int)live_lk_val[t][slot];
    else if (seq_lock_get(ep, t, s, slot, &lk))
        cur = (int)lk;
    else
        cur = base_v;
    if (src_k >= 0 && src_k < 4)
        pos = h1_src_turn(tr->inst, tr->algo, src_k, cur, d);
    if (pos >= 0) {
        nv = iclamp(pos, lo, hi);
    } else if (is_enum || ctl_no_accel) {
        nv = iclamp(cur + d, lo, hi);
    } else {
        int is_smp_len = (src_k == 2 && tr->inst == MACH_DT_SMP);
        if (lo == 0 && hi == 100)
            nv = h1_ui_step_snap(enc, cur, d, 0, 100, coarse, is_smp_len ? LEN_M : PCT_M, is_smp_len ? 6 : 5);
        else
            nv = iclamp(cur + (coarse ? d * 10 : seq_accel(enc, d)), lo, hi);
    }
    if (rec_undo_armed) {
        seq_undo_push_trk(p, t);
        rec_undo_armed = 0u;
    }
    live_lk_val[t][slot] = (uint8_t)nv;
    live_lk_ms[t][slot] = (uint16_t)(seq_now_ms ? (seq_now_ms | 1u) : 1u);
    rc = seq_lock_set(ep, t, s, slot, (uint8_t)nv);
    seq_commit_pat(p);
    if (rc < 0) lock_full_toast(rc);
    else eng_post_trk_lock((int)t, (int)slot, nv);
    h1_state_touch();
    return 1;
}

SMALL int ui_seq_live_lock(int enc, uint8_t slot, int base_v, int d, int coarse, int src_k)
{
    return ui_seq_live_lock_ex(enc, slot, base_v, 0, 100, d, coarse, src_k, 0);
}

SMALL int ui_seq_live_lock_val(uint8_t trk, uint8_t slot)
{
    uint8_t t = trk & 7u, lk = 0u;
    if (uisq.rec_mode != 2u || !live_motion || !seq_playing() || slot >= SQLP_COUNT) return -1;
    if (live_lk_ms[t][slot] && (uint16_t)((uint16_t)seq_now_ms - live_lk_ms[t][slot]) < 600u)
        return (int)live_lk_val[t][slot];
    if (uisq.play_step < SQ_NSTEP && seq_lock_get(seq_live_pat(seq_cur_pat()), t, uisq.play_step, slot, &lk))
        return (int)lk;
    return -1;
}

static void brush_set(uint8_t note)
{
    const uint8_t t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
    sq_brush[t] = (uint8_t)(note + 1u);
    sq_brush_m[t] = seq_live_pat(uisq.pat)->trk[t].inst;
}
SMALL int ui_seq_live_midi(int note, int down, int vel)
{
    int vkey = 127 + (note & 127);               /* virtual key tag 128..255 in sq_held[].key */
    int h;
    for (h = 0; h < SQ_NHELD; h++) {
        if (sq_held[h].key == (uint8_t)(vkey + 1)) {
            if (!down) live_release(h, 0);
            return 1;
        }
    }
    if (!down || uisq.rec_mode != 2u) return 0;
    if (armed && !opt[OPT_RECSTART]) {
        armed = 0u;
        seq_play(1);
    }
    brush_set((uint8_t)(note & 127));
    {
        uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
        uint8_t t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
        h = hand_note(vkey, p, note & 127, iclamp(vel, 1, 127));
        if (h >= 0 && seq_playing())
            sq_held[h].step = live_write(p, t, note & 127, iclamp(vel, 1, 127), &sq_held[h].fresh);
    }
    return 1;
}

SMALL void ui_seq_brush_clear(int t) { int i; for (i = 0; i < NTRK; i++) if (t < 0 || t == i) sq_brush[i] = 0u; }
/* the note a new step gets: the last one played or picked on this track, else the key's root, for a bass between E1 and D#2 */
static uint8_t brush_of(uint8_t t)
{
    int r;
    t &= 7u;
    if (sq_brush[t] && sq_brush_m[t] == seq_live_pat(uisq.pat)->trk[t].inst) return (uint8_t)(sq_brush[t] - 1u);
    if (seq_live_pat(uisq.pat)->trk[t].inst != MACH_BASS) return 60u;
    r = 36 + st.keys[0] % 12u;
    return (uint8_t)(r > 39 ? r - 12 : r);
}
/* ---- Step & Track Helpers ------------------------------------------------------------- */
static void step_toggle(uint8_t s)
{
    SeqPat *pat = seq_edit_pat(uisq.pat);
    const SeqStep *cur = seq_step_get(pat, uisq.trk, s);
    SeqStep *stp;
    seq_undo_push(uisq.pat);
    if (cur && (cur->flags & SQF_NOTE)) {
        seq_step_clear(pat, uisq.trk, s);
    } else {
        stp = seq_step_get_mut(pat, uisq.trk, s);
        if (stp) {
            stp->flags = SQF_NOTE;
            stp->notes[0] = (uint8_t)((pat->trk[uisq.trk].drum_bus ? 60u : brush_of(uisq.trk)) + 1u);
            stp->vel = pat->trk[uisq.trk].drum_bus ? 127u : 100u; /* P1-1: non-accented melodic vel=100 (115+ = 303 Accent!) */
            stp->len = 4;
        }
    }
    rec_clr_valid = 0;
    seq_commit_pat(uisq.pat);
}

static void clear_track_notes(SeqPat *pat, uint8_t trk)
{
    int s;
    for (s = 0; s < SQ_NSTEP; s++)
        seq_step_clear(pat, trk, (uint8_t)s);
}

/* Bounded machine cycle across all 9 universal V08 machines (NEVER infinite loops!) */
SMALL static void seq_record_trk_ov(const SeqPat *ep, uint8_t t)
{
    uint8_t ti = t & 7u;
    if (uisq.pat != 0u) return;
    st.trk_ov_mask |= (uint8_t)(1u << ti);
    st.trk_ov_inst[ti] = ep->trk[ti].inst;
    st.trk_ov_algo[ti] = ep->trk[ti].algo;
    st.trk_ov_lvl[ti]  = ep->trk[ti].level;
    st.trk[ti]         = ep->trk[ti].strip;
    h1_state_touch();
}

SMALL static int trk_swap_inst(SeqPat *ep, uint8_t t, int d)
{
    int cur = ep->trk[t].inst;
    int ni = iclamp(cur + d, 0, NINST - 1);      /* (the list stops at its ends) */
    if (ni == MACH_JUNO && seq_juno_elsewhere(ep, t) >= 0)
        ni = iclamp(d >= 0 ? MACH_JUNO + 1 : MACH_JUNO - 1, 0, NINST - 1);
    if (ni == cur) return 0;
    seq_undo_push(uisq.pat);
    seq_track_set_inst(ep, t, (uint8_t)ni, 0);
    eng_post_trk_lock((int)t, 31, 0);
    ui_trk_oct_inst(t, (uint8_t)ni);
    seq_record_trk_ov(ep, t);
    return 1;
}

/* ---- TB-3PO live-commit & bar-wrap auto-mutate state ---------------------------------- */
static const char *const TB_ROOT_NM[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static uint32_t tb_ent;
static uint32_t tb_last_bar[SQ_NTRK];
static uint8_t  tb_bar_pat = 0xFFu;

static char *u_puthex4(char *p, uint32_t v)
{
    static const char H[17] = "0123456789ABCDEF";
    *p++ = H[(v >> 12) & 15u];
    *p++ = H[(v >> 8) & 15u];
    *p++ = H[(v >> 4) & 15u];
    *p++ = H[v & 15u];
    *p = 0;
    return p;
}

static void fmt_retrig_toast(char *out, uint8_t rbyte)
{
    char *p = u_puts(out, "RETRIG ");
    if (!rbyte) { u_puts(p, "OFF"); return; }
    p = u_puts(p, RETRIG_RATE_NM[(rbyte & 7u) < 7u ? (rbyte & 7u) : 2u]);
    p = u_puts(p, " X");
    p = u_puti(p, (int)(((rbyte >> 3) & 7u) + 1u));
    p = u_puts(p, " ");
    u_puts(p, RETRIG_CRV_NM[(rbyte >> 6) & 3u]);
}

#define POOL_TOTAL  (SOUND_POOL_COUNT + H1_UPRESET_N)
#define POOL_NBANKS 10u

static int8_t   up_hold_wi = -1;
static uint8_t  up_hold_fired;
static uint32_t up_hold_ms;
static uint8_t  up_aud_active, up_aud_trk, up_aud_part, up_aud_note;
static uint32_t up_aud_ms;

static void up_aud_stop(void)
{
    if (up_aud_active) {
        eng_post_sq(0, (int)up_aud_part, (int)up_aud_trk, (int)up_aud_note, 0);
        up_aud_active = 0u;
    }
}

static void audition_user_preset(uint8_t trk)
{
    const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[trk < SQ_NTRK ? trk : 0];
    uint8_t note = tr->drum_bus ? 60u : (tr->inst == MACH_BASS ? 36u : 60u);
    uint8_t part = PART(tr->inst, tr->algo);
    up_aud_stop();
    eng_post_sq(1, (int)part, (int)trk, (int)note, 110);
    up_aud_active = 1u;
    up_aud_trk = trk;
    up_aud_part = part;
    up_aud_note = note;
    up_aud_ms = seq_now_ms;
}

static void save_user_preset(uint8_t u_idx, uint8_t trk)
{
    const SeqTrack *tr;
    const SeqChain *ch;
    UserPreset *up;
    char tb[16];
    if (u_idx >= H1_UPRESET_N || trk >= SQ_NTRK) return;
    tr = &seq_live_pat(uisq.pat)->trk[trk];
    ch = seq_chain_live();
    up = &upresets.slot[u_idx];
    up->valid = 1u;
    up->inst = tr->inst;
    up->algo = tr->algo;
    up->flags = (uint8_t)((tr->vmode & UPF_VMODE_MASK) |
                          (tr->drum_bus ? UPF_DRUM_BUS : 0u) |
                          (((ch->chorus_mask >> trk) & 1u) ? UPF_CHORUS : 0u) |
                          UPF_HAS_CHORUS);
    up->strip = tr->strip;
    up->rev_send = tr->rev_send;
    up->del_send = tr->del_send;
    up->level = tr->level;
    up->pan = tr->pan;
    h1_upreset_set_name(up->name, tr->inst, tr->algo);
    up->pad[0] = up->pad[1] = up->pad[2] = 0u;
    h1_upresets_touch();
    pool_cur = (uint8_t)(SOUND_POOL_COUNT + u_idx);
    pool_arm_pid = 0xFFu;
    tb[0] = 'S'; tb[1] = 'A'; tb[2] = 'V'; tb[3] = 'E'; tb[4] = 'D'; tb[5] = ' ';
    tb[6] = 'U';
    tb[7] = (char)('0' + (u_idx + 1u) / 10u);
    tb[8] = (char)('0' + (u_idx + 1u) % 10u);
    tb[9] = '\0';
    h1_toast(tb);
}

static int apply_user_preset(SeqPat *ep, uint8_t t, uint8_t u_idx)
{
    const UserPreset *up;
    SeqTrack *tr;
    int k;
    if (!ep || t >= SQ_NTRK || u_idx >= H1_UPRESET_N) return 0;
    up = &upresets.slot[u_idx];
    if (!up->valid || up->inst >= NINST) return 0;
    if (up->inst == MACH_JUNO) {
        int j_at = seq_juno_elsewhere(ep, t);
        if (j_at >= 0) {
            char jb[20];
            u_puti(u_puts(jb, "JUNO ON T"), j_at + 1);
            h1_toast(jb);
            return 0;
        }
    }
    tr = &ep->trk[t];
    seq_track_set_inst(ep, t, up->inst, up->algo);
    eng_post_trk_lock((int)t, 31, 0);
    tr->strip = up->strip;
    tr->rev_send = up->rev_send;
    tr->del_send = up->del_send;
    tr->level = up->level;
    tr->pan = up->pan;
    tr->vmode = (uint8_t)(up->flags & UPF_VMODE_MASK);
    tr->drum_bus = (uint8_t)((up->flags & UPF_DRUM_BUS) ? 1u : 0u);
    if (up->flags & UPF_HAS_CHORUS) {
        SeqChain *ch = seq_chain_work();
        if (up->flags & UPF_CHORUS) ch->chorus_mask |= (uint8_t)(1u << t);
        else                        ch->chorus_mask &= (uint8_t)~(1u << t);
        seq_chain_commit();
    }
    st.trk[t] = tr->strip;
    st.ip[tr->inst].algo = tr->algo;
    st.ip[tr->inst].mix[IP_CUT] = (uint8_t)(100u - (tr->level <= 100u ? tr->level : 100u));
    if (tr->algo < NALGO)
        for (k = 0; k < 4; k++)
            KNOBS(tr->inst, tr->algo)[k] = tr->strip.src[k];
    if (t == (st.active_trk & 7u) && tr->inst < NINST) {
        st.inst = tr->inst;
        eng_post(EV_INST, st.inst);
    }
    seq_record_trk_ov(ep, t);
    return 1;
}

static int apply_pool_preset(SeqPat *ep, uint8_t t, uint8_t pid)   /* 0: it cannot go there */
{
    const SoundPreset *sp;
    SeqTrack *tr;
    int k;
    if (!ep || t >= SQ_NTRK || pid >= SOUND_POOL_COUNT) return 0;
    sp = &sound_pool[pid];
    if (sp->inst == MACH_JUNO && seq_juno_elsewhere(ep, t) >= 0)
        return 0;
    tr = &ep->trk[t];
    seq_track_set_inst(ep, t, sp->inst, sp->algo);
    /* Reset strip defaults even when loading a preset onto the SAME machine (clears stale ATK/REL/LFO!) */
    strip_default(&tr->strip, sp->inst, sp->algo);
    if (sp->inst != MACH_JUNO && sp->inst != MACH_SYNTH && sp->inst != MACH_STAB && sp->inst != MACH_FM &&
        !(sp->inst == MACH_BASS && sp->algo >= BASS_VOX0)) {
        for (k = 0; k < 4; k++) if (sp->flt[k] <= 100u) tr->strip.flt[k] = sp->flt[k];
        sound_preset_src(sp, tr->strip.src, &tr->strip.amp[3]);
        if (sp->amp_dec <= 100u) tr->strip.amp[1] = sp->amp_dec;
    }
    seq_record_trk_ov(ep, t);
    return 1;
}

static void audition_pool_preset(uint8_t pid, uint8_t trk)
{
    if (pid >= SOUND_POOL_COUNT) return;
    if (seq_playing() && seq_juno_barred(seq_live_pat(seq_cur_pat()), trk, pid, 1)) return;      /* (one JUNO at a time) */
    /* P0-2: exact SoundPreset audition w/ finite 300 ms gate on melodic/SCW presets */
    eng_audition_pool(trk, pid);
}

static void stop_live_roll(void);
static void start_live_roll(int t)
{
    if (t < 0 || t >= SQ_NTRK) return;
    if (roll_trk >= 0 && roll_trk != t) {
        /* Seamless track swap while holding BK10: release old track cleanly WITHOUT disarming roll clock! */
        uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
        const SeqTrack *tr = &seq_live_pat(p)->trk[roll_trk];
        eng_post_sq(0, PART(tr->inst, tr->algo), (int)roll_trk, 60, 0);
    }
    roll_trk = (int8_t)t;
    eng_live_roll_set(t, roll_rate, roll_curve);
}

static void stop_live_roll(void)
{
    if (roll_trk >= 0 && roll_trk < SQ_NTRK) {
        uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
        const SeqTrack *tr = &seq_live_pat(p)->trk[roll_trk];
        eng_post_sq(0, PART(tr->inst, tr->algo), (int)roll_trk, 60, 0);
    }
    roll_trk = -1;
    eng_live_roll_set(-1, roll_rate, roll_curve);
}

static void cancel_live_roll(void)
{
    bk10_down = 0;
    retrig_edit = 0;
    stop_live_roll();
}

static void ensure_step_note(SeqPat *ep, uint8_t trk, uint8_t s)
{
    SeqStep *stp = seq_step_get_mut(ep, trk, s);
    if (!stp) return;
    if (!(stp->flags & SQF_NOTE)) {
        stp->flags |= SQF_NOTE;
        if (!stp->notes[0])
            stp->notes[0] = (uint8_t)((ep->trk[trk].drum_bus ? 60u : brush_of(trk)) + 1u);
        if (!stp->vel) stp->vel = 127;
        if (!stp->len) stp->len = 4;
    }
}

/* Audio-clock live rolls now run sample-accurately in synth.c (live_roll_audio_tick)! */
static void live_roll_fire(uint32_t now_ms) { (void)now_ms; }

/* ---- Screen Drawing (GRID / TRACKS / TB-3PO / TRIG / CHAIN / SIDE / SONG / POOL) ----- */
static void draw_header(const UiSeqView *v, const char *title, const char *ctx)
{
    char tile_s[12], short_s[6], *p;
    const char *tile_p = 0, *short_p = 0, *right_p = ctx;
    uint8_t tile_bg = G_WH, right_acc = 0u;
    int trk_mode = (v->mode == UISQ_GRID || v->mode == UISQ_TRACKS ||
                    v->mode == UISQ_TB3PO || v->mode == UISQ_TRIG || v->mode == UISQ_POOL);

    if (v->hold_step != 0xFFu && trk_mode) {
        p = u_puts(tile_s, "STEP ");
        u_puti(p, (int)(v->hold_step & 15u) + 1);
        u_puti(short_s, (int)(v->hold_step & 15u) + 1);
        tile_p = tile_s; short_p = short_s; tile_bg = G_AC;
    } else if (trk_mode) {
        u_puti(tile_s, (int)v->trk + 1);
        tile_p = tile_s; tile_bg = G_WH;
    }

    if (fill_down) {
        right_p = "FILL"; right_acc = 1u;
    } else if (chromatic && v->mode == UISQ_GRID) {
        right_p = "CHRM"; right_acc = 1u;
    } else if (ctx && ctx[0] &&
               ((ctx[0] == 'M' && ctx[1] == 'U' && ctx[2] == 'T') ||
                (ctx[0] == 'M' && ctx[1] == 'O' && ctx[2] == 'D'))) {
        right_acc = 1u;
    }

    ui_draw_header(tile_p, short_p, tile_bg, title, right_p, right_acc);
}

static void draw_grid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const InstDef *def = insts[tr->inst < NINST ? tr->inst : 0];
    char sub[28], s0[10], s1[10], s2[10], s3[10], *p;
    int i;

    if (tr->mute && !tr->solo) u_puts(sub, "MUTED");
    else u_puts(sub, h1_algo_name(tr->inst, tr->algo));
    draw_header(v, def->name, sub);

    /* Zone 2 */
    if (v->hold_step != 0xFFu) {
        char nm[28];
        uint8_t slk;
        p = u_puts(nm, "S"); if (v->hold_step + 1u < 10u) *p++ = '0';
        p = u_puti(p, (int)v->hold_step + 1);
        if (seq_lock_get(pat, v->trk, v->hold_step, SQLP_SOUND, &slk)) {
            p = u_puts(p, " ");
            if ((slk & 0x80u) && (slk & 0x7Fu) < SOUND_POOL_COUNT)
                p = u_puts(p, sound_pool[slk & 0x7Fu].name);
            else
                p = u_puts(p, h1_algo_name(tr->inst, slk));
        } else {
            p = u_puts(p, " LOCKS ");
            p = u_puti(p, (int)seq_lock_used(pat));
            p = u_puts(p, "/128");
        }
        draw_tab_msg(nm);
    } else if (bk10_down) {
        char rm[24];
        p = u_puts(rm, "ROLL ");
        p = u_puts(p, RETRIG_RATE_NM[roll_rate < 7u ? roll_rate : 2u]);
        p = u_puts(p, " ");
        u_puts(p, RETRIG_CRV_NM[roll_curve & 3u]);
        draw_tab_msg(rm);
    } else if (!away && v->hold_step == 0xFFu &&
               (edit_down == 2u || (edit_down == 1u && (uint32_t)(seq_now_ms - edit_down_ms) >= 180u))) {
        draw_tab_msg("LENGTH + SPEED");
    } else if (v->rec_mode == 2 && armed) {
        draw_tab_msg(opt[OPT_RECSTART] ? "PRESS PLAY TO REC" : "1ST NOTE STARTS REC");
    } else {
        int npg = iclamp(((int)tr->len + 15) >> 4, 1, 4);
        if (npg > 1) {
            char g0[14], *gp;
            if (page_pin && v->play_step != 0xFFu && (v->play_step >> 4) != v->page) {
                gp = u_puts(g0, "LOCK ");
                gp = u_puti(gp, (int)v->page + 1);
                *gp++ = '/'; u_puti(gp, npg);
            } else {
                gp = u_puts(g0, "BAR ");
                gp = u_puti(gp, (int)v->page + 1);
                *gp++ = '/';
                u_puti(gp, npg);
            }
            { const char *tabs[2] = {g0, "PAT"}; ui_draw_pills(27.0f, tabs, 2, 0); }
        } else {
            static const char *const SEQ_TABS[2] = {"GRID", "PAT"};
            ui_draw_pills(27.0f, SEQ_TABS, 2, 0);
        }
    }

    /* 16 Step Pads (W1..W16) */
    g_color(G_ACCENT);
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(v->page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, v->trk, s);
        f32 x = 3.5f + (f32)(i & 7) * 29.5f;
        f32 num_y = i < 8 ? 50.0f : 115.0f;
        f32 pad_y = i < 8 ? 61.0f : 126.0f;
        f32 lock_y = i < 8 ? 104.5f : 169.5f;
        f32 play_y = i < 8 ? 108.5f : 173.5f;
        int active = stp && (stp->flags & SQF_NOTE);
        int locked = stp && (stp->lock_idx != SQ_LOCK_NONE || (stp->flags & SQF_LOCK));
        int slide = stp && (stp->flags & SQF_SLIDE);
        int play = (v->play_step == s);
        char nb[8];

        u_puti(nb, (int)s + 1);
        g_color(G_WHITE);
        g_text(x + 13.5f, num_y, nb, 8.0f, 1.2f, play ? 1.0f : 0.48f, 1);
        g_color(play ? G_WHITE : G_ACCENT);
        if (active) g_rect(x, pad_y, 27.0f, 39.0f, play ? 0.36f : 0.18f);
        draw_box(x, pad_y, 27.0f, 39.0f, play ? 2.2f : 1.0f, active ? 0.98f : (play ? 0.90f : 0.32f));
        if (active) {
            if (tr->drum_bus) {
                g_disc(x + 13.5f, pad_y + 19.5f, 5.2f, 1.0f);
            } else if (stp->notes[0]) {
                fmt_note(nb, (uint8_t)(stp->notes[0] - 1u));
                if (stp->notes[1]) u_puts(nb + (nb[2] ? 3 : 2), "+");
                draw_fit(x + 13.5f, pad_y + 15.0f, nb, 9.5f, 24.0f, 1.0f, 1);
            }
        } else if (stp && (stp->flags & SQF_LOCK)) {
            draw_diamond(x + 13.5f, pad_y + 19.5f, 4.5f, 0.90f);
        }
        if (active && stp->cond != SQC_ALWAYS) draw_diamond(x + 21.5f, pad_y + 5.0f, 2.3f, 0.98f);
        if (locked) g_disc(x + 8.0f, lock_y, 1.9f, 0.96f);
        if (slide)  g_line(x + 13.5f, lock_y, x + 21.0f, lock_y, 1.8f, 0.95f);
        if (play)   g_rect(x + 3.0f, play_y, 21.0f, 3.0f, 1.0f);
    }
    g_color(G_WHITE);

    /* Bottom Strip: Inline Step Retrig Editor, Live Roll strip, Hold EDIT, or SRC K1..K4 */
    if (retrig_edit && v->hold_step != 0xFFu) {
        uint8_t rb = 0u;
        (void)seq_lock_get(pat, v->trk, v->hold_step, SQLP_RETRIG, &rb);
        if (rb) {
            u_puts(s0, RETRIG_RATE_NM[(rb & 7u) < 7u ? (rb & 7u) : 2u]);
            u_puti(s1, (int)(((rb >> 3) & 7u) + 1u));
            u_puts(s2, RETRIG_CRV_NM[(rb >> 6) & 3u]);
            u_puts(s3, "ON");
        } else {
            u_puts(s0, "--"); u_puts(s1, "1"); u_puts(s2, "FLAT"); u_puts(s3, "OFF");
        }
        draw_strip4("RATE", s0, "COUNT", s1, "CURVE", s2, "RETRIG", s3);
    } else if (bk10_down && v->hold_step == 0xFFu) {
        u_puts(s0, RETRIG_RATE_NM[roll_rate < 7u ? roll_rate : 2u]);
        u_puts(s1, RETRIG_CRV_NM[roll_curve & 3u]);
        u_puti(u_puts(s2, "T"), (int)(roll_trk >= 0 ? roll_trk : v->trk) + 1);
        u_puts(s3, "LIVE");
        draw_strip4("RATE", s0, "CURVE", s1, "TRACK", s2, "ROLL", s3);
    } else if (!away && edit_down != 0 && v->hold_step == 0xFFu) {
        u_puti(s0, tr->len);
        u_puts(s1, SPD_NM[tr->speed < SQ_NSPEED ? tr->speed : SQ_SPD_1]);
        u_puts(u_puti(s2, pat->swing), "%");
        u_puti(s3, pat->mlen);
        draw_strip4("LEN", s0, "SPEED", s1, "SEQ SWG", s2, "PAT LEN", s3);
    } else {
        char num[4][10];
        uint8_t lk_mask = 0u;
        int step_held = (v->hold_step != 0xFFu);
        for (i = 0; i < 4; i++) {
            TrackStrip strip = tr->strip;
            uint8_t val = *h1_src_at(&strip, tr->inst, tr->algo, i), lk;
            int lv = (v->hold_step == 0xFFu && src_lock(tr, i) < SQLP_COUNT) ? ui_seq_live_lock_val(v->trk, src_lock(tr, i)) : -1;
            if (v->hold_step != 0xFFu && src_lock(tr, i) < SQLP_COUNT && seq_lock_get(pat, v->trk, v->hold_step, src_lock(tr, i), &lk)) {
                val = lk;
                lk_mask |= (uint8_t)(1u << i);
            } else if (lv >= 0) {
                val = (uint8_t)lv;
            }
            if (tr->inst == MACH_DT_SMP && i == 0) {
                int semi = ((int)val - 50) * 24;
                semi = (semi + (val >= 50 ? 25 : -25)) / 50;
                char *q = num[i];
                if (semi > 0) *q++ = '+';
                u_puti(q, semi);
            } else if (tr->inst == MACH_DT_SMP && i == 2 && !dtsmp_sample_is_scw(tr->algo) && val >= 100u) {
                u_puts(num[i], "LOOP");
            } else if (tr->inst == MACH_DT_SMP && i == 2 && !dtsmp_sample_is_scw(tr->algo) && val == 99u) {
                u_puts(num[i], "FULL");
            } else if (*h1_src_text(tr->inst, tr->algo, i, val)) {
                u_puts(num[i], h1_src_text(tr->inst, tr->algo, i, val));
            } else {
                u_puti(num[i], val);
            }
        }
        draw_strip4_lk(src_knob(tr, 0), num[0], src_knob(tr, 1), num[1], src_knob(tr, 2), num[2], src_knob(tr, 3), num[3],
                       lk_mask, step_held);
    }
}

static void draw_tracks(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *sel = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char s0[10], s1[10], s2[10], s3[10];
    int t;
    draw_header(v, "TRACKS", h1_algo_name(sel->inst, sel->algo));
    if (v->hold_step != 0xFFu) {
        char nm[28], *p = u_puts(nm, "S");
        if (v->hold_step + 1u < 10u) *p++ = '0';
        p = u_puti(p, (int)v->hold_step + 1);
        p = u_puts(p, " TRACK LOCK ");
        p = u_puti(p, (int)seq_lock_used(pat));
        u_puts(p, "/128");
        draw_tab_msg(nm);
    } else {
        static const char *const SEL_TABS[2] = {"TRACKS", "KEYS"};
        ui_draw_pills(27.0f, SEL_TABS, 2, 0);
    }
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        f32 x = 5.0f + (f32)(t & 3) * 58.0f;
        f32 y = t < 4 ? 49.0f : 114.0f;
        int picked_t = (t == (int)v->trk);
        const int off = seq_trk_silent(pat, t);
        char tn[4] = {'T', (char)('1' + t), 0, 0};
        g_color(picked_t ? G_ACCENT : G_WHITE);
        if (picked_t) g_rect(x, y, 54.0f, 58.0f, 0.16f);
        draw_box(x, y, 54.0f, 58.0f, picked_t ? 2.0f : 1.0f, off ? 0.28f : (picked_t ? 1.0f : 0.45f));
        g_color(G_WHITE);
        g_text(x + 4.0f, y + 4.0f, tn, 9.0f, 1.3f, off ? 0.4f : 0.95f, 0);
        if (tr->solo) g_text(x + 50.0f, y + 4.0f, "S", 9.0f, 1.4f, 1.0f, 2);     /* (heard, though muted) */
        else if (tr->mute) g_text(x + 50.0f, y + 4.0f, "M", 9.0f, 1.4f, 0.6f, 2);
        draw_fit(x + 27.0f, y + 21.0f, insts[tr->inst]->name, 10.0f, 48.0f, off ? 0.35f : 1.0f, 1);
        g_line(x + 5.0f, y + 46.0f, x + 49.0f, y + 46.0f, 2.0f, 0.25f);
        g_color(G_ACCENT);
        g_line(x + 5.0f, y + 46.0f, x + 5.0f + 44.0f * ((f32)tr->level * 0.01f), y + 46.0f, 3.6f, off ? 0.3f : 0.95f);
        if (act_ttl[t] > 0) g_disc(x + 27.0f, y + 8.0f, 2.8f, 1.0f);
    }
    g_color(G_WHITE);
    {
        int h0 = ui_seq_hold_lock_val(v->trk, SQLP_LEVEL);
        int h1 = ui_seq_hold_lock_val(v->trk, SQLP_PAN);
        int h2 = ui_seq_hold_lock_val(v->trk, SQLP_SEND_RV);
        int h3 = ui_seq_hold_lock_val(v->trk, SQLP_SEND_EC);
        int lv0 = h0 >= 0 ? h0 : ui_seq_live_lock_val(v->trk, SQLP_LEVEL);
        int lv1 = h1 >= 0 ? h1 : ui_seq_live_lock_val(v->trk, SQLP_PAN);
        int lv2 = h2 >= 0 ? h2 : ui_seq_live_lock_val(v->trk, SQLP_SEND_RV);
        int lv3 = h3 >= 0 ? h3 : ui_seq_live_lock_val(v->trk, SQLP_SEND_EC);
        uint8_t lk_mask = (uint8_t)((h0 >= 0 ? 1u : 0u) | (h1 >= 0 ? 2u : 0u) | (h2 >= 0 ? 4u : 0u) | (h3 >= 0 ? 8u : 0u));
        u_puti(s0, lv0 >= 0 ? lv0 : sel->level);
        u_puti(s1, lv1 >= 0 ? (lv1 - 50) : sel->pan);
        u_puti(s2, lv2 >= 0 ? lv2 : sel->rev_send);
        u_puti(s3, lv3 >= 0 ? lv3 : sel->del_send);
        if (v->hold_step != 0xFFu && lk_mask) {
            int dt = v->trk < SQ_NTRK ? (int)v->trk : 0;
            f32 dx = 5.0f + (f32)(dt & 3) * 58.0f + 27.0f;
            f32 dy = dt < 4 ? 110.5f : 176.0f;
            g_color(G_ACCENT);
            draw_diamond(dx, dy, 3.0f, 1.0f);
            g_color(G_WHITE);
        }
        draw_strip4_lk("LEVEL", s0, "PAN", s1, "VERB", s2, "ECHO", s3, lk_mask, v->hold_step != 0xFFu);
    }
}

static void draw_tb3po(const UiSeqView *v)
{
    static const char *const TB_TABS[2] = {"GEN", "KEY"};
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const SeqTb3po *g = seq_tb3po_get(v->pat, v->trk);
    int len = tr->len ? (int)tr->len : 16;
    int lo = 127, hi = 0, i, n;
    char hdr_r[28], sub_l[16], sub_r[16], nb[8], s0[8], s1[8], s2[8], s3[8], *p;

    if (!g) return;
    if (len > SQ_NSTEP) len = SQ_NSTEP;
    p = u_puts(hdr_r, "T");
    p = u_puti(p, (int)v->trk + 1);
    p = u_puts(p, " ");
    u_puts(p, h1_algo_name(tr->inst, tr->algo));
    draw_header(v, "TB-3PO", hdr_r);
    ui_draw_pills(27.0f, TB_TABS, 2, v->tb_page & 1u);

    p = u_puts(sub_l, TB_ROOT_NM[g->root % 12u]);
    p = u_puts(p, " ");
    p = u_puts(p, TB3PO_SCALE_NAMES[g->scale < SQ_TB3PO_NSCALES ? g->scale : 0u]);
    p = u_puts(p, " ");
    u_puts(p, TB3PO_STYLE_NAMES[seq_tb3po_get_style(v->pat, v->trk)]);
    u_puthex4(u_puts(sub_r, "SEED "), g->seed & 0xFFFFu);
    g_text(6.0f, 49.0f, sub_l, 9.5f, 1.35f, 0.78f, 0);
    if (len > 16) {
        char bb[8], *bp = u_puts(bb, "B");
        bp = u_puti(bp, (int)v->page + 1);
        *bp++ = '/';
        u_puti(bp, iclamp((len + 15) >> 4, 1, 4));
        g_text(132.0f, 49.0f, bb, 9.5f, 1.35f, 0.92f, 1);
    }
    g_text(234.0f, 49.0f, sub_r, 9.5f, 1.35f, 0.72f, 2);

    for (i = 0; i < len; i++) {
        const SeqStep *stp = seq_step_get(pat, v->trk, (uint8_t)i);
        if (stp && (stp->flags & SQF_NOTE) && stp->notes[0]) {
            int nt = (int)stp->notes[0] - 1;
            if (nt < lo) lo = nt;
            if (nt > hi) hi = nt;
        }
    }
    if (lo > hi) lo = hi = 12 * ((int)g->base_oct + 1) + (int)g->root;
    lo -= 2;
    hi += 2;
    if (hi - lo < 14) hi = lo + 14;

    /* Root-octave horizontal guide lines */
    for (n = lo; n <= hi; n++) {
        int droot = (n - (int)g->root) % 12;
        if (droot < 0) droot += 12;
        if (droot == 0) {
            f32 gy = 140.0f - (f32)(n - lo) * (76.0f / (f32)(hi - lo));
            g_rect(25.0f, gy + 2.0f, 211.0f, 1.0f, 0.18f);
            fmt_note(nb, (uint8_t)iclamp(n, 0, 127));
            g_text(4.0f, gy - 3.0f, nb, 7.5f, 1.1f, 0.45f, 0);
        }
    }

    /* 16-step pitch-roll + playhead + slide connectors + AC/SL rows */
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(v->page * 16u + (uint8_t)i);
        f32 x = 25.0f + (f32)i * 13.0f + (f32)((i >> 2) * 2);
        const SeqStep *stp = s < (uint8_t)len ? seq_step_get(pat, v->trk, s) : 0;
        const SeqStep *nx = s < (uint8_t)len ? seq_step_get(pat, v->trk, (uint8_t)((s + 1u) % (uint8_t)len)) : 0;
        int on = stp && (stp->flags & SQF_NOTE) && stp->notes[0];
        int acc = on && (stp->flags & SQF_ACC);
        int sl_out = on && nx && (nx->flags & (SQF_NOTE | SQF_SLIDE)) == (SQF_NOTE | SQF_SLIDE) && nx->notes[0];

        if (s >= (uint8_t)len) {
            g_rect(x + 4.0f, 142.0f, 3.0f, 2.0f, 0.18f);
            continue;
        }
        if (v->play_step == s)
            g_rect(x, 62.0f, 11.0f, 83.0f, 0.13f);
        if (on) {
            int nt = (int)stp->notes[0] - 1;
            f32 y = 140.0f - (f32)(nt - lo) * (76.0f / (f32)(hi - lo));
            g_rect(x, y, 11.0f, 5.0f, acc ? 1.0f : 0.68f);
            if (sl_out && i < 15) {
                int nnt = (int)nx->notes[0] - 1;
                f32 nx_x = 25.0f + (f32)(i + 1) * 13.0f + (f32)(((i + 1) >> 2) * 2);
                f32 ny = 140.0f - (f32)(nnt - lo) * (76.0f / (f32)(hi - lo));
                g_line(x + 11.0f, y + 2.5f, nx_x, ny + 2.5f, 1.4f, 0.95f);
            }
        } else {
            g_rect(x + 4.0f, 142.0f, 3.0f, 2.0f, 0.22f);
        }
        g_rect(x + 1.0f, 155.0f, 9.0f, 4.0f, acc ? 1.0f : 0.20f);
        g_rect(x + 1.0f, 167.0f, 9.0f, 4.0f, sl_out ? 0.88f : 0.20f);
    }
    g_text(5.0f, 153.0f, "AC", 7.5f, 1.15f, 0.55f, 0);
    g_text(5.0f, 165.0f, "SL", 7.5f, 1.15f, 0.55f, 0);

    if ((v->tb_page & 1u) == 0u) {
        u_puts(u_puti(s0, g->density), "%");
        u_puts(u_puti(s1, g->accent), "%");
        u_puts(u_puti(s2, g->slide), "%");
        u_puts(s3, TB3PO_STYLE_NAMES[seq_tb3po_get_style(v->pat, v->trk)]);
        draw_strip4("DENS", s0, "ACCENT", s1, "SLIDE", s2, "STYLE", s3);
    } else {
        u_puts(s0, TB_ROOT_NM[g->root % 12u]);
        u_puts(s1, TB3PO_SCALE_NAMES[g->scale < SQ_TB3PO_NSCALES ? g->scale : 0u]);
        u_puti(s2, g->oct_range);
        if (g->mutate_bars) u_puts(u_puti(s3, g->mutate_bars), "B");
        else u_puts(s3, "OFF");
        draw_strip4("ROOT", s0, "SCALE", s1, "OCTS", s2, "MUTATE", s3);
    }
}

/* 6 banks x 4 knobs on UISQ_TRIG Tab 2 (LOCKS) covering ALL 24 per-track lockable settings.
 * Bank 0 (MAIN) preserves CUTOFF / RESO / DRIVE(REL) / DECAY as default for 100% compatibility! */
#define NLOCK_BANKS 6
static const uint8_t LOCK_BANKS[NLOCK_BANKS][4] = {
    {SQLP_CUTOFF,   SQLP_RESO,    SQLP_DRIVE,  SQLP_DECAY},
    {SQLP_FENV,     SQLP_FTYPE,   SQLP_ATTACK, SQLP_DTYPE},
    {SQLP_SRC0,     SQLP_SRC1,    SQLP_SRC2,   SQLP_SRC3},
    {SQLP_LFO_WAVE, SQLP_LFO_SPD, SQLP_LFO_DEP, SQLP_LFO_DEST},
    {SQLP_LEVEL,    SQLP_PAN,     SQLP_SEND_RV, SQLP_SEND_EC},
    {SQLP_LFO_MODE, SQLP_CHORUS,  SQLP_SOUND,  SQLP_RETRIG}
};
static const char *const LOCK_BANK_NM[NLOCK_BANKS] = {"MAIN", "ENV+", "SRC", "LFO", "TRK", "MOD"};

static const char *lock_param_name(const SeqTrack *tr, uint8_t slot)
{
    switch (slot) {
    case SQLP_SRC0: case SQLP_SRC1: case SQLP_SRC2: case SQLP_SRC3:
        return src_knob(tr, (int)slot);
    case SQLP_CUTOFF:   return "CUTOFF";
    case SQLP_RESO:     return "RESO";
    case SQLP_DRIVE:    return (tr->inst == MACH_JUNO || tr->inst == MACH_SYNTH) ? "REL" : "DRIVE";
    case SQLP_DECAY:    return "DECAY";
    case SQLP_FENV:     return "F.ENV";
    case SQLP_FTYPE:    return tr->inst == MACH_JUNO ? "HPF" : "FTYPE";
    case SQLP_ATTACK:   return tr->inst == MACH_BASS ? "SUS" : "ATK";
    case SQLP_DTYPE:    return (tr->inst == MACH_JUNO || tr->inst == MACH_SYNTH || tr->inst == MACH_FM) ? "SUS"
                             : tr->inst == MACH_BASS ? "SLIDE" : "DTYPE";
    case SQLP_LFO_WAVE: return "WAVE";
    case SQLP_LFO_SPD:  return "SPEED";
    case SQLP_LFO_DEP:  return "DEPTH";
    case SQLP_LFO_DEST: return "DEST";
    case SQLP_LFO_MODE: return "LMODE";
    case SQLP_LEVEL:    return "LEVEL";
    case SQLP_PAN:      return "PAN";
    case SQLP_SEND_RV:  return "VERB";
    case SQLP_SEND_EC:  return "ECHO";
    case SQLP_CHORUS:   return "CHOR";
    case SQLP_SOUND:    return "SOUND";
    case SQLP_RETRIG:   return "RETRIG";
    default:            return "-";
    }
}

static int lock_param_base(const SeqTrack *tr, uint8_t trk, uint8_t slot)
{
    const SeqChain *ch = seq_chain_live();
    switch (slot) {
    case SQLP_SRC0: case SQLP_SRC1: case SQLP_SRC2: case SQLP_SRC3: return tr->strip.src[slot];
    case SQLP_CUTOFF:   return tr->strip.flt[0];
    case SQLP_RESO:     return tr->strip.flt[1];
    case SQLP_FENV:     return tr->strip.flt[2];
    case SQLP_FTYPE:    return tr->strip.flt[3];
    case SQLP_ATTACK:   return tr->strip.amp[0];
    case SQLP_DECAY:    return tr->strip.amp[1];
    case SQLP_DTYPE:    return tr->strip.amp[2];
    case SQLP_DRIVE:    return tr->strip.amp[3];
    case SQLP_LFO_WAVE: return tr->strip.lfo[0];
    case SQLP_LFO_SPD:  return tr->strip.lfo[1];
    case SQLP_LFO_DEP:  return tr->strip.lfo[2];
    case SQLP_LFO_DEST: return tr->strip.lfo[3];
    case SQLP_LFO_MODE: return tr->strip.lfo_mode;
    case SQLP_LEVEL:    return tr->level;
    case SQLP_PAN:      return (int)tr->pan + 50;
    case SQLP_SEND_RV:  return tr->rev_send;
    case SQLP_SEND_EC:  return tr->del_send;
    case SQLP_CHORUS:   return (int)((ch->chorus_mask >> (trk & 7u)) & 1u);
    case SQLP_SOUND:    return tr->algo;
    case SQLP_RETRIG:   return 0;
    default:            return 0;
    }
}

static int lock_param_hi(const SeqTrack *tr, uint8_t slot)
{
    switch (slot) {
    case SQLP_FTYPE:    return tr->inst == MACH_JUNO ? 3 : (FLT_NTYPES - 1);
    case SQLP_DTYPE:    return DR_IS(tr->inst) ? 6 : 100;
    case SQLP_LFO_WAVE: return 5;
    case SQLP_LFO_DEST: return LFOD_COUNT - 1;
    case SQLP_LFO_MODE: return LFO_NMODES - 1;
    case SQLP_CHORUS:   return 1;
    case SQLP_SOUND:    return NALGOS(tr->inst) - 1;
    case SQLP_RETRIG:   return 8;
    default:            return 100;
    }
}

static int lock_param_is_enum(const SeqTrack *tr, uint8_t slot)
{
    return slot == SQLP_FTYPE || slot == SQLP_LFO_WAVE || slot == SQLP_LFO_DEST ||
           slot == SQLP_LFO_MODE || slot == SQLP_CHORUS || slot == SQLP_SOUND ||
           slot == SQLP_RETRIG || (slot == SQLP_DTYPE && DR_IS(tr->inst));
}

static void lock_fmt_val(char *dst, const SeqTrack *tr, uint8_t slot, int has, uint8_t v)
{
    static const char *const FT_NM[5] = {"LP2", "LP4", "BP", "HP2", "DJ"};
    static const char *const LW_NM[6] = {"SIN", "TRI", "SAW", "SQR", "S&H", "DRF"};
    static const char *const LM_NM[3] = {"FREE", "TRIG", "ONE"};
    static const char *const LD_NM[LFOD_COUNT] = {"CUT", "PIT", "AMP", "PAN", "K1", "K2", "K3", "K4"};
    if (!has) { u_puts(dst, "--"); return; }
    switch (slot) {
    case SQLP_FTYPE:    u_puts(dst, v < 5u ? FT_NM[v] : "LP2"); break;
    case SQLP_DTYPE:
        if (DR_IS(tr->inst)) u_puts(dst, dr_dist_name[v < 7u ? v : 0u]);
        else u_puti(dst, v);
        break;
    case SQLP_LFO_WAVE: u_puts(dst, v < 6u ? LW_NM[v] : "SIN"); break;
    case SQLP_LFO_DEST: u_puts(dst, v < LFOD_COUNT ? LD_NM[v] : "CUT"); break;
    case SQLP_LFO_MODE: u_puts(dst, v < 3u ? LM_NM[v] : "FREE"); break;
    case SQLP_PAN: {
        int pv = (int)v - 50;
        if (pv == 0) u_puts(dst, "C");
        else if (pv < 0) u_puti(u_puts(dst, "L"), -pv);
        else u_puti(u_puts(dst, "R"), pv);
        break;
    }
    case SQLP_CHORUS:   u_puts(dst, v ? "ON" : "OFF"); break;
    case SQLP_SOUND:    u_puti(dst, (v & 0x80u) ? (int)(v & 0x7Fu) + 1 : (int)v + 1); break;
    case SQLP_RETRIG:   u_puti(dst, v ? (int)(((v >> 3) & 7u) + 1u) : 1); break;
    default:            u_puti(dst, v); break;
    }
}

static void draw_trig(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const SeqStep *stp = seq_step_get(pat, v->trk, v->step);
    SeqLockEntry lk;
    int has_lk = seq_step_lock_unpack(pat, stp, &lk);
    char hdr[16], sub[20], s0[10], s1[10], s2[10], s3[10], *p;
    static const char *const TT[3] = {"TRIG", "COND", "LOCKS"};
    int tab = v->trig_page % 3u;
    p = u_puts(hdr, "STEP "); if (v->step + 1u < 10u) *p++ = '0'; u_puti(p, (int)v->step + 1);
    if (tab == 2) {
        p = u_puti(sub, (int)seq_lock_used(pat));
        u_puts(p, "/128");
    } else if (has_lk && lk.v[SQLP_SOUND] != 0xFFu) {
        uint8_t sl = lk.v[SQLP_SOUND];
        if ((sl & 0x80u) && (sl & 0x7Fu) < SOUND_POOL_COUNT)
            u_puts(sub, sound_pool[sl & 0x7Fu].name);
        else
            u_puts(sub, h1_algo_name(tr->inst, sl));
    } else if (stp && (stp->flags & SQF_LOCK) && !(stp->flags & SQF_NOTE)) {
        u_puts(sub, "LOCK ONLY");
    } else {
        u_puts(sub, stp ? "ACTIVE" : "EMPTY");
    }
    draw_header(v, hdr, sub);
    ui_draw_pills(27.0f, TT, 3, tab);

    /* Center visual summary card */
    draw_box(8.0f, 54.0f, 224.0f, 122.0f, 1.0f, 0.34f);
    {
        char info[36];
        p = u_puts(info, "T"); p = u_puti(p, (int)v->trk + 1);
        p = u_puts(p, " "); u_puts(p, insts[tr->inst]->name);
        draw_fit(18.0f, 64.0f, info, 12.0f, 130.0f, 0.92f, 0);
        if (tab == 2) {
            uint8_t lb = lock_bank % NLOCK_BANKS;
            p = u_puts(info, "LOCKS "); p = u_puti(p, (int)seq_lock_used(pat));
            p = u_puts(p, "/128  "); p = u_puti(p, (int)lb + 1);
            p = u_puts(p, "/6 "); u_puts(p, LOCK_BANK_NM[lb]);
            draw_fit(18.0f, 92.0f, info, 10.5f, 204.0f, 0.95f, 0);
            draw_fit(18.0f, 120.0f, "OCT-/+: BANK  CCW<0: CLR", 9.5f, 204.0f, 0.62f, 0);
        } else if (has_lk && lk.v[SQLP_RETRIG]) {
            fmt_retrig_toast(info, lk.v[SQLP_RETRIG]);
            draw_fit(18.0f, 92.0f, info, 11.0f, 200.0f, 0.95f, 0);
            draw_fit(18.0f, 120.0f, "ALGORITHM: SOUND LOCK", 9.5f, 204.0f, 0.62f, 0);
        } else {
            draw_fit(18.0f, 92.0f, "SELECT: SCROLL STEPS", 10.0f, 204.0f, 0.62f, 0);
            draw_fit(18.0f, 120.0f, "ALGORITHM: SOUND LOCK", 9.5f, 204.0f, 0.62f, 0);
        }
        draw_fit(18.0f, 144.0f, "EDIT: TRIG / COND / LOCKS", 9.5f, 204.0f, 0.62f, 0);
    }

    if (tab == 0) {
        if (stp && stp->notes[0]) fmt_note(s0, (uint8_t)(stp->notes[0] - 1u));
        else u_puts(s0, "--");
        u_puti(s1, stp ? stp->vel : 127);
        u_puti(s2, stp ? stp->len : 4);
        u_puti(s3, stp ? stp->micro : 0);
        draw_strip4("NOTE", s0, "VEL", s1, "LEN", s2, "UTIME", s3);
    } else if (tab == 1) {
        uint8_t rb = has_lk ? lk.v[SQLP_RETRIG] : 0u;
        int rcnt = rb ? (int)(((rb >> 3) & 7u) + 1u) : (stp ? (int)stp->ratchet : 1);
        int rrate = rb ? (int)(rb & 7u) : (stp ? (stp->rat_rate == 2 ? 6 : stp->rat_rate == 1 ? 4 : 2) : 4);
        cond_name(s0, stp ? stp->cond : SQC_ALWAYS);
        u_puts(s1, (stp && (stp->flags & SQF_SLIDE)) ? "ON" : "OFF");
        if (rcnt <= 1) u_puts(s2, "OFF");
        else u_puti(s2, rcnt);
        u_puts(s3, RETRIG_RATE_NM[rrate < 7 ? rrate : 2]);
        draw_strip4("COND", s0, "SLIDE", s1, "RETRIG", s2, "RATE", s3);
    } else {
        const uint8_t *lp = LOCK_BANKS[lock_bank % NLOCK_BANKS];
        int h0 = has_lk && (lp[0] == SQLP_RETRIG ? lk.v[lp[0]] != 0u : lk.v[lp[0]] != 0xFFu);
        int h1 = has_lk && (lp[1] == SQLP_RETRIG ? lk.v[lp[1]] != 0u : lk.v[lp[1]] != 0xFFu);
        int h2 = has_lk && (lp[2] == SQLP_RETRIG ? lk.v[lp[2]] != 0u : lk.v[lp[2]] != 0xFFu);
        int h3 = has_lk && (lp[3] == SQLP_RETRIG ? lk.v[lp[3]] != 0u : lk.v[lp[3]] != 0xFFu);
        lock_fmt_val(s0, tr, lp[0], h0, lk.v[lp[0]]);
        lock_fmt_val(s1, tr, lp[1], h1, lk.v[lp[1]]);
        lock_fmt_val(s2, tr, lp[2], h2, lk.v[lp[2]]);
        lock_fmt_val(s3, tr, lp[3], h3, lk.v[lp[3]]);
        draw_strip4(lock_param_name(tr, lp[0]), s0, lock_param_name(tr, lp[1]), s1,
                    lock_param_name(tr, lp[2]), s2, lock_param_name(tr, lp[3]), s3);
    }
}

static void draw_pool(const UiSeqView *v)
{
    static const char *const B_NM[POOL_NBANKS] = {
        "KICKS", "SNARE", "HATS", "PERC", "BASS", "LEADS", "CHORD", "PADS", "USER 1", "USER 2"
    };
    uint8_t pg = (uint8_t)(pool_cur >> 3);
    int is_user, i;
    char hdr[24], ctx[16], *p;
    if (pg >= POOL_NBANKS) pg = (uint8_t)(POOL_NBANKS - 1u);
    is_user = (pg >= 8u);
    /* Persistent bank sub-page title (track number is already in left header tile) */
    u_puts(hdr, B_NM[pg]);
    p = u_puti(ctx, (int)pg + 1);
    p = u_puts(p, "/10 ");
    if (is_user) {
        uint8_t u_num = (uint8_t)(pool_cur - SOUND_POOL_COUNT + 1u);
        p = u_puts(p, "U");
        if (u_num < 10u) *p++ = '0';
        u_puti(p, (int)u_num);
    } else {
        p = u_puts(p, "#");
        if (pool_cur + 1u < 10u) *p++ = '0';
        u_puti(p, (int)pool_cur + 1);
    }
    draw_header(v, hdr, ctx);
    if (is_user && up_hold_wi >= 0 && !up_hold_fired) {
        draw_tab_msg("HOLD W1..W8: SAVE");
    } else if (is_user) {
        ui_draw_pills(27.0f, &B_NM[8], 2, (int)(pg - 8u));
    } else {
        uint8_t base = (uint8_t)(pg & 4u);       /* show 4 bank tabs: 0..3 (DRUMS) or 4..7 (SYNTHS) */
        ui_draw_pills(27.0f, &B_NM[base], 4, (int)(pg & 3u));
    }

    for (i = 0; i < 8; i++) {
        f32 x = 5.0f + (f32)(i & 1) * 116.0f;
        f32 y = 48.0f + (f32)(i >> 1) * 33.0f;
        char idx_s[6];
        if (is_user) {
            uint8_t u_idx = (uint8_t)((pg - 8u) * 8u + (uint8_t)i);
            const UserPreset *up = &upresets.slot[u_idx];
            int sel = ((uint8_t)(SOUND_POOL_COUNT + u_idx) == pool_cur);
            int holding = (up_hold_wi == i && !up_hold_fired);
            idx_s[0] = 'U';
            idx_s[1] = (char)('0' + (u_idx + 1u) / 10u);
            idx_s[2] = (char)('0' + (u_idx + 1u) % 10u);
            idx_s[3] = 0;
            g_color((sel || holding) ? G_ACCENT : G_WHITE);
            if (holding) {
                uint32_t el = (seq_now_ms >= up_hold_ms) ? (seq_now_ms - up_hold_ms) : 0u;
                f32 frac = clampf((f32)el * (1.0f / 1000.0f), 0.0f, 1.0f);
                g_rect(x + 1.0f, y + 1.0f, maxf(4.0f, 110.0f * frac), 28.0f, 0.42f);
            } else if (sel) {
                g_rect(x, y, 112.0f, 30.0f, 0.22f);
            }
            draw_box(x, y, 112.0f, 30.0f, (sel || holding) ? 1.8f : 1.0f,
                     (sel || holding) ? 1.0f : (up->valid ? 0.50f : 0.30f));
            g_color(G_WHITE);
            g_text(x + 4.0f, y + 3.0f, idx_s, 7.5f, 1.15f, (sel || holding) ? 1.0f : 0.55f, 0);
            if (up->valid) {
                g_text(x + 108.0f, y + 3.0f, POOL_TAG_NM[up->inst < NINST ? up->inst : 0], 7.5f, 1.15f, 0.72f, 2);
                draw_fit(x + 56.0f, y + 15.0f, up->name, 9.5f, 102.0f, (sel || holding) ? 1.0f : 0.88f, 1);
            } else {
                draw_fit(x + 56.0f, y + 15.0f, "EMPTY", 9.5f, 102.0f, 0.38f, 1);
            }
        } else {
            uint8_t pid = (uint8_t)(pg * 8u + (uint8_t)i);
            const SoundPreset *sp = &sound_pool[pid];
            int sel = (pid == pool_cur);
            idx_s[0] = (char)('0' + (pid + 1u) / 10u);
            idx_s[1] = (char)('0' + (pid + 1u) % 10u);
            idx_s[2] = 0;
            g_color(sel ? G_ACCENT : G_WHITE);
            if (sel) g_rect(x, y, 112.0f, 30.0f, 0.22f);
            draw_box(x, y, 112.0f, 30.0f, sel ? 1.8f : 1.0f, sel ? 1.0f : 0.42f);
            g_color(G_WHITE);
            g_text(x + 4.0f, y + 3.0f, idx_s, 7.5f, 1.15f, sel ? 1.0f : 0.55f, 0);
            g_text(x + 108.0f, y + 3.0f, POOL_TAG_NM[sp->inst < NINST ? sp->inst : 0], 7.5f, 1.15f, 0.72f, 2);
            draw_fit(x + 56.0f, y + 15.0f, sp->name, 9.5f, 102.0f, sel ? 1.0f : 0.88f, 1);
        }
    }
    {
        const SeqTrack *tr = &seq_live_pat(v->pat)->trk[v->trk < SQ_NTRK ? v->trk : 0];
        char s0[10], s1[10], s2[10], s3[10];
        if (is_user) {
            uint8_t u_num = (uint8_t)(pool_cur - SOUND_POOL_COUNT + 1u);
            s0[0] = 'U';
            s0[1] = (char)('0' + u_num / 10u);
            s0[2] = (char)('0' + u_num % 10u);
            s0[3] = 0;
        } else {
            s0[0] = (char)('0' + (pool_cur + 1u) / 10u);
            s0[1] = (char)('0' + (pool_cur + 1u) % 10u);
            s0[2] = 0;
        }
        u_puts(s1, B_NM[pg]);
        u_puti(u_puts(s2, "T"), (int)v->trk + 1);
        u_puti(s3, tr->level);
        draw_strip4("SOUND", s0, "BANK", s1, "TRACK", s2, "LEVEL", s3);
    }
}

/* The pattern that waits for the next bar, or -1; blink: only while its blinking is on */
static int pat_waits(int blink)
{
    const int q = seq_playing() ? (int)seq_queued() : (int)SQ_NPAT;
    return q < (int)SQ_NPAT && (!blink || (seq_now_ms / 120u & 1u) != 0u) ? q : -1;
}

static void draw_chain(const UiSeqView *v)
{
    static const char *const PAT_TAG[4] = {"INIT", "ACID", "TECH", "DETR"};
    const SeqChain *ch = seq_chain_live();
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char s0[8], s1[8], s2[8], s3[8];
    int i;
    draw_header(v, "PATTERNS", ch->chain_on ? "CHAIN" : "SINGLE");
    { static const char *const T[2] = {"GRID", "PAT"}; ui_draw_pills(27.0f, T, 2, 1); }
    for (i = 0; i < SQ_NPAT; i++) {
        f32 x = 10.0f + (f32)i * 57.0f;
        char lb[2] = {(char)('A' + i), 0};
        const int cur = i == (int)v->pat, on = cur || i == pat_waits(1);
        if (cur) g_rect(x, 58.0f, 50.0f, 54.0f, 0.20f);
        draw_box(x, 58.0f, 50.0f, 54.0f, on ? 2.0f : 1.0f, on ? 1.0f : 0.45f);
        g_text(x + 25.0f, 68.0f, lb, 19.0f, 2.4f, on ? 1.0f : i == pat_waits(0) ? 0.25f : 0.72f, 1);
        g_text(x + 25.0f, 95.0f, PAT_TAG[i], 8.0f, 1.15f, cur ? 0.95f : 0.50f, 1);
    }
    if (ch->chain_len > 0u && ch->chain_on) {
        /* Clean visual Chain slot strip (up to 16 slots x 8 reps = multi-pattern songs!) */
        uint8_t cur_slot = chain_cur < ch->chain_len ? chain_cur : (uint8_t)(ch->chain_len - 1u);
        int start = cur_slot >= 8u ? (int)cur_slot - 7 : 0;
        int end = start + 8;
        if (end > (int)ch->chain_len) end = (int)ch->chain_len;
        for (i = start; i < end; i++) {
            f32 sx = 10.0f + (f32)(i - start) * 27.5f;
            int is_sel = (i == (int)cur_slot);
            char sb[4] = {(char)('A' + (ch->chain[i] & 3u)), 0, 0, 0};
            if (is_sel) g_rect(sx, 124.0f, 24.0f, 22.0f, 0.25f);
            draw_box(sx, 124.0f, 24.0f, 22.0f, is_sel ? 1.8f : 1.0f, is_sel ? 1.0f : 0.45f);
            g_text(sx + 12.0f, 129.0f, sb, 11.0f, 1.5f, is_sel ? 1.0f : 0.78f, 1);
        }
        draw_fit(120.0f, 152.0f, "W1-4:SINGLE  W5:POP  SEQ+W1-4:ADD", 7.8f, 228.0f, 0.56f, 1);
        {
            uint8_t cs = cur_slot;
            uint8_t slot_pat = ch->chain[cs] & 3u;
            u_puti(s0, (int)cs + 1);
            s1[0] = (char)('A' + slot_pat); s1[1] = 0;
            u_puts(u_puti(s2, ch->chain_rep[cs]), "X");
            u_puts(s3, "CHN");
        }
        draw_strip4("SLOT", s0, "PAT", s1, "REP", s2, "MODE", s3);
    } else {
        int bars = iclamp(((int)pat->mlen + 15) >> 4, 1, 4);
        draw_fit(120.0f, 128.0f, "K1:BARS 1-4  K2:TRK LEN  SEQ+W1-4:CHAIN", 7.8f, 228.0f, 0.68f, 1);
        draw_fit(120.0f, 148.0f, "CHAIN: 16 PATS X 8 REPS FOR LONG SONGS", 7.6f, 228.0f, 0.52f, 1);
        u_puts(u_puti(s0, bars), "B");
        u_puti(s1, tr->len ? tr->len : 16);
        u_puts(u_puti(s2, pat->swing), "%");
        u_puts(s3, "SNGL");
        draw_strip4("BARS", s0, "TRK LEN", s1, "SWING", s2, "MODE", s3);
    }
}

static const char *const FX_PILLS[5] = {"PUMP", "MASTER", "VERB", "BUS", "ECHO"};
static const char *const HPF_LBL[5]  = {"OFF", "60HZ", "90HZ", "120HZ", "160HZ"};
static const char *const SC_CURVE_LBL[4] = {"SOFT", "PUNCH", "HARD", "FLAT"};

static const char *const PUMP_TRIG_LBL[PUMP_NTRIG] = {"1/4", "1/8", "1/2", "KICK"};

static const char *pump_trig_name(uint8_t v)
{
    return PUMP_TRIG_LBL[v < PUMP_NTRIG ? v : 0u];
}

static const char *sc_curve_name(uint8_t v)
{
    return SC_CURVE_LBL[v <= 3u ? v : 1u];
}

/* Fast IEEE-754 linear gain (0.03..1.0) -> tenths of dB (e.g. -64 = -6.4 dB); zero libm/double */
static int lin_to_db10(f32 g)
{
    union { f32 f; uint32_t u; } v;
    f32 e, m, lg2;
    if (g >= 0.995f) return 0;
    if (g < 0.03f) g = 0.03f;
    v.f = g;
    e = (f32)((int32_t)(v.u >> 23) - 127);
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
    m = v.f - 1.0f;
    lg2 = e + m * (1.442695f - m * (0.7213475f - m * 0.2786525f));
    return (int)(lg2 * 60.206f - 0.5f);
}

static void fmt_db10(char *out, int db10, int one_dec)
{
    char *p = out;
    if (db10 > -2) {
        u_puts(out, one_dec ? "0.0DB" : "0 DB");
        return;
    }
    if (one_dec) {
        int a = -db10;
        *p++ = '-';
        p = u_puti(p, a / 10);
        *p++ = '.';
        p = u_puti(p, a % 10);
        u_puts(p, "DB");
    } else {
        int a = (-db10 + 5) / 10;
        *p++ = '-';
        p = u_puti(p, a);
        u_puts(p, " DB");
    }
}

static void draw_side(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    char hdr[16], dbs[12], s0[8], s2[8], *p;
    int amt = (int)ch->sc[0], synced = ch->sc[1] != PUMP_KICK;
    f32 amount = (f32)amt * 0.01f, length = (f32)ch->sc[2] * 0.01f;
    f32 beats = ch->sc[1] == PUMP_EIGHTH ? 0.5f : ch->sc[1] == PUMP_HALF ? 2.0f : 1.0f;
    f32 ph = synced && seq_playing() ? seq_cycle_phase(beats) : clampf(fx_sc_pump_ph(), 0.0f, 1.0f);
    f32 gr_lin = amt > 0 ? clampf(eng_sc_gr(), 0.03f, 1.0f) : 1.0f, duck_now;
    int db10;

    if (synced) {
        p = u_puts(hdr, "SYNC ");
        u_puti(p, iclamp(st.glo[0], 40, 240));
    } else {
        u_puts(hdr, "KICK T1");
    }
    db10 = lin_to_db10(gr_lin);
    duck_now = clampf((f32)(-db10) * (1.0f / 180.0f), 0.0f, 1.0f);

    /* Smooth decaying peak-hold (~0.42/s) */
    {
        uint32_t dt_ms = seq_now_ms >= side_pk_ms ? (seq_now_ms - side_pk_ms) : 0u;
        f32 dt = dt_ms < 250u ? (f32)dt_ms * 0.001f : 0.016f;
        side_pk_ms = seq_now_ms;
        side_gr_pk -= dt * 0.42f;
        if (side_gr_pk < duck_now) side_gr_pk = duck_now;
        if (side_gr_pk < 0.0f) side_gr_pk = 0.0f;
    }
    draw_header(v, "PUMP", hdr);
    ui_draw_pills(27.0f, FX_PILLS, 5, 0);

    /* 1. Left Top: Compacted Ducking Scope (x=12..144, y=50..140, 132x90) */
    {
        const f32 sx = 12.0f, sy = 50.0f, sw = 132.0f, sh = 90.0f;
        const f32 px0 = sx + 4.0f, py0 = sy + 18.0f, pw = sw - 8.0f, ph_h = sh - 23.0f;
        int i;
        draw_box(sx, sy, sw, sh, 1.2f, 0.58f);
        draw_fit(sx + 5.0f,      sy + 4.0f, pump_trig_name(ch->sc[1]), 8.5f, 58.0f, 0.72f, 0);
        draw_fit(sx + sw - 5.0f, sy + 4.0f, sc_curve_name(ch->sc[3]), 8.5f, 58.0f, 0.72f, 2);

        g_rect(px0, py0, pw, 1.0f, 0.22f);

        {
            /* The live curve, or its shape at full depth, dim, while PUMP is 0 */
            f32 vis_a = amt > 0 ? amount : 1.0f;
            f32 c_alp = amt > 0 ? 1.0f : 0.38f;
            f32 f_alp = amt > 0 ? 0.16f : 0.08f;
            f32 lx = px0, ly = py0;
            for (i = 0; i <= 40; i++) {
                f32 u = (f32)i * (0.985f / 40.0f);
                f32 cg = fx_pump_eval(u, vis_a, length, ch->sc[3], synced);
                f32 cx = px0 + ((f32)i * (1.0f / 40.0f)) * pw;
                f32 cy = py0 + (1.0f - cg) * ph_h;
                if (i > 0) {
                    int x0 = (int)lx, x1 = (int)cx, x;
                    for (x = x0; x < x1; x++) {
                        f32 t = x1 > x0 ? (f32)(x - x0) / (f32)(x1 - x0) : 0.0f;
                        g_vspan(x, py0, ly + (cy - ly) * t, f_alp);
                    }
                    g_line(lx, ly, cx, cy, 2.0f, c_alp);
                }
                lx = cx; ly = cy;
            }
            {
                f32 cg_now = fx_pump_eval(ph, vis_a, length, ch->sc[3], synced && seq_playing());   /* (stopped, it rests open) */
                f32 hx = px0 + ph * (pw - 1.0f);
                f32 hy = py0 + (1.0f - cg_now) * ph_h;
                g_rect(hx - 3.0f, hy - 3.0f, 6.0f, 6.0f, amt > 0 ? 1.0f : 0.45f);
            }
        }
    }

    /* 2. Left Bottom: W1 = PUMP on / off (x=12..76), W2 = next trigger (x=80..144), y=146..178 */
    {
        const char *val[2], *lab[2] = {"PUMP W1", "TRIG W2"};
        uint32_t fl[2];
        int c;
        val[0] = amt > 0 ? "ON" : "OFF";
        val[1] = pump_trig_name(ch->sc[1]);
        fl[0] = side_flash_on_ms;
        fl[1] = side_flash_trig_ms;
        for (c = 0; c < 2; c++) {
            f32 x = 12.0f + 68.0f * (f32)c;
            int inv = (c == 0 && amt > 0) || (fl[c] > 0u && seq_now_ms >= fl[c] && seq_now_ms - fl[c] < 180u);
            if (inv) {
                g_rect(x, 146.0f, 64.0f, 32.0f, 0.95f);
                g_mode(G_PAINT);
            } else {
                draw_box(x, 146.0f, 64.0f, 32.0f, 1.2f, 0.62f);
            }
            draw_fit(x + 32.0f, 149.0f, lab[c], 8.5f, 58.0f, inv ? 0.10f : 0.56f, 1);
            draw_fit(x + 32.0f, 161.0f, val[c], 11.5f, 58.0f, inv ? 0.0f : 1.0f, 1);
            if (inv) g_mode(G_MAX);
        }
    }

    /* 3. Right: Vertical 12-Seg Top-Down GR Tower (x=152..228, y=50..178, 76x128) */
    {
        const f32 tx = 180.0f, ty = 74.0f, tw = 48.0f, th = 104.0f;
        int lit = (int)(duck_now * 12.0f + 0.5f);
        int pk = (int)(side_gr_pk * 12.0f + 0.5f);
        int s;
        g_text(152.0f, 52.0f, "GR", 10.5f, 1.45f, 0.72f, 0);
        if (db10 > -4) u_puts(dbs, "0DB");
        else {
            char *dp = dbs;
            *dp++ = '-';
            dp = u_puti(dp, (-db10 + 5) / 10);
            u_puts(dp, "DB");
        }
        draw_fit(228.0f, 50.0f, dbs, 13.0f, 54.0f, duck_now > 0.02f ? 1.0f : 0.55f, 2);

        g_text(175.0f, 74.0f,  "0",   9.0f, 1.25f, 0.50f, 2);
        g_text(175.0f, 106.0f, "-6",  9.0f, 1.25f, 0.50f, 2);
        g_text(175.0f, 138.0f, "-12", 9.0f, 1.25f, 0.50f, 2);
        g_text(175.0f, 169.0f, "-18", 9.0f, 1.25f, 0.50f, 2);

        draw_box(tx, ty, tw, th, 1.2f, 0.65f);
        for (s = 0; s < 12; s++) {
            int on = s < lit;
            int is_pk = (s == pk - 1 && pk > 0);
            g_rect(tx + 3.0f, ty + 4.0f + (f32)s * 8.0f, tw - 6.0f, 6.0f,
                   on ? 0.98f : (is_pk ? 0.72f : 0.13f));
        }
    }

    u_puts(u_puti(s0, amt), "%");
    u_puts(u_puti(s2, (int)ch->sc[2]), "%");
    draw_strip4("PUMP", s0, "TRIG", pump_trig_name(ch->sc[1]), "LENGTH", s2, "SHAPE", sc_curve_name(ch->sc[3]));
}

/* Pill 3: MASTER BUS — Approved Option A (Transfer Knee + SC HPF + Segmented SSL GR + Sub Pocket) */
static void draw_master(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    char s0[8], s2[8], s3[8], hpf_s[14], dbs[12];
    f32 glue = (f32)ch->master_glue * 0.01f;
    f32 rmb = (f32)ch->rumble * 0.01f;
    f32 tail = (f32)ch->rumble_tail * 0.01f;
    uint8_t hi = ch->glue_hpf <= 4u ? ch->glue_hpf : 2u;
    f32 gr_lin = clampf(fx_glue_gr(), 0.25f, 1.0f);
    int db10 = ch->master_glue > 0u ? lin_to_db10(gr_lin) : 0;
    f32 comp_gr = ch->master_glue > 0u ? clampf((f32)(-db10) * (1.0f / 120.0f), 0.0f, 1.0f) : 0.0f;
    f32 in_lvl = clampf(fx_glue_in(), 0.0f, 1.0f);
    f32 rmb_lvl = clampf(fx_rumble_lvl(), 0.0f, 1.0f);
    f32 ph = seq_playing() ? seq_beat_phase() : fx_sc_pump_ph();
    (void)v;

    /* Smooth decaying peak-hold for SSL GR meter */
    {
        uint32_t dt_ms = seq_now_ms >= master_pk_ms ? (seq_now_ms - master_pk_ms) : 0u;
        f32 dt = dt_ms < 250u ? (f32)dt_ms * 0.001f : 0.016f;
        master_pk_ms = seq_now_ms;
        master_gr_pk -= dt * 0.40f;
        if (master_gr_pk < comp_gr) master_gr_pk = comp_gr;
        if (master_gr_pk < 0.0f) master_gr_pk = 0.0f;
    }

    draw_header(v, "MASTER BUS", ch->master_glue > 0u ? "COMP ON" : "COMP OFF");
    ui_draw_pills(27.0f, FX_PILLS, 5, 1);

    /* 1. Left Top: Bus Comp Transfer Curve (x=12..114, y=52..134, 102x82) */
    {
        const f32 gx = 12.0f, gy = 52.0f, gw = 102.0f, gh = 82.0f;
        f32 knee_t = 0.72f - glue * 0.44f;
        f32 slope = 1.0f - glue * 0.68f;
        f32 px0 = gx + 4.0f, py0 = gy + gh - 5.0f;
        int d, i;
        draw_box(gx, gy, gw, gh, 1.2f, 0.55f);
        g_text(gx + 6.0f, gy + 4.0f, "KNEE", 10.0f, 1.35f, 0.65f, 0);
        for (d = 6; d < 96; d += 6)
            g_rect(gx + (f32)d, gy + gh - 4.0f - ((f32)d / gw) * (gh - 10.0f), 2.0f, 1.0f, 0.22f);
        for (i = 0; i <= 20; i++) {
            f32 u = (f32)i * 0.05f;
            f32 ou = u <= knee_t ? u : (knee_t + (u - knee_t) * slope);
            f32 px = gx + 4.0f + u * (gw - 8.0f);
            f32 py = gy + gh - 5.0f - ou * (gh - 16.0f);
            if (i > 0) g_line(px0, py0, px, py, 2.0f, ch->master_glue > 0u ? 1.0f : 0.45f);
            px0 = px; py0 = py;
        }
        /* Live 6x6 signal dot riding input level onto the transfer knee */
        {
            f32 su = in_lvl;
            f32 so = su <= knee_t ? su : (knee_t + (su - knee_t) * slope);
            f32 sx = gx + 4.0f + su * (gw - 8.0f);
            f32 sy = gy + gh - 5.0f - so * (gh - 16.0f);
            g_rect(sx - 3.0f, sy - 3.0f, 6.0f, 6.0f, su > 0.02f ? 1.0f : 0.55f);
        }
    }

    /* 2. Left Bottom: SC HPF Filter Slope (x=12..114, y=140..178, 102x38) */
    {
        const f32 hx = 12.0f, hy = 140.0f, hw = 102.0f, hh = 38.0f;
        f32 cut_f = hi == 0u ? 0.04f : (0.18f + (f32)hi * 0.17f);
        f32 cx = hx + 4.0f + cut_f * (hw - 8.0f);
        draw_box(hx, hy, hw, hh, 1.0f, 0.40f);
        if (hi > 0u) {
            g_rect(hx + 2.0f, hy + 2.0f, cx - (hx + 2.0f), hh - 4.0f, 0.14f);
            g_line(hx + 4.0f, hy + 21.0f, cx - 7.0f, hy + 21.0f, 2.0f, 0.95f);
            g_line(cx - 7.0f, hy + 21.0f, cx,        hy + 7.0f,  2.0f, 0.95f);
            g_line(cx,        hy + 7.0f,  hx + hw - 4.0f, hy + 7.0f, 2.0f, 0.95f);
        } else {
            g_line(hx + 4.0f, hy + 10.0f, hx + hw - 4.0f, hy + 10.0f, 2.0f, 0.50f);
        }
        u_puts(u_puts(hpf_s, "HPF "), HPF_LBL[hi]);
        g_text(109.0f, 165.0f, hpf_s, 9.5f, 1.35f, 0.92f, 2);
    }

    /* 3. Right Top: Segmented 12-LED Right-to-Left SSL GR Meter (x=122..228, y=52..106) */
    {
        const f32 rx = 122.0f, rw = 106.0f;
        int lit = (int)(comp_gr * 12.0f + 0.5f);
        int pk = (int)(master_gr_pk * 12.0f + 0.5f);
        int s;
        g_text(rx, 53.0f, "BUS GR", 9.5f, 1.35f, 0.78f, 0);
        if (ch->master_glue == 0u) u_puts(dbs, "OFF");
        else fmt_db10(dbs, db10, 1);
        g_text(rx + rw, 52.0f, dbs, 10.5f, 1.50f, ch->master_glue > 0u ? 1.0f : 0.45f, 2);

        draw_box(rx, 68.0f, rw, 24.0f, 1.2f, ch->master_glue > 0u ? 0.72f : 0.35f);
        for (s = 0; s < 12; s++) {
            int idx_r = 11 - s;
            int on = idx_r < lit;
            int is_pk = (idx_r == pk - 1 && pk > 0);
            g_rect(rx + 3.0f + (f32)s * 8.4f, 71.0f, 6.5f, 18.0f,
                   on ? 0.98f : (is_pk ? 0.70f : 0.14f));
        }
        g_text(rx,      95.0f, "-12", 9.5f, 1.30f, 0.50f, 0);
        g_text(rx + rw, 95.0f, "0DB", 9.5f, 1.30f, 0.50f, 2);
    }

    /* 4. Right Bottom: Live Breathing Sub-Rumble Pocket Wave (x=122..228, y=114..178) + W1 badge inside box */
    {
        const f32 rx = 122.0f, rw = 106.0f;
        int r_flash = (master_flash_rmb_ms > 0u) && (seq_now_ms >= master_flash_rmb_ms) && ((seq_now_ms - master_flash_rmb_ms) < 180u);
        g_text(rx,      115.0f, "RUMBLE", 10.0f, 1.45f, ch->rumble > 0u ? 0.95f : 0.50f, 0);
        g_text(rx + rw, 115.0f, ch->rumble > 0u ? "ON" : "OFF", 10.0f, 1.45f,
               ch->rumble > 0u ? 0.92f : 0.45f, 2);
        if (r_flash) {
            g_rect(rx, 130.0f, rw, 48.0f, 0.92f);
            g_mode(G_PAINT);
            draw_fit(rx + rw * 0.5f, 148.0f, ch->rumble > 0u ? "W1 ON" : "W1 OFF", 12.0f, rw - 10.0f, 0.0f, 1);
            g_mode(G_MAX);
        } else {
            draw_box(rx, 130.0f, rw, 48.0f, 1.2f, ch->rumble > 0u ? 0.75f : 0.35f);
            if (ch->rumble > 0u) {
                const f32 mid_y = 154.0f;
                f32 decay_k = -(2.6f - tail * 1.4f) * 1.442695f; /* exp(-k*x) = exp2(-k*1.4427*x) */
                f32 px0 = rx + 3.0f, py0 = mid_y;
                int w;
                g_rect(rx + 2.0f, mid_y, rw - 4.0f, 1.0f, 0.18f);
                for (w = 0; w <= 36; w++) {
                    f32 wt = (f32)w * (1.0f / 36.0f);
                    f32 env = wt < 0.14f ? (wt * (1.0f / 0.14f)) : exp2fx((wt - 0.14f) * decay_k);
                    f32 amp = rmb * env * 18.0f * (0.45f + 0.55f * rmb_lvl);
                    f32 wy = mid_y + sin_turns(wt * 3.0f - ph * 2.0f) * amp;
                    f32 wx = rx + 3.0f + wt * (rw - 6.0f);
                    if (w > 0) g_line(px0, py0, wx, wy, 2.0f, 0.96f);
                    px0 = wx; py0 = wy;
                }
                /* Crisp inverted W1 key badge inside top-left of box */
                g_rect(rx + 3.0f, 133.0f, 20.0f, 12.0f, 0.90f);
                g_mode(G_PAINT);
                g_text(rx + 13.0f, 135.0f, "W1", 8.0f, 1.25f, 0.0f, 1);
                g_mode(G_MAX);
            } else {
                draw_box(rx + 3.0f, 133.0f, 20.0f, 12.0f, 1.0f, 0.52f);
                g_text(rx + 13.0f, 135.0f, "W1", 8.0f, 1.15f, 0.65f, 1);
                draw_fit(rx + rw * 0.5f, 152.0f, "W1 TOGGLE", 9.5f, rw - 10.0f, 0.48f, 1);
            }
        }
    }

    u_puts(u_puti(s0, ch->master_glue), "%");
    u_puts(u_puti(s2, ch->rumble), "%");
    u_puts(u_puti(s3, ch->rumble_tail), "%");
    draw_strip4("GLUE", s0, "SC HPF", HPF_LBL[hi], "RUMBLE", s2, "TAIL", s3);
}

static void draw_song(const UiSeqView *v)
{
    int i;
    (void)v;
    draw_header(v, "SONGS", seq_song_dirty() ? "MODIFIED" : "SAVED");
    if (song_save_prog) {
        uint32_t el = (seq_now_ms >= song_save_ms) ? (seq_now_ms - song_save_ms) : 0u;
        f32 frac = clampf((f32)el * (1.0f / 3000.0f), 0.0f, 1.0f);
        int rem = 3 - (int)(el / 1000u);
        char hm[24], *hp;
        if (rem < 1) rem = 1;
        hp = u_puts(hm, "HOLD SAVE S");
        hp = u_puti(hp, (int)song_slot + 1);
        hp = u_puts(hp, " ");
        hp = u_puti(hp, rem);
        u_puts(hp, "S");
        draw_tab_msg(hm);
        draw_box(16.0f, 156.0f, 208.0f, 14.0f, 1.2f, 0.90f);
        if (frac > 0.005f)
            g_rect(18.0f, 158.0f, maxf(3.0f, 204.0f * frac), 10.0f, 1.0f);
    } else if (song_want) {
        draw_tab_msg(seq_playing() ? "SAVES AT STOP" : "SAVING SONG");
        draw_box(16.0f, 156.0f, 208.0f, 14.0f, 1.2f, 0.90f);
        g_rect(18.0f, 158.0f, 204.0f, 10.0f, 1.0f);
    } else if (song_hold >= 0 && !song_hold_done && ((song_full >> song_slot) & 1u)) {
        uint32_t need_ms = song_hold_need2 ? 2000u : 1000u;
        uint32_t el = (seq_now_ms >= song_hold_ms) ? (seq_now_ms - song_hold_ms) : 0u;
        f32 frac = clampf((f32)el * (song_hold_need2 ? (1.0f / 2000.0f) : (1.0f / 1000.0f)), 0.0f, 1.0f);
        int rem = (int)(need_ms / 1000u) - (int)(el / 1000u);
        char hm[28], *hp;
        if (rem < 1) rem = 1;
        hp = u_puts(hm, song_hold_need2 ? "UNSAVED LOAD S" : "LOAD SONG ");
        hp = u_puti(hp, (int)song_slot + 1);
        hp = u_puts(hp, " ");
        hp = u_puti(hp, rem);
        u_puts(hp, "S");
        draw_tab_msg(hm);
        draw_box(16.0f, 156.0f, 208.0f, 14.0f, 1.2f, 0.90f);
        if (frac > 0.005f)
            g_rect(18.0f, 158.0f, maxf(3.0f, 204.0f * frac), 10.0f, 1.0f);
    } else {
        g_rect(4.0f, 44.0f, 232.0f, 1.0f, 0.28f);
    }
    for (i = 0; i < (int)SQ_NSLOTS; i++) {
        f32 x = 16.0f + (f32)i * 110.0f;
        char lb[10] = {'S', 'L', 'O', 'T', ' ', (char)('1' + i), 0};
        int cur = (i == (int)song_slot);
        int used = (song_full >> i) & 1u;
        if (cur) g_rect(x, 68.0f, 98.0f, 76.0f, 0.16f);
        draw_box(x, 68.0f, 98.0f, 76.0f, cur ? 2.0f : 1.0f, cur ? 1.0f : 0.45f);
        g_text(x + 49.0f, 84.0f, lb, 13.0f, 1.8f, cur ? 1.0f : 0.72f, 1);
        g_text(x + 49.0f, 112.0f, used ? "USED" : "EMPTY", 10.0f, 1.4f, used ? 0.90f : 0.42f, 1);
    }
    draw_strip4("W1-2", "LOAD", "HOLD", "SAVE", "3S", "HOLD", "HOME", "EXIT");
}

SMALL void ui_seq_draw(const UiSeqView *v)
{
    clamp_seq_page();
    g_color(G_ACCENT);
    switch (v->mode) {
    case UISQ_GRID:   draw_grid(v); break;
    case UISQ_TRACKS: draw_tracks(v); break;
    case UISQ_TB3PO:  draw_tb3po(v); break;
    case UISQ_TRIG:   draw_trig(v); break;
    case UISQ_CHAIN:  draw_chain(v); break;
    case UISQ_SIDE:   draw_side(v); break;
    case UISQ_MASTER: draw_master(v); break;
    case UISQ_SONG:   draw_song(v); break;
    case UISQ_POOL:   draw_pool(v); break;
    default: break;
    }
    g_color(G_WHITE);
}

SMALL void ui_seq_draw_active(void)
{
    if (uisq.mode == UISQ_NONE || away) return;
    uisq.hold_step = 0xFFu;
    if (held_here()) {
        int i;
        for (i = 0; i < 16; i++)
            if ((held_keys >> i & 1u) && ((held_used >> i & 1u) || seq_now_ms - held_ms[i] >= LOCK_BANNER_MS)) {
                uisq.hold_step = (uint8_t)(hold_page * 16u + (uint8_t)i);
                break;
            }
    }
    ui_seq_draw(&uisq);
}

/* ---- Lifecycle & Mode Navigation ------------------------------------------------------ */
SMALL void ui_seq_init(void)
{
    int i;
    uisq.mode = UISQ_NONE;
    uisq.pat = 0;
    uisq.trk = st.active_trk & 7u;
    uisq.page = 0;
    uisq.lane = 0;
    uisq.step = 0;
    uisq.trig_page = 0;
    uisq.rec_mode = 0;
    uisq.tb_page = 0;
    uisq.play_step = 0xFFu;
    uisq.hold_step = 0xFFu;
    away = edit_down = fill_down = armed = picked = 0;
    chromatic = st.chromatic ? 1u : 0u;
    ms_key = ms_done = 0;
    side_from_home = tracks_from_home = songs_from_home = pool_from_home = 0;
    rmb_last = 55u;
    master_gr_pk = side_gr_pk = 0.0f;
    master_pk_ms = side_pk_ms = 0u;
    side_flash_on_ms = side_flash_trig_ms = master_flash_rmb_ms = 0u;
    pump_last = 80u;
    sq_punch_held = page_down = 0;
    ui_seq_brush_clear(-1);
    eng_punch_set(0);
    full_seen = seq_full_count();
    page_pin = was_playing = 0u;
    held_keys = held_fresh = held_used = 0;
    unlock_latch_reset();
    rec_down = rec_clr_valid = rec_undo_armed = 0;
    live_motion = 1u;
    lock_bank = 0u;
    unlock_latch_reset();
    live_chord_trk = live_chord_step = 0xFFu;
    live_chord_tick = 0u;
    for (i = 0; i < SQ_NTRK; i++) {
        int j;
        for (j = 0; j < SQLP_COUNT; j++) { live_lk_val[i][j] = 0u; live_lk_ms[i][j] = 0u; }
    }
    pool_cur = 0; pool_lock_arm = 0; pool_arm_pid = 0xFFu; pool_aud_held = 0u; pat_prev_sw = 0xFFu;
    up_hold_wi = -1; up_hold_fired = 0u; up_hold_ms = 0u; up_aud_active = 0u;
    bk10_down = 0; retrig_edit = 0; roll_trk = -1; roll_rate = 2u; roll_curve = 2u;
    eng_live_roll_set(-1, roll_rate, roll_curve);
    clip_valid = 0;
    chain_add_key = song_hold = -1;
    song_want = song_ask = song_save_prog = song_save_fired = song_hold_need2 = 0;
    song_load_arm = -1;
    fx_sync_pat = 0xFFu;
    fx_base_valid = fx_save_undo = fx_save_had = 0;
    for (i = 0; i < SQ_NHELD; i++) sq_held[i].key = 0;
    ui_seq_held_cnt = 0u;
    for (i = 0; i < SQ_NTRK; i++) { act_seen[i] = eng_trk_fires(i); act_ttl[i] = 0; tb_last_bar[i] = 0u; }
    tb_bar_pat = 0xFFu;
}

SMALL void ui_seq_enter_grid(void)
{
    cancel_live_roll();
    uisq.mode = UISQ_GRID;
    away = 0;
    chromatic = (uisq.rec_mode == 2u && st.chromatic) ? 1u : 0u;
    held_keys = held_fresh = held_used = 0;
    unlock_latch_reset();
    tracks_from_home = side_from_home = songs_from_home = pool_from_home = 0;
    song_save_prog = song_save_fired = 0;
    pool_lock_arm = 0;
    up_hold_wi = -1; up_hold_fired = 0u;
    page_pin = 0u;
    clamp_seq_page();
    ui_seq_pat_fx_sync();
}

SMALL void ui_seq_toggle(void)
{
    cancel_live_roll();
    if (uisq.mode == UISQ_NONE) {
        ui_seq_enter_grid();
    } else {
        int h;
        if (uisq.rec_mode != 2u) {
            for (h = 0; h < SQ_NHELD; h++)
                if (sq_held[h].key) live_release(h, 1);
            uisq.rec_mode = armed = 0;
        }
        uisq.mode = UISQ_NONE;
        away = 0;
        chromatic = 0;
        edit_down = 0;
        held_keys = 0;
        song_save_prog = song_save_fired = 0;
    }
}
SMALL void ui_seq_leave(void) { cancel_live_roll(); if (uisq.mode != UISQ_NONE) away = 1; }
SMALL void ui_seq_return(void)
{
    uint8_t ch = chromatic;
    if (uisq.mode == UISQ_NONE) return;
    ui_seq_enter_grid();
    chromatic = ch;
}
SMALL void ui_seq_open_chain(void)
{
    cancel_live_roll();
    if (uisq.mode == UISQ_GRID) uisq.mode = UISQ_CHAIN;
    else uisq.mode = UISQ_GRID;
    away = 0;
}
SMALL int ui_seq_open_tb3po(void)
{
    uint8_t t = st.active_trk & 7u;
    uint8_t p = ui_seq_pat();
    const SeqTrack *tr = &seq_live_pat(p)->trk[t];
    if (uisq.mode == UISQ_TB3PO && !away) {
        ui_seq_enter_grid();
        return 1;
    }
    if (tr->inst != MACH_BASS) return 0;
    cancel_live_roll();
    uisq.pat = p;
    uisq.trk = t;
    uisq.tb_page = 0u;
    uisq.mode = UISQ_TB3PO;
    away = 0;
    held_keys = held_fresh = held_used = 0;
    unlock_latch_reset();
    clamp_seq_page();
    return 1;
}
SMALL void ui_seq_tb3po_flip(void)
{
    if (uisq.mode == UISQ_TB3PO) uisq.tb_page ^= 1u;
}
SMALL void ui_seq_open_tracks(int from_home)
{
    cancel_live_roll();
    if (uisq.mode == UISQ_TRACKS && !away) {
        if (tracks_from_home) { uisq.mode = UISQ_NONE; tracks_from_home = 0; }
        else uisq.mode = UISQ_GRID;
        return;
    }
    if (held_keys != 0u) {
        held_used |= held_keys;                  /* 10b: instant Hold-Step banner & safe release on SEL -> TRACKS */
        st.active_trk = uisq.trk;
    }
    tracks_from_home = (uint8_t)(from_home && uisq.mode == UISQ_NONE);
    uisq.mode = UISQ_TRACKS;
    away = 0;
}
SMALL void ui_seq_open_side(int from_home)
{
    cancel_live_roll();
    side_from_home = (uint8_t)from_home;
    uisq.mode = UISQ_SIDE;
    away = 0;
}
SMALL void ui_seq_open_songs(int from_home)
{
    cancel_live_roll();
    songs_from_home = (uint8_t)(from_home && uisq.mode == UISQ_NONE);
    uisq.mode = UISQ_SONG;
    away = 0;
    song_save_prog = 0;
    song_save_fired = 0;
    song_look();
}
SMALL void ui_seq_open_pool(int from_home)
{
    static const uint8_t INST_BANK[] = {
        5u,             /* SAMPLER (its waves) -> LEADS */
        0u, 1u, 1u,     /* KICK -> KICKS, SNARE and CLAP -> SNARE */
        2u, 2u, 3u, 3u, /* HATS and CYMBAL -> HATS, TOM and PERC -> PERC */
        4u, 6u, 5u, 6u, 5u  /* BASS -> BASS, SYNTH -> CHORD, JUNO -> LEADS, STAB -> CHORD, FM-4BOB -> LEADS */
    };
    _Static_assert(sizeof(INST_BANK) / sizeof(INST_BANK[0]) == MACH_COUNT, "INST_BANK size mismatch");
    cancel_live_roll();
    up_hold_wi = -1; up_hold_fired = 0u;
    if (uisq.mode == UISQ_POOL && !away) {
        if (pool_from_home == 2u) { uisq.mode = UISQ_GRID; away = 1; pool_from_home = 0; }
        else if (pool_from_home == 1u) { uisq.mode = UISQ_NONE; pool_from_home = 0; }
        else uisq.mode = UISQ_GRID;
        return;
    }
    if (from_home && uisq.mode != UISQ_NONE && away) pool_from_home = 2u;
    else pool_from_home = (uint8_t)(from_home && uisq.mode == UISQ_NONE ? 1u : 0u);
    /* Auto-jump directly into the active track's matching Sound Pool bank! */
    {
        const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[uisq.trk < SQ_NTRK ? uisq.trk : 0];
        uint8_t bank = tr->inst < MACH_COUNT ? INST_BANK[tr->inst] : 0u;
        pool_cur = (uint8_t)(bank * 8u);
        pool_arm_pid = 0xFFu;
        pool_aud_held = 0u;
    }
    uisq.mode = UISQ_POOL;
    away = 0;
}
SMALL void ui_seq_step_track(int d)
{
    uisq.trk = (uint8_t)iclamp((int)uisq.trk + d, 0, SQ_NTRK - 1);
    st.active_trk = uisq.trk;
    ui_trk_oct_sync(uisq.trk);
    clamp_seq_page();
}

/* ---- Buttons inside Sequencer --------------------------------------------------------- */
SMALL int ui_seq_button(int btn, int down, uint32_t btn_held)
{
    if (!down && btn == H1_BTN_EDIT) {
        uint8_t ed = edit_down;
        edit_down = 0;                           /* P0-4: always clear edit_down even if UISQ_NONE */
        if (uisq.mode == UISQ_NONE || away) return 0;
        if (ed == 1 && (uint32_t)(seq_now_ms - edit_down_ms) < 220u) {
            unlock_latch_reset();
            if (uisq.mode == UISQ_GRID) { uisq.mode = UISQ_TRIG; uisq.trig_page = 0; lock_bank = 0u; }
            else if (uisq.mode == UISQ_TRIG && uisq.trig_page < 2u) { uisq.trig_page++; if (uisq.trig_page == 2u) lock_bank = 0u; }
            else if (uisq.mode == UISQ_TRIG) uisq.mode = UISQ_GRID;
            else if (uisq.mode == UISQ_TB3PO) uisq.tb_page ^= 1u;
            else if (uisq.mode == UISQ_POOL) ui_seq_open_pool(0);
        }
        return 1;
    }
    if (!down && btn == H1_BTN_ARP) {
        if (fill_down) { fill_down = 0; seq_set_fill(0); }
        if (page_down == H1_BTN_ARP + 1) { page_down = 0; return 2; }
        return 0;
    }
    if (!down && btn == H1_BTN_REC) {
        if (rec_down == 1 && uisq.mode == UISQ_TB3PO && !away) {
            if (seq_tb3po_undo_swap(uisq.pat, uisq.trk))
                h1_state_touch();
        } else if (rec_down == 1 && !(uisq.mode == UISQ_SONG && !away)) {
            ui_seq_rec_toggle();
        }
        rec_down = 0;
        return uisq.mode != UISQ_NONE && !away;
    }
    if (!down && btn == H1_BTN_SAVE) {
        if (uisq.mode == UISQ_SONG && song_save_fired) {
            song_save_fired = 0;
            return 1;
        }
        if (uisq.mode == UISQ_SONG && song_save_prog) {
            song_save_prog = 0;
            h1_toast("HOLD SAVE 3S");
            return 1;
        }
        return 0;
    }
    if (!down && page_down == (uint8_t)(btn + 1)) {
        page_down = 0;
        if (btn == H1_BTN_FX && !away && (uisq.mode == UISQ_SIDE || uisq.mode == UISQ_MASTER)) {
            if (uisq.mode == UISQ_MASTER) {      /* SPACE, a page of its own (ui.c); from the GRID, the GRID waits */
                uisq.mode = side_from_home ? UISQ_NONE : UISQ_GRID;
                away = (uint8_t)!side_from_home;
                side_from_home = 0;
                return 3;
            }
            uisq.mode = UISQ_MASTER;
            return 1;                            /* (let go: FX held for a punch-in stays on its page) */
        }
        return 2;
    }
    if (uisq.mode == UISQ_NONE) {
        if (down && btn == H1_BTN_REC) { rec_down = 1; return 0; }
        if (down && btn == H1_BTN_EDIT && rec_down == 1 && ui_page() != PG_FX) {
            rec_down = 4;
            toggle_motion_rec();
            return 4;
        }
        if (down && btn == H1_BTN_LFO && rec_down == 1) {
            rec_down = 4;
            clear_track_motion();
            return 4;
        }
        return 0;
    }

    if (down && away) {
        if (btn == H1_BTN_LFO && rec_down == 1) {
            rec_down = 4;
            clear_track_motion();
            return 4;
        }
        if (btn == H1_BTN_FX || btn == H1_BTN_ENV || btn == H1_BTN_LFO || btn == H1_BTN_GLO || btn == H1_BTN_ARP) {
            page_down = (uint8_t)(btn + 1);
            return 1;
        }
        if (btn == H1_BTN_SEL) {
            if (ui_page() == PG_KEYS) {
                ui_seq_return();
                return 1;
            }
            if (away && held_keys != 0u) held_used |= held_keys;
            away = 0;
            tracks_from_home = 0;
            uisq.mode = UISQ_TRACKS;
            return 1;
        }
        if (btn == H1_BTN_REC) { rec_down = 1; return 1; }
        if (btn == H1_BTN_EDIT && rec_down == 1 && ui_page() != PG_FX) {
            rec_down = 4;
            toggle_motion_rec();
            return 4;
        }
        return 0;
    }
    if (!down) return 0;

    if (btn == H1_BTN_PLAY) {
        ui_seq_on_play();
        return 1;
    }
    if (btn == H1_BTN_EDIT) {
        if (rec_down == 1 && uisq.mode != UISQ_TB3PO) {
            rec_down = 4;
            toggle_motion_rec();
            return 4;
        }
        edit_down = 1;
        edit_down_ms = seq_now_ms;
        return 1;
    }
    if (btn == H1_BTN_LFO && rec_down == 1) {
        rec_down = 4;
        clear_track_motion();
        return 4;
    }
    if (btn == H1_BTN_REC) {
        rec_down = 1;
        return 1;
    }
    if (btn == H1_BTN_SEL) {                     /* 2-Pill TRACKS | KEYS toggle (2nd press opens PG_KEYS!) */
        if (uisq.mode == UISQ_TRACKS && !away) {
            if (tracks_from_home) {
                uisq.mode = UISQ_NONE;
                tracks_from_home = 0;
            } else {
                uisq.mode = UISQ_GRID;
                away = 1;
            }
            return 5;
        }
        ui_seq_open_tracks(0);
        return 1;
    }
    if (btn == H1_BTN_ARP) {
        fill_down = 1;
        seq_set_fill(1);
        page_down = H1_BTN_ARP + 1;
        return 1;
    }
    if (btn == H1_BTN_FX || btn == H1_BTN_ENV || btn == H1_BTN_LFO || btn == H1_BTN_GLO) {
        page_down = (uint8_t)(btn + 1);
        return 1;
    }
    if (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
        int dir = btn == H1_BTN_OCTUP ? 1 : -1;
        if (uisq.mode == UISQ_POOL) {
            int pg = ((int)(pool_cur >> 3) + dir + (int)POOL_NBANKS) % (int)POOL_NBANKS;
            pool_cur = (uint8_t)(pg * 8 + (pool_cur & 7));
            pool_arm_pid = 0xFFu;
            up_hold_wi = -1; up_hold_fired = 0u;
            return 1;
        }
        if (uisq.mode == UISQ_TB3PO) {
            SeqPat *ep;
            if (dir < 0 && (btn_held & (1u << H1_BTN_EDIT))) {
                edit_down = 3;
                if (seq_tb3po_undo_swap(uisq.pat, uisq.trk))
                    h1_state_touch();
                return 1;
            }
            seq_tb3po_undo_push(uisq.pat, uisq.trk);
            ep = seq_edit_pat(uisq.pat);
            if (dir > 0)
                seq_tb3po_new(ep, uisq.pat, uisq.trk, seq_now_ms ^ ((uint32_t)uisq.trk << 11) ^ (++tb_ent * 0x9E37u));
            else
                seq_tb3po_mutate(ep, uisq.pat, uisq.trk);
            seq_commit_pat(uisq.pat);
            seq_song_mark_dirty();
            h1_state_touch();
            return 1;
        }
        if (uisq.mode == UISQ_TRIG && (uisq.trig_page % 3u) == 2u) {
            char lb[24], *lp;
            unlock_latch_reset();
            lock_bank = (uint8_t)(((int)lock_bank + dir + NLOCK_BANKS) % NLOCK_BANKS);
            lp = u_puts(lb, "LOCKS "); lp = u_puti(lp, (int)lock_bank + 1);
            lp = u_puts(lp, "/6 "); u_puts(lp, LOCK_BANK_NM[lock_bank]);
            h1_toast(lb);
            return 1;
        }
        if (uisq.mode == UISQ_GRID && held_here()) {
            /* Section 2.2: Hold W_step + OCT- = Copy step (w/ all locks); OCT+ = Paste step! */
            SeqPat *ep = seq_edit_pat(uisq.pat);
            if (dir < 0) {
                const SeqStep *sstp = seq_step_get(ep, uisq.trk, uisq.step);
                if (sstp) {
                    clip_step = *sstp;
                    clip_has_lk = (uint8_t)seq_step_lock_unpack(ep, sstp, &clip_lk);
                    clip_valid = 1u;
                    if (!ep->trk[uisq.trk].drum_bus && sstp->notes[0])
                        brush_set((uint8_t)(sstp->notes[0] - 1u));
                    held_used |= held_keys;
                    h1_toast("STEP COPIED");
                }
            } else if (clip_valid) {
                int wi_c, rc = 0;
                seq_undo_push(uisq.pat);
                for (wi_c = 0; wi_c < 16; wi_c++) {
                    if (!(held_keys >> wi_c & 1u)) continue;
                    {
                        uint8_t ds = (uint8_t)(hold_page * 16u + (uint8_t)wi_c);
                        SeqStep *dstp;
                        seq_step_clear(ep, uisq.trk, ds);
                        dstp = seq_step_get_mut(ep, uisq.trk, ds);
                        if (dstp) {
                            SeqStep tmp = clip_step;
                            tmp.lock_idx = SQ_LOCK_NONE;
                            if (!clip_has_lk) tmp.flags &= (uint8_t)~SQF_LOCK;
                            *dstp = tmp;
                            if (clip_has_lk) {
                                SeqLockEntry lk2 = clip_lk;
                                uint8_t sl = lk2.v[SQLP_SOUND];
                                if (sl != 0xFFu && (sl & 0x80u) && (sl & 0x7Fu) < SOUND_POOL_COUNT &&
                                    seq_juno_barred(ep, uisq.trk, sl & 0x7Fu, 1))
                                    lk2.v[SQLP_SOUND] = 0xFFu;
                                {
                                    int r = seq_step_lock_apply(ep, uisq.trk, ds, &lk2);
                                    if (r < 0 && rc == 0) rc = r;
                                }
                            }
                        }
                    }
                }
                held_used |= held_keys;
                seq_commit_pat(uisq.pat);
                if (rc < 0) lock_full_toast(rc);
                else h1_toast("STEP PASTED");
            }
            return 1;
        }
        if (uisq.mode == UISQ_GRID && !chromatic) {
            const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
            int npg = iclamp(((int)tr->len + 15) >> 4, 1, 4);
            uint32_t opp = 1u << (dir > 0 ? H1_BTN_OCTDN : H1_BTN_OCTUP);
            if ((int)uisq.page >= npg) uisq.page = (uint8_t)(npg - 1);
            if (npg <= 1 || uisq.rec_mode == 2u || (btn_held & (1u << H1_BTN_EDIT))) {
                char ob[12], *op;
                if (btn_held & (1u << H1_BTN_EDIT)) edit_down = 3;
                ui_trk_oct_set((btn_held & opp) ? 0 : (int8_t)(st.octave + dir));
                h1_state_touch();
                op = u_puts(ob, "OCT ");
                if (st.octave > 0) *op++ = '+';
                u_puti(op, st.octave);
                h1_toast(ob);
            } else if (btn_held & opp) {
                page_pin = 0u;
                if (seq_playing() && uisq.play_step != 0xFFu && (uisq.play_step >> 4) < (uint8_t)npg)
                    uisq.page = (uint8_t)(uisq.play_step >> 4);
            } else {
                int np = iclamp((int)uisq.page + dir, 0, npg - 1);
                uisq.page = (uint8_t)np;
                page_pin = (seq_playing() && uisq.play_step != 0xFFu && np != (int)(uisq.play_step >> 4)) ? 1u : 0u;
            }
            return 1;
        }
        if (uisq.mode == UISQ_GRID && chromatic) {
            char ob[12], *op;
            ui_trk_oct_set((int8_t)(st.octave + dir));
            h1_state_touch();
            op = u_puts(ob, "OCT ");
            if (st.octave > 0) *op++ = '+';
            u_puti(op, st.octave);
            h1_toast(ob);
            return 1;
        }
        return 0;
    }
    if (btn == H1_BTN_SAVE) {
        if (uisq.mode == UISQ_SONG) {
            song_save_ms = seq_now_ms;
            song_save_prog = 1;
            song_save_fired = 0;
            return 1;
        }
        ui_seq_open_songs(0);
        return 1;
    }
    return 0;
}

/* ---- Live Key Handling across ALL Playable Screens (GRID / HOME / FLTR / AMP / KEYS) -- */
SMALL int ui_seq_live(int key, int down, int note, int vel, uint32_t btn_held)
{
    int h, on_grid, chrm_now;
    for (h = 0; h < SQ_NHELD; h++) {
        if (sq_held[h].key == (uint8_t)(key + 1)) {
            if (!down) live_release(h, 0);
            return 1;
        }
    }
    if (!down) return 0;
    if (btn_held & (1u << H1_BTN_FX | 1u << H1_BTN_SEQ | 1u << H1_BTN_REC))
        return 0;
    on_grid = (uisq.mode == UISQ_GRID && !away);
    if (on_grid) {
        if (!chromatic && uisq.rec_mode != 2u) return 0; /* Step-Grid mode when LIVE REC is off */
        chrm_now = chromatic != 0u;
    } else {
        if (uisq.rec_mode != 2u) return 0;
        if (!away && uisq.mode != UISQ_NONE && uisq.mode != UISQ_TRACKS)
            return 0;
        if (ui_page() == PG_RESET) return 0;
        chrm_now = st.chromatic != 0u;
    }
    /* When CHRM is OFF, BK1..BK10 keep their track-select / Pool / Roll duties! */
    if (!chrm_now && black_idx(key) >= 0)
        return 0;

    if (armed && !opt[OPT_RECSTART]) {
        armed = 0;
        seq_play(1);
    }
    brush_set((uint8_t)note);
    {
        uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
        uint8_t t = (ui_seq_active() ? uisq.trk : st.active_trk) & 7u;
        h = hand_note(key, p, note, vel);
        if (h >= 0 && uisq.rec_mode == 2 && seq_playing())
            sq_held[h].step = live_write(p, t, note, vel, &sq_held[h].fresh);
    }
    return 1;
}

/* The one way a track is picked from the keybed: no sound */
SMALL static void select_track(uint8_t t)
{
    const SeqTrack *ntr;
    ui_seq_set_trk(t);
    st.active_trk = uisq.trk;
    if (uisq.mode == UISQ_TRACKS && held_keys != 0u)
        hold_trk = uisq.trk;
    ntr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
    if (uisq.mode == UISQ_TB3PO && ntr->inst != MACH_BASS)
        uisq.mode = UISQ_GRID;
    if (uisq.mode == UISQ_TRIG && ntr->len > 0 && uisq.step >= ntr->len)
        uisq.step = (uint8_t)(ntr->len - 1u);
    ui_oled_pulse_hdr();
    h1_state_touch();
}

/* A white key let go where its own screen does not see it: nothing is held by it any more */
static void step_lost(int wi)
{
    if (wi < 0 || !(held_keys >> wi & 1u)) return;
    held_keys &= (uint16_t)~(1u << wi);
    if (!held_keys) { pool_lock_arm = 0; retrig_edit = 0; unlock_latch_reset(); }
}
static void song_lost(int wi) { if (wi >= 0 && song_hold == wi) { song_hold = -1; song_hold_done = 0; song_hold_frac = 0.0f; song_hold_need2 = 0; } }
SMALL void ui_seq_key_lost(int key)
{
    int wi = white_idx(key), bi = black_idx(key);
    step_lost(wi); song_lost(wi);
    if (wi >= 12 && wi < 16) pool_aud_held &= (uint8_t)~(1u << (wi - 12));
    if (wi >= 0 && wi == up_hold_wi) { up_hold_wi = -1; up_hold_fired = 0u; }
    if (bi == 9) bk10_down = 0;
    if (bi == 9 || (bi >= 0 && roll_trk == bi && !bk10_down)) stop_live_roll();
    if (wi >= 0 && wi < 4 && (sq_punch_held >> wi & 1u)) {
        sq_punch_held &= (uint8_t)~(1u << wi);
        eng_punch_set(sq_punch_held);
    }
}
/* The next pool sound that a step here may borrow, d on from np */
static uint8_t pool_lockable(const SeqPat *ep, int np, int d)
{
    int n;
    for (n = 0; n <= (int)SOUND_POOL_COUNT; n++, np += d < 0 ? -1 : 1) {
        np = (np % (int)SOUND_POOL_COUNT + (int)SOUND_POOL_COUNT) % (int)SOUND_POOL_COUNT;
        if (!seq_juno_barred(ep, uisq.trk, np, 1)) break;
    }
    return (uint8_t)np;
}

/* ---- EDIT + BK1..BK8 on every page: a tap mutes or unmutes, a hold solos ---- */
SMALL static void trk_toast(int t, const char *s)
{
    char b[20];
    u_puts(u_puti(u_puts(b, "T"), t + 1), s);
    h1_toast(b);
}
/* A tap: if the track is soloed, un-solo cleanly without muting it; otherwise mute or unmute */
SMALL static void mute_tap(int t)
{
    const uint8_t p = ui_seq_active() ? uisq.pat : ui_seq_pat();
    SeqPat *ep = seq_edit_pat(p);
    int i;
    if (ep->trk[t].solo) {
        seq_undo_push_mutes(p);
        for (i = 0; i < SQ_NTRK; i++) ep->trk[i].solo = 0;
        ep->trk[t].mute = 0;
        seq_commit_pat(p);
        trk_toast(t, " SOLO OFF");
        return;
    }
    {
        const uint8_t mute = (uint8_t)!seq_trk_silent(ep, t);
        seq_undo_push_mutes(p);
        for (i = 0; i < SQ_NTRK; i++) ep->trk[i].solo = 0;
        ep->trk[t].mute = mute;
        seq_commit_pat(p);
        trk_toast(t, mute ? " MUTED" : " ON");
    }
}
/* A hold: this track alone, or all again */
SMALL static void solo_hold(int t)
{
    const uint8_t p = ui_seq_active() ? uisq.pat : ui_seq_pat();
    SeqPat *ep = seq_edit_pat(p);
    const uint8_t on = (uint8_t)!ep->trk[t].solo;
    int i;
    seq_undo_push_mutes(p);
    for (i = 0; i < SQ_NTRK; i++) ep->trk[i].solo = 0;
    ep->trk[t].solo = on;
    seq_commit_pat(p);
    trk_toast(t, on ? " SOLO" : " SOLO OFF");
}
/* 1: the key is its own. Off the SEQ pages CHRM keeps the black keys for its notes, with EDIT too */
SMALL int ui_seq_mute_key(int key, int down, uint32_t btn_held, uint32_t ms)
{
    const int bi = black_idx(key);
    const int chrm_on = ui_seq_active() ? (uisq.mode == UISQ_GRID && chromatic) : (st.chromatic != 0u);
    if (bi < 0 || bi >= SQ_NTRK) return 0;
    if (!down) {
        if (ms_key != bi + 1) return 0;
        ms_key = 0;
        if (!ms_done) mute_tap(bi);
        return 1;
    }
    if (!(btn_held & (1u << H1_BTN_EDIT)) || chrm_on || (!ui_seq_active() && bk10_down)) return 0;
    if (ui_seq_active()) edit_down = 3;
    if (ms_key && !ms_done) mute_tap(ms_key - 1);        /* two at once: the first was a tap */
    ms_key = (uint8_t)(bi + 1);
    ms_done = 0;
    ms_at = ms;
    return 1;
}

/* ---- Keybed Handler: BK1..BK8 [TRK 1..8], BK9 POOL, BK10 ROLL, W1..W16 Steps (BK11 CHRM: h1_key) ---- */
SMALL int ui_seq_key(int key, int down, uint32_t btn_held, uint32_t ms)
{
    int wi = white_idx(key);
    int bi = black_idx(key);

    /* P0-3 & P0-4 & P1-3: ALWAYS clean up BK10, roll-track, and held_keys on key-up BEFORE any early return! */
    if (!down) {
        if (bi == 9) { bk10_down = 0; stop_live_roll(); }
        if (bi >= 0 && bi < SQ_NTRK && roll_trk == bi && !bk10_down) stop_live_roll();
        const int fx = wi < 4 && (btn_held & (1u << H1_BTN_FX)) != 0u;       /* (the punch-ins take it) */
        if ((uisq.mode != UISQ_GRID && uisq.mode != UISQ_TRACKS) || away || fx) step_lost(wi);
        if (uisq.mode != UISQ_SONG || away || fx) song_lost(wi);
        if ((uisq.mode != UISQ_POOL || away || fx) && wi >= 0 && wi == up_hold_wi) {
            up_hold_wi = -1; up_hold_fired = 0u;
        }
    }

    /* Hold FX + W1..W4: Master Punch-In FX on ANY screen */
    if (wi >= 0 && wi < 4 && ((btn_held & (1u << H1_BTN_FX)) || (!down && (sq_punch_held >> wi & 1u)))) {
        if (down && page_down == H1_BTN_FX + 1) page_down = 0;
        if (down) sq_punch_held |= (uint8_t)(1u << wi);
        else      sq_punch_held &= (uint8_t)~(1u << wi);
        eng_punch_set(sq_punch_held);
        return 1;
    }
    if (uisq.mode == UISQ_NONE || away) return 0;

    /* BK1..BK11 on UISQ_POOL */
    if (uisq.mode == UISQ_POOL) {
        static const uint8_t AUD_N[4] = {48, 60, 67, 72};
        if (!down) {
            if (wi >= 0 && wi < 8 && up_hold_wi == (int8_t)wi) {
                uint8_t fired = up_hold_fired;
                up_hold_wi = -1;
                up_hold_fired = 0u;
                if (!fired && pool_cur >= SOUND_POOL_COUNT) {
                    uint8_t bank_base = (uint8_t)((pool_cur >> 3) << 3);
                    uint8_t pid = (uint8_t)(bank_base + (uint8_t)wi);
                    uint8_t u_idx = (uint8_t)(pid - SOUND_POOL_COUNT);
                    const UserPreset *up = &upresets.slot[u_idx];
                    pool_cur = pid;
                    if (!up->valid) {
                        pool_arm_pid = 0xFFu;
                        h1_toast("HOLD 1S TO SAVE");
                    } else {
                        const SeqTrack *tr_cur = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                        int juno_blocked = (up->inst == MACH_JUNO && seq_juno_elsewhere(seq_live_pat(uisq.pat), uisq.trk) >= 0);
                        int cross_type = (seq_inst_is_drum(up->inst) != seq_inst_is_drum(tr_cur->inst));
                        if (cross_type && pool_arm_pid != pid && !juno_blocked) {
                            pool_arm_pid = pid;
                            h1_toast("TAP AGAIN: LOAD");
                            return 1;
                        }
                        pool_arm_pid = 0xFFu;
                        {
                            SeqPat *ep = seq_edit_pat(uisq.pat);
                            int loaded;
                            if (!juno_blocked) seq_undo_push(uisq.pat);
                            loaded = apply_user_preset(ep, uisq.trk, u_idx);
                            if (loaded) {
                                seq_commit_pat(uisq.pat);
                                audition_user_preset(uisq.trk);
                                h1_toast(up->name);
                            }
                        }
                    }
                }
                return 1;
            }
            if (wi >= 12) {
                const SeqTrack *tr_p = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                pool_aud_held &= (uint8_t)~(1u << (wi - 12));
                eng_post_sq(0, PART(tr_p->inst, tr_p->algo), (int)uisq.trk, AUD_N[wi - 12], 0);
            }
            return 1;
        }
        if (bi == 8) { ui_seq_open_pool(0); return 1; }
        if (bi == 9) {
            pool_cur = SOUND_POOL_COUNT;
            pool_arm_pid = 0xFFu;
            up_hold_wi = -1; up_hold_fired = 0u;
            h1_toast("USER 1");
            return 1;
        }
        if (bi == 10) {
            pool_cur = (uint8_t)(SOUND_POOL_COUNT + 8u);
            pool_arm_pid = 0xFFu;
            up_hold_wi = -1; up_hold_fired = 0u;
            h1_toast("USER 2");
            return 1;
        }
        if (bi >= 0 && bi < SQ_NTRK) {
            uisq.trk = (uint8_t)bi; st.active_trk = (uint8_t)bi;
            ui_trk_oct_sync(uisq.trk);
            pool_arm_pid = 0xFFu;
            up_hold_wi = -1; up_hold_fired = 0u;
            return 1;
        }
        if (wi >= 0 && wi < 8) {
            if (pool_cur >= SOUND_POOL_COUNT) {
                uint8_t bank_base = (uint8_t)((pool_cur >> 3) << 3);
                uint8_t pid = (uint8_t)(bank_base + (uint8_t)wi);
                uint8_t u_idx = (uint8_t)(pid - SOUND_POOL_COUNT);
                if (btn_held & (1u << H1_BTN_REC)) {
                    uint8_t *zp = (uint8_t *)&upresets.slot[u_idx];
                    uint32_t zi;
                    char cb[16];
                    rec_down = 4;
                    up_hold_wi = -1; up_hold_fired = 0u;
                    pool_cur = pid;
                    pool_arm_pid = 0xFFu;
                    for (zi = 0; zi < (uint32_t)sizeof(UserPreset); zi++) zp[zi] = 0u;
                    h1_upresets_touch();
                    cb[0] = 'C'; cb[1] = 'L'; cb[2] = 'E'; cb[3] = 'A'; cb[4] = 'R';
                    cb[5] = 'E'; cb[6] = 'D'; cb[7] = ' '; cb[8] = 'U';
                    cb[9]  = (char)('0' + (u_idx + 1u) / 10u);
                    cb[10] = (char)('0' + (u_idx + 1u) % 10u);
                    cb[11] = '\0';
                    h1_toast(cb);
                    return 1;
                }
                up_hold_wi = (int8_t)wi;
                up_hold_ms = ms;
                up_hold_fired = 0u;
                return 1;
            }
            /* 8-bank mask 0x38u (56u) preserves ALL 8 factory banks (KICKS..PADS, 0..63)! */
            {
                uint8_t pid = (uint8_t)((pool_cur & 56u) + (uint8_t)wi);
                const SeqTrack *tr_cur = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                int loaded, cross_type = (seq_inst_is_drum(sound_pool[pid].inst) != seq_inst_is_drum(tr_cur->inst));
                pool_cur = pid;
                if (cross_type && pool_arm_pid != pid &&
                    !(sound_pool[pid].inst == MACH_JUNO && seq_juno_elsewhere(seq_live_pat(uisq.pat), uisq.trk) >= 0)) {   /* (refused below) */
                    /* 2nd-tap confirmation before overwriting Synth with Drum (or vice versa)! */
                    pool_arm_pid = pid;
                    audition_pool_preset(pid, uisq.trk);
                    h1_toast("TAP AGAIN: LOAD");
                    return 1;
                }
                pool_arm_pid = 0xFFu;
                {
                    SeqPat *ep = seq_edit_pat(uisq.pat);
                    seq_undo_push(uisq.pat);
                    loaded = apply_pool_preset(ep, uisq.trk, pid);
                    seq_commit_pat(uisq.pat);
                }
                audition_pool_preset(pid, uisq.trk);
                if (loaded) h1_toast(sound_pool[pid].name);
            }
            return 1;
        }
        if (wi >= 8 && wi < 12) {
            /* 4 Quick Category Pairs on W9..W12: tap toggles Bank A <-> Bank B inside each pair! */
            static const char *const B_NM[8] = {"KICKS", "SNARE", "HATS", "PERC", "BASS", "LEADS", "CHORD", "PADS"};
            uint8_t pair = (uint8_t)((wi - 8) * 2);
            uint8_t cur_b = (uint8_t)(pool_cur >> 3);
            uint8_t next_b = (cur_b == pair) ? (uint8_t)(pair + 1u) : pair;
            pool_cur = (uint8_t)((next_b << 3) | (pool_cur & 7u));
            pool_arm_pid = 0xFFu;
            up_hold_wi = -1; up_hold_fired = 0u;
            h1_toast(B_NM[next_b]);
            return 1;
        }
        if (wi >= 12) {
            pool_aud_held |= (uint8_t)(1u << (wi - 12));
            hand_note(key, uisq.pat, AUD_N[wi - 12], 110);
            return 1;
        }
        return 1;
    }

    /* TRACKS: the white keys play the picked track, as on HOME; REC + BK clears a track there too */
    if (uisq.mode == UISQ_TRACKS && down) {
        if (wi >= 0) {
            if (btn_held & (1u << H1_BTN_EDIT)) edit_down = 3;           /* (an accent: EDIT is used) */
            return 0;
        }
        if (bi >= 0 && bi < SQ_NTRK && !st.chromatic && (btn_held & (1u << H1_BTN_REC))) {
            rec_down = 4;
            return ui_seq_global_key(key, 1, btn_held, ms);
        }
    }

    /* BK1..BK8 pick the track on every other screen too, silently */
    if (uisq.mode != UISQ_GRID && bi >= 0 && bi < SQ_NTRK) {
        if (down) {
            select_track((uint8_t)bi);
            if (uisq.mode == UISQ_CHAIN || uisq.mode == UISQ_SONG) ui_seq_leave();   /* and on to its HOME */
        }
        return 1;
    }

    /* BK1..BK11 on SEQ GRID (when CHROMATIC == 0) */
    if (bi >= 0 && uisq.mode == UISQ_GRID && !chromatic) {
        if (!down) {
            if (bi == 9) { bk10_down = 0; stop_live_roll(); }
            if (bi < SQ_NTRK && roll_trk == bi && !bk10_down) stop_live_roll();
            return 1;
        }
        /* BK1..BK8 = Digitakt [TRK 1..8] Row! */
        if (bi < SQ_NTRK) {
            /* While holding BK10, tapping BK1..BK8 smoothly jumps the live audio-clock beat-roll to that track! */
            if (bk10_down) {
                char rt[24], *rp;
                uisq.trk = (uint8_t)bi;
                st.active_trk = (uint8_t)bi;
                ui_trk_oct_sync(uisq.trk);
                ui_oled_pulse_hdr();
                start_live_roll(bi);
                rp = u_puts(rt, "ROLL T"); rp = u_puti(rp, bi + 1);
                rp = u_puts(rp, " "); u_puts(rp, RETRIG_RATE_NM[roll_rate < 7u ? roll_rate : 2u]);
                h1_toast(rt);
                return 1;
            }
            /* Hold REC + BK1..BK8: Clear track trigs (re-tap while holding REC restores!) */
            if (btn_held & (1u << H1_BTN_REC)) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                char cb[20], *cp;
                rec_down = 4;
                uisq.trk = (uint8_t)bi;
                st.active_trk = (uint8_t)bi;
                ui_trk_oct_sync(uisq.trk);
                if (rec_clr_valid && rec_clr_pat == uisq.pat && rec_clr_trk == (uint8_t)bi &&
                    rec_clr_gen == seq_edit_gen() &&
                    seq_undo_pat() == (int)uisq.pat && seq_undo_pop(uisq.pat)) {
                    rec_clr_valid = 0;
                    cp = u_puts(cb, "T"); cp = u_puti(cp, bi + 1); u_puts(cp, " RESTORED");
                    h1_toast(cb);
                } else {
                    seq_undo_push_trk(uisq.pat, (uint8_t)bi);
                    clear_track_notes(ep, (uint8_t)bi);
                    seq_commit_pat(uisq.pat);
                    rec_clr_valid = 1; rec_clr_pat = uisq.pat; rec_clr_trk = (uint8_t)bi;
                    rec_clr_gen = seq_edit_gen();
                    cp = u_puts(cb, "T"); cp = u_puti(cp, bi + 1); u_puts(cp, " CLEARED");
                    h1_toast(cb);
                }
                return 1;
            }
            /* A tap picks the track cleanly and makes no sound (even during LIVE REC, so switching to Juno/Rhodes never drops a bogus C4!). */
            select_track((uint8_t)bi);
            return 1;
        }
        /* BK9 = SOUND POOL / INLINE SOUND LOCK */
        if (bi == 8) {
            if (held_here()) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                int wi_l;
                if (btn_held & (1u << H1_BTN_EDIT)) {
                    edit_down = 3;
                    for (wi_l = 0; wi_l < 16; wi_l++)
                        if (held_keys >> wi_l & 1u)
                            seq_lock_del(ep, uisq.trk, (uint8_t)(hold_page * 16u + (uint8_t)wi_l), SQLP_SOUND);
                    held_used |= held_keys;
                    pool_lock_arm = 0;
                    seq_commit_pat(uisq.pat);
                    h1_toast("SOUND LOCK CLR");
                } else {
                    char sb[24], *sp;
                    pool_cur = pool_lockable(ep, (int)pool_cur + (pool_lock_arm ? 1 : 0), 1);
                    pool_lock_arm = 1;
                    int rc = 0;
                    for (wi_l = 0; wi_l < 16; wi_l++)
                        if (held_keys >> wi_l & 1u) {
                            uint8_t s_i = (uint8_t)(hold_page * 16u + (uint8_t)wi_l);
                            int r;
                            ensure_step_note(ep, uisq.trk, s_i);
                            r = seq_lock_set(ep, uisq.trk, s_i, SQLP_SOUND, (uint8_t)(0x80u | pool_cur));
                            if (r < 0 && rc == 0) rc = r;
                        }
                    held_used |= held_keys;
                    seq_commit_pat(uisq.pat);
                    audition_pool_preset(pool_cur, uisq.trk);
                    if (rc < 0) lock_full_toast(rc);
                    else {
                        sp = u_puts(sb, "SLOCK: ");
                        u_puts(sp, sound_pool[pool_cur].name);
                        h1_toast(sb);
                    }
                }
            } else {
                ui_seq_open_pool(0);
            }
            return 1;
        }
        /* BK10 = RETRIG ROLL:
         *  - Holding W_step + tap BK10: toggles step-locked retrig AND opens 1-finger inline RATE|COUNT|CURVE strip!
         *  - Holding BK10 alone (no step held): IMMEDIATELY rolls the active track on audio clock (other hand free for K1/K2 or BK1..BK8)! */
        if (bi == 9) {
            if (held_here()) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                uint8_t cur_r = 0u, next_r;
                int wi_r;
                char rb[24];
                (void)seq_lock_get(ep, uisq.trk, uisq.step, SQLP_RETRIG, &cur_r);
                if (cur_r && retrig_edit) {
                    next_r = 0u;
                    retrig_edit = 0u;
                } else if (cur_r) {
                    next_r = cur_r;
                    retrig_edit = 1u;
                } else {
                    /* Musical default step-locked retrig: 1/16 X2 DN (clear Zone-2 feedback!) */
                    next_r = (uint8_t)((2u << 6) | (1u << 3) | 2u);
                    retrig_edit = 1u;
                }
                for (wi_r = 0; wi_r < 16; wi_r++) {
                    if (!(held_keys >> wi_r & 1u)) continue;
                    {
                        uint8_t stp_i = (uint8_t)(hold_page * 16u + (uint8_t)wi_r);
                        if (next_r) {
                            ensure_step_note(ep, uisq.trk, stp_i);
                            seq_lock_set(ep, uisq.trk, stp_i, SQLP_RETRIG, next_r);
                        } else {
                            seq_lock_del(ep, uisq.trk, stp_i, SQLP_RETRIG);
                        }
                    }
                }
                held_used |= held_keys;
                seq_commit_pat(uisq.pat);
                fmt_retrig_toast(rb, next_r);
                h1_toast(rb);
            } else {
                bk10_down = 1;
                start_live_roll(uisq.trk);
            }
            return 1;
        }
        return 1;
    }

    /* Key-up releases */
    if (!down && wi >= 0 && (held_keys >> wi & 1u)) {
        uint16_t bit = (uint16_t)(1u << wi);
        if (uisq.mode == UISQ_GRID && held_here() && !((held_fresh | held_used) & bit) && (ms - held_ms[wi]) < STEP_TAP_MS)
            step_toggle((uint8_t)(hold_page * 16u + (uint8_t)wi));
        held_keys &= (uint16_t)~bit;
        if (!held_keys) { pool_lock_arm = 0; retrig_edit = 0; unlock_latch_reset(); }
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_SONG && song_hold == wi) {
        if (!song_hold_done && song_hold_need2 && ((song_full >> song_slot) & 1u) &&
            (uint32_t)(ms - song_hold_ms) >= 1000u) {
            song_load_arm = (int8_t)song_slot;
            song_load_arm_ms = ms;
            h1_toast("UNSAVED - HOLD AGAIN");
        }
        song_hold = -1; song_hold_done = 0; song_hold_frac = 0.0f; song_hold_need2 = 0;
        return 1;
    }
    if (!down || wi < 0) return 1;
    if (uisq.mode == UISQ_TB3PO) return 1;

    if (uisq.mode == UISQ_CHAIN && wi < 6) {
        SeqChain *ch = seq_chain_work();
        if (wi == 4) {
            /* W5 = 1-Tap Undo/Pop: pops last Chain step (or reverts last Single pattern switch!) */
            if (ch->chain_on && ch->chain_len > 0u) {
                seq_chain_pop(ch);
                if (ch->chain_len == 0u) {
                    ch->chain_on = 0u;
                    chain_cur = 0u;
                    h1_toast("SINGLE MODE");
                } else {
                    if (chain_cur >= ch->chain_len) chain_cur = (uint8_t)(ch->chain_len - 1u);
                    h1_toast("STEP REMOVED");
                }
                seq_chain_commit();
            } else if (pat_prev_sw < SQ_NPAT && pat_prev_sw != uisq.pat) {
                static const uint8_t PK[4][2] = {{0, 0}, {9, 2}, {10, 2}, {0, 2}};
                uint8_t prev = pat_prev_sw;
                pat_prev_sw = uisq.pat;
                uisq.pat = prev;
                if (prev < 4u) { st.keys[0] = PK[prev][0]; st.keys[1] = PK[prev][1]; }
                ui_trk_oct_pat(prev);
                ch->chain_on = 0u;
                ch->start_pat = prev;
                if (seq_playing()) seq_queue(prev);
                seq_chain_commit();
                h1_toast("PAT REVERTED");
            }
            return 1;
        }
        if (wi == 5) {
            /* W6 = Clean 1-tap exit back to SINGLE pattern mode */
            ch->chain_on = 0u;
            ch->start_pat = uisq.pat;
            if (seq_playing()) seq_queue(uisq.pat);
            seq_chain_commit();
            h1_toast("SINGLE MODE");
            return 1;
        }
        if (btn_held & (1u << H1_BTN_SEQ)) {
            if (seq_chain_push(ch, (uint8_t)wi) >= 0) {
                ch->chain_on = 1u;
                chain_cur = ch->chain_len > 0u ? (uint8_t)(ch->chain_len - 1u) : 0u;
                seq_chain_commit();
            }
            return 1;
        }
        if (btn_held & (1u << H1_BTN_REC)) {
            rec_down = 4;
            seq_chain_clear(ch, (uint8_t)wi);
            chain_cur = 0u;
            seq_chain_commit();
            h1_toast("CHAIN CLEARED");
            return 1;
        }
        /* Clean 1-tap Single Pattern switch (exits Chain cleanly + syncs showcase key/scale + per-track bass octave!) */
        if (uisq.pat != (uint8_t)wi) {
            static const uint8_t PK[4][2] = {{0, 0}, {9, 2}, {10, 2}, {0, 2}};
            pat_prev_sw = uisq.pat;
            if ((uint8_t)wi < 4u) { st.keys[0] = PK[wi][0]; st.keys[1] = PK[wi][1]; }
            ui_trk_oct_pat((uint8_t)wi);
        }
        uisq.pat = (uint8_t)wi;
        ch->chain_on = 0u;
        ch->start_pat = (uint8_t)wi;
        if (seq_playing()) seq_queue((uint8_t)wi);
        seq_chain_commit();
        return 1;
    }
    if (uisq.mode == UISQ_SIDE) {
        SeqChain *ch = seq_chain_work();
        if (wi == 0) {                           /* W1 = PUMP on / off, back to the amount it had */
            if (ch->sc[0] > 0u) { pump_last = ch->sc[0]; ch->sc[0] = 0u; }
            else                ch->sc[0] = pump_last;
            seq_chain_commit();
            side_flash_on_ms = seq_now_ms ? seq_now_ms : 1u;
        } else if (wi == 1) {                    /* W2 = next trigger */
            ch->sc[1] = (uint8_t)((ch->sc[1] + 1u) % PUMP_NTRIG);
            seq_chain_commit();
            side_flash_trig_ms = seq_now_ms ? seq_now_ms : 1u;
        }
        return 1;
    }
    if (uisq.mode == UISQ_MASTER && wi == 0) {
        SeqChain *ch = seq_chain_work();
        if (ch->rumble > 0u) {
            rmb_last = ch->rumble;
            ch->rumble = 0u;
        } else {
            ch->rumble = rmb_last ? rmb_last : 55u;
        }
        seq_chain_commit();
        master_flash_rmb_ms = seq_now_ms ? seq_now_ms : 1u;
        return 1;
    }
    if (uisq.mode == UISQ_SONG && wi < (int)SQ_NSLOTS && !song_want && !song_save_prog) {
        song_look();
        if ((uint8_t)wi != song_slot) song_load_arm = -1;
        if (song_load_arm >= 0 && (uint32_t)(ms - song_load_arm_ms) >= 4000u) song_load_arm = -1;
        song_slot = (uint8_t)wi;
        song_hold = (int8_t)wi;
        song_hold_ms = ms;
        song_hold_done = 0;
        song_hold_frac = 0.0f;
        song_hold_need2 = (uint8_t)(seq_song_dirty() && song_load_arm != (int8_t)song_slot);
        return 1;
    }

    /* SEQ GRID / TRIG white step keys W1..W16 */
    if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG) {
        uint8_t s = (uint8_t)(uisq.page * 16u + (uint8_t)wi);
        SeqPat *ep = seq_edit_pat(uisq.pat);
        uisq.step = s;
        if (btn_held & (1u << H1_BTN_EDIT)) {
            /* Note-safe Lock-Only Trig: toggles on EMPTY / LOCK-ONLY steps; never deletes an active note! */
            const SeqStep *cur = seq_step_get(ep, uisq.trk, s);
            char lb[20], *lp;
            edit_down = 3;
            lp = u_puts(lb, "S"); if (s + 1u < 10u) *lp++ = '0'; lp = u_puti(lp, (int)s + 1);
            if (cur && (cur->flags & SQF_NOTE)) {
                h1_toast("CLR STEP 1ST");
                return 1;
            }
            seq_undo_push(uisq.pat);
            if (cur && (cur->flags & SQF_LOCK)) {
                seq_step_clear(ep, uisq.trk, s);
                u_puts(lp, " CLEARED");
            } else {
                SeqStep *stp = seq_step_get_mut(ep, uisq.trk, s);
                if (stp)
                    stp->flags = SQF_LOCK;
                u_puts(lp, " LOCK TRIG");
            }
            seq_commit_pat(uisq.pat);
            h1_toast(lb);
            return 1;
        }
        if (uisq.mode == UISQ_TRIG) return 1;
        if (!held_here()) held_keys = 0;
        hold_page = uisq.page; hold_trk = uisq.trk; hold_pat = uisq.pat;
        held_keys |= (uint16_t)(1u << wi);
        held_fresh &= (uint16_t)~(1u << wi);
        held_used &= (uint16_t)~(1u << wi);
        held_ms[wi] = ms;
        {
            const SeqStep *cur = seq_step_get(ep, uisq.trk, s);
            if (cur && (cur->flags & SQF_NOTE) && cur->notes[0] && !ep->trk[uisq.trk].drum_bus)
                brush_set((uint8_t)(cur->notes[0] - 1u));   /* pick up exact note brush on press/hold even while playing */
            if (!cur || !(cur->flags & (SQF_NOTE | SQF_LOCK))) {
                held_fresh |= (uint16_t)(1u << wi);
                step_toggle(s);
            }
        }
        return 1;
    }
    return 1;
}

/* ---- Encoders inside Sequencer -------------------------------------------------------- */
SMALL int ui_seq_encoder(int enc, int d)
{
    SeqPat *ep;
    SeqTrack *tr;
    if (uisq.mode == UISQ_NONE || away || d == 0) return 0;
    if (edit_down) edit_down = 2;

    if (enc == H1_ENC_SELECT) {
        if (uisq.mode == UISQ_SONG) return 1;    /* P1-12: consumed no-op on SONGS */
        if (uisq.mode == UISQ_TRIG) {
            int len = seq_live_pat(uisq.pat)->trk[uisq.trk].len;
            int ns = ((int)uisq.step + d) % (len > 0 ? len : 16);
            if (ns < 0) ns += len;
            uisq.step = (uint8_t)ns;
            return 1;
        }
        if (uisq.mode == UISQ_GRID && held_here()) {
            ep = seq_edit_pat(uisq.pat);
            tr = &ep->trk[uisq.trk];
            (void)ui_seq_hold_lock(H1_ENC_SELECT, SQLP_LEVEL, (int)tr->level, 0, 100, d, 0, -1, 0);
            return 1;
        }
        /* Universal Track Volume everywhere else (matches HOME accel ±3 & ui_seq_pat)! */
        {
            uint8_t p_v = ui_seq_pat();
            int step = ctl_no_accel ? d : h1_ui_accel(H1_ENC_SELECT, d);
            int cap = (d < 0 ? -d : d);
            if (cap < 3) cap = 3;
            if (step > cap) step = cap;
            else if (step < -cap) step = -cap;
            ep = seq_edit_pat(p_v);
            tr = &ep->trk[uisq.trk];
            if (ui_seq_hold_lock(H1_ENC_SELECT, SQLP_LEVEL, (int)tr->level, 0, 100, d, 0, -1, 0) ||
                ui_seq_live_lock_ex(H1_ENC_SELECT, SQLP_LEVEL, (int)tr->level, 0, 100, d, 0, -1, 0))
                return 1;
            tr->level = (uint8_t)iclamp((int)tr->level + step, 0, 100);
            seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(p_v);
            {
                char tb[24], *p;
                p = u_puts(tb, "T"); p = u_puti(p, (int)uisq.trk + 1);
                p = u_puts(p, " "); p = u_puts(p, insts[tr->inst]->name);
                u_puts(p, " VOL");
                h1_vol_ring(tb, tr->level);
            }
        }
        return 1;
    }

    if (enc == H1_ENC_PRESET) {
        if (uisq.mode == UISQ_SONG) return 1;    /* safe consumed no-op on SONGS */
        if (uisq.mode == UISQ_GRID && held_here()) {
            /* P2-1 / Spec §2.2-2.3: Hold Step + PRESETS scrolls & locks Sound Pool preset! */
            int wi_p, rc = 0;
            char sb[24], *sp;
            ep = seq_edit_pat(uisq.pat);
            pool_cur = pool_lockable(ep, (int)pool_cur + d, d);
            pool_lock_arm = 1;
            for (wi_p = 0; wi_p < 16; wi_p++)
                if (held_keys >> wi_p & 1u) {
                    uint8_t s_i = (uint8_t)(hold_page * 16u + (uint8_t)wi_p);
                    int r;
                    ensure_step_note(ep, uisq.trk, s_i);
                    r = seq_lock_set(ep, uisq.trk, s_i, SQLP_SOUND, (uint8_t)(0x80u | pool_cur));
                    if (r < 0 && rc == 0) rc = r;
                }
            held_used |= held_keys;
            seq_commit_pat(uisq.pat);
            audition_pool_preset(pool_cur, uisq.trk);
            if (rc < 0) lock_full_toast(rc);
            else {
                sp = u_puts(sb, "SLOCK: "); u_puts(sp, sound_pool[pool_cur].name);
                h1_toast(sb);
            }
            return 1;
        }
        if (edit_down) {
            /* Hold EDIT + M3 (PRESETS) = Swap Active Track Machine everywhere */
            ep = seq_edit_pat(uisq.pat);
            if (trk_swap_inst(ep, uisq.trk, d)) {
                seq_commit_pat(uisq.pat);
                if (uisq.mode == UISQ_TB3PO && ep->trk[uisq.trk].inst != MACH_BASS)
                    uisq.mode = UISQ_GRID;
                ui_oled_pulse_hdr();
            }
            return 1;
        }
        {
            uint8_t prev = uisq.trk;
            ui_seq_step_track(d);
            if (uisq.trk != prev) {
                const SeqTrack *ntr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                if (uisq.mode == UISQ_TB3PO && ntr->inst != MACH_BASS)
                    uisq.mode = UISQ_GRID;
                if (uisq.mode == UISQ_TRIG && ntr->len > 0 && uisq.step >= ntr->len)
                    uisq.step = (uint8_t)(ntr->len - 1u);
                ui_oled_pulse_hdr();
                h1_state_touch();
            }
        }
        return 1;
    }

    if (enc == H1_ENC_ALGO) {
        if (uisq.mode == UISQ_SIDE) {
            SeqChain *ch = seq_chain_work();     /* ALGORITHM = trigger, the same as K2 */
            ch->sc[1] = (uint8_t)iclamp((int)ch->sc[1] + d, 0, PUMP_NTRIG - 1);
            seq_chain_commit();
            side_flash_trig_ms = seq_now_ms ? seq_now_ms : 1u;
            return 1;
        }
        if (uisq.mode == UISQ_MASTER) {
            SeqChain *ch = seq_chain_work();
            int sd_g = seq_accel(enc, d);
            char gb[18];
            ch->master_glue = (uint8_t)iclamp((int)ch->master_glue + sd_g, 0, 100);
            seq_chain_commit();
            u_puts(u_puti(u_puts(gb, "GLUE "), ch->master_glue), "%");
            h1_toast(gb);
            return 1;
        }
        ep = seq_edit_pat(uisq.pat);
        tr = &ep->trk[uisq.trk];
        if (uisq.mode == UISQ_POOL) {
            int np = ((int)pool_cur + d) % (int)POOL_TOTAL;
            if (np < 0) np += (int)POOL_TOTAL;
            pool_cur = (uint8_t)np;
            pool_arm_pid = 0xFFu;
            up_hold_wi = -1; up_hold_fired = 0u;
            if (pool_cur < SOUND_POOL_COUNT) {
                apply_pool_preset(ep, uisq.trk, pool_cur);
                seq_commit_pat(uisq.pat);
                audition_pool_preset(pool_cur, uisq.trk);
            } else {
                uint8_t u_idx = (uint8_t)(pool_cur - SOUND_POOL_COUNT);
                if (upresets.slot[u_idx].valid && apply_user_preset(ep, uisq.trk, u_idx)) {
                    seq_commit_pat(uisq.pat);
                    audition_user_preset(uisq.trk);
                }
            }
            return 1;
        }
        if ((uisq.mode == UISQ_GRID && held_here()) ||
            (uisq.mode == UISQ_TRIG && !(tr->inst == MACH_JUNO && edit_down))) {
            /* Hold Step(s) + ALGO (or ALGO on TRIG): Sample/Variant or Sound Pool Lock across all held steps! */
            uint8_t cur_s = tr->algo, lk;
            int wi_a;
            if (pool_lock_arm) {
                char sb[24], *sp;
                int rc = 0;
                pool_cur = pool_lockable(ep, (int)pool_cur + d, d);
                if (uisq.mode == UISQ_TRIG) {
                    ensure_step_note(ep, uisq.trk, uisq.step);
                    rc = seq_lock_set(ep, uisq.trk, uisq.step, SQLP_SOUND, (uint8_t)(0x80u | pool_cur));
                } else {
                    for (wi_a = 0; wi_a < 16; wi_a++)
                        if (held_keys >> wi_a & 1u) {
                            uint8_t s_i = (uint8_t)(hold_page * 16u + (uint8_t)wi_a);
                            int r;
                            ensure_step_note(ep, uisq.trk, s_i);
                            r = seq_lock_set(ep, uisq.trk, s_i, SQLP_SOUND, (uint8_t)(0x80u | pool_cur));
                            if (r < 0 && rc == 0) rc = r;
                        }
                    held_used |= held_keys;
                }
                seq_commit_pat(uisq.pat);
                audition_pool_preset(pool_cur, uisq.trk);
                if (rc < 0) lock_full_toast(rc);
                else {
                    sp = u_puts(sb, "SLOCK: "); u_puts(sp, sound_pool[pool_cur].name);
                    h1_toast(sb);
                }
                return 1;
            }
            {
                int na = NALGOS(tr->inst), nv, rc = 0;
                char sb[24], *sp;
                if (seq_lock_get(ep, uisq.trk, uisq.step, SQLP_SOUND, &lk) && !(lk & 0x80u)) cur_s = lk;
                nv = ((int)cur_s + d) % na;
                if (nv < 0) nv += na;
                if (uisq.mode == UISQ_TRIG) {
                    ensure_step_note(ep, uisq.trk, uisq.step);
                    rc = seq_lock_set(ep, uisq.trk, uisq.step, SQLP_SOUND, (uint8_t)nv);
                } else {
                    for (wi_a = 0; wi_a < 16; wi_a++)
                        if (held_keys >> wi_a & 1u) {
                            uint8_t s_i = (uint8_t)(hold_page * 16u + (uint8_t)wi_a);
                            int r;
                            ensure_step_note(ep, uisq.trk, s_i);
                            r = seq_lock_set(ep, uisq.trk, s_i, SQLP_SOUND, (uint8_t)nv);
                            if (r < 0 && rc == 0) rc = r;
                        }
                    held_used |= held_keys;
                }
                seq_commit_pat(uisq.pat);
                if (rc < 0) lock_full_toast(rc);
                else {
                    sp = u_puts(sb, "LOCK: "); u_puts(sp, h1_algo_name(tr->inst, nv));
                    h1_toast(sb);
                }
                return 1;
            }
        }
        {
            int na = NALGOS(tr->inst);
            uint8_t old_a = tr->algo;
            int was_scw = (tr->inst == MACH_DT_SMP && dtsmp_sample_is_scw(old_a));
            int nv, jcat = 0;
            if (tr->inst == MACH_JUNO && edit_down) {
                edit_down = 2;
                nv = juno_cat_jump((int)old_a, d > 0 ? 1 : -1);
                jcat = 1;
            } else {
                nv = ((int)old_a + d) % na;
                if (nv < 0) nv += na;
            }
            if (old_a != nv) strip_algo(&tr->strip, tr->inst, nv, old_a);
            tr->algo = (uint8_t)nv;
            if (tr->inst == MACH_DT_SMP) {
                int is_scw = dtsmp_sample_is_scw(nv);
                tr->drum_bus = dtsmp_sample_is_drum(nv) ? 1u : 0u;
                tr->vmode = is_scw ? VMODE_POLY : VMODE_MONO;
                /* P2-14: apply exact same SCW/sample defaults as HOME set_track_algo() */
                if (is_scw && !was_scw) {
                    tr->strip.src[1] = 24u;
                    tr->strip.src[2] = 30u;
                } else if (!is_scw && was_scw) {
                    tr->strip.src[1] = 0u;
                    tr->strip.src[2] = 99u;
                }
            } else if (tr->inst == MACH_SYNTH) {
                tr->drum_bus = 0u;
                tr->vmode = syn_is_poly(nv) ? VMODE_POLY : VMODE_CHORD1;
            }
            seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(uisq.pat);
            ui_oled_pulse_hdr();
            if (jcat) juno_cat_toast(nv);
        }
        return 1;
    }

    /* K1..K4 encoders */
    {
        int k = enc - H1_ENC_K1;
        int sd = seq_accel(enc, d);
        if (k < 0 || k > 3) return 0;

        if (uisq.mode == UISQ_POOL) {
            ep = seq_edit_pat(uisq.pat);
            if (k == 0) {
                pool_cur = (uint8_t)iclamp((int)pool_cur + d, 0, (int)POOL_TOTAL - 1);
                pool_arm_pid = 0xFFu;
                up_hold_wi = -1; up_hold_fired = 0u;
                if (pool_cur < SOUND_POOL_COUNT) {
                    apply_pool_preset(ep, uisq.trk, pool_cur);
                    seq_commit_pat(uisq.pat);
                    audition_pool_preset(pool_cur, uisq.trk);
                } else {
                    uint8_t u_idx = (uint8_t)(pool_cur - SOUND_POOL_COUNT);
                    if (upresets.slot[u_idx].valid && apply_user_preset(ep, uisq.trk, u_idx)) {
                        seq_commit_pat(uisq.pat);
                        audition_user_preset(uisq.trk);
                    }
                }
            } else if (k == 1) {
                int pg = iclamp((int)(pool_cur >> 3) + d, 0, (int)POOL_NBANKS - 1);
                pool_cur = (uint8_t)(pg * 8 + (pool_cur & 7));
                pool_arm_pid = 0xFFu;
                up_hold_wi = -1; up_hold_fired = 0u;
            } else if (k == 2) {
                ui_seq_step_track(d);
            } else {
                ep->trk[uisq.trk].level = (uint8_t)iclamp((int)ep->trk[uisq.trk].level + sd, 0, 100);
                seq_record_trk_ov(ep, uisq.trk);
                seq_commit_pat(uisq.pat);
            }
            return 1;
        }
        if (uisq.mode == UISQ_GRID) {
            ep = seq_edit_pat(uisq.pat);
            tr = &ep->trk[uisq.trk];
            /* Inline Step-Retrig Edit (just hold W_step after tapping BK10 — zero 3-finger chord!) OR Live Roll (hold BK10 alone!) */
            if ((retrig_edit && held_here()) || bk10_down) {
                if (held_here()) {
                    uint8_t rb = 0u;
                    int rate, cnt, crv, wi_r;
                    char tb[24];
                    (void)seq_lock_get(ep, uisq.trk, uisq.step, SQLP_RETRIG, &rb);
                    if (!rb) rb = (uint8_t)((roll_curve << 6) | (3u << 3) | 4u);
                    rate = (int)(rb & 7u);
                    cnt  = (int)(((rb >> 3) & 7u) + 1u);
                    crv  = (int)((rb >> 6) & 3u);
                    if (k == 0)      rate = iclamp(rate + d, 0, 6);
                    else if (k == 1) cnt  = iclamp(cnt + d, 1, 8);
                    else if (k == 2) crv  = iclamp(crv + d, 0, 3);
                    else if (k == 3) cnt  = (d < 0) ? 1 : (cnt <= 1 ? 4 : cnt);
                    rb = (cnt <= 1) ? 0u : (uint8_t)((crv << 6) | ((cnt - 1) << 3) | rate);
                    for (wi_r = 0; wi_r < 16; wi_r++) {
                        if (!(held_keys >> wi_r & 1u)) continue;
                        {
                            uint8_t s_i = (uint8_t)(hold_page * 16u + (uint8_t)wi_r);
                            if (rb) {
                                ensure_step_note(ep, uisq.trk, s_i);
                                seq_lock_set(ep, uisq.trk, s_i, SQLP_RETRIG, rb);
                            } else {
                                seq_lock_del(ep, uisq.trk, s_i, SQLP_RETRIG);
                            }
                        }
                    }
                    held_used |= held_keys;
                    seq_commit_pat(uisq.pat);
                    fmt_retrig_toast(tb, rb);
                    h1_toast(tb);
                } else {
                    char tb[24], *tp;
                    if (k == 0) roll_rate = (uint8_t)iclamp((int)roll_rate + d, 0, 6);
                    else if (k == 1) roll_curve = (uint8_t)iclamp((int)roll_curve + d, 0, 3);
                    if (roll_trk >= 0) eng_live_roll_set(roll_trk, roll_rate, roll_curve);
                    tp = u_puts(tb, "ROLL "); tp = u_puts(tp, RETRIG_RATE_NM[roll_rate]);
                    tp = u_puts(tp, " "); u_puts(tp, RETRIG_CRV_NM[roll_curve]);
                    h1_toast(tb);
                }
                return 1;
            }
            if (held_here()) {
                /* Multi-step P-lock chord + universal < 0 CCW unlock + LOCKS FULL guard */
                uint8_t slot = src_lock(tr, k);
                int coarse = edit_down != 0;
                int amp_k = h1_src_amp(tr->inst, tr->algo, k);
                int is_en = (amp_k == DR_AMP_TYPE);
                int hi_v = is_en ? 6 : 100;
                int base_v = (int)*h1_src_at(&tr->strip, tr->inst, tr->algo, k);
                if (slot < SQLP_COUNT)
                    (void)ui_seq_hold_lock(enc, slot, base_v, 0, hi_v, d, coarse, k, is_en);
                return 1;
            }
            if (edit_down != 0) {
                edit_down = 2;
                if (k == 0) {
                    seq_set_trk_len(ep, uisq.trk, (uint8_t)iclamp((int)tr->len + d, 1, SQ_NSTEP));
                    clamp_seq_page();
                }
                else if (k == 1) tr->speed = (uint8_t)iclamp((int)tr->speed + d, 0, SQ_NSPEED - 1);
                else if (k == 2) ep->swing = (uint8_t)iclamp((int)ep->swing + d, 50, 80);
                else {
                    seq_set_pat_len(ep, (uint8_t)iclamp((int)ep->mlen + d, 1, SQ_NSTEP));
                    clamp_seq_page();
                }
                seq_commit_pat(uisq.pat);
                return 1;
            }
            {
                static const int PCT_M[5] = {0, 25, 50, 75, 100};
                static const int LEN_M[6] = {0, 25, 50, 75, 99, 100};
                uint8_t *q = h1_src_at(&tr->strip, tr->inst, tr->algo, k);
                uint8_t slot = src_lock(tr, k);
                int nv;
                if (slot < SQLP_COUNT && ui_seq_live_lock(enc, slot, (int)*q, d, 0, k))
                    return 1;
                nv = ctl_no_accel ? iclamp((int)*q + d, 0, 100)
                                  : h1_ui_step_snap(enc, (int)*q, d, 0, 100, 0,
                                                    (tr->inst == MACH_DT_SMP && k == 2) ? LEN_M : PCT_M,
                                                    (tr->inst == MACH_DT_SMP && k == 2) ? 6 : 5);
                if (h1_src_turn(tr->inst, tr->algo, k, (int)*q, d) >= 0) nv = h1_src_turn(tr->inst, tr->algo, k, (int)*q, d);
                *q = (uint8_t)nv;
            }
            seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (uisq.mode == UISQ_TRACKS) {
            static const int PCT_M[5] = {0, 25, 50, 75, 100};
            static const int PAN_M[5] = {-50, -25, 0, 25, 50};
            int coarse = edit_down != 0;
            ep = seq_edit_pat(uisq.pat);
            tr = &ep->trk[uisq.trk];
            if (k == 0) {
                if (ui_seq_hold_lock(enc, SQLP_LEVEL, (int)tr->level, 0, 100, d, coarse, -1, 0) ||
                    ui_seq_live_lock_ex(enc, SQLP_LEVEL, (int)tr->level, 0, 100, d, coarse, -1, 0))
                    return 1;
                tr->level = (uint8_t)(ctl_no_accel ? iclamp((int)tr->level + d, 0, 100)
                                                   : h1_ui_step_snap(enc, (int)tr->level, d, 0, 100, coarse, PCT_M, 5));
            } else if (k == 1) {
                if (ui_seq_hold_lock(enc, SQLP_PAN, (int)tr->pan + 50, 0, 100, d, coarse, -1, 0) ||
                    ui_seq_live_lock_ex(enc, SQLP_PAN, (int)tr->pan + 50, 0, 100, d, coarse, -1, 0))
                    return 1;
                tr->pan = (int8_t)(ctl_no_accel ? iclamp((int)tr->pan + d, -50, 50)
                                                : h1_ui_step_snap(enc, (int)tr->pan, d, -50, 50, coarse, PAN_M, 5));
            } else if (k == 2) {
                if (ui_seq_hold_lock(enc, SQLP_SEND_RV, (int)tr->rev_send, 0, 100, d, coarse, -1, 0) ||
                    ui_seq_live_lock_ex(enc, SQLP_SEND_RV, (int)tr->rev_send, 0, 100, d, coarse, -1, 0))
                    return 1;
                tr->rev_send = (uint8_t)(ctl_no_accel ? iclamp((int)tr->rev_send + d, 0, 100)
                                                      : h1_ui_step_snap(enc, (int)tr->rev_send, d, 0, 100, coarse, PCT_M, 5));
            } else if (k == 3) {
                if (ui_seq_hold_lock(enc, SQLP_SEND_EC, (int)tr->del_send, 0, 100, d, coarse, -1, 0) ||
                    ui_seq_live_lock_ex(enc, SQLP_SEND_EC, (int)tr->del_send, 0, 100, d, coarse, -1, 0))
                    return 1;
                tr->del_send = (uint8_t)(ctl_no_accel ? iclamp((int)tr->del_send + d, 0, 100)
                                                      : h1_ui_step_snap(enc, (int)tr->del_send, d, 0, 100, coarse, PCT_M, 5));
            }
            else return 1;
            if (k == 0) seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (uisq.mode == UISQ_TB3PO) {
            static const int PCT_M[5] = {0, 25, 50, 75, 100};
            const SeqTb3po *cur_g = seq_tb3po_get(uisq.pat, uisq.trk);
            SeqTb3po g;
            int coarse = edit_down != 0, regen = 1;
            if (!cur_g) return 1;
            g = *cur_g;
            if ((uisq.tb_page & 1u) == 0u) {
                if (k == 0) {
                    if (ctl_no_accel) {
                        g.density = (uint8_t)iclamp((int)g.density + d, 0, 100);
                    } else if (coarse) {
                        g.density = (uint8_t)h1_ui_step_snap(enc, (int)g.density, d, 0, 100, 1, PCT_M, 5);
                    } else {
                        const SeqTrack *tr_tb = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                        int len_tb = iclamp(tr_tb->len ? (int)tr_tb->len : 16, 1, SQ_NSTEP);
                        int cur_n = ((int)g.density * len_tb + 50) / 100;
                        if (g.density > 0u && cur_n == 0) cur_n = 1;
                        cur_n = iclamp(cur_n + d, 0, len_tb);
                        g.density = (uint8_t)((cur_n * 100 + len_tb / 2) / len_tb);
                    }
                }
                else if (k == 1) g.accent = (uint8_t)(ctl_no_accel ? iclamp((int)g.accent + d, 0, 100)
                                                                   : h1_ui_step_snap(enc, (int)g.accent, d, 0, 100, coarse, PCT_M, 5));
                else if (k == 2) g.slide = (uint8_t)(ctl_no_accel ? iclamp((int)g.slide + d, 0, 100)
                                                                  : h1_ui_step_snap(enc, (int)g.slide, d, 0, 100, coarse, PCT_M, 5));
                else {
                    int sty = iclamp((int)seq_tb3po_get_style(uisq.pat, uisq.trk) + d, 0, SQ_TB3PO_NSTYLES - 1);
                    seq_tb3po_set_style(uisq.pat, uisq.trk, (uint8_t)sty);
                }
            } else {
                if (k == 0) g.root = (uint8_t)iclamp((int)g.root + d, 0, 11);
                else if (k == 1) g.scale = (uint8_t)iclamp((int)g.scale + d, 0, SQ_TB3PO_NSCALES - 1);
                else if (k == 2) g.oct_range = (uint8_t)iclamp((int)g.oct_range + d, 1, 3);
                else { g.mutate_bars = (uint8_t)iclamp((int)g.mutate_bars + d, 0, 16); regen = 0; }
            }
            seq_tb3po_set_cfg(uisq.pat, uisq.trk, &g, regen ? 0u : seq_tb3po_get_rng(uisq.pat, uisq.trk));
            if (regen) {
                ep = seq_edit_pat(uisq.pat);
                seq_tb3po_generate(ep, uisq.pat, uisq.trk);
                seq_commit_pat(uisq.pat);
            }
            seq_song_mark_dirty();
            h1_state_touch();
            return 1;
        }
        if (uisq.mode == UISQ_TRIG) {
            const SeqStep *cur_s;
            SeqStep *stp;
            int tab = uisq.trig_page % 3u;
            ep = seq_edit_pat(uisq.pat);
            cur_s = seq_step_get(ep, uisq.trk, uisq.step);
            if (tab == 0) {
                stp = seq_step_get_mut(ep, uisq.trk, uisq.step);
                if (!stp) return 1;
                if (k == 0) {
                    int n = stp->notes[0] ? (int)stp->notes[0] - 1 : (int)(ep->trk[uisq.trk].drum_bus ? 60u : brush_of(uisq.trk));
                    n = iclamp(n + d, 12, 108);
                    stp->notes[0] = (uint8_t)(n + 1);
                    stp->flags |= SQF_NOTE;
                    if (!stp->vel) stp->vel = ep->trk[uisq.trk].drum_bus ? 127u : 100u;
                    if (!stp->len) stp->len = 4u;
                    if (!ep->trk[uisq.trk].drum_bus) brush_set((uint8_t)n);
                } else if (k == 1) { ensure_step_note(ep, uisq.trk, uisq.step); stp->vel = (uint8_t)iclamp((int)stp->vel + sd, 1, 127); }
                else if (k == 2)   { ensure_step_note(ep, uisq.trk, uisq.step); stp->len = (uint8_t)iclamp((int)stp->len + d, 1, 64); }
                else               { ensure_step_note(ep, uisq.trk, uisq.step); stp->micro = (int8_t)iclamp((int)stp->micro + d, -23, 23); }
            } else if (tab == 1) {
                /* P3-1: never allocate an empty ghost SeqStep when clearing/turning off on an empty slot */
                if (k == 0) {
                    int ci = 0;
                    uint8_t cur_c = cur_s ? cur_s->cond : SQC_ALWAYS;
                    uint8_t nc;
                    for (ci = NCOND - 1; ci > 0 && COND_LIST[ci] != cur_c; ci--) ;
                    nc = COND_LIST[iclamp(ci + d, 0, NCOND - 1)];
                    if (!cur_s && nc == SQC_ALWAYS) return 1;
                    stp = seq_step_get_mut(ep, uisq.trk, uisq.step);
                    if (!stp) return 1;
                    stp->cond = nc;
                    if (stp->cond != SQC_ALWAYS) ensure_step_note(ep, uisq.trk, uisq.step);
                } else if (k == 1) {
                    if (d <= 0 && !cur_s) return 1;
                    stp = seq_step_get_mut(ep, uisq.trk, uisq.step);
                    if (!stp) return 1;
                    if (d > 0) { ensure_step_note(ep, uisq.trk, uisq.step); stp->flags |= SQF_SLIDE; }
                    else stp->flags &= (uint8_t)~SQF_SLIDE;
                } else {
                    uint8_t rb = 0u;
                    int rcnt, rrate, rcrv;
                    (void)seq_lock_get(ep, uisq.trk, uisq.step, SQLP_RETRIG, &rb);
                    rcnt  = rb ? (int)(((rb >> 3) & 7u) + 1u) : (cur_s ? (int)cur_s->ratchet : 1);
                    rrate = rb ? (int)(rb & 7u) : 4;
                    rcrv  = rb ? (int)((rb >> 6) & 3u) : (int)roll_curve;
                    if (k == 2) {
                        rcnt = iclamp(rcnt + d, 1, 8);
                    } else {
                        rrate = iclamp(rrate + d, 0, 6);
                        if (rcnt <= 1) rcnt = 2; /* P1-5: turning RATE auto-arms retrig x2 so K4 responds live */
                    }
                    if (!cur_s && rcnt <= 1) return 1;
                    stp = seq_step_get_mut(ep, uisq.trk, uisq.step);
                    if (!stp) return 1;
                    stp->ratchet = (uint8_t)rcnt;
                    if (rcnt <= 1) seq_lock_del(ep, uisq.trk, uisq.step, SQLP_RETRIG);
                    else {
                        ensure_step_note(ep, uisq.trk, uisq.step);
                        seq_lock_set(ep, uisq.trk, uisq.step, SQLP_RETRIG,
                                     (uint8_t)((rcrv << 6) | ((rcnt - 1) << 3) | rrate));
                    }
                }
            } else {
                /* Tab 2 (LOCKS): all 24 per-track P-locks across 6 banks (Bank 0 = CUTOFF/RESO/DRIVE/DECAY) */
                const uint8_t slot = LOCK_BANKS[lock_bank % NLOCK_BANKS][k];
                const uint32_t sbit = 1u << slot;
                const SeqTrack *tr_l = &ep->trk[uisq.trk];
                uint8_t cur_v = 0u;
                int has = seq_lock_get(ep, uisq.trk, uisq.step, slot, &cur_v);
                int hi_v = lock_param_hi(tr_l, slot);
                int is_en = lock_param_is_enum(tr_l, slot);
                unlock_latch_sync(uisq.trk, uisq.step);
                if (d > 0) unlock_ccw_mask &= ~sbit;
                if (slot == SQLP_RETRIG) {
                    if (!has && d < 0 && (unlock_ccw_mask & sbit)) {
                        /* Clamped at unlocked '--' after < 0 CCW clear */
                    } else {
                        int rcnt = has ? (int)(((cur_v >> 3) & 7u) + 1u) : 1;
                        int rrate = has ? (int)(cur_v & 7u) : 4;
                        int rcrv = has ? (int)((cur_v >> 6) & 3u) : (int)roll_curve;
                        rcnt = iclamp(rcnt + d, 1, 8);
                        if (rcnt <= 1) {
                            if (has) {
                                seq_lock_del(ep, uisq.trk, uisq.step, SQLP_RETRIG);
                                unlock_ccw_mask |= sbit;
                                h1_toast("LOCK CLEARED");
                            }
                        } else {
                            int rc;
                            ensure_step_note(ep, uisq.trk, uisq.step);
                            rc = seq_lock_set(ep, uisq.trk, uisq.step, SQLP_RETRIG,
                                              (uint8_t)((rcrv << 6) | ((rcnt - 1) << 3) | rrate));
                            if (rc < 0) lock_full_toast(rc);
                        }
                    }
                } else if (!has && d < 0 && (unlock_ccw_mask & sbit)) {
                    /* 9c: Stay clamped at unlocked '--' on continued CCW turns after clearing at 0! */
                } else if (has && cur_v == 0u && d < 0) {
                    seq_lock_del(ep, uisq.trk, uisq.step, slot);
                    unlock_ccw_mask |= sbit;
                    unlock_zero_mask |= sbit;
                    h1_toast("LOCK CLEARED");
                } else {
                    int base_v = lock_param_base(tr_l, uisq.trk, slot);
                    int start_v = has ? (int)cur_v
                                : ((d > 0 && (unlock_zero_mask & sbit)) ? 0
                                : ((!is_en && d > 0 && base_v >= hi_v) ? (hi_v / 2) : base_v));
                    int nv = (!has && !is_en && d > 0 && !(unlock_zero_mask & sbit) && base_v >= hi_v)
                           ? start_v
                           : (start_v + (is_en ? d : sd));
                    int rc;
                    unlock_zero_mask &= ~sbit;
                    rc = seq_lock_set(ep, uisq.trk, uisq.step, slot, (uint8_t)iclamp(nv, 0, hi_v));
                    if (rc < 0) lock_full_toast(rc);
                }
            }
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (uisq.mode == UISQ_SIDE) {
            SeqChain *ch = seq_chain_work();
            if (k == 0) {
                ch->sc[0] = (uint8_t)iclamp((int)ch->sc[0] + sd, 0, 100);
                if (ch->sc[0] > 0u) pump_last = ch->sc[0];
            } else if (k == 1) {
                ch->sc[1] = (uint8_t)iclamp((int)ch->sc[1] + d, 0, PUMP_NTRIG - 1);
            } else if (k == 2) {
                ch->sc[2] = (uint8_t)iclamp((int)ch->sc[2] + sd, 10, 100);
            } else {
                ch->sc[3] = (uint8_t)iclamp((int)ch->sc[3] + d, 0, 3);
            }
            seq_chain_commit();
            return 1;
        }
        if (uisq.mode == UISQ_MASTER) {
            SeqChain *ch = seq_chain_work();
            if (k == 0) {
                ch->master_glue = (uint8_t)iclamp((int)ch->master_glue + sd, 0, 100);
            } else if (k == 1) {
                ch->glue_hpf = (uint8_t)iclamp((int)ch->glue_hpf + d, 0, 4);
            } else if (k == 2) {
                ch->rumble = (uint8_t)iclamp((int)ch->rumble + sd, 0, 100);
                if (ch->rumble > 0u) rmb_last = ch->rumble;
            } else if (k == 3) {
                ch->rumble_tail = (uint8_t)iclamp((int)ch->rumble_tail + sd, 0, 100);
            }
            seq_chain_commit();
            return 1;
        }
        if (uisq.mode == UISQ_CHAIN) {
            SeqChain *ch = seq_chain_work();
            if (ch->chain_on && ch->chain_len > 0u) {
                if (k == 0)
                    chain_cur = (uint8_t)iclamp((int)chain_cur + d, 0, (int)ch->chain_len - 1);
                else if (k == 1 && chain_cur < ch->chain_len) {
                    ch->chain[chain_cur] = (uint8_t)(((int)ch->chain[chain_cur] + d + SQ_NPAT) % SQ_NPAT);
                    seq_chain_commit();
                } else if (k == 2 && chain_cur < ch->chain_len) {
                    static const uint8_t REPS[4] = {1, 2, 4, 8};
                    int ri = 0, j;
                    for (j = 0; j < 4; j++) if (REPS[j] == ch->chain_rep[chain_cur]) ri = j;
                    ri = iclamp(ri + d, 0, 3);
                    ch->chain_rep[chain_cur] = REPS[ri];
                    seq_chain_commit();
                } else if (k == 3 && d < 0) {
                    ch->chain_on = 0u;
                    seq_chain_commit();
                }
            } else {
                ep = seq_edit_pat(uisq.pat);
                tr = &ep->trk[uisq.trk];
                if (k == 0) {
                    int old_b = iclamp(((int)ep->mlen + 15) >> 4, 1, 4);
                    int new_b = iclamp(old_b + d, 1, 4);
                    seq_set_pat_len(ep, (uint8_t)(new_b * 16));
                    clamp_seq_page();
                    seq_commit_pat(uisq.pat);
                } else if (k == 1) {
                    seq_set_trk_len(ep, uisq.trk, (uint8_t)iclamp((int)tr->len + d, 1, SQ_NSTEP));
                    clamp_seq_page();
                    seq_commit_pat(uisq.pat);
                } else if (k == 2) {
                    ep->swing = (uint8_t)iclamp((int)ep->swing + d, 50, 80);
                    seq_commit_pat(uisq.pat);
                } else if (k == 3 && d > 0) {
                    if (ch->chain_len == 0u) seq_chain_push(ch, uisq.pat);
                    ch->chain_on = 1u;
                    seq_chain_commit();
                }
            }
            return 1;
        }
    }
    return 1;
}

SMALL int ui_seq_control(int enc, int *v, int *lo, int *hi, const char **name, const char **text)
{
    static char buf[H1_NENC][20];
    const SeqPat *pat;
    const SeqTrack *tr;
    int val = 0, a = 0, b = 100, k = enc - H1_ENC_K1;
    const char *nm = "", *tx = "";
    char *d;
    if (!ui_seq_active()) return 0;
    pat = seq_live_pat(uisq.pat);
    tr = &pat->trk[uisq.trk];
    d = buf[enc]; d[0] = 0; tx = d;
    if (enc == H1_ENC_PRESET) {
        if (edit_down) {
            val = tr->inst; a = 0; b = NINST - 1; nm = "MACHINE"; tx = insts[tr->inst]->name;
        } else {
            val = uisq.trk + 1; a = 1; b = SQ_NTRK; nm = "TRACK"; u_puti(u_puts(d, "T"), val);
        }
    } else if (enc == H1_ENC_SELECT) {
        if (uisq.mode == UISQ_SONG) return 0;
        if (uisq.mode == UISQ_TRIG) {
            val = uisq.step + 1; a = 1; b = tr->len ? tr->len : 16; nm = "STEP"; u_puti(d, val);
        } else {
            val = tr->level; a = 0; b = 100; nm = "TRACK VOL"; u_puts(u_puti(d, val), "%");
        }
    } else if (enc == H1_ENC_ALGO) {
        if (uisq.mode == UISQ_SIDE) {
            const SeqChain *ch = seq_chain_live();
            val = ch->sc[1]; a = 0; b = PUMP_NTRIG - 1; nm = "TRIG"; tx = pump_trig_name(ch->sc[1]);
        } else if (uisq.mode == UISQ_MASTER) {
            val = seq_chain_live()->master_glue; nm = "GLUE"; u_puts(u_puti(d, val), "%");
        } else {
            val = tr->algo; b = NALGOS(tr->inst) - 1;
            nm = (tr->inst == MACH_DT_SMP) ? "SAMPLE" : "ALGORITHM";
            tx = h1_algo_name(tr->inst, tr->algo);
        }
    } else if (k >= 0 && k < 4) {
        if (uisq.mode == UISQ_GRID) {
            TrackStrip strip = tr->strip;
            val = *h1_src_at(&strip, tr->inst, tr->algo, k); b = 100; nm = src_knob(tr, k); u_puti(d, val);
        } else if (uisq.mode == UISQ_TRACKS) {
            static const char *const N[4] = {"LEVEL", "PAN", "VERB", "ECHO"};
            nm = N[k];
            val = k == 0 ? tr->level : k == 1 ? tr->pan : k == 2 ? tr->rev_send : tr->del_send;
            if (k == 1) { a = -50; b = 50; }
            u_puti(d, val);
        } else if (uisq.mode == UISQ_TRIG) {
            /* P2-15: report exact TRIG tab K1..K4 labels/ranges instead of falling back to HOME machine knobs */
            const SeqStep *stp = seq_step_get(pat, uisq.trk, uisq.step);
            int tab = uisq.trig_page % 3u;
            if (tab == 0) {
                if (k == 0) {
                    val = (stp && stp->notes[0]) ? ((int)stp->notes[0] - 1) : (tr->drum_bus ? 60 : (int)brush_of(uisq.trk));
                    a = 12; b = 108; nm = "NOTE"; u_puti(d, val);
                } else if (k == 1) {
                    val = (stp && stp->vel) ? (int)stp->vel : (tr->drum_bus ? 127 : 100);
                    a = 1; b = 127; nm = "VEL"; u_puti(d, val);
                } else if (k == 2) {
                    val = (stp && stp->len) ? (int)stp->len : 4;
                    a = 1; b = 64; nm = "LEN"; u_puti(d, val);
                } else {
                    val = stp ? (int)stp->micro : 0;
                    a = -23; b = 23; nm = "MICRO"; u_puti(d, val);
                }
            } else if (tab == 1) {
                if (k == 0) {
                    int ci = 0;
                    uint8_t cc = stp ? stp->cond : SQC_ALWAYS;
                    for (ci = NCOND - 1; ci > 0 && COND_LIST[ci] != cc; ci--) ;
                    val = ci; a = 0; b = NCOND - 1; nm = "COND"; u_puti(d, val);
                } else if (k == 1) {
                    val = (stp && (stp->flags & SQF_SLIDE)) ? 1 : 0;
                    a = 0; b = 1; nm = "SLIDE"; tx = val ? "ON" : "OFF";
                } else {
                    uint8_t rb = 0u;
                    int rcnt, rrate;
                    (void)seq_lock_get(pat, uisq.trk, uisq.step, SQLP_RETRIG, &rb);
                    rcnt = rb ? (int)(((rb >> 3) & 7u) + 1u) : (stp ? (int)stp->ratchet : 1);
                    rrate = rb ? (int)(rb & 7u) : 4;
                    if (k == 2) { val = rcnt; a = 1; b = 8; nm = "RETRIG"; u_puti(d, val); }
                    else        { val = rrate; a = 0; b = 6; nm = "RATE"; tx = RETRIG_RATE_NM[rrate < 7 ? rrate : 2]; }
                }
            } else {
                const uint8_t slot = LOCK_BANKS[lock_bank % NLOCK_BANKS][k];
                uint8_t lv = 0u;
                int has = seq_lock_get(pat, uisq.trk, uisq.step, slot, &lv);
                val = has ? (int)lv : lock_param_base(tr, uisq.trk, slot);
                b = lock_param_hi(tr, slot);
                nm = lock_param_name(tr, slot);
                lock_fmt_val(d, tr, slot, 1, (uint8_t)val);
            }
        } else if (uisq.mode == UISQ_TB3PO) {
            const SeqTb3po *g = seq_tb3po_get(uisq.pat, uisq.trk);
            if (!g) return 0;
            if ((uisq.tb_page & 1u) == 0u) {
                static const char *const GN[4] = {"DENS", "ACCENT", "SLIDE", "STYLE"};
                nm = GN[k];
                if (k == 0)      { val = g->density; b = 100; u_puts(u_puti(d, val), "%"); }
                else if (k == 1) { val = g->accent;  b = 100; u_puts(u_puti(d, val), "%"); }
                else if (k == 2) { val = g->slide;   b = 100; u_puts(u_puti(d, val), "%"); }
                else             { val = seq_tb3po_get_style(uisq.pat, uisq.trk); b = SQ_TB3PO_NSTYLES - 1; tx = TB3PO_STYLE_NAMES[val]; }
            } else {
                static const char *const KN2[4] = {"ROOT", "SCALE", "OCTS", "MUTATE"};
                nm = KN2[k];
                if (k == 0)      { val = g->root; b = 11; tx = TB_ROOT_NM[val % 12]; }
                else if (k == 1) { val = g->scale; b = SQ_TB3PO_NSCALES - 1; tx = TB3PO_SCALE_NAMES[val < SQ_TB3PO_NSCALES ? val : 0]; }
                else if (k == 2) { val = g->oct_range; a = 1; b = 3; u_puti(d, val); }
                else             { val = g->mutate_bars; b = 16; if (val) u_puts(u_puti(d, val), "B"); else tx = "OFF"; }
            }
        } else if (uisq.mode == UISQ_POOL) {
            if (k == 0) {
                val = pool_cur; b = (int)POOL_TOTAL - 1; nm = "PRESET";
                if (pool_cur < SOUND_POOL_COUNT) tx = sound_pool[pool_cur].name;
                else {
                    const UserPreset *up = &upresets.slot[pool_cur - SOUND_POOL_COUNT];
                    tx = up->valid ? up->name : "EMPTY";
                }
            }
            else if (k == 1) { val = pool_cur >> 3; b = (int)POOL_NBANKS - 1; nm = "BANK"; u_puti(d, val + 1); }
            else if (k == 2) { val = uisq.trk + 1; a = 1; b = SQ_NTRK; nm = "TRACK"; u_puti(u_puts(d, "T"), val); }
            else             { val = tr->level; b = 100; nm = "LEVEL"; u_puti(d, val); }
        } else if (uisq.mode == UISQ_CHAIN) {
            const SeqChain *ch = seq_chain_live();
            if (ch->chain_on && ch->chain_len > 0u) {
                if (k == 0)      { val = chain_cur; b = ch->chain_len - 1; nm = "SLOT"; u_puti(d, val + 1); }
                else if (k == 1) { val = chain_cur < ch->chain_len ? ch->chain[chain_cur] : 0; b = SQ_NPAT - 1; nm = "PAT"; d[0] = (char)('A' + val); d[1] = 0; }
                else if (k == 2) { val = chain_cur < ch->chain_len ? ch->chain_rep[chain_cur] : 1; a = 1; b = 8; nm = "REPS"; u_puti(d, val); }
                else             { val = 1; b = 1; nm = "MODE"; tx = "CHN"; }
            } else {
                if (k == 0)      { val = iclamp(((int)pat->mlen + 15) >> 4, 1, 4); a = 1; b = 4; nm = "BARS"; u_puts(u_puti(d, val), "B"); }
                else if (k == 1) { val = tr->len ? tr->len : 16; a = 1; b = SQ_NSTEP; nm = "TRK LEN"; u_puti(d, val); }
                else if (k == 2) { val = pat->swing; a = 50; b = 80; nm = "SWING"; u_puts(u_puti(d, val), "%"); }
                else             { val = 0; b = 1; nm = "MODE"; tx = "SNGL"; }
            }
        } else if (uisq.mode == UISQ_SONG) {
            val = song_slot + 1; a = 1; b = (int)SQ_NSLOTS; nm = "SLOT"; u_puti(d, val);
        } else if (uisq.mode == UISQ_SIDE) {
            const SeqChain *ch = seq_chain_live();
            val = ch->sc[k];
            if (k == 0)      { b = 100; nm = "PUMP"; u_puts(u_puti(d, val), "%"); }
            else if (k == 1) { b = PUMP_NTRIG - 1; nm = "TRIG"; tx = pump_trig_name(ch->sc[1]); }
            else if (k == 2) { a = 10; b = 100; nm = "LENGTH"; u_puts(u_puti(d, val), "%"); }
            else             { b = 3; nm = "SHAPE"; tx = sc_curve_name(ch->sc[3]); }
        } else if (uisq.mode == UISQ_MASTER) {
            const SeqChain *ch = seq_chain_live();
            if (k == 0)      { val = ch->master_glue; nm = "GLUE"; u_puts(u_puti(d, val), "%"); }
            else if (k == 1) { val = ch->glue_hpf; b = 4; nm = "SC HPF"; tx = HPF_LBL[val <= 4 ? val : 2]; }
            else if (k == 2) { val = ch->rumble; nm = "RUMBLE"; u_puts(u_puti(d, val), "%"); }
            else             { val = ch->rumble_tail; nm = "TAIL"; u_puts(u_puti(d, val), "%"); }
        } else {
            return 0;
        }
    } else {
        return 0;
    }
    if (v) *v = val;
    if (lo) *lo = a;
    if (hi) *hi = b;
    if (name) *name = nm;
    if (text) *text = tx;
    return 1;
}

SMALL int ui_seq_control_set(int enc, int want)
{
    int cur, lo, hi, n, dir, nv;
    if (!ui_seq_control(enc, &cur, &lo, &hi, 0, 0)) return 0;
    want = iclamp(want, lo, hi);
    dir = want > cur ? 1 : -1;
    ctl_no_accel = 1;
    for (n = 0; n < 130 && cur != want; n++) {
        ui_seq_encoder(enc, dir);
        ui_seq_control(enc, &nv, 0, 0, 0, 0);
        if (nv == cur || (nv - want) * dir > 0) break;
        cur = nv;
    }
    ctl_no_accel = 0;
    return 1;
}

SMALL void ui_seq_hold(uint32_t rec_ms) { (void)rec_ms; }

SMALL void ui_seq_tick(uint32_t now_ms)
{
    seq_now_ms = now_ms;
    live_roll_fire(now_ms);
    if (up_aud_active && (uint32_t)(now_ms - up_aud_ms) >= 250u)
        up_aud_stop();
    if (full_seen != seq_full_count()) { full_seen = seq_full_count(); h1_toast("STEPS FULL"); }
    if (song_save_prog && now_ms < song_save_ms) song_save_ms = now_ms;
    if (song_hold >= 0 && now_ms < song_hold_ms) song_hold_ms = now_ms;
    if (up_hold_wi >= 0 && now_ms < up_hold_ms) up_hold_ms = now_ms;
    if (uisq.mode != UISQ_POOL || away) {
        up_hold_wi = -1;
        up_hold_fired = 0u;
    } else if (pool_cur >= SOUND_POOL_COUNT && up_hold_wi >= 0 && !up_hold_fired &&
               (uint32_t)(now_ms - up_hold_ms) >= 1000u) {
        uint8_t bank_base = (uint8_t)((pool_cur >> 3) << 3);
        uint8_t u_idx = (uint8_t)(bank_base + (uint8_t)up_hold_wi - SOUND_POOL_COUNT);
        up_hold_fired = 1u;
        if (u_idx < H1_UPRESET_N)
            save_user_preset(u_idx, uisq.trk);
    }
    if (uisq.mode == UISQ_SONG && song_save_prog && (uint32_t)(now_ms - song_save_ms) >= 3000u) {
        song_save_prog = 0;
        song_save_fired = 1;
        song_load_arm = -1;
        if (seq_playing()) {
            song_want = 1;
            h1_toast("SAVES AT STOP");
        } else {
            song_want = 3;
            song_stop_ms = now_ms;
            h1_toast("SAVING SONG");
        }
    }
    if (song_load_arm >= 0 && song_hold < 0 && (uint32_t)(now_ms - song_load_arm_ms) >= 4000u)
        song_load_arm = -1;
    if (uisq.mode == UISQ_SONG && song_hold >= 0 && !song_hold_done) {
        uint32_t el = (uint32_t)(now_ms - song_hold_ms);
        if (!((song_full >> song_slot) & 1u)) {
            song_hold_frac = 0.0f;
            if (el >= 1000u) {
                song_hold_done = 1;
                song_load_arm = -1;
                song_hold_need2 = 0;
                h1_toast("EMPTY SLOT");
            }
        } else {
            uint32_t need_ms = song_hold_need2 ? 2000u : 1000u;
            song_hold_frac = clampf((f32)el * (song_hold_need2 ? (1.0f / 2000.0f) : (1.0f / 1000.0f)), 0.0f, 1.0f);
            if (el >= need_ms) {
                song_hold_done = 1;
                song_load_arm = -1;
                song_hold_need2 = 0;
                if (seq_playing()) {
                    seq_play(0);
                    ui_seq_rec_stop();
                }
                if (seq_song_load(song_slot) == 0) {
                    char lm[16], *lp = u_puts(lm, "LOADED SONG ");
                    u_puti(lp, (int)song_slot + 1);
                    ui_trk_oct_pat(uisq.pat);
                    song_look();
                    h1_toast(lm);
                } else {
                    h1_toast("EMPTY SLOT");
                }
            }
        }
    }
    (void)chain_add_key; (void)chain_add_done; (void)chain_add_ms; (void)chain_add_frac;
    (void)song_hold_frac; (void)song_ask; (void)picked;
}

SMALL void ui_seq_idle_tick(uint32_t now_ms)
{
    int t;
    seq_now_ms = now_ms;
    live_roll_fire(now_ms);
    if (up_aud_active && (uint32_t)(now_ms - up_aud_ms) >= 250u)
        up_aud_stop();
    if (ms_key && !ms_done && now_ms - ms_at >= SOLO_HOLD_MS) { ms_done = 1; solo_hold(ms_key - 1); }
    if (uisq.rec_mode == 2 && !armed && !seq_playing()) ui_seq_rec_stop();       /* STOP ends LIVE REC, whatever page is up */
    if (seq_playing()) {
        uint8_t cp = seq_cur_pat();
        const SeqPat *lp = seq_live_pat(cp);
        const SeqTrack *tr = &lp->trk[uisq.trk];
        uint32_t ptick = seq_pat_tick();
        uint32_t st_ticks = seq_speed_ticks(tr->speed);
        uint32_t len = tr->len ? tr->len : 16u;
        if (cp != uisq.pat) ui_trk_oct_next(uisq.pat, cp);
        uisq.pat = cp;
        uisq.play_step = (uint8_t)((ptick / st_ticks) % len);
        if (!was_playing) page_pin = 0u;
        was_playing = 1u;
        if (!page_pin || uisq.mode != UISQ_GRID || uisq.rec_mode == 2u) {
            uint8_t pb = (uint8_t)(uisq.play_step >> 4);
            if (pb < 4u) uisq.page = pb;
            clamp_seq_page();
        }
        ui_seq_pat_fx_sync();
        if (tb_bar_pat != cp) {
            tb_bar_pat = cp;
            for (t = 0; t < SQ_NTRK; t++) {
                uint32_t tl = lp->trk[t].len ? lp->trk[t].len : 16u;
                tb_last_bar[t] = ptick / (tl * seq_speed_ticks(lp->trk[t].speed));
            }
        } else {
            for (t = 0; t < SQ_NTRK; t++) {
                const SeqTb3po *g = seq_tb3po_get(cp, (uint8_t)t);
                uint32_t tl = lp->trk[t].len ? lp->trk[t].len : 16u;
                uint32_t bticks = tl * seq_speed_ticks(lp->trk[t].speed);
                uint32_t bar = ptick / bticks;
                if (bar < tb_last_bar[t]) tb_last_bar[t] = bar;
                else if (bar > tb_last_bar[t]) {
                    tb_last_bar[t] = bar;
                    if (g && g->mutate_bars > 0u && lp->trk[t].inst == MACH_BASS && (bar % g->mutate_bars) == 0u) {
                        SeqPat *ep = seq_edit_pat(cp);
                        seq_tb3po_mutate(ep, cp, (uint8_t)t);
                        seq_commit_pat(cp);
                        lp = seq_live_pat(cp);
                    }
                }
            }
        }
    } else {
        uisq.play_step = 0xFFu;
        was_playing = 0u;
        tb_bar_pat = 0xFFu;
        for (t = 0; t < SQ_NTRK; t++) tb_last_bar[t] = 0u;
    }
    /* P1-2: update act_ttl[] every frame on ALL pages (HOME 1..8 boxes never freeze white!) */
    for (t = 0; t < SQ_NTRK; t++) {
        uint8_t f = eng_trk_fires(t);
        if (f != act_seen[t]) { act_seen[t] = f; act_ttl[t] = ACT_FRAMES; }
        else if (act_ttl[t]) act_ttl[t]--;
    }
}

/* ---- Proposal B Option 1: Global Elektron Mode (BK1..BK10 on HOME/FLTR/AMP/LFO/FX) ---- */
SMALL int ui_seq_global_key(int key, int down, uint32_t btn_held, uint32_t ms)
{
    (void)ms;
    int bi = black_idx(key);
    /* P0-3 & P0-4: ALWAYS handle BK10 & roll-track release */
    if (!down) {
        if (bi == 9) { bk10_down = 0; stop_live_roll(); }
        if (bi >= 0 && bi < SQ_NTRK && roll_trk == bi && !bk10_down) stop_live_roll();
    }
    if (bi < 0) return 0;                        /* white keys W1..W16 play active track via h1_key! */

    if (st.chromatic) return 0;                  /* CHRM on: the keys are notes */

    if (!down) return 1;
    if (bi < SQ_NTRK) {
        if (bk10_down) {
            char rt[24], *rp;
            uisq.trk = (uint8_t)bi;
            st.active_trk = (uint8_t)bi;
            ui_trk_oct_sync(uisq.trk);
            ui_oled_pulse_hdr();
            start_live_roll(bi);
            rp = u_puts(rt, "ROLL T"); rp = u_puti(rp, bi + 1);
            rp = u_puts(rp, " "); u_puts(rp, RETRIG_RATE_NM[roll_rate < 7u ? roll_rate : 2u]);
            h1_toast(rt);
            return 1;
        }
        /* P2-1: Hold REC + BK1..BK8 clears/restores track trigs from HOME/FLTR/AMP/LFO/FX too! */
        if (btn_held & (1u << H1_BTN_REC)) {
            uint8_t p = ui_seq_pat();
            SeqPat *ep = seq_edit_pat(p);
            rec_down = 4;
            char cb[20], *cp;
            uisq.trk = (uint8_t)bi;
            st.active_trk = (uint8_t)bi;
            ui_trk_oct_sync(uisq.trk);
            if (rec_clr_valid && rec_clr_pat == p && rec_clr_trk == (uint8_t)bi &&
                rec_clr_gen == seq_edit_gen() &&
                seq_undo_pat() == (int)p && seq_undo_pop(p)) {
                rec_clr_valid = 0;
                cp = u_puts(cb, "T"); cp = u_puti(cp, bi + 1); u_puts(cp, " RESTORED");
                h1_toast(cb);
            } else {
                seq_undo_push_trk(p, (uint8_t)bi);
                clear_track_notes(ep, (uint8_t)bi);
                seq_commit_pat(p);
                rec_clr_valid = 1; rec_clr_pat = p; rec_clr_trk = (uint8_t)bi;
                rec_clr_gen = seq_edit_gen();
                cp = u_puts(cb, "T"); cp = u_puti(cp, bi + 1); u_puts(cp, " CLEARED");
                h1_toast(cb);
            }
            return 1;
        }
        select_track((uint8_t)bi);
        return 1;
    }
    if (bi == 8) {                               /* BK9: Open Sound Pool directly from HOME/any page */
        ui_seq_open_pool(1);
        return 1;
    }
    if (bi == 9) {                               /* BK10: 1-hand Live Beat-Roll on active track! */
        bk10_down = 1;
        start_live_roll(st.active_trk & 7u);
        return 1;
    }
    return 1;
}

SMALL int ui_seq_global_encoder(int enc, int d)
{
    int k = enc - H1_ENC_K1;
    if (!bk10_down || d == 0 || k < 0 || k > 1) return 0;
    {
        char tb[24], *tp;
        if (k == 0) roll_rate = (uint8_t)iclamp((int)roll_rate + d, 0, 6);
        else        roll_curve = (uint8_t)iclamp((int)roll_curve + d, 0, 3);
        if (roll_trk >= 0) eng_live_roll_set(roll_trk, roll_rate, roll_curve);
        tp = u_puts(tb, "ROLL "); tp = u_puts(tp, RETRIG_RATE_NM[roll_rate]);
        tp = u_puts(tp, " "); u_puts(tp, RETRIG_CRV_NM[roll_curve]);
        h1_toast(tb);
    }
    return 1;
}

static int trk_has_notes(const SeqPat *pat, int t)
{
    int s, len = pat->trk[t].len;
    for (s = 0; s < len; s++) {
        const SeqStep *stp = seq_step_get(pat, (uint8_t)t, (uint8_t)s);
        if (stp && (stp->flags & SQF_NOTE)) return 1;
    }
    return 0;
}

SMALL uint32_t ui_seq_playhead_led(void)
{
    if (seq_playing() && uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page)
        return 1u << SQ_WKEY[uisq.play_step & 15u];
    return 0u;
}

/* Elektron Mute LED Rules (Global Elektron Mode):
 *  - Hold EDIT: Live Mute Matrix (all unmuted = HI, all muted = OFF).
 *  - Normal: Unmuted selected = HI; Muted selected = 2 Hz heartbeat DIM<->OFF (never HI!);
 *    Unmuted others = NORMAL (populated) / DIM (empty), briefly pulsing HI on fire; Muted others = OFF. */
SMALL uint32_t ui_seq_global_leds_hi(void)
{
    const SeqPat *pat = seq_live_pat(ui_seq_pat());
    uint32_t m = 0u;
    int i, sel = (int)(st.active_trk & 7u);
    if (st.chromatic) m |= 1u << BK_KEY[10];     /* CHRM: the lights as always, and BK11 */
    else if (h1_ui_edit_held()) {
        for (i = 0; i < SQ_NTRK; i++)
            if (!seq_trk_silent(pat, i)) m |= 1u << BK_KEY[i];
        return m;
    }
    if (!seq_trk_silent(pat, sel)) m |= 1u << BK_KEY[sel];
    for (i = 0; i < SQ_NTRK; i++)
        if (!seq_trk_silent(pat, i) && act_ttl[i] > 6u) m |= 1u << BK_KEY[i];
    return m;
}

SMALL uint32_t ui_seq_global_leds(void)
{
    const SeqPat *pat;
    uint32_t m = 0u;
    int i;
    pat = seq_live_pat(ui_seq_pat());
    if (h1_ui_edit_held() && !st.chromatic) {
        for (i = 0; i < SQ_NTRK; i++)
            if (!seq_trk_silent(pat, i)) m |= 1u << BK_KEY[i];
        return m;
    }
    for (i = 0; i < SQ_NTRK; i++)
        if (!seq_trk_silent(pat, i) && (i == (int)(st.active_trk & 7u) || trk_has_notes(pat, i)))
            m |= 1u << BK_KEY[i];
    return m;
}

/* The picked track's steps on the white keys, dim, on the pages where those keys do something else (Nick: "no step lights
 * anywhere"): HOME and the sound pages, SEL, and the four of FX */
static uint32_t steps_dim(void)
{
    const SeqPat *pat = seq_live_pat(ui_seq_pat());
    uint32_t m = 0u;
    int i;
    for (i = 0; i < 16; i++) {
        const SeqStep *stp = seq_step_get(pat, (uint8_t)(st.active_trk & 7u), (uint8_t)(uisq.page * 16u + (uint8_t)i));
        if (stp && (stp->flags & SQF_NOTE)) m |= 1u << SQ_WKEY[i];
    }
    return m;
}

SMALL uint32_t ui_seq_global_leds_mid(void)
{
    const SeqPat *pat;
    uint32_t m = 0u;
    int i, sel = (int)(st.active_trk & 7u);
    if (uisq.mode == UISQ_NONE || away || uisq.mode == UISQ_TRACKS || uisq.mode == UISQ_SIDE || uisq.mode == UISQ_MASTER) m = steps_dim();
    if (h1_ui_edit_held() && !st.chromatic) return m;
    pat = seq_live_pat(ui_seq_pat());
    for (i = 0; i < SQ_NTRK; i++)
        if (!seq_trk_silent(pat, i)) m |= 1u << BK_KEY[i];
    /* Muted SELECTED track: slow 2 Hz heartbeat DIM<->OFF so selection + mute are both unmistakable! */
    if (seq_trk_silent(pat, sel) && ((seq_now_ms / 250u) & 1u) != 0u)
        m |= 1u << BK_KEY[sel];
    return m;
}

SMALL uint32_t ui_seq_global_leds_ulow(void)
{
    return (1u << BK_KEY[8]) | (1u << BK_KEY[9]) | (st.chromatic ? 0u : 1u << BK_KEY[10]);
}

/* ---- 4-Tier Additive Hardware LED Ladder (M1.3 + M2.1 Mute Matrix) -------------------- */
/* the pages whose black keys pick the track, and are lit as on HOME */
static int bk_page(void)
{
    return uisq.mode == UISQ_CHAIN || uisq.mode == UISQ_SONG || uisq.mode == UISQ_MASTER || uisq.mode == UISQ_TRACKS ||
           uisq.mode == UISQ_TB3PO || uisq.mode == UISQ_TRIG || uisq.mode == UISQ_SIDE;
}
SMALL static uint32_t page_leds_hi(void)
{
    uint32_t m = 0u;
    int i;
    if (uisq.mode == UISQ_NONE) return 0u;
    if (away)
        return ui_seq_playhead_led();
    if (uisq.mode == UISQ_SIDE)
        return seq_chain_live()->sc[0] > 0u ? 1u << SQ_WKEY[0] : 0u;
    if (uisq.mode == UISQ_MASTER)
        return seq_chain_live()->rumble > 0u ? (1u << SQ_WKEY[0]) : 0u;
    if (uisq.mode == UISQ_POOL) {
        uint8_t pg = (uint8_t)(pool_cur >> 3);
        uint32_t pm = (1u << SQ_WKEY[pool_cur & 7u]) | (1u << BK_KEY[8]);
        if (pg < 8u) pm |= 1u << SQ_WKEY[8u + ((pool_cur >> 4) & 3u)];
        else if (pg == 8u) pm |= 1u << BK_KEY[9];
        else pm |= 1u << BK_KEY[10];
        for (i = 0; i < 4; i++)
            if (pool_aud_held >> i & 1u) pm |= 1u << SQ_WKEY[12 + i];
        return pm;
    }
    if (uisq.mode == UISQ_TRACKS) {
        return m;
    }
    if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG || uisq.mode == UISQ_TB3PO) {
        const SeqPat *pat = seq_live_pat(uisq.pat);
        m |= ui_seq_playhead_led();
        if (uisq.mode == UISQ_GRID) {
            if (chromatic || uisq.rec_mode == 2u) {
                if (chromatic) m |= 1u << BK_KEY[10];
                for (i = 0; i < SQ_NHELD; i++)
                    if (sq_held[i].key && sq_held[i].key <= H1_NKEYS) m |= 1u << (sq_held[i].key - 1);
            }
            if (!chromatic && (edit_down || h1_ui_edit_held())) {
                for (i = 0; i < SQ_NTRK; i++)
                    if (!seq_trk_silent(pat, i)) m |= 1u << BK_KEY[i];
            } else {
                if (!seq_trk_silent(pat, (int)(uisq.trk & 7u)))
                    m |= 1u << BK_KEY[uisq.trk & 7u];
                for (i = 0; i < SQ_NTRK; i++)
                    if (!seq_trk_silent(pat, i) && act_ttl[i] > 6u) m |= 1u << BK_KEY[i];
            }
        }
    }
    return m;
}

/* Tier 2 (NORMAL / Calm Mid): Active step trigs + unmuted populated tracks on BK1..BK8 */
SMALL uint32_t ui_seq_key_leds_hi(void) { return page_leds_hi() | (bk_page() && !away ? ui_seq_global_leds_hi() : 0u); }
SMALL static uint32_t page_leds(void)
{
    const SeqPat *pat = seq_live_pat(uisq.pat);
    uint32_t m = 0u;
    int i;
    if (uisq.mode == UISQ_TRACKS) return 0u;     /* (the notes that sound: h1_key_leds) */
    if (uisq.mode == UISQ_CHAIN) return 1u << SQ_WKEY[uisq.pat & 3u] | (pat_waits(1) >= 0 ? 1u << SQ_WKEY[pat_waits(1)] : 0u);
    if (uisq.mode == UISQ_SONG)  return 1u << SQ_WKEY[song_slot < SQ_NSLOTS ? song_slot : 0];
    if (uisq.mode == UISQ_SIDE) return 1u << SQ_WKEY[0] | 1u << SQ_WKEY[1];     /* the page's switches, over the dim steps */
    if (uisq.mode == UISQ_MASTER) return 1u << SQ_WKEY[0];
    if (uisq.mode == UISQ_POOL) {
        uint8_t pg = (uint8_t)(pool_cur >> 3);
        uint32_t pm = (1u << SQ_WKEY[pool_cur & 7u]) | (1u << BK_KEY[8]);
        if (pg < 8u) pm |= 1u << SQ_WKEY[8u + ((pool_cur >> 4) & 3u)];
        else if (pg == 8u) pm |= 1u << BK_KEY[9];
        else pm |= 1u << BK_KEY[10];
        return pm;
    }
    for (i = 0; i < 16; i++) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)(uisq.page * 16u + (uint8_t)i));
        if (stp && (stp->flags & SQF_NOTE))
            m |= 1u << SQ_WKEY[i];
    }
    if (uisq.mode == UISQ_GRID) {
        for (i = 0; i < SQ_NTRK; i++)
            if (!seq_trk_silent(pat, i) && (i == (int)uisq.trk || trk_has_notes(pat, i)))
                m |= 1u << BK_KEY[i];
    }
    /* Additive playhead: also ensure playhead bit is present without XOR-blanking active step */
    if (uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page)
        m |= 1u << SQ_WKEY[uisq.play_step & 15u];
    return m;
}

/* Tier 3 (MID / Dim): Beat guides (1/5/9/13), lock-only steps, unmuted empty BK1..BK8 tracks */
SMALL uint32_t ui_seq_key_leds(void) { return page_leds() | (bk_page() ? ui_seq_global_leds() : 0u); }
SMALL static uint32_t page_leds_mid(void)
{
    const SeqPat *pat;
    uint32_t m = 0u;
    int i;
    if (!ui_seq_active()) return 0u;
    pat = seq_live_pat(uisq.pat);
    if (uisq.mode == UISQ_TRACKS) return 0u;
    if (uisq.mode == UISQ_CHAIN) {
        for (i = 0; i < SQ_NPAT; i++) m |= 1u << SQ_WKEY[i];
        return m & ~ui_seq_key_leds();
    }
    if (uisq.mode == UISQ_POOL) {
        /* Unmistakable LED contrast: W1..W8 + W9..W12 + BK10/BK11 (USER 1/2) solid DIM (active in HI); W13..W16 DARK at rest! */
        for (i = 0; i < 12; i++) m |= 1u << SQ_WKEY[i];
        m |= (1u << BK_KEY[9]) | (1u << BK_KEY[10]);
        return m & ~(ui_seq_key_leds() | ui_seq_key_leds_hi());
    }
    if (uisq.mode != UISQ_GRID) return 0u;

    if (opt[OPT_LEDS] != LEDS_NOBEAT)
        for (i = 0; i < 16; i += 4) m |= 1u << SQ_WKEY[i];
    for (i = 0; i < 16; i++) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)(uisq.page * 16u + (uint8_t)i));
        if (stp && (stp->flags & SQF_LOCK)) m |= 1u << SQ_WKEY[i];
    }
    for (i = 0; i < SQ_NTRK; i++)
        if (!seq_trk_silent(pat, i)) m |= 1u << BK_KEY[i];
    if ((chromatic || (!edit_down && !h1_ui_edit_held())) && seq_trk_silent(pat, (int)(uisq.trk & 7u)) && ((seq_now_ms / 250u) & 1u) != 0u)
        m |= 1u << BK_KEY[uisq.trk & 7u];
    return m & ~(ui_seq_key_leds() | ui_seq_key_leds_hi());
}

SMALL uint32_t ui_seq_key_leds_mid(void)
{
    return page_leds_mid() | (bk_page() && !away ? ui_seq_global_leds_mid() & ~(ui_seq_key_leds() | ui_seq_key_leds_hi()) : 0u);
}

/* Tier 4 (ULOW / Ultra-Dim): Utility black keys BK9, BK10, BK11 (or W13..W16 audition keys on POOL!) */
SMALL uint32_t ui_seq_key_leds_ulow(void)
{
    if (!ui_seq_active()) return 0u;
    if (uisq.mode == UISQ_POOL)
        return 0u; /* W13..W16 DARK at rest so W9..W12 category keys vs W13..W16 audition keys are 100% distinct! */
    if (uisq.mode != UISQ_GRID) return 0u;
    return (1u << BK_KEY[8]) | (1u << BK_KEY[9]) | (chromatic ? 0u : 1u << BK_KEY[10]);
}
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute pop
#endif
