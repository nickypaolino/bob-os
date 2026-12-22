/* BOB-OS V08 — 240x240 Monochrome Elektron OLED Dashboard:
 *   - Layout A ("Big Bold Elektron" 50+ Readable Typography: 13.5px top pill, 14.5px preset,
 *     8 live VU track bars + GR, 127px-tall full canvas, 18.5px giant bold K1..K4 values)
 *   - Cohesive Elektron 3D Drums (3D Seismic Kick, 4 Sequential 3D Clap Cards, 3D Snare Ribbons,
 *     Morphing 8-Algo Elektron Flagship HH-METL with Closed<->Open DECAY bloom!)
 *   - Elektron 3D Synths (SCW 3-Slice + TUNE|DETUNE|SUB|BIT, 5-Layer VA-POLY Waterfall,
 *     Auto-Centered 4-Voice DUBCHRD + Echo Trails, 3-Slice WAVESCW Horizon)
 *   - Full-Width 232px Studio Scope (BASS303, Full-Width FLTR, Fixed Full-Width AMP w/ zero-cliff
 *     antialiased g_line ADSR & live ATK/DEC/REL/DRIVE!)
 *   - Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *   - ZERO bare <math.h>, ZERO unsupported glyphs ('[', ']', '*', '(', ')'), 0-KB idle SPI! */
#include "internal.h"
#include "dsp.h"
#include "seq.h"
#include "ui_seq.h"

extern const int8_t dub_chord_tab[NALGO][8][4];

/* Header pulse animation (0.24 s highlight on track/sample/machine switch) */
static f32 hdr_pulse_t = 9.0f;
/* Idle-quiescent animation clock + live hit tracker for staggered 909 clap & 3D kick motion */
static f32 anim_t, anim_last_t, spin_ph;
static f32 hit_age = 1.0f;
static uint8_t hit_fire_seen[SQ_NTRK];
static uint8_t hit_init;

static inline f32 tcos(f32 turns) { return tsin(turns + 0.25f); }

SMALL void ui_oled_pulse_hdr(void) { hdr_pulse_t = 0.0f; }
SMALL void ui_oled_tick_pulse(f32 dt)
{
    if (hdr_pulse_t < 2.0f) hdr_pulse_t += dt;
    if (hit_age < 2.0f) hit_age += dt;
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
    g_text(cx, y, s, sz, maxf(1.35f, sz * 0.145f), a, align);
}

/* Fast axis-aligned OLED box using g_rect */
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

/* Fast column-wise 1px-AA curve/wave stroke (zero sqrtf, ~0.12 ms for 220 cols via g_vspan!) */
static void o_wave_col(int x, f32 y, f32 prev_y, f32 hw, f32 a)
{
    f32 y0 = (y < prev_y ? y : prev_y) - hw;
    f32 y1 = (y > prev_y ? y : prev_y) + hw;
    g_vspan(x, y0, y1, a);
}

/* Update idle-quiescent animation clock & live hit tracker (0 KB/frame idle SPI when silent!) */
static void tick_anim(const Vis *vis, int active_trk, f32 vu, f32 spin_rate)
{
    uint8_t cur_f = eng_trk_fires(active_trk & 7);
    f32 dt = clampf(vis->t - anim_last_t, 0.0f, 0.08f);
    anim_last_t = vis->t;
    if (!hit_init) {
        int i;
        for (i = 0; i < SQ_NTRK; i++) hit_fire_seen[i] = eng_trk_fires(i);
        hit_init = 1u;
    }
    if (cur_f != hit_fire_seen[active_trk & 7]) {
        hit_fire_seen[active_trk & 7] = cur_f;
        hit_age = 0.0f;
    }
    if (vu > 0.008f || hit_age < 0.75f) {
        anim_t += dt;
        spin_ph += dt * spin_rate;
        if (spin_ph >= 100.0f) spin_ph -= 100.0f;
    }
}

