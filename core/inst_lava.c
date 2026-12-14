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

/* ---- picture: Dark-Rave Ferrofluid Summoning Circle ------------------------------------- */
static uint32_t seen_s[NVOICE], bolt_seed = 1;
static f32 boil, lev_s, lean_s, pulse_pop, pulse_popv, bolt_t;

static f32 lava_hash(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static APART void lava_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 amp, int segs, f32 w, f32 a, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0, len = sqrtfx(dx * dx + dy * dy);
    f32 nx = len > 0.1f ? -dy / len : 0.0f, ny = len > 0.1f ? dx / len : 0.0f;
    f32 px = x0, py = y0;
    int i;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 off = (i < segs) ? (lava_hash(seed + (uint32_t)i * 29u) * 2.0f - 1.0f) * amp : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py, qx, qy, w, a);
        px = qx; py = qy;
    }
}

static APART void draw_ferro_ring(f32 r_base, f32 spike_amp, f32 lean, f32 phase, f32 harm, int algo, f32 w, f32 a, int pts_n)
{
    f32 xy[96 * 2];
    int i;
    if (pts_n > 96) pts_n = 96;
    for (i = 0; i < pts_n; i++) {
        f32 th = (f32)i / (f32)pts_n;
        f32 f1 = absf(sin_turns(th * harm + phase));
        f32 f2 = sin_turns(th * 3.0f - phase * 0.55f);
        f32 sp = (algo == 2) ? (f1 < 0.5f ? 1.0f : 0.0f) : (1.0f - f1);     /* SQUARE: stepped teeth */
        f32 r = r_base + spike_amp * sp + 6.0f * f2;
        f32 ang = th + (algo == 8 ? 0.08f * sin_turns(th * 2.0f + phase * 1.4f) : 0.0f); /* HOOVER vortex */
        f32 x = 120.0f + r * cos_turns(ang);
        f32 y = 128.0f + r * sin_turns(ang);
        if (algo == 7) x += 5.0f * sin_turns(y * 0.04f + phase * 2.0f);     /* QUAKE seismic shear */
        x += (y - 128.0f) * lean;
        xy[i * 2 + 0] = x;
        xy[i * 2 + 1] = y;
    }
    g_poly(xy, pts_n, 1, w, a);
}

