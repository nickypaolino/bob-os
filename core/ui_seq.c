/* h1 - Phase 3 Digitakt-style sequencer UI screens (Step 3.6c).
 * Matches stock H1's 240x240 vector canon: black ground, anti-aliased stroke font,
 * 4-column bottom strip (cx = 30, 90, 150, 210), all cold UI annotated SMALL. */
#include "ui_seq.h"
#include "internal.h"
#include "gfx.h"

static const char *const NOTE_NM[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
static const char *const SPD_NM[SQ_NSPEED] = {"1/8","1/4","1/2","3/4","X1","3/2","X2"};
static const char *const LANE_NM[SQ_NLANE] = {"KCK","SNR","CLP","CHH","OHH","RIM","TM1","TM2","RDE","COW","SHK","CRS"};
static const char *const RAT_NM[3] = {"1/16","1/32","1/64"};

SMALL static char *u_puts(char *d, const char *s)
{
    while (*s) *d++ = *s++;
    *d = 0;
    return d;
}

SMALL static char *u_puti(char *d, int v)
{
    char t[12];
    int n = 0;
    if (v < 0) { *d++ = '-'; v = -v; }
    if (v == 0) { *d++ = '0'; *d = 0; return d; }
    while (v > 0 && n < 11) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n--) *d++ = t[n];
    *d = 0;
    return d;
}

SMALL static void fmt_note(char *buf, uint8_t midi)
{
    int oct = (int)(midi / 12u) - 1;
    char *p = u_puts(buf, NOTE_NM[midi % 12u]);
    u_puti(p, oct);
}

SMALL static void draw_box(f32 x, f32 y, f32 w, f32 h, f32 sw, f32 a)
{
    g_line(x, y, x + w, y, sw, a);
    g_line(x + w, y, x + w, y + h, sw, a);
    g_line(x + w, y + h, x, y + h, sw, a);
    g_line(x, y + h, x, y, sw, a);
}

SMALL static void draw_strip4(const char *l0, const char *v0,
                              const char *l1, const char *v1,
                              const char *l2, const char *v2,
                              const char *l3, const char *v3)
{
    const char *lbl[4], *val[4];
    int i;
    lbl[0] = l0; lbl[1] = l1; lbl[2] = l2; lbl[3] = l3;
    val[0] = v0; val[1] = v1; val[2] = v2; val[3] = v3;
    g_line(8.0f, 194.0f, 232.0f, 194.0f, 1.0f, 0.25f);
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        g_text(cx, 200.0f, lbl[i], 7.0f, 1.0f, 0.48f, 1);
        g_text(cx, 214.0f, val[i], 11.0f, 1.6f, 0.95f, 1);
    }
}

SMALL static void draw_header(const char *title, const char *sub, uint8_t pat, uint8_t page, uint8_t rec_mode)
{
    char pbuf[8];
    int i;
    g_text(10.0f, 10.0f, title, 16.0f, 2.4f, 1.0f, 0);
    if (sub && sub[0])
        g_text(10.0f, 30.0f, sub, 7.5f, 1.0f, 0.55f, 0);
    /* Top-right: Pattern letter + 4 page pips + REC dot */
    pbuf[0] = 'P'; pbuf[1] = (char)('A' + (pat & 3u)); pbuf[2] = 0;
    g_text(228.0f, 10.0f, pbuf, 11.0f, 1.6f, 0.85f, 2);
    for (i = 0; i < 4; i++) {
        f32 px = 194.0f + (f32)i * 10.0f;
        if (i == (int)page) g_disc(px, 31.0f, 3.0f, 1.0f);
        else g_ring(px, 31.0f, 2.8f, 1.0f, 0.38f);
    }
    if (rec_mode)
        g_disc(180.0f, 16.0f, 4.0f, rec_mode == 2 ? 1.0f : 0.8f);
    g_line(8.0f, 42.0f, 232.0f, 42.0f, 1.0f, 0.25f);
}