/* ---- Zone 3: DT-SMP Full 127-px Trim Canvas (One-Shots) / Elektron 3D 3-Slice SCW! ---- */
static void draw_dtsmp_canvas(const Vis *vis, const SeqTrack *tr, int active_trk)
{
    int sid = tr->algo < SMP_COUNT ? (int)tr->algo : 0;
    const uint8_t *wv = dtsmp_sample_wave(sid);
    int is_scw = dtsmp_sample_is_scw(sid);
    f32 bx = 4.0f, by = 47.0f, bw = 232.0f, bh = 127.0f;
    f32 cy = by + bh * 0.5f, hh = 52.0f;
    f32 vu = clampf(vis->trk_lvl[active_trk & 7], 0.0f, 1.0f);
    int col, i;

    o_box(bx, by, bw, bh, 1.0f, 0.30f);
    g_rect(bx + 2.0f, cy, bw - 4.0f, 1.0f, 0.14f);

    if (is_scw) {
        /* LOCKED Elektron 3D: 3-Slice 2x-Linearly-Interpolated Smooth Antialiased SCW Horizon!
         * K2 DETUNE fans the 3D slices apart & drifts smoothly; K3 SUB adds pulsing -1 oct bass wave! */
        int scw_i = sid - (int)ADPCM_COUNT;
        const int16_t *pcm = scw_rom_pcm[(scw_i >= 0 && scw_i < (int)SCW_COUNT) ? scw_i : 0];
        f32 det = vis->k[1], sub = vis->k[2], bit = vis->k[3];
        int l;
        tick_anim(vis, active_trk, vu, 0.45f + det * 1.4f);
        for (l = 2; l >= 0; l--) {
            f32 yoff = ((f32)l - 1.0f) * (8.0f + det * 14.0f);
            f32 pho = l == 0 ? 0.0f : (l == 1 ? (0.06f + anim_t * (0.28f + det * 1.35f))
                                              : (-0.06f - anim_t * (0.24f + det * 1.25f)));
            f32 alp = l == 0 ? 1.0f : (l == 1 ? (0.42f + 0.20f * vu) : 0.24f);
            f32 lw = l == 0 ? 2.2f : 1.25f;
            f32 px = 0.0f, py = cy;
            for (i = 0; i <= 56; i++) {
                f32 u = (f32)i * (1.0f / 56.0f);
                f32 fp = fractf(u + pho) * (f32)SCW_LEN;
                int i0 = (int)fp & ((int)SCW_LEN - 1);
                int i1 = (i0 + 1) & ((int)SCW_LEN - 1);
                f32 fr = fp - (f32)(int)fp;
                f32 s = ((f32)pcm[i0] + ((f32)pcm[i1] - (f32)pcm[i0]) * fr) * (1.0f / 32768.0f);
                if (sub > 0.02f)
                    s = (s + sub * 0.48f * tsin(u)) / (1.0f + sub * 0.28f);
                if (bit > 0.04f) {
                    f32 q = maxf(2.0f, 16.0f - bit * 13.0f);
                    s = (f32)ifloor(s * q + 0.5f) / q;
                }
                {
                    f32 gx = bx + 6.0f + u * (bw - 12.0f);
                    f32 gy = clampf(cy + yoff - clampf(s, -1.0f, 1.0f) * (bh * (0.28f + 0.12f * vu)),
                                    by + 5.0f, by + bh - 5.0f);
                    if (i > 0) g_line(px, py, gx, gy, lw, alp);
                    px = gx; py = gy;
                }
            }
        }
        return;
    }

    /* One-shot ADPCM samples: dense 224-col peak silhouette + START/LEN brackets + live playhead */
    {
        f32 start_f = clampf((f32)tr->strip.src[1] * 0.0095f, 0.0f, 0.95f);
        int loop_on = tr->strip.src[2] >= 100u;
        f32 len_f = loop_on ? 1.0f : clampf(0.05f + 0.95f * ((f32)tr->strip.src[2] * (1.0f / 99.0f)), 0.05f, 1.0f);
        f32 sx = bx + 4.0f + start_f * (bw - 8.0f);
        f32 ex = bx + 4.0f + minf(1.0f, start_f + (1.0f - start_f) * len_f) * (bw - 8.0f);

        for (col = 0; col < 224; col++) {
            f32 fx = (f32)col * ((f32)(SMP_WAVE_COLS - 1u) / 223.0f);
            int i0 = (int)fx;
            int i1 = i0 + 1 < (int)SMP_WAVE_COLS ? i0 + 1 : (int)SMP_WAVE_COLS - 1;
            f32 frac = fx - (f32)i0;
            f32 amp = lerpf((f32)wv[i0], (f32)wv[i1], frac) * (1.0f / 255.0f);
            f32 px = bx + 4.0f + (f32)col;
            f32 h = maxf(1.4f, amp * hh);
            int in_win = (px >= sx - 0.5f) && (px <= ex + 0.5f);
            g_vspan((int)px, cy - h, cy + h, in_win ? 0.90f : 0.16f);
        }

        g_rect(sx, by + 3.0f, 2.0f, bh - 6.0f, 1.0f);
        g_rect(sx, by + 3.0f, 6.0f, 2.0f, 1.0f);
        g_rect(sx, by + bh - 5.0f, 6.0f, 2.0f, 1.0f);
        if (!loop_on) {
            g_rect(ex - 1.0f, by + 3.0f, 2.0f, bh - 6.0f, 0.88f);
            g_rect(ex - 5.0f, by + 3.0f, 6.0f, 2.0f, 0.88f);
            g_rect(ex - 5.0f, by + bh - 5.0f, 6.0f, 2.0f, 0.88f);
        } else {
            g_mode(G_PAINT);
            g_rect(bx + bw - 42.0f, by + 3.0f, 39.0f, 15.0f, 0.0f);
            g_mode(G_MAX);
            o_fit(bx + bw - 6.0f, by + 5.5f, "LOOP", 10.0f, 36.0f, 0.96f, 2);
        }

        for (i = 0; i < NVOICE; i++) {
            if (vis->v[i].on && vis->v[i].trk == (uint8_t)active_trk) {
                f32 px = clampf(bx + 4.0f + clampf(vis->v[i].progress, 0.0f, 1.0f) * (bw - 8.0f), sx, ex);
                g_rect(px - 1.0f, by + 2.0f, 2.0f, bh - 4.0f, 1.0f);
                g_disc(px, by + 7.0f, 3.0f, 1.0f);
                break;
            }
        }
    }
}

