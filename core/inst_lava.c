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

/* ---- picture: Full-Screen 240x240 Dark-Rave Ferrofluid & Magma Field ----------------- */
#define CELL 6
#define GN (240 / CELL + 1)
#define NRES 5
#define NBLOB (NVOICE + NRES + 1)
#define field pic_mem.lava
typedef char field_fits[GN == PIC_LAVA_GN ? 1 : -1];

static struct { f32 x, y, vy, r, s, pop, popv; } bl[NBLOB];
static uint32_t seen_s[NVOICE], bolt_seed = 1;
static f32 boil, lev_s, lean_s, hoov_turn, pulse_pop, pulse_popv, bolt_t;

static f32 key_x(f32 pitch) { return 18.0f + clampf((pitch - 36.0f) / 52.0f, 0.0f, 1.0f) * 204.0f; }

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
    if (len < 2.0f || a < 0.02f)
        return;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 env = 1.0f - absf(2.0f * u - 1.0f) * 0.45f;
        f32 off = (i < segs) ? (lava_hash(seed + (uint32_t)i * 29u) * 2.0f - 1.0f) * amp * env : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py, qx, qy, w, a);
        px = qx; py = qy;
    }
}

/* how near a point is to a blob, by the algorithm's geometry; 1 around one radius out */
static inline f32 nearness(int algo, f32 dx, f32 dy, f32 ir)
{
    f32 d2, r;
    dx *= ir; dy *= ir;
    switch (algo) {
    default:                                     /* MOLTEN: buoyant stretched lava plumes */
        if (dy < 0.0f) dy *= 0.84f;
        d2 = dx * dx + dy * dy;
        break;
    case 1:                                      /* ACID: tall dripping plumes & stalactites */
        if (dy > 0.0f) dy *= 0.42f;
        d2 = dx * dx * 1.28f + dy * dy;
        break;
    case 2:                                      /* SQUARE: razor superellipse cells */
        dx *= dx; dy *= dy;
        d2 = sqrtfx(dx * dx + dy * dy);
        break;
    case 3:                                      /* GROWL: aggressive biting diamonds */
        d2 = absf(dx) * 0.92f + absf(dy) * 1.08f;
        d2 *= d2 * 0.56f;
        break;
    case 4:                                      /* REED: razor horizontal shear bands */
        d2 = dx * dx * 0.28f + dy * dy * 3.3f;
        break;
    case 5:                                      /* HOLLOW: caldera ring shells */
        r = sqrtfx(dx * dx + dy * dy) - 0.85f;
        d2 = r * r * 7.2f + 0.22f;
        break;
    case 6:                                      /* SHRED: four-pointed obsidian star spires */
        r = sqrtfx(absf(dx)) + sqrtfx(absf(dy));
        d2 = r * r;
        d2 = d2 * d2 * 0.12f;
        break;
    }
    return 1.0f / (d2 + 0.14f);
}

static inline f32 cross(f32 a, f32 b)
{
    f32 d = a - b;
    return absf(d) > 1e-6f ? clampf((f32)CELL * a / d, 0.0f, (f32)CELL) : 0.0f;
}

static APART void contour(f32 level, f32 w, f32 a)
{
    int i, j;
    for (j = 0; j < GN - 1; j++) {
        const f32 *r0 = &field[j * GN], *r1 = r0 + GN;
        for (i = 0; i < GN - 1; i++) {
            f32 fa = r0[i] - level, fb = r0[i + 1] - level, fc = r1[i + 1] - level, fd = r1[i] - level;
            int m = (fa > 0.0f) | ((fb > 0.0f) << 1) | ((fc > 0.0f) << 2) | ((fd > 0.0f) << 3);
            f32 x0 = (f32)(i * CELL), y0 = (f32)(j * CELL), ex[4], ey[4];
            if (m == 0 || m == 15)
                continue;
            ex[0] = x0 + cross(fa, fb); ey[0] = y0;
            ex[1] = x0 + (f32)CELL;     ey[1] = y0 + cross(fb, fc);
            ex[2] = x0 + cross(fd, fc); ey[2] = y0 + (f32)CELL;
            ex[3] = x0;                 ey[3] = y0 + cross(fa, fd);
#define SEG(p, q) g_line(ex[p], ey[p], ex[q], ey[q], w, a)
            switch (m) {
            case 1: case 14: SEG(3, 0); break;
            case 2: case 13: SEG(0, 1); break;
            case 3: case 12: SEG(3, 1); break;
            case 4: case 11: SEG(1, 2); break;
            case 6: case 9:  SEG(0, 2); break;
            case 7: case 8:  SEG(3, 2); break;
            case 5:  SEG(3, 0); SEG(1, 2); break;
            default: SEG(0, 1); SEG(3, 2); break;
            }
#undef SEG
        }
    }
}

