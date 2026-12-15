/* h1 - KNOT: bells and pure tones, added up from sine partials that each die away at their own
 * rate. The picture is a harmonograph: every sounding note is a pendulum going round at its own
 * pitch, the pen hangs from all of them, and the line it leaves is the harmony itself. An octave
 * is a three-leafed rose, a fifth has five petals, and because the keyboard is tempered
 * none of them quite closes, so the figure turns slowly for as long as the chord rings.
 *
 *   K1 BLOOM   the upper partials                      petals grow on the figure
 *   K2 RING    how long it rings                       the line stays out longer before it spirals in
 *   K3 TWIST   the partials stretch out of tune        the figure leaves the page and tumbles
 *   K4 WARP    the partials bend each other            the line shivers
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
#define NPART 4
typedef struct KAlgo {
    f32 rat[NPART], amp[NPART];
    f32 dec;                                     /* how long it rings, against the knob */
    f32 hi;                                      /* how much faster the upper partials die */
    f32 oct;                                     /* octaves up or down */
    f32 swell;                                   /* partials that arrive late (the gong) */
    f32 e1, e2;                                  /* the two petals the picture draws */
} KAlgo;

static const KAlgo KA[NALGO] = {
    {{2.0f, 3.0f, 4.0f, 5.0f}, {0.62f, 0.42f, 0.24f, 0.14f}, 0.72f, 1.6f, 0, 0, 2.0f, 3.0f},                /* PLUCK */
    {{1.183f, 1.506f, 2.0f, 2.662f}, {0.45f, 0.5f, 0.6f, 0.35f}, 1.3f, 0.35f, 0, 0, 2.0f, 2.662f},        /* BELL */
    {{2.0f, 3.0f, 4.0f, 6.0f}, {0.72f, 0.65f, 0.56f, 0.44f}, 4.5f, 0.08f, 0, 0.55f, 2.0f, 5.0f},          /* FORMANT */
    {{2.0f, 3.0f, 4.0f, 6.0f}, {0.6f, 0.5f, 0.4f, 0.3f}, 40.0f, 0.0f, 0, 0, 3.0f, 4.0f},                  /* ORGAN */
    {{1.34f, 1.72f, 2.25f, 2.91f}, {0.6f, 0.55f, 0.5f, 0.4f}, 2.2f, 0.15f, -1, 1.0f, 1.34f, 2.25f},       /* GONG */
    {{2.0f, 3.0f, 4.0f, 5.0f}, {0.65f, 0.52f, 0.40f, 0.30f}, 3.2f, 0.15f, 0, 0.85f, 2.0f, 4.0f},          /* BRASS */
    {{2.008f, 3.019f, 4.507f, 6.021f}, {0.55f, 0.50f, 0.42f, 0.35f}, 4.5f, 0.12f, 0, 0.90f, 3.019f, 6.021f}, /* SPECTRAL */
    {{0.5f, 1.004f, 1.498f, 2.007f}, {0.7f, 0.6f, 0.3f, 0.2f}, 3.0f, 0.1f, -1, 0.4f, 0.5f, 1.498f},       /* VOID */
    {{1.414f, 2.387f, 3.812f, 5.931f}, {0.72f, 0.62f, 0.52f, 0.42f}, 1.45f, 0.25f, 0, 0, 1.414f, 3.812f}, /* ANVIL */
};

static struct {
    int algo;
    f32 bloom, twist, warp;
    f32 kd[NPART + 1];                           /* per-block decay of the fundamental and each partial */
    f32 tau;                                     /* the fundamental's decay time, for the picture */
} N;

static SMALL void knot_block(const Blk *b)
{
    int algo = iclamp(b->algo, 0, NALGO - 1);
    const KAlgo *a = &KA[algo];
    f32 tau = 0.18f * exp2fx(b->k[1] * 5.2f) * a->dec, rate = b->sr / (f32)CTRL;
    int i;
    N.algo = algo;
    N.bloom = b->k[0];
    N.twist = b->k[2];
    N.warp = b->k[3];
    N.tau = tau;
    N.kd[0] = 1.0f - onepole_k(tau, rate);
    for (i = 0; i < NPART; i++)
        N.kd[i + 1] = 1.0f - onepole_k(tau / (1.0f + a->hi * (f32)(i + 1)), rate);
}

static SMALL void knot_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x6B4E07A1u + v->idx * 5381u;
    for (i = 0; i <= NPART; i++)
        v->s[i] = 1.0f;                          /* the partials' levels */
    v->s[5] = 1.0f;                              /* the strike */
    if (v->env < 0.001f) {
        v->s[6] = v->s[7] = 0.0f;
        for (i = 0; i < 6; i++)
            v->ph[i] = 0.0f;
    }
}

