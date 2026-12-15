/* h1 - LAVA: the bass. One oscillator pushed through a wavefolder (drive it harder and the wave
 * doubles back on itself, again and again) and then a low-pass filter. The picture is a lava lamp
 * drawn as a map: every note is a blob that rises out of the pool at the bottom, and the screen
 * shows the contour lines of the lot of them, merging and splitting as they pass.
 *
 *   K1 FOLD    how many times the wave folds           how many contour lines
 *   K2 HEAT    the filter opens                        it boils: the lines squirm, the blobs move faster
 *   K3 LEAN    the fold goes lopsided                  the whole lamp leans
 *   K4 SUB     a sine an octave down                   a big slow blob in the deep
 *
 * HOOVER is the rave one: two "PWM saws" (a saw and a copy of it slid along by a slow sweep, the
 * old Juno trick) a little apart, a swoop up into each note, and the fold kept light. FOLD is how
 * far the sweep goes, LEAN how far apart the two are. Its lamp is a vortex: the blobs are drawn into
 * a whirl, turning harder the more it sweeps.
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 fold, cut, lean, sub, wob, pwm;
} V;
static f32 wob_ph, pwm_ph;

static SMALL void lava_block(const Blk *b)
{
    V.algo = b->algo;
    V.fold = 0.8f + b->k[0] * b->k[0] * 9.0f;
    V.cut = 90.0f * exp2fx(b->k[1] * 6.6f);
    V.lean = b->k[2];
    V.sub = b->k[3];
    wob_ph = fractf(wob_ph + b->bpm * (V.lean > 0.5f ? (1.0f / 30.0f) : (1.0f / 60.0f)) * b->step); /* WOBBLE: 1/4 vs 1/8 synced */
    V.wob = 0.5f - 0.5f * tsin(wob_ph + 0.25f);
    pwm_ph = fractf(pwm_ph + 0.43f * b->step);   /* HOOVER's sweep: slow, and not in time */
    V.pwm = 0.5f + (0.08f + 0.34f * b->k[0]) * tsin(pwm_ph);
}

static SMALL void lava_note(Voice *v, const Blk *b)
{
    (void)b;
    if (!v->u[0]) v->u[0] = 0x1A7A1A7Au + v->idx * 2221u;
    if (v->env < 0.001f) {
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
        v->ph[0] = 0.0f;
        v->ph[1] = 0.25f;
        v->ph[2] = v->r1;
        v->ph[3] = 0.61f;
    }
}

static inline f32 fold_sin(f32 x) { return tsin(x * 0.25f); }
static inline f32 fold_tri(f32 x) { return 4.0f * absf(fractf(x * 0.25f + 0.25f) - 0.5f) - 1.0f; }

static void lava_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf f;
    int algo = V.algo, i;
    f32 pitch = v->pitch + b->bend - 12.0f - (algo == 7 ? 12.0f : 0.0f);
    f32 d = minf(mtof(pitch) * b->isr, 0.3f), d2 = d * (1.0f + 0.0065f + 0.010f * V.lean), d3 = d * (1.0f - 0.0065f - 0.010f * V.lean), dsub = d * 0.5f, g = V.fold, bias = V.lean * 0.9f;
    f32 q = 0.8f, oct = 2.6f * exp2fx(-v->age * 6.0f) + (pitch - 36.0f) * (1.0f / 24.0f), sub = V.sub * 0.9f, pa = v->ph[0], pb = v->ph[1], pc = v->ph[2], pd = v->ph[3];
    f32 gdyn = g * (0.55f + 0.45f * exp2fx(-v->age * 2.5f)), hp = 0.0f, norm;
    f32 h3 = d < 0.15f ? 0.111f : 0.0f, h5 = d < 0.09f ? 0.04f : 0.0f;

    /* (the higher the note, the fewer the folds: up there every fold is partials past what the rate holds,
     * a fizz and not a bass) */
    gdyn *= clampf(exp2fx((36.0f - pitch) * (1.0f / 36.0f)), 0.45f, 1.0f);

    switch (algo) {
    case 1: q = 6.5f; oct = 3.6f * exp2fx(-v->age * 9.0f); gdyn *= 0.6f; break;          /* ACID (post-SVF fold) */
    case 3: q = 2.2f; oct += 0.9f * tsin(v->age * 2.7f + v->r1); break;                  /* GROWL (3-saw Reese) */
    case 4: q = 1.4f; break;                                                             /* REED */
    case 8: q = 1.1f; oct = 0.8f + 1.6f * exp2fx(-v->age * 3.0f) + (pitch - 36.0f) * (1.0f / 30.0f);   /* HOOVER */
        pitch -= 7.0f * exp2fx(-v->age * 14.0f);                                         /* the swoop up into the note */
        d = minf(mtof(pitch) * b->isr, 0.3f);
        d2 = d * (1.0f + 0.004f + 0.022f * V.lean);
        bias = 0.0f;
        break;
    case 6: hp = 0.5f; gdyn *= 1.5f; oct += 1.0f; break;                                 /* SHRED */
    case 7: q = 3.2f + 1.4f * V.wob; oct = -0.6f + 3.8f * V.wob;                         /* WOBBLE */
        bias = (V.lean > 0.5f ? (V.lean - 0.5f) : V.lean) * 1.6f;
        break;
    default: break;
    }
    svf_set(&f, V.cut * exp2fx(oct), q, b->isr);
    norm = 0.75f / (1.0f + 0.25f * absf(bias));
    f32 b_dc = fold_sin(bias), b_dc1 = fold_sin(bias * 0.4f), b_dc6 = fold_tri(b_dc * 2.2f);

    for (i = 0; i < n; i++) {
        f32 x, lo, bp, s = tsin(pc);
        switch (algo) {
        default: x = fold_sin(tsin(pa) * gdyn + bias) - b_dc; break;                     /* MOLTEN: a sine, folded */
        case 1: x = saw_bl(pa, d); break;                                                /* ACID: resonant SVF first, fold after! */
        case 2: x = fold_tri(pulse_bl(pa, d, 0.5f - 0.38f * V.lean) * 0.6f * gdyn + tsin(pa) * gdyn * 0.5f); break;   /* SQUARE */
        case 3: x = fold_sin((saw_bl(pa, d) + saw_bl(pb, d2) + saw_bl(pd, d3)) * 0.36f * gdyn + bias) - b_dc; break;  /* GROWL: 3-saw Reese */
        case 4: {                                                                        /* REED: bandlimited odd-harmonic triangle */
            f32 tri_bl = tsin(pa) - h3 * tsin(3.0f * pa) + h5 * tsin(5.0f * pa);
            x = fold_sin(tri_bl * gdyn + bias) - b_dc;
            break;
        }
        case 5: x = fold_sin(tsin(pa + 0.35f * V.fold * 0.2f * s) * gdyn * 0.8f + bias) - b_dc; break;                /* HOLLOW */
        case 8: {                                                                        /* HOOVER: two PWM saws */
            f32 qa = pa + V.pwm, qb = pb + (1.0f - V.pwm);
            if (qa >= 1.0f) qa -= 1.0f;
            if (qb >= 1.0f) qb -= 1.0f;
            x = (saw_bl(pa, d) + saw_bl(qa, d) + saw_bl(pb, d2) + saw_bl(qb, d2)) * 0.25f;
            x = fold_sin(x * (1.0f + 0.08f * V.fold));
            break;
        }
        case 6: x = fold_tri(fold_sin(saw_bl(pa, d) * gdyn + bias) * 2.2f) - b_dc6; break; /* SHRED: folded twice */
        case 7: x = fold_sin((saw_bl(pa, d) * 0.62f + tsin(pa + 0.45f * V.wob * s) * 0.55f) * gdyn + bias) - b_dc + 0.45f * s; break; /* WOBBLE */
        }
        SVF_TICK(f, &v->s[0], x, lo, bp);
        if (algo == 1)
            lo = fold_sin(softclip(lo * 0.45f) * (1.4f + 0.35f * gdyn) + bias * 0.4f) - b_dc1;
        x = lo - hp * (lo - (x - lo - bp * f.k)) * 0.5f;
        v->s[2] += (x - v->s[2]) * 0.0006f;                                              /* the lean leaves a DC offset: take it out */
        out[i] = (x - v->s[2]) * norm + sub * s;
        pa += d; if (pa >= 1.0f) pa -= 1.0f;
        pb += d2; if (pb >= 1.0f) pb -= 1.0f;
        pc += dsub; if (pc >= 1.0f) pc -= 1.0f;
        pd += d3; if (pd >= 1.0f) pd -= 1.0f;
    }
    v->ph[0] = pa; v->ph[1] = pb; v->ph[2] = pc; v->ph[3] = pd;
}

