/* BOB-OS V08 — 240x240 Monochrome Elektron OLED Dashboard & Vector Canvases (core/ui_oled.c).
 * Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *
 * Strictly obeys Display & Silkscreen Laws:
 *  - pal[0] == 0x0000 pure black background, single-ink monochrome intensities.
 *  - ZERO unsupported stroke-font glyphs ('[', ']', '*' never emitted).
 *  - < 1.8 ms draw time per frame on AC7911B (precomputed 48-col waveform silhouettes). */
#include "internal.h"
#include "seq.h"
#include "ui_seq.h"

static char *o_puts(char *d, const char *s)
{
    while (*s) *d++ = *s++;
    *d = 0;
    return d;
}

static char *o_puti(char *d, int v)
{
    char b[10];
    int n = 0;
    if (v < 0) { *d++ = '-'; v = -v; }
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 9);
    while (n) *d++ = b[--n];
    *d = 0;
    return d;
}

static void o_fit(f32 cx, f32 y, const char *s, f32 sz, f32 maxw, f32 a, int align)
{
    f32 w = g_text_w(s, sz);
    if (w > maxw && w > 0.1f) {
        f32 ns = sz * maxw / w;
        y += (sz - ns) * 0.5f;
        sz = ns;
    }
    g_text(cx, y, s, sz, maxf(1.2f, sz * 0.13f), a, align);
}

/* Fast axis-aligned OLED box using g_rect (0 sqrtfx, ~15x faster than 4x g_line!) */
static void o_box(f32 x, f32 y, f32 w, f32 h, f32 lw, f32 a)
{
    f32 t = maxf(1.0f, lw);
    g_rect(x, y, w, t, a);
    g_rect(x, y + h - t, w, t, a);
    g_rect(x, y, t, h, a);
    g_rect(x + w - t, y, t, h, a);
}

/* Inverted high-contrast Elektron pill badge (pure solid ink box + black G_PAINT cutout text) */
static void o_inv_pill(f32 x, f32 y, f32 w, f32 h, const char *txt, f32 sz)
{
    g_mode(G_MAX);
    g_rect(x, y, w, h, 1.0f);
    g_mode(G_PAINT);
    o_fit(x + w * 0.5f, y + (h - sz) * 0.5f, txt, sz, w - 6.0f, 0.0f, 1);
    g_mode(G_MAX);
}