static void knot_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const KAlgo *a = &KA[N.algo];
    Svf sf;
    f32 fhz = mtof(v->pitch + b->bend + 12.0f * a->oct);
    if (N.algo == 5)                             /* BRASS: subtle lip-scoop attack */
        fhz *= 1.0f - 0.015f * exp2fx(-v->age * 16.0f);
    f32 f = fhz * b->isr, d[NPART], amp[NPART], g0 = v->s[0], strike = v->s[5];
    /* Unlocked TWIST (6%..85% nonlinear) & WARP (0.5..2.4x) — sweet at low settings, metallic shred at high */
    f32 stretch = N.twist * N.twist * (0.06f + 0.79f * N.twist);
    f32 warp = N.warp * N.warp * (0.5f + 1.9f * N.warp), late = sat(v->age * 1.4f);
    f32 drv = 1.0f + maxf(0.0f, N.warp - 0.35f) * 3.8f + (N.algo == 8 ? 1.8f + 1.5f * N.warp : 0.0f);
    f32 f1_form = 270.0f + 460.0f * (0.65f * N.bloom + 0.35f * N.twist);
    f32 f2_form = 720.0f * exp2fx(1.65f * (0.45f * N.bloom + 0.55f * N.twist));
    f32 strike_lv = (N.algo == 2 || N.algo == 6) ? 0.0f : (N.algo == 5 ? 0.08f : (N.algo == 8 ? 0.55f : 0.35f));
    f32 strike_k = N.algo == 0 ? 0.985f : 0.993f;
    int i, j, use_sf = N.warp > 0.35f || N.algo == 8;
    if (N.algo == 2) {
        stretch *= 0.04f;                        /* FORMANT: keep ratios vocal/harmonic, use TWIST to sweep choir/formant */
        g0 *= sat(v->age * 2.8f + 0.18f);
    } else if (N.algo == 6) {
        g0 *= sat(v->age * 3.0f + 0.35f);        /* SPECTRAL: smooth additive pad swell */
    } else if (N.algo == 8) {
        warp *= 1.0f + 1.4f * exp2fx(-v->age * 8.0f);
    }
    if (use_sf) {
        f32 sf_fc = N.algo == 8 ? clampf(fhz * 2.4f * exp2fx(N.bloom * 1.6f), 400.0f, 12000.0f)
                                : clampf(1200.0f * exp2fx(N.bloom * 3.8f), 200.0f, 14000.0f);
        svf_set(&sf, sf_fc, N.algo == 8 ? (2.4f + 2.8f * N.warp) : (1.2f + 2.8f * N.warp), b->isr);
    }
    for (j = 0; j < NPART; j++) {
        f32 r = a->rat[j];
        if (N.algo == 6)                         /* SPECTRAL: subtle shimmer detune across voices & twist */
            r *= 1.0f + (0.004f + 0.014f * N.twist) * ((j & 1) ? 1.0f : -1.0f);
        else
            r = maxf(0.25f, r * (1.0f + stretch * (r - 1.0f) * (j & 1 ? 1.0f : -0.55f))); /* TWIST: never negative */
        d[j] = minf(f * r, 0.45f);
        /* (a partial near half the rate fades out, as a glide or TWIST takes it there, instead of being
         * cut off between one block and the next: a click) */
        amp[j] = a->amp[j] * (0.15f + 1.1f * N.bloom) * v->s[j + 1] * sat((0.42f - d[j]) * 25.0f);
        if (N.algo == 2) {                       /* FORMANT: vowel throat spectral peaks around F1 and F2 */
            f32 fp = fhz * r;
            f32 df1 = (fp - f1_form) / (0.35f * f1_form + 60.0f);
            f32 df2 = (fp - f2_form) / (0.28f * f2_form + 120.0f);
            amp[j] *= 0.30f + 1.35f / (1.0f + df1 * df1) + 1.05f / (1.0f + df2 * df2);
        }
        if (a->swell > 0.0f) {
            f32 sw_env = N.algo == 5 ? sat(v->age * (5.5f - 0.9f * (f32)j)) : late * (1.0f + (f32)j * 0.3f);
            amp[j] *= lerpf(1.0f, sw_env, a->swell);
        }
    }
    for (i = 0; i < n; i++) {
        f32 x0 = tsin(v->ph[0]), pm = x0 * warp, x = x0 * g0;
        for (j = 0; j < NPART; j++) {
            x += amp[j] * tsin(v->ph[j + 1] + pm * (f32)(j + 1));
            v->ph[j + 1] += d[j];
            if (v->ph[j + 1] >= 1.0f) v->ph[j + 1] -= 1.0f;
        }
        if (strike_lv > 0.0f && strike > 0.002f) {
            x += strike * strike_lv * (0.3f + N.bloom) * noise_s(&v->u[0]);
            strike *= strike_k;
        }
        if (use_sf) {
            f32 lo, bp;
            x = softclip(x * drv) * (1.0f / (0.65f + 0.35f * drv));
            SVF_TICK(sf, &v->s[6], x, lo, bp);
            if (N.algo == 8)
                x = (x * 0.72f + bp * 0.65f + (x - lo - bp * sf.k) * 0.30f) * 1.35f;
            else
                x = lerpf(x, lo + 0.25f * bp, sat((N.warp - 0.35f) * 1.6f));
        }
        v->ph[0] += f;
        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        out[i] = x * (N.algo == 5 ? 0.42f : (N.algo == 6 ? 0.90f : 0.6f));
    }
    v->s[5] = strike;
    v->s[0] *= N.kd[0];                          /* each partial rings down at its own rate */
    for (j = 0; j < NPART; j++)
        v->s[j + 1] *= N.kd[j + 1];
}

