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

static void tide_block(const Blk *b)
{
    D.algo = b->algo;
    D.cut = 70.0f * exp2fx(b->k[0] * 7.3f);
    D.q = 0.65f + b->k[1] * b->k[1] * 9.0f;
    D.det = 0.03f + 0.42f * b->k[2] * b->k[2];           /* semitones */
    D.drift = b->k[2];
    D.surge = b->k[3];
}

static void tide_note(Voice *v, const Blk *b)
{
    (void)b;
    if (!v->u[0]) v->u[0] = 0x51ED270Bu + v->idx * 3571u;
    if (v->env < 0.001f) {
        v->s[0] = v->s[1] = 0.0f;
        v->ph[4] = v->r1;
        v->ph[5] = v->r2;
    }
}

static void tide_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf f;
    f32 pitch = v->pitch + b->bend, det = D.det, cut, oct = 0.0f, l1, l2, amp, bpmix = 0.0f, nz = 0.0f, sub = 0.0f, hi = 0.0f, duty = 0.5f;
    f32 da, db, dc, dd, pa = v->ph[0], pb = v->ph[1], pc = v->ph[2], pd = v->ph[3], q = D.q, shim = 0.0f;
    int i, algo = D.algo;

    /* each voice wanders a little by itself, and breathes on its own slow clock */
    v->s[3] += (rng_s(&v->u[0]) - v->s[3]) * 0.004f;
    v->s[2] += (v->s[3] - v->s[2]) * 0.01f;
    pitch += v->s[2] * D.drift * 2.2f;
    v->ph[4] = fractf(v->ph[4] + (0.07f + 0.5f * D.surge * D.surge) * (0.8f + 0.4f * v->r2) * (f32)n * b->isr);
    v->ph[5] = fractf(v->ph[5] + 0.31f * (f32)n * b->isr);
    l1 = tsin(v->ph[4]);
    l2 = tsin(v->ph[5]);
    oct = D.surge * 1.8f * l1 - 1.3f * exp2fx(-v->age * 1.6f);       /* the filter blooms open after the note starts */
    amp = 1.0f - 0.4f * D.surge * (0.5f - 0.5f * tsin(v->ph[4] + 0.2f));

    switch (algo) {
    default: sub = 0.5f; break;                                       /* MOON */
    case 1: hi = 0.3f; oct += 1.0f; break;                            /* SUN */
    case 2: bpmix = 0.6f; duty = 0.5f + 0.38f * l2; break;            /* ECLIPSE */
    case 3: shim = sat(v->age * 0.6f) * (0.5f + 0.5f * l2); oct += 0.5f * l2; break;   /* AURORA */
    case 4: nz = 0.3f; det *= 2.5f; q += 1.5f; v->s[5] += (rng_s(&v->u[0]) - v->s[5]) * 0.02f; oct += v->s[5] * 2.0f; break;   /* STORM */
    case 5: nz = 0.9f; bpmix = 0.7f; sub = 0.45f; oct += (pitch - 60.0f) * (1.0f / 14.0f); break;   /* FOG */
    case 6: pitch += 12.0f * exp2fx(-v->age * 8.0f); oct += 1.3f * exp2fx(-v->age * 1.6f) + 3.2f * exp2fx(-v->age * 2.6f); break;   /* COMET */
    case 7: pitch -= 12.0f; sub = 0.9f; oct -= 0.8f; break;           /* ABYSS */
    }
    if (algo == 5) amp *= 2.2f;
    cut = D.cut * exp2fx(oct + (pitch - 60.0f) * (1.0f / 30.0f));
    v->s[4] += (cut - v->s[4]) * 0.25f;
    svf_set(&f, v->s[4], q, b->isr);

    da = minf(mtof(pitch) * b->isr, 0.45f);
    db = minf(da * exp2fx(det * (1.0f / 12.0f)), 0.45f);
    dc = da * exp2fx(-det * 0.8f * (1.0f / 12.0f));
    dd = sub > 0.0f ? da * 0.5f : (shim > 0.0f ? minf(da * 3.0f, 0.45f) : minf(da * 2.0f, 0.45f));

    for (i = 0; i < n; i++) {
        f32 x, lo, bp;
        switch (algo) {
        case 2: x = 0.5f * (pulse_bl(pa, da, duty) + pulse_bl(pb, db, 1.0f - duty * 0.9f)); break;
        case 5: x = 0.12f * saw_bl(pa, da); break;
        default: x = 0.36f * (saw_bl(pa, da) + saw_bl(pb, db) + saw_bl(pc, dc)); break;
        }
        if (sub > 0.0f) x += sub * tsin(pd);
        else if (hi > 0.0f) x += hi * saw_bl(pd, dd);
        if (nz > 0.0f) x += nz * noise_s(&v->u[0]);
        SVF_TICK(f, &v->s[0], x, lo, bp);
        x = lo + (bp - lo) * bpmix;
        if (shim > 0.0f) x += 0.16f * shim * (tsin(pd) + 0.6f * tsin(pd * 2.0f));
        out[i] = x * amp;
        pa += da; if (pa >= 1.0f) pa -= 1.0f;
        pb += db; if (pb >= 1.0f) pb -= 1.0f;
        pc += dc; if (pc >= 1.0f) pc -= 1.0f;
        pd += dd; if (pd >= 1.0f) pd -= 1.0f;
    }
    v->ph[0] = pa; v->ph[1] = pb; v->ph[2] = pc; v->ph[3] = pd;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define TIDE_NLINE 7