/* ---- Zone 3: DT-SMP Waveform Trim Canvas ---------------------------------------------- */
static void draw_dtsmp_canvas(const Vis *vis, const SeqTrack *tr, int active_trk)
{
    int sid = tr->algo < SMP_COUNT ? (int)tr->algo : 0;
    const uint8_t *wv = dtsmp_sample_wave(sid);
    int is_scw = dtsmp_sample_is_scw(sid);
    f32 bx = 6.0f, by = 64.0f, bw = 228.0f, bh = 112.0f;
    f32 cy = by + bh * 0.5f, hh = 46.0f;
    f32 start_f = clampf((f32)tr->strip.src[1] * 0.01f, 0.0f, 0.95f);
    int loop_on = is_scw || tr->strip.src[2] >= 91u;
    f32 len_f = loop_on ? 1.0f : clampf(0.05f + 0.95f * ((f32)tr->strip.src[2] / 89.0f), 0.05f, 1.0f);
    f32 sx = bx + 4.0f + start_f * (bw - 8.0f);
    f32 ex = bx + 4.0f + minf(1.0f, start_f + (1.0f - start_f) * len_f) * (bw - 8.0f);
    char hdr[24], meta[16], *p;
    int col, i;

    /* Sample index + name header (y = 48) */
    p = hdr;
    if (sid + 1 < 100) *p++ = '0';
    if (sid + 1 < 10)  *p++ = '0';
    p = o_puti(p, sid + 1);
    p = o_puts(p, " ");
    o_puts(p, dtsmp_sample_name(sid));
    o_fit(8.0f, 48.0f, hdr, 10.5f, 148.0f, 0.96f, 0);

    if (is_scw) {
        o_puts(meta, "SCW LOOP");
    } else {
        uint8_t cat = dtsmp_sample_cat(sid);
        p = o_puts(meta, smp_cat_name[cat < SMP_CAT_COUNT ? cat : 0]);
        o_puts(p, (cat == SMP_CAT_CH || cat == SMP_CAT_OH || cat == SMP_CAT_CYM) ? " 29K" : " 22K");
    }
    o_fit(232.0f, 49.0f, meta, 9.0f, 78.0f, 0.72f, 2);

    /* Framed waveform box + centerline */
    o_box(bx, by, bw, bh, 1.0f, 0.36f);
    g_rect(bx + 2.0f, cy, bw - 4.0f, 1.0f, 0.18f);

    /* 110 interpolated peak columns (2 px pitch) -> crisp Elektron OLED silhouette in <0.15 ms */
    for (col = 0; col < 110; col++) {
        f32 fx = (f32)col * ((f32)(SMP_WAVE_COLS - 1u) / 109.0f);
        int i0 = (int)fx;
        int i1 = i0 + 1 < (int)SMP_WAVE_COLS ? i0 + 1 : (int)SMP_WAVE_COLS - 1;
        f32 frac = fx - (f32)i0;
        f32 amp = lerpf((f32)wv[i0], (f32)wv[i1], frac) * (1.0f / 255.0f);
        f32 px = bx + 4.0f + (f32)col * 2.0f;
        f32 h = maxf(1.5f, amp * hh);
        int in_win = (px >= sx - 0.5f) && (px <= ex + 0.5f);
        g_vspan((int)px, cy - h, cy + h, in_win ? 0.88f : 0.16f);
    }

    /* START and LEN/LOOP vertical brackets (fast g_rect, zero g_line!) */
    g_rect(sx, by + 3.0f, 2.0f, bh - 6.0f, 1.0f);
    g_rect(sx, by + 3.0f, 6.0f, 2.0f, 1.0f);
    g_rect(sx, by + bh - 5.0f, 6.0f, 2.0f, 1.0f);
    if (!loop_on) {
        g_rect(ex - 1.0f, by + 3.0f, 2.0f, bh - 6.0f, 0.85f);
        g_rect(ex - 5.0f, by + 3.0f, 6.0f, 2.0f, 0.85f);
        g_rect(ex - 5.0f, by + bh - 5.0f, 6.0f, 2.0f, 0.85f);
    } else if (!is_scw) {
        g_mode(G_PAINT);
        g_rect(bx + bw - 36.0f, by + 3.0f, 33.0f, 13.0f, 0.0f);
        g_mode(G_MAX);
        o_fit(bx + bw - 6.0f, by + 6.0f, "LOOP", 8.0f, 30.0f, 0.90f, 2);
    }

    /* Live playhead tick for active track (clamped cleanly inside [sx, ex]) */
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].on && vis->v[i].trk == (uint8_t)active_trk) {
            f32 px = clampf(bx + 4.0f + clampf(vis->v[i].progress, 0.0f, 1.0f) * (bw - 8.0f), sx, ex);
            g_rect(px - 1.0f, by + 2.0f, 2.0f, bh - 4.0f, 1.0f);
            g_rect(px - 2.0f, by + 4.0f, 4.0f, 4.0f, 1.0f);
            break;
        }
    }
}

