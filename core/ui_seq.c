/* BOB-OS V08 — Elektron Digitakt + Syntakt Sequencer UI & Keybed Matrix (core/ui_seq.c).
 * Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *
 * V08 Digitakt Ergonomics (Q1, Q2, M1.3):
 *  - BK1..BK8 = Digitakt [TRK 1..8] select / audition (1st tap select; 2nd tap or stopped/LIVE REC audition),
 *    Hold EDIT + BK1..BK8 = instant 1-handed Track Mute/Unmute,
 *    Hold REC  + BK1..BK8 = instant Track Clear / toggle-Restore via undo.
 *  - BK9 = SOUND POOL / LOCK (M2 hook; clears step Sound Lock w/ Hold EDIT + Step + BK9).
 *  - BK10 = RETRIG rolls (M2 hook).
 *  - BK11 = 27-Key CHROMATIC keyboard toggle (F3..G5 + OCT-/+ + ARP|KEYS scale snap).
 *  - W1..W16 = Steps 1..16 (tap toggle, hold inline P-lock inspector, Hold EDIT+W = lock-only trig).
 *  - 4-Tier Additive LED Ladder: hi = additive playhead + selected BK track + CHROMATIC BK11;
 *    mid/normal = active steps + populated tracks; dim = beat guides + empty unmuted tracks;
 *    ulow = utility black keys BK9..BK11 (muted tracks DARK).
 *  - Zero legacy 12-lane BONK/TILT wall; bounded trk_swap_inst() across all 9 universal machines. */
#include "ui_seq.h"
#include "internal.h"
#include "gfx.h"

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
static void draw_strip4(const char *l0, const char *v0, const char *l1, const char *v1,
                        const char *l2, const char *v2, const char *l3, const char *v3)
{
    const char *lbl[4] = {l0, l1, l2, l3};
    const char *val[4] = {v0, v1, v2, v3};
    int i;
    g_rect(4.0f, 188.0f, 232.0f, 1.0f, 0.30f);
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        draw_fit(cx, 193.5f, lbl[i], 10.0f, 54.0f, 0.65f, 1);
        draw_fit(cx, 215.0f, val[i], 14.0f, 52.0f, 1.0f, 1);
    }
}
static void draw_tab_msg(const char *msg)
{
    g_rect(4.0f, 42.0f, 232.0f, 1.0f, 0.26f);
    draw_fit(120.0f, 27.5f, msg, 10.5f, 224.0f, 1.0f, 1);
}

/* ---- sequencer UI state --------------------------------------------------------------- */
static UiSeqView uisq;
static uint32_t seq_now_ms;
static uint8_t  away, edit_down, fill_down, armed, picked, chromatic;
static uint32_t edit_down_ms;
static uint8_t  side_from_home, tracks_from_home, songs_from_home;
static uint8_t  sq_punch_held, page_down, sq_last_note = 60;
static uint8_t  bk_last_trk = 0xFFu;
static uint32_t bk_last_ms;
#define BK_PREVIEW_MS 450u
#define STEP_TAP_MS   550u
static uint8_t  rec_down, rec_clr_valid, rec_clr_pat, rec_clr_trk;
static uint32_t rec_clr_gen;
static uint8_t  chain_cur;
static int8_t   chain_add_key = -1, trk_hold = -1, song_hold = -1;
static uint8_t  chain_add_done, trk_hold_used, song_hold_done;
static uint32_t chain_add_ms, trk_hold_ms, song_hold_ms;
static f32      chain_add_frac, song_hold_frac;
static uint8_t  song_slot, song_full, song_want, song_ask, song_save_prog;
static int8_t   song_load_arm = -1;
static uint32_t song_save_ms;
static uint8_t  ctl_no_accel;
static uint16_t held_keys, held_fresh, held_used;
static uint8_t  hold_page, hold_trk, hold_pat;
static uint32_t held_ms[16];
static uint8_t  act_seen[SQ_NTRK], act_ttl[SQ_NTRK];
#define ACT_FRAMES 12u
static uint8_t  orig_val[4];
static uint8_t  fx_sync_pat = 0xFFu, fx_base_valid, fx_save_undo, fx_save_had;
static uint8_t  fx_base[4], fx_song[4];

#define SQ_NHELD 8
typedef struct SqHeld {
    uint8_t key, part, trk, note, step, fresh;
    uint32_t tick;
} SqHeld;
static SqHeld sq_held[SQ_NHELD];

static int seq_accel(int enc, int d) { return ctl_no_accel ? d : h1_ui_accel(enc, d); }
static int held_here(void) { return held_keys != 0u && hold_pat == uisq.pat && hold_trk == uisq.trk && hold_page == uisq.page; }

/* ---- Compatibility & Telemetry Exports ------------------------------------------------ */
SMALL const char *ui_seq_lane_name(int inst, int algo, int lane) { (void)lane; return h1_algo_name(inst, algo); }
SMALL const char *ui_seq_lane_full(int lane) { (void)lane; return "TRK"; }
SMALL uint8_t ui_seq_lane(void) { return 0u; }
SMALL uint8_t ui_seq_trk(void) { return uisq.trk; }
SMALL void ui_seq_set_trk(uint8_t trk) { uisq.trk = trk < SQ_NTRK ? trk : 0u; st.active_trk = uisq.trk; }
SMALL uint8_t ui_seq_mode(void) { return uisq.mode; }
SMALL int ui_seq_active(void) { return uisq.mode != UISQ_NONE && !away; }
SMALL int ui_seq_away(void) { return uisq.mode != UISQ_NONE && away; }
SMALL int ui_seq_chromatic(void) { return chromatic != 0u; }
SMALL void ui_seq_set_chromatic(int on) { chromatic = on ? 1u : 0u; st.chromatic = chromatic; }
SMALL int ui_seq_rec(void) { return uisq.rec_mode == 2 ? (armed ? 3 : 2) : (int)uisq.rec_mode; }
SMALL int ui_seq_punching(void) { return sq_punch_held; }
SMALL int ui_seq_songs_from_home(void) { return uisq.mode == UISQ_SONG && songs_from_home; }
SMALL int ui_seq_saving(void) { return song_save_prog != 0u; }
SMALL uint8_t ui_seq_orig(int k) { return k >= 0 && k < 4 ? orig_val[k] : 0u; }
SMALL uint8_t ui_seq_act(int trk) { return trk >= 0 && trk < SQ_NTRK ? act_ttl[trk] : 0u; }
SMALL uint8_t ui_seq_pat(void) { return seq_playing() ? seq_cur_pat() : uisq.pat; }
SMALL void ui_seq_edit_used(void) { if (edit_down) edit_down = 2; }
SMALL void ui_seq_cancel_side_home(void) { side_from_home = 0; }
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

SMALL int ui_seq_note_held(int part, int trk, int note)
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
    if (!quiet && seq_playing()) return;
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
    const SeqTrack *tr = &seq_live_pat(pat_idx)->trk[uisq.trk];
    int part = PART(tr->inst, tr->algo & 7u), h, slot = -1;
    for (h = 0; h < SQ_NHELD; h++) {
        if (sq_held[h].key == key + 1) { slot = h; break; }
        if (!sq_held[h].key && slot < 0) slot = h;
    }
    if (slot < 0) slot = 0;
    sq_held[slot].key = (uint8_t)(key + 1);
    sq_held[slot].part = (uint8_t)part;
    sq_held[slot].trk = uisq.trk;
    sq_held[slot].note = (uint8_t)note;
    sq_held[slot].step = 0xFFu;
    sq_held[slot].fresh = 0;
    sq_held[slot].tick = seq_master_tick();
    eng_view_pat(pat_idx);
    eng_post_sq(1, part, uisq.trk, note, vel);
    return slot;
}

static void live_release(int h)
{
    if (!sq_held[h].key) return;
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
        if (stp && sq_held[h].part == PART(ep->trk[sq_held[h].trk].inst, ep->trk[sq_held[h].trk].algo & 7u)) {
            stp->len = (uint8_t)qlen;
            seq_commit_pat(p);
        }
    }
    sq_held[h].key = 0;
    sq_held[h].step = 0xFFu;
}

