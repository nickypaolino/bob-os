/* h1 - TIDE: the pad. Detuned saws through a slow filter, and a night sea under whatever the
 * algorithm hangs in the sky. The keyboard lies across the water: every note lifts a swell at its
 * own place and lights a star above it.
 *
 *   K1 GLOW    filter cutoff                           the moon climbs and fills
 *   K2 HALO    resonance                               rings around it
 *   K3 DRIFT   detune and wander                       the sea gets choppy
 *   K4 SURGE   slow swells of filter and level         the whole sea heaves
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 cut, q, det, drift, surge;
} D;

static SMALL void tide_block(const Blk *b)
{
    D.algo = iclamp(b->algo, 0, NALGO - 1);
    D.cut = 70.0f * exp2fx(b->k[0] * 7.3f);
    D.q = 0.65f + b->k[1] * b->k[1] * 9.0f;
    D.det = 0.03f + 0.42f * b->k[2] * b->k[2];           /* semitones */
    D.drift = b->k[2];
    D.surge = b->k[3];
}

static SMALL void tide_note(Voice *v, const Blk *b)
{
    (void)b;
    if (!v->u[0]) v->u[0] = 0x51ED270Bu + v->idx * 3571u;
    if (v->env < 0.001f) {
        v->s[0] = v->s[1] = v->s[7] = v->s[8] = v->s[9] = 0.0f;
        v->ph[0] = v->r1;
        v->ph[1] = fractf(v->r1 * 1.73f + v->r2 * 0.41f);
        v->ph[2] = fractf(v->r2 * 1.37f + v->r1 * 0.59f);
        v->ph[3] = fractf(v->r1 * 0.83f + v->r2 * 1.17f);
        v->s[6] = fractf(v->r1 * 0.47f + v->r2 * 1.91f);
        v->ph[4] = v->r1;
        v->ph[5] = v->r2;
    }
}

static void tide_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf f, f2;
    f32 pitch = v->pitch + b->bend, det = D.det, cut, oct = 0.0f, l1, l2, amp, bpmix = 0.0f, nz = 0.0f, sub = 0.0f, hi = 0.0f, duty = 0.5f;
    f32 da, db, dc, dd, de, pa = v->ph[0], pb = v->ph[1], pc = v->ph[2], pd = v->ph[3], pe = v->s[6], hp = v->s[7], q = D.q, shim = 0.0f;
    f32 hpk = onepole_k(1.0f / (H1_TAU * 40.0f), b->sr);
    f32 g_hi2 = 0.0f, g_hi3 = 0.0f, g_hi4 = 0.0f, glass_env = 0.0f;
    int i, algo = D.algo;

    /* Decoupled pitch wander: gentle on harmonic pads, full on FOG */
    v->s[3] += (rng_s(&v->u[0]) - v->s[3]) * 0.004f;
    v->s[2] += (v->s[3] - v->s[2]) * 0.01f;
    pitch += v->s[2] * D.drift * (algo == 5 ? 2.2f : (0.45f * D.drift));
    v->ph[4] = fractf(v->ph[4] + (0.07f + 0.5f * D.surge * D.surge) * (0.8f + 0.4f * v->r2) * (f32)n * b->isr);
    v->ph[5] = fractf(v->ph[5] + 0.31f * (f32)n * b->isr);
    l1 = tsin(v->ph[4]);
    l2 = tsin(v->ph[5]);
    /* Skip forced slow filter-bloom attack on BRASS, COMET, PLUCK & SUPERSAW */
    oct = D.surge * 1.8f * l1 - ((algo == 1 || algo == 6 || algo == 7 || algo == 8) ? 0.0f : 1.3f * exp2fx(-v->age * 1.6f));
    amp = 1.0f - 0.4f * D.surge * (0.5f - 0.5f * tsin(v->ph[4] + 0.2f));

    switch (algo) {
    default: sub = 0.5f; break;                                       /* MOON */
    case 1: {                                                         /* BRASS: Oberheim/Prophet warm swelling poly-brass */
        f32 br_open = 1.0f - exp2fx(-v->age * 22.0f);
        sub = 0.22f;
        oct += (1.35f * br_open * (0.38f + 0.62f * exp2fx(-v->age * 2.2f)) - 0.85f * exp2fx(-v->age * 26.0f)) * (0.55f + 0.45f * VEL_FM(v));
        break;
    }
    case 2: bpmix = 0.6f; duty = 0.5f + 0.38f * l2; break;            /* ECLIPSE */
    case 3: shim = sat(v->age * 0.6f) * (0.5f + 0.5f * l2); oct += 0.5f * l2; break;   /* AURORA */
    case 4:                                                           /* GLASS PAD: PPG/D-50 warm digital-analog glassy choral pad */
        duty = 0.35f + 0.22f * l2;
        oct += 0.35f * l2 + 0.6f * exp2fx(-v->age * 4.5f);
        break;
    case 5: nz = 0.9f; bpmix = 0.7f; sub = 0.45f; oct += (pitch - 60.0f) * (1.0f / 14.0f); break;   /* FOG */
    case 6: pitch += 12.0f * exp2fx(-v->age * 8.0f); oct += 3.2f * exp2fx(-v->age * 2.6f); break;   /* COMET */
    case 7:                                                           /* PLUCK: tight melodic-techno detuned saw pluck */
        det = 0.06f + 0.28f * D.drift;
        oct = D.surge * 1.0f * l1 + (2.6f + 1.1f * VEL_FM(v)) * exp2fx(-v->age * (6.5f - 2.5f * D.surge));
        amp *= 0.32f + 0.68f * exp2fx(-v->age * 3.5f);
        break;
    case 8: det = 0.14f + 0.55f * D.drift; oct += 0.8f; break;        /* SUPERSAW: 5-osc + 40 Hz HPF */
    }
    if (algo == 5) amp *= 2.2f;
    cut = D.cut * exp2fx(oct + (pitch - 60.0f) * (1.0f / 30.0f));
    if (v->age == 0.0f && (algo == 1 || algo == 7))
        v->s[4] = cut;
    v->s[4] += (cut - v->s[4]) * 0.25f;
    svf_set(&f, v->s[4], q, b->isr);
    if (algo == 4)
        svf_set(&f2, clampf(750.0f + 550.0f * (0.5f + 0.5f * l2), 300.0f, 2400.0f), 3.2f, b->isr);
    else
        f2.g = f2.k = f2.a1 = f2.a2 = f2.a3 = 0.0f;

    da = minf(mtof(pitch) * b->isr, 0.45f);
    db = minf(da * exp2fx(det * (1.0f / 12.0f)), 0.45f);
    dc = da * exp2fx(-det * 0.8f * (1.0f / 12.0f));
    dd = algo == 8 ? minf(da * exp2fx(det * 1.65f * (1.0f / 12.0f)), 0.45f)
                   : (algo == 4 ? minf(da * 2.0f, 0.45f)
                   : (sub > 0.0f ? da * 0.5f : (shim > 0.0f ? minf(da * 3.0f, 0.45f) : minf(da * 2.0f, 0.45f))));
    de = algo == 4 ? minf(da * 3.01f, 0.45f) : da * exp2fx(-det * 1.55f * (1.0f / 12.0f));
    if (algo == 4) {
        g_hi2 = sat((0.44f - da * 2.0f) * 16.0f);
        g_hi3 = sat((0.44f - da * 3.01f) * 16.0f);
        g_hi4 = sat((0.44f - da * 4.0f) * 16.0f);
        glass_env = 0.42f * exp2fx(-v->age * 4.2f) + 0.48f * (0.5f + 0.5f * l2);
    }

    for (i = 0; i < n; i++) {
        f32 x, lo, bp;
        switch (algo) {
        case 2: x = 0.5f * (pulse_bl(pa, da, duty) + pulse_bl(pb, db, 1.0f - duty * 0.9f)); break;
        case 4: x = 0.32f * (saw_bl(pa, da) + saw_bl(pb, db) + pulse_bl(pc, dc, duty)); break;
        case 5: x = 0.12f * saw_bl(pa, da); break;
        case 8: x = 0.25f * (saw_bl(pa, da) + saw_bl(pb, db) + saw_bl(pc, dc) + saw_bl(pd, dd) + saw_bl(pe, de)); break;
        default: x = 0.36f * (saw_bl(pa, da) + saw_bl(pb, db) + saw_bl(pc, dc)); break;
        }
        if (sub > 0.0f) x += sub * tsin(pd);
        else if (hi > 0.0f) x += hi * saw_bl(pd, dd);
        if (nz > 0.0f) x += nz * noise_s(&v->u[0]);
        SVF_TICK(f, &v->s[0], x, lo, bp);
        x = lo + (bp - lo) * bpmix;
        if (algo == 4) {
            f32 b_lo, b_bp, glass;
            SVF_TICK(f2, &v->s[8], 0.35f * noise_s(&v->u[0]) + 0.45f * pulse_bl(pa, da, duty), b_lo, b_bp);
            (void)b_lo;
            glass = (0.28f * g_hi2 * tsin(pd) + 0.18f * g_hi4 * tsin(pd * 2.0f) + 0.15f * g_hi3 * tsin(pe)) * glass_env;
            x = lo * 1.18f + (glass + 0.22f * b_bp) * (0.45f + 0.55f * sat(D.cut * (1.0f / 2000.0f)));
        }
        if (algo == 7)
            x += 0.14f * exp2fx(-v->age * 80.0f) * tsin(pa);
        if (algo == 8) {
            hp += (x - hp) * hpk;
            x -= hp;
        }
        if (shim > 0.0f) x += 0.16f * shim * (tsin(pd) + 0.6f * tsin(pd * 2.0f));
        out[i] = x * amp;
        pa += da; if (pa >= 1.0f) pa -= 1.0f;
        pb += db; if (pb >= 1.0f) pb -= 1.0f;
        pc += dc; if (pc >= 1.0f) pc -= 1.0f;
        pd += dd; if (pd >= 1.0f) pd -= 1.0f;
        pe += de; if (pe >= 1.0f) pe -= 1.0f;
    }
    v->ph[0] = pa; v->ph[1] = pb; v->ph[2] = pc; v->ph[3] = pd;
    v->s[6] = pe; v->s[7] = hp;
}

