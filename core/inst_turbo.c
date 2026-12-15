/* h1 - TURBO: the eighties, at dusk, at speed. Polysynth saws, an FM electric piano, slap bass,
 * synth brass, all of it a little warped the way an old tape is. The picture is the drive: a road
 * running off to a slatted sun over a wire-mesh world, things going by on both sides, and a car
 * that goes where the tune goes: low notes pull it left, high notes right, and the road bends
 * after it.
 *
 *   K1 CHORUS  the oscillators spread apart             more lanes on the road
 *   K2 TAPE    wow, flutter, a tired machine            the picture tears and slips like a worn tape
 *   K3 GLARE   the filter opens                         the sun grows and burns through its slats
 *   K4 DRIVE   pushed into the red                      the whole world goes by faster
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 chorus, tape, glare, drive, wow, step;
} T;
static f32 wow_ph, flut_ph, step_ph;

static SMALL void turbo_block(const Blk *b)
{
    f32 dt = b->step;
    T.algo = iclamp(b->algo, 0, NALGO - 1);
    T.chorus = b->k[0];
    T.tape = b->k[1];
    T.glare = b->k[2];
    T.drive = b->k[3];
    wow_ph = fractf(wow_ph + 0.55f * dt);
    flut_ph = fractf(flut_ph + 6.3f * dt);
    T.wow = T.tape * T.tape * (0.55f * tsin(wow_ph) + 0.12f * tsin(flut_ph));
    step_ph = fractf(step_ph + b->bpm * (1.0f / 15.0f) * dt);         /* sixteenths, for the arcade's echo */
    T.step = step_ph;
}

static SMALL void turbo_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x7B0B0001u + v->idx * 7919u;
    if (v->env < 0.001f) {
        for (i = 0; i < 4; i++)
            v->ph[i] = fractf(v->r1 * (f32)(i + 1) * 0.37f);
        v->s[0] = v->s[1] = 0.0f;
    }
    v->s[2] = 1.0f;                              /* the pluck of the filter, or of the FM */
    v->s[3] = 0.0f;
}

