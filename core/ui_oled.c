/* BOB-OS V08 — 240x240 Monochrome Elektron OLED Dashboard:
 *   - Layout A ("Big Bold Elektron" 50+ Readable Typography: 13.5px top pill, 14.5px preset,
 *     8 live VU track bars + GR, 127px-tall full canvas, 18.5px giant bold K1..K4 values)
 *   - Cohesive Elektron 3D Drums (3D Seismic Kick, 4 Sequential 3D Clap Cards, 3D Snare Ribbons,
 *     Morphing 8-Algo Elektron Flagship HH-METL with Closed<->Open DECAY bloom!)
 *   - Elektron 3D Synths (SCW 3-Slice + TUNE|DETUNE|SUB|BIT, 5-Layer JUNO Waterfall,
 *     JUNO waterfall)
 *   - Full-Width 232px Studio Scope (BASS303, Full-Width FLTR, Fixed Full-Width AMP w/ zero-cliff
 *     antialiased g_line ADSR & live ATK/DEC/REL/DRIVE!)
 *   - Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *   - ZERO bare <math.h>, ZERO unsupported glyphs ('[', ']', '*', '(', ')'), 0-KB idle SPI! */
#include "internal.h"
#include "drums.h"
#include "bass_voice.h"
#include "mach_synth.h"
#include "mach_stab.h"
#include "mach_fm.h"
#include "dsp.h"
#include "seq.h"
#include "ui_seq.h"


/* Header pulse animation (0.24 s highlight on track/sample/machine switch) */
static f32 hdr_pulse_t = 9.0f;
/* Idle-quiescent animation clock + live hit tracker for staggered 909 clap & 3D kick motion */
static f32 anim_t, anim_last_t, spin_ph;
static f32 hit_age = 1.0f;
static uint8_t hit_fire_seen[SQ_NTRK];
static uint8_t hit_init;
/* Track B: Compact 64-byte parameter-hash static scope Y-curve cache (skips Flash trig/exp2fx on idle frames!) */
static uint32_t scope_ckey;
static uint8_t  scope_cy[60];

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

