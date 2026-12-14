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

static void lava_block(const Blk *b)
{
    V.algo = b->algo;
    V.fold = 0.8f + b->k[0] * b->k[0] * 9.0f;
    V.cut = 90.0f * exp2fx(b->k[1] * 6.6f);
    V.lean = b->k[2];
    V.sub = b->k[3];
    wob_ph = fractf(wob_ph + b->bpm * (1.0f / 60.0f) * b->step);      /* QUAKE wobbles in time */
    V.wob = 0.5f - 0.5f * tsin(wob_ph + 0.25f);
    pwm_ph = fractf(pwm_ph + 0.43f * b->step);   /* HOOVER's sweep: slow, and not in time */
    V.pwm = 0.5f + (0.08f + 0.34f * b->k[0]) * tsin(pwm_ph);
}

static void lava_note(Voice *v, const Blk *b)
{
    (void)b;
    if (!v->u[0]) v->u[0] = 0x1A7A1A7Au + v->idx * 2221u;
    if (v->env < 0.001f) {
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
        v->ph[0] = 0.0f;
        v->ph[1] = 0.25f;
        v->ph[2] = v->r1;
    }
}

static inline f32 fold_sin(f32 x) { return tsin(x * 0.25f); }
static inline f32 fold_tri(f32 x) { return 4.0f * absf(fractf(x * 0.25f + 0.25f) - 0.5f) - 1.0f; }

static void lava_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf f;
    int algo = V.algo, i;
    f32 pitch = v->pitch + b->bend - 12.0f - (algo == 7 ? 12.0f : 0.0f);
    f32 d = minf(mtof(pitch) * b->isr, 0.3f), d2 = d * 1.0065f, dsub = d * 0.5f, g = V.fold, bias = V.lean * 0.9f;
    f32 q = 0.8f, oct = 2.6f * exp2fx(-v->age * 6.0f) + (pitch - 36.0f) * (1.0f / 24.0f), sub = V.sub * 0.9f, pa = v->ph[0], pb = v->ph[1], pc = v->ph[2];
    f32 gdyn = g * (0.55f + 0.45f * exp2fx(-v->age * 2.5f)), hp = 0.0f, norm;

    /* (the higher the note, the fewer the folds: up there every fold is partials past what the rate holds,
     * a fizz and not a bass) */
    gdyn *= clampf(exp2fx((36.0f - pitch) * (1.0f / 36.0f)), 0.45f, 1.0f);

    switch (algo) {
    case 1: q = 5.5f; oct = 3.6f * exp2fx(-v->age * 9.0f); gdyn *= 0.6f; break;          /* ACID */
    case 3: q = 2.2f; oct += 0.9f * tsin(v->age * 2.7f + v->r1); break;                  /* GROWL */
    case 4: q = 1.4f; break;                                                             /* REED */
    case 8: q = 1.1f; oct = 0.8f + 1.6f * exp2fx(-v->age * 3.0f) + (pitch - 36.0f) * (1.0f / 30.0f);   /* HOOVER */
        pitch -= 7.0f * exp2fx(-v->age * 14.0f);                                         /* the swoop up into the note */
        d = minf(mtof(pitch) * b->isr, 0.3f);
        d2 = d * (1.0f + 0.004f + 0.022f * V.lean);
        bias = 0.0f;
        break;
    case 6: hp = 0.5f; gdyn *= 1.5f; oct += 1.0f; break;                                 /* SHRED */
    case 7: q = 2.6f; oct = -1.0f + 3.4f * V.wob; break;                                 /* QUAKE */
    default: break;
    }
    svf_set(&f, V.cut * exp2fx(oct), q, b->isr);
    norm = 0.75f / (1.0f + 0.25f * absf(bias));

    for (i = 0; i < n; i++) {
        f32 x, lo, bp, s = tsin(pc);
        switch (algo) {
        default: x = fold_sin(tsin(pa) * gdyn + bias); break;                            /* MOLTEN: a sine, folded */
        case 1: x = fold_sin(saw_bl(pa, d) * gdyn + bias); break;                        /* ACID: a saw, squelched */
        case 2: x = fold_tri(pulse_bl(pa, d, 0.5f - 0.38f * V.lean) * 0.6f * gdyn + tsin(pa) * gdyn * 0.5f); break;   /* SQUARE */
        case 3: x = fold_sin((saw_bl(pa, d) + saw_bl(pb, d2)) * 0.5f * gdyn + bias); break;                           /* GROWL */
        case 4: x = fold_tri((4.0f * absf(pa - 0.5f) - 1.0f) * gdyn + bias); break;      /* REED: a triangle, folded square */
        case 5: x = fold_sin(tsin(pa + 0.35f * V.fold * 0.2f * s) * gdyn * 0.8f + bias); break;                       /* HOLLOW */
        case 8: {                                                                        /* HOOVER: two PWM saws */
            f32 qa = pa + V.pwm, qb = pb + (1.0f - V.pwm);
            if (qa >= 1.0f) qa -= 1.0f;
            if (qb >= 1.0f) qb -= 1.0f;
            x = (saw_bl(pa, d) + saw_bl(qa, d) + saw_bl(pb, d2) + saw_bl(qb, d2)) * 0.25f;
            x = fold_sin(x * (1.0f + 0.08f * V.fold));
            break;
        }
        case 6: x = fold_tri(fold_sin(saw_bl(pa, d) * gdyn + bias) * 2.2f); break;       /* SHRED: folded twice */
        case 7: x = fold_sin(tsin(pa) * gdyn + bias) + 0.5f * s; break;                  /* QUAKE */
        }
        SVF_TICK(f, &v->s[0], x, lo, bp);
        x = lo - hp * (lo - (x - lo - bp * f.k)) * 0.5f;
        v->s[2] += (x - v->s[2]) * 0.0006f;                                              /* the lean leaves a DC offset: take it out */
        out[i] = (x - v->s[2]) * norm + sub * s;
        pa += d; if (pa >= 1.0f) pa -= 1.0f;
        pb += d2; if (pb >= 1.0f) pb -= 1.0f;
        pc += dsub; if (pc >= 1.0f) pc -= 1.0f;
    }
    v->ph[0] = pa; v->ph[1] = pb; v->ph[2] = pc;
}