static uint8_t live_write(uint8_t pat_idx, int note, int vel, uint8_t *fresh)
{
    SeqPat *ep = seq_edit_pat(pat_idx);
    const SeqTrack *tr = &ep->trk[uisq.trk];
    uint32_t st_ticks = seq_speed_ticks(tr->speed);
    uint32_t len = tr->len ? tr->len : 16u;
    uint32_t tpos = seq_pat_tick() % (len * st_ticks);
    uint8_t step = (uint8_t)((tpos + st_ticks / 2u) / st_ticks % len);
    int32_t micro = (int32_t)(tpos - (uint32_t)step * st_ticks);
    SeqStep *stp;
    int i, at = 0;
    if (micro > (int32_t)(st_ticks / 2u)) micro -= (int32_t)(len * st_ticks);
    micro = iclamp(micro, -23, 23);
    stp = seq_step_get_mut(ep, uisq.trk, step);
    if (!stp) return 0xFFu;
    if (fresh) *fresh = !(stp->flags & SQF_NOTE);
    stp->flags |= SQF_NOTE;
    for (i = 0; i < SQ_NPOLY; i++) {
        if (stp->notes[i] == (uint8_t)(note + 1)) { at = i; break; }
        if (!stp->notes[i]) { at = i; break; }
    }
    stp->notes[at] = (uint8_t)(note + 1);
    stp->vel = (uint8_t)iclamp(vel, 1, 127);
    stp->micro = (int8_t)micro;
    if (!stp->len) stp->len = 4;
    seq_skip_set(uisq.trk, step, 1u << at, st_ticks);
    seq_commit_pat(pat_idx);
    return step;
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
            stp->notes[0] = (uint8_t)((pat->trk[uisq.trk].drum_bus ? 60u : (uint8_t)sq_last_note) + 1u);
            stp->vel = 127;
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
    int ni = ((cur + d) % NINST + NINST) % NINST;
    if (ni == cur) return 0;
    seq_undo_push(uisq.pat);
    seq_track_set_inst(ep, t, (uint8_t)ni, 0);
    seq_record_trk_ov(ep, t);
    return 1;
}

static void load_euc_preview(void)
{
    const SeqEuc *e = seq_euclid_state(uisq.pat, uisq.trk, 0);
    uisq.euc_pulses = (e && e->pulses) ? e->pulses : 4;
    uisq.euc_steps  = (e && e->steps)  ? e->steps  : 16;
    uisq.euc_rot    = e ? e->rot : 0;
    uisq.euc_prob   = e ? e->prob : 100;
    uisq.euc_confirm = 0;
}

/* ---- Screen Drawing (GRID / TRACKS / EUCLID / TRIG / CHAIN / SIDE / SONG) ------------ */
static void draw_header(const UiSeqView *v, const char *title, const char *ctx)
{
    g_text(6.0f, 5.0f, title, 14.5f, 2.0f, 1.0f, 0);
    if (fill_down) {
        g_rect(188.0f, 5.0f, 46.0f, 15.0f, 1.0f);
        g_mode(G_PAINT);
        g_text(211.0f, 8.0f, "FILL", 9.0f, 1.4f, 0.0f, 1);
        g_mode(G_MAX);
    } else if (chromatic && v->mode == UISQ_GRID) {
        g_rect(182.0f, 5.0f, 54.0f, 15.0f, 1.0f);
        g_mode(G_PAINT);
        g_text(209.0f, 8.0f, "CHRM", 9.0f, 1.4f, 0.0f, 1);
        g_mode(G_MAX);
    } else if (ctx && ctx[0]) {
        draw_fit(234.0f, 8.0f, ctx, 11.0f, 118.0f, 0.85f, 2);
    }
    if (!fill_down && v->mode == UISQ_GRID && v->rec_mode == 2)
        g_disc(122.0f, 12.0f, 3.6f, 1.0f);
}

static void draw_grid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const InstDef *def = insts[tr->inst < NINST ? tr->inst : 0];
    char title[24], sub[28], s0[10], s1[10], s2[10], s3[10], *p;
    int i;

    p = u_puts(title, "T"); p = u_puti(p, (int)v->trk + 1); p = u_puts(p, " ");
    u_puts(p, def->name);
    if (tr->mute) u_puts(sub, "MUTED");
    else u_puts(sub, h1_algo_name(tr->inst, tr->algo));
    draw_header(v, title, sub);

    /* Zone 2 */
    if (v->hold_step != 0xFFu) {
        char nm[24];
        p = u_puts(nm, "S"); if (v->hold_step + 1u < 10u) *p++ = '0';
        p = u_puti(p, (int)v->hold_step + 1); u_puts(p, " LOCKS");
        draw_tab_msg(nm);
    } else if (!away && (edit_down == 1 || edit_down == 2) && v->rec_mode != 2 &&
               (edit_down == 2 || (uint32_t)(seq_now_ms - edit_down_ms) >= 220u)) {
        draw_tab_msg("LENGTH + SPEED");
    } else if (v->rec_mode == 2 && armed) {
        draw_tab_msg(opt[OPT_RECSTART] ? "PRESS PLAY TO REC" : "1ST NOTE STARTS REC");
    } else {
        static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PAT"};
        ui_draw_pills(27.0f, SEQ_TABS, 3, 0);
    }

    /* 16 Step Pads (W1..W16) */
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(v->page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, v->trk, s);
        f32 x = 3.5f + (f32)(i & 7) * 29.5f;
        f32 num_y = i < 8 ? 55.0f : 122.0f;
        f32 pad_y = i < 8 ? 67.0f : 134.0f;
        f32 lock_y = i < 8 ? 111.5f : 178.5f;
        f32 play_y = i < 8 ? 115.5f : 182.5f;
        int active = stp && (stp->flags & SQF_NOTE);
        int locked = stp && (stp->lock_idx != SQ_LOCK_NONE || (stp->flags & SQF_LOCK));
        int slide = stp && (stp->flags & SQF_SLIDE);
        int play = (v->play_step == s);
        char nb[8];

        u_puti(nb, (int)s + 1);
        g_text(x + 13.5f, num_y, nb, 8.0f, 1.2f, play ? 1.0f : 0.48f, 1);
        if (active) g_rect(x, pad_y, 27.0f, 41.0f, play ? 0.36f : 0.18f);
        draw_box(x, pad_y, 27.0f, 41.0f, play ? 2.2f : 1.0f, active ? 0.98f : (play ? 0.90f : 0.32f));
        if (active) {
            if (tr->drum_bus) {
                g_disc(x + 13.5f, pad_y + 20.5f, 5.5f, 1.0f);
            } else if (stp->notes[0]) {
                fmt_note(nb, (uint8_t)(stp->notes[0] - 1u));
                draw_fit(x + 13.5f, pad_y + 16.0f, nb, 9.5f, 24.0f, 1.0f, 1);
            }
        }
        if (active && stp->cond != SQC_ALWAYS) draw_diamond(x + 21.5f, pad_y + 5.0f, 2.3f, 0.98f);
        if (locked) g_disc(x + 8.0f, lock_y, 1.9f, 0.96f);
        if (slide)  g_line(x + 13.5f, lock_y, x + 21.0f, lock_y, 1.8f, 0.95f);
        if (play)   g_rect(x + 3.0f, play_y, 21.0f, 3.0f, 1.0f);
    }

    /* Bottom Strip: SRC K1..K4 (or Held-Step P-Locks, or Hold EDIT LEN/SPEED/SWING/PAT LEN) */
    if (!away && (edit_down == 1 || edit_down == 2) && v->hold_step == 0xFFu && v->rec_mode != 2 &&
        (edit_down == 2 || (uint32_t)(seq_now_ms - edit_down_ms) >= 220u)) {
        u_puti(s0, tr->len);
        u_puts(s1, SPD_NM[tr->speed < SQ_NSPEED ? tr->speed : SQ_SPD_1]);
        u_puts(u_puti(s2, pat->swing), "%");
        u_puti(s3, pat->mlen);
        draw_strip4("LEN", s0, "SPEED", s1, "SEQ SWG", s2, "PAT LEN", s3);
    } else {
        char num[4][10];
        for (i = 0; i < 4; i++) {
            uint8_t val = tr->strip.src[i], lk;
            if (v->hold_step != 0xFFu && seq_lock_get(pat, v->trk, v->hold_step, (uint8_t)i, &lk)) {
                val = lk;
                draw_box(5.0f + (f32)i * 59.0f, 190.0f, 54.0f, 44.0f, 1.6f, 1.0f);
            }
            if (tr->inst == MACH_DT_SMP && i == 0) {
                int semi = ((int)val * 48 + 50) / 100 - 24;
                char *q = num[i];
                if (semi > 0) *q++ = '+';
                u_puti(q, semi);
            } else if (tr->inst == MACH_DT_SMP && i == 2 && (dtsmp_sample_is_scw(tr->algo) || val >= 91u)) {
                u_puts(num[i], "LOOP");
            } else {
                u_puti(num[i], val);
            }
        }
        draw_strip4(def->knob[0], num[0], def->knob[1], num[1], def->knob[2], num[2], def->knob[3], num[3]);
    }
}