/* Smooth depth-shaded 3D tilted ellipse via 36 subpixel-antialiased g_line segments (~0.18 ms CPU!) */
static void o_tilted_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, f32 tilt_turns, f32 lw, f32 a_base, f32 a_depth)
{
    f32 ct = tcos(tilt_turns), st_t = tsin(tilt_turns);
    f32 px = 0.0f, py = 0.0f;
    int s;
    for (s = 0; s <= 36; s++) {
        f32 ang = (f32)s * (1.0f / 36.0f);
        f32 lx = tcos(ang) * rx, ly = tsin(ang) * ry;
        f32 gx = cx + lx * ct - ly * st_t;
        f32 gy = cy + lx * st_t + ly * ct;
        if (s > 0) {
            f32 d = 0.5f + 0.5f * tsin(ang);
            g_line(px, py, gx, gy, lw, clampf(a_base + a_depth * d, 0.05f, 1.0f));
        }
        px = gx; py = gy;
    }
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
        const uint8_t *wv = dtsmp_sample_wave(sid);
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

/* the 303's filter as drawn at u (0..1 across), 0..1 high */
SMALL static f32 curve_303(f32 u, f32 cut, f32 res)
{
    f32 d = u - cut;
    return clampf((d <= 0.0f ? 0.56f : 0.56f / (1.0f + d * d * 32.0f)) + res * 0.42f / (1.0f + d * d * 175.0f), 0.0f, 1.0f);
}


/* ---- Zone 3: Locked Elektron 3D Flagship & Studio Scope Canvases (M1..M8) ------------- */
static void draw_machine_canvas(const Vis *vis, const SeqTrack *tr, int active_trk)
{
    int inst = tr->inst < NINST ? (int)tr->inst : 0;
    int algo = tr->algo < NALGOS(inst) ? (int)tr->algo : 0;
    f32 bx = 4.0f, by = 47.0f, bw = 232.0f, bh = 127.0f;
    f32 cx = bx + bw * 0.5f, cy = by + bh * 0.5f, flr = by + bh - 7.0f;
    f32 vu = clampf(vis->trk_lvl[active_trk & 7], 0.0f, 1.0f);
    f32 live = 0.18f + 0.82f * vu;
    f32 k[4] = {vis->k[0], vis->k[1], vis->k[2], vis->k[3]};
    int pic = inst;                              /* which picture: a drum engine borrows one of four */
    int i, l;

    if (DR_IS(inst)) {
        algo = dr_algo(inst, algo)->vis;
        k[1] = vis->k[2]; k[2] = vis->k[3]; k[3] = vis->k[1];    /* the pictures have the decay last, drums have it on K2 */
        pic = inst == MACH_CLAP ? MACH_SNARE : inst == MACH_CYMBAL || (inst == MACH_PERC && algo >= 8) ? MACH_HATS
            : inst == MACH_TOM ? MACH_PERC : inst;
        if (inst == MACH_PERC && algo >= 8) algo -= 8;
    }

    o_box(bx, by, bw, bh, 1.0f, 0.30f);

    if (pic == MACH_KICK) {
        /* LOCKED #3: 3D Seismic Bass-Drop Ribbons (5 receding horizon ribbons slamming down!) */
        f32 swp = k[1], dec = k[3];
        f32 kick_e = maxf(vu, hit_age < 0.45f ? exp2fx(-hit_age * (7.5f - 4.8f * dec)) : 0.0f);
        tick_anim(vis, active_trk, kick_e, 1.0f);
        for (l = 4; l >= 0; l--) {
            f32 base_y = by + 18.0f + (f32)l * ((bh - 36.0f) * 0.25f);
            f32 drop = (4.0f + kick_e * (16.0f + swp * 15.0f)) * (1.0f - (f32)l * 0.14f);
            f32 alp = l == 0 ? 1.0f : (0.24f + (f32)(4 - l) * 0.14f);
            f32 lw = l == 0 ? 2.2f : 1.2f;
            f32 px = 0.0f, py = base_y;
            for (i = 0; i <= 44; i++) {
                f32 u = (f32)i * (1.0f / 44.0f);
                f32 d = (u - 0.5f) * 3.1f;
                f32 bell = exp2fx(-d * d * 1.44f);
                f32 rip = tcos((u - 0.5f) * (1.6f + swp * 2.0f) - hit_age * 3.2f) * bell * drop;
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = clampf(base_y + rip, by + 5.0f, by + bh - 5.0f);
                if (i > 0) g_line(px, py, gx, gy, lw, alp);
                px = gx; py = gy;
            }
        }

    } else if (pic == MACH_SNARE) {
        int is_clap = (algo == 2 || algo == 3);
        int ntaps = (algo == 3) ? 3 : 4;
        f32 snap = k[1], nz = k[2], dec = k[3];
        tick_anim(vis, active_trk, vu, 1.0f);
        if (is_clap) {
            /* LOCKED #3: 4 Sequential 3D Clap Cards flashing 1->2->3->4 + Rippling 3D Wave Tail! */
            f32 gap_s = 0.028f + snap * 0.036f;
            f32 card_w = 22.0f, card_sp = 11.0f + snap * 9.0f;
            f32 ts, tw;
            for (i = 0; i < ntaps; i++) {
                f32 cage = hit_age - (f32)i * gap_s;
                f32 fl = (cage >= 0.0f && cage < 0.24f) ? exp2fx(-cage * 14.0f) : 0.0f;
                f32 cx3 = bx + 8.0f + (f32)i * card_sp;
                f32 cy3 = by + 14.0f + (f32)i * 5.0f - fl * 8.0f;
                f32 ch3 = bh - 30.0f - (f32)i * 4.0f;
                g_rect(cx3, cy3, card_w, ch3, 0.14f + fl * 0.78f);
                o_box(cx3, cy3, card_w, ch3, fl > 0.28f ? 2.0f : 1.1f, 0.48f + fl * 0.52f);
            }
            ts = bx + 8.0f + (f32)(ntaps - 1) * card_sp + card_w + 4.0f;
            tw = maxf(24.0f, (bx + bw - 8.0f) - ts);
            for (l = 0; l < 3; l++) {
                f32 alp = l == 1 ? (0.48f + 0.52f * live) : 0.30f;
                f32 lw = l == 1 ? 2.0f : 1.15f;
                f32 px = 0.0f, py = cy;
                for (i = 0; i <= 32; i++) {
                    f32 ut = (f32)i * (1.0f / 32.0f);
                    f32 et = exp2fx(-ut * (7.2f - 6.4f * dec)) * (0.42f + 0.58f * live) * (0.45f + 0.55f * nz);
                    f32 gx = ts + ut * tw;
                    f32 gy = clampf(cy + (f32)(l - 1) * 14.0f - tsin(ut * 2.4f - anim_t * 3.8f + (f32)l * 0.22f) * (bh * 0.32f) * et,
                                    by + 5.0f, by + bh - 5.0f);
                    if (i > 0) g_line(px, py, gx, gy, lw, alp);
                    px = gx; py = gy;
                }
            }
        } else {
            /* LOCKED #3: 3D Drum-Shell Shock Ribbons (4 cascading horizontal shock ribbons!) */
            for (l = 0; l < 4; l++) {
                f32 yl = by + 20.0f + (f32)l * ((bh - 40.0f) * (1.0f / 3.0f));
                f32 alp = (l == 1 || l == 2) ? (0.45f + 0.55f * live) : 0.36f;
                f32 lw = l == 1 ? 2.1f : 1.2f;
                f32 px = 0.0f, py = yl;
                for (i = 0; i <= 44; i++) {
                    f32 u = (f32)i * (1.0f / 44.0f);
                    f32 ev = exp2fx(-u * (6.0f - 5.1f * dec)) * (0.35f + 0.65f * live);
                    f32 gx = bx + 6.0f + u * (bw - 12.0f);
                    f32 gy = clampf(yl - tsin(u * (2.6f + (f32)l * 1.1f + snap * 1.5f) - anim_t * 4.2f) * ev * (14.0f + 16.0f * nz),
                                    by + 5.0f, by + bh - 5.0f);
                    if (i > 0) g_line(px, py, gx, gy, lw, alp);
                    px = gx; py = gy;
                }
            }
        }

    } else if (pic == MACH_HATS) {
        /* LOCKED Concept C: Morphing Elektron Flagship across ALL 8 algos + Closed<->Open DECAY! */
        static const f32 R6[6] = {0.06f, 0.21f, 0.34f, 0.51f, 0.70f, 0.86f};
        f32 tune = k[0], rat = k[1], grit = k[2], dec = k[3];
        tick_anim(vis, active_trk, vu, 0.22f + tune * 0.45f + vu * 0.35f);

        if (algo <= 2) {
            /* 0: 808 CH, 1: 808 OH, 2: RING HAT — Closed (tight flat) <-> Open (wide 3D bloom!) */
            f32 dec_vis = (algo == 1) ? maxf(dec, 0.62f) : dec;
            f32 open_a = clampf((dec_vis - 0.22f) * (1.0f / 0.78f), 0.0f, 1.0f);
            f32 wsep = 5.0f + open_a * 28.0f;
            f32 rx_t = 54.0f + open_a * 40.0f + vu * 6.0f;
            f32 ry_t = 6.0f + open_a * 29.0f + vu * (3.0f + open_a * 8.0f);
            f32 tilt_t = 0.012f + open_a * (0.042f + rat * 0.028f);

            /* 3 Full-Width Flowing Horizon Shimmer Waves */
            for (l = 2; l >= 0; l--) {
                f32 yb = cy + (f32)(l - 1) * wsep;
                f32 alp = l == 1 ? (0.45f + 0.55f * live) : (0.16f + 0.30f * open_a + 0.20f * vu);
                f32 lw = l == 1 ? 1.85f : 1.1f;
                f32 px = 0.0f, py = yb;
                for (i = 0; i <= 44; i++) {
                    f32 u = (f32)i * (1.0f / 44.0f);
                    f32 ee = tsin(u * 0.5f);
                    f32 amp = (4.0f + (10.0f + 18.0f * open_a) * live) * (0.45f + 0.55f * grit) * ee;
                    f32 wv = tsin(u * ((algo == 1 ? 7.0f : 4.0f) + rat * 8.0f) + spin_ph * (0.5f + 0.16f * (f32)l) + (f32)l * 0.27f) *
                             tcos(u * (1.5f + tune * 3.0f) - spin_ph * 0.35f);
                    if (algo == 1) wv = clampf(wv * 1.45f, -1.0f, 1.0f);
                    {
                        f32 gx = bx + 6.0f + u * (bw - 12.0f);
                        f32 gy = clampf(yb - wv * amp, by + 5.0f, by + bh - 5.0f);
                        if (i > 0) g_line(px, py, gx, gy, lw, alp);
                        px = gx; py = gy;
                    }
                }
            }
            /* 2 Tilted Perspective Orbital Tracks + 6 Depth-Shaded Metallic Satellites */
            o_tilted_ellipse(cx, cy, rx_t, ry_t,  tilt_t, 1.25f, 0.20f, 0.44f * live);
            o_tilted_ellipse(cx, cy, rx_t, ry_t, -tilt_t, 1.25f, 0.20f, 0.44f * live);
            for (i = 0; i < 6; i++) {
                f32 ti = (i & 1) ? -tilt_t : tilt_t;
                f32 ct = tcos(ti), st_t = tsin(ti);
                f32 ang = spin_ph * ((i & 1) ? -1.12f : 1.0f) + R6[i] * (0.70f + rat * 1.30f);
                f32 lx = tcos(ang) * rx_t, ly = tsin(ang) * ry_t;
                f32 gx = cx + lx * ct - ly * st_t;
                f32 gy = cy + lx * st_t + ly * ct;
                f32 depth = 0.5f + 0.5f * tsin(ang);
                g_line(cx, cy, gx, gy, 1.0f, (0.16f + 0.42f * depth) * live);
                g_disc(gx, gy, 1.8f + depth * (1.6f + open_a * 1.2f) + vu * 1.0f, 0.42f + 0.58f * depth);
            }
            /* 909ISH / Open-Hat Rim Sizzle Sparks */
            if (algo == 2 || open_a > 0.35f) {
                for (i = 0; i < 10; i++) {
                    f32 sa = (f32)i * 0.10f - spin_ph * 1.5f;
                    g_disc(cx + tcos(sa) * (rx_t + 8.0f), cy + tsin(sa) * (ry_t + 6.0f), 1.3f, (0.25f + 0.75f * vu) * (0.35f + 0.65f * grit));
                }
            }
            /* Center Bell Core */
            {
                f32 cr = 6.5f + open_a * 6.5f + vu * 3.0f;
                g_mode(G_PAINT); g_disc(cx, cy, cr, 0.0f); g_mode(G_MAX);
                g_ring(cx, cy, cr, 2.0f, 1.0f);
                g_disc(cx, cy, 2.8f + vu * 1.8f, 0.52f + 0.48f * vu);
            }
        } else if (algo == 5) {
            /* 5: COWBELL — Dual Opposing 540/800 Hz Vertical Gyro Rings + Core Bar + Opposing Waves! */
            f32 sep_c = 28.0f + rat * 18.0f;
            int side;
            for (side = -1; side <= 1; side += 2) {
                f32 sx = cx + (f32)side * sep_c;
                f32 px = 0.0f, py = cy;
                for (i = 0; i <= 20; i++) {
                    f32 uw = (f32)i * (1.0f / 20.0f);
                    f32 ew = exp2fx(-uw * (4.2f - dec * 3.0f)) * (10.0f + 22.0f * live);
                    f32 fw = side < 0 ? 1.8f : (2.3f + rat * 1.4f);
                    f32 gx = cx + (f32)side * (sep_c + 10.0f + uw * 58.0f);
                    f32 gy = clampf(cy - tsin(uw * fw - anim_t * 3.8f) * ew, by + 6.0f, by + bh - 6.0f);
                    if (i > 0) g_line(px, py, gx, gy, 1.8f, 0.45f + 0.55f * live);
                    px = gx; py = gy;
                }
                g_ellipse(sx, cy, 15.0f + vu * 4.0f, 36.0f + vu * 6.0f, 1.7f, 0.68f + 0.32f * vu);
                {
                    f32 na = spin_ph * (side < 0 ? 1.8f : -2.65f);
                    g_disc(sx + tcos(na) * (15.0f + vu * 4.0f), cy + tsin(na) * (36.0f + vu * 6.0f), 3.0f + vu * 1.4f, 1.0f);
                }
            }
            g_rect(cx - 8.0f, cy - 26.0f, 16.0f, 52.0f, 0.24f + 0.54f * vu);
            o_box(cx - 8.0f, cy - 26.0f, 16.0f, 52.0f, 2.0f, 1.0f);
        } else if (algo == 3 || algo == 4) {
            /* 3: RIDE / 4: CRASH — 3 Concentric Tilted Gimbal Rings + 6 Satellites + Deep Crash Ribbons! */
            for (l = 2; l >= 0; l--) {
                f32 yc = cy + (f32)(l - 1) * 26.0f;
                f32 px = 0.0f, py = yc;
                for (i = 0; i <= 44; i++) {
                    f32 u = (f32)i * (1.0f / 44.0f);
                    f32 am = (10.0f + 22.0f * live) * tsin(u * 0.5f);
                    f32 gx = bx + 6.0f + u * (bw - 12.0f);
                    f32 gy = clampf(yc - tsin(u * (5.0f + rat * 6.0f) + spin_ph * 0.55f + (f32)l * 0.18f) * am,
                                    by + 5.0f, by + bh - 5.0f);
                    if (i > 0) g_line(px, py, gx, gy, l == 1 ? 1.9f : 1.1f, l == 1 ? (0.48f + 0.52f * live) : 0.26f);
                    px = gx; py = gy;
                }
            }
            for (l = 0; l < 3; l++) {
                f32 rxg = 46.0f + (f32)l * 24.0f + vu * 5.0f;
                o_tilted_ellipse(cx, cy, rxg, rxg * 0.34f, ((f32)l - 1.0f) * 0.036f, l == 2 ? 1.8f : 1.1f,
                                 0.22f + (f32)l * 0.16f, 0.36f * live);
            }
            for (i = 0; i < 6; i++) {
                f32 ac = spin_ph * ((i & 1) ? -1.0f : 1.0f) + R6[i];
                f32 rxs = 70.0f + (f32)(i % 3) * 12.0f;
                g_disc(cx + tcos(ac) * rxs, cy + tsin(ac) * (rxs * 0.34f), 2.4f + vu * 1.4f, 0.52f + 0.48f * (0.5f + 0.5f * tsin(ac)));
            }
            g_disc(cx, cy, 5.5f + vu * 2.5f, 1.0f);
        } else if (algo == 7) {
            /* 7: FM BELL — Warped FM Standing-Wave Gyro Loops + FM Horizon Wave! */
            f32 lobes = 3.0f + (f32)(int)(rat * 5.0f);
            f32 px = 0.0f, py = cy;
            for (i = 0; i <= 44; i++) {
                f32 u = (f32)i * (1.0f / 44.0f);
                f32 md = tsin(u * lobes + spin_ph * 0.4f) * (0.16f + grit * 0.48f);
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = clampf(cy - tsin(u * 2.0f + md) * (10.0f + 18.0f * live) * tsin(u * 0.5f),
                                by + 5.0f, by + bh - 5.0f);
                if (i > 0) g_line(px, py, gx, gy, 1.35f, 0.30f + 0.40f * live);
                px = gx; py = gy;
            }
            for (l = 0; l < 2; l++) {
                f32 rxf = 50.0f + (f32)l * 28.0f + vu * 6.0f, ryf = rxf * 0.45f;
                px = 0.0f; py = cy;
                for (i = 0; i <= 48; i++) {
                    f32 a = (f32)i * (1.0f / 48.0f);
                    f32 d = 0.5f + 0.5f * tsin(a);
                    f32 wp = tsin(a * lobes + spin_ph * (l == 0 ? 0.55f : -0.72f)) * (3.0f + grit * 9.5f) * live;
                    f32 gx = cx + tcos(a) * (rxf + wp);
                    f32 gy = clampf(cy + tsin(a) * (ryf + wp * 0.5f), by + 5.0f, by + bh - 5.0f);
                    if (i > 0) g_line(px, py, gx, gy, 1.05f + d * 1.3f, (0.26f + 0.74f * d) * (0.48f + 0.52f * live));
                    px = gx; py = gy;
                }
            }
            g_disc(cx, cy, 4.5f + vu * 2.8f, 1.0f);
        } else {
            /* 6: SHAKER — 3 Silky Horizontal Particle-Wave Streams + 24 Gliding Metallic Beads! */
            for (l = 0; l < 3; l++) {
                f32 ys = cy + (f32)(l - 1) * 28.0f;
                f32 px = 0.0f, py = ys;
                for (i = 0; i <= 36; i++) {
                    f32 us = (f32)i * (1.0f / 36.0f);
                    f32 gx = bx + 8.0f + us * (bw - 16.0f);
                    f32 gy = ys - tsin(us * 2.0f + anim_t * (1.4f + tune * 1.4f) + (f32)l * 0.33f) * (5.0f + 10.0f * live) * tsin(us * 0.5f);
                    if (i > 0) g_line(px, py, gx, gy, 1.2f, 0.24f + 0.36f * live);
                    px = gx; py = gy;
                }
                for (i = 0; i < 8; i++) {
                    f32 ub = fractf((f32)i * 0.125f + 0.5f + tsin(anim_t * (0.9f + tune * 0.9f) + (f32)l * 0.13f) * 0.35f);
                    f32 gx = bx + 8.0f + ub * (bw - 16.0f);
                    f32 gy = ys - tsin(ub * 2.0f + anim_t * (1.4f + tune * 1.4f) + (f32)l * 0.33f) * (5.0f + 10.0f * live) * tsin(ub * 0.5f);
                    g_disc(gx, gy, 1.8f + grit * 1.4f + vu * 1.0f, 0.45f + 0.55f * live);
                }
            }
        }

    } else if (inst == MACH_BASS) {
        /* LOCKED Studio Scope: Pro FabFilter 18 dB Diode / 24 dB Moog Analyzer + Live Spectrum! */
        const f32 cut = vis->k[0], res = vis->k[1], emod = vis->k[2];
        const f32 fall = !BASS_IS_303(algo) && bv_knob_of(BASS_VOX_IDX(algo), 0) == 3 ? 11.0f - 9.5f * vis->k[3] : 6.5f;   /* DECAY */
        static f32 swing;                        /* ENVMOD opens it with the note, eased: up in 40 ms, back in 150 */
        f32 cut_live;
        f32 px = 0.0f, py = flr;
        tick_anim(vis, active_trk, vu, 1.0f);
        swing += (vu - swing) * minf(1.0f, vis->dt * (vu > swing ? 25.0f : fall));
        cut_live = clampf(cut + emod * 0.45f * swing, 0.04f, 0.95f);
        g_rect(bx + 4.0f, cy, bw - 8.0f, 1.0f, 0.13f);           /* (no graph has a vertical line behind it) */
        /* Live passband spectrum bars pulsing cleanly underneath the filter curve */
        for (i = 0; i < 28; i++) {
            f32 ub = (f32)i * (1.0f / 28.0f), h = minf(curve_303(ub, cut_live, res), curve_303(ub + 0.0205f, cut_live, res));
            h = h * (0.25f + 0.75f * vu) * (0.68f + 0.32f * tsin(anim_t * 3.0f + (f32)i * 0.21f)) * (bh - 18.0f) - 3.0f;
            if (h > 1.5f) g_rect(bx + 6.0f + ub * (bw - 12.0f), flr - h, 4.5f, h, 0.24f);
        }
        /* Razor-sharp antialiased g_line filter response curve (cached when cut_live & res are steady) */
        {
            uint32_t ck = 0x10000000u | ((uint32_t)(int)(cut_live * 511.0f + 0.5f) << 10) |
                          (uint32_t)(int)(res * 511.0f + 0.5f);
            if (scope_ckey != ck) {
                scope_ckey = ck;
                for (i = 0; i <= 54; i++) {
                    f32 u = (f32)i * (1.0f / 54.0f);
                    scope_cy[i] = (uint8_t)iclamp((int)(curve_303(u, cut_live, res) * 240.0f + 0.5f), 0, 240);
                }
            }
            for (i = 0; i <= 54; i++) {
                f32 u = (f32)i * (1.0f / 54.0f);
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = flr - (f32)scope_cy[i] * ((bh - 18.0f) * (1.0f / 240.0f));
                if (i > 0) g_line(px, py, gx, gy, 2.3f, 1.0f);
                px = gx; py = gy;
            }
        }

    } else if (inst == MACH_JUNO) {
        /* LOCKED Elektron 3D: Centered 5-Layer Full-Height Juno Supersaw Waterfall (0-KB idle SPI!) */
        f32 shape = vis->k[0], det = vis->k[1], ch = vis->k[3];
        f32 brk = 0.08f + 0.84f * shape;
        f32 inv_a = 1.0f / brk, inv_b = 1.0f / (1.0f - brk);
        tick_anim(vis, active_trk, vu, 1.0f);
        g_rect(bx + 4.0f, cy, bw - 8.0f, 1.0f, 0.14f);
        for (l = 4; l >= 0; l--) {
            f32 nl = (f32)(l - 2);
            f32 spy = nl * (5.0f + det * 13.0f);
            f32 phl = nl * (0.06f + anim_t * (0.28f + ch * 1.25f));
            f32 alp = l == 2 ? 1.0f : (0.26f + 0.48f * vu);
            f32 lw = l == 2 ? 2.3f : 1.25f;
            f32 ampv = bh * (0.24f + 0.18f * vu); /* HUGE reactive amplitude bloom on chords! */
            f32 px = 0.0f, py = cy;
            for (i = 0; i <= 48; i++) {
                f32 u = (f32)i * (1.0f / 48.0f);
                f32 fr = fractf(u * 2.0f + phl);
                f32 sw = (fr < brk) ? (fr * inv_a * 2.0f - 1.0f) : (1.0f - (fr - brk) * inv_b * 2.0f);
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = clampf(cy + spy - sw * ampv, by + 5.0f, by + bh - 5.0f);
                if (i > 0) g_line(px, py, gx, gy, lw, alp);
                px = gx; py = gy;
            }
        }

    } else if (inst == MACH_SYNTH) {
        /* M9 SYNTH: 0..2 E-Pianos, 3..5 Organs, 6..11 Clipper MACRO, 12..15 Mini-Tone SY CHIP */
        tick_anim(vis, active_trk, vu, 1.0f);
        if (algo < 3) {
            /* E-Pianos: FM tine harmonic wave with live TONE + TREMOLO bloom */
            f32 fm_idx = 0.6f + k[0] * 3.8f;
            f32 trem = 1.0f - 0.35f * k[2] * (0.5f + 0.5f * tsin(anim_t * 2.2f));
            f32 ampv = bh * (0.20f + 0.22f * vu) * trem;
            f32 px = 0.0f, py = cy;
            g_rect(bx + 4.0f, cy, bw - 8.0f, 1.0f, 0.14f);
            for (i = 0; i <= 54; i++) {
                f32 u = (f32)i * (1.0f / 54.0f);
                f32 w = tsin(u * 2.0f + fm_idx * 0.16f * tsin(u * 6.0f + anim_t * 0.4f));
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = clampf(cy - w * ampv, by + 6.0f, by + bh - 6.0f);
                if (i > 0) g_line(px, py, gx, gy, 2.2f, 0.95f);
                px = gx; py = gy;
            }
        } else if (algo < 6) {
            /* Tonewheel Organ: 9 drawbars + Leslie rotor phase arc */
            static const uint8_t DB[3][9] = {
                {0, 2, 8, 8, 8, 8, 1, 1, 1}, /* HOUSE ORGN */
                {8, 8, 8, 6, 1, 1, 1, 1, 6}, /* GOSPEL */
                {8, 0, 0, 8, 0, 0, 0, 0, 0}, /* REGGAE ORG */
            };
            int oi = iclamp(algo - 3, 0, 2);
            f32 rw = (bw - 24.0f) * (1.0f / 9.0f);
            for (l = 0; l < 9; l++) {
                f32 bar = (f32)DB[oi][l] * (1.0f / 8.0f);
                f32 bh_i = (bh - 22.0f) * clampf(0.10f + bar * (0.72f + 0.22f * vu), 0.08f, 0.96f);
                f32 x0 = bx + 12.0f + (f32)l * rw;
                g_rect(x0 + 2.0f, by + 10.0f, rw - 5.0f, bh_i, l < 3 ? 0.92f : 0.60f + 0.28f * k[2]);
            }
            if (k[3] > 0.2f) {
                f32 rx = bx + 14.0f + (bw - 28.0f) * (0.5f + 0.45f * tsin(anim_t * (k[3] > 0.7f ? 6.0f : 1.1f)));
                g_rect(rx - 5.0f, by + bh - 7.0f, 10.0f, 3.0f, 0.95f);
            }
        } else if (algo < 12) {
            /* MACRO: 4-osc chord/8-osc swarm/16-harm additive/3-formant speech spectral bars */
            int nb = (algo == 11) ? 3 : (algo >= 9) ? 12 : (algo == 8) ? 8 : 4;
            f32 rw = (bw - 20.0f) / (f32)nb;
            for (l = 0; l < nb; l++) {
                f32 u = (f32)l / (f32)(nb > 1 ? nb - 1 : 1);
                f32 d = absf(u - k[0]);
                f32 env_h = (algo == 11) ? clampf(0.24f + 0.36f * (1.0f + tsin(anim_t * 1.8f + (f32)l * (0.45f + 0.35f * k[1]) + k[0] * 3.0f + k[2] * 2.0f)) * (0.70f + 0.30f * vu), 0.14f, 0.95f)
                                         : clampf(0.16f + (0.76f / (1.0f + d * d * (12.0f - 8.0f * k[1]))) * (0.72f + 0.28f * vu), 0.10f, 0.96f);
                f32 ph = (bh - 18.0f) * env_h;
                f32 x0 = bx + 10.0f + (f32)l * rw;
                g_rect(x0 + 2.0f, by + bh - 8.0f - ph, rw - 4.0f, ph, 0.55f + 0.42f * env_h);
            }
        } else {
            /* SY CHIP: crisp stepped chiptune arpeggio pulse waveform */
            f32 pw = clampf(0.15f + 0.70f * k[0], 0.12f, 0.88f);
            f32 ampv = bh * (0.24f + 0.18f * vu);
            f32 px = bx + 6.0f, py = cy;
            for (i = 0; i <= 32; i++) {
                f32 u = (f32)i * (1.0f / 32.0f);
                f32 stp = (f32)((i / 4) & 3) * 0.14f - 0.21f;
                f32 sq = (fractf(u * 4.0f + anim_t * (1.0f + 3.0f * k[1])) < pw) ? 1.0f : -1.0f;
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = clampf(cy - (sq * 0.65f + stp) * ampv, by + 6.0f, by + bh - 6.0f);
                if (i > 0) {
                    g_line(px, py, gx, py, 1.8f, 0.92f);
                    g_line(gx, py, gx, gy, 1.8f, 0.92f);
                }
                px = gx; py = gy;
            }
        }

    } else if (inst == MACH_STAB) {
        /* M11 BOB STAB: Unified Filter-Sculpted Chord Window (24 dB ladder roof physically carves the 4 chord columns) */
        int ci = stab_chord_of((int)(k[0] * 100.0f + 0.5f));
        const int8_t *notes = stab_chord_notes(ci);
        f32 cut = sat(k[1]), res = sat(k[2]), dec = sat(k[3]);
        f32 sub_v = (f32)tr->strip.amp[1] * 0.01f;
        f32 ste_v = (f32)tr->strip.amp[2] * 0.01f;
        f32 pe = maxf(vu, hit_age < 0.60f ? exp2fx(-hit_age * (5.8f - 4.0f * dec)) : 0.0f);
        f32 y_bot = by + bh - 20.0f;
        f32 y_top = by + 26.0f;
        f32 ch_h = y_bot - y_top;
        f32 x_l = bx + 12.0f, span_w = bw - 24.0f;
        f32 fc_base = clampf(0.14f + 0.70f * cut, 0.14f, 0.86f);
        f32 fc_u = clampf(fc_base + 0.16f * pe * (1.0f - cut * 0.45f), 0.14f, 0.92f);
        f32 rail_y = by + bh - 8.5f;
        tick_anim(vis, active_trk, pe, 1.0f);

        /* Clean centered inverted chord voicing pill (shows baked 1SH tag on ADPCM 1-shots) */
        o_inv_pill(cx - 46.0f, by + 4.0f, 92.0f, 16.0f, stab_src_text(tr->algo, 0, (int)(k[0] * 100.0f + 0.5f)), 10.5f);

        /* Pure Resonant Filter Scope: clean baseline + subtle stereo horizon + resting cutoff ghost */
        g_line(x_l, y_bot, x_l + span_w, y_bot, 1.0f, 0.24f);
        if (ste_v > 0.08f) {
            f32 hw = span_w * (0.20f + 0.72f * ste_v);
            g_line(cx - hw * 0.5f, y_bot - ch_h * 0.52f, cx + hw * 0.5f, y_bot - ch_h * 0.52f, 1.0f, 0.12f);
        }

        /* Resting cutoff ghost curve (subtle visual reference when envelope sweeps forward on hit) */
        if (pe > 0.06f) {
            f32 px = 0.0f, py = y_bot;
            for (i = 0; i <= 40; i++) {
                f32 u = (f32)i * (1.0f / 40.0f);
                f32 gx = x_l + u * span_w;
                f32 dist = (u - fc_base) * 8.0f;
                f32 shelf = u <= fc_base ? 0.52f : (0.52f / (1.0f + dist * dist * 1.55f));
                f32 bump = (res * 0.38f) / (1.0f + dist * dist * (2.0f + res * 3.0f));
                f32 gy = y_bot - clampf(shelf + bump, 0.04f, 0.94f) * ch_h;
                if (i > 0) g_line(px, py, gx, gy, 1.1f, 0.22f);
                px = gx; py = gy;
            }
        }

        /* Primary glowing 24 dB resonant ladder response curve + crisp circular peak marker */
        {
            f32 px = 0.0f, py = y_bot;
            f32 pk_x = x_l + fc_u * span_w;
            f32 pk_y = y_bot - clampf(0.52f + res * 0.42f, 0.04f, 0.96f) * ch_h;
            g_line(pk_x, y_bot, pk_x, pk_y, 1.0f, 0.20f + 0.16f * pe);
            for (i = 0; i <= 48; i++) {
                f32 u = (f32)i * (1.0f / 48.0f);
                f32 gx = x_l + u * span_w;
                f32 dist = (u - fc_u) * 8.0f;
                f32 shelf = u <= fc_u ? 0.52f : (0.52f / (1.0f + dist * dist * 1.55f));
                f32 bump = (res * 0.42f) / (1.0f + dist * dist * (2.0f + res * 3.0f));
                f32 gy = y_bot - clampf(shelf + bump, 0.04f, 0.96f) * ch_h;
                if (i > 0) g_line(px, py, gx, gy, 2.2f, 0.96f);
                px = gx; py = gy;
            }
            g_disc(pk_x, pk_y, 2.5f + 2.2f * res + 1.0f * pe, 1.0f);
        }

        /* Subtle bottom chord-interval dot rail (4 clean dots across [-5..+19] st + optional SUB anchor) */
        g_line(x_l + 6.0f, rail_y, x_l + span_w - 6.0f, rail_y, 1.0f, 0.22f);
        if (sub_v > 0.05f) {
            f32 sw = (span_w - 12.0f) * (0.16f + 0.28f * sub_v);
            g_rect(x_l + 6.0f, rail_y - 1.0f, sw, 2.0f, 0.26f + 0.34f * pe);
        }
        for (l = 0; l < 4; l++) {
            f32 u_n = clampf(((f32)notes[l] + 5.0f) * (1.0f / 24.0f), 0.04f, 0.96f);
            f32 dx = x_l + 6.0f + u_n * (span_w - 12.0f);
            f32 rad = (l == 0 ? 3.2f : 2.5f) + 0.9f * pe;
            g_disc(dx, rail_y, rad, (l == 0 ? 0.78f : 0.52f) + 0.22f * pe);
        }

    } else if (inst == MACH_FM) {
        /* M12 FM-4BOB: Digitone-style 4-Operator Algorithm Wiring Diagram (O4..O1 boxes + routing + FDBK loop) */
        static const uint8_t OP_XY[8][4][2] = {
            /* {x_pct, y_row (0=top..3=bot)} for op0..op3 */
            {{50, 3}, {50, 2}, {50, 1}, {50, 0}}, /* ALG1 SERIAL   3->2->1->0      */
            {{32, 3}, {32, 1}, {68, 3}, {68, 1}}, /* ALG2 2x2 PAIR 1->0, 3->2      */
            {{50, 3}, {22, 1}, {50, 1}, {78, 1}}, /* ALG3 3->1     1,2,3->0        */
            {{50, 3}, {50, 2}, {32, 0}, {68, 0}}, /* ALG4 Y-STACK  2,3->1->0       */
            {{22, 3}, {50, 3}, {78, 3}, {50, 1}}, /* ALG5 1+3CAR   3->0,1,2        */
            {{22, 3}, {50, 3}, {78, 3}, {78, 1}}, /* ALG6 DUAL+CAR 3->2, car 0,1,2 */
            {{32, 3}, {68, 3}, {22, 1}, {68, 1}}, /* ALG7 2+2 FB   3->1, 2,3->0    */
            {{16, 2}, {39, 2}, {61, 2}, {84, 2}}, /* ALG8 4-CAR    additive        */
        };
        static const uint8_t ALG_CAR[8] = { 0x01u, 0x05u, 0x01u, 0x01u, 0x07u, 0x07u, 0x03u, 0x0Fu };
        static const uint8_t ALG_EDG[8][3][2] = {
            /* up to 3 modulator->target edges {src_op, dst_op}, 255 = unused */
            {{3, 2}, {2, 1}, {1, 0}}, /* ALG1 */
            {{3, 2}, {1, 0}, {255, 255}}, /* ALG2 */
            {{3, 0}, {2, 0}, {1, 0}}, /* ALG3 */
            {{3, 1}, {2, 1}, {1, 0}}, /* ALG4 */
            {{3, 0}, {3, 1}, {3, 2}}, /* ALG5 */
            {{3, 2}, {255, 255}, {255, 255}}, /* ALG6 */
            {{3, 1}, {3, 0}, {2, 0}}, /* ALG7 */
            {{255, 255}, {255, 255}, {255, 255}}  /* ALG8 */
        };
        int alg = fm_alg_of(algo);
        f32 dep = sat(k[1]), mdec = sat(k[2]), fdbk = sat(k[3]);
        f32 pe = maxf(vu, hit_age < 0.65f ? exp2fx(-hit_age * (5.2f - 3.6f * mdec)) : 0.0f);
        f32 y0 = by + 23.0f, y_bus = by + bh - 6.0f;
        f32 row_h = (y_bus - y0 - 26.0f) * (1.0f / 3.0f);
        f32 ox[4], oy[4];
        f32 bw_op = 28.0f, bh_op = 16.0f;
        tick_anim(vis, active_trk, pe, 1.0f);

        /* Top bar: inverted algorithm pill + voice mode tag */
        o_inv_pill(bx + 8.0f, by + 4.0f, 94.0f, 15.0f, fm_alg_name(alg), 9.0f);
        g_text(bx + bw - 8.0f, by + 6.5f,
               fm_is_chord(algo) ? "CHORD" : fm_is_poly(algo) ? "3V POLY" : "1V MONO",
               8.5f, 1.2f, 0.78f, 2);

        for (l = 0; l < 4; l++) {
            ox[l] = bx + 14.0f + (bw - 28.0f) * ((f32)OP_XY[alg][l][0] * 0.01f);
            oy[l] = y0 + (f32)OP_XY[alg][l][1] * row_h + bh_op * 0.5f;
        }

        /* Output bus rail along bottom */
        g_line(bx + 18.0f, y_bus, bx + bw - 18.0f, y_bus, 1.5f, 0.42f + 0.48f * pe);

        /* Modulator -> target routing lines */
        for (l = 0; l < 3; l++) {
            uint8_t s_op = ALG_EDG[alg][l][0], d_op = ALG_EDG[alg][l][1];
            if (s_op < 4u && d_op < 4u)
                g_line(ox[s_op], oy[s_op] + bh_op * 0.5f, ox[d_op], oy[d_op] - bh_op * 0.5f,
                       1.5f + 1.0f * dep * pe, 0.34f + 0.58f * dep * (0.45f + 0.55f * pe));
        }

        /* Op-4 (index 3) self-feedback loop arc responding to K4 FDBK */
        if (fdbk > 0.02f) {
            f32 fx0 = ox[3] + bw_op * 0.5f;
            f32 fy0 = oy[3] - 4.0f;
            f32 fw = 8.0f + 5.0f * fdbk;
            f32 fa = 0.28f + 0.70f * fdbk * (0.55f + 0.45f * pe);
            f32 th = 1.2f + 1.1f * fdbk;
            g_line(fx0, fy0, fx0 + fw, fy0, th, fa);
            g_line(fx0 + fw, fy0, fx0 + fw, oy[3] + 5.0f, th, fa);
            g_line(fx0 + fw, oy[3] + 5.0f, fx0, oy[3] + 5.0f, th, fa);
        }

        /* 4 Operator boxes (carriers: bold double frame + clean output leg; modulators: depth-filled) */
        for (l = 0; l < 4; l++) {
            int is_car = (ALG_CAR[alg] >> l) & 1u;
            f32 bx0 = ox[l] - bw_op * 0.5f;
            f32 by0 = oy[l] - bh_op * 0.5f;
            f32 fill = is_car ? clampf(0.24f + 0.72f * pe, 0.12f, 1.0f)
                              : clampf(0.14f + 0.78f * dep * (0.42f + 0.58f * pe), 0.10f, 0.96f);
            f32 fh = (bh_op - 2.0f) * fill;
            char num[2];
            num[0] = (char)('1' + l);
            num[1] = 0;
            g_rect(bx0 + 1.0f, by0 + bh_op - 1.0f - fh, bw_op - 2.0f, fh, is_car ? (0.18f + 0.24f * pe) : (0.14f + 0.24f * dep));
            o_box(bx0, by0, bw_op, bh_op, is_car ? 2.0f : 1.2f, is_car ? (0.76f + 0.24f * pe) : (0.46f + 0.42f * dep));
            g_text(ox[l], oy[l] - 4.0f, num, 8.5f, 1.35f, 1.0f, 1);
            if (is_car)
                g_line(ox[l], by0 + bh_op, ox[l], y_bus, 1.8f, 0.56f + 0.44f * pe);
        }

    } else if (pic == MACH_PERC) {
        /* Wave 2 M9 PERC: 3D Tuned Membrane Ripples / Modal Wood Bars / Electro Zap Vector */
        f32 bend = k[1], tone = k[2], dec = k[3];
        f32 pe = maxf(vu, hit_age < 0.42f ? exp2fx(-hit_age * (7.2f - 4.5f * dec)) : 0.0f);
        tick_anim(vis, active_trk, pe, 0.85f);
        if (algo == 3 || algo == 4) {
            /* CLAVE / WOODBLK: 3 Resonant Modal Bars vibrating proportionally to K3 TONE + hit energy */
            int nb = (algo == 4) ? 3 : 2;
            for (l = 0; l < nb; l++) {
                f32 mw = 36.0f + (f32)(nb - 1 - l) * 14.0f;
                f32 mh = (bh - 34.0f) * (1.0f - (f32)l * 0.22f) * (0.58f + 0.42f * pe);
                f32 mx = cx - (f32)(nb - 1) * 34.0f + (f32)l * 68.0f - mw * 0.5f;
                f32 my = by + bh - 12.0f - mh;
                g_rect(mx, my, mw, mh, 0.16f + (0.35f + 0.45f * tone) * pe);
                o_box(mx, my, mw, mh, l == 0 ? 2.0f : 1.3f, 0.55f + 0.45f * pe);
            }
        } else if (algo >= 6) {
            /* ZAP / FM PERC: Steep Exponential Pitch-Dive Laser Sweep + FM Harmonic Ripples */
            f32 px = 0.0f, py = cy;
            for (l = 0; l < 2; l++) {
                f32 alp = l == 0 ? 1.0f : (0.34f + 0.36f * tone);
                f32 lw = l == 0 ? 2.2f : 1.2f;
                for (i = 0; i <= 44; i++) {
                    f32 u = (f32)i * (1.0f / 44.0f);
                    f32 dive = exp2fx(-u * (2.5f + bend * 5.0f));
                    f32 env_z = exp2fx(-u * (4.5f - dec * 3.4f));
                    f32 gx = bx + 8.0f + u * (bw - 16.0f);
                    f32 osc = tsin(u * (3.0f + (1.0f + bend * 5.0f) * dive) + anim_t * 3.2f + (f32)l * 0.25f);
                    f32 gy = clampf(cy - osc * (14.0f + 26.0f * pe) * env_z - (dive - 0.35f) * 26.0f * (l == 0 ? 1.0f : 0.4f),
                                    by + 6.0f, by + bh - 6.0f);
                    if (i > 0) g_line(px, py, gx, gy, lw, alp);
                    px = gx; py = gy;
                }
            }
        } else {
            /* TOM / CONGA / BONGO / TABLA: Concentric Perspective Membrane Rings + Pitch-Bend Curve */
            for (l = 0; l < 4; l++) {
                f32 r = 18.0f + (f32)l * 20.0f + pe * (6.0f + bend * 8.0f);
                f32 ry = r * (0.42f + 0.14f * bend);
                g_ellipse(cx, cy + 4.0f - pe * 6.0f * (1.0f - (f32)l * 0.2f), r, ry,
                          l == 0 ? 2.0f : 1.15f, l == 0 ? 0.96f : (0.28f + 0.42f * pe));
            }
            {
                f32 px = 0.0f, py = cy;
                for (i = 0; i <= 36; i++) {
                    f32 u = (f32)i * (1.0f / 36.0f);
                    f32 curv = (algo == 5)
                        ? (u * (1.0f - u) * 3.6f * bend)
                        : (exp2fx(-u * 5.0f) * bend);
                    f32 gx = bx + 10.0f + u * (bw - 20.0f);
                    f32 gy = clampf(cy + 14.0f - curv * 34.0f - tsin(u * 4.0f - anim_t * 4.0f) * (3.0f + 9.0f * tone) * pe,
                                    by + 6.0f, by + bh - 6.0f);
                    if (i > 0) g_line(px, py, gx, gy, 1.8f, 0.55f + 0.45f * pe);
                    px = gx; py = gy;
                }
            }
        }

    } else {
        /* Unhandled MachineId: draw explicit error marker instead of another machine's picture */
        g_line(bx + 8.0f, by + 8.0f, bx + bw - 8.0f, by + bh - 8.0f, 2.0f, 1.0f);
        g_line(bx + bw - 8.0f, by + 8.0f, bx + 8.0f, by + bh - 8.0f, 2.0f, 1.0f);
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

    /* Zone 1 (y = 0..24): Big Bold Track/Machine Pill + Large BPM + PAT/CHRM Box */
    p = o_puts(buf, "T");
    p = o_puti(p, t + 1);
    p = o_puts(p, " ");
    o_puts(p, def->name);
    o_inv_pill(4.0f, 2.0f, 114.0f, 20.0f, buf, 13.0f);

    if (seq_playing() && vis->beat < 0.25f)
        g_disc(126.0f, 12.0f, 3.0f, 1.0f);
    o_puti(buf, st.glo[0]);
    o_fit(154.0f, 5.0f, buf, 14.0f, 44.0f, 0.96f, 1);

    if (chromatic) {
        o_inv_pill(182.0f, 2.0f, 54.0f, 20.0f, "CHRM", 12.5f);
    } else {
        p = o_puts(buf, "PAT ");
        *p++ = (char)('A' + (p_idx & 3u));
        *p = 0;
        o_box(182.0f, 2.0f, 54.0f, 20.0f, 1.4f, 0.85f);
        o_fit(209.0f, 5.5f, buf, 12.0f, 48.0f, 0.98f, 1);
    }
    g_rect(4.0f, 24.0f, 232.0f, 1.0f, 0.28f);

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
        o_fit(7.0f, 28.0f, buf, 13.5f, 125.0f, 0.0f, 0);
        g_mode(G_MAX);
    } else {
        o_fit(6.0f, 27.5f, buf, 14.0f, 126.0f, 1.0f, 0);
    }

    /* 8 Clean High-Contrast Live Activity Bars (T1..T8) + GR Meter on right */
    for (i = 0; i < SQ_NTRK; i++) {
        f32 tx = 140.0f + (f32)i * 10.0f;
        f32 vu = clampf(vis->trk_lvl[i], 0.0f, 1.0f);
        int firing = (ui_seq_act(i) > 0) || (vu > 0.62f);
        int muted = seq_trk_silent(pat, i);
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
        const char *knm = h1_src_name(tr->inst, tr->algo, i);
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 bx0 = cx - 26.0f;
        TrackStrip s1 = tr->strip;
        int v = *h1_src_at(&s1, tr->inst, tr->algo, i);
        int amp_m = h1_src_amp(tr->inst, tr->algo, i);
        {
            int lk_slot = amp_m == 3 ? SQLP_DRIVE : amp_m == SRC_CUT ? SQLP_CUTOFF : amp_m == 1 ? SQLP_DECAY
                        : amp_m == DR_AMP_TYPE ? SQLP_DTYPE : amp_m ? SQLP_COUNT : i;
            if (lk_slot < SQLP_COUNT) {
                int hlk = ui_seq_hold_lock_val((uint8_t)t, (uint8_t)lk_slot);
                int llk = hlk >= 0 ? hlk : ui_seq_live_lock_val((uint8_t)t, (uint8_t)lk_slot);
                if (llk >= 0) v = llk;
            }
        }
        f32 frac = (f32)v * (amp_m == DR_AMP_TYPE ? 1.0f / 6.0f : 0.01f);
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
            else if (*h1_src_text(tr->inst, tr->algo, i, v))
                o_puts(buf, h1_src_text(tr->inst, tr->algo, i, v));
            else
                o_puti(buf, v);
        }
        o_fit(cx, 192.0f, knm, 11.0f, 52.0f, 0.80f, 1);
        o_fit(cx, 211.0f, buf, 18.5f, 54.0f, 1.0f, 1);
    }
}