/* ---- Screen 1: SEQ GRID (Synth & Drum views) ------------------------------------------- */
SMALL static void draw_grid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char title[24], sub[32], s0[10], s1[10], s2[10], s3[10], *p;
    int i;
    p = u_puts(title, "T"); p = u_puti(p, (int)v->trk + 1); p = u_puts(p, " ");
    u_puts(p, insts[tr->inst]->name);
    if (tr->is_drum) {
        p = u_puts(sub, "LANE "); p = u_puti(p, (int)v->lane + 1); p = u_puts(p, " ");
        u_puts(p, LANE_NM[v->lane < SQ_NLANE ? v->lane : 0]);
    } else {
        p = u_puts(sub, "LOCKS "); p = u_puti(p, pat->lock_used); p = u_puts(p, "/"); u_puti(p, SQ_NLOCKS);
    }
    draw_header(title, sub, v->pat, v->page, v->rec_mode);

    /* 16 steps: 2 rows of 8 cards (x=10..230, y=50..182) */
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(v->page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, v->trk, s);
        f32 x = 10.0f + (f32)(i & 7) * 28.0f;
        f32 y = (i < 8 ? 52.0f : 120.0f);
        int active = 0, locked = 0, slide = 0, play = (v->play_step == s);
        char nb[8];
        if (stp) {
            locked = (stp->lock_head != SQ_LOCK_NONE) || ((stp->flags & SQF_LOCK) != 0);
            slide = (stp->flags & SQF_SLIDE) != 0;
            if (tr->is_drum) active = ((stp->flags & SQF_NOTE) && (stp->d.lane_mask & (1u << v->lane)));
            else active = ((stp->flags & SQF_NOTE) != 0);
        }
        /* Step number above card */
        u_puti(nb, (int)s + 1);
        g_text(x + 12.0f, y - 1.0f, nb, 6.0f, 0.9f, play ? 1.0f : 0.35f, 1);
        /* Step card */
        if (active) g_rect(x + 1.0f, y + 9.0f, 22.0f, 30.0f, play ? 0.35f : 0.16f);
        draw_box(x + 1.0f, y + 9.0f, 22.0f, 30.0f, play ? 2.0f : 1.0f, active ? 0.95f : (play ? 0.85f : 0.28f));
        if (active) {
            if (tr->is_drum) {
                g_disc(x + 12.0f, y + 24.0f, 4.5f, 1.0f);
            } else if (stp->d.notes[0]) {
                fmt_note(nb, (uint8_t)(stp->d.notes[0] - 1u));
                g_text(x + 12.0f, y + 19.0f, nb, 7.0f, 1.1f, 1.0f, 1);
            }
        } else if (locked) {
            g_ring(x + 12.0f, y + 24.0f, 4.0f, 1.3f, 0.8f);
        }
        /* Badges below card: p-lock dot, slide bar, playhead bar */
        if (locked) g_disc(x + 7.0f, y + 45.0f, 2.0f, 0.9f);
        if (slide)  g_line(x + 13.0f, y + 45.0f, x + 20.0f, y + 45.0f, 1.8f, 0.9f);
        if (play)   g_rect(x + 3.0f, y + 50.0f, 18.0f, 3.0f, 1.0f);
    }

    u_puti(s0, tr->len);
    u_puts(s1, SPD_NM[tr->speed < SQ_NSPEED ? tr->speed : SQ_SPD_1]);
    p = u_puti(s2, pat->swing); u_puts(p, "%");
    if (tr->is_drum) u_puts(s3, LANE_NM[v->lane < SQ_NLANE ? v->lane : 0]);
    else u_puti(s3, pat->mlen);
    draw_strip4("LEN", s0, "SPD", s1, "SWG", s2, tr->is_drum ? "LANE" : "PAT", s3);
}

