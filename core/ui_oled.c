/* BOB-OS V08 — 240x240 Monochrome Elektron OLED Dashboard & Dense 1-px Canvases (core/ui_oled.c).
 * Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *
 * Proposal A + Milestone 2.3 Visual Architecture:
 *  - pal[0] == 0x0000 pure black background, single-ink monochrome intensities.
 *  - ZERO unsupported stroke-font glyphs ('[', ']', '*' never emitted).
 *  - Unified Zone-2 divider strictly at y = 44.0f (zero jump when toasts appear/fade).
 *  - Header flash pulse replaces redundant M3/M4/EDIT+M3 toasts.
 *  - Taller animated 1..8 live VU/envelope track boxes (driven by Vis.trk_lvl[]).
 *  - Dense 1-px shaded curves for DT-SMP, BD-ANLG, SD-CLAP, HH-METL, FLTR | AMP, and LFO. */
#include "internal.h"
#include "seq.h"
#include "ui_seq.h"

/* Header pulse animation (0.28 s highlight on track/sample/machine switch) */
static f32 hdr_pulse_t = 9.0f;
/* Crisp critically-damped FLTR | AMP curve states (zero sluggish tail lag!) */
static f32 fa_cut = 1.0f, fa_res, fa_fenv;
static f32 fa_atk, fa_dec = 0.8f, fa_rel = 0.2f;
static f32 scope_ag = 2.4f;
static uint8_t fa_init;

static void o_track(f32 *cur, f32 tgt, f32 dt)
{
    f32 d = tgt - *cur;
    if (absf(d) < 0.004f) *cur = tgt;
    else *cur += d * minf(1.0f, dt * 44.0f);
}

/* Zero-crossing-triggered, auto-scaled live oscilloscope (kills 60 Hz SCW aliasing & shows hats clearly!) */
static void draw_scope_zc(const Vis *vis, f32 bx, f32 sy, f32 sw, f32 sh, f32 alpha)
{
    f32 scy = sy + sh * 0.5f;
    f32 pk = 0.0f, gain, py = scy;
    int start, i, cols = (int)sw - 8;
    if (!vis->scope || cols <= 4) return;
    if (cols > 220) cols = 220;
    /* Find rising zero-crossing in first half of ring buffer so periodic synths lock rock-steady! */
    start = vis->scope_pos;
    for (i = 0; i < 200; i++) {
        int i0 = (vis->scope_pos + i) & (SCOPE_N - 1);
        int i1 = (i0 + 1) & (SCOPE_N - 1);
        f32 a = vis->scope[i0], b = vis->scope[i1];
        if (absf(a) > pk) pk = absf(a);
        if (start == vis->scope_pos && a <= 0.0f && b > 0.002f)
            start = i1;
    }
    for (i = 0; i < cols; i++) {
        f32 v = absf(vis->scope[(start + i) & (SCOPE_N - 1)]);
        if (v > pk) pk = v;
    }
    {
        f32 tgt_g = pk > 0.015f ? clampf(0.72f / pk, 1.6f, 4.6f) : 2.2f;
        scope_ag += (tgt_g - scope_ag) * (tgt_g < scope_ag ? 0.35f : 0.12f);
        gain = scope_ag;
    }
    for (i = 0; i < cols; i++) {
        int idx = (start + i) & (SCOPE_N - 1);
        int x = (int)(bx + 4.0f) + i;
        f32 y = scy - clampf(vis->scope[idx] * gain, -1.0f, 1.0f) * (sh * 0.44f);
        f32 ya = (i > 0 && py < y) ? py : y;
        f32 yb = (i > 0 && py > y) ? py : y;
        g_vspan(x, ya - 0.75f, yb + 0.75f, alpha);
        py = y;
    }
}

SMALL void ui_oled_pulse_hdr(void) { hdr_pulse_t = 0.0f; }
SMALL void ui_oled_tick_pulse(f32 dt)
{
    if (hdr_pulse_t < 2.0f) hdr_pulse_t += dt;
}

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
    g_text(cx, y, s, sz, maxf(1.25f, sz * 0.135f), a, align);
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

/* Inverted high-contrast Elektron pill badge */
static void o_inv_pill(f32 x, f32 y, f32 w, f32 h, const char *txt, f32 sz)
{
    g_mode(G_MAX);
    g_rect(x, y, w, h, 1.0f);
    g_mode(G_PAINT);
    o_fit(x + w * 0.5f, y + (h - sz) * 0.5f, txt, sz, w - 6.0f, 0.0f, 1);
    g_mode(G_MAX);
}