/* ---- Zone 3 FULL-WIDTH 232-px Studio Scope for FLTR | AMP; sus: SUSTAIN 0..100, -1 = none (Zero Lag, Zero Jagged Lines!) */
/* the filter page's curve at u (0..1 across), 0..1 high */
SMALL static f32 flt_curve(int ftype, f32 cut, f32 res, f32 u)
{
    f32 dc = cut, d = u - cut, sl = 32.0f, top = 0.60f;
    if (ftype == FLT_DJ) {
        dc = cut < 0.5f ? cut * 2.0f : (cut - 0.5f) * 2.0f;
        d = cut < 0.48f ? u - dc : cut > 0.52f ? dc - u : 0.0f;
    } else if (ftype == FLT_HP2) {
        d = cut - u; sl = 36.0f;
    } else if (ftype == FLT_BP) {
        d = absf(u - cut); sl = 52.0f; top = 0.70f;
    } else if (ftype == FLT_LP4) {
        sl = 76.0f;
    }
    if (d > 0.0f) top /= 1.0f + d * d * sl;
    d = u - dc;
    return clampf(top + res * 0.40f / (1.0f + d * d * 180.0f), 0.0f, 1.0f);
}

/* the 303's AMP page: a plain note's level (DECAY) and an accented one's (ACCENT its height, A.DEC its length), then the
 * pitch of a slide from one note to the next (SLIDE its time) */