/* ---- Screen 2: TRACK SELECT / MIX / MUTE ----------------------------------------------- */
SMALL static void draw_tracks(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *sel = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char s0[10], s1[10], s2[10], s3[10];
    int t;
    draw_header("TRACKS", "KEYS 1-8 MUTE · HOLD SOLO", v->pat, v->page, v->rec_mode);
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        f32 x = 10.0f + (f32)(t & 3) * 56.0f;
        f32 y = (t < 4 ? 52.0f : 122.0f);
        int cur = (t == (int)v->trk);
        char nb[12], *p;
        if (cur) g_rect(x, y, 52.0f, 62.0f, 0.14f);
        draw_box(x, y, 52.0f, 62.0f, cur ? 2.0f : 1.0f, cur ? 1.0f : (tr->mute ? 0.22f : 0.45f));
        p = u_puts(nb, "T"); u_puti(p, t + 1);
        g_text(x + 5.0f, y + 5.0f, nb, 8.0f, 1.2f, cur ? 1.0f : 0.65f, 0);
        g_text(x + 47.0f, y + 5.0f, tr->is_drum ? "D" : "S", 7.0f, 1.0f, 0.45f, 2);
        g_text(x + 26.0f, y + 20.0f, insts[tr->inst]->name, 8.5f, 1.2f, tr->mute ? 0.3f : 0.95f, 1);
        /* Level bar */
        g_line(x + 6.0f, y + 40.0f, x + 46.0f, y + 40.0f, 2.0f, 0.2f);
        g_line(x + 6.0f, y + 40.0f, x + 6.0f + 40.0f * ((f32)tr->level * 0.01f), y + 40.0f, 3.5f, tr->mute ? 0.25f : 0.9f);
        if (tr->solo) g_text(x + 26.0f, y + 48.0f, "SOLO", 7.0f, 1.2f, 1.0f, 1);
        else if (tr->mute) g_text(x + 26.0f, y + 48.0f, "MUTE", 7.0f, 1.0f, 0.55f, 1);
    }
    u_puti(s0, sel->level);
    if (sel->pan == 0) u_puts(s1, "C"); else u_puti(s1, sel->pan);
    u_puti(s2, sel->rev_send);
    u_puti(s3, sel->del_send);
    draw_strip4("LVL", s0, "PAN", s1, "REV", s2, "DEL", s3);
}