static void turbo_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf fl;
    f32 dt = (f32)n * b->isr, pitch = v->pitch + b->bend + T.wow, f, d0, d1, d2, det = 0.05f + 0.3f * T.chorus, pk = v->s[2];
    f32 cut, q = 1.1f, drive = 1.0f + 5.0f * T.drive * T.drive, comp = 1.0f / (1.0f + 1.6f * T.drive), amp = 1.0f, lo, bp;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], fmi = 0.0f, pw = 0.5f;
    int algo = T.algo, i;

    switch (algo) {
    default: break;
    case 1: case 2: pitch -= 12.0f; break;                           /* EBM BASS / SLAP */
    case 3: pitch -= 0.5f * exp2fx(-v->age * 18.0f); break;          /* BRASS scoops up into the note */
    case 4: det = 0.08f + 0.35f * T.chorus; break;                   /* RAVE 5TH: 1-voice 5th/oct stab */
    case 5:                                                          /* ITALO: octave pluck bass-lead */
        v->s[3] = fractf(v->s[3] + 5.2f * dt);
        pitch += 0.18f * tsin(v->s[3]) * sat(v->age * 3.0f - 0.6f);
        pw = 0.5f + 0.32f * tsin(v->s[3] * 0.31f + v->r2);
        break;
    case 6:                                      /* ARCADE: the note comes back on every sixteenth, an octave up, fading */
        amp = 0.45f + 1.1f * exp2fx(-fractf(T.step + 0.001f) * 5.0f) * exp2fx(-v->age * 1.2f);
        if (((int)(v->age * b->bpm * (1.0f / 15.0f))) & 1)
            pitch += 12.0f;
        break;
    case 8:                                      /* MENTASM: aggressive pitch sweep + rapid PWM */
        v->s[3] = fractf(v->s[3] + (1.4f + 2.4f * T.chorus) * dt);
        pitch -= 5.0f * exp2fx(-v->age * 11.0f);
        pw = 0.5f + 0.38f * tsin(v->s[3]);
        break;
    }
    f = mtof(pitch);
    d0 = minf(f * b->isr, 0.45f);
    if (algo == 1) {
        d1 = minf(d0 * 2.0f * exp2fx(det * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * exp2fx(-det * 0.8f * (1.0f / 12.0f)), 0.45f);
    } else if (algo == 4) {
        d1 = minf(d0 * 1.4983f * exp2fx(det * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * 2.0f * exp2fx(-det * (1.0f / 12.0f)), 0.45f);
    } else if (algo == 5) {
        d1 = minf(d0 * exp2fx(det * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * 2.0f * exp2fx(-det * (1.0f / 12.0f)), 0.45f);
    } else if (algo == 7) {
        d1 = minf(d0 * 1.4983f * exp2fx(det * 0.5f * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * 2.0f * exp2fx(-det * 0.5f * (1.0f / 12.0f)), 0.45f);
    } else if (algo == 8) {
        d1 = minf(d0 * exp2fx((0.18f + 0.55f * T.chorus) * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * 2.0f * exp2fx(-(0.15f + 0.40f * T.chorus) * (1.0f / 12.0f)), 0.45f);
    } else {
        d1 = minf(d0 * exp2fx(det * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * exp2fx(-det * 0.8f * (1.0f / 12.0f)), 0.45f);
    }
    cut = 180.0f * exp2fx(T.glare * 6.2f);
    switch (algo) {
    default: cut *= 1.0f + 5.0f * pk; break;
    case 1: cut = 160.0f * exp2fx(T.glare * 5.6f) * (0.8f + 5.5f * pk * pk); q = 2.6f + 1.4f * T.glare; drive *= 1.35f; comp *= 1.25f; break;
    case 2: cut = 900.0f * exp2fx(T.glare * 4.2f); break;
    case 3: cut *= 0.6f + 5.0f * sat(v->age * 11.0f) * (0.35f + 0.65f * pk); q = 1.5f; break;
    case 4: cut *= 0.9f + 6.0f * pk; q = 1.8f; break;
    case 5: cut = 210.0f * exp2fx(T.glare * 5.8f) * (0.7f + 5.0f * pk); q = 2.1f; break;
    case 7: cut = 420.0f * exp2fx(T.glare * 4.8f) * (0.7f + 3.8f * pk * pk); q = 1.3f; break;
    case 8: cut = 280.0f * exp2fx(T.glare * 5.8f) * (1.1f + 3.6f * pk); q = 2.6f; break;
    }
    svf_set(&fl, minf(cut, 15000.0f), q, b->isr);
    fmi = (algo == 2 ? 0.9f : (algo == 7 ? 0.55f : 0.5f)) * (0.25f + 1.4f * T.glare) * VEL_FM(v);

    for (i = 0; i < n; i++) {
        f32 x;
        switch (algo) {
        default:
        case 0: case 3: case 4:
            x = (saw_bl(p0, d0) + saw_bl(p1, d1) + saw_bl(p2, d2)) * 0.55f;
            break;
        case 1:                                  /* EBM BASS: snarling octave saw-pulse */
            x = saw_bl(p0, d0) * 0.65f + pulse_bl(p0, d0, 0.22f + 0.14f * T.chorus) * 0.45f + saw_bl(p1, d1) * 0.42f;
            break;
        case 2:                                  /* SLAP: the index snaps shut */
            x = tsin(p0 + fmi * (0.3f + 3.6f * pk * pk) * tsin(p1 + 0.25f * tsin(p1))) * 1.1f;
            break;
        case 5:                                  /* ITALO: snappy octave pluck bass-lead */
            x = pulse_bl(p0, d0, pw) * 0.55f + saw_bl(p1, d1) * 0.45f + saw_bl(p2, d2) * (0.35f + 0.35f * pk);
            break;
        case 6:
            x = pulse_bl(p0, d0, 0.5f) * 0.6f + pulse_bl(p1, d1, 0.25f) * 0.4f;
            break;
        case 7: {                                /* ORCH HIT: Fairlight/D-50 stacked 5th/FM-bell/noise rave stab */
            f32 hbell = sat((0.20f - d0) * 12.0f);
            f32 bell = hbell * tsin(p0 * 2.0f + fmi * (0.6f + 2.2f * pk) * tsin(p1 * 2.0f)) * (0.45f * pk + 0.12f);
            f32 stab = (saw_bl(p0, d0) + saw_bl(p1, d1) + saw_bl(p2, d2)) * 0.42f;
            f32 nz = noise_s(&v->u[0]) * (0.45f * pk * pk);
            x = stab + bell + nz;
            break;
        }
        case 8: {                                /* MENTASM: thick detuned dual-saw rave/techno hoover screech */
            f32 q0 = p0 + pw, q1 = p1 + (1.0f - pw);
            if (q0 >= 1.0f) q0 -= 1.0f;
            if (q1 >= 1.0f) q1 -= 1.0f;
            x = (saw_bl(p0, d0) + saw_bl(q0, d0) + saw_bl(p1, d1) + saw_bl(q1, d1) + 0.75f * saw_bl(p2, d2)) * 0.46f;
            break;
        }
        }
        x = softclip(x * drive) * comp;
        SVF_TICK(fl, &v->s[0], x, lo, bp);
        (void)bp;
        out[i] = lo * amp;
        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        if (algo == 2) {
            p1 += d0; if (p1 >= 1.0f) p1 -= 1.0f;
        } else {
            p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
            p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
        }
    }
    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2;
    v->s[2] = pk * (1.0f - onepole_k(algo == 2 ? 0.07f : (algo == 1 ? 0.11f : (algo == 5 ? 0.10f : (algo == 7 ? 0.18f : 0.16f))), b->sr / (f32)n));
}

/* ---- stereo chorus post (2 KB .bss) ----------------------------------------------------- */
#define TURBO_CH_N 256u
static f32 turbo_ch_buf[2][TURBO_CH_N];
static uint32_t turbo_ch_w;
static f32 turbo_ch_ph, turbo_dl_p = 88.0f, turbo_dr_p = 88.0f, turbo_sub_l, turbo_sub_r;

static void turbo_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 wet = 0.14f + 0.46f * T.chorus;
    f32 xk = onepole_k(1.0f / (H1_TAU * 140.0f), b->sr);
    f32 dt = (f32)n * b->isr;
    f32 dl_tgt, dr_tgt, dl, dr, ddl, ddr, inv_n = 1.0f / (f32)n;
    int i;
    turbo_ch_ph = fractf(turbo_ch_ph + (0.52f + 0.55f * T.chorus) * dt);
    dl_tgt = 88.0f + (22.0f + 50.0f * T.chorus) * tsin(turbo_ch_ph);
    dr_tgt = 88.0f + (22.0f + 50.0f * T.chorus) * tsin(turbo_ch_ph + 0.33f);
    dl = turbo_dl_p;
    dr = turbo_dr_p;
    ddl = (dl_tgt - dl) * inv_n;
    ddr = (dr_tgt - dr) * inv_n;
    for (i = 0; i < n; i++) {
        f32 xl = l[i], xr = r[i], sub, hl, hr, rd_l, rd_r, fl, fr;
        uint32_t wl = turbo_ch_w & (TURBO_CH_N - 1u);
        uint32_t i0, i1;
        turbo_sub_l += (xl - turbo_sub_l) * xk;
        turbo_sub_r += (xr - turbo_sub_r) * xk;
        sub = 0.5f * (turbo_sub_l + turbo_sub_r);
        hl = xl - turbo_sub_l;
        hr = xr - turbo_sub_r;

        turbo_ch_buf[0][wl] = hl;
        turbo_ch_buf[1][wl] = hr;

        rd_l = (f32)wl - dl;
        if (rd_l < 0.0f) rd_l += (f32)TURBO_CH_N;
        i0 = (uint32_t)rd_l & (TURBO_CH_N - 1u);
        i1 = (i0 + 1u) & (TURBO_CH_N - 1u);
        fl = rd_l - (f32)(uint32_t)rd_l;
        f32 cl = lerpf(turbo_ch_buf[0][i0], turbo_ch_buf[0][i1], fl);

        rd_r = (f32)wl - dr;
        if (rd_r < 0.0f) rd_r += (f32)TURBO_CH_N;
        i0 = (uint32_t)rd_r & (TURBO_CH_N - 1u);
        i1 = (i0 + 1u) & (TURBO_CH_N - 1u);
        fr = rd_r - (f32)(uint32_t)rd_r;
        f32 cr = lerpf(turbo_ch_buf[1][i0], turbo_ch_buf[1][i1], fr);

        l[i] = sub + hl * (1.0f - 0.25f * wet) + cr * wet;
        r[i] = sub + hr * (1.0f - 0.25f * wet) + cl * wet;
        turbo_ch_w++;
        dl += ddl;
        dr += ddr;
    }
    turbo_dl_p = dl_tgt;
    turbo_dr_p = dr_tgt;
    if (absf(turbo_sub_l) < 1.0e-12f) turbo_sub_l = 0.0f;
    if (absf(turbo_sub_r) < 1.0e-12f) turbo_sub_r = 0.0f;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define HZ 108.0f
#define DEP 132.0f
#define NPYLON 10

static struct { f32 z; int8_t side; f32 flash; } pylons[NPYLON];
static f32 dist_p, curve, curvev, steer, steerv, bounce, bouncev, squash, squashv;
static f32 ear_back, ear_backv, flash_p, tear_y = 74.0f, stride_ph, prev_beat;
static uint32_t seen_notes, frame_cnt, beat_idx;

static f32 hsh(uint32_t n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return (f32)(n & 0xFFFFu) * (1.0f / 65536.0f);
}

static f32 qbez(f32 a, f32 b, f32 c, f32 t)
{
    f32 it = 1.0f - t;
    return it * it * a + 2.0f * it * t * b + t * t * c;
}

static f32 road_cx(f32 y)
{
    f32 u = (240.0f - y) * (1.0f / (240.0f - HZ));
    return 120.0f + curve * 82.0f * u * u;
}

static f32 road_hw(f32 y)
{
    return 5.0f + (y - HZ) * 0.88f;
}

static void quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, f32 a)
{
    f32 q[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    g_fill(q, 4, a);
}

/* Solid anti-aliased tapered capsule (exact tangent quad + discs; erases cleanly with a=0 in G_PAINT) */
static APART void fill_capsule(f32 x0, f32 y0, f32 r0, f32 x1, f32 y1, f32 r1, f32 a)
{
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 l2 = dx * dx + dy * dy;
    g_disc(x0, y0, r0, a);
    g_disc(x1, y1, r1, a);
    if (l2 > 1e-3f) {
        f32 inv = rsqrtf(l2);
        f32 len = l2 * inv;
        f32 ux = dx * inv, uy = dy * inv;
        f32 px = -uy, py = ux;
        f32 sa = (r0 - r1) * inv;
        if (absf(sa) < 0.99f && len > absf(r0 - r1) + 0.01f) {
            f32 ca = sqrtfx(1.0f - sa * sa);
            f32 lx = ux * sa + px * ca, ly = uy * sa + py * ca;
            f32 rx = ux * sa - px * ca, ry = uy * sa - py * ca;
            f32 q[8] = {
                x0 + lx * r0, y0 + ly * r0,
                x1 + lx * r1, y1 + ly * r1,
                x1 + rx * r1, y1 + ry * r1,
                x0 + rx * r0, y0 + ry * r0
            };
            g_fill(q, 4, a);
        }
    }
}

/* Draws one rear-view sturdy Akita/Shepherd ear: broad base, outward tilt, rounded dome tip */
static APART void draw_akita_ear(f32 hx, f32 hy, f32 s, f32 sx, f32 sy, f32 lean, f32 head_tilt,
                                 f32 ear_sweep, f32 flash, f32 warp_env)
{
    f32 bx_in  = hx + s * 6.5f * sx,  by_in  = hy - 14.2f * sy;
    f32 bx_out = hx + s * 20.6f * sx, by_out = hy - 1.5f * sy;
    f32 tip_x = hx + s * (21.2f + 10.5f * ear_sweep) * sx + lean * 0.22f;
    f32 tip_y = hy - (31.5f - 9.5f * ear_sweep) * sy + s * head_tilt * 9.0f;
    f32 tip_r = 3.6f * sx;
    f32 out_cx = lerpf(bx_out, tip_x, 0.48f) + s * 5.2f * sx;
    f32 out_cy = lerpf(by_out, tip_y, 0.48f) - 1.2f * sy;
    f32 in_cx  = lerpf(bx_in,  tip_x, 0.52f) - s * 1.2f * sx;
    f32 in_cy  = lerpf(by_in,  tip_y, 0.52f) - 1.5f * sy;

    f32 rim_pts[30];
    int k;

    g_mode(G_PAINT);
    for (k = 0; k < 6; k++) {
        f32 u = (f32)k / 5.0f;
        f32 ix = qbez(bx_in, in_cx, tip_x - s * tip_r * 0.90f, u);
        f32 iy = qbez(by_in, in_cy, tip_y + 0.1f * tip_r, u);
        f32 ox = qbez(bx_out, out_cx, tip_x + s * tip_r * 0.90f, u);
        f32 oy = qbez(by_out, out_cy, tip_y + 0.6f * tip_r, u);
        if (k > 0) {
            f32 u0 = (f32)(k - 1) / 5.0f;
            f32 ix0 = qbez(bx_in, in_cx, tip_x - s * tip_r * 0.90f, u0);
            f32 iy0 = qbez(by_in, in_cy, tip_y + 0.1f * tip_r, u0);
            f32 ox0 = qbez(bx_out, out_cx, tip_x + s * tip_r * 0.90f, u0);
            f32 oy0 = qbez(by_out, out_cy, tip_y + 0.6f * tip_r, u0);
            quad(ix0, iy0, ox0, oy0, ox, oy, ix, iy, 0.0f);
        }
        rim_pts[k * 2 + 0] = ix;
        rim_pts[k * 2 + 1] = iy;
        rim_pts[(14 - k) * 2 + 0] = ox;
        rim_pts[(14 - k) * 2 + 1] = oy;
    }
    g_disc(tip_x, tip_y + 0.9f * tip_r, tip_r * 1.05f, 0.0f);
    rim_pts[6 * 2 + 0] = tip_x - s * tip_r * 0.50f;
    rim_pts[6 * 2 + 1] = tip_y - tip_r * 0.55f;
    rim_pts[7 * 2 + 0] = tip_x + s * tip_r * 0.05f;
    rim_pts[7 * 2 + 1] = tip_y - tip_r * 0.85f;
    rim_pts[8 * 2 + 0] = tip_x + s * tip_r * 0.58f;
    rim_pts[8 * 2 + 1] = tip_y - tip_r * 0.45f;

    g_mode(G_MAX);
    g_poly(rim_pts, 15, 0, 1.9f, 0.94f);
    g_line(lerpf(bx_in, bx_out, 0.42f), lerpf(by_in, by_out, 0.42f),
           lerpf(bx_out, tip_x, 0.45f) - s * 2.2f * sx, lerpf(by_out, tip_y, 0.45f), 1.3f, 0.28f);
    {
        f32 cx0 = qbez(bx_out, out_cx, tip_x + s * tip_r * 0.90f, 0.30f);
        f32 cy0 = qbez(by_out, out_cy, tip_y + 0.6f * tip_r, 0.30f);
        g_line(cx0 - s * 4.0f * sx, cy0 - 0.5f * sy, cx0 + s * 1.0f * sx, cy0 - 1.3f * sy,
               1.65f, 0.68f + 0.30f * flash);
    }
    if (flash > 0.15f || warp_env > 0.2f)
        g_disc(tip_x, tip_y, 1.5f + warp_env, maxf(flash * 0.82f, warp_env));
}

/* Draws one natural athletic rear-view hind leg (seamless silhouette into rounded U-paw + controlled nitro sparks) */
static APART void draw_hind_leg(f32 cx, f32 by, f32 gy, f32 s, f32 sx, f32 sy,
                                f32 lift, f32 hip_drop, f32 burst, f32 glare, f32 t, f32 flash, f32 warp_env)
{
    f32 hip_x = cx + s * 14.2f * sx;
    f32 hip_y = by - 9.0f * sy + hip_drop;
    f32 hk_x  = cx + s * (13.6f + 0.18f * lift) * sx;
    f32 hk_y  = lerpf(hip_y, gy - lift, 0.52f) - 0.26f * lift;
    f32 px    = cx + s * (12.8f + 0.10f * lift) * sx;
    f32 py    = gy - 2.0f - lift;
    f32 r_hip = 8.8f * sx;
    f32 r_hk  = 4.5f * sx;
    f32 r_ank = 3.3f * sx;
    f32 paw_rx = 4.6f * sx;
    f32 paw_ry = 2.7f * sy;

    g_mode(G_PAINT);
    fill_capsule(hip_x, hip_y, r_hip, hk_x, hk_y, r_hk, 0.0f);
    fill_capsule(hk_x, hk_y, r_hk, px, py - 1.5f * sy, r_ank, 0.0f);
    g_ellipse(px, py - 0.4f * sy, paw_rx, paw_ry, 0.0f, 0.0f);

    g_mode(G_MAX);
    {
        f32 outer_leg[14] = {
            hip_x + s * r_hip * 0.96f, hip_y - 2.0f * sy,
            lerpf(hip_x, hk_x, 0.45f) + s * 6.8f * sx, lerpf(hip_y, hk_y, 0.45f),
            hk_x + s * (r_hk + 0.4f), hk_y,
            lerpf(hk_x, px, 0.52f) + s * 3.8f * sx, lerpf(hk_y, py - 1.5f * sy, 0.52f),
            px + s * paw_rx * 0.92f, py - 1.2f * sy,
            px + s * paw_rx * 0.85f, py + 1.5f * sy,
            px + s * paw_rx * 0.28f, py + 2.2f * sy
        };
        f32 inner_leg[14] = {
            hip_x - s * 5.2f * sx, hip_y + 6.5f * sy,
            hk_x - s * (r_hk * 0.85f), hk_y + 0.5f * sy,
            lerpf(hk_x, px, 0.55f) - s * 3.3f * sx, lerpf(hk_y, py - 1.5f * sy, 0.55f),
            px - s * paw_rx * 0.88f, py - 1.2f * sy,
            px - s * paw_rx * 0.82f, py + 1.5f * sy,
            px - s * paw_rx * 0.25f, py + 2.2f * sy,
            px + s * paw_rx * 0.30f, py + 2.2f * sy
        };
        g_poly(outer_leg, 7, 0, 1.8f, 0.94f);
        g_poly(inner_leg, 7, 0, 1.6f, 0.88f);

        g_beam(hip_x + s * 2.5f * sx, hip_y + 2.0f * sy, hk_x + s * 3.5f * sx, hk_y - 3.5f * sy,
               1.2f, 0.5f, 0.24f, 0.08f, 0.25f);
        g_line(px - s * 1.5f * sx, py + 0.6f * sy, px - s * 1.5f * sx, py + 2.1f * sy, 1.1f, 0.72f);
        g_line(px + s * 1.5f * sx, py + 0.6f * sy, px + s * 1.5f * sx, py + 2.1f * sy, 1.1f, 0.72f);
    }

    if (lift > 3.5f) {
        f32 pad_a = sat((lift - 3.0f) * 0.14f) * (0.68f + 0.25f * flash);
        g_disc(px - s * 1.6f * sx, py - 0.1f * sy, 0.95f * sx, pad_a);
        g_disc(px,                 py + 0.3f * sy, 1.10f * sx, pad_a);
        g_disc(px + s * 1.6f * sx, py - 0.1f * sy, 0.95f * sx, pad_a);
    }

    if (burst > 0.05f && (lift < 6.5f || warp_env > 0.1f)) {
        f32 push_mul = maxf(sat(1.15f - lift * 0.16f), warp_env);
        f32 b = burst * push_mul;
        f32 jet_len = (16.0f + 28.0f * b + 36.0f * warp_env + 2.0f * sin_turns(t * 4.5f + s * 0.25f));
        f32 ex = clampf(px + s * jet_len * 0.78f, 2.0f, 238.0f);
        f32 ey = minf(239.0f, py + jet_len * 0.32f);
        int sp;
        g_mode(G_ADD);
        g_glow(px + s * 2.0f, py + 1.5f, 15.0f + 12.0f * b + 16.0f * warp_env, sat(0.34f * b + 0.08f * glare));
        g_beam(px, py + 1.0f, ex, ey, (4.8f + 4.5f * warp_env) * sx, 0.7f, sat(0.88f * b), 0.0f, 0.45f);
        g_beam(px, py + 1.0f, lerpf(px, ex, 0.76f), lerpf(py + 1.0f, ey, 0.76f),
               (2.1f + 2.2f * warp_env) * sx, 0.5f, sat(0.96f * b), sat(0.16f * b), 0.12f);
        if (warp_env > 0.25f) {
            int d;
            for (d = 1; d <= 3; d++) {
                f32 u = (f32)d * 0.26f;
                f32 dxp = lerpf(px, ex, u), dyp = lerpf(py + 1.0f, ey, u);
                g_disc(dxp, dyp, (3.8f - (f32)d * 0.65f) * warp_env, 0.92f * warp_env);
            }
        }
        for (sp = 0; sp < 4; sp++) {
            f32 u = fractf(t * 2.1f + (f32)sp * 0.25f + (s > 0.0f ? 0.5f : 0.0f));
            f32 sxp = lerpf(px, ex + s * 10.0f, u);
            f32 syp = lerpf(py + 1.5f, minf(239.0f, ey + 4.0f), u) + ((f32)sp - 1.5f) * 1.1f * u;
            g_disc(sxp, syp, 1.05f * (1.0f - u), sat(b) * (1.0f - u));
        }
        g_mode(G_MAX);
    }
}

/* Rear-view fluffy brindle Akita/Shepherd cyber-dog (smoothed motion & beat-synced tail wag) */
static APART void draw_giant_dog(const Vis *vis, f32 lev, f32 drive, f32 glare, f32 warp_env)
{
    f32 cx = 120.0f + steer * 36.0f;
    f32 lean = clampf(steerv * 0.48f + curve * 8.5f, -10.5f, 10.5f);
    f32 sq = clampf(squash + 0.12f * warp_env, -0.14f, 0.22f);
    f32 sx = (1.0f + sq * 0.20f) * 0.92f;
    f32 sy = (1.0f - sq * 0.26f) * 0.92f;
    f32 gallop_bob = sin_turns(stride_ph * 2.0f) * (1.45f + 1.25f * drive);
    f32 gy = 227.0f;
    f32 by = gy - 20.5f * sy + bounce * 0.16f - gallop_bob;
    f32 ear_sweep = clampf(ear_back + drive * 0.25f + 0.22f * warp_env, 0.0f, 0.78f);

    f32 ph_l = sin_turns(stride_ph);
    f32 ph_r = sin_turns(stride_ph + 0.38f);
    f32 h_lift_l = maxf(0.0f, ph_l) * (7.5f + 4.5f * drive);
    f32 h_lift_r = maxf(0.0f, ph_r) * (7.5f + 4.5f * drive);
    f32 hip_drop_l = -ph_l * 1.3f;
    f32 hip_drop_r = -ph_r * 1.3f;

    f32 hx = cx + lean * 0.64f;
    f32 hy = by - 58.0f * sy;
    f32 head_tilt = lean * 0.010f;
    f32 burst = sat(drive * 0.92f + flash_p * 0.85f - 0.04f) + 1.10f * warp_env;
    int i, k;

    /* 1. Ground Shadow & Neon Underbody Road Glow */
    g_mode(G_ADD);
    g_glow(cx, gy + 1.5f, 44.0f * sx + 28.0f * warp_env, 0.20f + 0.22f * flash_p + 0.14f * drive + 0.40f * warp_env);
    g_mode(G_PAINT);
    g_ellipse(cx, gy + 2.0f, 29.0f * sx, 4.8f, 0.0f, 0.0f);

    /* 2. Broad, Sturdy Rounded-Tip Akita/Shepherd Upright Ears */
    for (i = -1; i <= 1; i += 2)
        draw_akita_ear(hx, hy, (f32)i, sx, sy, lean, head_tilt, ear_sweep, flash_p, warp_env);

    /* 3. Broad Plush Canine Body + Rounded Fluffy Cheeks/Neck Ruff + Muscular Haunches */
    {
        f32 torso_l[26], torso_r[26];
        const int NT = 12;
        for (k = 0; k <= NT; k++) {
            f32 u = (f32)k / (f32)NT;
            f32 y_pt = lerpf(hy + 9.0f * sy, by - 4.0f * sy, u);
            f32 w_sh = 25.5f * exp2fx(-(u - 0.27f) * (u - 0.27f) * 11.0f);
            f32 w_hp = 23.8f * exp2fx(-(u - 0.86f) * (u - 0.86f) * 12.0f);
            f32 w_base = lerpf(18.5f, 20.5f, u);
            f32 hw = maxf(w_base, maxf(w_sh, w_hp)) * sx;
            f32 xc = lerpf(hx, cx, smooth01(u * 1.12f));
            torso_l[k * 2 + 0] = xc - hw; torso_l[k * 2 + 1] = y_pt;
            torso_r[k * 2 + 0] = xc + hw; torso_r[k * 2 + 1] = y_pt;
        }

        g_mode(G_PAINT);
        for (k = 0; k < NT; k++) {
            quad(torso_l[k * 2 + 0], torso_l[k * 2 + 1],
                 torso_r[k * 2 + 0], torso_r[k * 2 + 1],
                 torso_r[(k + 1) * 2 + 0], torso_r[(k + 1) * 2 + 1],
                 torso_l[(k + 1) * 2 + 0], torso_l[(k + 1) * 2 + 1], 0.0f);
        }
        g_ellipse(hx, hy - 1.0f * sy, 21.5f * sx, 17.5f * sy, 0.0f, 0.0f);
        g_ellipse(hx, hy + 4.5f * sy, 22.8f * sx, 12.0f * sy, 0.0f, 0.0f);
        g_ellipse(cx + lean * 0.40f, by - 36.0f * sy, 25.2f * sx, 14.5f * sy, 0.0f, 0.0f);
        g_ellipse(cx, by - 11.5f * sy, 23.5f * sx, 12.5f * sy, 0.0f, 0.0f);

        g_mode(G_MAX);
        {
            f32 crown[18];
            for (k = 0; k < 9; k++) {
                f32 an = lerpf(0.61f, 0.89f, (f32)k / 8.0f);
                crown[k * 2 + 0] = hx + cos_turns(an) * 20.6f * sx;
                crown[k * 2 + 1] = hy - 1.2f * sy + sin_turns(an) * 16.5f * sy;
            }
            g_poly(crown, 9, 0, 1.9f, 0.94f);
        }
        for (i = -1; i <= 1; i += 2) {
            f32 s = (f32)i;
            f32 cheek_p[14];
            f32 p0x = hx + s * 20.2f * sx, p0y = hy - 2.0f * sy;
            f32 pcx = hx + s * 24.8f * sx, pcy = hy + 5.0f * sy;
            f32 p1x = (i < 0) ? torso_l[0] : torso_r[0];
            f32 p1y = (i < 0) ? torso_l[1] : torso_r[1];
            for (k = 0; k < 7; k++) {
                f32 u = (f32)k / 6.0f;
                cheek_p[k * 2 + 0] = qbez(p0x, pcx, p1x, u);
                cheek_p[k * 2 + 1] = qbez(p0y, pcy, p1y, u);
            }
            g_poly(cheek_p, 7, 0, 1.85f, 0.92f);
            g_beam(hx + s * 19.5f * sx, hy + 5.0f * sy, hx + s * 25.4f * sx, hy + 8.5f * sy, 1.5f, 0.4f, 0.56f, 0.06f, 0.25f);
            g_beam(cx + s * 18.0f * sx + lean * 0.45f, by - 44.0f * sy,
                   cx + s * 26.5f * sx + lean * 0.38f, by - 36.5f * sy,
                   2.2f * sx, 0.6f, 0.62f, 0.10f, 0.28f);
        }
        g_poly(torso_l, NT + 1, 0, 1.85f, 0.94f);
        g_poly(torso_r, NT + 1, 0, 1.85f, 0.94f);

        {
            f32 arch[10] = {
                cx - 9.2f * sx, by - 0.5f * sy,
                cx - 4.5f * sx, by - 3.2f * sy,
                cx,             by - 4.0f * sy,
                cx + 4.5f * sx, by - 3.2f * sy,
                cx + 9.2f * sx, by - 0.5f * sy
            };
            g_poly(arch, 5, 0, 1.55f, 0.76f);
        }

        for (i = -1; i <= 1; i += 2) {
            f32 s = (f32)i;
            g_beam(cx + s * 11.5f * sx + lean * 0.50f, by - 44.5f * sy,
                   cx + s * 19.5f * sx + lean * 0.42f, by - 39.5f * sy, 1.4f, 0.5f, 0.34f, 0.08f, 0.30f);
            g_beam(cx + s * 14.0f * sx + lean * 0.44f, by - 40.0f * sy,
                   cx + s * 22.5f * sx + lean * 0.36f, by - 34.5f * sy, 1.4f, 0.5f, 0.30f, 0.06f, 0.30f);
            g_beam(cx + s * 14.5f * sx + lean * 0.14f, by - 24.0f * sy,
                   cx + s * 20.0f * sx + lean * 0.08f, by - 20.5f * sy, 1.2f, 0.4f, 0.22f, 0.04f, 0.30f);
            g_beam(cx + s * 14.0f * sx, by - 18.0f * sy,
                   cx + s * 20.5f * sx, by - 14.5f * sy, 1.2f, 0.4f, 0.24f, 0.04f, 0.30f);
        }
    }

    /* 4. Fitted Upper-Back Tactical Cyber-Harness / Pack + Dorsal EQ */
    {
        f32 px_top = cx + lean * 0.48f;
        f32 px_bot = cx + lean * 0.22f;
        f32 py_top = by - 45.5f * sy;
        f32 py_mid = by - 34.5f * sy;
        f32 py_bot = by - 24.5f * sy;
        f32 eq_lvl = sat(lev * 2.2f + flash_p * 0.78f + drive * 0.25f + warp_env * 0.90f);

        {
            f32 col_y = hy + 12.0f * sy;
            f32 col_x = cx + lean * 0.58f;
            f32 col_pts[10] = {
                col_x - 16.0f * sx, col_y - 2.0f * sy,
                col_x - 8.0f * sx,  col_y + 1.0f * sy,
                col_x,              col_y + 2.0f * sy,
                col_x + 8.0f * sx,  col_y + 1.0f * sy,
                col_x + 16.0f * sx, col_y - 2.0f * sy
            };
            g_mode(G_ADD);
            g_glow(col_x, col_y + 1.0f * sy, 17.0f * sx + 16.0f * warp_env, 0.22f + 0.28f * flash_p + 0.16f * lev + 0.42f * warp_env);
            g_mode(G_MAX);
            g_poly(col_pts, 5, 0, 2.3f * sy, 0.90f);
            g_disc(col_x, col_y + 2.2f * sy, 2.1f * sx, 0.98f);
        }

        for (i = -1; i <= 1; i += 2) {
            f32 s = (f32)i;
            f32 sh_strap[6] = {
                px_top + s * 10.5f * sx, py_top + 1.0f * sy,
                px_top + s * 18.5f * sx, py_top + 3.0f * sy,
                lerpf(px_top, px_bot, 0.45f) + s * 22.8f * sx, py_mid + 2.0f * sy
            };
            f32 girth_strap[6] = {
                lerpf(px_top, px_bot, 0.65f) + s * 12.5f * sx, py_mid + 5.0f * sy,
                px_bot + s * 18.5f * sx, py_bot + 2.0f * sy,
                px_bot + s * 19.5f * sx, py_bot + 6.5f * sy
            };
            g_poly(sh_strap, 3, 0, 2.1f * sx, 0.72f + 0.22f * flash_p);
            g_poly(girth_strap, 3, 0, 1.7f * sx, 0.56f + 0.24f * flash_p);
            g_disc(lerpf(px_top, px_bot, 0.45f) + s * 14.5f * sx, py_mid, 1.5f * sx, 0.78f + 0.22f * flash_p);
        }

        {
            f32 pack_pts[12] = {
                px_top - 10.5f * sx, py_top,
                px_top + 10.5f * sx, py_top,
                lerpf(px_top, px_bot, 0.45f) + 14.0f * sx, py_mid,
                px_bot + 9.5f * sx, py_bot,
                px_bot - 9.5f * sx, py_bot,
                lerpf(px_top, px_bot, 0.45f) - 14.0f * sx, py_mid
            };
            g_mode(G_PAINT);
            g_fill(pack_pts, 6, 0.08f);
            g_mode(G_MAX);
            g_poly(pack_pts, 6, 1, 1.6f, 0.82f + 0.16f * flash_p);
            g_line(px_top - 5.5f * sx, py_top + 3.0f * sy, px_top + 5.5f * sx, py_top + 3.0f * sy, 1.4f, 0.66f);
        }

        for (i = 0; i < 3; i++) {
            f32 u = (f32)i / 2.0f;
            f32 sy_bar = lerpf(py_bot - 3.5f * sy, py_top + 6.8f * sy, u);
            f32 sx_bar = lerpf(px_bot, px_top, u);
            f32 seg_on = sat((eq_lvl - (f32)i * 0.24f) * 3.0f);
            f32 a = 0.26f + 0.74f * seg_on;
            f32 hw = (6.2f - 0.6f * u + 2.4f * warp_env) * sx;
            g_line(sx_bar - hw, sy_bar - 1.5f * sy, sx_bar, sy_bar + 1.3f * sy, 1.7f + 0.8f * warp_env, a);
            g_line(sx_bar, sy_bar + 1.3f * sy, sx_bar + hw, sy_bar - 1.5f * sy, 1.7f + 0.8f * warp_env, a);
            if (seg_on > 0.45f) {
                g_mode(G_ADD);
                g_glow(sx_bar, sy_bar, 9.0f + 9.0f * warp_env, 0.18f * seg_on + 0.32f * warp_env);
                if (warp_env > 0.25f) {
                    g_beam(sx_bar, sy_bar, sx_bar + lean * 0.6f, sy_bar + 16.0f * warp_env,
                           3.8f, 0.8f, 0.62f * warp_env, 0.0f, 0.7f);
                }
                g_mode(G_MAX);
            }
        }
    }

    /* 5. Athletic Running Hind Legs + Paws + Controlled Nitro Sparks */
    draw_hind_leg(cx, by, gy, -1.0f, sx, sy, h_lift_l, hip_drop_l, burst, glare, vis->t, flash_p, warp_env);
    draw_hind_leg(cx, by, gy,  1.0f, sx, sy, h_lift_r, hip_drop_r, burst, glare, vis->t, flash_p, warp_env);

    /* 6. BIG FLUFFY J/S-CURVED AKITA PLUME TAIL — SMOOTH BEAT-SYNCED LEFT <-> RIGHT SWEEP */
    {
        const int NT = 18;
        f32 wag_ph = 0.5f * ((f32)(beat_idx & 1u) + vis->beat);
        f32 tx[19], ty[19], tr[19], nx[19], ny[19];
        f32 top_edge[38], bot_edge[38];
        f32 tail_amp = (38.0f + 4.5f * drive + 2.5f * flash_p) * sx;
        f32 base_x = cx + lean * 0.12f;
        f32 base_y = by - 14.5f * sy;

        for (k = 0; k <= NT; k++) {
            f32 u = (f32)k / (f32)NT;
            f32 sw_raw = cos_turns(wag_ph - 0.09f * u);
            f32 sway = softclip(sw_raw * 1.15f) * 1.01f;
            f32 reach_u = sin_turns(u * 0.28f);
            f32 up_u = u * u * (2.2f - 1.2f * u);
            f32 center_arch = 10.0f * (1.0f - sway * sway) * sin_turns(u * 0.5f);
            f32 curl_tip = (u > 0.70f) ? -sway * (u - 0.70f) * 26.0f * sx : 0.0f;
            f32 lift_h = (25.0f + 2.5f * flash_p + 3.0f * lev) * sy;

            tx[k] = base_x + sway * tail_amp * reach_u + curl_tip;
            ty[k] = base_y - lift_h * up_u - center_arch * sy + 2.5f * sin_turns(u * 0.5f) * (1.0f - u) * sy;
            {
                f32 env_w = sin_turns(u * 0.44f);
                f32 tip_taper = (1.0f - u * u);
                tr[k] = (2.7f + 3.8f * env_w * (1.0f - 0.25f * u)) * (0.24f + 0.76f * tip_taper) * sx;
            }
        }
        for (k = 0; k <= NT; k++) {
            int k0 = k > 0 ? k - 1 : 0;
            int k1 = k < NT ? k + 1 : NT;
            f32 dx = tx[k1] - tx[k0], dy = ty[k1] - ty[k0];
            f32 l2 = dx * dx + dy * dy;
            f32 inv = l2 > 1e-5f ? rsqrtf(l2) : 1.0f;
            nx[k] = -dy * inv;
            ny[k] =  dx * inv;
            top_edge[k * 2 + 0] = tx[k] + nx[k] * tr[k];
            top_edge[k * 2 + 1] = ty[k] + ny[k] * tr[k];
            bot_edge[k * 2 + 0] = tx[k] - nx[k] * tr[k];
            bot_edge[k * 2 + 1] = ty[k] - ny[k] * tr[k];
        }

        g_mode(G_PAINT);
        for (k = 0; k < NT; k++)
            fill_capsule(tx[k], ty[k], tr[k], tx[k + 1], ty[k + 1], tr[k + 1], 0.0f);

        g_mode(G_MAX);
        for (k = 0; k < NT; k++) {
            f32 u = ((f32)k + 0.5f) / (f32)NT;
            f32 fur_a = sat(0.10f + 0.88f * u * u);
            fill_capsule(tx[k], ty[k], tr[k] * 0.72f, tx[k + 1], ty[k + 1], tr[k + 1] * 0.72f, fur_a * 0.58f);
            if (u > 0.36f) {
                f32 tip_a = sat((u - 0.36f) * 1.56f);
                fill_capsule(tx[k], ty[k], tr[k] * 0.52f, tx[k + 1], ty[k + 1], tr[k + 1] * 0.52f, tip_a * 0.90f);
            }
            if (k >= 3 && k < NT - 1 && (k & 1) == 1) {
                f32 fdx = (tx[k + 1] - tx[k - 1]) * 0.72f;
                f32 fdy = (ty[k + 1] - ty[k - 1]) * 0.72f;
                g_beam(bot_edge[k * 2], bot_edge[k * 2 + 1],
                       bot_edge[k * 2] - nx[k] * 2.1f * sx + fdx,
                       bot_edge[k * 2 + 1] - ny[k] * 2.1f * sy + fdy,
                       1.4f, 0.3f, 0.52f + 0.34f * u, 0.03f, 0.35f);
            }
        }

        g_poly(top_edge, NT + 1, 0, 1.45f, 0.88f);
        g_poly(bot_edge, NT + 1, 0, 1.45f, 0.88f);
        g_disc(tx[NT], ty[NT], tr[NT] * 1.05f, 0.96f);

        if (flash_p > 0.10f || lev > 0.20f) {
            g_mode(G_ADD);
            g_glow(tx[NT], ty[NT], 12.0f * sx, 0.20f * flash_p + 0.12f * lev);
            g_mode(G_MAX);
        }
    }
}

/* (hidden) play fast enough for long enough and hyper-warp engages */
static f32 fast, fast_t, cop;
static int cop_done;
static uint32_t cop_seen;

static f32 hyper_warp_update(const Vis *vis)
{
    f32 warp_env = 0.0f;
    if (vis->hand != cop_seen) {
        cop_seen = vis->hand;
        if (fast_t > 3.0f)                       /* (ready again once the playing has stopped) */
            cop_done = 0;
        fast_t = 0.0f;
        fast += 1.0f;
        if (fast > 14.0f && !cop_done && EGGS_ON) {         /* a dozen notes a second, kept up for a couple of seconds */
            cop_done = 1;
            cop = 1.0f;
            eng_cue(CUE_TURBO);
        }
    }
    fast_t += vis->dt;
    fast -= fast * minf(1.0f, vis->dt * 0.8f);
    if (cop > 0.0f) {
        f32 wu = 1.0f - cop;
        cop = maxf(0.0f, cop - vis->dt * 0.3f);
        if (wu < 0.16f) warp_env = smooth01(wu / 0.16f);
        else if (wu <= 0.78f) warp_env = 1.0f;
        else warp_env = 1.0f - smooth01((wu - 0.78f) / 0.22f);
    }
    return warp_env;
}

static SMALL void turbo_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 chorus = vis->k[0], tape = vis->k[1], glare = vis->k[2], drive = vis->k[3];
    f32 mt = smooth01(vis->algo_t), sa = absf(2.0f * mt - 1.0f);
    f32 lev = sat(vis->level * 2.4f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 want, par, sunx, suny, R, warp_env, speed;
    int i, k, algo = mt < 0.5f ? vis->algo_prev : vis->algo, night = algo == 7 || algo == 6, lanes;

    if (vis->fresh) {
        seen_notes = vis->notes;
        for (i = 0; i < NPYLON; i++) {
            pylons[i].z = 1.0f + (f32)i * 1.15f;
            pylons[i].side = (i & 1) ? 1 : -1;
            pylons[i].flash = 0.0f;
        }
        dist_p = curve = curvev = steer = steerv = bounce = bouncev = squash = squashv = 0.0f;
        ear_back = ear_backv = flash_p = stride_ph = 0.0f;
        prev_beat = vis->beat;
        tear_y = 74.0f;
        fast = cop = 0.0f;
        cop_done = 0;
        cop_seen = vis->hand;
        frame_cnt = 0;
        beat_idx = 0;
    }
    frame_cnt++;

    warp_env = hyper_warp_update(vis);
    speed = (2.8f + 6.8f * drive * (0.45f + 0.55f * drive) + 18.0f * warp_env) * (0.85f + 0.35f * lev);
    want = clampf((vis->last_pitch - 60.0f) * (1.0f / 14.0f), -1.0f, 1.0f);

    if (vis->notes != seen_notes) {
        int best = -1;
        seen_notes = vis->notes;
        flash_p = 1.0f;
        bouncev -= 14.0f;
        squashv += 1.05f;
        ear_backv += 1.4f;
        for (i = 0; i < NPYLON; i++) {
            if (pylons[i].z > 2.6f && (best < 0 || pylons[i].z > pylons[best].z) && (pylons[i].side > 0) == (want >= 0.0f))
                best = i;
        }
        if (best >= 0)
            pylons[best].flash = 1.0f;
    }
    if (vis->beat < prev_beat) {
        beat_idx++;
        squashv += 0.28f;
        bouncev -= 3.5f;
    }
    prev_beat = vis->beat;

    spring(&curve, &curvev, want * 0.85f + 0.14f * chorus * sin_turns(t * (1.0f / 2.4f)), 2.4f, dt);
    spring(&steer, &steerv, want * 0.85f, 4.6f, dt);
    spring_z(&bounce, &bouncev, 0.0f, 15.0f, 0.56f, dt);
    spring_z(&squash, &squashv, 0.0f, 14.0f, 0.58f, dt);
    spring(&ear_back, &ear_backv, 0.05f + 0.34f * drive + 0.20f * flash_p + 0.22f * warp_env, 5.2f, dt);

    flash_p = maxf(0.0f, flash_p - dt * 2.2f);
    dist_p += speed * dt;
    stride_ph = fractf(stride_ph + dt * (1.65f + 1.95f * drive + 1.35f * warp_env));
    par = -curve * 20.0f;
    sunx = 120.0f + par * 1.4f;
    R = (35.0f + 20.0f * glare + 4.0f * flash_p + 2.8f * beat_p) * (1.0f - 0.35f * warp_env);
    suny = HZ - 22.0f - 7.0f * glare + 10.0f * warp_env;

    if (warp_env > 0.35f) {
        g_origin(1.3f * warp_env * sin_turns(t * 9.0f), 1.0f * warp_env * cos_turns(t * 11.0f));
    }

    /* ---- 1. Sky: Slatted Strobe Sun / ARCADE Grid / NIGHT Moon & Horizon Silhouettes ---- */
    if (night) {
        for (i = 0; i < 24; i++) {
            f32 sx = fractf(hsh((uint32_t)i + 9u) + par * 0.002f) * 240.0f;
            f32 sy = 6.0f + hsh((uint32_t)i + 77u) * (HZ - 36.0f);
            g_disc(sx, sy, 0.9f, (0.3f + 0.5f * (0.5f + 0.5f * sin_turns(t * 0.3f + (f32)i * 0.13f))) * sa);
        }
    }
    if (algo == 6) {
        for (k = 0; k < 8; k++) {
            f32 z = 0.95f + ((f32)(k + 1) - fractf(dist_p * 0.5f)) * 1.1f;
            f32 y = HZ - DEP / z;
            if (y > -2.0f)
                g_line(0.0f, y, 240.0f, y, 1.0f + 0.5f * warp_env, sat(1.5f / z) * (0.65f + 0.30f * warp_env) * sa);
        }
        for (i = -6; i <= 6; i++)
            g_line(120.0f + par + (f32)i * 9.0f, HZ - 2.0f, 120.0f + (f32)i * 62.0f, -4.0f, 1.0f + 0.4f * warp_env, (0.28f + 0.25f * warp_env) * sa);
    } else {
        if (algo == 7) {
            g_mode(G_MAX);
            g_disc(sunx, suny, R, 0.96f * sa);
            g_mode(G_PAINT);
            g_disc(sunx + R * 0.45f, suny - R * 0.2f, R * 0.92f, 0.0f);
            g_mode(G_ADD);
            g_glow(sunx - R * 0.28f, suny, R * (1.35f + 0.55f * glare + 1.2f * warp_env),
                   (0.20f + 0.20f * glare + 0.14f * flash_p + 0.36f * warp_env) * sa);
        } else {
            g_mode(G_ADD);
            g_glow(sunx, suny, R * (1.85f + 0.65f * glare + 1.4f * warp_env),
                   (0.28f + 0.26f * glare + 0.18f * flash_p + 0.40f * warp_env) * sa);
            g_mode(G_MAX);
            g_disc(sunx, suny, R, 0.96f * sa);
            g_mode(G_PAINT);
            for (i = 0; i < 7; i++) {
                f32 u = ((f32)i + fractf(t * (1.0f / 1.2f))) / 7.0f;
                f32 y = suny - R * 0.12f + R * 1.18f * u;
                f32 th = (1.2f + 6.2f * u) * (1.0f - 0.45f * glare);
                g_rect(sunx - R - 2.0f, y, 2.0f * R + 4.0f, th, 0.0f);
            }
        }
        g_mode(G_MAX);
        for (i = 1; i <= 2; i++) {
            f32 rr = R + 6.0f * (f32)i + 2.5f * beat_p;
            g_ring(sunx, suny, rr, 1.3f, sat(0.25f + 0.65f * glare - 0.15f * (f32)i) * sa);
        }
    }
    /* Crisp flanking horizon ridges / skyline silhouettes per algo */
    if (algo != 1 && algo != 6) {
        for (k = 0; k < 2; k++) {
            f32 px = 0.0f, py = 0.0f;
            for (i = 0; i <= 8; i++) {
                f32 u = (f32)i / 8.0f;
                f32 x = (k ? 152.0f : -6.0f) + 94.0f * u + par * 0.6f;
                f32 hh = hsh((uint32_t)(i + k * 16 + algo * 3));
                f32 env = sin_turns(u * 0.5f) * (0.5f + 0.5f * (k ? u : 1.0f - u));
                f32 y;
                if (algo == 2 || algo == 7)
                    y = HZ - 5.0f - (f32)(int)(hh * 4.0f) * 5.0f * (0.4f + env);
                else if (algo == 4)
                    y = HZ - (hh > 0.45f ? 24.0f : 7.0f) * (0.35f + env);
                else
                    y = HZ - (4.0f + 28.0f * hh) * env * (algo == 3 ? 1.4f : 1.0f);
                if (i) {
                    if (algo == 2 || algo == 7 || algo == 4) {
                        g_line(px, py, x, py, 1.1f, 0.72f * sa);
                        g_line(x, py, x, y, 1.1f, 0.72f * sa);
                    } else {
                        g_line(px, py, x, y, 1.2f, 0.76f * sa);
                    }
                    g_line(x, y, x + (x - 120.0f) * 0.05f, HZ, 1.0f, 0.24f * sa);
                }
                px = x;
                py = y;
            }
        }
    }

    /* ---- 2. Clean Horizon Cut & Perspective Ground Grid ---- */
    g_mode(G_PAINT);
    g_rect(-1.0f, HZ, 242.0f, 242.0f - HZ, 0.0f);
    g_mode(G_MAX);
    g_line(0.0f, HZ, 240.0f, HZ, 1.5f, 0.95f);

    for (k = 0; k < 10; k++) {
        f32 z = 0.9f + ((f32)(k + 1) - fractf(dist_p)) * 1.0f;
        f32 y = HZ + DEP / z;
        if (y < 241.0f)
            g_line(0.0f, y, 240.0f, y, 1.0f + 0.6f * warp_env, sat(1.6f / z) * (0.42f + 0.35f * warp_env));
    }
    for (i = -8; i <= 8; i++) {
        f32 vx = road_cx(HZ);
        if (i == 0) continue;
        g_line(vx + (f32)i * 4.0f, HZ + 1.0f, 120.0f + (f32)i * 64.0f - curve * 24.0f, 241.0f,
               1.0f + 0.5f * warp_env, 0.26f + 0.25f * warp_env);
    }

    /* ---- 3. Octagonal Hyper-Tunnel Ribs ---- */
    {
        int nrib = warp_env > 0.1f ? 9 : 6;
        f32 step_z = warp_env > 0.1f ? 1.15f : 1.6f;
        f32 z0_off = warp_env > 0.1f ? 0.72f : 0.85f;
        for (k = 0; k < nrib; k++) {
            f32 z = z0_off + ((f32)(k + 1) - fractf(dist_p * 0.48f)) * step_z;
            f32 s = 1.0f / z;
            f32 hw = (188.0f + 56.0f * warp_env) * s + 18.0f;
            f32 hh = (148.0f + 68.0f * warp_env) * s + 10.0f;
            f32 ch = 0.28f;
            f32 tcx = 120.0f + par * (1.4f - 0.8f * s);
            f32 tcy = HZ - 2.0f;
            f32 a = sat(1.1f / z) * (0.50f + 0.30f * glare + 0.20f * flash_p + 0.28f * warp_env);
            f32 oct[16] = {
                tcx - hw * (1.0f - ch), tcy - hh,
                tcx + hw * (1.0f - ch), tcy - hh,
                tcx + hw,               tcy - hh * (1.0f - ch),
                tcx + hw,               tcy + hh * (1.0f - ch),
                tcx + hw * (1.0f - ch), tcy + hh,
                tcx - hw * (1.0f - ch), tcy + hh,
                tcx - hw,               tcy + hh * (1.0f - ch),
                tcx - hw,               tcy - hh * (1.0f - ch)
            };
            if (z > 0.62f && a > 0.05f)
                g_poly(oct, 8, 1, 1.4f + 0.7f * s + 0.6f * warp_env, sat(a));
        }
    }

    /* ---- 4. Perspective Highway Cutout + CHORUS Multi-Lane Strips ---- */
    for (i = (int)HZ + 1; i < 240; i++) {
        f32 rcx = road_cx((f32)i), rhw = road_hw((f32)i);
        int x0 = imax(0, ifloor(rcx - rhw)), x1 = imin(FB_W, ifloor(rcx + rhw) + 1);
        if (x1 > x0) {
            uint8_t *p = &g_fb[i * FB_W + x0];
            int n = x1 - x0;
            while (n--) *p++ = 0;
        }
    }
    {
        f32 xl[32], xr[32];
        for (i = 0; i < 16; i++) {
            f32 u = (f32)i / 15.0f, y = HZ + 1.0f + (239.0f - HZ) * u * u;
            xl[2 * i] = road_cx(y) - road_hw(y); xl[2 * i + 1] = y;
            xr[2 * i] = road_cx(y) + road_hw(y); xr[2 * i + 1] = y;
        }
        g_poly(xl, 16, 0, 2.0f + 1.4f * warp_env, 1.0f);
        g_poly(xr, 16, 0, 2.0f + 1.4f * warp_env, 1.0f);
    }

    lanes = 1 + (int)(chorus * 2.99f);
    for (k = 0; k < 8; k++) {
        f32 z0 = 0.88f + ((f32)k - fractf(dist_p * 0.5f)) * 2.0f + 2.0f;
        f32 z1 = z0 - (0.8f + 0.9f * warp_env), y0, y1;
        int ln;
        if (z1 < 0.90f) z1 = 0.90f;
        if (z0 <= z1) continue;
        y0 = HZ + DEP / z0; y1 = HZ + DEP / z1;
        for (ln = 0; ln < lanes + 2; ln++) {
            f32 off, hw0, hw1, a;
            if (ln < lanes) {
                off = lanes == 1 ? 0.0f : ((f32)ln / (f32)(lanes - 1) - 0.5f) * (lanes == 2 ? 0.68f : 1.06f);
                hw0 = road_hw(y0) * 0.030f; hw1 = road_hw(y1) * 0.030f; a = 0.90f;
            } else {
                off = ln == lanes ? -0.94f : 0.94f;
                hw0 = road_hw(y0) * 0.050f; hw1 = road_hw(y1) * 0.050f; a = 0.65f;
            }
            quad(road_cx(y0) + off * road_hw(y0) - hw0, y0,
                 road_cx(y0) + off * road_hw(y0) + hw0, y0,
                 road_cx(y1) + off * road_hw(y1) + hw1, y1,
                 road_cx(y1) + off * road_hw(y1) - hw1, y1, a * sat(2.8f / z0));
        }
    }

    /* ---- 5. Laser Pylons Hurtling Past on Both Shoulders ---- */
    for (k = 0; k < NPYLON; k++) {
        pylons[k].z -= speed * dt;
        pylons[k].flash = maxf(0.0f, pylons[k].flash - dt * 2.8f);
        if (pylons[k].z < 0.85f) {
            pylons[k].z += (f32)NPYLON * 1.15f;
            pylons[k].flash = 0.0f;
        }
    }
    for (i = 0; i < NPYLON; i++) {
        int j, idx = -1;
        f32 y, s, x, h, pw, a;
        for (j = 0; j < NPYLON && idx < 0; j++) {
            int rank = 0;
            for (k = 0; k < NPYLON; k++)
                if (pylons[k].z > pylons[j].z || (pylons[k].z == pylons[j].z && k < j))
                    rank++;
            if (rank == i) idx = j;
        }
        if (idx < 0) continue;
        y = HZ + DEP / pylons[idx].z;
        s = 1.0f / pylons[idx].z;
        x = road_cx(y) + (f32)pylons[idx].side * (road_hw(y) + 22.0f * s);
        h = 112.0f * s;
        pw = 4.6f * s + 1.2f;
        a = sat(2.2f * s + 0.15f) * (0.68f + 0.32f * pylons[idx].flash);
        g_mode(G_MAX);
        quad(x - pw, y, x + pw, y, x + pw * 0.4f, y - h, x - pw * 0.4f, y - h, 0.24f * a);
        g_line(x - pw, y, x - pw * 0.4f, y - h, 1.3f, a);
        g_line(x + pw, y, x + pw * 0.4f, y - h, 1.3f, a);
        g_line(x - pw * 0.4f, y - h, x + pw * 0.4f, y - h, 1.4f, a);
        if (pylons[idx].flash > 0.05f || glare > 0.58f) {
            f32 la = maxf(pylons[idx].flash, (glare - 0.58f) * 1.2f) * a;
            g_mode(G_ADD);
            g_beam(x, y - h, x, y - h - 76.0f * s, 3.0f * s + 1.0f, 0.6f, la * 0.85f, 0.0f, 0.5f);
            g_disc(x, y - h, 2.4f * s + 1.0f, la);
            g_mode(G_MAX);
        }
    }

    /* ---- 5b. Hyper-Warp Easter Egg: Radial Star-Streaks & Expanding Shock-Rings ---- */
    if (warp_env > 0.04f) {
        g_mode(G_ADD);
        for (i = 0; i < 34; i++) {
            f32 an = (f32)i * (1.0f / 34.0f) + 0.014f * sin_turns((f32)i * 0.31f + t * 0.5f);
            f32 cs = cos_turns(an), sn = sin_turns(an);
            f32 ph = fractf(hsh((uint32_t)i + 88u) + t * (2.6f + 1.8f * warp_env));
            f32 r0 = 14.0f + ph * 140.0f;
            f32 len = (24.0f + 95.0f * ph) * warp_env;
            f32 a = (0.35f + 0.65f * ph) * warp_env;
            g_beam(sunx + cs * r0, suny + sn * r0,
                   sunx + cs * (r0 + len), suny + sn * (r0 + len),
                   0.8f, 2.8f, 0.05f, a, 0.35f);
        }
        for (k = 0; k < 3; k++) {
            f32 u = fractf(t * 2.2f + (f32)k * 0.333f);
            f32 r = 12.0f + ease_out(u) * 195.0f;
            g_ring(sunx, suny, r, 2.4f * (1.0f - u * 0.5f), (1.0f - u) * warp_env * 0.85f);
        }
        g_mode(G_MAX);
    }

    /* ---- 6. THE REAR-VIEW BRINDLE AKITA/SHEPHERD CYBER-DOG ---- */
    draw_giant_dog(vis, lev, drive, glare, warp_env);

    /* ---- 7. Outer Hyperspace Speed-Lines on DRIVE / Note Surges / Hyper-Warp ---- */
    {
        f32 rush = sat(drive * 0.88f + flash_p * 0.78f - 0.16f + warp_env * 0.85f);
        if (rush > 0.05f) {
            g_mode(G_ADD);
            for (i = 0; i < 12; i++) {
                f32 an = (f32)i * (1.0f / 12.0f) + 0.025f * sin_turns(t * (1.0f / 1.2f) + (f32)i * 0.13f);
                f32 cs = cos_turns(an), sn = sin_turns(an);
                f32 r0 = 94.0f + 16.0f * fractf(t * 2.5f + (f32)i * 0.37f);
                f32 r1 = r0 + 28.0f + 38.0f * rush;
                g_beam(120.0f + cs * r0, 120.0f + sn * r0,
                       120.0f + cs * r1, 120.0f + sn * r1,
                       0.8f, 2.6f, 0.0f, 0.66f * rush, 0.4f);
            }
            g_mode(G_MAX);
        }
    }

    g_origin(0.0f, 0.0f);

    /* ---- 8. TAPE Horizontal Glitch Tear ---- */
    if (tape > 0.05f) {
        int y0, hgt = 5 + (int)(tape * 18.0f), y, x, sh;
        tear_y -= dt * (36.0f + 78.0f * tape);
        if (tear_y < -20.0f) tear_y = 248.0f;
        y0 = (int)tear_y;
        for (y = y0; y < y0 + hgt; y++) {
            uint8_t *row;
            if (y < 0 || y >= FB_H) continue;
            row = &g_fb[y * FB_W];
            sh = (int)(tape * 34.0f * sin_turns((f32)(y - y0) / (f32)hgt * 0.5f))
               + (int)(10.0f * tape * (hsh((uint32_t)y + frame_cnt * 31u) - 0.5f));
            if (sh > 0) {
                for (x = FB_W - 1; x >= sh; x--) row[x] = row[x - sh];
                for (x = 0; x < sh; x++) row[x] = 0;
            } else if (sh < 0) {
                for (x = 0; x < FB_W + sh; x++) row[x] = row[x - sh];
                for (x = FB_W + sh; x < FB_W; x++) row[x] = 0;
            }
        }
        for (i = 0; i < (int)(tape * 10.0f); i++) {
            f32 nx = hsh(frame_cnt * 7u + (uint32_t)i) * 240.0f;
            f32 ny = (f32)y0 + hsh(frame_cnt * 13u + (uint32_t)i) * (f32)hgt;
            g_line(nx, ny, nx + 8.0f + 16.0f * tape, ny, 1.2f, 0.9f);
        }
    }
}

const InstDef inst_turbo = {
    "TURBO",
    {236, 96, 255},
    {"CHORUS", "TAPE", "GLARE", "DRIVE"},
    {"OUTRUN SAW", "EBM BASS", "SLAP BASS", "80S BRASS", "RAVE 5TH", "ITALO SYN", "ARCADE FM", "ORCH HIT", "MENTASM"},
    {{45, 20, 55, 25}, 0, {4, 58, 70, 52}, {0, 55, 0, 0}, {24, 4, 40, 55}, {0, 3, 1, 60}, {0, 0, 0}},
    0.26f,
    turbo_block, turbo_note, turbo_render, turbo_post, turbo_draw,
};