/* ---- stereo chorus post (2 KB .bss) ----------------------------------------------------- */
#define TIDE_CH_N 256u
static f32 tide_ch_buf[2][TIDE_CH_N];
static uint32_t tide_ch_w;
static f32 tide_ch_ph, tide_dl_p = 96.0f, tide_dr_p = 96.0f;
static f32 tide_lp1_l, tide_lp2_l, tide_lp1_r, tide_lp2_r;

static void tide_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 wet = 0.22f + 0.36f * D.drift + (D.algo == 8 ? 0.16f : 0.0f);
    f32 dt = (f32)n * b->isr, k140 = onepole_k(1.0f / (H1_TAU * 140.0f), b->sr);
    f32 dl_tgt, dr_tgt, dl, dr, ddl, ddr, inv_n = 1.0f / (f32)n;
    int i;
    tide_ch_ph = fractf(tide_ch_ph + (0.38f + 0.45f * D.surge) * dt);
    dl_tgt = 96.0f + (28.0f + 44.0f * D.drift) * tsin(tide_ch_ph);
    dr_tgt = 96.0f + (28.0f + 44.0f * D.drift) * tsin(tide_ch_ph + 0.33f);
    dl = tide_dl_p;
    dr = tide_dr_p;
    ddl = (dl_tgt - dl) * inv_n;
    ddr = (dr_tgt - dr) * inv_n;
    for (i = 0; i < n; i++) {
        f32 xl = l[i], xr = r[i], hp_l, hp_r, sub_mono, rd_l, rd_r, fl, fr, cl, cr;
        uint32_t wl = tide_ch_w & (TIDE_CH_N - 1u);
        uint32_t i0, i1;

        /* 140 Hz LR2 mono-sub crossover: <140 Hz stays dead-center mono, >140 Hz feeds stereo BBD chorus */
        tide_lp1_l += (xl - tide_lp1_l) * k140;
        tide_lp2_l += (tide_lp1_l - tide_lp2_l) * k140;
        hp_l = xl - 2.0f * tide_lp1_l + tide_lp2_l;
        tide_lp1_r += (xr - tide_lp1_r) * k140;
        tide_lp2_r += (tide_lp1_r - tide_lp2_r) * k140;
        hp_r = xr - 2.0f * tide_lp1_r + tide_lp2_r;
        sub_mono = -0.5f * (tide_lp2_l + tide_lp2_r);

        tide_ch_buf[0][wl] = hp_l;
        tide_ch_buf[1][wl] = hp_r;

        rd_l = (f32)wl - dl;
        if (rd_l < 0.0f) rd_l += (f32)TIDE_CH_N;
        i0 = (uint32_t)rd_l & (TIDE_CH_N - 1u);
        i1 = (i0 + 1u) & (TIDE_CH_N - 1u);
        fl = rd_l - (f32)(uint32_t)rd_l;
        cl = lerpf(tide_ch_buf[0][i0], tide_ch_buf[0][i1], fl);

        rd_r = (f32)wl - dr;
        if (rd_r < 0.0f) rd_r += (f32)TIDE_CH_N;
        i0 = (uint32_t)rd_r & (TIDE_CH_N - 1u);
        i1 = (i0 + 1u) & (TIDE_CH_N - 1u);
        fr = rd_r - (f32)(uint32_t)rd_r;
        cr = lerpf(tide_ch_buf[1][i0], tide_ch_buf[1][i1], fr);

        l[i] = sub_mono + hp_l * (1.0f - 0.25f * wet) + cr * wet;
        r[i] = sub_mono + hp_r * (1.0f - 0.25f * wet) + cl * wet;
        tide_ch_w++;
        dl += ddl;
        dr += ddr;
    }
    tide_dl_p = dl_tgt;
    tide_dr_p = dr_tgt;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define TIDE_NLINE 7
#define TIDE_NPT   84
#define K_TENT_N   32
#define K_HINGE    20
static f32 tide_poly[2 * TIDE_NPT], tide_col_y[FB_W];
static f32 tide_swell[NVOICE], tide_swx[NVOICE], tide_lev, tide_emp, tide_eye_o, tide_eye_x, tide_eye_xv;
static f32 tide_hz = 104.0f, tide_hzv, tide_comet_u, tide_comet_v;
static uint32_t tide_seen, tide_bolt_seed;
static uint32_t tide_egg_seen;
static f32 tide_egg_t, tide_egg_cd, tide_egg_clk, tide_hold_t, tide_low_t[5];
static int tide_low_i, tide_low_n, tide_egg_armed, tide_egg_done;

static inline f32 tide_hsh32(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static inline f32 tide_key_x(f32 pitch)
{
    return 20.0f + clampf((pitch - 36.0f) / 48.0f, 0.0f, 1.0f) * 200.0f;
}

static APART f32 tide_env_pulse(f32 f, f32 f0, f32 f1, f32 f2, f32 f3)
{
    if (f < f0 || f > f3) return 0.0f;
    if (f < f1) return smooth01((f - f0) / (f1 - f0));
    if (f > f2) return 1.0f - smooth01((f - f2) / (f3 - f2));
    return 1.0f;
}

static APART void tide_quad_paint0(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3)
{
    f32 p[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    g_fill(p, 4, 0.0f);
}

static APART void tide_draw_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 w, f32 a, f32 jag_amp, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 l2 = dx * dx + dy * dy;
    f32 il, px, py, pts[2 * 12];
    int i;
    if (l2 < 1.0f || a < 0.01f)
        return;
    il = rsqrtf(l2);
    px = -dy * il;
    py = dx * il;
    for (i = 0; i < 12; i++) {
        f32 u = (f32)i / 11.0f;
        f32 env = 1.0f - absf(u * 2.0f - 1.0f);
        f32 jag = (i == 0 || i == 11) ? 0.0f : (tide_hsh32(seed + (uint32_t)i * 37u) - 0.5f) * 2.0f * jag_amp * env;
        pts[2 * i] = lerpf(x0, x1, u) + px * jag;
        pts[2 * i + 1] = lerpf(y0, y1, u) + py * jag;
    }
    g_mode(G_ADD);
    for (i = 0; i < 11; i++)
        g_beam(pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], w * 3.8f, w * 3.8f, a * 0.42f, a * 0.42f, 1.0f);
    g_mode(G_MAX);
    g_poly(pts, 12, 0, w, sat(a));
}