/* Map blob/field coordinates into screen space (undoes LEAN shear and HOOVER vortex) */
static inline void screen_pt(f32 bx, f32 by, f32 lean_s_, f32 swirl, f32 vcx, f32 vcy, f32 *ox, f32 *oy)
{
    f32 x = bx, y = by;
    if (swirl > 0.0f) {
        f32 dx = x - vcx, dy = y - vcy;
        f32 an = swirl * 54.0f / (sqrtfx(dx * dx + dy * dy) + 22.0f);
        f32 c = cos_turns(an), sn = sin_turns(an);
        x = vcx + dx * c + dy * sn;
        y = vcy - dx * sn + dy * c;
    }
    *ox = x + lean_s_ * (y - 135.0f) * 0.72f;
    *oy = y;
}

static SMALL APART void lava_draw(const Vis *vis)
{
    f32 dt = vis->dt, fold = vis->k[0], heat = vis->k[1], lean = vis->k[2], sub = vis->k[3];
    f32 mt = smooth01(vis->algo_t), dim = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 speed = 0.40f + 1.85f * heat + 0.55f * lev_s;
    f32 nlev = 2.4f + fold * 5.6f, pool = 2.8f, strata = 0.0f, swirl = 0.0f;
    f32 ax[NBLOB], ay[NBLOB], air[NBLOB], as[NBLOB];
    f32 embx[NVOICE], emby[NVOICE], vcx, vcy, subx, suby;
    int i, j, b, algo = mt < 0.5f ? vis->algo_prev : vis->algo, nb = 0, nem = 0, n_on = 0;

    if (vis->fresh) {
        for (i = 0; i < NBLOB; i++) {
            bl[i].x = 24.0f + (f32)((i * 59) % 192);
            bl[i].y = 195.0f - (f32)((i * 37) % 130);
            bl[i].vy = bl[i].s = bl[i].pop = bl[i].popv = 0.0f;
            bl[i].r = 24.0f;
        }
        for (i = 0; i < NVOICE; i++)
            seen_s[i] = vis->v[i].serial;
        boil = lev_s = pulse_pop = pulse_popv = hoov_turn = bolt_t = 0.0f;
        lean_s = lean;
    }
    lev_s += (minf(1.0f, vis->level * 3.2f) - lev_s) * minf(1.0f, dt * 7.0f);
    lean_s += (lean - lean_s) * minf(1.0f, dt * 6.5f);
    boil += dt * speed;
    hoov_turn = fractf(hoov_turn + dt * (0.06f + 0.36f * fold + 0.45f * lev_s));
    bolt_t += dt;
    if (bolt_t > 0.055f) {
        bolt_t = 0.0f;
        bolt_seed = rng_next(vis->rng) | 1u;
    }

    /* Live notes: each launches out of the deep magma pool, rises with spring physics, and swells */
    for (i = 0; i < NVOICE; i++) {
        const VVoice *v = &vis->v[i];
        f32 want = 0.0f, ty = 236.0f;
        if (v->serial != seen_s[i]) {
            seen_s[i] = v->serial;
            bl[i].popv += 5.5f + 5.5f * fold;
            pulse_popv += 7.0f + 9.0f * fold;
            if (bl[i].s < 0.06f) {
                bl[i].y = 224.0f;
                bl[i].vy = -40.0f;
                bl[i].x = key_x(v->pitch);
            }
        }
        if (v->on) {
            n_on++;
            want = 0.35f + 0.78f * v->env;
            bl[i].x += (key_x(v->pitch) + 18.0f * sin_turns(boil * 0.14f + (f32)i * 0.31f) - bl[i].x) * minf(1.0f, dt * 6.0f);
            if (v->gate)
                ty = clampf(194.0f - (v->pitch - 32.0f) * 2.8f, 22.0f, 198.0f) + 14.0f * sin_turns(boil * 0.12f + (f32)i * 0.27f);
        }
        spring(&bl[i].y, &bl[i].vy, ty, 1.8f + 2.6f * heat, dt);
        spring_z(&bl[i].pop, &bl[i].popv, 0.0f, 17.0f, 0.28f, dt);
        bl[i].s += (want - bl[i].s) * minf(1.0f, dt * (want > bl[i].s ? 10.0f : 3.2f));
        bl[i].r = (22.0f + 8.0f * sub) * (0.72f + 0.34f * bl[i].s) * (1.0f + 0.32f * maxf(-0.3f, bl[i].pop));
    }
    spring_z(&pulse_pop, &pulse_popv, 0.0f, 20.0f, 0.28f, dt);

    /* Autonomous full-screen magma plumes: always flowing edge-to-edge even at idle */
    for (i = 0; i < NRES; i++) {
        f32 f1 = 0.019f + 0.0057f * (f32)i;
        f32 f2 = 0.029f + 0.0043f * (f32)i;
        b = NVOICE + i;
        bl[b].x = 120.0f + (86.0f + 16.0f * (f32)(i & 1)) * sin_turns(boil * f2 + (f32)i * 0.23f);
        bl[b].y = 122.0f + 98.0f * sin_turns(boil * f1 + (f32)i * 0.37f);
        bl[b].s = 0.58f + 0.24f * beat_p + 0.30f * lev_s;
        bl[b].r = 18.0f + 6.0f * (f32)(i % 3) + 6.0f * heat;
    }

    /* SUB: huge abyssal bass core swelling across the lower screen */
    b = NVOICE + NRES;
    bl[b].x = 120.0f + 56.0f * sin_turns(boil * 0.018f);
    bl[b].y = 204.0f - 38.0f * sub + 12.0f * sin_turns(boil * 0.047f) - 10.0f * beat_p;
    bl[b].s = 0.35f + sub * (0.85f + 0.65f * lev_s) + 0.25f * beat_p;
    bl[b].r = 32.0f + 38.0f * sub + 10.0f * beat_p;

    for (i = 0; i < NBLOB; i++)
        if (bl[i].s > 0.02f) {
            ax[nb] = bl[i].x;
            ay[nb] = bl[i].y;
            air[nb] = 1.0f / maxf(bl[i].r, 6.0f);
            as[nb] = bl[i].s;
            nb++;
        }

    vcx = 120.0f + 24.0f * lean_s * cos_turns(hoov_turn * 0.5f);
    vcy = 120.0f;
    if (algo == 8)                               /* HOOVER: full-screen vortex drain */
        swirl = (0.28f + 0.55f * fold) * (0.72f + 0.28f * sin_turns(hoov_turn)) * (0.72f + 0.38f * lev_s + 0.18f * beat_p) * dim;
    if (algo == 7) {                             /* QUAKE: full-screen seismic strata */
        strata = 1.0f;
        pool = 0.0f;
    }

    /* Evaluate full 240x240 scalar field in pic_mem.lava */
    for (j = 0; j < GN; j++) {
        f32 y = (f32)(j * CELL);
        f32 shear = lean_s * (y - 135.0f) * 0.72f;
        f32 *row = &field[j * GN];
        if ((j & 7) == 0)
            G_POLL();
        for (i = 0; i < GN; i++) {
            f32 x = (f32)(i * CELL) - shear, yy = y;
            f32 wave_sea = sin_turns(x * 0.007f + boil * 0.08f) * (10.0f + 8.0f * heat);
            f32 fsum = pool * smooth01((y - (198.0f + wave_sea - 14.0f * sub * lev_s)) * (1.0f / 44.0f));
            if (algo == 1 || heat > 0.45f)       /* ACID / high HEAT: top ceiling drips */
                fsum += (0.55f + 0.75f * heat) * smooth01((24.0f - wave_sea * 0.6f - y) * (1.0f / 28.0f));
            if (swirl > 0.0f) {
                f32 cx = x - vcx, cy = y - vcy;
                f32 an = swirl * 54.0f / (sqrtfx(cx * cx + cy * cy) + 22.0f);
                f32 c = cos_turns(an), sn = sin_turns(an);
                x = vcx + cx * c - cy * sn;
                yy = vcy + cx * sn + cy * c;
            }
            for (b = 0; b < nb; b++) {
                f32 dx = x - ax[b], dy = yy - ay[b];
                if (absf(dx) < 138.0f && absf(dy) < 138.0f)
                    fsum += as[b] * nearness(algo, dx, dy, air[b]);
            }
            if (strata > 0.0f) {                 /* QUAKE: full-screen undulating tectonic strata + fault shear */
                f32 qw = 20.0f * sin_turns(x * 0.006f + boil * 0.05f) + (8.0f + 12.0f * lev_s) * sin_turns(x * 0.017f - boil * 0.14f);
                f32 qsh = maxf(0.0f, pulse_pop) * 2.5f * sin_turns(y * 0.03f);
                fsum = fsum * 0.78f + (y + qw + qsh) * (1.0f / 36.0f);
            }
            if (heat > 0.02f) {                  /* HEAT: boiling ferrofluid turbulence */
                f32 turb = sin_turns(x * 0.014f + boil * 0.17f) * sin_turns(y * 0.017f - boil * 0.13f);
                f32 spike = sin_turns((x + y) * 0.024f - boil * 0.25f);
                fsum *= 1.0f + heat * (0.28f * turb + 0.14f * spike);
            }
            row[i] = fsum;
        }
    }

    /* Abyssal G_ADD sub-bass glow behind the contours */
    screen_pt(bl[NVOICE + NRES].x, bl[NVOICE + NRES].y, lean_s, swirl, vcx, vcy, &subx, &suby);
    g_mode(G_ADD);
    g_glow(subx, suby, 58.0f + 46.0f * sub + 26.0f * lev_s, (0.22f + 0.26f * sub + 0.22f * lev_s) * dim);
    g_mode(G_MAX);

    /* FOLD: razor-sharp full-screen marching-squares contour isolines */
    for (i = 0; i < 8; i++) {
        f32 a = sat(nlev - (f32)i), level, u = (f32)i / 7.0f;
        f32 lw;
        if (a <= 0.01f)
            break;
        if (strata > 0.0f)
            level = 0.55f + (f32)i * (6.2f / nlev) * 0.88f;
        else
            level = 0.44f * exp2fx((f32)i * 0.50f);
        lw = 1.25f + 1.05f * u + 0.35f * sat(pulse_pop * 0.2f);
        contour(level, lw, (0.58f + 0.42f * u) * a * dim);
        if (strata > 0.0f && nlev < 8.0f)
            contour(level + 3.1f / nlev, 1.15f, 0.42f * a * dim);
    }

    /* Glowing note embers & high-voltage plasma arcs jumping between rising blobs */
    for (i = 0; i < NVOICE; i++) {
        if (bl[i].s > 0.05f) {
            f32 ex, ey, er = 2.0f + 3.4f * bl[i].s + 2.2f * maxf(0.0f, bl[i].pop);
            screen_pt(bl[i].x, bl[i].y, lean_s, swirl, vcx, vcy, &ex, &ey);
            embx[nem] = ex;
            emby[nem] = ey;
            nem++;
            g_mode(G_ADD);
            g_glow(ex, ey, 16.0f + 18.0f * bl[i].s, 0.36f * sat(bl[i].s) * dim);
            g_mode(G_MAX);
            g_disc(ex, ey, er, sat(bl[i].s * 2.0f) * dim);
        }
    }

    /* Plasma arcs: bridge active note blobs, or arc from plumes to the sub-core on high HEAT/level */
    if (nem >= 2) {
        for (i = 0; i + 1 < nem && i < 4; i++) {
            f32 ba = (0.48f + 0.52f * sat(lev_s + heat * 0.4f)) * dim;
            lava_bolt(embx[i], emby[i], embx[i + 1], emby[i + 1], 5.0f + 7.0f * heat + 3.0f * fold, 7, 1.35f + 0.7f * fold, ba, bolt_seed + (uint32_t)i * 37u);
        }
        if (nem > 0) {
            f32 ba = (0.42f + 0.50f * sat(lev_s + sub * 0.5f)) * dim;
            lava_bolt(embx[0], emby[0], subx, suby, 6.0f + 6.0f * heat, 7, 1.3f + 0.6f * sub, ba, bolt_seed + 193u);
        }
    } else if (nem == 1) {
        f32 px, py, ba = (0.50f + 0.50f * sat(lev_s + heat * 0.4f)) * dim;
        screen_pt(bl[NVOICE].x, bl[NVOICE].y, lean_s, swirl, vcx, vcy, &px, &py);
        lava_bolt(embx[0], emby[0], subx, suby, 5.5f + 6.5f * heat, 7, 1.4f + 0.6f * fold, ba, bolt_seed + 71u);
        lava_bolt(embx[0], emby[0], px, py, 4.5f + 5.0f * heat, 6, 1.2f, ba * 0.75f, bolt_seed + 113u);
    } else if (heat > 0.35f || n_on > 0) {
        int nbk = 1 + (int)(heat * 2.2f);
        if (nbk > 3) nbk = 3;
        for (i = 0; i < nbk; i++) {
            f32 p0x, p0y, p1x, p1y;
            int ia = NVOICE + (i % NRES), ib = (i == 0) ? (NVOICE + NRES) : (NVOICE + ((i + 2) % NRES));
            screen_pt(bl[ia].x, bl[ia].y, lean_s, swirl, vcx, vcy, &p0x, &p0y);
            screen_pt(bl[ib].x, bl[ib].y, lean_s, swirl, vcx, vcy, &p1x, &p1y);
            lava_bolt(p0x, p0y, p1x, p1y, 4.0f + 5.5f * heat, 6, 1.15f + 0.5f * fold, (0.28f + 0.45f * heat) * dim, bolt_seed + (uint32_t)i * 53u);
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