static void draw_tracks(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *sel = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char s0[10], s1[10], s2[10], s3[10];
    int t;
    draw_header(v, "TRACKS", h1_algo_name(sel->inst, sel->algo));
    g_rect(4.0f, 42.0f, 232.0f, 1.0f, 0.26f);
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        f32 x = 5.0f + (f32)(t & 3) * 58.0f;
        f32 y = t < 4 ? 50.0f : 118.0f;
        int picked_t = (t == (int)v->trk);
        char tn[4] = {'T', (char)('1' + t), 0, 0};
        if (picked_t) g_rect(x, y, 54.0f, 60.0f, 0.16f);
        draw_box(x, y, 54.0f, 60.0f, picked_t ? 2.0f : 1.0f, tr->mute ? 0.28f : (picked_t ? 1.0f : 0.45f));
        g_text(x + 4.0f, y + 4.0f, tn, 9.0f, 1.3f, tr->mute ? 0.4f : 0.95f, 0);
        if (tr->solo) g_text(x + 50.0f, y + 4.0f, "S", 9.0f, 1.4f, 1.0f, 2);
        else if (tr->mute) g_text(x + 50.0f, y + 4.0f, "M", 9.0f, 1.4f, 0.6f, 2);
        draw_fit(x + 27.0f, y + 22.0f, insts[tr->inst]->name, 10.0f, 48.0f, tr->mute ? 0.35f : 1.0f, 1);
        g_line(x + 5.0f, y + 48.0f, x + 49.0f, y + 48.0f, 2.0f, 0.25f);
        g_line(x + 5.0f, y + 48.0f, x + 5.0f + 44.0f * ((f32)tr->level * 0.01f), y + 48.0f, 3.6f, tr->mute ? 0.3f : 0.95f);
        if (act_ttl[t] > 0) g_disc(x + 27.0f, y + 8.0f, 2.8f, 1.0f);
    }
    u_puti(s0, sel->level);
    u_puti(s1, sel->pan);
    u_puti(s2, sel->rev_send);
    u_puti(s3, sel->del_send);
    draw_strip4("LEVEL", s0, "PAN", s1, "SPACE", s2, "ECHO", s3);
}

static void draw_euclid(const UiSeqView *v)
{
    uint64_t m = seq_euclid_mask(v->euc_pulses, v->euc_steps, v->euc_rot);
    char s0[8], s1[8], s2[8], s3[8];
    int i;
    draw_header(v, "EUCLID", v->euc_confirm ? "REC: OK" : "REC: APPLY");
    { static const char *const T[3] = {"GRID", "EUCLID", "PAT"}; ui_draw_pills(27.0f, T, 3, 1); }
    g_ring(120.0f, 116.0f, 48.0f, 1.4f, 0.35f);
    for (i = 0; i < (int)v->euc_steps && i < 32; i++) {
        f32 t = (f32)i / (f32)(v->euc_steps ? v->euc_steps : 1) - 0.25f;
        f32 px = 120.0f + 48.0f * cos_turns(t), py = 116.0f + 48.0f * sin_turns(t);
        int on = (int)((m >> i) & 1ull);
        g_disc(px, py, on ? 4.2f : 1.6f, on ? 1.0f : 0.42f);
    }
    u_puti(s0, v->euc_pulses); u_puti(s1, v->euc_steps);
    u_puti(s2, v->euc_rot);    u_puts(u_puti(s3, v->euc_prob), "%");
    draw_strip4("PULSES", s0, "STEPS", s1, "ROT", s2, "PROB", s3);
}

static void draw_trig(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqStep *stp = seq_step_get(pat, v->trk, v->step);
    char hdr[16], s0[10], s1[10], s2[10], s3[10], *p;
    static const char *const TT[2] = {"TRIG", "COND"};
    p = u_puts(hdr, "STEP "); if (v->step + 1u < 10u) *p++ = '0'; u_puti(p, (int)v->step + 1);
    draw_header(v, hdr, stp ? "ACTIVE" : "EMPTY");
    ui_draw_pills(27.0f, TT, 2, v->trig_page & 1);
    if (!v->trig_page) {
        if (stp && stp->notes[0]) fmt_note(s0, (uint8_t)(stp->notes[0] - 1u));
        else u_puts(s0, "--");
        u_puti(s1, stp ? stp->vel : 127);
        u_puti(s2, stp ? stp->len : 4);
        u_puti(s3, stp ? stp->micro : 0);
        draw_strip4("NOTE", s0, "VEL", s1, "LEN", s2, "UTIME", s3);
    } else {
        cond_name(s0, stp ? stp->cond : SQC_ALWAYS);
        u_puts(s1, (stp && (stp->flags & SQF_SLIDE)) ? "ON" : "OFF");
        u_puti(s2, stp ? stp->ratchet : 1);
        u_puts(s3, stp ? (stp->rat_rate == 2 ? "1/64" : stp->rat_rate == 1 ? "1/32" : "1/16") : "1/16");
        draw_strip4("COND", s0, "SLIDE", s1, "RETRIG", s2, "RATE", s3);
    }
}

static void draw_chain(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    char s0[8], s1[8], s2[8], s3[8];
    int i;
    draw_header(v, "PATTERNS", ch->chain_on ? "CHAIN" : "SINGLE");
    { static const char *const T[3] = {"GRID", "EUCLID", "PAT"}; ui_draw_pills(27.0f, T, 3, 2); }
    for (i = 0; i < SQ_NPAT; i++) {
        f32 x = 10.0f + (f32)i * 57.0f;
        char lb[2] = {(char)('A' + i), 0};
        int cur = (i == (int)v->pat);
        if (cur) g_rect(x, 62.0f, 50.0f, 48.0f, 0.20f);
        draw_box(x, 62.0f, 50.0f, 48.0f, cur ? 2.0f : 1.0f, cur ? 1.0f : 0.45f);
        g_text(x + 25.0f, 76.0f, lb, 20.0f, 2.5f, cur ? 1.0f : 0.72f, 1);
    }
    u_puti(s0, ch->chain_len ? (int)chain_cur + 1 : 0);
    s1[0] = (char)('A' + (v->pat & 3u)); s1[1] = 0;
    u_puts(u_puti(s2, ch->chain_len ? ch->chain_rep[chain_cur < ch->chain_len ? chain_cur : 0] : 1), "X");
    u_puts(s3, ch->chain_on ? "CHN" : "SNGL");
    draw_strip4("SLOT", s0, "PAT", s1, "REP", s2, "MODE", s3);
}