static APART void tide_sky(const Vis *vis, f32 ex, f32 ey, f32 ER, f32 H, f32 beat_p, f32 mt, f32 boost)
{
    f32 t = vis->t, glow = vis->k[0], halo = vis->k[1], drift = vis->k[2];
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    f32 algo_a = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    int i;

    /* 1. Abyssal EMP Eclipse Sky */
    g_mode(G_ADD);
    g_glow(ex, ey, ER * (2.6f + 1.2f * glow + 1.0f * boost),
           sat(0.24f + 0.24f * glow + 0.20f * tide_lev + 0.14f * beat_p + 0.34f * boost));
    g_mode(G_MAX);

    for (i = 0; i < 16; i++) {
        f32 sx = tide_hsh32((uint32_t)i + 401u) * 232.0f + 4.0f;
        f32 sy = 6.0f + tide_hsh32((uint32_t)i + 451u) * maxf(10.0f, H - 18.0f);
        f32 tw = 0.4f + 0.6f * sin_turns(t * 0.4166667f + tide_hsh32((uint32_t)i + 491u) * 3.0f);
        g_disc(sx, sy, 0.9f, (0.20f + 0.35f * tw) * (1.0f - 0.4f * sat(1.0f - absf(sx - ex) / 60.0f)));
    }

    /* Algorithm sky atmosphere beneath/around the eclipse */
    if (algo == 3) {                             /* AURORA: shimmering vertical curtains */
        g_mode(G_ADD);
        for (i = 0; i < 20; i++) {
            f32 ax = 8.0f + (f32)i * 11.8f;
            f32 w = sin_turns(ax * 0.006f + t * 0.14f) + 0.5f * sin_turns(ax * 0.015f - t * 0.22f);
            f32 top = 12.0f + 14.0f * w;
            f32 len = (24.0f + 46.0f * glow + 18.0f * tide_lev) * (0.4f + 0.6f * sin_turns(ax * 0.012f + t * 0.2f));
            f32 aa = (0.12f + 0.14f * glow) * algo_a * (0.4f + 0.6f * drift);
            g_beam(ax, top, ax + 5.0f * w, minf(top + len, H - 2.0f), 2.5f, 4.5f, sat(aa), 0.0f, 1.0f);
        }
        g_mode(G_MAX);
    } else if (algo == 4) {                      /* STORM: slanting rain + note lightning */
        for (i = 0; i < 14; i++) {
            f32 h = tide_hsh32((uint32_t)i + 551u);
            f32 u = fractf(h + t * (0.8f + 0.5f * h));
            f32 ry = 4.0f + u * (H - 8.0f);
            f32 rx = 12.0f + tide_hsh32((uint32_t)i + 581u) * 216.0f - u * 16.0f;
            g_beam(rx + 6.0f, maxf(2.0f, ry - 12.0f), rx, ry, 0.9f, 1.3f, 0.0f, 0.36f * algo_a, 0.0f);
        }
        if (tide_emp > 0.12f) {
            f32 lxy[2 * 6], bx = tide_key_x(vis->last_pitch);
            uint32_t s = tide_bolt_seed | 1u;
            for (i = 0; i < 6; i++) {
                lxy[2 * i] = bx + (i == 0 || i == 5 ? 0.0f : rng_s(&s) * 14.0f);
                lxy[2 * i + 1] = (H - 2.0f) * (f32)i / 5.0f;
            }
            g_poly(lxy, 6, 0, 2.0f, 0.85f * tide_emp * algo_a);
        }
    } else if (algo == 6) {                      /* COMET: arcing across the EMP sky */
        f32 an = 0.52f + tide_comet_u * 0.46f;
        f32 cx = 120.0f + 135.0f * cos_turns(an), cy = H + 8.0f + 98.0f * sin_turns(an);
        g_comet(cx, cy, 4.2f + 1.8f * tide_lev, sin_turns(an), -cos_turns(an),
                38.0f + 56.0f * glow + 32.0f * tide_lev, 8.0f + 12.0f * glow, 0.85f * algo_a, t, 0.61f);
    } else if (algo == 1) {                      /* SUN: rotating solar corona rays */
        for (i = 0; i < 12; i++) {
            f32 an = (f32)i / 12.0f + t * 0.04f, c = cos_turns(an), s = sin_turns(an);
            f32 l1 = ER + 10.0f + 16.0f * glow + 14.0f * tide_lev * (0.5f + 0.5f * sin_turns(t * 0.8f + (f32)i * 0.3f));
            g_line(ex + c * (ER + 2.0f), ey + s * (ER + 2.0f), ex + c * l1, ey + s * l1, 1.8f, 0.55f * algo_a);
        }
    }

    if (tide_emp > 0.05f) {
        g_mode(G_ADD);
        for (i = 0; i < 4; i++) {
            f32 ry = 14.0f + tide_hsh32((uint32_t)(maxf(0.0f, t) * 20.0f) * 11u + (uint32_t)i) * maxf(12.0f, H - 12.0f);
            g_line(0.0f, ry, 240.0f, ry, 1.3f, 0.24f * tide_emp);
        }
        g_mode(G_MAX);
    }

    for (i = 0; i < 3; i++) {
        f32 ph = fractf(t * 0.4166667f * 0.5f + (f32)i * 0.333f);
        f32 rr = ER + 8.0f + ph * (44.0f + 38.0f * halo);
        g_ring(ex, ey, rr, 1.5f - 0.3f * (f32)i,
               sat((0.28f + 0.52f * halo + 0.25f * tide_emp + 0.20f * boost) * (1.0f - ph * 0.65f)));
    }
    if (tide_emp > 0.02f) {
        f32 er = ER + (1.0f - tide_emp) * 118.0f;
        g_ring(ex, ey, er, 2.2f * tide_emp + 0.8f, 0.85f * tide_emp);
    }
    g_mode(G_PAINT);
    g_disc(ex, ey, ER, 0.0f);
    if (algo == 0) {                             /* MOON: subtle crescent shadow offset */
        g_mode(G_MAX);
        g_disc(ex, ey, ER * 0.92f, 0.26f * algo_a);
        g_mode(G_PAINT);
        g_disc(ex - ER * (0.38f + 0.40f * glow), ey - ER * 0.14f, ER * 0.94f, 0.0f);
    }
    g_mode(G_MAX);
    g_ring(ex, ey, ER, 2.6f + 1.2f * beat_p + 0.8f * boost, 1.0f);
    g_arc(ex, ey, ER + 5.0f, fractf(t * 0.4166667f) - 0.12f, fractf(t * 0.4166667f) + 0.14f, 1.8f, 0.85f);
    g_arc(ex, ey, ER + 5.0f, fractf(t * 0.4166667f) + 0.38f, fractf(t * 0.4166667f) + 0.64f, 1.8f, 0.85f);

    if (algo == 5) {                             /* FOG: soft drifting mist ribbons across the upper sky */
        for (i = 0; i < 4; i++) {
            f32 fy = 18.0f + (f32)i * 20.0f + 4.0f * sin_turns(t * 0.12f + (f32)i * 0.3f);
            f32 fx = fractf(tide_hsh32((uint32_t)i + 611u) + t * (0.04f + 0.02f * (f32)(i & 1))) * 340.0f - 100.0f;
            g_mode(G_PAINT);
            g_beam(fx, fy, fx + 95.0f, fy, 7.0f, 7.0f, 0.55f * algo_a, 0.55f * algo_a, 1.0f);
            g_mode(G_MAX);
            g_line(fx + 6.0f, fy, fx + 89.0f, fy, 1.2f, 0.25f * algo_a);
        }
    }
}

static APART void tide_sub_eye(f32 ph0, f32 ph1, f32 drift, f32 glow, f32 ab, f32 fade)
{
    f32 vis_o = tide_eye_o * fade;
    f32 e_cy = 186.0f + 3.0f * sin_turns(ph0 + 0.1f);
    f32 e_hw = 58.0f + 10.0f * tide_lev;
    f32 e_hh = 26.0f * vis_o;
    f32 ltop[2 * 25], lbot[2 * 25];
    f32 ir = minf(e_hh * 0.88f, 18.0f);
    f32 px = 120.0f + clampf(tide_eye_x, -26.0f, 26.0f);
    int i;
    if (vis_o <= 0.03f)
        return;

    g_mode(G_PAINT);
    g_ellipse(120.0f, e_cy, e_hw * 0.92f, e_hh * 0.95f, 0.0f, 0.0f);
    g_mode(G_ADD);
    g_glow(px, e_cy, 62.0f, 0.36f * vis_o * (0.65f + 0.35f * glow));
    g_mode(G_MAX);

    if (ab > 0.05f) {
        for (i = 0; i < 3; i++) {
            f32 a0 = fractf(ph0 * (1.2f + 0.4f * (f32)i) + (f32)i * 0.33f);
            g_arc(120.0f, e_cy, e_hw * (0.85f + 0.18f * (f32)i), a0, a0 + 0.22f, 1.4f, 0.32f * ab * vis_o);
        }
    }

    for (i = 0; i <= 24; i++) {
        f32 q = (f32)i / 24.0f * 2.0f - 1.0f;
        f32 wv = drift * 4.5f * sin_turns(q * 1.5f + ph1);
        f32 arc = e_hh * (1.0f - q * q);
        ltop[2 * i] = 120.0f + q * e_hw;
        ltop[2 * i + 1] = e_cy - arc + wv;
        lbot[2 * i] = 120.0f + q * e_hw;
        lbot[2 * i + 1] = e_cy + arc + wv;
    }
    g_poly(ltop, 25, 0, 2.3f, 0.95f * vis_o);
    g_poly(lbot, 25, 0, 2.3f, 0.95f * vis_o);
    if (ir > 2.5f) {
        g_disc(px, e_cy, ir, 0.96f * vis_o);
        g_mode(G_PAINT);
        g_ellipse(px, e_cy, ir * (0.20f + 0.28f * (1.0f - tide_lev)), ir * 0.82f, 0.0f, 0.0f);
        g_mode(G_MAX);
        g_ring(px, e_cy, ir + 4.0f, 1.3f, 0.65f * vis_o);
    }
}

typedef struct {
    f32 x0, y0, x1, y1, x2, y2, x3, y3;
    f32 w_base, w_tip, wave_amp, wave_ph;
    f32 curl_dir, curl_rate, cup_side, reach, alpha;
} TentacleSpec;