SMALL static void draw_amp_303(const f32 k[4], f32 dec, f32 x0, f32 w, f32 y0, f32 y1, f32 intro)
{
    f32 wa = w * 0.68f, xs = x0 + w * 0.74f, ws = w * 0.26f;
    int c, i;
    for (c = 0; c < 2; c++) {
        f32 top = c ? 0.55f + 0.45f * k[0] : 0.55f, rate = 9.0f - 7.8f * (c ? k[1] : dec), px = x0, py = lerpf(y1, y0, top);
        g_line(x0, y1, px, py, c ? 2.4f : 1.3f, (c ? 1.0f : 0.45f) * intro);
        for (i = 1; i <= 28; i++) {
            f32 u = (f32)i * (1.0f / 28.0f), gx = x0 + u * wa, gy = lerpf(y1, y0, top * exp2fx(-u * rate));
            g_line(px, py, gx, gy, c ? 2.4f : 1.3f, (c ? 1.0f : 0.45f) * intro);
            px = gx; py = gy;
        }
    }
    {
        f32 lo = lerpf(y1, y0, 0.18f), hi = lerpf(y1, y0, 0.82f), px = xs + ws * 0.22f, py = lo, tc = 1.0f / (0.02f + 0.22f * k[2]);
        g_line(xs, lo, px, lo, 2.4f, intro);
        for (i = 1; i <= 20; i++) {
            f32 u = (f32)i * (1.0f / 20.0f), gx = xs + ws * (0.22f + 0.78f * u), gy = lerpf(hi, lo, exp2fx(-u * tc));
            g_line(px, py, gx, gy, 2.4f, intro);
            px = gx; py = gy;
        }
    }
}