static SMALL APART void lava_draw(const Vis *vis)
{
    const f32 cx = 120.0f, cy = 128.0f;
    f32 dt = vis->dt, fold = vis->k[0], heat = vis->k[1], lean = (vis->k[2] - 0.5f) * 0.55f, sub = vis->k[3];
    f32 mt = smooth01(vis->algo_t), dim = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    int i, k, algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    int n_on = 0;

    if (vis->fresh) {
        for (i = 0; i < NVOICE; i++)
            seen_s[i] = vis->v[i].serial;
        lev_s = 0.0f;
        lean_s = lean;
        pulse_pop = pulse_popv = 0.0f;
    }
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != seen_s[i]) {
            seen_s[i] = vis->v[i].serial;
            pulse_popv += 8.0f + 10.0f * fold;
        }
        if (vis->v[i].on)
            n_on++;
    }
    spring_z(&pulse_pop, &pulse_popv, 0.0f, 20.0f, 0.28f, dt);
    lev_s += (minf(1.0f, vis->level * 3.2f) - lev_s) * minf(1.0f, dt * 8.0f);
    lean_s += (lean - lean_s) * minf(1.0f, dt * 7.0f);
    boil = fractf(boil + dt * (0.09f + 0.42f * heat + 0.28f * lev_s));
    bolt_t += dt;
    if (bolt_t > 0.07f) {
        bolt_t = 0.0f;
        bolt_seed = rng_next(vis->rng) | 1u;
    }

    /* Occult containment circle + 12 harmonic dial ticks */
    {
        f32 cr = 78.0f + 3.0f * sub * lev_s + 2.0f * beat_p;
        g_ring(cx, cy, cr, 1.8f, (0.72f + 0.24f * lev_s) * dim);
        g_ring(cx, cy, cr + 7.0f, 1.0f, (0.24f + 0.16f * sub) * dim);
        for (k = 0; k < 12; k++) {
            f32 ang = (f32)k / 12.0f + (algo == 8 ? boil * 0.25f : 0.0f);
            f32 r0 = (k % 3 == 0) ? cr - 6.0f : cr - 2.0f;
            g_line(cx + r0 * cos_turns(ang), cy + r0 * sin_turns(ang),
                   cx + (cr + 7.0f) * cos_turns(ang), cy + (cr + 7.0f) * sin_turns(ang),
                   (k % 3 == 0) ? 1.8f : 1.0f, ((k % 3 == 0) ? 0.80f : 0.38f) * dim);
        }
    }

    /* 4 Corner PCB circuit-glyph traces */
    for (k = 0; k < 4; k++) {
        f32 sx = (k & 1) ? 1.0f : -1.0f;
        f32 sy = (k & 2) ? 1.0f : -1.0f;
        f32 ax = cx + sx * 62.0f, ay = cy + sy * 62.0f;
        f32 bx = cx + sx * 84.0f, by = cy + sy * 84.0f;
        f32 ex = cx + sx * 102.0f;
        f32 ca = (0.42f + 0.35f * lev_s) * dim;
        g_line(ax, ay, bx, by, 1.3f, ca);
        g_line(bx, by, ex, by, 1.3f, ca);
        g_disc(ex, by, 2.2f + 1.2f * beat_p, (0.75f + 0.25f * lev_s) * dim);
        g_ring(bx, by, 4.0f, 1.0f, 0.34f * dim);
    }

    /* Menacing spiked ferrofluid contour isolines */
    g_mode(G_ADD);
    g_glow(cx, cy, 32.0f + 22.0f * sub + 14.0f * lev_s, (0.30f + 0.28f * lev_s) * dim);
    g_mode(G_MAX);
    {
        static const f32 HARM[9] = {7.0f, 5.0f, 6.0f, 9.0f, 4.0f, 8.0f, 11.0f, 5.0f, 7.0f};
        f32 harm = HARM[algo % 9];
        int nrings = 2 + (int)(fold * 3.99f);
        f32 spk = (10.0f + 16.0f * fold + 10.0f * lev_s + 8.0f * maxf(0.0f, pulse_pop));
        for (k = 0; k < nrings; k++) {
            f32 u = (f32)k / (f32)(nrings > 1 ? nrings - 1 : 1);
            f32 rb = 50.0f - u * 34.0f + 6.0f * sub * lev_s;
            f32 lw = 1.2f + u * 1.4f;
            f32 al = (0.28f + 0.72f * u) * dim;
            draw_ferro_ring(rb, spk * (0.75f + 0.35f * (1.0f - u)), lean_s,
                            boil + (f32)k * 0.07f, harm, algo, lw, al, 84);
        }
    }

    /* Sub-bass core disc */
    g_disc(cx, cy, 5.0f + 8.0f * sub + 5.0f * lev_s + 3.0f * maxf(0.0f, pulse_pop), dim);

    /* Orbiting ember nodes + high-voltage plasma filaments snapping to the containment circle */
    {
        int nbolts = 2 + (int)(heat * 2.5f) + (n_on > 0 ? 1 : 0);
        if (nbolts > 5) nbolts = 5;
        for (k = 0; k < nbolts; k++) {
            f32 ang = fractf(0.08f + (f32)k / (f32)nbolts + boil * (k & 1 ? 0.35f : -0.25f));
            f32 x0 = cx + (38.0f + 8.0f * lev_s) * cos_turns(ang);
            f32 y0 = cy + (38.0f + 8.0f * lev_s) * sin_turns(ang);
            f32 x1 = cx + 78.0f * cos_turns(ang + 0.02f);
            f32 y1 = cy + 78.0f * sin_turns(ang + 0.02f);
            f32 ba = (0.45f + 0.55f * sat(lev_s * 1.3f + heat * 0.4f)) * dim;
            lava_bolt(x0, y0, x1, y1, 4.0f + 4.5f * heat, 6, 1.4f + 0.6f * fold, ba, bolt_seed + (uint32_t)k * 31u);
            g_disc(x1, y1, 2.2f + 1.2f * lev_s, ba);
        }
        /* Live note embers around the ferrofluid perimeter */
        for (i = 0; i < NVOICE; i++) {
            if (vis->v[i].on && vis->v[i].env > 0.04f) {
                f32 na = fractf((vis->v[i].pitch - 36.0f) * (1.0f / 24.0f) + boil * 0.2f);
                f32 nr = 46.0f + 18.0f * vis->v[i].env;
                f32 ex = cx + nr * cos_turns(na), ey = cy + nr * sin_turns(na);
                ex += (ey - cy) * lean_s;
                g_disc(ex, ey, 2.0f + 3.0f * vis->v[i].env, sat(vis->v[i].env * 1.8f) * dim);
            }
        }
    }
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