static APART void draw_kraken_tentacle(const TentacleSpec *ts)
{
    f32 sp[2 * K_TENT_N], left_p[2 * K_TENT_N], right_p[2 * K_TENT_N], ridge[2 * (K_HINGE + 2)], hws[K_TENT_N];
    f32 r, x0, y0, x1, y1, x2, y2, x3, y3;
    int i;
    if (ts->reach < 0.03f || ts->alpha < 0.02f)
        return;

    r = ts->reach;
    x0 = ts->x0; y0 = ts->y0;
    x1 = lerpf(x0, ts->x1, r); y1 = lerpf(y0, ts->y1, r);
    x2 = lerpf(x0, ts->x2, r); y2 = lerpf(y0, ts->y2, r);
    x3 = lerpf(x0, ts->x3, r); y3 = lerpf(y0, ts->y3, r);

    for (i = 0; i <= K_HINGE; i++) {
        f32 u = (f32)i / (f32)K_HINGE, v = 1.0f - u;
        f32 v2 = v * v, u2 = u * u;
        f32 b0 = v2 * v, b1 = 3.0f * v2 * u, b2 = 3.0f * v * u2, b3 = u2 * u;
        sp[2 * i] = b0 * x0 + b1 * x1 + b2 * x2 + b3 * x3;
        sp[2 * i + 1] = b0 * y0 + b1 * y1 + b2 * y2 + b3 * y3;
    }

    for (i = 0; i <= K_HINGE; i++) {
        f32 u = (f32)i / (f32)K_HINGE;
        int i0 = imax(0, i - 1), i1 = imin(K_HINGE, i + 1);
        f32 dx = sp[2 * i1] - sp[2 * i0], dy = sp[2 * i1 + 1] - sp[2 * i0 + 1];
        f32 il = rsqrtf(dx * dx + dy * dy + 1e-4f);
        f32 nx = -dy * il, ny = dx * il;
        f32 wv = ts->wave_amp * r * (0.20f + 0.80f * u) * sin_turns(u * 0.95f - ts->wave_ph);
        sp[2 * i] += nx * wv;
        sp[2 * i + 1] += ny * wv;
    }

    {
        f32 dx = sp[2 * K_HINGE] - sp[2 * (K_HINGE - 1)];
        f32 dy = sp[2 * K_HINGE + 1] - sp[2 * (K_HINGE - 1) + 1];
        f32 seg = sqrtfx(dx * dx + dy * dy);
        f32 ds = clampf(seg * 0.92f, 1.0f, 4.4f);
        f32 il = rsqrtf(dx * dx + dy * dy + 1e-4f);
        f32 tx = dx * il, ty = dy * il;
        int steps = K_TENT_N - 1 - K_HINGE;
        for (i = 1; i <= steps; i++) {
            f32 s = (f32)i / (f32)steps;
            f32 d_ang = ts->curl_dir * ts->curl_rate * (0.025f + 0.048f * s);
            f32 ca = cos_turns(d_ang), sa = sin_turns(d_ang);
            f32 ntx = tx * ca - ty * sa, nty = tx * sa + ty * ca;
            tx = ntx; ty = nty;
            sp[2 * (K_HINGE + i)] = sp[2 * (K_HINGE + i - 1)] + tx * ds;
            sp[2 * (K_HINGE + i) + 1] = sp[2 * (K_HINGE + i - 1) + 1] + ty * ds;
            ds *= 0.88f;
        }
    }

    for (i = 0; i < K_TENT_N; i++) {
        f32 u = (f32)i / (f32)(K_TENT_N - 1);
        f32 taper = 0.45f * sqrtfx(u) + 0.55f * u;
        f32 hw = lerpf(ts->w_base, ts->w_tip, taper) * (0.45f + 0.55f * r);
        int i0 = imax(0, i - 1), i1 = imin(K_TENT_N - 1, i + 1);
        f32 dx = sp[2 * i1] - sp[2 * i0], dy = sp[2 * i1 + 1] - sp[2 * i0 + 1];
        f32 il = rsqrtf(dx * dx + dy * dy + 1e-4f);
        f32 nx = -dy * il, ny = dx * il;
        hws[i] = hw;
        left_p[2 * i] = sp[2 * i] - nx * hw;
        left_p[2 * i + 1] = sp[2 * i + 1] - ny * hw;
        right_p[2 * i] = sp[2 * i] + nx * hw;
        right_p[2 * i + 1] = sp[2 * i + 1] + ny * hw;
        if (i < K_HINGE + 2) {
            ridge[2 * i] = sp[2 * i] - ts->cup_side * nx * hw * 0.28f;
            ridge[2 * i + 1] = sp[2 * i + 1] - ts->cup_side * ny * hw * 0.28f;
        }
    }

    g_mode(G_PAINT);
    for (i = 0; i < K_TENT_N - 1; i++) {
        tide_quad_paint0(left_p[2 * i], left_p[2 * i + 1],
                         right_p[2 * i], right_p[2 * i + 1],
                         right_p[2 * i + 2], right_p[2 * i + 3],
                         left_p[2 * i + 2], left_p[2 * i + 3]);
    }
    for (i = 0; i < K_TENT_N; i++)
        g_disc(sp[2 * i], sp[2 * i + 1], maxf(0.8f, hws[i] * 0.94f), 0.0f);

    g_mode(G_MAX);
    if (ts->cup_side > 0.0f) {
        g_poly(left_p, K_TENT_N, 0, 2.2f, 0.96f * ts->alpha);
        g_poly(right_p, K_TENT_N, 0, 1.65f, 0.72f * ts->alpha);
    } else {
        g_poly(right_p, K_TENT_N, 0, 2.2f, 0.96f * ts->alpha);
        g_poly(left_p, K_TENT_N, 0, 1.65f, 0.72f * ts->alpha);
    }
    g_poly(ridge, K_HINGE + 2, 0, 1.0f, 0.34f * ts->alpha);

    for (i = 3; i <= 24; i += 2) {
        f32 u = (f32)i / (f32)(K_TENT_N - 1);
        f32 sx = ts->cup_side > 0.0f ? right_p[2 * i] : left_p[2 * i];
        f32 sy = ts->cup_side > 0.0f ? right_p[2 * i + 1] : left_p[2 * i + 1];
        f32 nx = (sx - sp[2 * i]) / maxf(0.5f, hws[i]);
        f32 ny = (sy - sp[2 * i + 1]) / maxf(0.5f, hws[i]);
        f32 cr = lerpf(2.8f, 0.9f, u) * (0.5f + 0.5f * r);
        f32 cx = sx + nx * cr * 0.35f;
        f32 cy = sy + ny * cr * 0.35f;

        g_mode(G_PAINT);
        g_disc(cx, cy, cr + 0.7f, 0.0f);
        if (i <= 17) {
            g_mode(G_ADD);
            g_glow(cx, cy, cr * 2.5f, 0.28f * ts->alpha);
        }
        g_mode(G_MAX);
        g_disc(cx, cy, cr, 0.96f * ts->alpha);
        if (cr >= 1.85f) {
            g_mode(G_PAINT);
            g_disc(cx, cy, cr * 0.36f, 0.0f);
            g_mode(G_MAX);
        }
    }
}

static APART f32 kraken_body_hw(f32 u)
{
    if (u < 0.45f) {
        f32 q = u / 0.45f;
        f32 sharp = 0.42f * q + 0.58f * sqrtfx(q);
        return 0.8f + 24.5f * sharp - 4.0f * maxf(0.0f, (q - 0.65f) / 0.35f);
    } else if (u < 0.68f) {
        f32 q = smooth01((u - 0.45f) / 0.23f);
        return lerpf(21.3f, 36.0f, q);
    } else {
        f32 q = (u - 0.68f) / 0.32f;
        return lerpf(36.0f, 38.5f, q * q * 0.4f + q * 0.6f) - 3.5f * sin_turns(q * 0.5f);
    }
}