/* ---- picture ---------------------------------------------------------------------------- */
#define KNOT_N      200
#define KNOT_BAND_H 10
#define KNOT_BAND_P (FB_W * KNOT_BAND_H)
typedef char knot_mem_check[(KNOT_BAND_P * 3u) <= sizeof(PicMem) ? 1 : -1];

static f32 k_px[KNOT_N + 1], k_py[KNOT_N + 1], k_pz[KNOT_N + 1];
static uint8_t k_ord[KNOT_N], k_al[KNOT_N];
static f32 knot_lev, knot_pulse, knot_pulsev, knot_vglow[5];
static uint32_t knot_seen;
static uint32_t knot_egg_seen;
static f32 knot_egg_t, knot_egg_cd, knot_egg_clk, knot_ht[5], knot_hp[5];
static int knot_hi, knot_hn, knot_cdone;

static APART f32 knot_egg_env(f32 f, f32 f_in0, f32 f_in1, f32 f_out0, f32 f_out1)
{
    if (f < f_in0 || f > f_out1) return 0.0f;
    if (f < f_in1) return smooth01((f - f_in0) / (f_in1 - f_in0));
    if (f > f_out0) return 1.0f - smooth01((f - f_out0) / (f_out1 - f_out0));
    return 1.0f;
}

static APART void draw_occult_rune(f32 cx, f32 cy, f32 sz, int idx, f32 rot, f32 a)
{
    f32 ca = cos_turns(rot), sa = sin_turns(rot);
    #define RX(lx, ly) (cx + (lx) * ca - (ly) * sa)
    #define RY(lx, ly) (cy + (lx) * sa + (ly) * ca)
    f32 t0x = RX(0.0f, -sz), t0y = RY(0.0f, -sz);
    f32 b0x = RX(-sz * 0.72f, sz * 0.65f), b0y = RY(-sz * 0.72f, sz * 0.65f);
    f32 b1x = RX( sz * 0.72f, sz * 0.65f), b1y = RY( sz * 0.72f, sz * 0.65f);
    g_line(t0x, t0y, b0x, b0y, 1.3f, a);
    g_line(b0x, b0y, b1x, b1y, 1.3f, a);
    g_line(b1x, b1y, t0x, t0y, 1.3f, a);
    if ((idx & 1) == 0) {
        g_line(RX(-sz * 0.85f, 0.0f), RY(-sz * 0.85f, 0.0f), RX(sz * 0.85f, 0.0f), RY(sz * 0.85f, 0.0f), 1.3f, a);
        g_line(RX(0.0f, -sz * 1.15f), RY(0.0f, -sz * 1.15f), RX(0.0f, sz * 0.95f), RY(0.0f, sz * 0.95f), 1.3f, a);
    } else {
        g_line(RX(-sz * 0.55f, -sz * 0.35f), RY(-sz * 0.55f, -sz * 0.35f), RX(sz * 0.55f, -sz * 0.35f), RY(sz * 0.55f, -sz * 0.35f), 1.3f, a);
        g_disc(cx, cy + sz * 0.1f, 2.0f, a);
    }
    #undef RX
    #undef RY
}

/* Evaluate {5/2} pentagram point with sleek filleted vertices + exact alternating over/under depth z */
static APART void pentagram_pt(f32 u, f32 R, f32 rot, f32 fillet, f32 *ox, f32 *oy, f32 *oz)
{
    f32 e5 = fractf(u) * 5.0f;
    int k = iclamp((int)e5, 0, 4);
    f32 s = e5 - (f32)k;
    int v_prev = ((k + 4) * 2) % 5;
    int v0 = (k * 2) % 5;
    int v1 = ((k + 1) * 2) % 5;
    int v_next = ((k + 2) * 2) % 5;
    f32 ap = (f32)v_prev * 0.2f - 0.25f + rot;
    f32 a0 = (f32)v0 * 0.2f - 0.25f + rot;
    f32 a1 = (f32)v1 * 0.2f - 0.25f + rot;
    f32 an = (f32)v_next * 0.2f - 0.25f + rot;
    f32 px0 = cos_turns(ap) * R, py0 = sin_turns(ap) * R;
    f32 x0 = cos_turns(a0) * R, y0 = sin_turns(a0) * R;
    f32 x1 = cos_turns(a1) * R, y1 = sin_turns(a1) * R;
    f32 nx1 = cos_turns(an) * R, ny1 = sin_turns(an) * R;
    if (s < fillet) {
        f32 q = 0.5f + 0.5f * (s / fillet);
        f32 ax = lerpf(px0, x0, 1.0f - fillet), ay = lerpf(py0, y0, 1.0f - fillet);
        f32 bx = lerpf(x0, x1, fillet), by = lerpf(y0, y1, fillet);
        f32 m1x = lerpf(ax, x0, q), m1y = lerpf(ay, y0, q);
        f32 m2x = lerpf(x0, bx, q), m2y = lerpf(y0, by, q);
        *ox = lerpf(m1x, m2x, q);
        *oy = lerpf(m1y, m2y, q);
    } else if (s > 1.0f - fillet) {
        f32 q = 0.5f * ((s - (1.0f - fillet)) / fillet);
        f32 ax = lerpf(x0, x1, 1.0f - fillet), ay = lerpf(y0, y1, 1.0f - fillet);
        f32 bx = lerpf(x1, nx1, fillet), by = lerpf(y1, ny1, fillet);
        f32 m1x = lerpf(ax, x1, q), m1y = lerpf(ay, y1, q);
        f32 m2x = lerpf(x1, bx, q), m2y = lerpf(y1, by, q);
        *ox = lerpf(m1x, m2x, q);
        *oy = lerpf(m1y, m2y, q);
    } else {
        *ox = lerpf(x0, x1, s);
        *oy = lerpf(y0, y1, s);
    }
    /* s=0.382 crosses another edge's s=0.618: sin_turns(s) gives +0.676 OVER vs -0.676 UNDER */
    *oz = sin_turns(s);
}