/* ---- stereo chorus post (2 KB .bss) for GROWL (Reese) & HOOVER -------------------------- */
#define LAVA_CH_N 256u
static f32 lava_ch_buf[2][LAVA_CH_N];
static uint32_t lava_ch_w;
static f32 lava_ch_ph, lava_dl_p = 90.0f, lava_dr_p = 90.0f, lava_sub_l, lava_sub_r;

static void lava_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 wet = (V.algo == 3 || V.algo == 8) ? (0.34f + 0.28f * V.lean) : 0.0f;
    f32 xk = onepole_k(1.0f / (H1_TAU * 140.0f), b->sr);
    f32 dt = (f32)n * b->isr;
    f32 dl_tgt = 0.0f, dr_tgt = 0.0f, dl = lava_dl_p, dr = lava_dr_p, ddl = 0.0f, ddr = 0.0f, inv_n = 1.0f / (f32)n;
    int i, do_ch = wet > 0.001f;
    if (do_ch) {
        lava_ch_ph = fractf(lava_ch_ph + 0.62f * dt);
        dl_tgt = 96.0f + 46.0f * tsin(lava_ch_ph);
        dr_tgt = 96.0f + 46.0f * tsin(lava_ch_ph + 0.33f);
        ddl = (dl_tgt - dl) * inv_n;
        ddr = (dr_tgt - dr) * inv_n;
    }
    for (i = 0; i < n; i++) {
        f32 xl = l[i], xr = r[i], sub, hl, hr;
        lava_sub_l += (xl - lava_sub_l) * xk;
        lava_sub_r += (xr - lava_sub_r) * xk;
        sub = 0.5f * (lava_sub_l + lava_sub_r);
        hl = xl - lava_sub_l;
        hr = xr - lava_sub_r;
        if (do_ch) {
            f32 rd_l, rd_r, fl, fr;
            uint32_t wl = lava_ch_w & (LAVA_CH_N - 1u);
            uint32_t i0, i1;
            lava_ch_buf[0][wl] = hl;
            lava_ch_buf[1][wl] = hr;

            rd_l = (f32)wl - dl;
            if (rd_l < 0.0f) rd_l += (f32)LAVA_CH_N;
            i0 = (uint32_t)rd_l & (LAVA_CH_N - 1u);
            i1 = (i0 + 1u) & (LAVA_CH_N - 1u);
            fl = rd_l - (f32)(uint32_t)rd_l;
            f32 cl = lerpf(lava_ch_buf[0][i0], lava_ch_buf[0][i1], fl);

            rd_r = (f32)wl - dr;
            if (rd_r < 0.0f) rd_r += (f32)LAVA_CH_N;
            i0 = (uint32_t)rd_r & (LAVA_CH_N - 1u);
            i1 = (i0 + 1u) & (LAVA_CH_N - 1u);
            fr = rd_r - (f32)(uint32_t)rd_r;
            f32 cr = lerpf(lava_ch_buf[1][i0], lava_ch_buf[1][i1], fr);

            l[i] = sub + hl * (1.0f - 0.25f * wet) + cr * wet;
            r[i] = sub + hr * (1.0f - 0.25f * wet) + cl * wet;
            lava_ch_w++;
            dl += ddl;
            dr += ddr;
        } else {
            l[i] = sub + hl;
            r[i] = sub + hr;
        }
    }
    if (do_ch) {
        lava_dl_p = dl_tgt;
        lava_dr_p = dr_tgt;
    }
    if (absf(lava_sub_l) < 1.0e-12f) lava_sub_l = 0.0f;
    if (absf(lava_sub_r) < 1.0e-12f) lava_sub_r = 0.0f;
}

/* ---- picture: 3D Perspective Molten Caldera River & Twin Distant Volcanoes ------------- */
#define LAVA_HZ 84.0f
#define NEMBER 40
#define NGEYSER 6
#define NRIPPLE 10
#define NBOMB 16
#define NSPLASH 10

static struct {
    f32 x, y, vx, vy, r, life, max_life;
    uint8_t on;
} embers[NEMBER];

static struct {
    f32 x, h, hv, w;
} geysers[NGEYSER];

static struct {
    f32 x, y, t, str, scale;
    uint8_t on;
} ripples[NRIPPLE];

static struct {
    f32 x0, y0, x1, y1, arc_h, t, dur;
    uint8_t on, hit;
} bombs[NBOMB];

static struct {
    f32 x, y, life, max_life;
    uint8_t on;
} splashes[NSPLASH];

static f32 flow_dist, lean_s, surge_z, erupt_glow, erupt_v;
static f32 peak_L, peak_Lv, peak_R, peak_Rv, lev_s, hoov_turn, quake_y, quake_yv;
static uint32_t seen_s[NVOICE];
static uint8_t ember_cur, geyser_cur, ripple_cur, bomb_cur, splash_cur;
/* (hidden) 6 rapid low-note or octave hand strikes within 1.5s: Supervolcano Eruption */
static uint32_t sv_seen;
static int sv_n;
static f32 sv_win, sv_gap, sv_cd, sv_rem, sv_bomb_acc, sv_prev_p;

static f32 hsh(uint32_t n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return (f32)(n & 0xFFFFu) * (1.0f / 65536.0f);
}

static void spawn_ember(f32 x, f32 y, f32 vx, f32 vy, f32 r, f32 life)
{
    embers[ember_cur].x = x;
    embers[ember_cur].y = y;
    embers[ember_cur].vx = vx;
    embers[ember_cur].vy = vy;
    embers[ember_cur].r = r;
    embers[ember_cur].life = 0.0f;
    embers[ember_cur].max_life = life;
    embers[ember_cur].on = 1;
    ember_cur = (uint8_t)((ember_cur + 1u) % NEMBER);
}

static void spawn_ripple(f32 x, f32 y, f32 str, f32 scale)
{
    ripples[ripple_cur].x = x;
    ripples[ripple_cur].y = y;
    ripples[ripple_cur].t = 0.0f;
    ripples[ripple_cur].str = str;
    ripples[ripple_cur].scale = scale;
    ripples[ripple_cur].on = 1;
    ripple_cur = (uint8_t)((ripple_cur + 1u) % NRIPPLE);
}

static APART void mask_polyline_sky(const f32 *rx, const f32 *rh, int npts, f32 hz_y, f32 y_floor)
{
    int x, y, i;
    int y_bot = imin(FB_H, ifloor(y_floor + 0.5f));
    for (x = 0; x < FB_W; x++) {
        f32 fx = (f32)x;
        f32 ry = hz_y;
        for (i = 0; i < npts - 1; i++) {
            if (fx >= rx[i] && fx <= rx[i + 1]) {
                f32 u = (fx - rx[i]) / maxf(0.01f, rx[i + 1] - rx[i]);
                ry = hz_y - lerpf(rh[i], rh[i + 1], u);
                break;
            }
        }
        if (ry < y_floor - 0.5f) {
            int y0 = imax(0, ifloor(ry + 0.5f));
            for (y = y0; y < y_bot; y++)
                g_fb[y * FB_W + x] = 0;
        }
    }
}