static APART void draw_kraken_head(f32 cx, f32 top_y, f32 scale, f32 t, f32 eye_flare, f32 bio_pulse, f32 alpha)
{
    int i, side;
    f32 flap = sin_turns(t * 0.72f);

    for (side = -1; side <= 1; side += 2) {
        f32 s = (f32)side;
        f32 fy0 = top_y + 4.0f * scale;
        f32 fy_tip = top_y + (34.0f + 2.5f * flap) * scale;
        f32 fy1 = top_y + 52.0f * scale;
        f32 fx_tip = cx + s * (42.0f + 3.5f * flap) * scale;
        f32 fx_in0 = cx + s * 4.0f * scale;
        f32 fx_in_mid = cx + s * 17.0f * scale;
        f32 fx_in1 = cx + s * 22.5f * scale;
        f32 lead[2 * 9], trail[2 * 7], vein1[2 * 5], vein2[2 * 5];

        for (i = 0; i < 9; i++) {
            f32 u = (f32)i / 8.0f;
            f32 sweep = sin_turns(u * 0.5f) * 3.8f * scale;
            lead[2 * i] = lerpf(fx_in0, fx_tip, u * u * 0.25f + u * 0.75f) + s * sweep * 0.6f;
            lead[2 * i + 1] = lerpf(fy0, fy_tip, u) - sweep * 0.75f;
        }
        for (i = 0; i < 7; i++) {
            f32 u = (f32)i / 6.0f;
            f32 tuck = sin_turns(u * 0.5f) * 4.0f * scale;
            trail[2 * i] = lerpf(fx_tip, fx_in1, u) - s * tuck * 0.4f;
            trail[2 * i + 1] = lerpf(fy_tip, fy1, u) + tuck * 0.7f;
        }

        g_mode(G_PAINT);
        for (i = 0; i < 8; i++)
            tide_quad_paint0(fx_in_mid, fy_tip, lead[2 * i], lead[2 * i + 1],
                             lead[2 * i + 2], lead[2 * i + 3], fx_in_mid, fy_tip + 0.5f);
        for (i = 0; i < 6; i++)
            tide_quad_paint0(fx_in_mid, fy_tip, trail[2 * i], trail[2 * i + 1],
                             trail[2 * i + 2], trail[2 * i + 3], fx_in_mid, fy_tip + 0.5f);
        {
            f32 base_q[8] = {fx_in0, fy0, fx_in_mid, fy_tip, fx_in1, fy1, cx + s * 14.0f * scale, fy1};
            g_fill(base_q, 4, 0.0f);
        }

        g_mode(G_MAX);
        g_poly(lead, 9, 0, 2.3f, 0.98f * alpha);
        g_poly(trail, 7, 0, 1.9f, 0.88f * alpha);

        for (i = 0; i < 5; i++) {
            f32 u = (f32)i / 4.0f;
            vein1[2 * i] = lerpf(cx + s * 13.0f * scale, lerpf(fx_tip, fx_in1, 0.18f), u);
            vein1[2 * i + 1] = lerpf(top_y + 20.0f * scale, fy_tip + 2.0f * scale, u) - sin_turns(u * 0.5f) * 1.8f;
            vein2[2 * i] = lerpf(cx + s * 17.5f * scale, lerpf(fx_tip, fx_in1, 0.48f), u);
            vein2[2 * i + 1] = lerpf(top_y + 32.0f * scale, lerpf(fy_tip, fy1, 0.42f), u);
        }
        g_poly(vein1, 5, 0, 1.0f, 0.36f * alpha);
        g_poly(vein2, 5, 0, 1.0f, 0.28f * alpha);
    }

    {
        #define K_BODY_N 28
        f32 bl[2 * K_BODY_N], br[2 * K_BODY_N];
        f32 bh = 148.0f * scale;
        for (i = 0; i < K_BODY_N; i++) {
            f32 u = (f32)i / (f32)(K_BODY_N - 1);
            f32 y = top_y + u * bh;
            f32 hw = kraken_body_hw(u) * scale;
            if (i == 0) hw = 0.7f;
            bl[2 * i] = cx - hw; bl[2 * i + 1] = y;
            br[2 * i] = cx + hw; br[2 * i + 1] = y;
        }

        g_mode(G_PAINT);
        for (i = 0; i < K_BODY_N - 1; i++) {
            tide_quad_paint0(bl[2 * i], bl[2 * i + 1] - 0.3f,
                             br[2 * i], br[2 * i + 1] - 0.3f,
                             br[2 * i + 2], br[2 * i + 3] + 0.5f,
                             bl[2 * i + 2], bl[2 * i + 3] + 0.5f);
        }

        g_mode(G_MAX);
        g_poly(bl, 3, 0, 2.4f, 0.96f * alpha);
        g_poly(br, 3, 0, 2.4f, 0.96f * alpha);
        g_poly(bl + 4, 8, 0, 1.4f, 0.48f * alpha);
        g_poly(br + 4, 8, 0, 1.4f, 0.48f * alpha);
        g_poly(bl + 18, K_BODY_N - 9, 0, 2.5f, 1.0f * alpha);
        g_poly(br + 18, K_BODY_N - 9, 0, 2.5f, 1.0f * alpha);
        #undef K_BODY_N

        {
            f32 bio_a = (0.55f + 0.45f * bio_pulse) * alpha;
            f32 cy_d1 = top_y + 24.0f * scale;
            f32 cy_d2 = top_y + 46.0f * scale;
            f32 dia[8] = {cx, cy_d1 - 8.0f * scale, cx + 4.5f * scale, cy_d1,
                          cx, cy_d1 + 10.0f * scale, cx - 4.5f * scale, cy_d1};
            g_mode(G_ADD);
            g_glow(cx, top_y + 34.0f * scale, 22.0f * scale, 0.32f * bio_a);
            g_mode(G_MAX);
            g_line(cx, top_y + 10.0f * scale, cx, top_y + 62.0f * scale, 1.3f, 0.62f * bio_a);
            g_poly(dia, 4, 1, 1.3f, 0.88f * bio_a);
            for (i = 0; i < 3; i++) {
                f32 ry = top_y + (22.0f + (f32)i * 12.5f) * scale;
                f32 rw = (10.0f + (f32)i * 4.2f) * scale;
                for (side = -1; side <= 1; side += 2) {
                    f32 s = (f32)side;
                    f32 chev[6] = {
                        cx + s * 4.5f * scale, ry - 4.0f * scale,
                        cx + s * (rw * 0.65f), ry + 1.5f * scale,
                        cx + s * rw, ry + 7.5f * scale
                    };
                    g_poly(chev, 3, 0, 1.4f, (0.84f - 0.12f * (f32)i) * bio_a);
                    g_disc(cx + s * (rw + 2.2f * scale), ry + 9.5f * scale, 1.35f, 0.90f * bio_a);
                }
            }
            g_disc(cx, cy_d2, 1.9f, 0.95f * bio_a);
        }

        {
            f32 ey = top_y + 92.0f * scale;
            f32 bk[6] = {cx - 4.0f * scale, ey + 26.0f * scale, cx, ey + 20.0f * scale, cx + 4.0f * scale, ey + 26.0f * scale};
            f32 pupil_w = lerpf(2.1f, 1.15f, eye_flare) * scale;
            for (side = -1; side <= 1; side += 2) {
                f32 s = (f32)side;
                f32 flap_l[6] = {
                    cx + s * 24.5f * scale, top_y + 66.0f * scale,
                    cx + s * 17.0f * scale, top_y + 73.0f * scale,
                    cx + s * 9.5f * scale,  top_y + 76.0f * scale
                };
                f32 r1[6] = {
                    cx + s * 24.0f * scale, ey + 24.0f * scale,
                    cx + s * 27.0f * scale, ey + 38.0f * scale,
                    cx + s * 31.0f * scale, ey + 56.0f * scale
                };
                f32 r2[6] = {
                    cx + s * 12.5f * scale, ey + 26.0f * scale,
                    cx + s * 14.5f * scale, ey + 40.0f * scale,
                    cx + s * 16.5f * scale, ey + 56.0f * scale
                };
                f32 jaw[8] = {
                    cx + s * 10.0f * scale, ey + 20.0f * scale,
                    cx + s * 5.0f * scale,  ey + 27.0f * scale,
                    cx + s * 4.0f * scale,  ey + 38.0f * scale,
                    cx + s * 7.0f * scale,  ey + 54.0f * scale
                };
                g_poly(flap_l, 3, 0, 1.9f, 0.72f * alpha);
                g_disc(cx + s * 28.0f * scale, ey + 13.0f * scale, 1.45f, 0.85f * alpha);
                g_disc(cx + s * 23.0f * scale, ey + 19.0f * scale, 1.15f, 0.72f * alpha);
                g_poly(r1, 3, 0, 1.6f, 0.65f * alpha);
                g_poly(r2, 3, 0, 1.5f, 0.55f * alpha);
                g_poly(jaw, 4, 0, 1.7f, 0.72f * alpha);
            }
            g_line(cx, top_y + 78.0f * scale, cx, ey + 14.0f * scale, 1.5f, 0.58f * alpha);
            g_poly(bk, 3, 0, 1.4f, 0.50f * alpha);

            for (side = -1; side <= 1; side += 2) {
                f32 s = (f32)side;
                f32 ex = cx + s * 20.0f * scale;
                f32 in_x = cx + s * 9.5f * scale,  in_y = ey + 2.5f * scale;
                f32 out_x = cx + s * 31.5f * scale, out_y = ey - 5.0f * scale;
                f32 up_lid[2 * 7], lo_lid[2 * 7];
                f32 brow[6] = {
                    cx + s * 34.5f * scale, ey - 8.5f * scale,
                    cx + s * 20.5f * scale, ey - 7.5f * scale,
                    cx + s * 7.5f * scale,  ey + 3.0f * scale
                };
                for (i = 0; i < 7; i++) {
                    f32 u = (f32)i / 6.0f;
                    f32 arc = sin_turns(u * 0.5f);
                    up_lid[2 * i] = lerpf(in_x, out_x, u);
                    up_lid[2 * i + 1] = lerpf(in_y, out_y, u) - 5.8f * scale * arc;
                    lo_lid[2 * i] = lerpf(in_x, out_x, u);
                    lo_lid[2 * i + 1] = lerpf(in_y, out_y, u) + 6.4f * scale * arc;
                }
                g_mode(G_PAINT);
                for (i = 0; i < 6; i++) {
                    tide_quad_paint0(up_lid[2 * i], up_lid[2 * i + 1],
                                     up_lid[2 * i + 2], up_lid[2 * i + 3],
                                     lo_lid[2 * i + 2], lo_lid[2 * i + 3],
                                     lo_lid[2 * i], lo_lid[2 * i + 1]);
                }
                g_mode(G_ADD);
                g_glow(ex, ey - 0.8f * scale, 24.0f * scale, (0.56f + 0.38f * eye_flare) * alpha);
                g_mode(G_MAX);
                g_disc(ex, ey - 0.6f * scale, 5.2f * scale, 1.0f * alpha);
                g_mode(G_PAINT);
                g_ellipse(ex, ey - 0.6f * scale, pupil_w, 4.6f * scale, 0.0f, 0.0f);
                g_mode(G_MAX);
                g_disc(ex - 1.7f * scale, ey - 2.2f * scale, 1.5f * scale, 1.0f * alpha);
                g_poly(up_lid, 7, 0, 2.0f, 1.0f * alpha);
                g_poly(lo_lid, 7, 0, 1.7f, 0.92f * alpha);
                g_poly(brow, 3, 0, 2.5f, 1.0f * alpha);
                g_line(cx + s * 31.5f * scale, ey - 12.0f * scale,
                       cx + s * 16.0f * scale, ey - 10.5f * scale, 1.2f, 0.56f * alpha);
            }
        }
    }
}