SMALL void ui_draw_fltr_amp_canvas(const TrackStrip *ts, int tab, int sus, f32 intro, f32 dt)
{
    f32 bx = 4.0f, by = 47.0f, bw = 232.0f, bh = 127.0f;
    f32 act_env = 0.0f, act_age = 0.0f;
    int act_on = 0, i;
    (void)dt;

    /* Find loudest active voice on current track for live FLTR cutoff & AMP playhead! */
    for (i = 0; i < NVOICE; i++) {
        if (voices[i].stage && (voices[i].trk & 7u) == (st.active_trk & 7u) && eng_voice_level(i) >= act_env) {
            act_env = eng_voice_level(i);
            act_age = voices[i].age;
            act_on = 1;
        }
    }

    o_box(bx, by, bw, bh, 1.0f, 0.30f * intro);

    if (tab == 0) {
        /* FULL-WIDTH 232px STUDIO SCOPE FILTER ANALYZER (Instant 1:1 knob tracking!) */
        f32 cut = clampf((f32)ts->flt[0] * 0.01f, 0.0f, 1.0f);
        f32 res = clampf((f32)ts->flt[1] * 0.01f, 0.0f, 1.0f);
        f32 fenv = clampf(((f32)ts->flt[2] - 50.0f) * 0.02f, -1.0f, 1.0f);
        f32 cut_live = sat(cut + fenv * act_env * 0.55f);
        int ftype = ts->flt[3] < FLT_NTYPES ? ts->flt[3] : FLT_LP2;
        f32 flr = by + bh - 8.0f, top_y = by + 12.0f, cy = by + bh * 0.5f;
        f32 px = 0.0f, py = flr;

        g_rect(bx + 4.0f, cy, bw - 8.0f, 1.0f, 0.13f * intro);

        /* Live reacting spectrum bars, always under the filter curve: each as high as the curve's lower edge above it */
        if (act_on && act_env > 0.02f) {
            for (i = 0; i < 28; i++) {
                f32 u = (f32)i * (1.0f / 28.0f), h = minf(flt_curve(ftype, cut_live, res, u), flt_curve(ftype, cut_live, res, u + 0.0205f));
                h = h * minf(act_env, 1.0f) * (bh - 20.0f) - 3.0f;
                if (h > 1.5f) g_rect(bx + 6.0f + u * (bw - 12.0f), flr - h, 4.5f, h, 0.24f * intro);
            }
        }

        /* Blazing subpixel-antialiased g_line response curve (56 clean segments, cached when params are steady!) */
        {
            uint32_t ck = 0x20000000u | ((uint32_t)(ftype & 7) << 20) |
                          ((uint32_t)(int)(cut_live * 511.0f + 0.5f) << 10) |
                          (uint32_t)(int)(res * 511.0f + 0.5f);
            if (scope_ckey != ck) {
                scope_ckey = ck;
                for (i = 0; i <= 56; i++) {
                    f32 u = (f32)i * (1.0f / 56.0f);
                    scope_cy[i] = (uint8_t)iclamp((int)(flt_curve(ftype, cut_live, res, u) * 240.0f + 0.5f), 0, 240);
                }
            }
            for (i = 0; i <= 56; i++) {
                f32 u = (f32)i * (1.0f / 56.0f);
                f32 gx = bx + 6.0f + u * (bw - 12.0f);
                f32 gy = lerpf(flr, top_y, (f32)scope_cy[i] * (1.0f / 240.0f));
                if (i > 0) g_line(px, py, gx, gy, 2.3f, intro);
                px = gx; py = gy;
            }
        }
        return;
    }

    /* FULL-WIDTH 232px FIXED STUDIO SCOPE AMP ENVELOPE (Zero jagged left line, ZERO cliff, ALL 4 knobs live!) */
    {
        f32 atk = clampf((f32)ts->amp[0] * 0.01f, 0.0f, 1.0f);
        f32 dec = clampf((f32)ts->amp[1] * 0.01f, 0.0f, 1.0f);
        f32 rel = clampf((f32)ts->amp[2] * 0.01f, 0.0f, 1.0f);
        f32 drv = clampf((f32)ts->amp[3] * 0.01f, 0.0f, 1.0f);
        int is_inf = sus < 0 && ts->amp[1] >= 95u;
        f32 xL = bx + 10.0f, xR = bx + bw - 10.0f, wIn = xR - xL;
        f32 yTop = by + 13.0f, yBot = by + bh - 24.0f;
        f32 aW = 5.0f + atk * (wIn * 0.28f);
        f32 dW = is_inf ? (wIn * 0.30f) : (20.0f + dec * (wIn * 0.42f));
        f32 rW = 14.0f + rel * (wIn * 0.26f);
        f32 sumW = aW + dW + rW;
        f32 aX, dX, rX, susL, px, py;

        if (sumW > wIn) {
            f32 scf = wIn / sumW;
            aW *= scf; dW *= scf; rW *= scf;
        }
        aX = xL + aW;
        dX = aX + dW;
        rX = dX + rW;
        susL = sus >= 0 ? (f32)sus * 0.01f : is_inf ? 1.0f : 0.22f;
        if (sus >= 0) drv = susL;

        g_rect(xL, (yTop + yBot) * 0.5f, wIn, 1.0f, 0.13f * intro);
        if (sus == AMP_IS_303) {
            const f32 k[4] = {atk, dec, rel, drv};
            draw_amp_303(k, clampf((f32)ts->src[3] * 0.01f, 0.0f, 1.0f), xL, wIn, yTop, yBot, intro);
            goto meter;
        }
        /* Soft shaded fill under curve (cached 56-col exp2fx ADSR envelope when ATK/DEC/REL/SUS are steady!) */
        {
            int ncols = ((int)wIn + 3) / 4;
            uint32_t ck = 0x30000000u | ((uint32_t)ts->amp[0] << 21) | ((uint32_t)ts->amp[1] << 14) |
                          ((uint32_t)ts->amp[2] << 7) | (uint32_t)(sus >= 0 ? (sus & 127) : 127);
            if (ncols > 58) ncols = 58;
            if (scope_ckey != ck) {
                int c;
                scope_ckey = ck;
                for (c = 0; c < ncols; c++) {
                    f32 x = xL + (f32)(c * 4) + 1.0f, ev = 0.0f;
                    if (x <= aX) ev = (aX > xL + 0.5f) ? (x - xL) / (aX - xL) : 1.0f;
                    else if (x <= dX) {
                        if (is_inf) ev = 1.0f;
                        else {
                            f32 ud = (x - aX) / maxf(1.0f, dX - aX);
                            f32 em = (exp2fx(-ud * 6.0f) - 0.015625f) * (1.0f / 0.984375f);
                            ev = susL + (1.0f - susL) * clampf(em, 0.0f, 1.0f);
                        }
                    } else if (x <= rX) {
                        f32 ur = (x - dX) / maxf(1.0f, rX - dX);
                        f32 em = (exp2fx(-ur * 6.4f) - 0.01184f) * (1.0f / 0.98816f);
                        ev = susL * clampf(em, 0.0f, 1.0f);
                    }
                    scope_cy[c] = (uint8_t)iclamp((int)(ev * 240.0f + 0.5f), 0, 240);
                }
            }
            for (i = 0; i < ncols; i++) {
                if (scope_cy[i] > 2u) {
                    int xi = (int)xL + i * 4, k;
                    f32 y = lerpf(yBot, yTop, (f32)scope_cy[i] * (1.0f / 240.0f));
                    f32 fa = (0.14f + 0.08f * act_env) * intro;
                    for (k = 0; k < 4 && (f32)(xi + k) < xL + wIn; k++)
                        g_vspan(xi + k, y + 1.0f, yBot, fa);
                }
            }
        }

        /* Razor-sharp subpixel-antialiased Attack -> Decay -> Release g_line stroke (ZERO jagged left edge!) */
        g_line(xL, yBot, aX, yTop, 2.4f, intro);
        px = aX; py = yTop;
        for (i = 1; i <= 20; i++) {
            f32 ud = (f32)i * (1.0f / 20.0f);
            f32 ev = is_inf ? 1.0f : (susL + (1.0f - susL) * clampf((exp2fx(-ud * 6.0f) - 0.015625f) * (1.0f / 0.984375f), 0.0f, 1.0f));
            f32 gx = aX + ud * (dX - aX);
            f32 gy = lerpf(yBot, yTop, ev);
            g_line(px, py, gx, gy, 2.4f, intro);
            px = gx; py = gy;
        }
        for (i = 1; i <= 16; i++) {
            f32 ur = (f32)i * (1.0f / 16.0f);
            f32 ev = susL * clampf((exp2fx(-ur * 6.4f) - 0.01184f) * (1.0f / 0.98816f), 0.0f, 1.0f);
            f32 gx = dX + ur * (rX - dX);
            f32 gy = lerpf(yBot, yTop, ev);
            g_line(px, py, gx, gy, 2.4f, intro);
            px = gx; py = gy;
        }
        if (rX < xR - 0.5f)
            g_line(rX, yBot, xR, yBot, 2.0f, 0.72f * intro);

        /* Live square cursor riding Attack -> Decay -> Release! (a drum and the JUNO have envelopes
         * of their own: it would not follow the line) */
        if (act_on && act_env > 0.02f && sus == AMP_IS_STRIP) {
            f32 dot_x = clampf(xL + act_age * 115.0f, xL + 2.0f, rX);
            f32 dot_y = lerpf(yBot, yTop, clampf(act_env, 0.0f, 1.0f));
            g_rect(dot_x - 3.0f, dot_y - 3.0f, 6.0f, 6.0f, 1.0f);
        }

        /* Crisp full-width DRIVE meter matching Studio Scope chrome! */
meter:
        g_text(xL, by + bh - 15.0f, sus >= 0 ? "SUST" : "DRIVE", 10.0f, 1.4f, 0.80f * intro, 0);
        o_box(xL + 50.0f, by + bh - 15.0f, wIn - 50.0f, 11.0f, 1.0f, 0.50f * intro);
        if (drv > 0.01f)
            g_rect(xL + 52.0f, by + bh - 13.0f, (wIn - 54.0f) * drv, 7.0f, intro);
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

    {
        uint32_t ck = 0x40000000u | ((uint32_t)(wave & 7) << 12) | (uint32_t)(ts->lfo[2] & 255u);
        f32 dep_s = (absf(depth) < 0.08f ? 0.32f : clampf(depth, -1.0f, 1.0f));
        if (scope_ckey != ck) {
            scope_ckey = ck;
            for (i = 0; i <= 54; i++) {
                f32 p = (f32)i * (1.0f / 54.0f), v;
                switch (wave) {
                case 1: v = 4.0f * absf(p - 0.5f) - 1.0f; break;
                case 2: v = 1.0f - 2.0f * p; break;
                case 3: v = p < 0.5f ? 1.0f : -1.0f; break;
                case 4: v = ((i / 7) & 1) ? 0.72f : -0.55f; break;
                case 5: v = tsin(p) * 0.6f + tsin(p * 2.3f + 0.2f) * 0.35f; break;
                default: v = tsin(p); break;
                }
                scope_cy[i] = (uint8_t)iclamp((int)((0.5f - 0.5f * clampf(v * dep_s, -1.0f, 1.0f)) * 240.0f + 0.5f), 0, 240);
            }
        }
        for (i = 0; i <= 54; i++) {
            f32 p = (f32)i * (1.0f / 54.0f);
            f32 gx = bx + 6.0f + p * (bw - 12.0f);
            f32 gy = cy + ((f32)scope_cy[i] * (1.0f / 120.0f) - 1.0f) * (bh * 0.38f);
            if (i > 0) g_line(px, py, gx, gy, 2.2f, intro);
            px = gx; py = gy;
        }
    }
    {
        f32 mp = clampf(lfo_ph, 0.0f, 1.0f);
        f32 dx = bx + 6.0f + mp * (bw - 12.0f);
        f32 dy = cy - clampf(lfo_val, -1.0f, 1.0f) * (bh * 0.38f);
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

/* ---- Reusable Elektron 4-Bay Segmented Console (FX, ARP, KEYS, ALL GLO TABS) ---------- */
SMALL void ui_draw_param_bays4_rect(const UiParamBay specs[4], int active_knob, f32 intro, f32 pulse, f32 by, f32 bh)
{
    static const f32 BX[4] = { 8.0f, 66.0f, 124.0f, 182.0f };
    const f32 bw = 50.0f;
    const f32 span = maxf(40.0f, bh - 20.0f);    /* 106.0f at bh=126, 83.0f at bh=103 */
    f32 p_l = clampf(pulse, 0.0f, 1.0f);
    int col;

    for (col = 0; col < 4; col++) {
        const UiParamBay *sp = &specs[col];
        f32 x = BX[col];
        int hi = (col == active_knob);
        if (sp->kind == BAY_EMPTY) continue;     /* a knob with nothing on it */
        o_box(x, by, bw, bh, hi ? 1.5f : 1.0f, (hi ? 0.92f : 0.42f) * intro);
        if (hi)
            g_rect(x + 14.0f, by + 2.0f, bw - 28.0f, 2.0f, intro);

        if (sp->kind == BAY_BIPOLAR) {
            f32 v = clampf(sp->val, -1.0f, 1.0f);
            f32 mid_y = by + bh * 0.5f;
            f32 step = (bh - 18.0f) * (1.0f / 12.0f);
            f32 sh = maxf(4.0f, step * 0.667f);
            int lit = (int)(absf(v) * 6.0f + 0.5f);
            int s;
            g_rect(x + 3.0f, mid_y, bw - 6.0f, 1.0f, 0.45f * intro);
            for (s = 0; s < 6; s++) {
                int up_on = (v > 0.01f) && (s < lit);
                int dn_on = (v < -0.01f) && (s < lit);
                g_rect(x + 7.0f, mid_y - (sh + 4.0f) - (f32)s * step, bw - 14.0f, sh, (up_on ? 0.96f : 0.13f) * intro);
                g_rect(x + 7.0f, mid_y + 4.0f        + (f32)s * step, bw - 14.0f, sh, (dn_on ? 0.96f : 0.13f) * intro);
            }
            g_text(x + bw - 3.0f, by + 2.5f,        "+", 7.0f, 1.15f, 0.45f * intro, 2);
            g_text(x + bw - 3.0f, by + bh - 9.0f,   "-", 7.0f, 1.15f, 0.45f * intro, 2);
        } else if (sp->kind == BAY_UNIPOLAR) {
            f32 v = clampf(sp->val, 0.0f, 1.0f);
            f32 step = (bh - 12.0f) * (1.0f / 12.0f);
            f32 sh = maxf(4.5f, step * 0.684f);
            int lit = (int)(v * 12.0f + 0.5f);
            int s;
            for (s = 0; s < 12; s++) {
                f32 sy = by + bh - (sh + 2.5f) - (f32)s * step;
                int on = s < lit;
                int is_top = (s == lit - 1 && lit > 0);
                f32 br = on ? (is_top ? 1.0f : minf(1.0f, 0.76f + (v > 0.01f ? p_l * 0.18f : 0.0f))) : 0.12f;
                g_rect(x + 7.0f, sy, bw - 14.0f, sh, br * intro);
            }
            if (lit == 0)
                g_rect(x + 10.0f, by + bh - 6.0f, bw - 20.0f, 2.0f, 0.42f * intro);
        } else {
            int n = sp->n_steps >= 2 ? sp->n_steps : 2;
            int idx = (int)(sp->val + 0.5f);
            if (idx < 0) idx = 0;
            if (idx >= n) idx = n - 1;
            if (n <= 12) {
                f32 pitch = (n == 8 && bh >= 120.0f) ? 14.0f : minf(18.0f, span / (f32)(n - 1));
                f32 span_h = pitch * (f32)(n - 1);
                f32 y_bot = (n == 8 && bh >= 120.0f) ? (by + bh - 14.0f) : (by + bh * 0.5f + span_h * 0.5f - 2.5f);
                int st_i;
                for (st_i = 0; st_i < n; st_i++) {
                    f32 sy = y_bot - (f32)st_i * pitch;
                    if (st_i == idx) {
                        g_rect(x + 6.0f,      sy - 1.0f, bw - 12.0f, 7.0f, 1.0f * intro);
                        g_rect(x + 2.0f,      sy + 1.0f, 3.0f,       3.0f, 0.90f * intro);
                        g_rect(x + bw - 5.0f, sy + 1.0f, 3.0f,       3.0f, 0.90f * intro);
                    } else {
                        g_rect(x + 14.0f, sy + 1.0f, bw - 28.0f, 3.0f, 0.25f * intro);
                    }
                }
            } else {
                /* High-count enums (e.g. MIDI CHAN 17): 12 evenly spaced guide ticks + sliding active bar */
                f32 u = (f32)idx / (f32)(n - 1);
                f32 sy_a = (by + bh - 13.0f) - u * span;
                int g;
                for (g = 0; g < 12; g++) {
                    f32 gy = (by + bh - 13.0f) - (f32)g * (span / 11.0f);
                    g_rect(x + 14.0f, gy + 1.0f, bw - 28.0f, 2.0f, 0.22f * intro);
                }
                g_rect(x + 6.0f,      sy_a - 1.0f, bw - 12.0f, 7.0f, 1.0f * intro);
                g_rect(x + 2.0f,      sy_a + 1.0f, 3.0f,       3.0f, 0.90f * intro);
                g_rect(x + bw - 5.0f, sy_a + 1.0f, 3.0f,       3.0f, 0.90f * intro);
            }
        }

        /* Optional FX pattern-base marker hairline inside bay */
        if (sp->base_val >= 0.0f && sp->base_val <= 1.0f) {
            f32 my = (by + bh - 6.0f) - sp->base_val * (bh - 12.0f);
            g_rect(x + 2.0f, my, bw - 4.0f, 1.5f, 0.85f * intro);
        }
    }
}

SMALL void ui_draw_param_bays4(const UiParamBay specs[4], int active_knob, f32 intro, f32 pulse)
{
    ui_draw_param_bays4_rect(specs, active_knob, intro, pulse, 52.0f, 126.0f);
}