static APART void knot_sort(int n)
{
    static const int GAPS[5] = {57, 23, 10, 4, 1};
    int g, i, j;
    for (i = 0; i < n; i++)
        k_ord[i] = (uint8_t)i;
    for (g = 0; g < 5; g++) {
        int gap = GAPS[g];
        for (i = gap; i < n; i++) {
            uint8_t v = k_ord[i];
            f32 zv = k_pz[v] + k_pz[v + 1];
            j = i;
            while (j >= gap) {
                uint8_t u = k_ord[j - gap];
                if (k_pz[u] + k_pz[u + 1] <= zv)
                    break;
                k_ord[j] = u;
                j -= gap;
            }
            k_ord[j] = v;
        }
    }
}

/* Strip Z-buffered dual-rail neon ribbon inside pic_mem.knot_bed (zero large .bss buffers!) */
static APART void knot_raster_bands(int dim256, f32 w_base)
{
    uint8_t *base = (uint8_t *)pic_mem.knot_bed;
    uint8_t *zbuf = base;
    uint8_t *own  = base + KNOT_BAND_P;
    uint8_t *ink  = base + KNOT_BAND_P * 2u;
    int band, s, x, y, i;

    for (band = 0; band < FB_H / KNOT_BAND_H; band++) {
        int by0 = band * KNOT_BAND_H;
        int by1 = by0 + KNOT_BAND_H - 1;
        G_POLL();
        for (i = 0; i < KNOT_BAND_P; i++) {
            zbuf[i] = 0;
            own[i] = 255;
            ink[i] = 0;
        }

        for (s = 0; s < KNOT_N; s++) {
            int idx = k_ord[s];
            f32 x0 = k_px[idx], y0 = k_py[idx], x1 = k_px[idx + 1], y1 = k_py[idx + 1];
            f32 z0 = k_pz[idx], z1 = k_pz[idx + 1];
            f32 zm = 0.5f * (z0 + z1);
            f32 hw = w_base + 1.1f * sat(0.5f + zm * 0.6f);
            f32 pad = hw + 6.5f;
            f32 miny = minf(y0, y1) - pad, maxy = maxf(y0, y1) + pad;
            f32 dx, dy, l2, inv_l2, inv_len, ux, uy, al;
            int xa, xb, ya, yb;

            if (maxy < (f32)by0 || miny > (f32)by1)
                continue;

            dx = x1 - x0; dy = y1 - y0;
            l2 = dx * dx + dy * dy;
            inv_l2 = l2 > 1e-4f ? 1.0f / l2 : 0.0f;
            inv_len = l2 > 1e-4f ? rsqrtf(l2) : 0.0f;
            ux = dx * inv_len; uy = dy * inv_len;
            al = (f32)k_al[idx] * (1.0f / 255.0f);

            xa = imax(0, ifloor(minf(x0, x1) - pad));
            xb = imin(FB_W - 1, ifloor(maxf(x0, x1) + pad) + 1);
            ya = imax(by0, ifloor(miny));
            yb = imin(by1, ifloor(maxy) + 1);

            for (y = ya; y <= yb; y++) {
                int row_off = (y - by0) * FB_W;
                for (x = xa; x <= xb; x++) {
                    f32 px_f = (f32)x - x0, py_f = (f32)y - y0;
                    f32 t_raw = (px_f * dx + py_f * dy) * inv_l2;
                    f32 t_cl = sat(t_raw);
                    f32 cx = x0 + dx * t_cl, cy = y0 + dy * t_cl;
                    f32 ddx = (f32)x - cx, ddy = (f32)y - cy;
                    f32 d_cap = sqrtfx(ddx * ddx + ddy * ddy);
                    f32 d_perp, end_fade, zp, rail_cov, core_cov, rib_cov, rib_val;
                    int bidx, zq, di;
                    uint8_t own_v;

                    if (d_cap > hw + 5.2f)
                        continue;

                    d_perp = absf(px_f * (-uy) + py_f * ux);
                    end_fade = (t_raw >= 0.0f && t_raw <= 1.0f) ? 1.0f : sat(1.0f - (t_raw < 0.0f ? -t_raw : t_raw - 1.0f) * 3.5f);
                    bidx = row_off + x;
                    zp = lerpf(z0, z1, t_cl);
                    zq = iclamp((int)((zp + 2.6f) * 48.846f + 0.5f), 1, 255);
                    own_v = own[bidx];
                    di = own_v != 255 ? (idx > (int)own_v ? idx - (int)own_v : (int)own_v - idx) : 0;
                    if (di > KNOT_N / 2)
                        di = KNOT_N - di;

                    rail_cov = sat(1.15f - absf(d_perp - hw)) * end_fade;
                    core_cov = sat(hw - d_cap + 0.5f);
                    rib_cov = sat(hw + 1.0f - d_cap);
                    rib_val = maxf(rail_cov * al, core_cov * al * 0.24f);

                    if (own_v != 255 && di > 11 && zq > (int)zbuf[bidx] + 2) {
                        f32 gap_cov = sat(hw + 4.8f - d_cap);
                        int cur = ink[bidx];
                        int dark = (int)((f32)cur * (1.0f - gap_cov));
                        int new_v = (int)(rib_val * 255.0f + 0.5f);
                        int blended = (int)lerpf((f32)dark, (f32)new_v, rib_cov);
                        ink[bidx] = (uint8_t)iclamp(blended, 0, 255);
                        if (rib_cov > 0.35f) {
                            zbuf[bidx] = (uint8_t)zq;
                            own[bidx] = (uint8_t)idx;
                        }
                    } else {
                        int v = iclamp((int)(rib_val * 255.0f + 0.5f), 0, 255);
                        if (v > ink[bidx])
                            ink[bidx] = (uint8_t)v;
                        if (rib_cov > 0.35f && zq > (int)zbuf[bidx]) {
                            zbuf[bidx] = (uint8_t)zq;
                            own[bidx] = (uint8_t)idx;
                        }
                    }
                }
            }
        }

        for (y = by0; y <= by1; y++) {
            uint8_t *fb_row = &g_fb[y * FB_W];
            uint8_t *in_row = &ink[(y - by0) * FB_W];
            for (x = 0; x < FB_W; x++) {
                uint8_t iv = in_row[x];
                if (iv > 0) {
                    int m = (iv * dim256) >> 8;
                    if (m > fb_row[x])
                        fb_row[x] = (uint8_t)m;
                }
            }
        }
    }

    {
        uint32_t *w = pic_mem.knot_bed;
        uint32_t nw = sizeof(PicMem) / 4u;
        for (i = 0; i < (int)nw; i++)
            w[i] = 0;
    }
}