/* ---- Zone 3: Synth/Drum Machine Oscilloscope + Machine Glyph (M1..M8) ----------------- */
static void draw_machine_canvas(const Vis *vis, const SeqTrack *tr)
{
    int inst = tr->inst < NINST ? (int)tr->inst : 0;
    int algo = tr->algo < NALGOS(inst) ? (int)tr->algo : 0;
    f32 bx = 6.0f, sy = 64.0f, sw = 228.0f, sh = 54.0f;
    f32 scy = sy + sh * 0.5f;
    f32 gy = 122.0f, gh = 54.0f;
    int i;

    o_fit(8.0f, 48.0f, h1_algo_name(inst, algo), 10.5f, 154.0f, 0.96f, 0);
    o_fit(232.0f, 49.0f, tr->drum_bus ? "DRUM" : "SYNTH", 9.0f, 64.0f, 0.62f, 2);

    /* Upper half: 110-pt live decimated oscilloscope via fast g_vspan (~12x faster than g_line!) */
    o_box(bx, sy, sw, sh, 1.0f, 0.34f);
    g_rect(bx + 2.0f, scy, sw - 4.0f, 1.0f, 0.16f);
    if (vis->scope) {
        f32 py = scy;
        for (i = 0; i < 110; i++) {
            int idx = (vis->scope_pos + i * 4) & (SCOPE_N - 1);
            int x = (int)(bx + 4.0f) + i * 2;
            f32 y = scy - clampf(vis->scope[idx] * 1.4f, -1.0f, 1.0f) * (sh * 0.44f);
            f32 ya = (i > 0 && py < y) ? py : y;
            f32 yb = (i > 0 && py > y) ? py : y;
            g_vspan(x, ya - 0.8f, yb + 0.8f, 0.92f);
            g_vspan(x + 1, y - 0.6f, y + 0.6f, 0.85f);
            py = y;
        }
    }

    /* Lower half: machine-specific Elektron vector glyph */
    o_box(bx, gy, sw, gh, 1.0f, 0.28f);
    if (inst == MACH_BD_ANALOG) {
        /* Pitch sweep curve via fast g_vspan */
        f32 py = gy + 10.0f;
        for (i = 0; i < 100; i++) {
            f32 u = (f32)i * (1.0f / 99.0f);
            int x = (int)(bx + 14.0f) + i * 2;
            f32 y = gy + gh - 8.0f - (gh - 18.0f) * exp2fx(-u * (2.5f + vis->k[1] * 4.0f));
            f32 ya = (i > 0 && py < y) ? py : y;
            f32 yb = (i > 0 && py > y) ? py : y;
            g_vspan(x, ya - 0.9f, yb + 0.9f, 0.90f);
            g_vspan(x + 1, y - 0.7f, y + 0.7f, 0.85f);
            py = y;
        }
    } else if (inst == MACH_FM_4OP) {
        /* 4-Operator FM routing boxes */
        for (i = 0; i < 4; i++) {
            f32 ox = bx + 18.0f + (f32)i * 52.0f;
            char lb[4] = {'O', 'P', (char)('1' + i), 0};
            o_box(ox, gy + 14.0f, 36.0f, 26.0f, 1.0f, 0.85f);
            o_fit(ox + 18.0f, gy + 22.0f, lb, 9.0f, 30.0f, 0.90f, 1);
            if (i < 3) g_rect(ox + 36.0f, gy + 26.0f, 16.0f, 2.0f, 0.65f);
        }
    } else if (inst == MACH_DUB_CHORD) {
        /* 4-note chord voicing bars */
        static const f32 H[4] = {0.9f, 0.72f, 0.58f, 0.42f};
        for (i = 0; i < 4; i++) {
            f32 cx = bx + 28.0f + (f32)i * 48.0f;
            f32 bh = (gh - 16.0f) * H[i] * (0.5f + 0.5f * vis->k[0]);
            g_rect(cx, gy + gh - 8.0f - bh, 26.0f, bh, 0.80f);
        }
    } else {
        /* Generic harmonic spectrum bars (SD/HH/303/VA/WAVE-SCW) */
        for (i = 0; i < 16; i++) {
            f32 u = (f32)i * (1.0f / 15.0f);
            f32 mag = sat((1.0f - u * (0.85f - 0.5f * vis->k[0])) * (0.4f + 0.6f * absf(cos_turns(u * 2.5f + vis->k[1]))));
            f32 bh = maxf(3.0f, mag * (gh - 14.0f));
            g_rect(bx + 12.0f + (f32)i * 13.0f, gy + gh - 7.0f - bh, 8.0f, bh, 0.78f);
        }
    }
}