/* ---- Zone 3: Locked Elektron 3D Flagship & Studio Scope Canvases (M1..M8) ------------- */
static void draw_machine_canvas(const Vis *vis, const SeqTrack *tr, int active_trk)
{
    int inst = tr->inst < NINST ? (int)tr->inst : 0;
    int algo = tr->algo < NALGOS(inst) ? (int)tr->algo : 0;
    f32 bx = 4.0f, by = 47.0f, bw = 232.0f, bh = 127.0f;
    f32 cx = bx + bw * 0.5f, cy = by + bh * 0.5f;
    f32 vu = clampf(vis->trk_lvl[active_trk & 7], 0.0f, 1.0f);
    f32 live = 0.18f + 0.82f * vu;
    int i, l;

    o_box(bx, by, bw, bh, 1.0f, 0.30f);

    if (inst == MACH_BD_ANALOG) {
        /* APPROVED M4.2 Option 1: Disciplined 3D Seismic Membrane (5 strictly separated lanes, 220-col 1px-AA!) */
        f32 tun = vis->k[0], swp = vis->k[1], clk = vis->k[2], dec = vis->k[3];
        f32 kick_e = maxf(vu, hit_age < 0.45f ? exp2fx(-hit_age * (7.5f - 4.8f * dec)) : 0.0f);
        int x;
        tick_anim(vis, active_trk, kick_e, 1.0f);
        for (l = 4; l >= 0; l--) {
            f32 base_y = by + 22.0f + (f32)l * 21.0f; /* strict 21px separation: zero colliding lines! */
            f32 slam = kick_e * (22.0f - (f32)l * 3.0f) * (0.45f + 0.55f * swp);
            f32 alp = l == 2 ? 1.0f : clampf(0.28f + (4.0f - absf((f32)l - 2.0f)) * 0.20f + kick_e * 0.24f, 0.20f, 0.96f);
            f32 hw = l == 2 ? 1.15f : 0.65f;
            f32 py = base_y;
            for (x = 0; x <= 220; x++) {
                f32 u = (f32)x * (1.0f / 220.0f);
                f32 env = tsin(u * 0.5f);
                f32 w = tcos((u - 0.5f) * (1.1f + tun * 1.25f) - hit_age * 2.8f) * slam * env;
                f32 gy = clampf(base_y + slam * env * 0.52f - w * 0.42f, base_y - 9.5f, base_y + 9.5f);
                if (x > 0) o_wave_col((int)bx + 6 + x, gy, py, hw, alp);
                py = gy;
            }
        }
        if (clk > 0.14f && kick_e > 0.48f)
            g_rect(cx - 1.0f, by + 10.0f, 2.0f, bh - 20.0f, clampf(clk * kick_e * 0.55f, 0.0f, 0.65f));

    } else if (inst == MACH_SD_CLAP) {
        int is_clap = (algo == 3 || algo == 4);
        f32 tun = vis->k[0], snap = vis->k[1], nz = vis->k[2], dec = vis->k[3];
        f32 hit_e = maxf(vu, hit_age < 0.40f ? exp2fx(-hit_age * (7.0f - 4.5f * dec)) : 0.0f);
        int x;
        tick_anim(vis, active_trk, hit_e, 1.0f);
        if (is_clap) {
            /* APPROVED M4.2 Option 3: 3D Crystalline 4-Ripple Clap Horizon (zero dead blocks, 220-col 1px-AA!) */
            f32 gap_s = 0.018f + snap * 0.024f;
            for (l = 0; l < 4; l++) {
                f32 y_base = by + 25.0f + (f32)l * 25.0f;
                f32 cage = hit_age - (f32)l * gap_s;
                f32 b_fl = (cage >= 0.0f && cage < 0.34f) ? exp2fx(-cage * (8.5f - 5.5f * dec)) : 0.0f;
                f32 b_lv = maxf(hit_e * 0.72f, b_fl);
                f32 alp = clampf(0.28f + (l == 3 ? 0.72f : (f32)l * 0.16f) * (0.38f + 0.62f * b_lv), 0.20f, 1.0f);
                f32 hw = l == 3 ? 1.05f : 0.65f;
                f32 py = y_base;
                for (x = 0; x <= 220; x++) {
                    f32 u = (f32)x * (1.0f / 220.0f);
                    f32 env = tsin(u * 0.5f);
                    f32 burst = tsin(u * (7.0f + tun * 12.0f) + anim_t * (4.4f + (f32)l * 1.1f)) *
                                (0.5f + 0.5f * tcos(u * (3.5f + nz * 9.0f) - anim_t * 2.2f));
                    f32 gy = clampf(y_base - burst * (5.5f + 13.5f * b_lv * (0.5f + 0.5f * dec)) * env,
                                    y_base - 11.5f, y_base + 11.5f);
                    if (x > 0) o_wave_col((int)bx + 6 + x, gy, py, hw, alp);
                    py = gy;
                }
            }
        } else {
            /* APPROVED M4.2 Option 1: Disciplined 3D Seismic Membrane (5 non-colliding snare ribbons, 220-col AA!) */
            for (l = 4; l >= 0; l--) {
                f32 base_y = by + 22.0f + (f32)l * 21.0f;
                f32 alp = l == 2 ? 1.0f : clampf(0.28f + (4.0f - absf((f32)l - 2.0f)) * 0.20f + hit_e * 0.24f, 0.20f, 0.96f);
                f32 hw = l == 2 ? 1.15f : 0.65f;
                f32 py = base_y;
                for (x = 0; x <= 220; x++) {
                    f32 u = (f32)x * (1.0f / 220.0f);
                    f32 env = tsin(u * 0.5f);
                    f32 body = tsin(u * (4.0f + tun * 5.0f) + anim_t * 3.5f + (f32)l * 0.18f) * (4.0f + 8.0f * hit_e);
                    f32 wire = tsin(u * 19.0f + anim_t * 8.5f + (f32)l * 0.41f) * nz * 5.0f * hit_e;
                    f32 gy = clampf(base_y - (body + wire) * env, base_y - 9.5f, base_y + 9.5f);
                    if (x > 0) o_wave_col((int)bx + 6 + x, gy, py, hw, alp);
                    py = gy;
                }
            }
        }

    } else if (inst == MACH_HH_METAL) {
        /* LOCKED M4.2: Elektron 3D Crystalline 6-Wave Lattice (220-col fast 1px-AA, blooms w/ DECAY!) */
        static const f32 R6[6] = {1.000f, 1.342f, 1.618f, 2.071f, 2.414f, 3.162f};
        f32 tune = vis->k[0], rat = vis->k[1], grit = vis->k[2], dec = vis->k[3];
        f32 hit_e = maxf(vu, hit_age < 0.45f ? exp2fx(-hit_age * (7.5f - 5.2f * dec)) : 0.0f);
        int x;
        tick_anim(vis, active_trk, hit_e, 0.28f + tune * 0.55f + hit_e * 0.40f);

        if (algo == 7) {
            /* Keep SHAKER (Nick liked this visual!) — upgraded to fast 220-col 1px-AA */
            for (l = 0; l < 3; l++) {
                f32 ys = cy + (f32)(l - 1) * 28.0f;
                f32 py = ys;
                for (x = 0; x <= 216; x++) {
                    f32 us = (f32)x * (1.0f / 216.0f);
                    f32 gy = ys - tsin(us * 2.0f + anim_t * (1.4f + tune * 1.4f) + (f32)l * 0.33f) * (5.0f + 10.0f * live) * tsin(us * 0.5f);
                    if (x > 0) o_wave_col((int)bx + 8 + x, gy, py, 0.65f, 0.24f + 0.36f * live);
                    py = gy;
                }
                for (i = 0; i < 8; i++) {
                    f32 ub = fractf((f32)i * 0.125f + 0.5f + tsin(anim_t * (0.9f + tune * 0.9f) + (f32)l * 0.13f) * 0.35f);
                    f32 gx = bx + 8.0f + ub * (bw - 16.0f);
                    f32 gy = ys - tsin(ub * 2.0f + anim_t * (1.4f + tune * 1.4f) + (f32)l * 0.33f) * (5.0f + 10.0f * live) * tsin(ub * 0.5f);
                    g_disc(gx, gy, 1.8f + grit * 1.3f + hit_e * 1.0f, 0.45f + 0.55f * live);
                }
            }
        } else {
            f32 bloom = 0.24f + 0.76f * dec;
            g_rect(bx + 6.0f, cy, bw - 12.0f, 1.0f, 0.10f);
            for (i = 0; i < 6; i++) {
                f32 freq = 1.5f + R6[i] * (2.1f + rat * 5.2f) + tune * 1.6f;
                f32 amp = (bh * 0.43f) * bloom * (0.28f + 0.72f * hit_e) * (0.62f + 0.38f * ((i & 1) ? grit : dec));
                f32 alp = clampf(0.24f + (i == 5 ? 0.76f : (f32)i * 0.12f) * (0.45f + 0.55f * hit_e), 0.18f, 1.0f);
                f32 hw = i >= 4 ? 0.95f : 0.55f;
                f32 ph_t = anim_t * (0.72f + (f32)i * 0.34f) * (0.35f + grit);
                f32 py = cy;
                for (x = 0; x <= 220; x++) {
                    f32 u = (f32)x * (1.0f / 220.0f);
                    f32 envw = tsin(u * 0.5f);
                    f32 gy = clampf(cy - tsin(u * freq + ph_t) * amp * envw, by + 5.0f, by + bh - 5.0f);
                    if (x > 0) o_wave_col((int)bx + 6 + x, gy, py, hw, alp);
                    py = gy;
                }
            }
        }

    } else if (inst == MACH_BASS_303) {
        /* APPROVED M4.2 Option 1: Iconic Elektron Shaded Acid Curve (220-col 1px-AA, ZERO bars, ZERO dots!) */
        f32 k0 = vis->k[0], cut = vis->k[1], res = vis->k[2], emod = vis->k[3];
        f32 cut_live = clampf(cut + emod * 0.38f * vu, 0.06f, 0.94f);
        f32 slope = (algo >= 4) ? 72.0f : 38.0f;
        f32 flr_b = by + bh - 10.0f, top_y = by + 12.0f;
        f32 fill_a = 0.16f + vu * 0.22f;
        f32 py = flr_b;
        int x;
        tick_anim(vis, active_trk, vu, 1.0f);
        for (i = 1; i < 4; i++) g_rect(bx + bw * (f32)i * 0.25f, by + 4.0f, 1.0f, bh - 8.0f, 0.10f);
        g_rect(bx + 4.0f, cy, bw - 8.0f, 1.0f, 0.10f);
        for (x = 0; x <= 220; x++) {
            f32 u = (f32)x * (1.0f / 220.0f);
            f32 d = u - cut_live;
            f32 lp = d <= 0.0f ? 0.56f : 0.56f / (1.0f + d * d * slope);
            f32 pk = res * 0.44f / (1.0f + d * d * (150.0f + res * 85.0f));
            f32 rip = (vu > 0.02f && u < cut_live + 0.08f)
                    ? tsin(u * (7.0f + k0 * 9.0f) - anim_t * 2.2f) * 0.045f * vu * (0.4f + res * 0.6f)
                    : 0.0f;
            f32 h = clampf(lp + pk + rip, 0.0f, 1.0f);
            f32 gy = lerpf(flr_b, top_y, h);
            if (gy + 1.5f < flr_b)
                g_vspan((int)bx + 6 + x, gy + 1.5f, flr_b, fill_a * (0.45f + 0.55f * h));
            if (x > 0) o_wave_col((int)bx + 6 + x, gy, py, 1.15f, 1.0f);
            py = gy;
        }
        /* Crisp glowing vertical cutoff laser (ZERO dot!) */
        {
            f32 peak_y = lerpf(flr_b, top_y, clampf(0.56f + res * 0.44f, 0.0f, 1.0f));
            g_rect(bx + 5.5f + cut_live * 220.0f, peak_y, 1.5f, flr_b - peak_y,
                   0.24f + res * 0.46f * (0.5f + 0.5f * vu));
        }

    } else if (inst == MACH_FM_4OP) {
        /* Full 127-px Digitone 4-Op Routing Blueprint (all 8 topologies + live modulation glow!) */
        static const uint8_t CAR_M[NALGO] = {1, 5, 1, 1, 1, 15, 13, 3};
        static const uint8_t LNK_M[NALGO] = {7, 5, 3, 6, 3,  0,  1, 6};
        for (i = 0; i < 4; i++) {
            f32 ox = bx + 14.0f + (f32)i * 54.0f;
            f32 oy = by + 36.0f;
            char lb[4] = {'O', 'P', (char)('1' + i), 0};
            int is_car = (CAR_M[algo] >> i) & 1;
            f32 lv = is_car ? live : ((i == 1 ? vis->k[1] : (i == 2 ? vis->k[2] : vis->k[3])) * live);
            f32 fh = clampf(lv, 0.12f, 1.0f) * 54.0f;
            g_rect(ox + 2.0f, oy + 56.0f - fh, 36.0f, fh, is_car ? 0.36f : 0.22f);
            o_box(ox, oy, 40.0f, 58.0f, is_car ? 2.2f : 1.1f, is_car ? 1.0f : 0.68f);
            o_fit(ox + 20.0f, oy + 22.0f, lb, 12.0f, 34.0f, 0.98f, 1);
            if (i < 3 && ((LNK_M[algo] >> i) & 1))
                g_rect(ox + 40.0f, oy + 28.0f, 14.0f, 2.5f, 0.90f);
        }
        if (algo == 2 || algo == 3 || algo == 4 || algo == 7)
            g_rect(bx + 34.0f, by + 20.0f, 162.0f, 2.5f, 0.80f);

    } else if (inst == MACH_VA_POLY) {
        /* LOCKED M4.2 North Star: Centered 5-Layer 220-Col Fast 1px-AA Juno Supersaw Waterfall! */
        f32 shape = vis->k[0], det = vis->k[1], ch = vis->k[3];
        f32 brk = 0.08f + 0.84f * shape;
        f32 inv_a = 1.0f / brk, inv_b = 1.0f / (1.0f - brk);
        int x;
        tick_anim(vis, active_trk, vu, 1.0f);
        g_rect(bx + 6.0f, cy, bw - 12.0f, 1.0f, 0.12f);
        for (l = 4; l >= 0; l--) {
            f32 nl = (f32)(l - 2);
            f32 spy = nl * (5.5f + det * 13.5f);
            f32 phl = nl * (0.06f + anim_t * (0.35f + ch * 1.45f));
            f32 alp = l == 2 ? 1.0f : clampf(0.24f + 0.56f * vu, 0.20f, 0.92f);
            f32 hw = l == 2 ? 1.15f : 0.60f;
            f32 ampv = bh * (0.21f + 0.22f * vu);
            f32 py = cy;
            for (x = 0; x <= 220; x++) {
                f32 u = (f32)x * (1.0f / 220.0f);
                f32 fr = fractf(u * 2.0f + phl);
                f32 sw = (fr < brk) ? (fr * inv_a * 2.0f - 1.0f) : (1.0f - (fr - brk) * inv_b * 2.0f);
                f32 env = 0.35f + 0.65f * tsin(u * 0.5f);
                f32 gy = clampf(cy + spy - sw * ampv * env, by + 5.0f, by + bh - 5.0f);
                if (x > 0) o_wave_col((int)bx + 6 + x, gy, py, hw, alp);
                py = gy;
            }
        }

    } else if (inst == MACH_DUB_CHORD) {
        /* LOCKED Elektron 3D: Auto-Centered 4-Voice Dub Chord Ribbons + Receding Echo Trails!
         * Strictly centered around (minS + maxS) * 0.5f so VOICING NEVER shoves notes to the top! */
        int inv = iclamp((int)(vis->k[0] * 7.99f), 0, 7);
        f32 wave = vis->k[1], det = vis->k[2], mrp = vis->k[3];
        int min_s = 127, max_s = -127, vn;
        f32 mean_s, inv_span;
        tick_anim(vis, active_trk, vu, 1.0f);
        for (vn = 0; vn < 4; vn++) {
            int s = (int)dub_chord_tab[algo][inv][vn];
            if (s < min_s) min_s = s;
            if (s > max_s) max_s = s;
        }
        mean_s = (f32)(min_s + max_s) * 0.5f;
        inv_span = 1.0f / maxf(12.0f, (f32)(max_s - min_s));

        for (vn = 0; vn < 4; vn++) {
            f32 rel = ((f32)dub_chord_tab[algo][inv][vn] - mean_s) * inv_span; /* strictly [-0.5 .. +0.5]! */
            f32 cyv = cy - rel * (bh - 42.0f);
            for (l = 1; l >= 0; l--) {
                f32 alp = l == 0 ? (0.50f + 0.50f * live) : 0.24f;
                f32 lw = l == 0 ? 2.1f : 1.15f;
                f32 px = 0.0f, py = cyv;
                for (i = 0; i <= 44; i++) {
                    f32 u = (f32)i * (1.0f / 44.0f);
                    f32 fr = fractf(u * (1.8f + (f32)vn * 0.55f) + anim_t * (0.42f + det * 1.35f) - (f32)l * 0.24f);
                    f32 sig = (2.0f * fr - 1.0f) * (1.0f - wave) + tsin(fr) * wave;
                    f32 gx = bx + 6.0f + u * (bw - 12.0f);
                    f32 gy = clampf(cyv + (f32)l * 6.0f - sig * (6.5f + 9.5f * vu), by + 5.0f, by + bh - 12.0f);
                    if (i > 0) g_line(px, py, gx, gy, lw, alp);
                    px = gx; py = gy;
                }
            }
        }
        /* Crisp bottom MORPH spotlight bar */
        g_rect(bx + 8.0f + mrp * (bw - 48.0f), by + bh - 7.0f, 32.0f, 3.0f, 0.96f);

    } else {
        /* LOCKED Elektron 3D: M8 WAVE-SCW Full 127-px 3-Slice Antialiased 3D Wavetable Horizon! */
        f32 pos = vis->k[0], fold = vis->k[1], warp = vis->k[2];
        f32 wmid = 0.50f * exp2fx(-warp * 2.55f);
        f32 inv_a = 0.5f / wmid, inv_b = 0.5f / (1.0f - wmid);
        for (l = 2; l >= 0; l--) {
            f32 scy = cy - 18.0f + (f32)l * 18.0f;
            f32 sl_a = l == 0 ? 1.0f : (l == 1 ? 0.50f : 0.26f);
            f32 lw = l == 0 ? 2.2f : 1.2f;
            f32 pos_o = minf(1.0f, pos + (f32)l * 0.14f);
            f32 px = 0.0f, py = scy;
            for (i = 0; i <= 52; i++) {
                f32 p = (f32)i * (1.0f / 52.0f);
                f32 wp = (p < wmid) ? (p * inv_a) : (0.5f + (p - wmid) * inv_b);
                f32 s = tsin(wp) * (1.0f - pos_o * 0.55f) + tsin(wp * (2.0f + pos_o * 6.0f)) * (0.25f + pos_o * 0.55f);
                if (fold > 0.02f)
                    s = s * (1.0f - fold * 0.65f) + tsin(s * (0.85f + fold * 2.45f) * 0.34f) * (fold * 0.80f);
                {
                    f32 gx = bx + 6.0f + p * (bw - 12.0f);
                    f32 gy = clampf(scy - clampf(s, -1.0f, 1.0f) * (bh * (0.24f + 0.08f * vu)), by + 5.0f, by + bh - 5.0f);
                    if (i > 0) g_line(px, py, gx, gy, lw, sl_a);
                    px = gx; py = gy;
                }
            }
        }
    }
}