/* ---- Zone 3: DT-SMP Dense 1-px Waveform Trim Canvas ----------------------------------- */
static void draw_dtsmp_canvas(const Vis *vis, const SeqTrack *tr, int active_trk, f32 pulse)
{
    int sid = tr->algo < SMP_COUNT ? (int)tr->algo : 0;
    const uint8_t *wv = dtsmp_sample_wave(sid);
    int is_scw = dtsmp_sample_is_scw(sid);
    f32 bx = 6.0f, by = 66.0f, bw = 228.0f, bh = 110.0f;
    f32 cy = by + bh * 0.5f, hh = 46.0f;
    /* Exact 1:1 match with mach_dtsmp.c: START 0..100 -> 0..95%, LEN 0..99 -> 5%..100%, 100 = LOOP */
    f32 start_f = clampf((f32)tr->strip.src[1] * 0.0095f, 0.0f, 0.95f);
    int loop_on = is_scw || tr->strip.src[2] >= 100u;
    f32 len_f = loop_on ? 1.0f : clampf(0.05f + 0.95f * ((f32)tr->strip.src[2] * (1.0f / 99.0f)), 0.05f, 1.0f);
    f32 sx = bx + 4.0f + start_f * (bw - 8.0f);
    f32 ex = bx + 4.0f + minf(1.0f, start_f + (1.0f - start_f) * len_f) * (bw - 8.0f);
    char hdr[24], meta[16], *p;
    int col, i;

    /* Sample index + name header (y = 47..63), pulses inverted briefly on M4/M3 change */
    p = hdr;
    if (sid + 1 < 100) *p++ = '0';
    if (sid + 1 < 10)  *p++ = '0';
    p = o_puti(p, sid + 1);
    p = o_puts(p, " ");
    o_puts(p, dtsmp_sample_name(sid));
    if (pulse > 0.15f) {
        g_rect(6.0f, 46.0f, 156.0f, 17.0f, pulse * 0.92f);
        g_mode(G_PAINT);
        o_fit(10.0f, 48.5f, hdr, 12.0f, 148.0f, 0.0f, 0);
        g_mode(G_MAX);
    } else {
        o_fit(8.0f, 48.0f, hdr, 12.0f, 152.0f, 0.98f, 0);
    }

    if (is_scw) {
        o_puts(meta, "SCW LOOP");
    } else {
        uint8_t cat = dtsmp_sample_cat(sid);
        p = o_puts(meta, smp_cat_name[cat < SMP_CAT_COUNT ? cat : 0]);
        o_puts(p, (cat == SMP_CAT_CH || cat == SMP_CAT_OH || cat == SMP_CAT_CYM) ? " 29K" : " 22K");
    }
    o_fit(232.0f, 49.5f, meta, 9.5f, 74.0f, 0.72f, 2);

    /* Framed waveform box + centerline */
    o_box(bx, by, bw, bh, 1.0f, 0.38f);
    g_rect(bx + 2.0f, cy, bw - 4.0f, 1.0f, 0.18f);

    /* Dense 220-col 1-px interpolated peak silhouette (<0.22 ms via g_vspan) */
    for (col = 0; col < 220; col++) {
        f32 fx = (f32)col * ((f32)(SMP_WAVE_COLS - 1u) / 219.0f);
        int i0 = (int)fx;
        int i1 = i0 + 1 < (int)SMP_WAVE_COLS ? i0 + 1 : (int)SMP_WAVE_COLS - 1;
        f32 frac = fx - (f32)i0;
        f32 amp = lerpf((f32)wv[i0], (f32)wv[i1], frac) * (1.0f / 255.0f);
        f32 px = bx + 4.0f + (f32)col;
        f32 h = maxf(1.2f, amp * hh);
        int in_win = (px >= sx - 0.5f) && (px <= ex + 0.5f);
        g_vspan((int)px, cy - h, cy + h, in_win ? 0.88f : 0.16f);
    }

    /* START and LEN/LOOP vertical brackets */
    g_rect(sx, by + 3.0f, 2.0f, bh - 6.0f, 1.0f);
    g_rect(sx, by + 3.0f, 6.0f, 2.0f, 1.0f);
    g_rect(sx, by + bh - 5.0f, 6.0f, 2.0f, 1.0f);
    if (!loop_on) {
        g_rect(ex - 1.0f, by + 3.0f, 2.0f, bh - 6.0f, 0.88f);
        g_rect(ex - 5.0f, by + 3.0f, 6.0f, 2.0f, 0.88f);
        g_rect(ex - 5.0f, by + bh - 5.0f, 6.0f, 2.0f, 0.88f);
    } else if (!is_scw) {
        g_mode(G_PAINT);
        g_rect(bx + bw - 38.0f, by + 3.0f, 35.0f, 14.0f, 0.0f);
        g_mode(G_MAX);
        o_fit(bx + bw - 6.0f, by + 6.0f, "LOOP", 8.5f, 32.0f, 0.94f, 2);
    }

    /* Live playhead tick for ADPCM samples; zero-crossing live scope overlay for SCWs (kills 60 Hz strobe aliasing!) */
    if (is_scw) {
        int any_on = 0;
        for (i = 0; i < NVOICE; i++)
            if (vis->v[i].on && vis->v[i].trk == (uint8_t)active_trk) { any_on = 1; break; }
        if (any_on)
            draw_scope_zc(vis, bx, by + 10.0f, bw, bh - 20.0f, 1.0f);
    } else {
        for (i = 0; i < NVOICE; i++) {
            if (vis->v[i].on && vis->v[i].trk == (uint8_t)active_trk) {
                f32 px = clampf(bx + 4.0f + clampf(vis->v[i].progress, 0.0f, 1.0f) * (bw - 8.0f), sx, ex);
                g_rect(px - 1.0f, by + 2.0f, 2.0f, bh - 4.0f, 1.0f);
                g_rect(px - 2.0f, by + 4.0f, 4.0f, 4.0f, 1.0f);
                break;
            }
        }
    }
}