/* ---- picture: 3D Perspective Molten Caldera River & Twin Distant Volcanoes ------------- */
#define LAVA_HZ 90.0f
#define NEMBER 28
#define NGEYSER 6

static struct {
    f32 x, y, vx, vy, r, life, max_life;
    uint8_t on;
} embers[NEMBER];

static struct {
    f32 x, h, hv, w;
} geysers[NGEYSER];

static f32 flow_dist, lean_s, surge_z, erupt_glow, erupt_v;
static f32 peak_L, peak_Lv, peak_R, peak_Rv, lev_s, hoov_turn, quake_y, quake_yv;
static uint32_t seen_s[NVOICE];
static uint8_t ember_cur, geyser_cur;

static inline f32 sminf(f32 a, f32 b, f32 k)
{
    f32 h = sat(0.5f + 0.5f * (b - a) / k);
    return lerpf(b, a, h) - k * h * (1.0f - h);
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

/* Molten fountain plume erupting from a distant volcano crater */
static APART void draw_crater_plume(f32 cx, f32 cy, f32 h_base, f32 heat, f32 lean, f32 algo_swirl, int algo)
{
    f32 h = clampf(h_base, 6.0f, cy - 4.0f);
    f32 tx = cx + lean * h * 0.24f + algo_swirl * 8.0f;
    f32 ty = cy - h;
    f32 a = sat(h * 0.036f);
    f32 w = (algo == 4 ? 1.8f : 2.6f) + 1.4f * heat;
    g_mode(G_ADD);
    g_glow(cx, cy - 2.0f, 34.0f + 18.0f * heat + 10.0f * a, 0.24f + 0.26f * a);
    g_beam(cx, cy + 2.0f, tx, ty, w * 2.1f, 1.0f, 0.56f * a, 0.04f, 0.85f);
    g_beam(cx, cy + 1.0f, lerpf(cx, tx, 0.88f), lerpf(cy, ty, 0.88f),
           w * 0.82f, 0.6f, 0.96f * a, 0.40f * a, 0.18f);
    g_disc(tx, ty + 1.2f, 1.4f + 0.7f * heat, 0.88f * a);
}

/* Glowing braided lava stream spilling from a distant volcano crater down its dark slope to the canyon */
static APART void draw_slope_lava(f32 x0, f32 y0, f32 x1, f32 y1, f32 flow, f32 erupt, f32 fold, f32 heat, f32 phase, int algo)
{
    f32 px = x0, py = y0;
    int s;
    g_mode(G_ADD);
    g_glow(x0, y0, 12.0f + 6.0f * erupt, 0.34f + 0.26f * erupt);

    for (s = 1; s <= 8; s++) {
        f32 u = (f32)s * 0.125f;
        f32 bend = u * (0.68f + 0.32f * u);
        f32 wig = sin_turns(u * (1.25f + 0.55f * fold) - flow * 0.44f + phase);
        f32 nx = lerpf(x0, x1, bend) + wig * (2.0f + 1.8f * heat) * sin_turns(u * 0.5f);
        f32 ny = lerpf(y0, y1, u);
        f32 pulse = 0.5f + 0.5f * sin_turns(u * 1.8f - flow * 0.75f + phase);
        f32 w = (1.5f + 1.4f * u) * (0.82f + 0.42f * heat + 0.26f * erupt);
        f32 core_a = sat(0.68f + 0.22f * pulse + 0.16f * erupt);
        if (algo == 2)
            nx = (f32)(ifloor(nx * 0.5f + 0.5f) * 2);
        else if (algo == 6)
            nx += ((s & 1) ? 1.8f : -1.8f);
        g_mode(G_ADD);
        g_beam(px, py, nx, ny, w * 2.2f, w * 2.4f, 0.20f + 0.14f * erupt, 0.16f + 0.12f * erupt, 0.88f);
        g_mode(G_MAX);
        g_beam(px, py, nx, ny, w * 0.90f, w * 1.00f, core_a, core_a, 0.20f);
        px = nx;
        py = ny;
    }
}

static SMALL APART void lava_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 fold = vis->k[0], heat = vis->k[1], lean = vis->k[2], sub = vis->k[3];
    f32 mt = smooth01(vis->algo_t), dim_tr = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    f32 crater_x, lv_cx, rv_cx, lv_h, rv_h, lv_lip_y, rv_lip_y, lv_foot_x, rv_foot_x, hz_y;
    f32 ui_dim, dim_g, swirl_v;
    int i, x, y, dim256;

    /* Probe g_dim() once at (0,0) so both direct g_fb writes and algo fades preserve UI dimming */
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
            geysers[i].w = 4.0f;
        }
        for (i = 0; i < NVOICE; i++) seen_s[i] = vis->v[i].serial;
        flow_dist = lev_s = hoov_turn = quake_y = quake_yv = 0.0f;
        lean_s = lean;
        surge_z = 99.0f;
        erupt_glow = erupt_v = peak_L = peak_Lv = peak_R = peak_Rv = 0.0f;
        ember_cur = geyser_cur = 0;
    }

    lev_s += (sat(vis->level * 2.6f) - lev_s) * minf(1.0f, dt * 7.0f);
    lean_s += (lean - lean_s) * minf(1.0f, dt * 5.0f);
    flow_dist += dt * (0.95f + 2.4f * heat + 0.65f * lev_s);
    hoov_turn = fractf(hoov_turn + dt * (0.10f + 0.38f * fold + 0.25f * lev_s));
    crater_x = 120.0f + lean_s * 18.0f;
    lv_cx = 42.0f + lean_s * 6.0f;
    rv_cx = 198.0f + lean_s * 6.0f;
    swirl_v = algo == 8 ? (0.45f + 0.55f * fold) * sin_turns(hoov_turn) : 0.0f;

    /* Note hits launch towering geysers & sparks from the central caldera AND both distant volcanoes */
    for (i = 0; i < NVOICE; i++) {
        const VVoice *v = &vis->v[i];
        if (v->serial != seen_s[i]) {
            f32 vel_n = (f32)v->vel * (1.0f / 127.0f);
            f32 pitch_u = clampf((v->pitch - 40.0f) * (1.0f / 40.0f), -1.0f, 1.0f);
            int k, ne = 4 + (int)(heat * 4.0f);
            seen_s[i] = v->serial;

            geysers[geyser_cur].x = crater_x + pitch_u * 16.0f;
            geysers[geyser_cur].hv += 340.0f + 190.0f * vel_n + 65.0f * heat;
            geysers[geyser_cur].w = 4.4f + 3.4f * vel_n;
            geyser_cur = (uint8_t)((geyser_cur + 1u) % NGEYSER);

            erupt_v += 4.2f;
            peak_Lv += 6.5f + 5.5f * vel_n + (pitch_u < 0.0f ? -pitch_u * 6.0f : 1.0f);
            peak_Rv += 6.5f + 5.5f * vel_n + (pitch_u > 0.0f ? pitch_u * 6.0f : 1.0f);
            if (algo == 7)
                quake_yv += 42.0f * vel_n + 18.0f;
            surge_z = 13.0f;

            for (k = 0; k < ne; k++) {
                f32 sx = rng_s(vis->rng), spd = rng_f(vis->rng);
                spawn_ember(crater_x + pitch_u * 12.0f + sx * 10.0f, LAVA_HZ - 3.0f,
                            sx * (26.0f + 30.0f * heat) + lean_s * 24.0f,
                            -(60.0f + 88.0f * vel_n + 44.0f * spd),
                            1.1f + 1.3f * spd, 0.72f + 0.52f * spd);
            }
            /* Ballistic sparks from BOTH distant volcano craters */
            for (k = 0; k < 2; k++) {
                f32 sxL = rng_s(vis->rng), sxR = rng_s(vis->rng);
                spawn_ember(lv_cx + sxL * 4.0f, LAVA_HZ - 44.0f,
                            sxL * 20.0f + lean_s * 16.0f, -(32.0f + 46.0f * vel_n),
                            0.9f + 0.9f * rng_f(vis->rng), 0.65f + 0.35f * rng_f(vis->rng));
                spawn_ember(rv_cx + sxR * 4.0f, LAVA_HZ - 42.0f,
                            sxR * 20.0f + lean_s * 16.0f, -(32.0f + 46.0f * vel_n),
                            0.9f + 0.9f * rng_f(vis->rng), 0.65f + 0.35f * rng_f(vis->rng));
            }
        }
    }

    if (rng_f(vis->rng) < 0.28f + 0.45f * heat) {
        f32 which = rng_f(vis->rng);
        f32 sx = rng_s(vis->rng);
        f32 ex = which < 0.52f ? crater_x + sx * 11.0f : (which < 0.76f ? lv_cx + sx * 3.5f : rv_cx + sx * 3.5f);
        f32 ey = which < 0.52f ? LAVA_HZ - 2.0f : (which < 0.76f ? LAVA_HZ - 44.0f : LAVA_HZ - 42.0f);
        spawn_ember(ex, ey, sx * 14.0f + lean_s * 14.0f, -(30.0f + 38.0f * heat),
                    0.85f + 0.85f * rng_f(vis->rng), 0.62f + 0.38f * rng_f(vis->rng));
    }

    for (i = 0; i < NGEYSER; i++) {
        spring(&geysers[i].h, &geysers[i].hv, 0.0f, 3.8f, dt);
        if (geysers[i].h < 0.0f) { geysers[i].h = 0.0f; geysers[i].hv = 0.0f; }
    }
    spring_z(&erupt_glow, &erupt_v, 0.0f, 12.0f, 0.45f, dt);
    spring_z(&peak_L, &peak_Lv, 0.0f, 9.0f, 0.42f, dt);
    spring_z(&peak_R, &peak_Rv, 0.0f, 9.0f, 0.42f, dt);
    spring_z(&quake_y, &quake_yv, 0.0f, 22.0f, 0.34f, dt);
    if (surge_z < 50.0f) {
        surge_z -= dt * (6.8f + 5.0f * heat);
        if (surge_z < 0.4f) surge_z = 99.0f;
    }

    hz_y = LAVA_HZ + (algo == 7 ? clampf(quake_y * 0.20f + beat_p * 2.5f, -4.0f, 5.0f) : 0.0f);
    lv_h = 48.0f + (algo == 7 ? beat_p * 4.0f : 0.0f);
    rv_h = 46.0f + (algo == 7 ? beat_p * 4.0f : 0.0f);
    lv_lip_y = hz_y - (lv_h - 4.5f);
    rv_lip_y = hz_y - (rv_h - 4.5f);
    lv_foot_x = 76.0f + lean_s * 10.0f;
    rv_foot_x = 164.0f + lean_s * 10.0f;

    g_dim(dim_g);

    /* ---- 1. Subterranean Caldera Glow, Twin-Volcano Crater Fountains & Ballistic Embers ---- */
    g_mode(G_ADD);
    g_glow(crater_x, hz_y - 2.0f, 76.0f + 28.0f * lev_s + 22.0f * maxf(0.0f, erupt_glow),
           0.32f + 0.24f * lev_s + 0.14f * beat_p + 0.20f * sat(erupt_glow));

    /* Twin distant volcano simmering + erupting crater fountains */
    {
        f32 base_fh = 9.0f + 13.0f * heat + 6.0f * lev_s + 5.0f * beat_p;
        f32 waveL = 3.5f * sin_turns(flow_dist * 0.65f);
        f32 waveR = 3.5f * sin_turns(flow_dist * 0.65f + 0.38f);
        draw_crater_plume(lv_cx, lv_lip_y + 1.0f, base_fh + waveL + maxf(0.0f, peak_L) * 14.0f, heat, lean_s, swirl_v, algo);
        draw_crater_plume(rv_cx, rv_lip_y + 1.0f, base_fh + waveR + maxf(0.0f, peak_R) * 14.0f, heat, lean_s, swirl_v, algo);
    }

    for (i = 0; i < NGEYSER; i++) {
        if (geysers[i].h > 3.0f) {
            f32 gh = minf(geysers[i].h, hz_y - 6.0f);
            f32 gx = geysers[i].x + lean_s * gh * 0.20f + swirl_v * gh * 0.18f;
            f32 gy_top = hz_y - 2.0f - gh;
            f32 a = sat(gh * 0.025f);
            g_beam(geysers[i].x, hz_y, gx, gy_top,
                   geysers[i].w * 1.8f, 1.4f, 0.52f * a, 0.05f, 0.85f);
            g_beam(geysers[i].x, hz_y, lerpf(geysers[i].x, gx, 0.90f), lerpf(hz_y, gy_top, 0.90f),
                   geysers[i].w * 0.72f, 0.8f, 0.98f * a, 0.45f * a, 0.15f);
            g_disc(gx, gy_top + 1.5f, 1.8f, 0.90f * a);
        }
    }

    /* HOLLOW (5): pulsing caldera halo rings; ACID (1): ceiling obsidian drips */
    if (algo == 5) {
        g_mode(G_MAX);
        for (i = 0; i < 3; i++) {
            f32 u = fractf(flow_dist * 0.18f + (f32)i * 0.333f);
            g_ring(crater_x + swirl_v * 10.0f, hz_y - 8.0f - u * 52.0f, 10.0f + u * 36.0f, 1.4f, (1.0f - u) * 0.65f);
        }
        g_mode(G_ADD);
    } else if (algo == 1) {
        g_mode(G_MAX);
        for (i = 0; i < 7; i++) {
            f32 dx = 18.0f + (f32)i * 34.0f + 6.0f * sin_turns(flow_dist * 0.15f + (f32)i * 0.21f);
            f32 dl = 8.0f + 16.0f * (0.5f + 0.5f * sin_turns(flow_dist * 0.32f + (f32)i * 0.37f)) * (0.5f + 0.5f * heat);
            g_beam(dx, 0.0f, dx + lean_s * 4.0f, dl, 4.2f, 1.0f, 0.88f, 0.45f, 0.25f);
            g_disc(dx + lean_s * 4.0f, dl + 1.5f, 1.8f, 0.92f);
        }
        g_mode(G_ADD);
    }

    /* Ballistic Glowing Embers & Sparks in the Dark Sky */
    for (i = 0; i < NEMBER; i++) {
        if (!embers[i].on) continue;
        embers[i].life += dt;
        if (embers[i].life >= embers[i].max_life || embers[i].y < -12.0f || embers[i].y > hz_y + 4.0f) {
            embers[i].on = 0;
            continue;
        }
        embers[i].vy += 42.0f * dt;
        embers[i].vx += (lean_s * 18.0f + swirl_v * (embers[i].x < 120.0f ? 28.0f : -28.0f)) * dt;
        embers[i].x += embers[i].vx * dt;
        embers[i].y += embers[i].vy * dt;
        {
            f32 u = embers[i].life / embers[i].max_life;
            f32 fade = 1.0f - u * u;
            f32 tx = embers[i].x - embers[i].vx * 0.055f;
            f32 ty = embers[i].y - embers[i].vy * 0.055f;
            g_beam(embers[i].x, embers[i].y, tx, ty, embers[i].r * 1.4f, 0.4f, 0.95f * fade, 0.0f, 0.3f);
            g_disc(embers[i].x, embers[i].y, embers[i].r * (0.7f + 0.3f * fade), fade);
        }
    }

    /* ---- 2. Twin Volcanic Cones & Central Caldera Ridge Silhouette + Slope Lava Streams ---- */
    {
        f32 rx[17], rh[17];
        rx[0] = -4.0f;          rh[0] = 20.0f;
        rx[1] = 16.0f;          rh[1] = 30.0f;
        rx[2] = lv_cx - 7.5f;   rh[2] = lv_h;
        rx[3] = lv_cx;          rh[3] = lv_h - 5.0f;
        rx[4] = lv_cx + 7.5f;   rh[4] = lv_h - 1.0f;
        rx[5] = 68.0f;          rh[5] = 25.0f;
        rx[6] = 92.0f;          rh[6] = 14.0f;
        rx[7] = 108.0f;         rh[7] = 3.0f;
        rx[8] = crater_x;       rh[8] = 0.0f;
        rx[9] = 132.0f;         rh[9] = 3.0f;
        rx[10] = 148.0f;        rh[10] = 14.0f;
        rx[11] = 172.0f;        rh[11] = 25.0f;
        rx[12] = rv_cx - 7.5f;  rh[12] = rv_h - 1.0f;
        rx[13] = rv_cx;         rh[13] = rv_h - 5.0f;
        rx[14] = rv_cx + 7.5f;  rh[14] = rv_h;
        rx[15] = 224.0f;        rh[15] = 29.0f;
        rx[16] = 244.0f;        rh[16] = 19.0f;

        for (i = 0; i < 17; i++) {
            if (i >= 5 && i <= 11)
                rx[i] += lean_s * (i == 8 ? 18.0f : 11.0f);
            else if (i < 2 || i > 14)
                rx[i] += lean_s * 4.0f;
            if (algo == 2 && i != 8)
                rh[i] = (f32)(ifloor(rh[i] * 0.125f + 0.5f) * 8);
            else if (algo == 6 && i != 3 && i != 8 && i != 13)
                rh[i] += (i & 1) ? 4.5f : -3.5f;
        }

        for (x = 0; x < FB_W; x++) {
            f32 fx = (f32)x;
            f32 ry = hz_y;
            for (i = 0; i < 16; i++) {
                if (fx >= rx[i] && fx <= rx[i + 1]) {
                    f32 u = (fx - rx[i]) / maxf(0.01f, rx[i + 1] - rx[i]);
                    ry = hz_y - lerpf(rh[i], rh[i + 1], u);
                    break;
                }
            }
            if (ry < hz_y - 1.0f) {
                int y0 = imax(0, ifloor(ry + 0.5f));
                int y1 = imin(FB_H, ifloor(hz_y + 0.5f));
                for (y = y0; y < y1; y++)
                    g_fb[y * FB_W + x] = 0;
            }
        }
        g_mode(G_MAX);
        for (i = 0; i < 16; i++) {
            f32 y0 = hz_y - rh[i], y1 = hz_y - rh[i + 1];
            int hot_rim = (i == 2 || i == 3 || i == 6 || i == 9 || i == 12 || i == 13);
            g_line(rx[i], y0, rx[i + 1], y1, hot_rim ? 2.0f : 1.6f, hot_rim ? 0.96f : 0.76f);
        }

        /* Molten crater glow crescents & cascades pouring down BOTH distant volcanoes */
        g_beam(lv_cx - 4.5f, lv_lip_y, lv_cx + 4.5f, lv_lip_y, 2.2f, 2.2f, 0.95f, 0.95f, 0.2f);
        g_beam(rv_cx - 4.5f, rv_lip_y, rv_cx + 4.5f, rv_lip_y, 2.2f, 2.2f, 0.95f, 0.95f, 0.2f);
        draw_slope_lava(lv_cx + 1.5f, lv_lip_y + 0.5f, lv_foot_x, hz_y + 1.5f,
                        flow_dist, sat(peak_L), fold, heat, 0.0f, algo);
        draw_slope_lava(rv_cx - 1.5f, rv_lip_y + 0.5f, rv_foot_x, hz_y + 1.5f,
                        flow_dist, sat(peak_R), fold, heat, 0.42f, algo);
        if (heat > 0.32f || peak_L > 0.25f || peak_R > 0.25f) {
            f32 oa = sat((heat - 0.22f) * 1.1f + 0.4f * maxf(peak_L, peak_R));
            g_dim(dim_g * (0.45f + 0.55f * oa));
            draw_slope_lava(lv_cx - 3.0f, lv_lip_y + 1.0f, maxf(8.0f, lv_cx - 24.0f), hz_y,
                            flow_dist * 0.85f, sat(peak_L) * 0.7f, fold * 0.7f, heat * 0.75f, 0.18f, algo);
            draw_slope_lava(rv_cx + 3.0f, rv_lip_y + 1.0f, minf(232.0f, rv_cx + 24.0f), hz_y,
                            flow_dist * 0.85f, sat(peak_R) * 0.7f, fold * 0.7f, heat * 0.75f, 0.61f, algo);
            g_dim(dim_g);
        }
    }

    /* ---- 3. 3D Perspective Merging Magma River Network & Canyon Terrain (y = hz_y..240) ---- */
    {
        int y_start = imax(0, ifloor(hz_y));
        const f32 inv_z_hz = 8.0f / 128.0f;
        const f32 inv_z_merge = 0.54f;
        f32 trib_boost_L = 1.0f + 0.22f * sat(peak_L);
        f32 trib_boost_R = 1.0f + 0.22f * sat(peak_R);

        for (y = y_start; y < FB_H; y++) {
            f32 fy = (f32)y;
            f32 dy_hz = maxf(3.0f, fy - (hz_y - 8.0f));
            f32 z = 128.0f / dy_hz;
            f32 inv_z = 1.0f / z;
            f32 curve_amp = sat((inv_z - 0.08f) * 1.4f);
            f32 bend_ph = z * 0.16f - t * (1.0f / 2.4f);
            f32 bend_w = (algo == 3 || algo == 6)
                       ? (4.0f * absf(fractf(bend_ph) - 0.5f) - 1.0f)
                       : sin_turns(bend_ph);
            f32 bend_scale = algo == 4 ? 11.0f : (algo == 6 ? 29.0f : 24.0f);
            f32 curve_x = crater_x
                        + lean_s * 34.0f * (1.0f - sat(z * 0.10f))
                        + bend_scale * bend_w * curve_amp;
            f32 hw = (16.5f + 15.0f * sub + 4.5f * beat_p) / (0.34f + 0.48f * z);
            f32 wave_boost = surge_z < 50.0f ? exp2fx(-absf(z - surge_z) * 1.4f) * 0.45f : 0.0f;
            f32 far_fade = sat(inv_z * 2.2f - 0.10f);
            f32 u_t = sat((inv_z_merge - inv_z) / (inv_z_merge - inv_z_hz));
            f32 m_t = u_t * u_t * (3.0f - 2.0f * u_t);
            f32 merge_away = maxf(0.0f, (inv_z - inv_z_merge) * 26.0f);
            f32 lx = lerpf(curve_x - hw * 0.25f, lv_foot_x, m_t)
                   - 3.5f * sin_turns(inv_z * 1.6f - flow_dist * 0.24f) * sin_turns(u_t * 0.5f);
            f32 rx = lerpf(curve_x + hw * 0.25f, rv_foot_x, m_t)
                   + 3.5f * sin_turns(inv_z * 1.6f - flow_dist * 0.24f + 0.30f) * sin_turns(u_t * 0.5f);
            f32 tw_base = (2.7f + 2.4f * heat + 1.1f * sub + 0.8f * beat_p) * (0.85f + 2.2f * inv_z);
            f32 twL = minf(hw * 0.72f, tw_base * trib_boost_L);
            f32 twR = minf(hw * 0.72f, tw_base * trib_boost_R);
            f32 vortex_x = swirl_v * curve_amp * (38.0f * sin_turns(inv_z * 0.85f) + 14.0f * cos_turns(z * 0.24f - hoov_turn));

            if ((y & 7) == 0)
                G_POLL();

            curve_x += vortex_x;
            lx += vortex_x * (1.0f - m_t * 0.6f);
            rx += vortex_x * (1.0f - m_t * 0.6f);

            for (x = 0; x < FB_W; x++) {
                f32 fx = (f32)x;
                f32 dm = absf(fx - curve_x) / maxf(hw, 1.0f);
                f32 dl = absf(fx - lx) / maxf(twL, 1.0f) + merge_away;
                f32 dr = absf(fx - rx) / maxf(twR, 1.0f) + merge_away;
                f32 d_norm = sminf(dm, sminf(dl, dr, 0.24f), 0.30f);
                f32 eff_w = (dl < dm && dl < dr) ? twL : ((dr < dm) ? twR : hw);
                f32 out = 0.0f;

                if (d_norm < 1.0f) {
                    f32 bank_dist = (1.0f - d_norm) * eff_w;
                    f32 bank_rim = exp2fx(-bank_dist * 0.42f);
                    f32 z_eff = algo == 2 ? (f32)ifloor(z * 3.2f) * (1.0f / 3.2f) : z;
                    f32 flow_z = z_eff * (0.9f + 0.4f * fold) - flow_dist;
                    f32 sym_x = (fx - curve_x) / maxf(hw, 14.0f);
                    f32 braid = 0.5f + 0.5f * sin_turns(flow_z * 0.48f + 0.65f * sin_turns(sym_x * 0.55f + 0.25f * d_norm + flow_z * 0.18f));
                    f32 braid2 = 0.5f + 0.5f * cos_turns(sym_x * (algo == 4 ? 2.0f + 2.6f * fold : 1.4f + 1.8f * fold) + flow_z * 0.35f);
                    f32 magma_vein;
                    f32 core;

                    if (algo == 1)
                        braid = 1.0f - absf(2.0f * braid - 1.0f);
                    else if (algo == 6)
                        braid = exp2fx(-absf(braid - 0.5f) * 8.0f);
                    else if (algo == 2)
                        braid = braid > 0.52f ? 0.92f : 0.28f;

                    magma_vein = braid * braid * (0.45f + 0.55f * braid2);
                    if (algo == 5)
                        magma_vein *= (0.28f + 0.95f * d_norm * d_norm);
                    core = (algo == 5 ? 0.14f : 0.26f) + (0.68f + 0.25f * lev_s) * magma_vein + wave_boost;
                    out = sat((core + 0.72f * bank_rim) * sat(2.2f * inv_z + 0.52f));
                } else {
                    f32 bank_d = (d_norm - 1.0f) * eff_w;
                    f32 scale_x = maxf(inv_z, 0.34f);
                    f32 bank_glow = (0.30f + 0.18f * lev_s + wave_boost * 0.6f) * exp2fx(-bank_d * (0.14f / scale_x));
                    f32 ter_arg = bank_d * (0.042f / scale_x) + 0.18f * sin_turns(z * 0.28f);
                    f32 terrace = fractf(algo == 6 ? ter_arg * 1.4f + 0.12f * absf(fractf(z) - 0.5f) : ter_arg);
                    f32 ridge_line = exp2fx(-absf(terrace - 0.5f) * 26.0f) * far_fade * (algo == 6 ? 0.58f : 0.40f);
                    f32 z_str = algo == 7 ? (0.65f + 0.32f * beat_p + 0.22f * sat(erupt_glow)) : 0.15f;
                    f32 z_line = exp2fx(-absf(fractf(z * 0.55f) - 0.5f) * (algo == 7 ? 15.0f : 24.0f)) * far_fade * z_str;
                    out = sat((bank_glow + ridge_line + z_line) * sat((fy - hz_y + 2.0f) * 0.22f));
                }

                {
                    int q = (int)(out * 255.0f * dim_g + 0.5f);
                    if (q > g_fb[y * FB_W + x])
                        g_fb[y * FB_W + x] = (uint8_t)(q > 255 ? 255 : q);
                }
            }
        }
    }

    /* Crisp perspective foreground river bank highlight lines below the tributary confluence */
    g_mode(G_MAX);
    for (i = 0; i < 8; i++) {
        f32 u0 = 0.56f + 0.44f * ((f32)i / 8.0f), u1 = 0.56f + 0.44f * ((f32)(i + 1) / 8.0f);
        f32 y0 = hz_y + (240.0f - hz_y) * u0 * u0;
        f32 y1 = hz_y + (240.0f - hz_y) * u1 * u1;
        f32 z0 = 128.0f / maxf(3.0f, y0 - (hz_y - 8.0f));
        f32 z1 = 128.0f / maxf(3.0f, y1 - (hz_y - 8.0f));
        f32 ca0 = sat((1.0f / z0 - 0.08f) * 1.4f), ca1 = sat((1.0f / z1 - 0.08f) * 1.4f);
        f32 b0 = (algo == 3 || algo == 6) ? (4.0f * absf(fractf(z0 * 0.16f - t * (1.0f / 2.4f)) - 0.5f) - 1.0f) : sin_turns(z0 * 0.16f - t * (1.0f / 2.4f));
        f32 b1 = (algo == 3 || algo == 6) ? (4.0f * absf(fractf(z1 * 0.16f - t * (1.0f / 2.4f)) - 0.5f) - 1.0f) : sin_turns(z1 * 0.16f - t * (1.0f / 2.4f));
        f32 bs = algo == 4 ? 11.0f : (algo == 6 ? 29.0f : 24.0f);
        f32 vx0 = swirl_v * ca0 * (38.0f * sin_turns((1.0f / z0) * 0.85f) + 14.0f * cos_turns(z0 * 0.24f - hoov_turn));
        f32 vx1 = swirl_v * ca1 * (38.0f * sin_turns((1.0f / z1) * 0.85f) + 14.0f * cos_turns(z1 * 0.24f - hoov_turn));
        f32 cx0 = crater_x + lean_s * 34.0f * (1.0f - sat(z0 * 0.10f)) + bs * b0 * ca0 + vx0;
        f32 cx1 = crater_x + lean_s * 34.0f * (1.0f - sat(z1 * 0.10f)) + bs * b1 * ca1 + vx1;
        f32 hw0 = (16.5f + 15.0f * sub + 4.5f * beat_p) / (0.34f + 0.48f * z0);
        f32 hw1 = (16.5f + 15.0f * sub + 4.5f * beat_p) / (0.34f + 0.48f * z1);
        g_line(cx0 - hw0, y0, cx1 - hw1, y1, 1.4f + 0.8f * u1, 0.88f);
        g_line(cx0 + hw0, y0, cx1 + hw1, y1, 1.4f + 0.8f * u1, 0.88f);
    }
    g_dim(ui_dim);
}

const InstDef inst_lava = {
    "LAVA",
    {255, 72, 168},
    {"FOLD", "HEAT", "LEAN", "SUB"},
    {"MOLTEN", "ACID", "SQUARE", "GROWL", "REED", "HOLLOW", "SHRED", "QUAKE", "HOOVER"},
    {{35, 50, 0, 30}, 0, {0, 55, 80, 30}, {0, 55, 0, 0}, {0, 3, 10, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    lava_block, lava_note, lava_render, 0, lava_draw,
};