/* ---- Main 4-Zone Layout A ("Big Bold Elektron" 50+ Readable) OLED Dashboard ----------- */
SMALL void ui_draw_oled_dashboard(const Vis *vis, int active_trk, int chromatic)
{
    uint8_t p_idx = seq_playing() ? seq_cur_pat() : ui_seq_pat();
    const SeqPat *pat = seq_live_pat(p_idx);
    int t = (active_trk >= 0 && active_trk < SQ_NTRK) ? active_trk : 0;
    const SeqTrack *tr = &pat->trk[t];
    const InstDef *def = insts[tr->inst < NINST ? tr->inst : 0];
    int is_scw = (tr->inst == MACH_DT_SMP && dtsmp_sample_is_scw(tr->algo));
    f32 pulse = clampf(1.0f - hdr_pulse_t * (1.0f / 0.24f), 0.0f, 1.0f);
    char buf[28], *p;
    int i;

    /* APPROVED M4.2 Option 2: Inverted Full-Width Header Bar (Zone 1 y=0..23, 50+ glare-free contrast!) */
    g_mode(G_MAX);
    g_rect(0.0f, 0.0f, 240.0f, 23.0f, 0.96f);
    g_mode(G_PAINT);
    p = o_puts(buf, "T");
    p = o_puti(p, t + 1);
    p = o_puts(p, " ");
    o_puts(p, def->name);
    o_fit(6.0f, 4.5f, buf, 14.0f, 114.0f, 0.0f, 0);

    if (seq_playing() && vis->beat < 0.25f)
        g_disc(124.0f, 11.5f, 3.0f, 0.0f);
    p = o_puti(buf, st.glo[0]);
    o_puts(p, " BPM");
    o_fit(154.0f, 5.5f, buf, 12.0f, 56.0f, 0.0f, 1);

    /* Right Pattern/Chromatic high-contrast cutout badge */
    g_rect(188.0f, 3.0f, 48.0f, 17.0f, 0.0f);
    g_mode(G_MAX);
    if (chromatic) {
        o_fit(212.0f, 5.5f, "CHRM", 11.5f, 44.0f, 1.0f, 1);
    } else {
        p = o_puts(buf, "PAT ");
        *p++ = (char)('A' + (p_idx & 3u));
        *p = 0;
        o_fit(212.0f, 5.5f, buf, 11.5f, 44.0f, 1.0f, 1);
    }

    /* Zone 2 (y = 25..44): Giant 14.5px Preset/Sample Name + 8 Live Track Bars + GR */
    if (tr->inst == MACH_DT_SMP) {
        int sid = tr->algo < SMP_COUNT ? (int)tr->algo : 0;
        p = buf;
        if (sid + 1 < 100) *p++ = '0';
        if (sid + 1 < 10)  *p++ = '0';
        p = o_puti(p, sid + 1);
        p = o_puts(p, " ");
        o_puts(p, dtsmp_sample_name(sid));
    } else {
        o_puts(buf, h1_algo_name(tr->inst, tr->algo));
    }
    if (pulse > 0.15f) {
        g_rect(4.0f, 26.0f, 132.0f, 17.0f, pulse * 0.90f);
        g_mode(G_PAINT);
        o_fit(7.0f, 28.0f, buf, 13.5f, 126.0f, 0.0f, 0);
        g_mode(G_MAX);
    } else {
        o_fit(6.0f, 27.5f, buf, 14.0f, 130.0f, 1.0f, 0);
    }

    /* 8 Clean High-Contrast Live Activity Bars (T1..T8) + GR Meter on right */
    for (i = 0; i < SQ_NTRK; i++) {
        f32 tx = 140.0f + (f32)i * 10.0f;
        f32 vu = clampf(vis->trk_lvl[i], 0.0f, 1.0f);
        int firing = (ui_seq_act(i) > 0) || (vu > 0.62f);
        int muted = pat->trk[i].mute != 0;
        int picked = (i == t);
        if (muted) {
            o_box(tx, 28.0f, 8.0f, 13.0f, picked ? 1.5f : 1.0f, picked ? 0.72f : 0.24f);
            g_disc(tx + 4.0f, 34.5f, 1.5f, picked ? 0.78f : 0.34f);
        } else if (firing) {
            g_rect(tx, 28.0f, 8.0f, 13.0f, 0.98f);
        } else {
            o_box(tx, 28.0f, 8.0f, 13.0f, picked ? 1.6f : 1.0f, picked ? 1.0f : 0.42f);
            if (vu > 0.04f) {
                f32 fh = maxf(2.0f, 9.0f * vu);
                g_rect(tx + 2.0f, 39.0f - fh, 4.0f, fh, picked ? 0.96f : 0.62f);
            }
        }
    }
    o_box(223.0f, 28.0f, 13.0f, 13.0f, 1.0f, 0.52f);
    {
        f32 gr_amt = clampf(1.0f - vis->sc_gr, 0.0f, 1.0f);
        if (gr_amt > 0.01f)
            g_rect(225.0f, 30.0f, 9.0f * gr_amt, 9.0f, 0.96f);
    }
    g_rect(4.0f, 44.0f, 232.0f, 1.0f, 0.28f);

    /* Zone 3 (y = 47..174): Full 127-px Living Instrument Canvas */
    if (tr->inst == MACH_DT_SMP)
        draw_dtsmp_canvas(vis, tr, t);
    else
        draw_machine_canvas(vis, tr, t);

    /* Zone 4 (y = 178..239): Big Bold 50+ Readable 4-Encoder Strip (K1..K4) */
    g_rect(4.0f, 178.0f, 232.0f, 1.0f, 0.38f);
    for (i = 0; i < 4; i++) {
        static const char *const SCW_KNOBS[4] = {"TUNE", "DETUNE", "SUB", "BIT"};
        const char *knm = is_scw ? SCW_KNOBS[i] : def->knob[i];
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 bx0 = cx - 26.0f;
        int v = tr->strip.src[i];
        f32 frac = (f32)v * 0.01f;
        if (i > 0) g_rect((f32)i * 60.0f, 180.0f, 1.0f, 58.0f, 0.16f);
        g_rect(bx0, 183.0f, 52.0f, 3.0f, 0.26f);
        if (tr->inst == MACH_DT_SMP && i == 0) {
            f32 mid_x = bx0 + 26.0f;
            f32 ex_b = bx0 + 52.0f * frac;
            int st_v = ((v - 50) * 24 + (v >= 50 ? 25 : -25)) / 50;
            g_rect(mid_x - 0.5f, 181.0f, 1.5f, 7.0f, 0.68f);
            if (ex_b >= mid_x) g_rect(mid_x, 182.0f, maxf(2.0f, ex_b - mid_x), 5.0f, 1.0f);
            else               g_rect(ex_b, 182.0f, maxf(2.0f, mid_x - ex_b), 5.0f, 1.0f);
            p = buf;
            if (st_v > 0) *p++ = '+';
            o_puti(p, st_v);
        } else {
            if (frac > 0.01f) g_rect(bx0, 182.0f, maxf(2.0f, 52.0f * frac), 5.0f, 1.0f);
            if (tr->inst == MACH_DT_SMP && !is_scw && i == 2 && v >= 100)
                o_puts(buf, "LOOP");
            else if (tr->inst == MACH_DT_SMP && !is_scw && i == 2 && v == 99)
                o_puts(buf, "FULL");
            else
                o_puti(buf, v);
        }
        o_fit(cx, 192.0f, knm, 11.5f, 52.0f, 0.84f, 1);
        o_fit(cx, 210.5f, buf, 19.5f, 54.0f, 1.0f, 1);
    }
}