static APART void draw_slam_splash(f32 sx, f32 sy, f32 age_u, uint32_t seed)
{
    int i;
    f32 fade, rx1, ry1, rx2, ry2;
    if (age_u <= 0.0f || age_u >= 1.0f)
        return;
    fade = (1.0f - age_u) * (1.0f - age_u * 0.20f);
    rx1 = 9.0f + age_u * 34.0f; ry1 = 3.0f + age_u * 8.5f;
    rx2 = 5.0f + age_u * 21.0f; ry2 = 2.0f + age_u * 5.5f;

    g_mode(G_ADD);
    g_glow(sx, sy, 32.0f, 0.58f * fade);
    g_mode(G_MAX);
    g_ellipse(sx, sy, rx1, ry1, 2.4f * (1.0f - 0.35f * age_u), 1.0f * fade);
    g_ellipse(sx, sy, rx2, ry2, 1.8f, 0.85f * fade);
    if (age_u < 0.25f)
        g_disc(sx, sy, 3.8f * (1.0f - age_u * 3.0f), 0.95f);

    g_mode(G_ADD);
    for (i = 0; i < 12; i++) {
        f32 an = -0.39f + tide_hsh32(seed + (uint32_t)i * 19u) * 0.28f;
        f32 spd = 16.0f + tide_hsh32(seed + (uint32_t)i * 31u) * 34.0f;
        f32 dx = cos_turns(an) * spd * age_u;
        f32 dy = sin_turns(an) * spd * age_u + 18.0f * age_u * age_u;
        g_beam(sx + dx * 0.22f, sy + dy * 0.22f, sx + dx, sy + dy, 2.1f, 0.6f, 0.95f * fade, 0.1f, 0.4f);
    }
    g_mode(G_MAX);
    for (i = 0; i < 14; i++) {
        f32 an = -0.42f + tide_hsh32(seed + 200u + (uint32_t)i * 23u) * 0.34f;
        f32 spd = 20.0f + tide_hsh32(seed + 300u + (uint32_t)i * 41u) * 36.0f;
        f32 dx = cos_turns(an) * spd * (0.22f + 0.95f * age_u);
        f32 dy = sin_turns(an) * spd * (0.22f + 0.95f * age_u) + 24.0f * age_u * age_u;
        g_disc(sx + dx, sy + dy, 1.1f + tide_hsh32(seed + (uint32_t)i * 7u) * 1.5f, 0.96f * fade);
    }
}

static APART void draw_breach_spray(f32 rise_t, f32 breach_str, int frame)
{
    int i;
    uint32_t seed;
    if (breach_str < 0.02f)
        return;
    seed = (uint32_t)frame * 97u + 313u;

    g_mode(G_ADD);
    for (i = 0; i < 22; i++) {
        f32 side = (i & 1) ? 1.0f : -1.0f;
        f32 bx = 120.0f + side * (20.0f + tide_hsh32(seed + (uint32_t)i * 17u) * 82.0f);
        f32 by = lerpf(146.0f, 166.0f, rise_t) + (tide_hsh32(seed + (uint32_t)i * 29u) - 0.5f) * 26.0f;
        f32 an = -0.25f + side * (0.04f + tide_hsh32(seed + (uint32_t)i * 43u) * 0.15f);
        f32 len = (14.0f + tide_hsh32(seed + (uint32_t)i * 53u) * 34.0f) * breach_str;
        g_beam(bx, by, bx + cos_turns(an) * len, by + sin_turns(an) * len,
               2.4f, 0.7f, 0.88f * breach_str, 0.0f, 0.45f);
    }
    g_mode(G_MAX);
    for (i = 0; i < 30; i++) {
        f32 fx = 24.0f + tide_hsh32(seed + 400u + (uint32_t)i * 37u) * 192.0f;
        f32 d = absf(fx - 120.0f) / 96.0f;
        f32 fy = 148.0f + (1.0f - d * d) * 18.0f * rise_t - tide_hsh32(seed + 500u + (uint32_t)i * 19u) * 36.0f * breach_str;
        f32 fr = 0.95f + tide_hsh32(seed + 600u + (uint32_t)i * 13u) * 1.9f;
        g_disc(fx, fy, fr, 0.90f * breach_str);
    }
}