static APART void draw_bolt_seg(f32 x0, f32 y0, f32 x1, f32 y1, uint32_t seed, f32 amp, int segs, f32 w, f32 a)
{
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 l2 = dx * dx + dy * dy;
    f32 inv, px, py, lx = x0, ly = y0;
    int i;
    if (l2 < 1.0f || a < 0.02f)
        return;
    inv = rsqrtf(l2);
    px = -dy * inv;
    py = dx * inv;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 env = 1.0f - absf(2.0f * u - 1.0f) * 0.40f;
        f32 j = (i == segs) ? 0.0f : (hsh(seed + (uint32_t)i * 31u) - 0.5f) * 2.0f * amp * env;
        f32 nx = x0 + dx * u + px * j;
        f32 ny = y0 + dy * u + py * j;
        g_line(lx, ly, nx, ny, w, a);
        lx = nx;
        ly = ny;
    }
}

static APART void draw_distant_plume(f32 cx, f32 cy, f32 h_base, f32 heat, f32 lean, f32 swirl_v)
{
    f32 h = clampf(h_base, 5.0f, cy - 4.0f);
    f32 tx = cx + lean * h * 0.28f + swirl_v * h * 0.24f;
    f32 ty = cy - h;
    f32 a = sat(h * 0.042f);
    f32 w = 2.0f + 1.1f * heat;
    g_mode(G_ADD);
    g_glow(cx, cy - 1.5f, 26.0f + 14.0f * heat + 9.0f * a, 0.24f + 0.24f * a);
    g_beam(cx, cy + 1.0f, tx, ty, w * 2.2f, 0.8f, 0.48f * a, 0.03f, 0.85f);
    g_beam(cx, cy + 0.5f, lerpf(cx, tx, 0.85f), lerpf(cy, ty, 0.85f),
           w * 0.75f, 0.5f, 0.92f * a, 0.34f * a, 0.18f);
}

/* Evaluates an organically meandering, shifting volcanic lava channel */
static void eval_lava_channel(f32 x0, f32 y0, f32 x1, f32 y1, f32 u, f32 bend_curve,
                              f32 flow, f32 fold, f32 heat, f32 phase, f32 drift_amp, f32 wig_amp,
                              f32 *ox, f32 *oy)
{
    f32 env = sin_turns(u * 0.5f);
    f32 meander = sin_turns(u * 0.55f - flow * 0.42f + phase) * drift_amp * env;
    f32 wig = sin_turns(u * (1.20f + 0.45f * fold) - flow * 0.72f + phase * 1.41f) * wig_amp * env;
    f32 bend = lerpf(u, u * u, bend_curve);
    *ox = lerpf(x0, x1, bend) + meander + wig * (0.75f + 0.55f * heat);
    *oy = lerpf(y0, y1, u);
}

static APART void draw_pulsing_rivulet(const f32 *pts, int nseg, f32 flow, f32 erupt, f32 heat, f32 beat_p,
                                       f32 phase, f32 w_base, f32 a_scale, f32 taper_end)
{
    int s;
    f32 w_prev = 0.0f, a_prev = 0.0f, ac_prev = 0.0f;
    for (s = 0; s <= nseg; s++) {
        f32 u = (f32)s / (f32)nseg;
        f32 wave1 = 0.5f + 0.5f * cos_turns(u * 2.1f - flow * 1.15f + phase);
        f32 wave2 = 0.5f + 0.5f * cos_turns(u * 3.4f - flow * 1.65f + phase * 0.61f);
        f32 pulse = wave1 * 0.65f + wave2 * wave2 * 0.35f;
        f32 surge = (0.35f + 0.65f * erupt + 0.35f * beat_p) *
                    (0.5f + 0.5f * cos_turns(u * 1.0f - flow * 1.45f + phase * 0.25f));
        f32 taper = lerpf(1.0f, 1.0f - 0.58f * u * u, taper_end);
        f32 hot = sat((0.46f + 0.48f * pulse + 0.36f * surge) * a_scale * taper);
        f32 w_cur = w_base * (0.72f + 0.72f * pulse + 0.36f * surge * erupt) * taper;
        f32 a_aura = sat(hot * (0.32f + 0.20f * heat + 0.18f * erupt));
        f32 a_core = sat(0.42f + 0.58f * hot);

        if (s > 0) {
            f32 x0 = pts[(s - 1) * 2 + 0], y0 = pts[(s - 1) * 2 + 1];
            f32 x1 = pts[s * 2 + 0], y1 = pts[s * 2 + 1];
            g_mode(G_ADD);
            g_beam(x0, y0, x1, y1, w_prev * 2.6f, w_cur * 2.6f, a_prev, a_aura, 0.88f);
            g_mode(G_MAX);
            g_beam(x0, y0, x1, y1, w_prev, w_cur, ac_prev, a_core, 0.18f);
        }
        w_prev = w_cur;
        a_prev = a_aura;
        ac_prev = a_core;
    }
}

/* Dynamic multi-branch volcanic lava system: shifting main chute + braided overflow + side flank forks */
static APART void draw_volcano_lava_system(f32 lip_x, f32 lip_y, f32 base_x, f32 base_y, f32 side_in,
                                           f32 flow, f32 erupt, f32 fold, f32 heat, f32 beat_p, f32 phase)
{
    const int NSEG = 18;
    f32 main_pts[38], braid_pts[38], fork1_pts[26], fork2_pts[22];
    int s;

    for (s = 0; s <= NSEG; s++) {
        f32 u = (f32)s / (f32)NSEG;
        eval_lava_channel(lip_x, lip_y, base_x, base_y, u, 0.45f,
                          flow, fold, heat, phase, 4.2f + 2.6f * heat, 2.0f + 1.5f * heat,
                          &main_pts[s * 2 + 0], &main_pts[s * 2 + 1]);
    }

    for (s = 0; s <= NSEG; s++) {
        f32 u = (f32)s / (f32)NSEG;
        f32 bx0 = lip_x + side_in * 2.2f;
        f32 by0 = lip_y + 1.2f;
        f32 bx1 = base_x + side_in * 6.5f;
        f32 by1 = base_y - 4.0f;
        eval_lava_channel(bx0, by0, bx1, by1, u, 0.18f,
                          flow * 1.12f, fold, heat, phase + 0.38f, 4.5f + 2.8f * heat, 2.2f + 1.4f * heat,
                          &braid_pts[s * 2 + 0], &braid_pts[s * 2 + 1]);
    }

    {
        int fork_idx = 4;
        f32 fx0 = main_pts[fork_idx * 2 + 0];
        f32 fy0 = main_pts[fork_idx * 2 + 1];
        f32 fx1 = lip_x - side_in * 15.0f + sin_turns(flow * 0.26f + phase) * 3.5f;
        f32 fy1 = base_y - 12.5f;
        for (s = 0; s <= 12; s++) {
            f32 u = (f32)s / 12.0f;
            eval_lava_channel(fx0, fy0, fx1, fy1, u, 0.32f,
                              flow * 1.25f, fold, heat, phase + 0.62f, 2.4f + 1.6f * heat, 1.5f + 1.1f * heat,
                              &fork1_pts[s * 2 + 0], &fork1_pts[s * 2 + 1]);
        }
    }

    {
        int fork_idx = 8;
        f32 fx0 = braid_pts[fork_idx * 2 + 0];
        f32 fy0 = braid_pts[fork_idx * 2 + 1];
        f32 fx1 = base_x + side_in * 13.5f + cos_turns(flow * 0.31f + phase) * 2.8f;
        f32 fy1 = base_y - 7.5f;
        for (s = 0; s <= 10; s++) {
            f32 u = (f32)s / 10.0f;
            eval_lava_channel(fx0, fy0, fx1, fy1, u, 0.30f,
                              flow * 1.32f, fold, heat, phase + 0.19f, 2.2f, 1.3f,
                              &fork2_pts[s * 2 + 0], &fork2_pts[s * 2 + 1]);
        }
    }

    g_mode(G_ADD);
    g_glow(lip_x, lip_y, 12.0f + 6.0f * erupt + 3.5f * beat_p, 0.34f + 0.24f * erupt + 0.14f * beat_p);

    {
        f32 fork1_a = sat(0.45f + 0.35f * heat + 0.35f * erupt + 0.25f * beat_p);
        f32 fork2_a = sat(0.38f + 0.36f * heat + 0.40f * erupt + 0.22f * beat_p);
        f32 braid_a = sat(0.60f + 0.26f * heat + 0.30f * erupt + 0.18f * beat_p);
        draw_pulsing_rivulet(fork1_pts, 12, flow * 1.15f, erupt, heat, beat_p, phase + 0.62f, 1.25f, fork1_a, 0.92f);
        draw_pulsing_rivulet(fork2_pts, 10, flow * 1.25f, erupt, heat, beat_p, phase + 0.19f, 1.15f, fork2_a, 0.85f);
        draw_pulsing_rivulet(braid_pts, NSEG, flow * 1.08f, erupt, heat, beat_p, phase + 0.38f, 1.40f, braid_a, 0.20f);
        draw_pulsing_rivulet(main_pts, NSEG, flow, erupt, heat, beat_p, phase, 1.85f + 0.40f * heat, 1.0f, 0.0f);
    }

    /* Animated molten delta splash pools where mountain flows meet the basin & foothill */
    {
        f32 splash_p = 0.5f + 0.5f * cos_turns(flow * 1.15f - 1.0f + phase);
        f32 f1x = fork1_pts[12 * 2 + 0], f1y = fork1_pts[12 * 2 + 1];
        g_mode(G_ADD);
        g_glow(main_pts[NSEG * 2 + 0], main_pts[NSEG * 2 + 1],
               15.0f + 7.0f * heat + 4.0f * splash_p, 0.28f + 0.18f * erupt + 0.12f * splash_p);
        g_glow(braid_pts[NSEG * 2 + 0], braid_pts[NSEG * 2 + 1],
               11.0f + 5.0f * heat, 0.20f + 0.14f * erupt);
        g_glow(f1x, f1y, 7.5f + 3.5f * heat, 0.12f + 0.12f * erupt + 0.08f * beat_p);
    }
}