/* ---- Zone 3 FULL-WIDTH 232-px Studio Scope for FLTR | AMP (Zero Lag, Zero Jagged Lines!) */
SMALL void ui_draw_fltr_amp_canvas(const TrackStrip *ts, int tab, f32 intro, f32 dt)
{
    f32 bx = 4.0f, by = 47.0f, bw = 232.0f, bh = 127.0f;
    f32 act_env = 0.0f, act_age = 0.0f;
    int act_on = 0, i;
    (void)dt;

    /* Find loudest active voice on current track for live FLTR cutoff & AMP playhead! */
    for (i = 0; i < NVOICE; i++) {
        if (voices[i].stage && (voices[i].trk & 7u) == (st.active_trk & 7u) && voices[i].env >= act_env) {
            act_env = voices[i].env;
            act_age = voices[i].age;
            act_on = 1;
        }
    }

    o_box(bx, by, bw, bh, 1.0f, 0.30f * intro);

    if (tab == 0) {
        /* APPROVED M4.2 Option 2: Sculpted 3D 4-Plane Filter Horizon (FILLED front plane matching AMP, ZERO bars/dots!) */
        f32 cut = clampf((f32)ts->flt[0] * 0.01f, 0.0f, 1.0f);
        f32 res = clampf((f32)ts->flt[1] * 0.01f, 0.0f, 1.0f);
        f32 fenv = clampf(((f32)ts->flt[2] - 50.0f) * 0.02f, -1.0f, 1.0f);
        int ftype = ts->flt[3] < FLT_NTYPES ? ts->flt[3] : FLT_LP2;
        int l, x;

        for (l = 3; l >= 0; l--) {
            f32 depth = (f32)l * (1.0f / 3.0f);
            f32 cut_l = clampf(cut + fenv * act_env * 0.42f * (1.0f - depth), 0.06f, 0.94f);
            f32 res_l = res * (1.0f - depth * 0.22f);
            f32 flr = by + bh - 10.0f - depth * 28.0f;
            f32 top_y = by + 15.0f - depth * 4.0f;
            int x0 = (int)(bx + 8.0f + depth * 18.0f);
            int w_i = (int)(216.0f - depth * 36.0f);
            f32 inv_w = 1.0f / (f32)(w_i > 1 ? w_i : 1);
            f32 alp = (l == 0 ? 1.0f : clampf(0.22f + (1.0f - depth) * 0.46f, 0.18f, 0.78f)) * intro;
            f32 hw = l == 0 ? 1.15f : 0.55f;
            f32 fill_a = (0.16f + act_env * 0.22f) * intro;
            f32 py = flr;

            for (x = 0; x <= w_i; x++) {
                f32 u = (f32)x * inv_w;
                f32 d, resp, dc, peak, h, gy;
                if (ftype == FLT_DJ) {
                    dc = cut_l < 0.5f ? cut_l * 2.0f : (cut_l - 0.5f) * 2.0f;
                    if (cut_l < 0.48f) {
                        d = u - dc; resp = d <= 0.0f ? 0.60f : 0.60f / (1.0f + d * d * 34.0f);
                    } else if (cut_l > 0.52f) {
                        d = dc - u; resp = d <= 0.0f ? 0.60f : 0.60f / (1.0f + d * d * 34.0f);
                    } else {
                        resp = 0.60f;
                    }
                } else if (ftype == FLT_HP2) {
                    dc = cut_l; d = cut_l - u;
                    resp = d <= 0.0f ? 0.60f : 0.60f / (1.0f + d * d * 40.0f);
                } else if (ftype == FLT_BP) {
                    dc = cut_l; d = absf(u - cut_l);
                    resp = 0.68f / (1.0f + d * d * 56.0f);
                } else {
                    f32 sl = ftype == FLT_LP4 ? 82.0f : 34.0f;
                    dc = cut_l; d = u - cut_l;
                    resp = d <= 0.0f ? 0.60f : 0.60f / (1.0f + d * d * sl);
                }
                d = absf(u - dc);
                peak = res_l * 0.40f / (1.0f + d * d * 185.0f);
                h = clampf(resp + peak, 0.0f, 1.0f);
                gy = lerpf(flr, top_y, h);
                if (l == 0 && gy + 1.5f < flr)
                    g_vspan(x0 + x, gy + 1.5f, flr, fill_a * (0.40f + 0.60f * h));
                if (x > 0) o_wave_col(x0 + x, gy, py, hw, alp);
                py = gy;
            }
        }
        return;
    }

    /* APPROVED M4.2 Option 2: Sculpted 3D Layered ADSR Horizon (Zero dots, zero jagged left edge, 220-col 1px-AA!) */
    {
        f32 atk = clampf((f32)ts->amp[0] * 0.01f, 0.0f, 1.0f);
        f32 dec = clampf((f32)ts->amp[1] * 0.01f, 0.0f, 1.0f);
        f32 rel = clampf((f32)ts->amp[2] * 0.01f, 0.0f, 1.0f);
        f32 drv = clampf((f32)ts->amp[3] * 0.01f, 0.0f, 1.0f);
        int is_inf = (ts->amp[1] >= 95u);
        f32 sus_l = is_inf ? 1.0f : 0.24f;
        int l, x;
        f32 front_xL = bx + 10.0f, front_rX = bx + bw - 10.0f;
        f32 front_yT = by + 14.0f, front_yB = by + bh - 18.0f;

        for (l = 3; l >= 0; l--) {
            f32 d = (f32)l * (1.0f / 3.0f);
            f32 xL = bx + 10.0f + d * 18.0f;
            f32 xR = bx + bw - 10.0f - d * 18.0f;
            f32 wIn = xR - xL;
            f32 yTop = by + 14.0f - d * 3.0f;
            f32 yBot = by + bh - 18.0f - d * 24.0f;
            f32 aW = 6.0f + atk * (wIn * 0.28f);
            f32 dW = is_inf ? (wIn * 0.30f) : (20.0f + dec * (wIn * 0.42f));
            f32 rW = 14.0f + rel * (wIn * 0.26f);
            f32 sumW = aW + dW + rW;
            f32 aX, dX, rX, py = yBot;
            f32 alp = (l == 0 ? 1.0f : clampf(0.22f + (1.0f - d) * 0.45f + act_env * 0.16f, 0.16f, 0.85f)) * intro;
            f32 hw = l == 0 ? (1.05f + drv * 0.35f) : 0.55f;
            f32 fill_a = (0.14f + drv * 0.18f + act_env * 0.12f) * intro;
            int w_i = (int)wIn;

            if (sumW > wIn) {
                f32 scf = wIn / sumW;
                aW *= scf; dW *= scf; rW *= scf;
            }
            aX = xL + aW;
            dX = aX + dW;
            rX = dX + rW;
            if (l == 0) {
                front_xL = xL; front_rX = rX;
                front_yT = yTop; front_yB = yBot;
            }

            for (x = 0; x <= w_i; x++) {
                f32 fx = xL + (f32)x, ev = 0.0f, gy;
                if (fx <= aX) {
                    ev = (aX > xL + 0.5f) ? (fx - xL) / (aX - xL) : 1.0f;
                } else if (fx <= dX) {
                    if (is_inf) ev = 1.0f;
                    else {
                        f32 ud = (fx - aX) / maxf(1.0f, dX - aX);
                        f32 em = (exp2fx(-ud * 6.0f) - 0.015625f) * (1.0f / 0.984375f);
                        ev = sus_l + (1.0f - sus_l) * clampf(em, 0.0f, 1.0f);
                    }
                } else if (fx <= rX) {
                    f32 ur = (fx - dX) / maxf(1.0f, rX - dX);
                    f32 em = (exp2fx(-ur * 6.4f) - 0.01184f) * (1.0f / 0.98816f);
                    ev = sus_l * clampf(em, 0.0f, 1.0f);
                }
                ev = clampf(ev, 0.0f, 1.0f);
                gy = lerpf(yBot, yTop, ev);
                if (l == 0 && gy + 1.5f < yBot)
                    g_vspan((int)fx, gy + 1.5f, yBot, fill_a * (0.35f + 0.65f * ev));
                if (x > 0) o_wave_col((int)fx, gy, py, hw, alp);
                py = gy;
            }
        }

        /* Sleek vertical live playhead beam (ZERO dots anywhere on the curve!) */
        if (act_on && act_env > 0.02f) {
            f32 beam_x = clampf(front_xL + act_age * 115.0f, front_xL + 2.0f, front_rX);
            g_rect(beam_x - 0.5f, front_yT, 1.5f, front_yB - front_yT, 0.52f * act_env * intro);
        }

        /* Clean bottom DRIVE readout + slim bar */
        g_text(bx + 10.0f, by + bh - 12.0f, "DRIVE", 9.5f, 1.35f, (0.68f + drv * 0.32f) * intro, 0);
        o_box(bx + 54.0f, by + bh - 12.0f, bw - 64.0f, 8.0f, 1.0f, 0.44f * intro);
        if (drv > 0.01f)
            g_rect(bx + 56.0f, by + bh - 10.0f, (bw - 68.0f) * drv, 4.0f, intro);
    }
}