static SMALL void tide_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 glow = vis->k[0], drift = vis->k[2], surge = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 ab = vis->algo == 7 ? mt : (vis->algo_prev == 7 ? 1.0f - mt : 0.0f);
    f32 H_target = (104.0f - 10.0f * ab) - 6.0f * surge;
    f32 H, ex = 120.0f, ey, ER = 29.0f + 10.0f * glow + 4.0f * beat_p;
    f32 rise_t = 0.0f, r_inner = 0.0f, r_mid = 0.0f, r_outer = 0.0f, r_front = 0.0f;
    f32 peak_emp = 0.0f, breach_str = 0.0f, eye_flare = 0.0f, bio_pulse = 0.0f;
    f32 slam_L = 0.0f, slam_R = 0.0f, splash_L = 0.0f, splash_R = 0.0f;
    f32 egg_f = 0.0f, k_cx = 120.0f, k_top_y = 154.0f, k_scale = 0.84f, w_ph = 0.0f;
    int egg_fi = 0, i, j, k;

    if (vis->fresh) {
        tide_seen = vis->notes;
        tide_lev = tide_emp = tide_eye_x = tide_eye_xv = tide_comet_v = 0.0f;
        tide_eye_o = 0.16f;
        tide_hz = H_target;
        tide_hzv = 0.0f;
        tide_bolt_seed = 1u;
        for (i = 0; i < NVOICE; i++)
            tide_swell[i] = 0.0f;
        tide_egg_seen = vis->hand;
        tide_egg_t = tide_egg_cd = tide_egg_clk = tide_hold_t = 0.0f;
        tide_low_i = tide_low_n = tide_egg_armed = tide_egg_done = 0;
    }

    tide_egg_clk += dt;
    if (tide_egg_cd > 0.0f)
        tide_egg_cd = maxf(0.0f, tide_egg_cd - dt);
    {
        int held = 0, low_trig = 0;
        for (i = 0; i < NVOICE; i++)
            held += vis->v[i].on && vis->v[i].gate && !vis->v[i].seq;
        if (held < 2)
            tide_egg_done = 0;
        if (tide_egg_t > 0.0f) {
            tide_egg_t = maxf(0.0f, tide_egg_t - dt);
            tide_egg_seen = vis->hand;
            tide_low_n = 0;
            tide_hold_t = 0.0f;
        } else {
            if (vis->hand != tide_egg_seen) {
                tide_egg_seen = vis->hand;
                tide_egg_armed = 1;
                if (tide_egg_cd <= 0.0f && vis->hand_pitch <= 60.0f) {
                    tide_low_t[tide_low_i] = tide_egg_clk;
                    tide_low_i = (tide_low_i + 1) % 5;
                    if (tide_low_n < 5)
                        tide_low_n++;
                    if (tide_low_n >= 5 && (tide_egg_clk - tide_low_t[tide_low_i]) <= 1.5f)
                        low_trig = 1;
                } else if (tide_egg_cd > 0.0f) {
                    tide_low_n = 0;
                }
            }
            if (tide_egg_cd <= 0.0f && held >= 3 && tide_egg_armed && !tide_egg_done)
                tide_hold_t += dt;
            else
                tide_hold_t = 0.0f;
            if ((low_trig || tide_hold_t >= 2.4f) && tide_egg_cd <= 0.0f && EGGS_ON) {
                tide_egg_t = 1.85f;
                tide_egg_cd = 4.0f;
                tide_low_n = 0;
                tide_hold_t = 0.0f;
                tide_egg_done = 1;
                tide_egg_armed = 0;
            }
        }
    }

    tide_lev += (sat(vis->level * 2.4f) - tide_lev) * minf(1.0f, dt * 6.5f);
    tide_emp = maxf(0.0f, tide_emp - dt * 1.8f);
    if (vis->notes != tide_seen) {
        tide_seen = vis->notes;
        tide_emp = 1.0f;
        tide_eye_xv += ((vis->last_pitch - 56.0f) / 24.0f) * 28.0f;
        tide_comet_v += 0.28f;
        tide_bolt_seed = vis->rng ? rng_next(vis->rng) : (tide_bolt_seed * 1664525u + 1013904223u);
    }
    spring(&tide_hz, &tide_hzv, H_target, 7.5f, dt);

    /* Hidden Easter Egg: Full Kraken Rising Out of the Sea */
    if (tide_egg_t > 0.0f) {
        f32 shk = 0.0f;
        egg_f = 10.0f + (1.85f - tide_egg_t) * 20.0f;
        egg_fi = (int)egg_f;
        if (egg_f >= 10.0f && egg_f < 18.0f)
            rise_t = smooth01((egg_f - 10.0f) / 8.0f);
        else if (egg_f >= 18.0f && egg_f <= 40.0f)
            rise_t = 1.0f;
        else if (egg_f > 40.0f && egg_f <= 47.0f)
            rise_t = 1.0f - smooth01((egg_f - 40.0f) / 7.0f);

        r_inner = sat((rise_t - 0.03f) / 0.84f);
        r_mid = sat((rise_t - 0.08f) / 0.84f);
        r_outer = sat((rise_t - 0.14f) / 0.80f);
        r_front = sat((rise_t - 0.18f) / 0.76f);

        peak_emp = tide_env_pulse(egg_f, 17.0f, 19.0f, 34.0f, 38.0f);
        breach_str = maxf(tide_env_pulse(egg_f, 11.0f, 14.0f, 19.0f, 24.0f),
                          0.80f * tide_env_pulse(egg_f, 40.0f, 42.0f, 44.0f, 47.0f));
        eye_flare = 0.5f + 0.5f * sin_turns(egg_f * 0.11f) * peak_emp;
        bio_pulse = 0.5f + 0.5f * sin_turns(egg_f * 0.13f + 0.2f);

        if (egg_f >= 15.0f && egg_f <= 40.0f) {
            if (egg_f <= 22.0f) slam_L = smooth01(sat((egg_f - 18.0f) / 4.0f));
            else if (egg_f <= 28.0f) slam_L = 1.0f - 0.88f * smooth01((egg_f - 22.0f) / 6.0f);
            else if (egg_f <= 32.0f) slam_L = lerpf(0.12f, 1.0f, smooth01((egg_f - 28.0f) / 4.0f));
            else slam_L = 1.0f - 0.78f * smooth01((egg_f - 32.0f) / 8.0f);

            if (egg_f <= 24.0f) slam_R = smooth01(sat((egg_f - 20.0f) / 4.0f));
            else if (egg_f <= 30.0f) slam_R = 1.0f - 0.88f * smooth01((egg_f - 24.0f) / 6.0f);
            else if (egg_f <= 34.0f) slam_R = lerpf(0.12f, 1.0f, smooth01((egg_f - 30.0f) / 4.0f));
            else slam_R = 1.0f - 0.78f * smooth01((egg_f - 34.0f) / 6.0f);
        } else if (egg_f > 40.0f && egg_f <= 42.0f) {
            f32 ease_s = 0.22f * (1.0f - (egg_f - 40.0f) * 0.5f);
            slam_L = ease_s;
            slam_R = ease_s;
        }
        if (egg_f >= 22.0f && egg_f < 28.0f) splash_L = (egg_f - 22.0f + 0.5f) / 6.5f;
        else if (egg_f >= 32.0f && egg_f < 38.0f) splash_L = (egg_f - 32.0f + 0.5f) / 6.5f;
        if (egg_f >= 24.0f && egg_f < 30.0f) splash_R = (egg_f - 24.0f + 0.5f) / 6.5f;
        else if (egg_f >= 34.0f && egg_f < 40.0f) splash_R = (egg_f - 34.0f + 0.5f) / 6.5f;

        if (egg_f >= 22.0f && egg_f < 24.0f) shk = maxf(shk, lerpf(2.4f, 0.5f, (egg_f - 22.0f) * 0.5f));
        if (egg_f >= 24.0f && egg_f < 26.0f) shk = maxf(shk, lerpf(2.4f, 0.5f, (egg_f - 24.0f) * 0.5f));
        if (egg_f >= 32.0f && egg_f < 34.0f) shk = maxf(shk, lerpf(2.4f, 0.5f, (egg_f - 32.0f) * 0.5f));
        if (egg_f >= 34.0f && egg_f < 36.0f) shk = maxf(shk, lerpf(2.4f, 0.5f, (egg_f - 34.0f) * 0.5f));
        if (shk > 0.0f)
            g_origin(shk * 0.6f * sin_turns(egg_f * 0.37f), shk * cos_turns(egg_f * 0.43f));

        k_cx = 120.0f + 2.0f * sin_turns(t * 0.35f) * rise_t;
        k_top_y = lerpf(154.0f, 23.0f, rise_t) + 2.2f * sin_turns(t * 0.55f + 0.25f) * rise_t;
        k_scale = lerpf(0.84f, 1.0f, rise_t);
        w_ph = egg_f * 0.055f;
    }

    H = tide_hz - 10.0f * rise_t;
    ey = minf(H - ER - 6.0f, 56.0f - 7.0f * glow) - 4.0f * rise_t;
    spring(&tide_eye_x, &tide_eye_xv, clampf((vis->last_pitch - 56.0f) / 24.0f, -1.0f, 1.0f) * 14.0f * tide_lev, 7.0f, dt);
    tide_eye_o += ((0.18f + 0.82f * sat(tide_lev * 1.5f + 0.25f * ab)) - tide_eye_o) * minf(1.0f, dt * 5.0f);
    tide_comet_v -= tide_comet_v * minf(1.0f, dt * 2.5f);
    tide_comet_u = fractf(tide_comet_u + dt * (0.04f + tide_comet_v));

    for (i = 0; i < NVOICE; i++) {
        f32 w = vis->v[i].on ? vis->v[i].env : 0.0f;
        if (vis->v[i].on)
            tide_swx[i] = tide_key_x(vis->v[i].pitch);
        tide_swell[i] += (w - tide_swell[i]) * minf(1.0f, dt * (w > tide_swell[i] ? 6.0f : 2.2f));
    }

    tide_sky(vis, ex, ey, ER, H, beat_p, mt, peak_emp);

    if (peak_emp > 0.02f) {
        for (i = 0; i < 2; i++) {
            f32 ph = fractf(((egg_f - 17.0f) + (f32)i * 3.0f) / 6.0f);
            f32 rr = ER + 6.0f + ph * 130.0f;
            f32 ra = peak_emp * (1.0f - ph) * 0.95f;
            if (ra > 0.03f) {
                g_mode(G_ADD);
                g_ring(ex, ey, rr, 4.4f * (1.0f - 0.5f * ph), ra * 0.45f);
                g_mode(G_MAX);
                g_ring(ex, ey, rr, 2.2f * (1.0f - 0.4f * ph), ra);
            }
        }
        if (egg_f >= 18.0f && egg_f <= 36.0f) {
            static const f32 BOLT_ANG[6] = {-0.41f, -0.31f, -0.09f, 0.02f, 0.55f, 0.67f};
            uint32_t bseed = (uint32_t)egg_fi * 2654435761u;
            for (i = 0; i < 6; i++) {
                f32 an, r0, r1, bx0, by0, bx1, by1;
                if (((egg_fi + i) % 3) == 1)
                    continue;
                an = BOLT_ANG[i] + (tide_hsh32(bseed + (uint32_t)i * 11u) - 0.5f) * 0.045f;
                r0 = ER * 0.70f;
                r1 = 88.0f + tide_hsh32(bseed + (uint32_t)i * 23u) * 56.0f;
                bx0 = ex + cos_turns(an) * r0; by0 = ey + sin_turns(an) * r0;
                bx1 = ex + cos_turns(an) * r1; by1 = ey + sin_turns(an) * r1;
                tide_draw_bolt(bx0, by0, bx1, by1, 1.7f, 0.95f * peak_emp, 10.5f, bseed + (uint32_t)i * 71u);
                if ((i & 1) == 0) {
                    f32 xm = lerpf(bx0, bx1, 0.55f), ym = lerpf(by0, by1, 0.55f);
                    f32 an2 = an + (i < 3 ? 0.08f : -0.08f);
                    tide_draw_bolt(xm, ym, xm + cos_turns(an2) * 34.0f, ym + sin_turns(an2) * 34.0f,
                                   1.1f, 0.72f * peak_emp, 6.0f, bseed + (uint32_t)i * 139u);
                }
            }
        }
    }

    /* 2. Smooth Flowing Ocean Swell Ribbons + Pixel-Exact g_vspan Occlusion */
    g_mode(G_PAINT);
    g_rect(-6.0f, H, 252.0f, 252.0f - H, 0.0f);
    g_mode(G_MAX);

    {
        f32 ph0 = t * 0.4166667f;
        f32 ph1 = t * 0.4166667f * 2.0f;
        f32 amp_k = (0.60f + 1.05f * surge + 0.45f * tide_lev) * (1.0f + 0.85f * rise_t);
        f32 sub_eye_fade = 1.0f - smooth01(rise_t * 2.6f);

        for (k = 0; k < TIDE_NLINE; k++) {
            f32 u = (f32)k / (f32)(TIDE_NLINE - 1);
            f32 y0 = H + 5.0f + u * sqrtfx(u) * (224.0f - H);
            f32 amp = (2.2f + 9.0f * u) * amp_k;
            f32 wl = 1.0f / (92.0f + 115.0f * u);
            f32 dir = (k & 1) ? 1.0f : -1.0f;
            f32 heave = 7.0f * surge * u * sin_turns(ph0 + u * 0.3f);
            int px_x;

            for (j = 0; j < TIDE_NPT; j++) {
                f32 x = -6.0f + (f32)j * 3.0f;
                f32 y = amp * (sin_turns(x * wl + dir * ph0 + u * 1.1f) + 0.42f * sin_turns(x * wl * 1.75f - dir * ph1 + u * 0.5f));
                if (drift > 0.02f || rise_t > 0.02f)
                    y += amp * (drift + 0.45f * rise_t) * (0.36f * sin_turns(x * wl * 2.4f + ph1 + u * 1.6f));
                if (vis->scope && tide_lev > 0.08f) {
                    int si = (vis->scope_pos + ((j * 6 + k * 53) % SCOPE_N)) & (SCOPE_N - 1);
                    y += vis->scope[si] * (1.8f + 3.5f * u) * tide_lev;
                }
                for (i = 0; i < NVOICE; i++) {
                    if (tide_swell[i] > 0.02f) {
                        f32 d = (x - tide_swx[i]) / (26.0f + 32.0f * u);
                        if (d > -2.0f && d < 2.0f) {
                            f32 dd = 1.0f - d * d * 0.25f;
                            y -= tide_swell[i] * (4.5f + 12.0f * u) * dd * dd;
                        }
                    }
                }
                if (k >= 5) {
                    f32 d_eye = absf(x - 120.0f) / 86.0f;
                    if (d_eye < 1.0f)
                        y += (1.0f - d_eye * d_eye) * 24.0f * tide_eye_o * sub_eye_fade;
                }
                if (rise_t > 0.01f) {
                    f32 dx = absf(x - 120.0f);
                    if (k == 1 || k == 2) {
                        f32 wall = exp2fx(-((dx - 68.0f) * (dx - 68.0f)) / 720.0f);
                        y -= 13.0f * wall * rise_t;
                    }
                    if (k == 3) {
                        f32 d_chasm = dx / 84.0f;
                        if (d_chasm < 1.0f)
                            y += (1.0f - d_chasm * d_chasm) * 25.0f * rise_t;
                        else {
                            f32 wall = exp2fx(-((dx - 96.0f) * (dx - 96.0f)) / 650.0f);
                            y -= 12.0f * wall * rise_t;
                        }
                    }
                    if (k == 4) {
                        f32 d_chasm = dx / 94.0f;
                        if (d_chasm < 1.0f)
                            y += (1.0f - d_chasm * d_chasm) * 27.0f * rise_t;
                    }
                    if (k == 5) {
                        f32 d_chasm = dx / 110.0f;
                        if (d_chasm < 1.0f)
                            y += (1.0f - d_chasm * d_chasm) * 14.0f * rise_t;
                    }
                }
                tide_poly[2 * j] = x;
                tide_poly[2 * j + 1] = y0 + y + heave;
            }

            /* Pixel-exact column occlusion beneath the smooth wave */
            for (px_x = 0; px_x < FB_W; px_x++) {
                f32 fx = ((f32)px_x + 6.0f) * (1.0f / 3.0f);
                int j0 = iclamp((int)fx, 0, TIDE_NPT - 2);
                tide_col_y[px_x] = lerpf(tide_poly[2 * j0 + 1], tide_poly[2 * j0 + 3], sat(fx - (f32)j0));
            }
            g_mode(G_PAINT);
            for (px_x = 0; px_x < FB_W; px_x++)
                g_vspan(px_x, tide_col_y[px_x] + 0.5f, 241.0f, 0.0f);
            g_mode(G_MAX);

            /* Smooth luminous swell crest */
            g_poly(tide_poly, TIDE_NPT, 0, 1.5f + 2.3f * u, 0.38f + 0.62f * u);

            /* Shimmering EMP reflection spine under eclipse */
            {
                f32 half = (16.0f + 42.0f * u) * (0.65f + 0.65f * glow);
                for (j = 0; j < TIDE_NPT - 1; j++) {
                    f32 xm = 0.5f * (tide_poly[2 * j] + tide_poly[2 * j + 2]);
                    f32 d = absf(xm - ex) / half;
                    if (d < 1.0f) {
                        f32 shimmer = 0.5f + 0.5f * sin_turns(xm * 0.04f + ph1 * dir + (f32)k * 0.3f);
                        f32 ga = (1.0f - d * d) * (0.42f + 0.58f * glow) * shimmer;
                        if (ga > 0.08f)
                            g_line(tide_poly[2 * j], tide_poly[2 * j + 1] - 0.5f,
                                   tide_poly[2 * j + 2], tide_poly[2 * j + 3] - 0.5f,
                                   2.5f + 2.6f * u, sat(ga * 1.15f));
                    }
                }
            }

            if (k == 2 && rise_t > 0.02f) {
                f32 ka = sat(rise_t * 2.5f);
                TentacleSpec T_inner[2] = {
                    {90.0f, 170.0f, 76.0f, 120.0f, 49.0f, 68.0f, 66.0f, 23.0f, 8.6f, 1.0f, 4.0f, w_ph,
                     +1.0f, 0.94f + 0.14f * sin_turns(w_ph), +1.0f, r_inner, ka},
                    {150.0f, 170.0f, 164.0f, 120.0f, 191.0f, 70.0f, 174.0f, 21.0f, 8.6f, 1.0f, 4.0f, w_ph + 0.3f,
                     -1.0f, 0.96f + 0.14f * cos_turns(w_ph), -1.0f, r_inner, ka}
                };
                TentacleSpec T_mid[4] = {
                    {70.0f, 174.0f, 48.0f, 134.0f, 28.0f, 94.0f, 38.0f, 60.0f, 9.6f, 1.1f, 4.2f, w_ph + 0.18f,
                     -1.0f, 0.85f + 0.15f * sin_turns(w_ph + 0.2f), +1.0f, r_mid, ka},
                    {170.0f, 174.0f, 192.0f, 134.0f, 212.0f, 96.0f, 202.0f, 62.0f, 9.6f, 1.1f, 4.2f, w_ph + 0.58f,
                     +1.0f, 0.82f + 0.15f * sin_turns(w_ph + 0.4f), -1.0f, r_mid, ka},
                    {50.0f, 176.0f, 28.0f, 152.0f, 11.0f, 122.0f, 21.0f, 95.0f, 8.2f, 1.0f, 4.0f, w_ph + 0.72f,
                     +1.0f, 0.98f + 0.15f * cos_turns(w_ph + 0.1f), +1.0f, r_outer, ka},
                    {190.0f, 176.0f, 212.0f, 152.0f, 229.0f, 124.0f, 219.0f, 97.0f, 8.2f, 1.0f, 4.0f, w_ph + 0.12f,
                     -1.0f, 0.96f + 0.15f * cos_turns(w_ph + 0.5f), -1.0f, r_outer, ka}
                };
                draw_kraken_tentacle(&T_inner[0]);
                draw_kraken_tentacle(&T_inner[1]);
                draw_kraken_tentacle(&T_mid[0]);
                draw_kraken_tentacle(&T_mid[1]);
                draw_kraken_tentacle(&T_mid[2]);
                draw_kraken_tentacle(&T_mid[3]);
                draw_kraken_head(k_cx, k_top_y, k_scale, t, eye_flare, bio_pulse, ka);
            }

            /* 3. Eerie Submerged Abyssal Eye (framed clearly in parted foreground trough at k == 4) */
            if (k == 4 && tide_eye_o * sub_eye_fade > 0.04f)
                tide_sub_eye(ph0, ph1, drift, glow, ab, sub_eye_fade);

            if (k == 4 && rise_t > 0.02f) {
                f32 ka = sat(rise_t * 2.5f);
                TentacleSpec T_front[2] = {
                    {80.0f, 214.0f, 64.0f, 162.0f, lerpf(46.0f, 44.0f, slam_L), lerpf(104.0f, 142.0f, slam_L),
                     lerpf(22.0f, 38.0f, slam_L), lerpf(118.0f, 185.0f, slam_L),
                     11.2f, 1.7f, 2.8f * (1.0f - 0.65f * slam_L), w_ph + 0.25f,
                     -1.0f, lerpf(0.75f, 0.12f, slam_L), +1.0f, r_front, ka},
                    {160.0f, 214.0f, 176.0f, 162.0f, lerpf(194.0f, 196.0f, slam_R), lerpf(106.0f, 144.0f, slam_R),
                     lerpf(218.0f, 202.0f, slam_R), lerpf(120.0f, 185.0f, slam_R),
                     11.2f, 1.7f, 2.8f * (1.0f - 0.65f * slam_R), w_ph + 0.78f,
                     +1.0f, lerpf(0.75f, 0.12f, slam_R), -1.0f, r_front, ka}
                };
                draw_kraken_tentacle(&T_front[0]);
                draw_kraken_tentacle(&T_front[1]);
            }
        }
    }

    if (breach_str > 0.02f)
        draw_breach_spray(rise_t, breach_str, egg_fi);
    if (splash_L > 0.0f)
        draw_slam_splash(38.0f, 187.0f, splash_L, (uint32_t)egg_fi * 131u + 17u);
    if (splash_R > 0.0f)
        draw_slam_splash(202.0f, 187.0f, splash_R, (uint32_t)egg_fi * 193u + 53u);

    g_origin(0.0f, 0.0f);
    g_mode(G_MAX);
}

const InstDef inst_tide = {
    "TIDE",
    {128, 212, 255},
    {"GLOW", "HALO", "DRIFT", "SURGE"},
    {"DARK MOON", "SYN BRASS", "ECLIPSE", "NEON PAD", "GLASS PAD", "MIST FOG", "LASER SWP", "RAVE PLUCK", "SUPERSAW"},
    {{55, 25, 35, 30}, 0, {55, 60, 80, 62}, {0, 55, 0, 0}, {20, 4, 45, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    tide_block, tide_note, tide_render, tide_post, tide_draw,
};