/* ---- Screen 3: EUCLID GENERATOR (Non-destructive ring preview) ------------------------- */
SMALL static void draw_euclid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    uint8_t steps = v->euc_steps ? v->euc_steps : 16;
    uint64_t mask = seq_euclid_mask(v->euc_pulses, steps, v->euc_rot);
    char sub[32], s0[10], s1[10], s2[10], s3[10], *p;
    f32 cx = 82.0f, cy = 114.0f, rad = 46.0f;
    f32 poly[SQ_NSTEP * 2];
    int i, np = 0;

    p = u_puts(sub, "T"); p = u_puti(p, (int)v->trk + 1); p = u_puts(p, " ");
    p = u_puts(p, insts[tr->inst]->name);
    if (tr->is_drum) { p = u_puts(p, " · "); u_puts(p, LANE_NM[v->lane < SQ_NLANE ? v->lane : 0]); }
    draw_header("EUCLID", sub, v->pat, v->page, v->rec_mode);

    /* Geometric Euclidean ring */
    g_ring(cx, cy, rad, 1.2f, 0.3f);
    for (i = 0; i < (int)steps; i++) {
        f32 ang = (f32)i / (f32)steps - 0.25f;
        f32 px = cx + cos_turns(ang) * rad;
        f32 py = cy + sin_turns(ang) * rad;
        if ((mask >> i) & 1ull) {
            poly[np * 2] = px;
            poly[np * 2 + 1] = py;
            np++;
            g_disc(px, py, 3.8f, 1.0f);
        } else {
            g_disc(px, py, 1.6f, 0.35f);
        }
    }
    if (np >= 2) g_poly(poly, np, np >= 3, 1.5f, 0.65f);

    /* Right panel: status & non-destructive apply prompt */
    g_text(146.0f, 66.0f, "PREVIEW", 9.0f, 1.4f, 0.75f, 0);
    p = u_puti(s0, v->euc_pulses); p = u_puts(p, "/"); u_puti(p, steps);
    g_text(146.0f, 84.0f, s0, 14.0f, 2.0f, 1.0f, 0);
    if (v->euc_confirm) {
        draw_box(142.0f, 110.0f, 88.0f, 44.0f, 1.5f, 1.0f);
        g_text(186.0f, 118.0f, "OVERWRITE?", 8.0f, 1.3f, 1.0f, 1);
        g_text(186.0f, 134.0f, "REC=Y  HM=N", 7.0f, 1.0f, 0.8f, 1);
    } else {
        g_text(146.0f, 116.0f, "REC: APPLY", 8.0f, 1.1f, 0.85f, 0);
        g_text(146.0f, 132.0f, "HOME: BACK", 8.0f, 1.0f, 0.45f, 0);
    }
    /* Bottom 16-step preview strip */
    for (i = 0; i < 16 && i < (int)steps; i++) {
        f32 bx = 16.0f + (f32)i * 13.0f;
        int hit = (int)((mask >> i) & 1ull);
        g_rect(bx, 174.0f, 9.0f, hit ? 10.0f : 3.0f, hit ? 0.95f : 0.25f);
    }

    u_puti(s0, v->euc_pulses);
    u_puti(s1, steps);
    u_puti(s2, v->euc_rot);
    if (tr->is_drum) u_puts(s3, LANE_NM[v->lane < SQ_NLANE ? v->lane : 0]);
    else { p = u_puti(s3, v->euc_prob); u_puts(p, "%"); }
    draw_strip4("PULSES", s0, "STEPS", s1, "ROT", s2, tr->is_drum ? "LANE" : "PROB", s3);
}

/* ---- Screen 4: TRIG & P-LOCK OVERLAY --------------------------------------------------- */
SMALL static void draw_trig(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const SeqStep *stp = seq_step_get(pat, v->trk, v->step);
    char title[24], sub[28], s0[10], s1[10], s2[10], s3[10], *p;
    int micro = stp ? stp->micro : 0;
    f32 mx = 120.0f + ((f32)micro / 23.0f) * 86.0f;

    p = u_puts(title, "STEP "); u_puti(p, (int)v->step + 1);
    p = u_puts(sub, "T"); p = u_puti(p, (int)v->trk + 1); p = u_puts(p, " "); u_puts(p, insts[tr->inst]->name);
    draw_header(title, sub, v->pat, v->page, v->rec_mode);

    /* Trig type & active chord/note */
    g_text(14.0f, 56.0f, (stp && (stp->flags & SQF_LOCK) && !(stp->flags & SQF_NOTE)) ? "LOCK-ONLY" : "NOTE TRIG",
           10.0f, 1.5f, 0.95f, 0);
    if (stp && (stp->flags & SQF_SLIDE))
        g_text(226.0f, 56.0f, "SLIDE", 10.0f, 1.5f, 1.0f, 2);

    /* Visual microtiming bar -23..+23 */
    g_text(14.0f, 88.0f, "MICROTIMING", 7.5f, 1.0f, 0.5f, 0);
    g_line(34.0f, 108.0f, 206.0f, 108.0f, 2.0f, 0.3f);
    g_line(120.0f, 100.0f, 120.0f, 116.0f, 1.5f, 0.5f);
    g_disc(mx, 108.0f, 5.5f, 1.0f);

    /* Lock summary */
    p = u_puts(sub, "POOL "); p = u_puti(p, pat->lock_used); p = u_puts(p, "/"); u_puti(p, SQ_NLOCKS);
    g_text(14.0f, 140.0f, sub, 8.5f, 1.1f, 0.65f, 0);
    g_text(14.0f, 158.0f, "TURN K1-K4 TO P-LOCK", 7.5f, 1.0f, 0.42f, 0);

    if (v->trig_page == 0) {
        if (stp && !tr->is_drum && stp->d.notes[0]) fmt_note(s0, (uint8_t)(stp->d.notes[0] - 1u));
        else u_puts(s0, tr->is_drum ? LANE_NM[v->lane < SQ_NLANE ? v->lane : 0] : "--");
        u_puti(s1, stp ? stp->vel : 127);
        u_puti(s2, stp ? stp->len : 4);
        u_puti(s3, micro);
        draw_strip4("NOTE", s0, "VEL", s1, "LEN", s2, "UTIME", s3);
    } else {
        u_puti(s0, stp ? stp->cond : 0);
        u_puts(s1, (stp && (stp->flags & SQF_SLIDE)) ? "ON" : "OFF");
        p = u_puti(s2, stp ? stp->ratchet : 1); u_puts(p, "X");
        u_puts(s3, RAT_NM[(stp && stp->rat_rate < 3u) ? stp->rat_rate : 0u]);
        draw_strip4("COND", s0, "SLIDE", s1, "RATCH", s2, "RATE", s3);
    }
}