/* ---- Main 4-Zone Elektron OLED Dashboard (HOME) --------------------------------------- */
SMALL void ui_draw_oled_dashboard(const Vis *vis, int active_trk, int chromatic)
{
    uint8_t p_idx = seq_playing() ? seq_cur_pat() : ui_seq_pat();
    const SeqPat *pat = seq_live_pat(p_idx);
    int t = (active_trk >= 0 && active_trk < SQ_NTRK) ? active_trk : 0;
    const SeqTrack *tr = &pat->trk[t];
    const InstDef *def = insts[tr->inst < NINST ? tr->inst : 0];
    char buf[24], *p;
    int i;

    /* Zone 1 (y = 0..24): Inverted Track/Machine Pill + Tempo + PAT/CHRM badge */
    p = o_puts(buf, "T");
    p = o_puti(p, t + 1);
    p = o_puts(p, " ");
    o_puts(p, def->name);
    o_inv_pill(4.0f, 3.0f, 96.0f, 17.0f, buf, 10.0f);

    p = o_puti(buf, st.glo[0]);
    o_puts(p, " BPM");
    o_fit(140.0f, 6.0f, buf, 10.5f, 62.0f, 0.90f, 1);
    if (seq_playing() && vis->beat < 0.25f)
        g_disc(107.0f, 11.5f, 2.8f, 1.0f);

    if (chromatic) {
        o_inv_pill(184.0f, 3.0f, 52.0f, 17.0f, "CHRM", 10.0f);
    } else {
        p = o_puts(buf, "PAT ");
        *p++ = (char)('A' + (p_idx & 3u));
        *p = 0;
        o_box(184.0f, 3.0f, 52.0f, 17.0f, 1.2f, 0.80f);
        o_fit(210.0f, 6.5f, buf, 10.0f, 46.0f, 0.92f, 1);
    }
    g_rect(4.0f, 23.0f, 232.0f, 1.0f, 0.28f);

    /* Zone 2 (y = 25..44): 8-Track Telemetry Boxes [1..8] + Sidechain GR Meter */
    for (i = 0; i < SQ_NTRK; i++) {
        f32 x = 5.0f + (f32)i * 23.5f;
        char num[2] = {(char)('1' + i), 0};
        int firing = ui_seq_act(i) > 0;
        int muted = pat->trk[i].mute != 0;
        int picked = (i == t);
        if (firing && !muted) {
            g_rect(x, 26.0f, 20.0f, 15.0f, 0.90f);
            g_mode(G_PAINT);
            g_text(x + 10.0f, 29.0f, num, 9.5f, 1.4f, 0.0f, 1);
            g_mode(G_MAX);
        } else if (muted) {
            o_box(x, 26.0f, 20.0f, 15.0f, 1.0f, picked ? 0.65f : 0.22f);
            g_disc(x + 10.0f, 33.5f, 2.0f, picked ? 0.70f : 0.32f);
        } else {
            o_box(x, 26.0f, 20.0f, 15.0f, picked ? 1.8f : 1.0f, picked ? 1.0f : 0.42f);
            g_text(x + 10.0f, 29.0f, num, 9.5f, 1.35f, picked ? 1.0f : 0.65f, 1);
        }
    }
    /* Right-edge Sidechain GR meter */
    g_text(198.0f, 29.0f, "GR", 8.0f, 1.15f, 0.62f, 0);
    o_box(214.0f, 27.0f, 21.0f, 13.0f, 1.0f, 0.42f);
    {
        f32 gr_amt = clampf(1.0f - vis->sc_gr, 0.0f, 1.0f);
        if (gr_amt > 0.01f)
            g_rect(216.0f, 29.0f, 17.0f * gr_amt, 9.0f, 0.95f);
    }
    g_rect(4.0f, 44.0f, 232.0f, 1.0f, 0.26f);

    /* Zone 3 (y = 45..182): Context-Adaptive Waveform / Machine Canvas */
    if (tr->inst == MACH_DT_SMP)
        draw_dtsmp_canvas(vis, tr, t);
    else
        draw_machine_canvas(vis, tr);

    /* Zone 4 (y = 183..239): 4-Encoder Elektron Strip (K1..K4) */
    g_rect(4.0f, 184.0f, 232.0f, 1.0f, 0.34f);
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 bx0 = cx - 24.0f;
        int v = tr->strip.src[i];
        f32 frac = (f32)v * 0.01f;
        g_rect(bx0, 190.0f, 48.0f, 2.0f, 0.28f);
        if (tr->inst == MACH_DT_SMP && i == 0) {
            /* Bipolar TUNE bar from center */
            f32 mid = bx0 + 24.0f;
            f32 ex_b = bx0 + 48.0f * frac;
            int st_v = ((v - 50) * 24 + (v >= 50 ? 25 : -25)) / 50;
            g_rect(mid - 0.5f, 188.0f, 1.5f, 6.0f, 0.65f);
            if (ex_b >= mid) g_rect(mid, 189.0f, maxf(1.5f, ex_b - mid), 4.0f, 1.0f);
            else             g_rect(ex_b, 189.0f, maxf(1.5f, mid - ex_b), 4.0f, 1.0f);
            p = buf;
            if (st_v > 0) *p++ = '+';
            o_puti(p, st_v);
        } else {
            if (frac > 0.01f) g_rect(bx0, 189.0f, 48.0f * frac, 4.0f, 1.0f);
            if (tr->inst == MACH_DT_SMP && i == 2 && (v >= 91 || dtsmp_sample_is_scw(tr->algo)))
                o_puts(buf, "LOOP");
            else
                o_puti(buf, v);
        }
        o_fit(cx, 199.0f, def->knob[i], 9.5f, 52.0f, 0.68f, 1);
        o_fit(cx, 217.0f, buf, 14.0f, 50.0f, 1.0f, 1);
    }
}