/* ---- Zone 3 Dense Antialiased Animated Waveform Canvas for LFO Page ------------------- */
SMALL void ui_draw_lfo_canvas(const TrackStrip *ts, f32 lfo_ph, f32 lfo_val, f32 intro)
{
    static const char *const LMODE_NM[LFO_NMODES] = {"FREE", "TRIG", "ONE"};
    f32 bx = 4.0f, by = 47.0f, bw = 232.0f, bh = 100.0f;
    f32 cy = by + bh * 0.5f;
    f32 depth = ((f32)ts->lfo[2] - 50.0f) * 0.02f;
    int wave = ts->lfo[0];
    int mode = ts->lfo_mode < LFO_NMODES ? ts->lfo_mode : 0;
    f32 px = 0.0f, py = cy;
    int i;

    o_box(bx, by, bw, bh, 1.0f, 0.32f * intro);
    g_rect(bx + 2.0f, cy, bw - 4.0f, 1.0f, 0.16f * intro);
    o_inv_pill(bx + bw - 50.0f, by + 5.0f, 45.0f, 16.0f, LMODE_NM[mode], 10.0f);

    for (i = 0; i <= 54; i++) {
        f32 p = (f32)i * (1.0f / 54.0f);
        f32 v, gx, gy;
        switch (wave) {
        case 1: v = 4.0f * absf(p - 0.5f) - 1.0f; break;
        case 2: v = 1.0f - 2.0f * p; break;
        case 3: v = p < 0.5f ? 1.0f : -1.0f; break;
        case 4: v = ((i / 7) & 1) ? 0.72f : -0.55f; break;
        case 5: v = tsin(p) * 0.6f + tsin(p * 2.3f + 0.2f) * 0.35f; break;
        default: v = tsin(p); break;
        }
        gx = bx + 6.0f + p * (bw - 12.0f);
        gy = cy - v * (bh * 0.38f) * (absf(depth) < 0.08f ? 0.32f : clampf(depth, -1.0f, 1.0f));
        if (i > 0) g_line(px, py, gx, gy, 2.2f, intro);
        px = gx; py = gy;
    }
    {
        f32 mp = clampf(lfo_ph, 0.0f, 1.0f);
        f32 dx = bx + 6.0f + mp * (bw - 12.0f);
        f32 dy = cy - clampf(lfo_val, -1.0f, 1.0f) * (bh * 0.38f);
        g_rect(dx, by + 4.0f, 1.0f, bh - 8.0f, 0.42f * intro);
        g_disc(dx, dy, 3.8f, intro);
    }

    g_text(6.0f, 156.0f, "DEPTH", 10.5f, 1.45f, 0.78f * intro, 0);
    o_box(60.0f, 154.0f, 174.0f, 16.0f, 1.0f, 0.46f * intro);
    g_rect(147.0f, 154.0f, 1.5f, 16.0f, 0.70f * intro);
    if (absf(depth) > 0.01f) {
        f32 dw = absf(depth) * 84.0f;
        f32 x0 = depth >= 0.0f ? 148.0f : (146.0f - dw);
        g_rect(x0, 156.0f, dw, 12.0f, intro);
    }
}