#define TIDE_NPT   82
static f32 tide_poly[2 * TIDE_NPT], tide_col_y[FB_W];
static f32 tide_swell[NVOICE], tide_swx[NVOICE], tide_lev, tide_emp, tide_eye_o, tide_eye_x, tide_eye_xv;
static f32 tide_hz = 104.0f, tide_hzv, tide_comet_u, tide_comet_v;
static uint32_t tide_seen, tide_bolt_seed;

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

static APART void tide_sky(const Vis *vis, f32 ex, f32 ey, f32 ER, f32 H, f32 beat_p, f32 mt)
{
    f32 t = vis->t, glow = vis->k[0], halo = vis->k[1], drift = vis->k[2];
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    f32 algo_a = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    int i;

    /* 1. Abyssal EMP Eclipse Sky */
    g_mode(G_ADD);
    g_glow(ex, ey, ER * (2.6f + 1.2f * glow), 0.24f + 0.24f * glow + 0.20f * tide_lev + 0.14f * beat_p);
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
        g_ring(ex, ey, rr, 1.5f - 0.3f * (f32)i, (0.28f + 0.52f * halo + 0.25f * tide_emp) * (1.0f - ph * 0.65f));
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
    g_ring(ex, ey, ER, 2.6f + 1.2f * beat_p, 1.0f);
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

static APART void tide_sub_eye(f32 ph0, f32 ph1, f32 drift, f32 glow, f32 ab)
{
    f32 e_cy = 186.0f + 3.0f * sin_turns(ph0 + 0.1f);
    f32 e_hw = 58.0f + 10.0f * tide_lev;
    f32 e_hh = 26.0f * tide_eye_o;
    f32 ltop[2 * 25], lbot[2 * 25];
    f32 ir = minf(e_hh * 0.88f, 18.0f);
    f32 px = 120.0f + clampf(tide_eye_x, -26.0f, 26.0f);
    int i;

    g_mode(G_PAINT);
    g_ellipse(120.0f, e_cy, e_hw * 0.92f, e_hh * 0.95f, 0.0f, 0.0f);
    g_mode(G_ADD);
    g_glow(px, e_cy, 62.0f, 0.36f * tide_eye_o * (0.65f + 0.35f * glow));
    g_mode(G_MAX);

    if (ab > 0.05f) {
        for (i = 0; i < 3; i++) {
            f32 a0 = fractf(ph0 * (1.2f + 0.4f * (f32)i) + (f32)i * 0.33f);
            g_arc(120.0f, e_cy, e_hw * (0.85f + 0.18f * (f32)i), a0, a0 + 0.22f, 1.4f, 0.32f * ab * tide_eye_o);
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
    g_poly(ltop, 25, 0, 2.3f, 0.95f * tide_eye_o);
    g_poly(lbot, 25, 0, 2.3f, 0.95f * tide_eye_o);
    if (ir > 2.5f) {
        g_disc(px, e_cy, ir, 0.96f * tide_eye_o);
        g_mode(G_PAINT);
        g_ellipse(px, e_cy, ir * (0.20f + 0.28f * (1.0f - tide_lev)), ir * 0.82f, 0.0f, 0.0f);
        g_mode(G_MAX);
        g_ring(px, e_cy, ir + 4.0f, 1.3f, 0.65f * tide_eye_o);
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
    int i, j, k;

    if (vis->fresh) {
        tide_seen = vis->notes;
        tide_lev = tide_emp = tide_eye_x = tide_eye_xv = tide_comet_v = 0.0f;
        tide_eye_o = 0.16f;
        tide_hz = H_target;
        tide_hzv = 0.0f;
        tide_bolt_seed = 1u;
        for (i = 0; i < NVOICE; i++)
            tide_swell[i] = 0.0f;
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
    H = tide_hz;
    ey = minf(H - ER - 6.0f, 56.0f - 7.0f * glow);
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

    tide_sky(vis, ex, ey, ER, H, beat_p, mt);

    /* 2. Smooth Flowing Ocean Swell Ribbons + Pixel-Exact g_vspan Occlusion */
    g_mode(G_PAINT);
    g_rect(-2.0f, H, 244.0f, 244.0f - H, 0.0f);
    g_mode(G_MAX);

    {
        f32 ph0 = t * 0.4166667f;
        f32 ph1 = t * 0.4166667f * 2.0f;
        f32 amp_k = 0.60f + 1.05f * surge + 0.45f * tide_lev;

        for (k = 0; k < TIDE_NLINE; k++) {
            f32 u = (f32)k / (f32)(TIDE_NLINE - 1);
            f32 y0 = H + 5.0f + u * sqrtfx(u) * (224.0f - H);
            f32 amp = (2.2f + 9.0f * u) * amp_k;
            f32 wl = 1.0f / (92.0f + 115.0f * u);
            f32 dir = (k & 1) ? 1.0f : -1.0f;
            f32 heave = 7.0f * surge * u * sin_turns(ph0 + u * 0.3f);
            int px_x;

            for (j = 0; j < TIDE_NPT; j++) {
                f32 x = -3.0f + (f32)j * 3.0f;
                f32 y = amp * (sin_turns(x * wl + dir * ph0 + u * 1.1f) + 0.42f * sin_turns(x * wl * 1.75f - dir * ph1 + u * 0.5f));
                if (drift > 0.02f)
                    y += amp * drift * (0.36f * sin_turns(x * wl * 2.4f + ph1 + u * 1.6f));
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
                    if (d_eye < 1.0f) {
                        f32 push = (1.0f - d_eye * d_eye) * 24.0f * tide_eye_o;
                        y += push;
                    }
                }
                tide_poly[2 * j] = x;
                tide_poly[2 * j + 1] = y0 + y + heave;
            }

            /* Pixel-exact column occlusion beneath the smooth wave */
            for (px_x = 0; px_x < FB_W; px_x++) {
                f32 fx = ((f32)px_x + 3.0f) * (1.0f / 3.0f);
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

            /* 3. Eerie Submerged Abyssal Eye (framed clearly in parted foreground trough at k == 4) */
            if (k == 4 && tide_eye_o > 0.05f)
                tide_sub_eye(ph0, ph1, drift, glow, ab);
        }
    }
}

const InstDef inst_tide = {
    "TIDE",
    {128, 212, 255},
    {"GLOW", "HALO", "DRIFT", "SURGE"},
    {"MOON", "SUN", "ECLIPSE", "AURORA", "STORM", "FOG", "COMET", "ABYSS"},
    {{55, 25, 35, 30}, 0, {55, 60, 80, 62}, {0, 55, 0, 0}, {20, 4, 45, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    tide_block, tide_note, tide_render, 0, tide_draw,
};