static SMALL APART void lava_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 fold = vis->k[0], heat = vis->k[1], lean = vis->k[2], sub = vis->k[3];
    f32 mt = smooth01(vis->algo_t), dim_tr = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    f32 hz_y, lv_h = 34.0f, rv_h = 31.0f;
    f32 crater_x, lv_cx, rv_cx, lv_lip_y, rv_lip_y;
    f32 ui_dim, dim_g, swirl_v;
    f32 super_plume = 0.0f, blow_tops = 0.0f, shake_amp = 0.0f, ox = 0.0f, oy = 0.0f;
    int i, x, y, dim256;

    /* Probe g_dim() once at (0,0) so both direct g_fb writes and algo fades preserve UI dimming */
    g_origin(0.0f, 0.0f);
    {
        uint8_t prev0 = g_fb[0];
        g_fb[0] = 0;
        g_mode(G_MAX);
        g_rect(0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        dim256 = (int)g_fb[0] + (g_fb[0] ? 1 : 0);
        g_fb[0] = prev0;
        ui_dim = (f32)dim256 * (1.0f / 256.0f);
        dim_g = ui_dim * dim_tr;
    }

    if (vis->fresh) {
        for (i = 0; i < NEMBER; i++) embers[i].on = 0;
        for (i = 0; i < NGEYSER; i++) {
            geysers[i].x = 120.0f;
            geysers[i].h = geysers[i].hv = 0.0f;
            geysers[i].w = 3.0f;
        }
        for (i = 0; i < NRIPPLE; i++) ripples[i].on = 0;
        for (i = 0; i < NBOMB; i++) bombs[i].on = 0;
        for (i = 0; i < NSPLASH; i++) splashes[i].on = 0;
        for (i = 0; i < NVOICE; i++) seen_s[i] = vis->v[i].serial;
        flow_dist = lev_s = hoov_turn = quake_y = quake_yv = 0.0f;
        lean_s = lean;
        surge_z = 99.0f;
        erupt_glow = erupt_v = peak_L = peak_Lv = peak_R = peak_Rv = 0.0f;
        ember_cur = geyser_cur = ripple_cur = bomb_cur = splash_cur = 0;
        sv_seen = vis->hand;
        sv_n = 0;
        sv_win = sv_gap = sv_cd = sv_rem = sv_bomb_acc = 0.0f;
        sv_prev_p = -1.0f;
    }

    /* Easter Egg trigger: 6 rapid low-note or octave hand-played strikes within 1.5s */
    sv_gap += dt;
    if (sv_cd > 0.0f) sv_cd = maxf(0.0f, sv_cd - dt);
    if (sv_n > 0) {
        sv_win += dt;
        if (sv_win > 1.5f) { sv_n = 0; sv_win = 0.0f; }
    }
    if (vis->hand != sv_seen) {
        f32 p = vis->hand_pitch;
        int qual = (p <= 60.0f) || (sv_prev_p > 0.0f && absf(p - sv_prev_p) >= 11.5f);
        sv_seen = vis->hand;
        if (sv_gap > 2.0f && sv_rem <= 0.0f)
            sv_n = 0;
        if (qual && EGGS_ON && sv_rem <= 0.0f && sv_cd <= 0.0f) {
            if (sv_n == 0 || sv_win > 1.5f || sv_gap > 0.55f) {
                sv_n = 1;
                sv_win = 0.0f;
            } else {
                sv_n++;
            }
            if (sv_n >= 6) {
                sv_rem = 1.0f;
                sv_cd = 6.0f;
                sv_n = 0;
                sv_win = 0.0f;
                sv_bomb_acc = 0.05f;
                erupt_v += 9.0f;
                peak_Lv += 14.0f;
                peak_Rv += 14.0f;
                surge_z = 11.0f;
            }
        } else if (!qual) {
            sv_n = 0;
        }
        sv_prev_p = p;
        sv_gap = 0.0f;
    }

    lev_s += (sat(vis->level * 2.6f) - lev_s) * minf(1.0f, dt * 7.0f);
    lean_s += (lean - lean_s) * minf(1.0f, dt * 6.0f);
    flow_dist += dt * (0.95f + 2.2f * heat + 0.60f * lev_s);
    hoov_turn = fractf(hoov_turn + dt * (0.10f + 0.38f * fold + 0.25f * lev_s));
    swirl_v = algo == 8 ? (0.45f + 0.55f * fold) * sin_turns(hoov_turn) : 0.0f;

    if (sv_rem > 0.0f) {
        f32 u = 1.0f - sv_rem;
        sv_rem = maxf(0.0f, sv_rem - dt * 0.38f);
        if (u < 0.16f) super_plume = smooth01(u / 0.16f);
        else if (u <= 0.78f) super_plume = 1.0f;
        else super_plume = 1.0f - smooth01((u - 0.78f) / 0.22f);

        if (u >= 0.06f && u < 0.18f) blow_tops = smooth01((u - 0.06f) / 0.12f);
        else if (u >= 0.18f && u <= 0.75f) blow_tops = 1.0f;
        else if (u > 0.75f && u < 0.97f) blow_tops = 1.0f - smooth01((u - 0.75f) / 0.22f);

        shake_amp = (u >= 0.06f && u <= 0.22f) ? 4.5f : super_plume * 2.2f;
    }

    hz_y = LAVA_HZ + (algo == 7 ? clampf(quake_y * 0.20f + beat_p * 2.5f, -4.0f, 5.0f) : 0.0f);
    lv_h = 34.0f + (algo == 7 ? beat_p * 3.0f : 0.0f);
    rv_h = 31.0f + (algo == 7 ? beat_p * 3.0f : 0.0f);
    crater_x = 120.0f + lean_s * 12.0f;
    lv_cx = 64.0f + lean_s * 4.5f;
    rv_cx = 178.0f + lean_s * 4.5f;
    lv_lip_y = hz_y - (lv_h - 3.5f - blow_tops * 5.0f);
    rv_lip_y = hz_y - (rv_h - 3.5f - blow_tops * 4.5f);

    if (sv_rem > 0.0f) {
        f32 u = 1.0f - sv_rem;
        if (u >= 0.08f && u <= 0.68f) {
            sv_bomb_acc += dt;
            while (sv_bomb_acc >= 0.05f) {
                int k, nspawn = (u <= 0.45f) ? 2 : 1;
                sv_bomb_acc -= 0.05f;
                for (k = 0; k < nspawn; k++) {
                    uint32_t sd = rng_next(vis->rng) | 1u;
                    int from_left = ((bomb_cur + k) & 1) == 0;
                    bombs[bomb_cur].x0 = (from_left ? lv_cx : rv_cx) + (hsh(sd) - 0.5f) * 8.0f;
                    bombs[bomb_cur].y0 = from_left ? lv_lip_y : rv_lip_y;
                    bombs[bomb_cur].x1 = 120.0f + (hsh(sd + 1u) - 0.5f) * 164.0f;
                    bombs[bomb_cur].y1 = 112.0f + hsh(sd + 2u) * 116.0f;
                    bombs[bomb_cur].arc_h = 42.0f + 36.0f * hsh(sd + 3u);
                    bombs[bomb_cur].t = 0.0f;
                    bombs[bomb_cur].dur = 0.42f + 0.18f * hsh(sd + 4u);
                    bombs[bomb_cur].on = 1;
                    bombs[bomb_cur].hit = 0;
                    bomb_cur = (uint8_t)((bomb_cur + 1u) % NBOMB);
                }
            }
        }
    }

    for (i = 0; i < NVOICE; i++) {
        const VVoice *v = &vis->v[i];
        if (v->serial != seen_s[i]) {
            f32 vel_n = (f32)v->vel * (1.0f / 127.0f);
            f32 pitch_u = clampf((v->pitch - 40.0f) * (1.0f / 32.0f), -1.0f, 1.0f);
            int k, ne = 5 + (int)(heat * 5.0f);
            seen_s[i] = v->serial;

            geysers[geyser_cur].x = crater_x + pitch_u * 10.0f;
            geysers[geyser_cur].hv += 240.0f + 135.0f * vel_n + 55.0f * heat;
            geysers[geyser_cur].w = 3.2f + 2.2f * vel_n;
            geyser_cur = (uint8_t)((geyser_cur + 1u) % NGEYSER);

            spawn_ripple(crater_x + pitch_u * 26.0f, hz_y + 62.0f + vel_n * 38.0f, 0.72f + 0.28f * vel_n, 1.0f);
            erupt_v += 4.2f;
            peak_Lv += 6.5f + 5.0f * vel_n + (pitch_u < 0.0f ? -pitch_u * 5.5f : 1.0f);
            peak_Rv += 6.5f + 5.0f * vel_n + (pitch_u > 0.0f ? pitch_u * 5.5f : 1.0f);
            if (algo == 7)
                quake_yv += 42.0f * vel_n + 18.0f;
            surge_z = 11.0f;

            for (k = 0; k < ne; k++) {
                f32 sx = rng_s(vis->rng), spd = rng_f(vis->rng);
                spawn_ember(crater_x + pitch_u * 10.0f + sx * 9.0f, hz_y - 2.0f,
                            sx * (26.0f + 28.0f * heat) + lean_s * 18.0f,
                            -(52.0f + 72.0f * vel_n + 36.0f * spd),
                            0.9f + 1.1f * spd, 0.75f + 0.45f * spd);
            }
            for (k = 0; k < 3; k++) {
                f32 sxL = rng_s(vis->rng), sxR = rng_s(vis->rng);
                spawn_ember(lv_cx + sxL * 3.5f, lv_lip_y,
                            sxL * 20.0f + lean_s * 14.0f, -(32.0f + 44.0f * vel_n),
                            0.8f + 0.8f * rng_f(vis->rng), 0.65f + 0.35f * rng_f(vis->rng));
                spawn_ember(rv_cx + sxR * 3.5f, rv_lip_y,
                            sxR * 20.0f + lean_s * 14.0f, -(32.0f + 44.0f * vel_n),
                            0.8f + 0.8f * rng_f(vis->rng), 0.65f + 0.35f * rng_f(vis->rng));
            }
        }
    }

    if (rng_f(vis->rng) < 0.25f + 0.42f * heat) {
        f32 which = rng_f(vis->rng), sx = rng_s(vis->rng);
        f32 ex = which < 0.40f ? crater_x + sx * 10.0f : (which < 0.70f ? lv_cx + sx * 3.0f : rv_cx + sx * 3.0f);
        f32 ey = which < 0.40f ? hz_y - 2.0f : (which < 0.70f ? lv_lip_y : rv_lip_y);
        spawn_ember(ex, ey, sx * 12.0f + lean_s * 10.0f, -(24.0f + 34.0f * heat),
                    0.75f + 0.75f * rng_f(vis->rng), 0.65f + 0.35f * rng_f(vis->rng));
    }

    for (i = 0; i < NGEYSER; i++) {
        spring(&geysers[i].h, &geysers[i].hv, 0.0f, 3.8f, dt);
        if (geysers[i].h < 0.0f) { geysers[i].h = 0.0f; geysers[i].hv = 0.0f; }
    }
    for (i = 0; i < NRIPPLE; i++) {
        if (!ripples[i].on) continue;
        ripples[i].t += dt * 1.05f;
        if (ripples[i].t >= 1.0f) ripples[i].on = 0;
    }
    spring_z(&erupt_glow, &erupt_v, 0.0f, 12.0f, 0.45f, dt);
    spring_z(&peak_L, &peak_Lv, 0.0f, 9.0f, 0.42f, dt);
    spring_z(&peak_R, &peak_Rv, 0.0f, 9.0f, 0.42f, dt);
    spring_z(&quake_y, &quake_yv, 0.0f, 22.0f, 0.34f, dt);
    if (surge_z < 50.0f) {
        surge_z -= dt * (6.8f + 4.8f * heat);
        if (surge_z < 0.4f) surge_z = 99.0f;
    }

    if (shake_amp > 0.05f) {
        uint32_t fsd = (uint32_t)(maxf(0.0f, t) * 20.0f) * 241u + 7u;
        ox = (hsh(fsd) - 0.5f) * 2.0f * shake_amp;
        oy = (hsh(fsd + 3u) - 0.5f) * 2.0f * shake_amp;
    }
    g_origin(ox, oy);
    g_dim(dim_g);

    /* 1. Far Volcanic Plumes, Supervolcano Pyroclastic Canopy & Ballistic Embers */
    {
        f32 base_fh = 7.0f + 9.0f * heat + 4.0f * lev_s + 3.5f * beat_p;
        f32 waveL = 2.2f * sin_turns(flow_dist * 0.65f);
        f32 waveR = 2.2f * sin_turns(flow_dist * 0.65f + 0.38f);
        draw_distant_plume(lv_cx, lv_lip_y + 0.5f, base_fh + waveL + maxf(0.0f, peak_L) * 10.0f + super_plume * 48.0f, heat, lean_s, swirl_v);
        draw_distant_plume(rv_cx, rv_lip_y + 0.5f, base_fh + waveR + maxf(0.0f, peak_R) * 10.0f + super_plume * 48.0f, heat, lean_s, swirl_v);
    }

    if (super_plume > 0.04f) {
        int s, j, c;
        for (s = 0; s < 2; s++) {
            f32 vcx = (s == 0) ? lv_cx : rv_cx;
            f32 vcy = (s == 0) ? lv_lip_y : rv_lip_y;
            f32 col_top = lerpf(vcy - 8.0f, 6.0f, super_plume);

            g_mode(G_ADD);
            g_beam(vcx, vcy, vcx + (s == 0 ? -4.0f : 4.0f), col_top + 10.0f,
                   6.0f + 5.0f * super_plume, 18.0f * super_plume,
                   0.52f * super_plume, 0.12f * super_plume, 0.85f);
            g_mode(G_MAX);
            for (j = -2; j <= 2; j++) {
                f32 u = (f32)j * 0.5f;
                f32 tx = vcx + u * 24.0f * super_plume + 4.0f * sin_turns(t * 0.7f + (f32)j * 0.25f);
                f32 ty = col_top + 6.0f + absf(u) * 9.0f;
                g_beam(vcx + u * 3.0f, vcy, tx, ty, 2.4f, 0.6f, 0.86f * super_plume, 0.06f, 0.35f);
            }

            for (c = 0; c < 7; c++) {
                uint32_t sd = (uint32_t)(s * 43 + c * 17 + 7);
                f32 u = (f32)c / 6.0f * 2.0f - 1.0f;
                f32 drift = 5.0f * sin_turns(t * 0.42f + (f32)c * 0.19f + (f32)s * 0.4f);
                f32 bx = vcx + u * (46.0f + 10.0f * hsh(sd)) * super_plume + drift;
                f32 by = col_top + 10.0f + absf(u) * 11.0f + (hsh(sd + 1u) - 0.5f) * 8.0f;
                f32 br = (9.5f + 9.0f * hsh(sd + 2u)) * (1.0f - 0.28f * absf(u)) * super_plume;
                g_mode(G_ADD);
                g_glow(bx, by + 3.0f, br * 1.45f, (0.20f - 0.06f * absf(u)) * super_plume);
                g_mode(G_MAX);
                g_arc(bx, by, br, 0.52f + 0.08f * hsh(sd + 3u), 0.96f - 0.06f * hsh(sd + 4u),
                      1.35f, (0.58f - 0.16f * absf(u)) * super_plume);
                g_arc(bx, by, br * 0.82f, 0.06f, 0.44f, 1.15f, (0.42f - 0.12f * absf(u)) * super_plume);
            }
            g_mode(G_ADD);
            g_glow(vcx, vcy - 3.0f, 26.0f * super_plume, 0.34f * super_plume);
            g_mode(G_MAX);
            if (super_plume > 0.30f) {
                uint32_t sd = (uint32_t)(maxf(0.0f, t) * 40.0f) * 89u + (uint32_t)s * 31u;
                if (hsh(sd) > 0.22f) {
                    draw_bolt_seg(vcx + (hsh(sd + 1u) - 0.5f) * 14.0f, vcy - 4.0f,
                                  vcx + (hsh(sd + 2u) - 0.5f) * 44.0f, col_top + 8.0f,
                                  sd + 5u, 6.5f, 5, 1.4f, 0.94f * super_plume);
                }
            }
        }
    }

    g_mode(G_ADD);
    for (i = 0; i < NGEYSER; i++) {
        if (geysers[i].h > 2.5f) {
            f32 gh = minf(geysers[i].h, hz_y - 8.0f);
            f32 gx = geysers[i].x + lean_s * gh * 0.22f + swirl_v * gh * 0.18f;
            f32 gy_top = hz_y - 2.0f - gh;
            f32 a = sat(gh * 0.032f);
            g_beam(geysers[i].x, hz_y, gx, gy_top, geysers[i].w * 1.7f, 1.0f, 0.45f * a, 0.04f, 0.85f);
            g_beam(geysers[i].x, hz_y, lerpf(geysers[i].x, gx, 0.88f), lerpf(hz_y, gy_top, 0.88f),
                   geysers[i].w * 0.65f, 0.6f, 0.92f * a, 0.36f * a, 0.15f);
        }
    }

    if (algo == 5) {
        g_mode(G_MAX);
        for (i = 0; i < 3; i++) {
            f32 u = fractf(flow_dist * 0.18f + (f32)i * 0.333f);
            g_ring(crater_x + swirl_v * 10.0f, hz_y - 8.0f - u * 48.0f, 10.0f + u * 34.0f, 1.3f, (1.0f - u) * 0.58f);
        }
        g_mode(G_ADD);
    } else if (algo == 1) {
        g_mode(G_MAX);
        for (i = 0; i < 7; i++) {
            f32 dx = 18.0f + (f32)i * 34.0f + 6.0f * sin_turns(flow_dist * 0.15f + (f32)i * 0.21f);
            f32 dl = 8.0f + 14.0f * (0.5f + 0.5f * sin_turns(flow_dist * 0.32f + (f32)i * 0.37f)) * (0.5f + 0.5f * heat);
            g_beam(dx, 0.0f, dx + lean_s * 4.0f, dl, 4.0f, 1.0f, 0.84f, 0.40f, 0.25f);
            g_disc(dx + lean_s * 4.0f, dl + 1.5f, 1.6f, 0.88f);
        }
        g_mode(G_ADD);
    }

    for (i = 0; i < NEMBER; i++) {
        if (!embers[i].on) continue;
        embers[i].life += dt;
        if (embers[i].life >= embers[i].max_life || embers[i].y < -10.0f || embers[i].y > hz_y + 6.0f) {
            embers[i].on = 0;
            continue;
        }
        embers[i].vy += 38.0f * dt;
        embers[i].vx += (lean_s * 14.0f + swirl_v * (embers[i].x < 120.0f ? 24.0f : -24.0f)) * dt;
        embers[i].x += embers[i].vx * dt;
        embers[i].y += embers[i].vy * dt;
        {
            f32 u = embers[i].life / embers[i].max_life;
            f32 fade = 1.0f - u * u;
            f32 tx = embers[i].x - embers[i].vx * 0.065f;
            f32 ty = embers[i].y - embers[i].vy * 0.065f;
            g_beam(embers[i].x, embers[i].y, tx, ty, embers[i].r * 1.15f, 0.25f, 0.92f * fade, 0.0f, 0.25f);
            g_disc(embers[i].x, embers[i].y, embers[i].r * (0.60f + 0.40f * fade), fade);
        }
    }

    /* 2. Far Background Mountain Range */
    {
        f32 bx[13] = {-4.0f, 18.0f, 36.0f, 52.0f, 78.0f, 100.0f, 120.0f, 142.0f, 162.0f, 188.0f, 206.0f, 224.0f, 244.0f};
        f32 bh[13] = {16.0f, 24.0f, 19.0f, 29.0f, 22.0f, 16.0f, 11.0f, 17.0f, 23.0f, 28.0f, 20.0f, 25.0f, 15.0f};
        for (i = 0; i < 13; i++) {
            bx[i] += lean_s * 2.0f;
            if (algo == 2) bh[i] = (f32)(ifloor(bh[i] * 0.16f + 0.5f) * 6);
        }
        mask_polyline_sky(bx, bh, 13, hz_y, hz_y + 1.0f);
        g_mode(G_MAX);
        for (i = 0; i < 12; i++)
            g_line(bx[i], hz_y - bh[i], bx[i + 1], hz_y - bh[i + 1], 1.0f, 0.30f);
    }

    /* 3. Sculpted Distant Twin Volcanoes + Jagged Caldera Ridges */
    {
        f32 l_top = lv_h - blow_tops * 6.5f;
        f32 r_top = rv_h - blow_tops * 6.0f;
        f32 rx[19] = {
            -4.0f, 14.0f, 30.0f, 44.0f, lv_cx - 6.0f - blow_tops * 4.5f, lv_cx, lv_cx + 6.0f + blow_tops * 4.5f,
            82.0f, 96.0f, 108.0f, crater_x, 132.0f, 144.0f, 160.0f,
            rv_cx - 6.0f - blow_tops * 4.5f, rv_cx, rv_cx + 6.0f + blow_tops * 4.5f, 206.0f, 244.0f
        };
        f32 rh[19] = {
            12.0f, 18.0f, 13.0f, 22.0f, l_top, l_top - 3.5f - blow_tops * 3.0f, l_top - 0.8f,
            19.0f, 12.0f, 6.5f, 3.0f, 6.5f, 12.0f, 18.0f,
            r_top - 0.8f, r_top - 3.5f - blow_tops * 3.0f, r_top, 17.0f, 11.0f
        };
        for (i = 7; i <= 13; i++)
            rx[i] += lean_s * (i == 10 ? 12.0f : 6.0f);
        if (algo == 2) {
            for (i = 0; i < 19; i++)
                if (i != 5 && i != 10 && i != 15)
                    rh[i] = (f32)(ifloor(rh[i] * 0.16f + 0.5f) * 6);
        } else if (algo == 6) {
            for (i = 0; i < 19; i++)
                if (i != 5 && i != 10 && i != 15)
                    rh[i] += (i & 1) ? 3.5f : -2.5f;
        }

        mask_polyline_sky(rx, rh, 19, hz_y, hz_y + 1.0f);

        g_mode(G_MAX);
        g_line(rx[4], hz_y - rh[4], 36.0f + lean_s * 3.0f, hz_y - 3.0f, 1.0f, 0.24f);
        g_line(rx[6], hz_y - rh[6], 78.0f + lean_s * 5.0f, hz_y - 2.0f, 1.0f, 0.26f);
        g_line(rx[14], hz_y - rh[14], 164.0f + lean_s * 5.0f, hz_y - 2.0f, 1.0f, 0.26f);
        g_line(rx[16], hz_y - rh[16], 204.0f + lean_s * 3.0f, hz_y - 3.0f, 1.0f, 0.24f);

        for (i = 0; i < 18; i++) {
            int hot = (i == 4 || i == 5 || i == 14 || i == 15);
            g_line(rx[i], hz_y - rh[i], rx[i + 1], hz_y - rh[i + 1], hot ? 1.8f : 1.35f, hot ? 0.96f : 0.66f);
        }
        g_beam(lv_cx - 4.8f - blow_tops * 4.0f, lv_lip_y, lv_cx + 4.8f + blow_tops * 4.0f, lv_lip_y,
               2.0f + 2.0f * blow_tops, 2.0f + 2.0f * blow_tops, 0.98f, 0.98f, 0.15f);
        g_beam(rv_cx - 4.8f - blow_tops * 4.0f, rv_lip_y, rv_cx + 4.8f + blow_tops * 4.0f, rv_lip_y,
               2.0f + 2.0f * blow_tops, 2.0f + 2.0f * blow_tops, 0.98f, 0.98f, 0.15f);
    }

    g_mode(G_ADD);
    g_glow(crater_x, hz_y - 2.0f, 74.0f + 18.0f * lev_s + 16.0f * maxf(0.0f, erupt_glow) + 28.0f * super_plume,
           0.18f + 0.14f * lev_s + 0.08f * beat_p + 0.14f * sat(erupt_glow) + 0.22f * super_plume);

    /* 4. Wide Sweeping Foreground Magma Basin + Tiered Basalt Riverbanks */
    {
        f32 basin_dim = 1.0f - 0.18f * super_plume;
        int y_start = imax(0, ifloor(hz_y));
        for (y = y_start; y < FB_H; y++) {
            f32 fy = (f32)y;
            f32 dy = fy - hz_y;
            f32 u_y = dy / (240.0f - hz_y);
            f32 z = 84.0f / maxf(2.6f, dy + 3.2f);
            f32 persp = sqrtfx(u_y);
            f32 bend_ph = u_y * 0.62f - t * (1.0f / 2.4f);
            f32 bend_w = (algo == 3 || algo == 6) ? (4.0f * absf(fractf(bend_ph) - 0.5f) - 1.0f) : sin_turns(bend_ph);
            f32 sway = (algo == 4 ? 7.5f : 14.0f) * bend_w * u_y;
            f32 vortex_x = swirl_v * u_y * (28.0f * sin_turns(u_y * 0.85f) + 10.0f * cos_turns(z * 0.24f - hoov_turn));
            f32 lake_cx = crater_x + lean_s * 24.0f * u_y + sway + vortex_x;
            f32 lake_hw = 6.0f + 86.0f * (0.24f * u_y + 0.76f * persp) + 10.0f * sub + 3.5f * beat_p;
            f32 wave_boost = surge_z < 50.0f ? exp2fx(-absf(z - surge_z) * 1.15f) * 0.42f : 0.0f;
            f32 dist_fade = sat(dy * 0.09f);
            f32 z_eff = algo == 2 ? (f32)ifloor(z * 3.2f) * (1.0f / 3.2f) : z;
            f32 z_quake = algo == 7 ? exp2fx(-absf(fractf(z * 0.55f) - 0.5f) * 16.0f) * sat(dy * 0.04f) * (0.35f + 0.25f * beat_p) : 0.0f;

            if ((y & 7) == 0)
                G_POLL();

            for (x = 0; x < FB_W; x++) {
                f32 fx = (f32)x;
                f32 dx_norm = absf(fx - lake_cx) / maxf(lake_hw, 1.0f);
                f32 out = 0.0f;

                if (dx_norm < 1.0f) {
                    f32 bank_dist = (1.0f - dx_norm) * lake_hw;
                    f32 bank_rim = exp2fx(-bank_dist * (0.24f + 0.20f * (1.0f - u_y)));
                    f32 px = (fx - lake_cx) / maxf(lake_hw, 12.0f);
                    f32 flow_z = z_eff * (0.72f + 0.28f * fold) - flow_dist * 0.85f;
                    f32 warp = 0.42f * sin_turns(px * (0.85f + 0.45f * fold) + flow_z * 0.14f);
                    f32 rib1 = 0.5f + 0.5f * cos_turns(px * (2.2f + 1.4f * fold) + warp - flow_z * 0.26f);
                    f32 rib2 = 0.5f + 0.5f * sin_turns(flow_z * 0.42f + 0.65f * sin_turns(px * 1.15f + flow_z * 0.10f));
                    f32 filament;
                    f32 center_heat;
                    f32 magma;
                    if (algo == 1)
                        rib1 = 1.0f - absf(2.0f * rib1 - 1.0f);
                    else if (algo == 6)
                        rib1 = exp2fx(-absf(rib1 - 0.5f) * 7.5f);
                    else if (algo == 2)
                        rib1 = rib1 > 0.52f ? 0.92f : 0.28f;
                    filament = rib1 * rib1 * (0.38f + 0.62f * rib2);
                    if (algo == 5)
                        filament *= (0.30f + 0.90f * dx_norm * dx_norm);
                    center_heat = exp2fx(-absf(px) * (2.8f - 1.2f * sub)) * (0.24f + 0.22f * lev_s + 0.16f * beat_p);
                    magma = 0.07f + (0.78f + 0.22f * lev_s) * filament + center_heat + wave_boost;
                    out = sat((magma + 0.86f * bank_rim) * (0.36f + 0.64f * dist_fade) * basin_dim);
                } else {
                    f32 bank_d = (dx_norm - 1.0f) * lake_hw;
                    f32 scale_b = 0.30f + 0.90f * persp;
                    f32 glow = (0.36f + 0.18f * lev_s + wave_boost * 0.4f) * exp2fx(-bank_d * (0.24f / scale_b));
                    f32 ledge1 = exp2fx(-absf(bank_d - 11.0f * scale_b) * (1.25f / scale_b)) * 0.42f * (0.35f + 0.65f * persp);
                    f32 ledge2 = exp2fx(-absf(bank_d - 26.0f * scale_b) * (1.10f / scale_b)) * 0.28f * persp;
                    f32 ledge3 = exp2fx(-absf(bank_d - 44.0f * scale_b) * (1.00f / scale_b)) * 0.16f * persp;
                    f32 fissure = (0.5f + 0.5f * sin_turns(z * 0.55f + bank_d * 0.04f));
                    f32 rock_rim = (ledge1 + ledge2 + ledge3) * (0.68f + 0.32f * fissure);
                    out = sat((glow + rock_rim + z_quake) * dist_fade * basin_dim);
                }
                {
                    int q = (int)(out * 255.0f * dim_g + 0.5f);
                    if (q > g_fb[y * FB_W + x])
                        g_fb[y * FB_W + x] = (uint8_t)(q > 255 ? 255 : q);
                }
            }
        }
    }

    g_mode(G_MAX);
    {
        f32 lb[34], rb[34];
        for (i = 0; i <= 16; i++) {
            f32 u = (f32)i / 16.0f;
            f32 yy = hz_y + 2.0f + (239.0f - (hz_y + 2.0f)) * u * u;
            f32 uy = (yy - hz_y) / (240.0f - hz_y);
            f32 pr = sqrtfx(uy);
            f32 z = 84.0f / maxf(2.6f, (yy - hz_y) + 3.2f);
            f32 bend_ph = uy * 0.62f - t * (1.0f / 2.4f);
            f32 bend_w = (algo == 3 || algo == 6) ? (4.0f * absf(fractf(bend_ph) - 0.5f) - 1.0f) : sin_turns(bend_ph);
            f32 sw = (algo == 4 ? 7.5f : 14.0f) * bend_w * uy;
            f32 vx = swirl_v * uy * (28.0f * sin_turns(uy * 0.85f) + 10.0f * cos_turns(z * 0.24f - hoov_turn));
            f32 rcx = crater_x + lean_s * 24.0f * uy + sw + vx;
            f32 rhw = 6.0f + 86.0f * (0.24f * uy + 0.76f * pr) + 10.0f * sub + 3.5f * beat_p;
            lb[i * 2 + 0] = rcx - rhw; lb[i * 2 + 1] = yy;
            rb[i * 2 + 0] = rcx + rhw; rb[i * 2 + 1] = yy;
        }
        g_poly(lb, 17, 0, 1.7f, 0.92f);
        g_poly(rb, 17, 0, 1.7f, 0.92f);
    }

    /* 5. Dynamic Shifting, Braided & Pulsing Volcanic Mountain Lava Flows */
    draw_volcano_lava_system(lv_cx + 1.5f, lv_lip_y + 0.5f, 92.0f + lean_s * 7.0f, hz_y + 14.0f, 1.0f,
                             flow_dist, sat(peak_L + super_plume * 0.5f), fold, heat, beat_p, 0.0f);
    draw_volcano_lava_system(rv_cx - 1.5f, rv_lip_y + 0.5f, 148.0f + lean_s * 7.0f, hz_y + 14.0f, -1.0f,
                             flow_dist, sat(peak_R + super_plume * 0.5f), fold, heat, beat_p, 0.42f);

    g_mode(G_ADD);
    g_glow(crater_x, hz_y + 6.0f, 34.0f + 12.0f * heat, 0.24f + 0.16f * lev_s + 0.14f * sat(erupt_glow));

    /* 6. Crisp Expanding Perspective Magma Shock-Ripples */
    g_mode(G_MAX);
    for (i = 0; i < NRIPPLE; i++) {
        f32 u, sc, rx, ry, ra;
        if (!ripples[i].on) continue;
        u = ease_out(ripples[i].t);
        sc = ripples[i].scale;
        rx = (16.0f + u * 68.0f) * sc;
        ry = (5.0f + u * 22.0f) * sc;
        ra = (1.0f - ripples[i].t) * ripples[i].str * 0.78f;
        g_ellipse(ripples[i].x, ripples[i].y, rx, ry, 2.0f + (1.0f - u) * 1.2f, ra);
    }

    /* 7. Supervolcano Ballistic Magma Bombs & Foreground Basin Splash Crowns */
    for (i = 0; i < NBOMB; i++) {
        f32 u, u_prev, px, py, tx, ty, r;
        if (!bombs[i].on) continue;
        bombs[i].t += dt;
        u = bombs[i].t / bombs[i].dur;
        if (u >= 1.0f) {
            if (!bombs[i].hit) {
                f32 sc = 0.85f + 0.75f * sat((bombs[i].y1 - 95.0f) / 135.0f);
                bombs[i].hit = 1;
                spawn_ripple(bombs[i].x1, bombs[i].y1, 1.0f, sc);
                splashes[splash_cur].x = bombs[i].x1;
                splashes[splash_cur].y = bombs[i].y1;
                splashes[splash_cur].life = 0.0f;
                splashes[splash_cur].max_life = 0.30f;
                splashes[splash_cur].on = 1;
                splash_cur = (uint8_t)((splash_cur + 1u) % NSPLASH);
            }
            bombs[i].on = 0;
            continue;
        }
        u_prev = maxf(0.0f, u - 0.14f);
        px = lerpf(bombs[i].x0, bombs[i].x1, u);
        py = lerpf(bombs[i].y0, bombs[i].y1, u) - 4.0f * bombs[i].arc_h * u * (1.0f - u);
        tx = lerpf(bombs[i].x0, bombs[i].x1, u_prev);
        ty = lerpf(bombs[i].y0, bombs[i].y1, u_prev) - 4.0f * bombs[i].arc_h * u_prev * (1.0f - u_prev);
        r = 2.2f + 1.6f * u;
        g_mode(G_ADD);
        g_glow(px, py, 9.0f + 5.0f * u, 0.36f);
        g_mode(G_MAX);
        g_beam(px, py, tx, ty, r * 1.35f, 0.5f, 0.98f, 0.0f, 0.20f);
        g_disc(px, py, r, 1.0f);
    }

    for (i = 0; i < NSPLASH; i++) {
        f32 u, fade, h;
        if (!splashes[i].on) continue;
        splashes[i].life += dt;
        if (splashes[i].life >= splashes[i].max_life) {
            splashes[i].on = 0;
            continue;
        }
        u = splashes[i].life / splashes[i].max_life;
        fade = 1.0f - u;
        h = 18.0f + 26.0f * ease_out(u);
        g_mode(G_ADD);
        g_glow(splashes[i].x, splashes[i].y, 16.0f * fade + 6.0f, 0.42f * fade);
        g_mode(G_MAX);
        g_beam(splashes[i].x, splashes[i].y, splashes[i].x, splashes[i].y - h, 3.2f * fade + 1.0f, 0.8f, 0.98f * fade, 0.15f, 0.20f);
        g_beam(splashes[i].x, splashes[i].y, splashes[i].x - 16.0f * u, splashes[i].y - h * 0.62f, 2.2f * fade, 0.5f, 0.90f * fade, 0.0f, 0.20f);
        g_beam(splashes[i].x, splashes[i].y, splashes[i].x + 16.0f * u, splashes[i].y - h * 0.62f, 2.2f * fade, 0.5f, 0.90f * fade, 0.0f, 0.20f);
    }

    g_origin(0.0f, 0.0f);
    g_dim(ui_dim);
}

const InstDef inst_lava = {
    "LAVA",
    {255, 72, 168},
    {"FOLD", "HEAT", "LEAN", "SUB"},
    {"MOLTEN SUB", "FOLD ACID", "CRUSH SQR", "BASS GROWL", "BUZZ REED", "HOLLOW SUB", "SHRED BASS", "WOBBLE SUB", "HOOVER 666"},
    {{35, 50, 0, 30}, 0, {0, 55, 80, 30}, {0, 55, 0, 0}, {0, 3, 10, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    lava_block, lava_note, lava_render, lava_post, lava_draw,
};