static void draw_side(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    static const char *const FX_T[2] = {"FX", "SIDECHAIN"};
    char s0[8], s1[8], s2[8], s3[8];
    f32 gr = clampf(1.0f - eng_sc_gr(), 0.0f, 1.0f);
    (void)v;
    draw_header(v, "SIDECHAIN", eng_sc_drum_fx() ? "W2:FX" : "W1:DRY");
    ui_draw_pills(27.0f, FX_T, 2, 1);
    g_text(16.0f, 74.0f, "GAIN REDUCTION", 10.0f, 1.35f, 0.72f, 0);
    draw_box(16.0f, 92.0f, 208.0f, 22.0f, 1.2f, 0.60f);
    if (gr > 0.01f) g_rect(18.0f, 94.0f, 204.0f * gr, 18.0f, 0.96f);
    g_text(16.0f, 134.0f, eng_sc_drum_fx() ? "W2: DRUMS TO FX (180HZ HPF)" : "W1: DRUMS DRY", 9.5f, 1.3f, 0.85f, 0);
    u_puti(s0, (int)ch->sc[0] - 40);
    u_puts(u_puti(s1, ch->sc[1]), ":1");
    u_puti(s2, (int)ch->sc[2] * 10);
    u_puts(u_puti(s3, ch->sc[3]), "%");
    draw_strip4("THRESH", s0, "RATIO", s1, "REL", s2, "MIX", s3);
}

static void draw_song(const UiSeqView *v)
{
    int i;
    (void)v;
    draw_header(v, "SONGS", seq_song_dirty() ? "MODIFIED" : "SAVED");
    g_rect(4.0f, 42.0f, 232.0f, 1.0f, 0.26f);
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
    switch (v->mode) {
    case UISQ_GRID:   draw_grid(v); break;
    case UISQ_TRACKS: draw_tracks(v); break;
    case UISQ_EUCLID: draw_euclid(v); break;
    case UISQ_TRIG:   draw_trig(v); break;
    case UISQ_CHAIN:  draw_chain(v); break;
    case UISQ_SIDE:   draw_side(v); break;
    case UISQ_SONG:   draw_song(v); break;
    default: break;
    }
}