static SMALL void knot_draw(const Vis *vis)
{
    const KAlgo *ka = &KA[vis->algo];
    f32 dt = vis->dt, t = vis->t;
    f32 bloom = vis->k[0], ring = vis->k[1], twist = vis->k[2], warp = vis->k[3];
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 algo_t = vis->algo_t, mt = smooth01(algo_t);
    f32 chaos = sin_turns(sat(algo_t) * 0.5f);
    f32 R, rot, energy_u, fillet, w_base;
    f32 ritual_lock = 0.0f, laser_pow = 0.0f, egg_f = 0.0f;
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    int i, j, dim256;

    chaos = chaos * chaos * (3.0f - 2.0f * chaos);

    if (vis->fresh) {
        knot_seen = vis->notes;
        knot_lev = knot_pulse = knot_pulsev = 0.0f;
        for (i = 0; i < 5; i++)
            knot_vglow[i] = 0.0f;
        knot_egg_seen = vis->hand;
        knot_egg_t = knot_egg_cd = knot_egg_clk = 0.0f;
        knot_hi = knot_hn = knot_cdone = 0;
    }

    knot_egg_clk += dt;
    if (knot_egg_cd > 0.0f)
        knot_egg_cd = maxf(0.0f, knot_egg_cd - dt);
    {
        int held = 0, trig = 0;
        for (i = 0; i < NVOICE; i++)
            held += vis->v[i].on && vis->v[i].gate && !vis->v[i].seq;
        if (held < 2)
            knot_cdone = 0;
        if (knot_egg_t > 0.0f) {
            knot_egg_t = maxf(0.0f, knot_egg_t - dt);
            knot_egg_seen = vis->hand;
            knot_hn = 0;
            egg_f = 11.0f + (1.50f - knot_egg_t) * 20.0f;
            ritual_lock = knot_egg_env(egg_f, 11.0f, 16.0f, 34.0f, 40.0f);
            laser_pow = knot_egg_env(egg_f, 17.0f, 21.0f, 32.0f, 36.0f);
        } else {
            if (held >= 5 && !knot_cdone && knot_egg_cd <= 0.0f)
                trig = 1;
            if (vis->hand != knot_egg_seen) {
                knot_egg_seen = vis->hand;
                if (knot_egg_cd <= 0.0f) {
                    knot_ht[knot_hi] = knot_egg_clk;
                    knot_hp[knot_hi] = vis->hand_pitch;
                    knot_hi = (knot_hi + 1) % 5;
                    if (knot_hn < 5)
                        knot_hn++;
                    if (knot_hn >= 5 && (knot_egg_clk - knot_ht[knot_hi]) <= 1.5f) {
                        int ndist = 0, a, b;
                        for (a = 0; a < 5; a++) {
                            int dup = 0;
                            for (b = 0; b < a; b++)
                                if (absf(knot_hp[a] - knot_hp[b]) < 0.5f)
                                    dup = 1;
                            if (!dup)
                                ndist++;
                        }
                        if (ndist >= 3)
                            trig = 1;
                    }
                } else {
                    knot_hn = 0;
                }
            }
            if (trig && knot_egg_cd <= 0.0f && EGGS_ON) {
                knot_egg_t = 1.50f;
                knot_egg_cd = 4.0f;
                knot_hn = 0;
                egg_f = 11.0f;
                if (held >= 5)
                    knot_cdone = 1;
            }
        }
    }

    knot_lev += (sat(vis->level * 2.4f) - knot_lev) * minf(1.0f, dt * 8.0f);
    if (vis->notes != knot_seen) {
        int vi = ((int)(vis->last_pitch + 0.5f) % 5 + 5) % 5;
        knot_seen = vis->notes;
        knot_pulsev += 3.5f;
        knot_vglow[vi] = 1.0f;
    }
    for (i = 0; i < 5; i++)
        knot_vglow[i] = maxf(0.0f, knot_vglow[i] - dt * 1.8f);
    spring_z(&knot_pulse, &knot_pulsev, 0.0f, 18.0f, 0.34f, dt);

    /* Read g_dim() cleanly via 1-pixel probe at (0,0) before rasterizing */
    {
        uint8_t prev0 = g_fb[0];
        g_fb[0] = 0;
        g_mode(G_MAX);
        g_rect(0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        dim256 = (int)g_fb[0] + (g_fb[0] ? 1 : 0);
        g_fb[0] = prev0;
    }

    rot = t * (0.2f / 2.40f) + 0.03f * sin_turns(t * 0.4166667f);
    R = 108.0f + 5.0f * beat_p + 5.0f * maxf(-0.2f, knot_pulse);
    energy_u = fractf(t * 0.8333333f);
    fillet = algo == 5 ? 0.018f : 0.055f;
    w_base = algo == 4 ? 4.2f : 3.5f;

    /* Hidden Easter Egg: Pentagram Ritual Lock */
    if (ritual_lock > 0.0f) {
        f32 rot_err = fractf(rot * 5.0f + 0.5f) - 0.5f;
        rot = lerpf(rot, rot - rot_err * 0.2f, ritual_lock);
        R = lerpf(R, 102.0f, ritual_lock);
        fillet = lerpf(fillet, 0.008f, ritual_lock);
        bloom *= (1.0f - ritual_lock);
        twist *= (1.0f - ritual_lock);
        warp *= (1.0f - ritual_lock);
    }

    /* Background sacred resonance rings & algo geometry */
    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, 84.0f + 34.0f * ring + 18.0f * knot_lev + 30.0f * laser_pow,
           0.14f + 0.18f * knot_lev + 0.12f * beat_p + 0.25f * laser_pow);
    g_mode(G_MAX);
    for (i = 0; i < 3; i++) {
        f32 rr = 46.0f + (f32)i * 34.0f + 4.0f * sin_turns(t * 0.4166667f + (f32)i * 0.25f);
        if (algo == 7)
            rr -= 6.0f * knot_lev;
        g_ring(120.0f, 120.0f, rr, 1.2f, (0.14f + 0.26f * ring + 0.16f * beat_p) * (1.0f - 0.35f * chaos));
    }
    if (algo == 3) {                             /* ORGAN: 10-petal mandala ticks */
        f32 fade = 1.0f - ritual_lock;
        if (fade > 0.02f) {
            for (i = 0; i < 10; i++) {
                f32 an = (f32)i * 0.1f + rot;
                g_line(120.0f + cos_turns(an) * 42.0f, 120.0f + sin_turns(an) * 42.0f,
                       120.0f + cos_turns(an) * (66.0f + 24.0f * bloom), 120.0f + sin_turns(an) * (66.0f + 24.0f * bloom),
                       1.2f, (0.18f + 0.20f * bloom) * fade);
            }
        }
    } else if (algo == 1) {                      /* BELL: inner pentagon chord ring */
        f32 fade = 1.0f - ritual_lock;
        if (fade > 0.02f) {
            f32 p5[2 * 5];
            for (i = 0; i < 5; i++) {
                f32 an = (f32)i * 0.2f - 0.25f + rot;
                p5[2 * i] = 120.0f + cos_turns(an) * (R * 0.382f);
                p5[2 * i + 1] = 120.0f + sin_turns(an) * (R * 0.382f);
            }
            g_poly(p5, 5, 1, 1.3f, (0.25f + 0.25f * knot_lev) * fade);
        }
    } else if (algo == 7) {                      /* VOID: deep dark core */
        f32 fade = 1.0f - ritual_lock;
        if (fade > 0.02f) {
            g_mode(G_PAINT);
            g_disc(120.0f, 120.0f, (24.0f + 6.0f * knot_lev) * fade, 0.0f);
            g_mode(G_MAX);
            g_ring(120.0f, 120.0f, 25.0f + 6.0f * knot_lev, 1.5f, (0.45f + 0.35f * knot_lev) * fade);
        }
    }

    /* Outer Occult Rune Ring during Ritual Lock */
    if (ritual_lock > 0.02f) {
        f32 ring_rot = (egg_f - 11.0f) * 0.004f;
        g_ring(120.0f, 120.0f, 104.0f, 1.9f, 0.90f * ritual_lock);
        g_ring(120.0f, 120.0f, 117.0f, 1.4f, 0.72f * ritual_lock);
        for (i = 0; i < 60; i++) {
            f32 an = (f32)i / 60.0f + ring_rot;
            f32 r0 = (i % 5 == 0) ? 104.0f : 112.0f;
            g_line(120.0f + cos_turns(an) * r0, 120.0f + sin_turns(an) * r0,
                   120.0f + cos_turns(an) * 117.0f, 120.0f + sin_turns(an) * 117.0f,
                   (i % 5 == 0) ? 1.8f : 1.0f, ((i % 5 == 0) ? 0.85f : 0.42f) * ritual_lock);
        }
        for (i = 0; i < 5; i++) {
            f32 sector_an = (f32)i * 0.2f - 0.25f + 0.1f;
            f32 rx = 120.0f + cos_turns(sector_an) * 95.0f;
            f32 ry = 120.0f + sin_turns(sector_an) * 95.0f;
            draw_occult_rune(rx, ry, 7.5f, i, sector_an + 0.25f, 0.88f * ritual_lock);
        }
    }

    for (i = 0; i <= KNOT_N; i++) {
        f32 u = (f32)i / (f32)KNOT_N;
        f32 x_p, y_p, z_p, x_c, y_c, z_c, x, y, z, ca, sa, tx, tz, q;
        f32 ph = t * 0.4166667f;
        f32 petal = 0.16f * (0.35f + bloom);

        pentagram_pt(u, R, rot, fillet, &x_p, &y_p, &z_p);

        /* BLOOM adds live harmonic petal breath to the pentagram arms */
        if (bloom > 0.05f && (knot_lev > 0.04f || bloom > 0.35f)) {
            f32 bl_amt = bloom * (2.5f + 7.0f * knot_lev);
            f32 bl_w = sin_turns(u * ka->e1 * 5.0f + ph) + 0.5f * cos_turns(u * ka->e2 * 5.0f - ph);
            x_p += cos_turns(u * 5.0f + rot) * bl_amt * bl_w;
            y_p += sin_turns(u * 5.0f + rot) * bl_amt * bl_w;
        }

        x_c = 84.0f * (0.68f * cos_turns(3.0f * u + ph) + petal * cos_turns(5.0f * u - ph * 2.0f) + 0.16f * sin_turns(2.0f * u + ph));
        y_c = 84.0f * (0.68f * sin_turns(5.0f * u - ph) - petal * sin_turns(3.0f * u + ph * 2.0f) + 0.16f * cos_turns(2.0f * u - ph));
        z_c = sin_turns(4.0f * u + ph * 2.0f) * 0.85f + 0.30f * cos_turns(5.0f * u - ph);

        x = lerpf(x_p, x_c, chaos);
        y = lerpf(y_p, y_c, chaos);
        z = lerpf(z_p, z_c, chaos);

        if (warp > 0.02f || chaos > 0.05f) {
            f32 w_amp = (warp * 5.0f + chaos * 3.5f) * (0.35f + 0.65f * knot_lev);
            f32 w_sig = sin_turns(u * 15.0f - t * 1.6667f);
            if (vis->scope && knot_lev > 0.05f) {
                int si = (vis->scope_pos + (i * SCOPE_N / KNOT_N)) & (SCOPE_N - 1);
                w_sig += vis->scope[si] * 0.85f * warp;
            }
            x += w_sig * w_amp * cos_turns(u * 5.0f);
            y += w_sig * w_amp * sin_turns(u * 5.0f);
        }

        {
            f32 tilt_a = (0.12f * twist + 0.20f * chaos) * sin_turns(t * 0.4166667f);
            ca = cos_turns(tilt_a);
            sa = sin_turns(tilt_a);
            tx = x * ca + z * 28.0f * sa;
            tz = clampf(-x * sa * 0.012f + z * ca, -2.5f, 2.5f);
            q = 1.0f / (1.0f - tz * 0.13f);
            k_px[i] = 120.0f + tx * q;
            k_py[i] = 120.0f + y * q;
            k_pz[i] = tz;
        }
    }

    for (i = 0; i < KNOT_N; i++) {
        f32 u = ((f32)i + 0.5f) / (f32)KNOT_N;
        f32 d_pulse = absf(fractf(u - energy_u + 0.5f) - 0.5f);
        f32 pulse_glow = sat(1.0f - d_pulse * 8.0f) * (0.45f + 0.55f * knot_lev);
        f32 zm = 0.5f * (k_pz[i] + k_pz[i + 1]);
        f32 al = sat(0.58f + 0.42f * sat(0.5f + zm * 0.65f) + 0.30f * pulse_glow + 0.20f * ritual_lock);
        k_al[i] = (uint8_t)iclamp((int)(al * 255.0f + 0.5f), 0, 255);
    }

    if (algo == 6) {                             /* CHIME: harmonic chord strings across active vertices */
        for (i = 0; i < 5; i++) {
            if (knot_vglow[i] > 0.05f) {
                int i0 = (i * KNOT_N) / 5;
                int i1 = (((i + 2) % 5) * KNOT_N) / 5;
                g_line(k_px[i0], k_py[i0], k_px[i1], k_py[i1], 1.1f, 0.38f * knot_vglow[i]);
            }
        }
    }

    knot_sort(KNOT_N);
    knot_raster_bands(dim256, w_base);

    /* 5-Vertex Ignition & Laser Convergence onto Center Sigil */
    if (ritual_lock > 0.05f) {
        f32 c_rot = (egg_f - 16.0f) * -0.018f;
        f32 p5[2 * 5], star5[2 * 5];
        for (j = 0; j < 5; j++) {
            int vi = (j * KNOT_N) / 5;
            f32 vx = k_px[vi], vy = k_py[vi];
            f32 v_lit = sat((egg_f - 15.0f - (f32)((j * 2) % 5) * 0.7f) * 0.45f) * laser_pow;
            if (v_lit > 0.02f) {
                g_mode(G_ADD);
                g_glow(vx, vy, 26.0f * v_lit, 0.78f * v_lit);
                g_beam(vx, vy, 120.0f, 120.0f, 4.8f * v_lit, 3.6f * v_lit, 0.48f * v_lit, 0.62f * v_lit, 1.0f);
                g_mode(G_MAX);
                g_line(vx, vy, 120.0f, 120.0f, 2.0f, sat(v_lit));
                g_line(vx - 8.0f * v_lit, vy, vx + 8.0f * v_lit, vy, 1.6f, v_lit);
                g_line(vx, vy - 8.0f * v_lit, vx, vy + 8.0f * v_lit, 1.6f, v_lit);
                g_disc(vx, vy, 4.2f * v_lit, 1.0f);
            }
        }
        if (laser_pow > 0.05f) {
            f32 sr = 29.0f * laser_pow;
            g_mode(G_PAINT);
            g_disc(120.0f, 120.0f, sr * 0.52f, 0.0f);
            g_mode(G_ADD);
            g_glow(120.0f, 120.0f, 44.0f * laser_pow, 0.75f * laser_pow);
            g_mode(G_MAX);
            for (j = 0; j < 5; j++) {
                f32 a0 = (f32)j * 0.2f - 0.25f + c_rot;
                f32 a1 = (f32)((j * 2) % 5) * 0.2f + 0.25f - c_rot * 1.4f;
                p5[2 * j] = 120.0f + cos_turns(a0) * sr;
                p5[2 * j + 1] = 120.0f + sin_turns(a0) * sr;
                star5[2 * j] = 120.0f + cos_turns(a1) * (sr * 0.82f);
                star5[2 * j + 1] = 120.0f + sin_turns(a1) * (sr * 0.82f);
            }
            g_poly(p5, 5, 1, 1.8f, laser_pow);
            g_poly(star5, 5, 1, 1.4f, 0.90f * laser_pow);
            g_ring(120.0f, 120.0f, 10.0f * laser_pow, 2.0f, laser_pow);
            g_disc(120.0f, 120.0f, 4.5f * laser_pow, 1.0f);
            if (egg_f >= 20.0f && egg_f <= 34.0f) {
                f32 pu = fractf((egg_f - 20.0f) / 5.0f);
                f32 pr = 22.0f + pu * 120.0f;
                f32 pa = (1.0f - pu) * 0.70f * laser_pow;
                g_ring(120.0f, 120.0f, pr, 2.0f, pa);
            }
        }
    }

    /* Vertex accents for active notes / GLASS algorithm */
    for (j = 0; j < 5; j++) {
        if (knot_vglow[j] > 0.05f || algo == 2) {
            int vi = (j * KNOT_N) / 5;
            f32 va = maxf(algo == 2 ? 0.45f : 0.0f, knot_vglow[j]);
            g_disc(k_px[vi], k_py[vi], 2.0f + 2.2f * knot_vglow[j], va);
        }
    }

    /* Traveling luminous energy node(s) tracing the knot */
    {
        int nnode = algo == 1 ? 2 : 1;
        for (j = 0; j < nnode; j++) {
            f32 eu = fractf(energy_u + (f32)j * 0.5f);
            int ei = iclamp((int)(eu * (f32)KNOT_N), 0, KNOT_N - 1);
            g_mode(G_ADD);
            g_glow(k_px[ei], k_py[ei], 22.0f + 14.0f * knot_lev, 0.45f + 0.35f * knot_lev + 0.20f * beat_p);
            g_mode(G_MAX);
            g_disc(k_px[ei], k_py[ei], 3.2f + 1.8f * knot_lev, 1.0f);
        }
    }
}

const InstDef inst_knot = {
    "KNOT",
    {196, 164, 255},
    {"BLOOM", "RING", "TWIST", "WARP"},
    {"WIRE PLUCK", "CRYPT BELL", "THROAT VOX", "RAVE ORGAN", "IRON GONG", "HEX BRASS", "SPECTRAL", "VOID SINE", "666 ANVIL"},
    {{35, 60, 12, 0}, 0, {0, 60, 100, 78}, {0, 55, 0, 0}, {12, 4, 38, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.27f,
    knot_block, knot_note, knot_render, 0, knot_draw,
};