/* ---- Screen 5: PATTERN SELECT & CHAINING ----------------------------------------------- */
SMALL static void draw_chain(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    int i;
    draw_header("PATTERNS", "HOLD SEQ + KEYS 1-4 TO CHAIN", v->pat, v->page, v->rec_mode);
    for (i = 0; i < SQ_NPAT; i++) {
        f32 x = 14.0f + (f32)i * 55.0f;
        int cur = (i == (int)v->pat);
        char nb[4];
        nb[0] = (char)('A' + i); nb[1] = 0;
        if (cur) g_rect(x, 60.0f, 46.0f, 54.0f, 0.18f);
        draw_box(x, 60.0f, 46.0f, 54.0f, cur ? 2.2f : 1.0f, cur ? 1.0f : 0.4f);
        g_text(x + 23.0f, 74.0f, nb, 18.0f, 2.5f, cur ? 1.0f : 0.6f, 1);
        if (cur) g_text(x + 23.0f, 100.0f, "PLAY", 6.5f, 1.0f, 0.9f, 1);
    }
    g_text(14.0f, 134.0f, "CHAIN QUEUE", 8.0f, 1.0f, 0.5f, 0);
    if (ch->chain_len == 0) {
        g_text(14.0f, 152.0f, "SINGLE LOOP", 10.0f, 1.3f, 0.8f, 0);
    } else {
        for (i = 0; i < (int)ch->chain_len && i < 8; i++) {
            char nb[4];
            f32 x = 18.0f + (f32)i * 26.0f;
            nb[0] = (char)('A' + ch->chain[i]); nb[1] = 0;
            draw_box(x, 150.0f, 20.0f, 22.0f, i == (int)seq_cur_chain_idx() ? 2.0f : 1.0f,
                     i == (int)seq_cur_chain_idx() ? 1.0f : 0.5f);
            g_text(x + 10.0f, 156.0f, nb, 10.0f, 1.4f, 0.95f, 1);
        }
    }
    draw_strip4("CLR", "EDIT", "COPY", "E+SV", "PASTE", "E+RC", "UNCH", "HOME");
}

SMALL void ui_seq_draw(const UiSeqView *v)
{
    if (!v || v->mode == UISQ_NONE) return;
    g_clear();
    g_mode(G_MAX);
    g_dim(1.0f);
    switch (v->mode) {
    case UISQ_GRID:   draw_grid(v);   break;
    case UISQ_TRACKS: draw_tracks(v); break;
    case UISQ_EUCLID: draw_euclid(v); break;
    case UISQ_TRIG:   draw_trig(v);   break;
    case UISQ_CHAIN:  draw_chain(v);  break;
    default: break;
    }
}