SMALL void ui_seq_draw_active(void)
{
    int t;
    if (uisq.mode == UISQ_NONE || away) return;
    if (seq_playing()) {
        uint8_t cp = seq_cur_pat();
        const SeqTrack *tr = &seq_live_pat(cp)->trk[uisq.trk];
        uint32_t st_ticks = seq_speed_ticks(tr->speed);
        uint32_t len = tr->len ? tr->len : 16u;
        uisq.pat = cp;
        uisq.play_step = (uint8_t)((seq_pat_tick() / st_ticks) % len);
    } else {
        uisq.play_step = 0xFFu;
    }
    uisq.hold_step = 0xFFu;
    if (held_here()) {
        int i;
        for (i = 0; i < 16; i++)
            if (held_keys >> i & 1u) { uisq.hold_step = (uint8_t)(hold_page * 16u + (uint8_t)i); break; }
    }
    for (t = 0; t < SQ_NTRK; t++) {
        uint8_t f = eng_trk_fires(t);
        if (f != act_seen[t]) { act_seen[t] = f; act_ttl[t] = ACT_FRAMES; }
        else if (act_ttl[t]) act_ttl[t]--;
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
    uisq.play_step = 0xFFu;
    uisq.hold_step = 0xFFu;
    away = edit_down = fill_down = armed = picked = 0;
    chromatic = st.chromatic ? 1u : 0u;
    side_from_home = tracks_from_home = songs_from_home = 0;
    sq_punch_held = page_down = 0;
    held_keys = held_fresh = held_used = 0;
    rec_down = rec_clr_valid = 0;
    trk_hold = chain_add_key = song_hold = -1;
    song_want = song_ask = song_save_prog = 0;
    fx_sync_pat = 0xFFu;
    fx_base_valid = fx_save_undo = fx_save_had = 0;
    for (i = 0; i < SQ_NHELD; i++) sq_held[i].key = 0;
    for (i = 0; i < SQ_NTRK; i++) { act_seen[i] = eng_trk_fires(i); act_ttl[i] = 0; }
    load_euc_preview();
}

SMALL void ui_seq_enter_grid(void)
{
    uisq.mode = UISQ_GRID;
    away = 0;
    chromatic = 0;
    st.chromatic = 0;
    tracks_from_home = side_from_home = songs_from_home = 0;
    ui_seq_pat_fx_sync();
}

SMALL void ui_seq_toggle(void)
{
    if (uisq.mode == UISQ_NONE) {
        ui_seq_enter_grid();
    } else {
        int h;
        for (h = 0; h < SQ_NHELD; h++)
            if (sq_held[h].key) live_release(h);
        uisq.mode = UISQ_NONE;
        away = 0;
        chromatic = 0;
        st.chromatic = 0;
        edit_down = 0;
        held_keys = 0;
    }
}
SMALL void ui_seq_leave(void) { if (uisq.mode != UISQ_NONE) away = 1; }
SMALL void ui_seq_return(void) { if (uisq.mode != UISQ_NONE) ui_seq_enter_grid(); }
SMALL void ui_seq_open_chain(void)
{
    if (uisq.mode == UISQ_GRID) { uisq.mode = UISQ_EUCLID; load_euc_preview(); }
    else if (uisq.mode == UISQ_EUCLID) uisq.mode = UISQ_CHAIN;
    else uisq.mode = UISQ_GRID;
    away = 0;
}
SMALL void ui_seq_open_tracks(int from_home)
{
    if (uisq.mode == UISQ_TRACKS && !away) {
        if (tracks_from_home) { uisq.mode = UISQ_NONE; tracks_from_home = 0; }
        else uisq.mode = UISQ_GRID;
        return;
    }
    tracks_from_home = (uint8_t)(from_home && uisq.mode == UISQ_NONE);
    uisq.mode = UISQ_TRACKS;
    away = 0;
}
SMALL void ui_seq_open_side(int from_home)
{
    side_from_home = (uint8_t)from_home;
    uisq.mode = UISQ_SIDE;
    away = 0;
}
SMALL void ui_seq_open_songs(int from_home)
{
    songs_from_home = (uint8_t)(from_home && uisq.mode == UISQ_NONE);
    uisq.mode = UISQ_SONG;
    away = 0;
    song_look();
}
SMALL void ui_seq_step_track(int d)
{
    uisq.trk = (uint8_t)iclamp((int)uisq.trk + d, 0, SQ_NTRK - 1);
    st.active_trk = uisq.trk;
}

/* ---- Buttons inside Sequencer --------------------------------------------------------- */
SMALL int ui_seq_button(int btn, int down, uint32_t btn_held)
{
    if (!down && btn == H1_BTN_EDIT) {
        uint8_t ed = edit_down;
        edit_down = 0;                           /* P0-4: always clear edit_down even if UISQ_NONE */
        if (uisq.mode == UISQ_NONE || away) return 0;
        if (ed == 1 && (uint32_t)(seq_now_ms - edit_down_ms) < 220u) {
            if (uisq.mode == UISQ_GRID) { uisq.mode = UISQ_TRIG; uisq.trig_page = 0; }
            else if (uisq.mode == UISQ_TRIG && !uisq.trig_page) uisq.trig_page = 1;
            else if (uisq.mode == UISQ_TRIG) uisq.mode = UISQ_GRID;
        }
        return 1;
    }
    if (!down && btn == H1_BTN_ARP) {
        if (fill_down) { fill_down = 0; seq_set_fill(0); }
        if (page_down == H1_BTN_ARP + 1) { page_down = 0; return 2; }
        return 0;
    }
    if (!down && btn == H1_BTN_REC) {
        if (rec_down == 1 && uisq.mode == UISQ_EUCLID) {
            SeqPat *ep = seq_edit_pat(uisq.pat);
            seq_undo_push(uisq.pat);
            seq_euclid_apply(ep, uisq.pat, uisq.trk, 0, uisq.euc_pulses, uisq.euc_steps, uisq.euc_rot, uisq.euc_prob, sq_last_note);
            seq_commit_pat(uisq.pat);
            h1_toast("EUCLID APPLIED");
            uisq.mode = UISQ_GRID;
        } else if (rec_down == 1 && uisq.mode == UISQ_GRID) {
            if (uisq.rec_mode == 0) { uisq.rec_mode = 1; armed = 0; }
            else if (uisq.rec_mode == 1) { uisq.rec_mode = 2; armed = (uint8_t)!seq_playing(); }
            else { uisq.rec_mode = 0; armed = 0; }
        }
        rec_down = 0;
        return uisq.mode != UISQ_NONE && !away;
    }
    if (!down && btn == H1_BTN_SAVE) {
        if (uisq.mode == UISQ_SONG && song_save_prog) {
            song_save_prog = 0;
            h1_toast("HOLD SAVE 3S");
            return 1;
        }
        return 0;
    }
    if (!down && page_down == (uint8_t)(btn + 1)) {
        page_down = 0;
        return 2;
    }
    if (uisq.mode == UISQ_NONE) return 0;

    if (down && away) {
        if (btn == H1_BTN_FX || btn == H1_BTN_ENV || btn == H1_BTN_LFO || btn == H1_BTN_GLO || btn == H1_BTN_ARP) {
            page_down = (uint8_t)(btn + 1);
            return 1;
        }
        if (btn == H1_BTN_SEL) { away = 0; uisq.mode = UISQ_TRACKS; return 1; }
        if (btn == H1_BTN_SEQ) { ui_seq_enter_grid(); return 4; }
        return 0;
    }
    if (!down) return 0;

    if (btn == H1_BTN_PLAY) {
        if (armed && !seq_playing()) armed = 0;
        seq_play(!seq_playing());
        return 1;
    }
    if (btn == H1_BTN_EDIT) {
        edit_down = 1;
        edit_down_ms = seq_now_ms;
        return 1;
    }
    if (btn == H1_BTN_REC) {
        rec_down = 1;
        return 1;
    }
    if (btn == H1_BTN_SEL) {                     /* Pure TRACKS toggle */
        ui_seq_open_tracks(0);
        return 1;
    }
    if (btn == H1_BTN_ARP) {
        if (btn_held & (1u << H1_BTN_SEQ)) {
            uisq.mode = UISQ_EUCLID;
            load_euc_preview();
            return 1;
        }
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
        if (uisq.mode == UISQ_GRID && !chromatic) {
            const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
            int npg = iclamp(((int)tr->len + 15) >> 4, 1, 4);
            uisq.page = (uint8_t)iclamp((int)uisq.page + dir, 0, npg - 1);
            return 1;
        }
        if (uisq.mode == UISQ_GRID && chromatic) {
            st.octave = (int8_t)iclamp(st.octave + dir, -2, 2);
            return 1;
        }
        return 0;
    }
    if (btn == H1_BTN_SAVE) {
        if (uisq.mode == UISQ_SONG) {
            song_save_ms = seq_now_ms;
            song_save_prog = 1;
            return 1;
        }
        ui_seq_open_songs(0);
        return 1;
    }
    return 0;
}

/* ---- Live Chromatic Key Handling inside SEQ GRID -------------------------------------- */
SMALL int ui_seq_live(int key, int down, int note, int vel, uint32_t btn_held)
{
    int h;
    for (h = 0; h < SQ_NHELD; h++) {
        if (sq_held[h].key == key + 1) {
            if (!down) live_release(h);
            return 1;
        }
    }
    if (!down || away || uisq.mode != UISQ_GRID) return 0;
    if (btn_held & (1u << H1_BTN_FX | 1u << H1_BTN_EDIT | 1u << H1_BTN_SEQ | 1u << H1_BTN_REC))
        return 0;
    if (!chromatic) return 0;                    /* Step-Grid mode handled in ui_seq_key() */

    /* 27-Key CHROMATIC mode active: play & optionally LIVE REC onto active track! */
    if (armed && !opt[OPT_RECSTART]) {
        armed = 0;
        seq_play(1);
    }
    sq_last_note = (uint8_t)note;
    {
        uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
        h = hand_note(key, p, note, vel);
        if (h >= 0 && uisq.rec_mode == 2 && seq_playing())
            sq_held[h].step = live_write(p, note, vel, &sq_held[h].fresh);
    }
    return 1;
}

/* ---- Keybed Handler: BK1..BK8 [TRK 1..8], BK11 CHROMATIC, W1..W16 Steps --------------- */
SMALL int ui_seq_key(int key, int down, uint32_t btn_held, uint32_t ms)
{
    int wi = white_idx(key);
    int bi = black_idx(key);

    /* Hold FX + W1..W4: Master Punch-In FX on ANY screen */
    if (wi >= 0 && wi < 4 && ((btn_held & (1u << H1_BTN_FX)) || (!down && (sq_punch_held >> wi & 1u)))) {
        if (down && page_down == H1_BTN_FX + 1) page_down = 0;
        if (down) sq_punch_held |= (uint8_t)(1u << wi);
        else      sq_punch_held &= (uint8_t)~(1u << wi);
        eng_punch_set(sq_punch_held);
        return 1;
    }
    if (uisq.mode == UISQ_NONE || away) return 0;

    /* Hold EDIT + BK11: toggles CHROMATIC mode OFF/ON from anywhere in SEQ */
    if (down && bi == 10 && (btn_held & (1u << H1_BTN_EDIT))) {
        edit_down = 3;
        chromatic ^= 1u;
        st.chromatic = chromatic;
        h1_toast(chromatic ? "CHROMATIC ON" : "STEP GRID");
        return 1;
    }

    /* BK1..BK11 on SEQ GRID (when CHROMATIC == 0) */
    if (bi >= 0 && uisq.mode == UISQ_GRID && !chromatic) {
        if (!down) return 1;
        /* BK1..BK8 = Digitakt [TRK 1..8] Row! */
        if (bi < SQ_NTRK) {
            /* Hold EDIT + BK1..BK8: Instant 1-handed Track Mute/Unmute */
            if (btn_held & (1u << H1_BTN_EDIT)) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                char mb[20], *mp;
                edit_down = 3;
                seq_undo_push(uisq.pat);
                ep->trk[bi].mute ^= 1u;
                seq_commit_pat(uisq.pat);
                mp = u_puts(mb, "T"); mp = u_puti(mp, bi + 1);
                u_puts(mp, ep->trk[bi].mute ? " MUTED" : " ON");
                h1_toast(mb);
                return 1;
            }
            /* Hold REC + BK1..BK8: Clear track trigs (re-tap while holding REC restores!) */
            if (btn_held & (1u << H1_BTN_REC)) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                char cb[20], *cp;
                rec_down = 4;
                uisq.trk = (uint8_t)bi;
                st.active_trk = (uint8_t)bi;
                if (rec_clr_valid && rec_clr_pat == uisq.pat && rec_clr_trk == (uint8_t)bi &&
                    rec_clr_gen == seq_edit_gen() &&
                    seq_undo_pat() == (int)uisq.pat && seq_undo_pop(uisq.pat)) {
                    rec_clr_valid = 0;
                    cp = u_puts(cb, "T"); cp = u_puti(cp, bi + 1); u_puts(cp, " RESTORED");
                    h1_toast(cb);
                } else {
                    seq_undo_push(uisq.pat);
                    clear_track_notes(ep, (uint8_t)bi);
                    seq_commit_pat(uisq.pat);
                    rec_clr_valid = 1; rec_clr_pat = uisq.pat; rec_clr_trk = (uint8_t)bi;
                    rec_clr_gen = seq_edit_gen();
                    cp = u_puts(cb, "T"); cp = u_puti(cp, bi + 1); u_puts(cp, " CLEARED");
                    h1_toast(cb);
                }
                return 1;
            }
            /* Normal tap on BK1..BK8: 1st tap selects T1..T8; 2nd tap (<=450 ms) or stopped/LIVE REC auditions! */
            {
                int preview = !seq_playing() || uisq.rec_mode == 2 ||
                              ((uint8_t)bi == bk_last_trk && (ms - bk_last_ms) <= BK_PREVIEW_MS);
                uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
                uisq.trk = (uint8_t)bi;
                st.active_trk = (uint8_t)bi;
                bk_last_trk = (uint8_t)bi;
                bk_last_ms = ms;
                if (preview) {
                    int h = hand_note(key, p, 60, 127);
                    if (h >= 0 && uisq.rec_mode == 2 && seq_playing())
                        sq_held[h].step = live_write(p, 60, 127, &sq_held[h].fresh);
                }
            }
            return 1;
        }
        /* BK9 = SOUND POOL / LOCK */
        if (bi == 8) {
            if (held_here() && (btn_held & (1u << H1_BTN_EDIT))) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                seq_lock_del(ep, uisq.trk, uisq.step, SQLP_SOUND);
                seq_commit_pat(uisq.pat);
                h1_toast("SOUND LOCK CLR");
            } else {
                h1_toast("SOUND POOL");
            }
            return 1;
        }
        /* BK10 = RETRIG */
        if (bi == 9) {
            h1_toast("RETRIG ROLL");
            return 1;
        }
        /* BK11 = 27-Key CHROMATIC Toggle */
        if (bi == 10) {
            chromatic = 1u;
            st.chromatic = 1u;
            h1_toast("CHROMATIC ON");
            return 1;
        }
        return 1;
    }

    /* Key-up releases */
    if (!down && wi >= 0 && (held_keys >> wi & 1u)) {
        uint16_t bit = (uint16_t)(1u << wi);
        if (held_here() && !((held_fresh | held_used) & bit) && (ms - held_ms[wi]) < STEP_TAP_MS)
            step_toggle((uint8_t)(hold_page * 16u + (uint8_t)wi));
        held_keys &= (uint16_t)~bit;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_TRACKS && trk_hold == wi) {
        if (!trk_hold_used && wi < SQ_NTRK && (seq_now_ms - trk_hold_ms) < 400u) {
            SeqPat *ep = seq_edit_pat(uisq.pat);
            seq_undo_push(uisq.pat);
            ep->trk[wi].mute ^= 1u;
            seq_commit_pat(uisq.pat);
        }
        trk_hold = -1; trk_hold_used = 0;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_SONG && song_hold == wi) {
        song_hold = -1; song_hold_done = 0; song_hold_frac = 0.0f;
        return 1;
    }
    if (!down || wi < 0) return 1;

    /* TRACKS screen keys: W1..W8 select/mute/hold+swap; W9..W16 solo */
    if (uisq.mode == UISQ_TRACKS) {
        if (wi >= SQ_NTRK && wi < 16) {
            SeqPat *ep = seq_edit_pat(uisq.pat);
            seq_undo_push(uisq.pat);
            ep->trk[wi - SQ_NTRK].solo ^= 1u;
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (wi < SQ_NTRK) {
            if (btn_held & (1u << H1_BTN_REC)) {
                SeqPat *ep = seq_edit_pat(uisq.pat);
                rec_down = 4;
                seq_undo_push(uisq.pat);
                clear_track_notes(ep, (uint8_t)wi);
                seq_commit_pat(uisq.pat);
                h1_toast("TRK CLEARED");
                return 1;
            }
            if (uisq.trk == (uint8_t)wi) {
                trk_hold = (int8_t)wi; trk_hold_used = 0; trk_hold_ms = seq_now_ms;
            } else {
                uisq.trk = (uint8_t)wi; st.active_trk = (uint8_t)wi;
                trk_hold = (int8_t)wi; trk_hold_used = 1; trk_hold_ms = seq_now_ms;
            }
            return 1;
        }
    }

    if (uisq.mode == UISQ_CHAIN && wi < SQ_NPAT) {
        SeqChain *ch = seq_chain_work();
        uisq.pat = (uint8_t)wi;
        if (!ch->chain_on) {
            ch->start_pat = (uint8_t)wi;
            if (seq_playing()) seq_queue((uint8_t)wi);
        }
        seq_chain_commit();
        return 1;
    }
    if (uisq.mode == UISQ_SIDE && (wi == 0 || wi == 1)) {
        eng_sc_drum_fx_set(wi == 1);
        h1_toast(wi == 1 ? "DRUMS TO FX" : "DRUMS DRY");
        return 1;
    }
    if (uisq.mode == UISQ_SONG && wi < (int)SQ_NSLOTS && !song_want) {
        if ((uint8_t)wi != song_slot) song_load_arm = -1;
        song_slot = (uint8_t)wi;
        song_hold = (int8_t)wi;
        song_hold_ms = ms;
        song_hold_done = 0;
        return 1;
    }

    /* SEQ GRID / TRIG white step keys W1..W16 */
    if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG) {
        uint8_t s = (uint8_t)(uisq.page * 16u + (uint8_t)wi);
        SeqPat *ep = seq_edit_pat(uisq.pat);
        uisq.step = s;
        if (btn_held & (1u << H1_BTN_EDIT)) {
            SeqStep *stp;
            edit_down = 3;
            seq_undo_push(uisq.pat);
            stp = seq_step_get_mut(ep, uisq.trk, s);
            if (stp && !(stp->flags & SQF_NOTE)) { stp->flags |= SQF_LOCK; seq_commit_pat(uisq.pat); }
            uisq.trig_page = 0;
            uisq.mode = UISQ_TRIG;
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
        /* Universal Track Volume everywhere else! */
        ep = seq_edit_pat(uisq.pat);
        tr = &ep->trk[uisq.trk];
        tr->level = (uint8_t)iclamp((int)tr->level + d, 0, 100);
        seq_record_trk_ov(ep, uisq.trk);
        seq_commit_pat(uisq.pat);
        {
            char tb[24], *p;
            p = u_puts(tb, "T"); p = u_puti(p, (int)uisq.trk + 1);
            p = u_puts(p, " "); p = u_puts(p, insts[tr->inst]->name);
            u_puts(p, " VOL");
            h1_vol_ring(tb, tr->level);
        }
        return 1;
    }

    if (enc == H1_ENC_PRESET) {
        if (uisq.mode == UISQ_SONG) return 1;    /* safe consumed no-op on SONGS */
        if (uisq.mode == UISQ_GRID && held_here()) return 1; /* don't switch track mid step-hold */
        if (uisq.mode == UISQ_TRACKS && trk_hold >= 0 && trk_hold < SQ_NTRK) {
            ep = seq_edit_pat(uisq.pat);
            trk_hold_used = 1;
            if (trk_swap_inst(ep, (uint8_t)trk_hold, d)) {
                char tb[24], *p;
                seq_commit_pat(uisq.pat);
                p = u_puts(tb, "T"); p = u_puti(p, trk_hold + 1);
                p = u_puts(p, " "); u_puts(p, insts[ep->trk[trk_hold].inst]->name);
                h1_toast(tb);
            }
            return 1;
        }
        if (edit_down) {
            /* Hold EDIT + M3 (PRESETS) = Swap Active Track Machine everywhere */
            ep = seq_edit_pat(uisq.pat);
            if (trk_swap_inst(ep, uisq.trk, d)) {
                char tb[24], *p;
                seq_commit_pat(uisq.pat);
                p = u_puts(tb, "T"); p = u_puti(p, (int)uisq.trk + 1);
                p = u_puts(p, " "); u_puts(p, insts[ep->trk[uisq.trk].inst]->name);
                h1_toast(tb);
            }
            return 1;
        }
        {
            uint8_t prev = uisq.trk;
            ui_seq_step_track(d);
            if (uisq.trk != prev) {
                const SeqTrack *ntr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                char tb[24], *p;
                if (uisq.mode == UISQ_EUCLID) load_euc_preview();
                if (uisq.mode == UISQ_TRIG && ntr->len > 0 && uisq.step >= ntr->len)
                    uisq.step = (uint8_t)(ntr->len - 1u);
                p = u_puts(tb, "T"); p = u_puti(p, (int)uisq.trk + 1);
                p = u_puts(p, " "); u_puts(p, h1_algo_name(ntr->inst, ntr->algo));
                h1_toast(tb);
                h1_state_touch();
            }
        }
        return 1;
    }

    if (enc == H1_ENC_ALGO) {
        ep = seq_edit_pat(uisq.pat);
        tr = &ep->trk[uisq.trk];
        if (uisq.mode == UISQ_TRACKS && trk_hold >= 0 && trk_hold < SQ_NTRK) {
            trk_hold_used = 1;
            if (trk_swap_inst(ep, (uint8_t)trk_hold, d)) {
                seq_commit_pat(uisq.pat);
                h1_toast(insts[ep->trk[trk_hold].inst]->name);
            }
            return 1;
        }
        if (uisq.mode == UISQ_GRID && held_here()) {
            /* Hold Step + ALGORITHM = Sample / Sound Lock onto that step! */
            uint8_t cur = tr->algo, lk;
            int na = NALGOS(tr->inst), nv;
            if (seq_lock_get(ep, uisq.trk, uisq.step, SQLP_SOUND, &lk)) cur = lk;
            nv = ((int)cur + d) % na;
            if (nv < 0) nv += na;
            seq_lock_set(ep, uisq.trk, uisq.step, SQLP_SOUND, (uint8_t)nv);
            held_used |= held_keys;
            seq_commit_pat(uisq.pat);
            h1_toast(h1_algo_name(tr->inst, nv));
            return 1;
        }
        {
            int na = NALGOS(tr->inst);
            int nv = ((int)tr->algo + d) % na;
            if (nv < 0) nv += na;
            tr->algo = (uint8_t)nv;
            if (tr->inst == MACH_DT_SMP) {
                int is_scw = dtsmp_sample_is_scw(nv);
                tr->drum_bus = is_scw ? 0u : 1u;
                tr->vmode = is_scw ? VMODE_POLY : VMODE_MONO;
            }
            seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(uisq.pat);
            h1_toast(h1_algo_name(tr->inst, nv));
        }
        return 1;
    }

    /* K1..K4 encoders */
    {
        int k = enc - H1_ENC_K1;
        int sd = seq_accel(enc, d);
        if (k < 0 || k > 3) return 0;

        if (uisq.mode == UISQ_GRID) {
            ep = seq_edit_pat(uisq.pat);
            tr = &ep->trk[uisq.trk];
            if (edit_down == 1 || edit_down == 2) {
                if (k == 0) tr->len = (uint8_t)iclamp((int)tr->len + d, 1, SQ_NSTEP);
                else if (k == 1) tr->speed = (uint8_t)iclamp((int)tr->speed + d, 0, SQ_NSPEED - 1);
                else if (k == 2) ep->swing = (uint8_t)iclamp((int)ep->swing + d, 50, 80);
                else ep->mlen = (uint8_t)iclamp((int)ep->mlen + d, 1, SQ_NSTEP);
                seq_commit_pat(uisq.pat);
                return 1;
            }
            if (held_here()) {
                uint8_t cur = tr->strip.src[k], lk;
                int nv;
                if (seq_lock_get(ep, uisq.trk, uisq.step, (uint8_t)k, &lk)) cur = lk;
                nv = iclamp((int)cur + sd, 0, 100);
                seq_lock_set(ep, uisq.trk, uisq.step, (uint8_t)k, (uint8_t)nv);
                held_used |= held_keys;
                seq_commit_pat(uisq.pat);
                return 1;
            }
            tr->strip.src[k] = (uint8_t)iclamp((int)tr->strip.src[k] + sd, 0, 100);
            seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (uisq.mode == UISQ_TRACKS) {
            ep = seq_edit_pat(uisq.pat);
            tr = &ep->trk[uisq.trk];
            if (k == 0) tr->level = (uint8_t)iclamp((int)tr->level + sd, 0, 100);
            else if (k == 1) tr->pan = (int8_t)iclamp((int)tr->pan + sd, -50, 50);
            else if (k == 2) tr->rev_send = (uint8_t)iclamp((int)tr->rev_send + sd, 0, 100);
            else tr->del_send = (uint8_t)iclamp((int)tr->del_send + sd, 0, 100);
            if (k == 0) seq_record_trk_ov(ep, uisq.trk);
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (uisq.mode == UISQ_EUCLID) {
            if (k == 0) uisq.euc_pulses = (uint8_t)iclamp((int)uisq.euc_pulses + d, 1, uisq.euc_steps);
            else if (k == 1) {
                uisq.euc_steps = (uint8_t)iclamp((int)uisq.euc_steps + d, 1, SQ_NSTEP);
                if (uisq.euc_pulses > uisq.euc_steps) uisq.euc_pulses = uisq.euc_steps;
                if (uisq.euc_rot >= uisq.euc_steps) uisq.euc_rot = (uint8_t)(uisq.euc_steps - 1u);
            } else if (k == 2) uisq.euc_rot = (uint8_t)((int)(uisq.euc_rot + uisq.euc_steps + d) % uisq.euc_steps);
            else uisq.euc_prob = (uint8_t)iclamp((int)uisq.euc_prob + sd, 0, 100);
            return 1;
        }
        if (uisq.mode == UISQ_TRIG) {
            ep = seq_edit_pat(uisq.pat);
            SeqStep *stp = seq_step_get_mut(ep, uisq.trk, uisq.step);
            if (!stp) return 1;
            if (!uisq.trig_page) {
                if (k == 0) {
                    int n = stp->notes[0] ? (int)stp->notes[0] - 1 : (int)sq_last_note;
                    n = iclamp(n + d, 12, 108);
                    stp->notes[0] = (uint8_t)(n + 1);
                    stp->flags |= SQF_NOTE;
                    sq_last_note = (uint8_t)n;
                } else if (k == 1) stp->vel = (uint8_t)iclamp((int)stp->vel + sd, 1, 127);
                else if (k == 2) stp->len = (uint8_t)iclamp((int)stp->len + d, 1, 64);
                else stp->micro = (int8_t)iclamp((int)stp->micro + d, -23, 23);
            } else {
                if (k == 0) {
                    int ci = 0;
                    for (ci = NCOND - 1; ci > 0 && COND_LIST[ci] != stp->cond; ci--) ;
                    stp->cond = COND_LIST[iclamp(ci + d, 0, NCOND - 1)];
                } else if (k == 1) {
                    if (d > 0) stp->flags |= SQF_SLIDE; else stp->flags &= (uint8_t)~SQF_SLIDE;
                } else if (k == 2) stp->ratchet = (uint8_t)iclamp((int)stp->ratchet + d, 1, 8);
                else stp->rat_rate = (uint8_t)iclamp((int)stp->rat_rate + d, 0, 2);
            }
            seq_commit_pat(uisq.pat);
            return 1;
        }
        if (uisq.mode == UISQ_SIDE) {
            SeqChain *ch = seq_chain_work();
            static const uint8_t LO[4] = {0, 1, 1, 0}, HI[4] = {40, 20, 100, 100};
            ch->sc[k] = (uint8_t)iclamp((int)ch->sc[k] + (k == 1 ? d : sd), LO[k], HI[k]);
            seq_chain_commit();
            return 1;
        }
        if (uisq.mode == UISQ_CHAIN) {
            SeqChain *ch = seq_chain_work();
            if (k == 3) { ch->chain_on = (uint8_t)(d > 0 ? 1 : 0); seq_chain_commit(); }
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
    const InstDef *def;
    int val = 0, a = 0, b = 100, k = enc - H1_ENC_K1;
    const char *nm = "", *tx = "";
    char *d;
    if (!ui_seq_active()) return 0;
    pat = seq_live_pat(uisq.pat);
    tr = &pat->trk[uisq.trk];
    def = insts[tr->inst];
    d = buf[enc]; d[0] = 0; tx = d;
    if (enc == H1_ENC_PRESET) {
        if (edit_down) {
            val = tr->inst; a = 0; b = NINST - 1; nm = "MACHINE"; tx = insts[tr->inst]->name;
        } else {
            val = uisq.trk + 1; a = 1; b = SQ_NTRK; nm = "TRACK"; u_puti(u_puts(d, "T"), val);
        }
    } else if (enc == H1_ENC_SELECT) {
        val = tr->level; a = 0; b = 100; nm = "TRACK VOL"; u_puts(u_puti(d, val), "%");
    } else if (enc == H1_ENC_ALGO) {
        val = tr->algo; b = NALGOS(tr->inst) - 1; nm = "SAMPLE"; tx = h1_algo_name(tr->inst, tr->algo);
    } else if (k >= 0 && k < 4) {
        if (uisq.mode == UISQ_GRID) {
            val = tr->strip.src[k]; b = 100; nm = def->knob[k]; u_puti(d, val);
        } else if (uisq.mode == UISQ_TRACKS) {
            static const char *const N[4] = {"LEVEL", "PAN", "SPACE", "ECHO"};
            nm = N[k];
            val = k == 0 ? tr->level : k == 1 ? tr->pan : k == 2 ? tr->rev_send : tr->del_send;
            if (k == 1) { a = -50; b = 50; }
            u_puti(d, val);
        } else if (uisq.mode == UISQ_SIDE) {
            static const char *const N[4] = {"THRESH", "RATIO", "RELEASE", "MIX"};
            static const uint8_t LO[4] = {0, 1, 1, 0}, HI[4] = {40, 20, 100, 100};
            val = seq_chain_live()->sc[k]; a = LO[k]; b = HI[k]; nm = N[k]; u_puti(d, val);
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
    if (uisq.mode == UISQ_SONG && song_save_prog && (uint32_t)(now_ms - song_save_ms) >= 3000u) {
        song_want = 1;
        song_save_prog = 0;
        h1_toast("SAVING SONG");
    }
    if (uisq.mode == UISQ_SONG && song_hold >= 0 && !song_hold_done && (uint32_t)(now_ms - song_hold_ms) >= 1000u) {
        song_hold_done = 1;
        if (seq_song_load(song_slot) == 0) {
            h1_toast("SONG LOADED");
        } else {
            h1_toast("EMPTY SLOT");
        }
    }
    (void)chain_add_key; (void)chain_add_done; (void)chain_add_ms; (void)chain_add_frac;
    (void)song_hold_frac; (void)song_ask; (void)song_load_arm; (void)picked;
}

SMALL void ui_seq_idle_tick(uint32_t now_ms)
{
    seq_now_ms = now_ms;
    if (seq_playing()) ui_seq_pat_fx_sync();
}

/* ---- 4-Tier Additive Hardware LED Ladder (M1.3) --------------------------------------- */
static int trk_has_notes(const SeqPat *pat, int t)
{
    int s, len = pat->trk[t].len;
    for (s = 0; s < len; s++) {
        const SeqStep *stp = seq_step_get(pat, (uint8_t)t, (uint8_t)s);
        if (stp && (stp->flags & SQF_NOTE)) return 1;
    }
    return 0;
}

/* Tier 1 (HI / Bright): Additive playhead (NEVER XOR-blanking steps!), active BK track, BK11 when CHROMATIC */
SMALL uint32_t ui_seq_key_leds_hi(void)
{
    uint32_t m = 0u;
    int i;
    if (uisq.mode == UISQ_NONE) return 0u;
    if (away) {
        if (seq_playing() && uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page)
            return 1u << SQ_WKEY[uisq.play_step & 15u];
        return 0u;
    }
    if (uisq.mode == UISQ_TRACKS) {
        const SeqPat *pat = seq_live_pat(uisq.pat);
        for (i = 0; i < SQ_NTRK; i++)
            if (pat->trk[i].solo) m |= 1u << SQ_WKEY[SQ_NTRK + i];
        return m;
    }
    if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG || uisq.mode == UISQ_EUCLID) {
        if (uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page)
            m |= 1u << SQ_WKEY[uisq.play_step & 15u];   /* ADDITIVE playhead: always bright even over active step! */
        if (uisq.mode == UISQ_GRID) {
            if (chromatic)
                m |= 1u << BK_KEY[10];                   /* BK11 bright when 27-key CHROMATIC is ON */
            else
                m |= 1u << BK_KEY[uisq.trk & 7u];        /* Selected track BK1..BK8 bright */
        }
    }
    return m;
}

/* Tier 2 (NORMAL / Calm Mid): Active step trigs + unmuted populated tracks on BK1..BK8 */
SMALL uint32_t ui_seq_key_leds(void)
{
    const SeqPat *pat = seq_live_pat(uisq.pat);
    uint32_t m = 0u;
    int i;
    if (uisq.mode == UISQ_TRACKS) {
        for (i = 0; i < SQ_NTRK; i++) {
            if (!pat->trk[i].mute && trk_has_notes(pat, i)) m |= 1u << SQ_WKEY[i];
            if (pat->trk[i].solo) m |= 1u << SQ_WKEY[SQ_NTRK + i];
        }
        return m;
    }
    if (uisq.mode == UISQ_CHAIN) return 1u << SQ_WKEY[uisq.pat & 3u];
    if (uisq.mode == UISQ_SONG)  return 1u << SQ_WKEY[song_slot < SQ_NSLOTS ? song_slot : 0];
    if (uisq.mode == UISQ_SIDE)  return 1u << SQ_WKEY[eng_sc_drum_fx() ? 1 : 0];
    if (uisq.mode == UISQ_GRID && chromatic)
        return eng_sounding_lo() | (1u << BK_KEY[10]);

    for (i = 0; i < 16; i++) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)(uisq.page * 16u + (uint8_t)i));
        if (stp && (stp->flags & SQF_NOTE))
            m |= 1u << SQ_WKEY[i];
    }
    if (uisq.mode == UISQ_GRID) {
        for (i = 0; i < SQ_NTRK; i++)
            if (!pat->trk[i].mute && (i == (int)uisq.trk || trk_has_notes(pat, i)))
                m |= 1u << BK_KEY[i];
    }
    /* Additive playhead: also ensure playhead bit is present without XOR-blanking active step */
    if (uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page)
        m |= 1u << SQ_WKEY[uisq.play_step & 15u];
    return m;
}

/* Tier 3 (MID / Dim): Beat guides (1/5/9/13), lock-only steps, unmuted empty BK1..BK8 tracks */
SMALL uint32_t ui_seq_key_leds_mid(void)
{
    const SeqPat *pat;
    uint32_t m = 0u;
    int i;
    if (!ui_seq_active()) return 0u;
    pat = seq_live_pat(uisq.pat);
    if (uisq.mode == UISQ_TRACKS) {
        for (i = 0; i < SQ_NTRK; i++)
            if (!pat->trk[i].mute) m |= 1u << SQ_WKEY[i];
        return m & ~ui_seq_key_leds();
    }
    if (uisq.mode == UISQ_CHAIN) {
        for (i = 0; i < SQ_NPAT; i++) m |= 1u << SQ_WKEY[i];
        return m & ~ui_seq_key_leds();
    }
    if (uisq.mode == UISQ_SIDE) return 1u << SQ_WKEY[eng_sc_drum_fx() ? 0 : 1];
    if (uisq.mode != UISQ_GRID || chromatic) return 0u;

    if (opt[OPT_LEDS] != 3)
        for (i = 0; i < 16; i += 4) m |= 1u << SQ_WKEY[i];
    for (i = 0; i < 16; i++) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)(uisq.page * 16u + (uint8_t)i));
        if (stp && (stp->flags & SQF_LOCK)) m |= 1u << SQ_WKEY[i];
    }
    for (i = 0; i < SQ_NTRK; i++)
        if (!pat->trk[i].mute) m |= 1u << BK_KEY[i];
    return m & ~ui_seq_key_leds();
}

/* Tier 4 (ULOW / Ultra-Dim): Utility black keys BK9..BK11 (muted BK1..BK8 stay DARK) */
SMALL uint32_t ui_seq_key_leds_ulow(void)
{
    if (!ui_seq_active() || uisq.mode != UISQ_GRID || chromatic) return 0u;
    return (1u << BK_KEY[8]) | (1u << BK_KEY[9]) | (1u << BK_KEY[10]);
}