/* ---- Zone 3 Graphic Canvas for FLTR | AMP (ENV 2-Pill Page) --------------------------- */
SMALL void ui_draw_fltr_amp_canvas(const TrackStrip *ts, int tab, f32 intro)
{
    f32 fa = (tab == 0 ? 1.0f : 0.42f) * intro;
    f32 aa = (tab == 1 ? 1.0f : 0.42f) * intro;
    f32 fx = 8.0f, fy = 52.0f, fw = 120.0f, fh = 122.0f;
    f32 ax = 136.0f, ay = 52.0f, aw = 96.0f, ah = 122.0f;
    f32 cut = (f32)ts->flt[0] * 0.01f;
    f32 res = (f32)ts->flt[1] * 0.01f;
    f32 fenv = ((f32)ts->flt[2] - 50.0f) * 0.02f;
    int ftype = ts->flt[3] < FLT_NTYPES ? ts->flt[3] : FLT_LP2;
    int i;

    /* Left: Live ZDF SVF Frequency Response Curve (fast g_vspan, zero g_line!) */
    o_box(fx, fy, fw, fh, 1.0f, 0.30f * fa);
    {
        f32 py = fy + fh - 16.0f;
        f32 base_y = fy + 44.0f, floor_y = fy + fh - 8.0f;
        for (i = 0; i <= 55; i++) {
            f32 u = (f32)i * (1.0f / 55.0f);
            int x = (int)(fx + 4.0f) + i * 2;
            f32 resp = 0.0f, d, peak;
            if (ftype == FLT_DJ) {
                f32 dc = cut < 0.5f ? cut * 2.0f : (cut - 0.5f) * 2.0f;
                if (cut < 0.48f) {
                    d = u - dc;
                    resp = d <= 0.0f ? 0.65f : 0.65f / (1.0f + d * d * 28.0f);
                } else if (cut > 0.52f) {
                    d = dc - u;
                    resp = d <= 0.0f ? 0.65f : 0.65f / (1.0f + d * d * 28.0f);
                } else {
                    resp = 0.65f;
                }
            } else if (ftype == FLT_HP2) {
                d = cut - u;
                resp = d <= 0.0f ? 0.65f : 0.65f / (1.0f + d * d * 32.0f);
            } else if (ftype == FLT_BP) {
                d = absf(u - cut);
                resp = 0.72f / (1.0f + d * d * 48.0f);
            } else { /* LP2 / LP4 */
                f32 slope = ftype == FLT_LP4 ? 72.0f : 28.0f;
                d = u - cut;
                resp = d <= 0.0f ? 0.65f : 0.65f / (1.0f + d * d * slope);
            }
            d = absf(u - (ftype == FLT_DJ ? (cut < 0.5f ? cut * 2.0f : (cut - 0.5f) * 2.0f) : cut));
            peak = res * 0.42f / (1.0f + d * d * 180.0f);
            {
                f32 y = lerpf(floor_y, base_y - 26.0f, clampf(resp + peak, 0.0f, 1.0f));
                f32 ya = (i > 0 && py < y) ? py : y;
                f32 yb = (i > 0 && py > y) ? py : y;
                g_vspan(x, ya - 1.0f, yb + 1.0f, fa);
                g_vspan(x + 1, y - 0.8f, y + 0.8f, fa);
                py = y;
            }
        }
        /* Cutoff vertical tick + filter env sweep bar */
        {
            f32 cx = fx + 4.0f + cut * (fw - 8.0f);
            g_rect(cx, fy + 6.0f, 1.0f, fh - 12.0f, 0.45f * fa);
            if (absf(fenv) > 0.04f) {
                f32 tx = clampf(cx + fenv * 34.0f, fx + 6.0f, fx + fw - 6.0f);
                f32 x0 = cx < tx ? cx : tx;
                g_rect(x0, fy + 15.0f, absf(tx - cx) + 1.0f, 2.0f, fa);
                g_rect(tx - 2.0f, fy + 14.0f, 4.0f, 4.0f, fa);
            }
        }
    }

    /* Right: Graphic Attack / Decay / Release Envelope + Drive Bar */
    o_box(ax, ay, aw, ah - 22.0f, 1.0f, 0.30f * aa);
    {
        f32 atk = (f32)ts->amp[0] * 0.01f;
        f32 dec = (f32)ts->amp[1] * 0.01f;
        f32 rel = (f32)ts->amp[2] * 0.01f;
        f32 drv = (f32)ts->amp[3] * 0.01f;
        f32 x0 = ax + 6.0f, ybot = ay + ah - 28.0f, ytop = ay + 12.0f;
        f32 x1 = x0 + 4.0f + atk * 24.0f;
        f32 x2 = x1 + 8.0f + dec * 30.0f;
        f32 y2 = ts->amp[1] >= 95u ? ytop : ybot;
        f32 x3 = minf(ax + aw - 6.0f, x2 + 6.0f + rel * 20.0f);
        g_line(x0, ybot, x1, ytop, 2.0f, aa);
        g_line(x1, ytop, x2, y2, 2.0f, aa);
        if (ts->amp[1] >= 95u)
            g_line(x2, y2, x3, ybot, 2.0f, aa);
        g_disc(x1, ytop, 2.5f, aa);
        /* Drive meter bar below envelope box */
        g_text(ax, ay + ah - 15.0f, "DRV", 8.5f, 1.2f, 0.72f * aa, 0);
        o_box(ax + 26.0f, ay + ah - 15.0f, aw - 26.0f, 11.0f, 1.0f, 0.45f * aa);
        if (drv > 0.01f)
            g_rect(ax + 28.0f, ay + ah - 13.0f, (aw - 30.0f) * drv, 7.0f, aa);
    }
}