/* ---- Zone 3: Synth & Drum Synth Dense 1-px Oscilloscope + Machine Canvas (M1..M8) ----- */
static void draw_machine_canvas(const Vis *vis, const SeqTrack *tr, f32 pulse)
{
    int inst = tr->inst < NINST ? (int)tr->inst : 0;
    int algo = tr->algo < NALGOS(inst) ? (int)tr->algo : 0;
    f32 bx = 6.0f, sy = 66.0f, sw = 228.0f, sh = 52.0f;
    f32 scy = sy + sh * 0.5f;
    f32 gy = 122.0f, gh = 54.0f;
    const char *anm = h1_algo_name(inst, algo);
    int i;

    if (pulse > 0.15f) {
        g_rect(6.0f, 46.0f, 162.0f, 17.0f, pulse * 0.92f);
        g_mode(G_PAINT);
        o_fit(10.0f, 48.5f, anm, 12.0f, 154.0f, 0.0f, 0);
        g_mode(G_MAX);
    } else {
        o_fit(8.0f, 48.0f, anm, 12.0f, 158.0f, 0.98f, 0);
    }
    o_fit(232.0f, 49.5f, tr->drum_bus ? "DRUM" : "SYNTH", 9.5f, 64.0f, 0.68f, 2);

    /* Upper half: 220-col 1-px zero-crossing auto-scaled live oscilloscope */
    o_box(bx, sy, sw, sh, 1.0f, 0.36f);
    g_rect(bx + 2.0f, scy, sw - 4.0f, 1.0f, 0.16f);
    draw_scope_zc(vis, bx, sy, sw, sh, 0.96f);

    /* Lower half: Milestone 2+3 All-9-Machine Elektron vector visuals */
    o_box(bx, gy, sw, gh, 1.0f, 0.30f);
    if (inst == MACH_BD_ANALOG) {
        f32 py = gy + 8.0f, flr = gy + gh - 5.0f;
        f32 swp = vis->k[1], clk = vis->k[2], dec = vis->k[3];
        for (i = 0; i < 216; i++) {
            f32 u = (f32)i * (1.0f / 215.0f);
            int x = (int)(bx + 6.0f) + i;
            f32 pdrop = exp2fx(-u * (1.8f + (1.0f - dec) * 3.5f)) * (0.35f + 0.65f * swp);
            f32 snap = (i < 12) ? clk * 0.35f * (1.0f - (f32)i * (1.0f / 12.0f)) : 0.0f;
            f32 h = clampf(pdrop + snap, 0.0f, 1.0f) * (gh - 12.0f);
            f32 y = flr - h;
            f32 ya = (i > 0 && py < y) ? py : y;
            f32 yb = (i > 0 && py > y) ? py : y;
            if (h > 1.0f) g_vspan(x, y, flr, 0.16f);
            g_vspan(x, ya - 0.9f, yb + 0.9f, 0.94f);
            py = y;
        }
    } else if (inst == MACH_SD_CLAP) {
        /* 4-tap 909 / 3-tap 808 handclap burst envelope (only on actual CLAP modes 3 & 4!) or dual-modal snare */
        int is_clap = (algo == 3 || algo == 4);
        int ntaps = (algo == 4) ? 3 : 4;
        f32 flr = gy + gh - 5.0f;
        if (is_clap) {
            f32 sp = 14.0f + vis->k[1] * 16.0f;
            for (i = 0; i < 216; i++) {
                int x = (int)(bx + 6.0f) + i;
                f32 env = 0.0f;
                int t1 = (int)sp, t2 = (int)(sp * 2.0f), t3 = (int)(sp * 3.0f);
                if (i < t1)                         env = exp2fx(-(f32)i * 0.22f);
                else if (i < t2)                    env = exp2fx(-(f32)(i - t1) * 0.22f);
                else if (ntaps == 4 && i < t3)      env = exp2fx(-(f32)(i - t2) * 0.22f);
                else {
                    int base = (ntaps == 4) ? t3 : t2;
                    env = exp2fx(-(f32)(i - base) * (0.012f + (1.0f - vis->k[3]) * 0.065f));
                }
                {
                    f32 h = clampf(env * (0.65f + 0.35f * vis->k[2]), 0.0f, 1.0f) * (gh - 12.0f);
                    int is_pk = (i == 0 || i == t1 || i == t2 || (ntaps == 4 && i == t3));
                    g_vspan(x, flr - h, flr, is_pk ? 1.0f : 0.72f);
                }
            }
        } else {
            f32 py = flr;
            for (i = 0; i < 216; i++) {
                f32 u = (f32)i * (1.0f / 215.0f);
                int x = (int)(bx + 6.0f) + i;
                f32 shell = exp2fx(-u * 8.0f) * (0.7f - 0.3f * vis->k[1]);
                f32 wire = exp2fx(-u * (1.5f + (1.0f - vis->k[3]) * 5.0f)) * vis->k[2] * 0.85f;
                f32 h = clampf(shell + wire, 0.0f, 1.0f) * (gh - 12.0f);
                f32 y = flr - h;
                f32 ya = (i > 0 && py < y) ? py : y;
                f32 yb = (i > 0 && py > y) ? py : y;
                g_vspan(x, y, flr, 0.18f);
                g_vspan(x, ya - 0.8f, yb + 0.8f, 0.92f);
                py = y;
            }
        }
    } else if (inst == MACH_HH_METAL) {
        /* Fully responsive HH-METL visual: K1 TUNE + K2 RATIO move 6 pillars, K3 GRIT grows sidebands, K4 DECAY sweeps shaded tail! */
        static const f32 R6[6] = {0.06f, 0.21f, 0.34f, 0.51f, 0.70f, 0.86f};
        f32 flr = gy + gh - 5.0f, py = gy + 8.0f;
        f32 tune_s = vis->k[0] * 0.22f;
        f32 sp = 0.55f + 0.45f * vis->k[1];
        f32 grit = vis->k[2], dec = vis->k[3];
        /* Shaded K4 DECAY envelope behind metallic pillars */
        for (i = 0; i < 216; i++) {
            f32 u = (f32)i * (1.0f / 215.0f);
            int x = (int)(bx + 6.0f) + i;
            f32 env = exp2fx(-u * (9.5f - 8.2f * dec));
            f32 y = flr - env * (gh - 12.0f);
            f32 ya = (i > 0 && py < y) ? py : y;
            f32 yb = (i > 0 && py > y) ? py : y;
            g_vspan(x, y, flr, 0.16f);
            g_vspan(x, ya - 0.8f, yb + 0.8f, 0.78f);
            py = y;
        }
        /* 6 Metallic pillars + K3 GRIT sideband bars */
        for (i = 0; i < 6; i++) {
            f32 u = clampf(0.04f + tune_s + R6[i] * sp * 0.74f, 0.04f, 0.92f);
            f32 cx = bx + 8.0f + u * (sw - 28.0f);
            f32 h = maxf(6.0f, (gh - 12.0f) * (0.28f + 0.72f * ((i & 1) ? grit : (0.35f + 0.65f * dec))));
            g_rect(cx, flr - h, 10.0f, h, 0.94f);
            if (grit > 0.08f) {
                f32 sh_g = (gh - 14.0f) * grit * 0.80f;
                g_rect(cx + 11.0f, flr - sh_g, 3.0f, sh_g, 0.62f);
            }
        }
    } else if (inst == MACH_BASS_303) {
        /* 18 dB Diode (algo 0..3) vs 24 dB Moog (algo 4..7) live ladder response + K4 ENV MOD sweep! */
        f32 cut = vis->k[1], res = vis->k[2], emod = vis->k[3];
        f32 slope = (algo >= 4) ? 68.0f : 32.0f;
        f32 flr = gy + gh - 5.0f, py = flr;
        for (i = 0; i < 216; i++) {
            f32 u = (f32)i * (1.0f / 215.0f);
            int x = (int)(bx + 6.0f) + i;
            f32 d = u - cut;
            f32 lp = d <= 0.0f ? 0.56f : 0.56f / (1.0f + d * d * slope);
            f32 pk = res * 0.44f / (1.0f + d * d * 180.0f);
            f32 y = flr - clampf(lp + pk, 0.0f, 1.0f) * (gh - 10.0f);
            f32 ya = (i > 0 && py < y) ? py : y;
            f32 yb = (i > 0 && py > y) ? py : y;
            g_vspan(x, y, flr, 0.18f);
            g_vspan(x, ya - 0.9f, yb + 0.9f, 0.96f);
            py = y;
        }
        /* K4 ENV MOD sweep arrow from cutoff rightward */
        {
            f32 cx = bx + 6.0f + cut * 214.0f;
            f32 ex = clampf(cx + emod * 92.0f, bx + 8.0f, bx + sw - 8.0f);
            g_rect(cx, gy + 10.0f, maxf(2.0f, ex - cx), 2.0f, 0.95f);
            g_rect(ex - 2.0f, gy + 8.0f, 4.0f, 6.0f, 1.0f);
        }
    } else if (inst == MACH_FM_4OP) {
        /* Digitone 4-Op Routing — distinct visual carrier/modulator topology for all 8 FM algorithms! */
        static const uint8_t CAR_M[NALGO] = {1, 5, 1, 1, 1, 15, 13, 3}; /* bit i = OP(i+1) is carrier */
        static const uint8_t LNK_M[NALGO] = {7, 5, 3, 6, 3,  0,  1, 6}; /* bit i = horizontal link OP(i+1)-OP(i+2) */
        for (i = 0; i < 4; i++) {
            f32 ox = bx + 14.0f + (f32)i * 53.0f;
            char lb[4] = {'O', 'P', (char)('1' + i), 0};
            int is_car = (CAR_M[algo] >> i) & 1;
            f32 fill = is_car ? 0.90f : (i == 1 ? vis->k[1] : (i == 2 ? vis->k[2] : vis->k[3]));
            f32 fh = clampf(fill, 0.08f, 1.0f) * 28.0f;
            g_rect(ox + 2.0f, gy + 41.0f - fh, 34.0f, fh, is_car ? 0.34f : 0.22f);
            o_box(ox, gy + 11.0f, 38.0f, 32.0f, is_car ? 2.0f : 1.0f, is_car ? 1.0f : 0.68f);
            o_fit(ox + 19.0f, gy + 21.0f, lb, 9.5f, 32.0f, 0.95f, 1);
            if (i < 3 && ((LNK_M[algo] >> i) & 1))
                g_rect(ox + 38.0f, gy + 26.0f, 15.0f, 2.0f, 0.85f);
        }
        /* Top feedback/branch bridge for BELL(2), 3M BRASS(3), DX BASS(4), FEEDBACK(7) */
        if (algo == 2 || algo == 3 || algo == 4 || algo == 7)
            g_rect(bx + 33.0f, gy + 6.0f, 160.0f, 1.5f, 0.72f);
    } else if (inst == MACH_VA_POLY) {
        /* Dual Saw/PWM + Detune Spread + Sub + Stereo Juno Chorus Shimmer Bars */
        f32 flr = gy + gh - 5.0f, mid = gy + gh * 0.5f;
        f32 det = vis->k[1] * 14.0f, ch = vis->k[3];
        f32 py = mid;
        for (i = 0; i < 168; i++) {
            f32 p = (f32)i * (3.0f / 168.0f);
            f32 w = fractf(p);
            int x = (int)(bx + 6.0f) + i;
            f32 sw0 = (w < (0.15f + 0.7f * vis->k[0])) ? (1.0f - 2.0f * w) : (2.0f * w - 1.0f);
            f32 y = mid - sw0 * (gh * 0.34f);
            f32 ya = (i > 0 && py < y) ? py : y;
            f32 yb = (i > 0 && py > y) ? py : y;
            g_vspan(x, ya - 0.8f, yb + 0.8f, 0.92f);
            if (det > 1.5f) g_vspan(x, y + det * 0.3f, y + det * 0.3f + 1.2f, 0.42f);
            py = y;
        }
        /* Right meters: SUB (K3) + CHORUS (K4) */
        {
            f32 hs = maxf(3.0f, vis->k[2] * (gh - 12.0f));
            f32 hc = maxf(3.0f, ch * (gh - 12.0f));
            g_rect(bx + 182.0f, flr - hs, 16.0f, hs, 0.82f);
            g_rect(bx + 204.0f, flr - hc, 16.0f, hc, 0.96f);
        }
    } else if (inst == MACH_DUB_CHORD) {
        /* 4 Chord Voicing Pillars (K1 VOICING, K2 WAVE, K3 DETUNE) + K4 LP-BP Morph Indicator */
        f32 flr = gy + gh - 5.0f;
        f32 vshift = vis->k[0], wave = vis->k[1], det = vis->k[2], mrp = vis->k[3];
        for (i = 0; i < 4; i++) {
            f32 cx = bx + 18.0f + (f32)i * 50.0f;
            f32 h = maxf(8.0f, (gh - 12.0f) * clampf(0.32f + 0.55f * ((i == 0 ? 1.0f : (0.5f + 0.5f * vshift))), 0.15f, 1.0f));
            f32 w = 22.0f + det * 12.0f;
            g_rect(cx, flr - h, w, h, 0.30f + 0.65f * (1.0f - wave * 0.4f));
            o_box(cx, flr - h, w, h, 1.2f, 0.94f);
        }
        g_rect(bx + 6.0f + mrp * 204.0f, gy + 5.0f, 12.0f, 4.0f, 1.0f);
    } else {
        /* M8: WAVE-SCW Live Warped & West-Coast Wavefolded Single-Cycle Preview! */
        f32 mid = gy + gh * 0.5f, py = mid;
        f32 pos = vis->k[0], fold = vis->k[1], warp = vis->k[2], sub = vis->k[3];
        f32 wmid = 0.50f - warp * 0.36f;
        for (i = 0; i < 216; i++) {
            f32 p = (f32)i * (1.0f / 215.0f);
            f32 wp = (p < wmid) ? (p * 0.5f / wmid) : (0.5f + (p - wmid) * 0.5f / (1.0f - wmid));
            f32 s = sin_turns(wp) * (1.0f - pos * 0.55f) + sin_turns(wp * (2.0f + pos * 5.0f)) * (0.25f + pos * 0.55f);
            if (fold > 0.02f)
                s = s * (1.0f - fold * 0.65f) + sin_turns(s * (1.0f + fold * 3.5f) * 0.36f) * (fold * 0.85f);
            s += sin_turns(p * 0.5f) * sub * 0.35f;
            {
                int x = (int)(bx + 6.0f) + i;
                f32 y = mid - clampf(s, -1.0f, 1.0f) * (gh * 0.42f);
                f32 ya = (i > 0 && py < y) ? py : y;
                f32 yb = (i > 0 && py > y) ? py : y;
                g_vspan(x, y < mid ? y : mid, y < mid ? mid : y, 0.16f);
                g_vspan(x, ya - 0.9f, yb + 0.9f, 0.96f);
                py = y;
            }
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
    f32 pulse = clampf(1.0f - hdr_pulse_t * (1.0f / 0.28f), 0.0f, 1.0f);
    char buf[24], *p;
    int i;

    /* Zone 1 (y = 0..24): Larger Inverted Track/Machine Pill + BPM + PAT/CHRM badge */
    p = o_puts(buf, "T");
    p = o_puti(p, t + 1);
    p = o_puts(p, " ");
    o_puts(p, def->name);
    o_inv_pill(4.0f, 2.0f, 104.0f, 19.0f, buf, 11.5f);

    p = o_puti(buf, st.glo[0]);
    o_puts(p, " BPM");
    o_fit(146.0f, 5.5f, buf, 11.5f, 64.0f, 0.92f, 1);
    if (seq_playing() && vis->beat < 0.25f)
        g_disc(114.0f, 11.5f, 3.0f, 1.0f);

    if (chromatic) {
        o_inv_pill(184.0f, 2.0f, 52.0f, 19.0f, "CHRM", 10.5f);
    } else {
        p = o_puts(buf, "PAT ");
        *p++ = (char)('A' + (p_idx & 3u));
        *p = 0;
        o_box(184.0f, 2.0f, 52.0f, 19.0f, 1.2f, 0.82f);
        o_fit(210.0f, 6.0f, buf, 10.5f, 46.0f, 0.94f, 1);
    }
    g_rect(4.0f, 23.0f, 232.0f, 1.0f, 0.28f);

    /* Zone 2 (y = 25..44): Taller Animated 1..8 Live VU Track Boxes + Sidechain GR */
    for (i = 0; i < SQ_NTRK; i++) {
        f32 x = 4.0f + (f32)i * 23.5f;
        f32 bx_w = 21.0f, bx_h = 17.0f, by = 25.0f;
        char num[2] = {(char)('1' + i), 0};
        f32 vu = clampf(vis->trk_lvl[i], 0.0f, 1.0f);
        int firing = (ui_seq_act(i) > 0) || (vu > 0.62f);
        int muted = pat->trk[i].mute != 0;
        int picked = (i == t);

        if (muted) {
            o_box(x, by, bx_w, bx_h, picked ? 1.6f : 1.0f, picked ? 0.72f : 0.24f);
            g_disc(x + bx_w * 0.5f, by + bx_h * 0.5f, 2.2f, picked ? 0.78f : 0.34f);
        } else if (firing) {
            g_rect(x, by, bx_w, bx_h, 0.95f);
            g_mode(G_PAINT);
            g_text(x + bx_w * 0.5f, by + 3.5f, num, 10.5f, 1.5f, 0.0f, 1);
            g_mode(G_MAX);
        } else {
            /* Bottom-up live VU level fill inside the track box! */
            if (vu > 0.03f) {
                f32 fh = (bx_h - 4.0f) * vu;
                g_rect(x + 2.0f, by + bx_h - 2.0f - fh, bx_w - 4.0f, fh, 0.42f);
            }
            o_box(x, by, bx_w, bx_h, picked ? 2.0f : 1.0f, picked ? 1.0f : 0.42f);
            g_text(x + bx_w * 0.5f, by + 3.5f, num, 10.5f, 1.45f, picked ? 1.0f : 0.72f, 1);
        }
    }
    /* Right-edge Sidechain GR meter */
    g_text(196.0f, 29.0f, "GR", 8.5f, 1.2f, 0.65f, 0);
    o_box(213.0f, 26.0f, 22.0f, 15.0f, 1.0f, 0.45f);
    {
        f32 gr_amt = clampf(1.0f - vis->sc_gr, 0.0f, 1.0f);
        if (gr_amt > 0.01f)
            g_rect(215.0f, 28.0f, 18.0f * gr_amt, 11.0f, 0.96f);
    }
    g_rect(4.0f, 44.0f, 232.0f, 1.0f, 0.28f);   /* Unified Zone-2 divider strictly at y = 44 */

    /* Zone 3 (y = 45..182): Context-Adaptive Waveform / Machine Canvas */
    if (tr->inst == MACH_DT_SMP)
        draw_dtsmp_canvas(vis, tr, t, pulse);
    else
        draw_machine_canvas(vis, tr, pulse);

    /* Zone 4 (y = 183..239): Larger 4-Encoder Elektron Strip (K1..K4) */
    g_rect(4.0f, 184.0f, 232.0f, 1.0f, 0.36f);
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 bx0 = cx - 25.0f;
        int v = tr->strip.src[i];
        f32 frac = (f32)v * 0.01f;
        g_rect(bx0, 189.0f, 50.0f, 2.0f, 0.28f);
        if (tr->inst == MACH_DT_SMP && i == 0) {
            f32 mid = bx0 + 25.0f;
            f32 ex_b = bx0 + 50.0f * frac;
            int st_v = ((v - 50) * 24 + (v >= 50 ? 25 : -25)) / 50;
            g_rect(mid - 0.5f, 187.0f, 1.5f, 6.0f, 0.65f);
            if (ex_b >= mid) g_rect(mid, 188.0f, maxf(1.5f, ex_b - mid), 4.0f, 1.0f);
            else             g_rect(ex_b, 188.0f, maxf(1.5f, mid - ex_b), 4.0f, 1.0f);
            p = buf;
            if (st_v > 0) *p++ = '+';
            o_puti(p, st_v);
        } else {
            if (frac > 0.01f) g_rect(bx0, 188.0f, 50.0f * frac, 4.0f, 1.0f);
            if (tr->inst == MACH_DT_SMP && i == 2 && (v >= 100 || dtsmp_sample_is_scw(tr->algo)))
                o_puts(buf, "LOOP");
            else if (tr->inst == MACH_DT_SMP && i == 2 && v == 99)
                o_puts(buf, "FULL");
            else
                o_puti(buf, v);
        }
        o_fit(cx, 198.0f, def->knob[i], 10.5f, 54.0f, 0.72f, 1);
        o_fit(cx, 216.0f, buf, 15.5f, 52.0f, 1.0f, 1);
    }
}

/* ---- Zone 3 Dense 1-px Shaded Spring-Smoothed Canvas for FLTR | AMP (ENV 2-Pill) ------ */
SMALL void ui_draw_fltr_amp_canvas(const TrackStrip *ts, int tab, f32 intro, f32 dt)
{
    f32 fa = (tab == 0 ? 1.0f : 0.42f) * intro;
    f32 aa = (tab == 1 ? 1.0f : 0.42f) * intro;
    f32 fx = 6.0f, fy = 52.0f, fw = 124.0f, fh = 124.0f;
    f32 ax = 136.0f, ay = 52.0f, aw = 98.0f, ah = 124.0f;
    f32 t_cut = (f32)ts->flt[0] * 0.01f;
    f32 t_res = (f32)ts->flt[1] * 0.01f;
    f32 t_fenv = ((f32)ts->flt[2] - 50.0f) * 0.02f;
    f32 t_atk = (f32)ts->amp[0] * 0.01f;
    f32 t_dec = (f32)ts->amp[1] * 0.01f;
    f32 t_rel = (f32)ts->amp[2] * 0.01f;
    f32 drv = (f32)ts->amp[3] * 0.01f;
    int ftype = ts->flt[3] < FLT_NTYPES ? ts->flt[3] : FLT_LP2;
    int i;

    if (!fa_init) {
        fa_cut = t_cut; fa_res = t_res; fa_fenv = t_fenv;
        fa_atk = t_atk; fa_dec = t_dec; fa_rel = t_rel;
        fa_init = 1u;
    } else {
        o_track(&fa_cut,  t_cut,  dt);
        o_track(&fa_res,  t_res,  dt);
        o_track(&fa_fenv, t_fenv, dt);
        o_track(&fa_atk,  t_atk,  dt);
        o_track(&fa_dec,  t_dec,  dt);
        o_track(&fa_rel,  t_rel,  dt);
    }

    /* Left: Dense 1-px (116 cols!) Shaded ZDF SVF Frequency-Response Curve */
    o_box(fx, fy, fw, fh, 1.0f, 0.34f * fa);
    {
        f32 cut = sat(fa_cut), res = sat(fa_res), fenv = clampf(fa_fenv, -1.0f, 1.0f);
        f32 py = fy + fh - 10.0f;
        f32 base_y = fy + 44.0f, floor_y = fy + fh - 6.0f;
        for (i = 0; i < 116; i++) {
            f32 u = (f32)i * (1.0f / 115.0f);
            int x = (int)(fx + 4.0f) + i;
            f32 resp = 0.0f, d, peak, dc;
            if (ftype == FLT_DJ) {
                dc = cut < 0.5f ? cut * 2.0f : (cut - 0.5f) * 2.0f;
                if (cut < 0.48f) {
                    d = u - dc;
                    resp = d <= 0.0f ? 0.66f : 0.66f / (1.0f + d * d * 30.0f);
                } else if (cut > 0.52f) {
                    d = dc - u;
                    resp = d <= 0.0f ? 0.66f : 0.66f / (1.0f + d * d * 30.0f);
                } else {
                    resp = 0.66f;
                }
            } else if (ftype == FLT_HP2) {
                dc = cut;
                d = cut - u;
                resp = d <= 0.0f ? 0.66f : 0.66f / (1.0f + d * d * 34.0f);
            } else if (ftype == FLT_BP) {
                dc = cut;
                d = absf(u - cut);
                resp = 0.74f / (1.0f + d * d * 52.0f);
            } else { /* LP2 / LP4 */
                f32 slope = ftype == FLT_LP4 ? 76.0f : 30.0f;
                dc = cut;
                d = u - cut;
                resp = d <= 0.0f ? 0.66f : 0.66f / (1.0f + d * d * slope);
            }
            d = absf(u - dc);
            peak = res * 0.42f / (1.0f + d * d * 190.0f);
            {
                f32 y = lerpf(floor_y, base_y - 28.0f, clampf(resp + peak, 0.0f, 1.0f));
                f32 ya = (i > 0 && py < y) ? py : y;
                f32 yb = (i > 0 && py > y) ? py : y;
                /* Subtle shaded fill beneath curve + crisp bright crest */
                if (y < floor_y - 1.0f)
                    g_vspan(x, y + 1.0f, floor_y, 0.16f * fa);
                g_vspan(x, ya - 1.0f, yb + 1.0f, fa);
                py = y;
            }
        }
        /* Cutoff vertical line + filter envelope sweep indicator */
        {
            f32 cx = fx + 4.0f + cut * (fw - 8.0f);
            g_rect(cx, fy + 6.0f, 1.0f, fh - 12.0f, 0.46f * fa);
            if (absf(fenv) > 0.04f) {
                f32 tx = clampf(cx + fenv * 36.0f, fx + 6.0f, fx + fw - 6.0f);
                f32 x0 = cx < tx ? cx : tx;
                g_rect(x0, fy + 14.0f, absf(tx - cx) + 1.0f, 2.0f, fa);
                g_rect(tx - 2.0f, fy + 13.0f, 4.0f, 4.0f, fa);
            }
        }
    }

    /* Right: Dense 1-px Shaded Spring-Smoothed AMP Envelope (0 g_line lag!) + Drive Meter */
    o_box(ax, ay, aw, ah - 22.0f, 1.0f, 0.34f * aa);
    {
        f32 atk = sat(fa_atk), dec = sat(fa_dec), rel = sat(fa_rel);
        int is_inf = (ts->amp[1] >= 95u);
        f32 x0 = ax + 5.0f, ybot = ay + ah - 27.0f, ytop = ay + 12.0f;
        f32 w_in = aw - 10.0f;
        f32 ax1 = 3.0f + atk * 26.0f;
        f32 dx2 = ax1 + (is_inf ? 26.0f : (8.0f + dec * 44.0f));
        f32 rx3 = minf(w_in, dx2 + 6.0f + rel * 24.0f);
        f32 py = ybot;
        int cols = (int)w_in;
        for (i = 0; i < cols; i++) {
            f32 px = (f32)i;
            f32 env = 0.0f;
            if (px <= ax1) {
                env = ax1 > 0.5f ? px / ax1 : 1.0f;
            } else if (px <= dx2) {
                if (is_inf) {
                    env = 1.0f;
                } else {
                    f32 u = (px - ax1) / maxf(1.0f, dx2 - ax1);
                    env = exp2fx(-u * 3.6f);     /* natural exponential decay curve! */
                }
            } else if (is_inf && px <= rx3) {
                f32 u = (px - dx2) / maxf(1.0f, rx3 - dx2);
                env = exp2fx(-u * 3.6f);
            } else {
                env = 0.0f;
            }
            {
                f32 y = lerpf(ybot, ytop, clampf(env, 0.0f, 1.0f));
                f32 ya = (i > 0 && py < y) ? py : y;
                f32 yb = (i > 0 && py > y) ? py : y;
                if (y < ybot - 1.0f)
                    g_vspan((int)(x0 + px), y + 1.0f, ybot, 0.16f * aa);
                g_vspan((int)(x0 + px), ya - 1.0f, yb + 1.0f, aa);
                py = y;
            }
        }
        g_rect(x0 + ax1 - 2.0f, ytop - 2.0f, 4.0f, 4.0f, aa);

        /* Drive meter bar below envelope box */
        g_text(ax, ay + ah - 15.0f, "DRV", 9.0f, 1.25f, 0.74f * aa, 0);
        o_box(ax + 26.0f, ay + ah - 15.0f, aw - 26.0f, 12.0f, 1.0f, 0.48f * aa);
        if (drv > 0.01f)
            g_rect(ax + 28.0f, ay + ah - 13.0f, (aw - 30.0f) * drv, 8.0f, aa);
    }
}

/* ---- Zone 3 Dense 1-px Shaded Animated Waveform Canvas for LFO Page ------------------- */
SMALL void ui_draw_lfo_canvas(const TrackStrip *ts, f32 lfo_ph, f32 lfo_val, f32 intro)
{
    static const char *const LMODE_NM[LFO_NMODES] = {"FREE", "TRIG", "ONE"};
    f32 bx = 8.0f, by = 52.0f, bw = 224.0f, bh = 94.0f;
    f32 cy = by + bh * 0.5f;
    f32 depth = ((f32)ts->lfo[2] - 50.0f) * 0.02f;
    int wave = ts->lfo[0];
    int mode = ts->lfo_mode < LFO_NMODES ? ts->lfo_mode : 0;
    f32 py = cy;
    int i;

    o_box(bx, by, bw, bh, 1.0f, 0.36f * intro);
    g_rect(bx + 2.0f, cy, bw - 4.0f, 1.0f, 0.18f * intro);
    o_inv_pill(bx + bw - 48.0f, by + 5.0f, 43.0f, 15.0f, LMODE_NM[mode], 9.0f);

    for (i = 0; i < 212; i++) {
        f32 p = (f32)i * (1.0f / 211.0f);
        f32 v;
        int x = (int)(bx + 6.0f) + i;
        f32 y, ya, yb;
        switch (wave) {
        case 1: v = 4.0f * absf(p - 0.5f) - 1.0f; break;
        case 2: v = 1.0f - 2.0f * p; break;
        case 3: v = p < 0.5f ? 1.0f : -1.0f; break;
        case 4: v = ((i / 24) & 1) ? 0.72f : -0.55f; break;
        case 5: v = sin_turns(p) * 0.6f + sin_turns(p * 2.3f + 0.2f) * 0.35f; break;
        default: v = sin_turns(p); break;
        }
        y = cy - v * (bh * 0.38f) * (absf(depth) < 0.08f ? 0.32f : clampf(depth, -1.0f, 1.0f));
        ya = (i > 0 && py < y) ? py : y;
        yb = (i > 0 && py > y) ? py : y;
        if (absf(y - cy) > 1.0f)
            g_vspan(x, y < cy ? y : cy, y < cy ? cy : y, 0.14f * intro);
        g_vspan(x, ya - 0.9f, yb + 0.9f, intro);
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

    /* Bipolar depth meter bar below box (y = 154..174) */
    g_text(8.0f, 158.0f, "DEPTH", 9.5f, 1.3f, 0.72f * intro, 0);
    o_box(60.0f, 156.0f, 172.0f, 15.0f, 1.0f, 0.42f * intro);
    g_rect(146.0f, 156.0f, 1.5f, 15.0f, 0.68f * intro);
    if (absf(depth) > 0.01f) {
        f32 w = absf(depth) * 82.0f;
        f32 sx = depth >= 0.0f ? 146.0f : 146.0f - w;
        g_rect(sx, 158.0f, w, 11.0f, intro);
    }
}