/* ---- Zone 3 Animated Waveform Canvas for LFO Page ------------------------------------- */
SMALL void ui_draw_lfo_canvas(const TrackStrip *ts, f32 lfo_ph, f32 lfo_val, f32 intro)
{
    static const char *const LMODE_NM[LFO_NMODES] = {"FREE", "TRIG", "ONE"};
    f32 bx = 8.0f, by = 52.0f, bw = 224.0f, bh = 92.0f;
    f32 cy = by + bh * 0.5f;
    f32 depth = ((f32)ts->lfo[2] - 50.0f) * 0.02f;
    int wave = ts->lfo[0];
    int mode = ts->lfo_mode < LFO_NMODES ? ts->lfo_mode : 0;
    f32 py = cy;
    int i;
    (void)lfo_val;

    o_box(bx, by, bw, bh, 1.0f, 0.34f * intro);
    g_rect(bx + 2.0f, cy, bw - 4.0f, 1.0f, 0.18f * intro);
    o_inv_pill(bx + bw - 48.0f, by + 5.0f, 43.0f, 14.0f, LMODE_NM[mode], 8.5f);

    for (i = 0; i <= 105; i++) {
        f32 p = (f32)i * (1.0f / 105.0f);
        f32 v;
        int x = (int)(bx + 6.0f) + i * 2;
        f32 y, ya, yb;
        switch (wave) {
        case 1: v = 4.0f * absf(p - 0.5f) - 1.0f; break;
        case 2: v = 1.0f - 2.0f * p; break;
        case 3: v = p < 0.5f ? 1.0f : -1.0f; break;
        case 4: v = ((i / 12) & 1) ? 0.7f : -0.55f; break;
        case 5: v = sin_turns(p) * 0.6f + sin_turns(p * 2.3f + 0.2f) * 0.35f; break;
        default: v = sin_turns(p); break;
        }
        y = cy - v * (bh * 0.38f) * (absf(depth) < 0.08f ? 0.30f : clampf(depth, -1.0f, 1.0f));
        ya = (i > 0 && py < y) ? py : y;
        yb = (i > 0 && py > y) ? py : y;
        g_vspan(x, ya - 1.0f, yb + 1.0f, intro);
        g_vspan(x + 1, y - 0.8f, y + 0.8f, intro);
        py = y;
    }
    /* Moving phase cursor */
    {
        f32 mp = clampf(lfo_ph, 0.0f, 1.0f);
        f32 dx = bx + 6.0f + mp * (bw - 12.0f);
        f32 dy = cy - clampf(lfo_val, -1.0f, 1.0f) * (bh * 0.38f);
        g_rect(dx, by + 4.0f, 1.0f, bh - 8.0f, 0.45f * intro);
        g_rect(dx - 3.0f, dy - 3.0f, 6.0f, 6.0f, intro);
    }

    /* Bipolar depth meter bar below box (y = 152..172) */
    g_text(8.0f, 157.0f, "DEPTH", 9.0f, 1.25f, 0.70f * intro, 0);
    o_box(60.0f, 155.0f, 172.0f, 14.0f, 1.0f, 0.40f * intro);
    g_rect(146.0f, 155.0f, 1.5f, 14.0f, 0.65f * intro);
    if (absf(depth) > 0.01f) {
        f32 w = absf(depth) * 82.0f;
        f32 sx = depth >= 0.0f ? 146.0f : 146.0f - w;
        g_rect(sx, 157.0f, w, 10.0f, intro);
    }
}
