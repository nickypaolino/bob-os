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

/* ---- picture: Full-Screen 240x240 Dark-Techno Lava Lamp Physics ------------------------ */
#define CELL 6
#define GN (240 / CELL + 1)
#define NCONV 3
#define NBLOB (NVOICE + NCONV + 1)
#define NDROP 8
#define NIMP 4
#define field pic_mem.lava
typedef char field_fits[GN == PIC_LAVA_GN ? 1 : -1];

static struct { f32 x, y, vy, r, s, pop, popv; } bl[NBLOB];
static struct { f32 x, y, vx, vy, r, s, age; uint8_t on; } dr[NDROP];
static struct { f32 x, amp, t; } imp[NIMP];
static uint32_t seen_s[NVOICE];
static uint8_t drop_cur, imp_cur;
static f32 boil, lev_s, lean_s, hoov_turn, pulse_pop, pulse_popv;

static f32 key_x(f32 pitch) { return 22.0f + clampf((pitch - 36.0f) / 52.0f, 0.0f, 1.0f) * 196.0f; }

/* Quartic-tail metaball kernel: distinct globules with clean black negative space & organic neck pinch-offs */
static inline f32 nearness(int algo, f32 dx, f32 dy, f32 ir)
{
    f32 d2, r;
    dx *= ir; dy *= ir;
    switch (algo) {
    default:                                     /* MOLTEN: viscous upward-buoyant lava lamp teardrops */
        dy *= (dy < 0.0f ? 0.88f : 1.06f);
        d2 = dx * dx + dy * dy;
        break;
    case 1:                                      /* ACID: heavy elongated dripping wax */
        if (dy > 0.0f) dy *= 0.48f;
        d2 = dx * dx * 1.24f + dy * dy;
        break;
    case 2:                                      /* SQUARE: angular obsidian/magma blocks */
        dx *= dx; dy *= dy;
        d2 = sqrtfx(dx * dx + dy * dy);
        break;
    case 3:                                      /* GROWL: faceted diamond shards */
        d2 = absf(dx) * 0.90f + absf(dy) * 1.08f;
        d2 *= d2 * 0.56f;
        break;
    case 4:                                      /* REED: sleek horizontal molten lenses */
        d2 = dx * dx * 0.30f + dy * dy * 2.6f;
        break;
    case 5:                                      /* HOLLOW: smooth caldera ring bubbles */
        r = sqrtfx(dx * dx + dy * dy) - 0.80f;
        return 1.0f / (r * r * 3.6f + 0.44f);
    case 6:                                      /* SHRED: four-pointed star spires */
        r = sqrtfx(absf(dx)) + sqrtfx(absf(dy));
        d2 = r * r;
        d2 = d2 * d2 * 0.14f;
        break;
    }
    return 1.0f / (d2 * d2 * 0.45f + d2 + 0.16f);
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

static inline void screen_pt(f32 bx, f32 by, f32 lean_s_, f32 swirl, f32 vcx, f32 vcy, f32 *ox, f32 *oy)
{
    f32 x = bx, y = by;
    if (swirl > 0.0f) {
        f32 dx = x - vcx, dy = y - vcy;
        f32 an = swirl * 48.0f / (sqrtfx(dx * dx + dy * dy) + 24.0f);
        f32 c = cos_turns(an), sn = sin_turns(an);
        x = vcx + dx * c + dy * sn;
        y = vcy - dx * sn + dy * c;
    }
    *ox = x + lean_s_ * (y - 140.0f) * 0.65f;
    *oy = y;
}

static void add_ripple(f32 x, f32 amp)
{
    imp[imp_cur].x = x;
    imp[imp_cur].amp = amp;
    imp[imp_cur].t = 0.0f;
    imp_cur = (uint8_t)((imp_cur + 1u) % NIMP);
}

static void spawn_droplet(f32 x, f32 y, f32 vx, f32 vy, f32 r)
{
    dr[drop_cur].x = clampf(x, 16.0f, 224.0f);
    dr[drop_cur].y = clampf(y, 28.0f, 204.0f);
    dr[drop_cur].vx = vx;
    dr[drop_cur].vy = vy;
    dr[drop_cur].r = maxf(r, 6.8f);
    dr[drop_cur].s = 0.30f;
    dr[drop_cur].age = 0.0f;
    dr[drop_cur].on = 1;
    drop_cur = (uint8_t)((drop_cur + 1u) % NDROP);
}

static SMALL APART void lava_draw(const Vis *vis)
{
    f32 dt = vis->dt, fold = vis->k[0], heat = vis->k[1], lean = vis->k[2], sub = vis->k[3];
    f32 mt = smooth01(vis->algo_t), dim = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 speed = 0.34f + 1.40f * heat + 0.25f * lev_s;
    f32 nlev = 2.0f + fold * 2.0f, pool = 1.0f, strata = 0.0f, swirl = 0.0f;
    f32 pool_base = 186.0f - 18.0f * sub - 5.0f * beat_p;
    f32 ax[NBLOB + NDROP], ay[NBLOB + NDROP], air[NBLOB + NDROP], as[NBLOB + NDROP];
    f32 vcx, vcy, subx, suby;
    int i, j, b, algo = mt < 0.5f ? vis->algo_prev : vis->algo, nb = 0;

    if (vis->fresh) {
        for (i = 0; i < NBLOB; i++) {
            bl[i].x = 32.0f + (f32)((i * 59) % 176);
            bl[i].y = 206.0f;
            bl[i].vy = bl[i].s = bl[i].pop = bl[i].popv = 0.0f;
            bl[i].r = 15.0f;
        }
        for (i = 0; i < NDROP; i++)
            dr[i].on = 0;
        for (i = 0; i < NIMP; i++)
            imp[i].amp = 0.0f;
        for (i = 0; i < NVOICE; i++)
            seen_s[i] = vis->v[i].serial;
        boil = lev_s = pulse_pop = pulse_popv = hoov_turn = 0.0f;
        lean_s = lean;
        drop_cur = imp_cur = 0;
    }

    lev_s += (minf(1.0f, vis->level * 2.8f) - lev_s) * minf(1.0f, dt * 6.0f);
    lean_s += (lean - lean_s) * minf(1.0f, dt * 5.5f);
    boil += dt * speed;
    hoov_turn = fractf(hoov_turn + dt * (0.04f + 0.24f * fold + 0.22f * lev_s));

    for (i = 0; i < NIMP; i++) {
        if (imp[i].amp > 0.05f) {
            imp[i].t += dt;
            imp[i].amp *= maxf(0.0f, 1.0f - dt * 1.15f);
        } else {
            imp[i].amp = 0.0f;
        }
    }

    /* Live notes: disrupt the molten pool, erupt rising globules, and pinch off breakaway droplets */
    for (i = 0; i < NVOICE; i++) {
        const VVoice *v = &vis->v[i];
        f32 want = 0.0f, ty = 214.0f;
        if (v->serial != seen_s[i]) {
            f32 vel_n = (f32)v->vel * (1.0f / 127.0f);
            f32 nx = key_x(v->pitch);
            int nd = 1 + (vel_n > 0.55f ? 1 : 0) + (heat > 0.45f ? 1 : 0), k;
            seen_s[i] = v->serial;
            bl[i].popv += 3.8f + 3.5f * fold;
            pulse_popv += 5.0f + 5.5f * fold;
            if (bl[i].s < 0.10f) {
                bl[i].x = nx;
                bl[i].y = pool_base + 10.0f;
                bl[i].vy = -(72.0f + 64.0f * vel_n + 30.0f * heat);
            } else {
                bl[i].vy -= 42.0f + 34.0f * vel_n;
            }
            add_ripple(nx, 14.0f + 14.0f * vel_n + 5.0f * sub);

            /* Pinch off 1-3 smaller molten droplets that arc up through the dark void and fall back */
            for (k = 0; k < nd; k++) {
                f32 sp = rng_s(vis->rng);
                f32 spd = rng_f(vis->rng);
                f32 dx0 = nx + sp * 12.0f;
                f32 dy0 = minf(bl[i].y, pool_base - 6.0f) - 4.0f;
                f32 vx0 = sp * (18.0f + 16.0f * heat) + lean_s * (16.0f + 18.0f * heat);
                f32 vy0 = -(42.0f + 36.0f * vel_n + 26.0f * heat) * (0.78f + 0.36f * spd);
                f32 rr = 7.0f + 2.4f * rng_f(vis->rng) + 1.2f * vel_n;
                spawn_droplet(dx0, dy0, vx0, vy0, rr);
            }
        }
        if (v->on) {
            want = 0.55f + 0.55f * v->env;
            bl[i].x += (key_x(v->pitch) + 10.0f * sin_turns(boil * 0.08f + (f32)i * 0.31f) - bl[i].x) * minf(1.0f, dt * 4.5f);
            if (v->gate)
                ty = clampf(152.0f - (v->pitch - 36.0f) * 1.9f, 52.0f, 152.0f) + 7.0f * sin_turns(boil * 0.08f + (f32)i * 0.27f);
        }
        spring(&bl[i].y, &bl[i].vy, ty, 1.35f + 1.75f * heat, dt);
        spring_z(&bl[i].pop, &bl[i].popv, 0.0f, 14.0f, 0.32f, dt);
        bl[i].s += (want - bl[i].s) * minf(1.0f, dt * (want > bl[i].s ? 8.5f : 2.1f));
        bl[i].r = (13.0f + 4.5f * sub) * (0.82f + 0.22f * bl[i].s) * (1.0f + 0.22f * maxf(-0.22f, bl[i].pop));
    }
    spring_z(&pulse_pop, &pulse_popv, 0.0f, 16.0f, 0.32f, dt);

    /* Update pinched-off droplets under buoyancy/gravity & LEAN drift until they merge back into the pool */
    for (i = 0; i < NDROP; i++) {
        if (!dr[i].on)
            continue;
        dr[i].age += dt;
        dr[i].vy += (38.0f + 16.0f * (1.0f - heat)) * dt;
        dr[i].vx += (lean_s * 16.0f - dr[i].vx * 0.42f) * dt;
        dr[i].x += dr[i].vx * dt;
        dr[i].y += dr[i].vy * dt;
        if (dr[i].x < 12.0f) { dr[i].x = 12.0f; dr[i].vx = absf(dr[i].vx) * 0.5f; }
        if (dr[i].x > 228.0f) { dr[i].x = 228.0f; dr[i].vx = -absf(dr[i].vx) * 0.5f; }
        if (dr[i].y < 36.0f) { dr[i].y = 36.0f; if (dr[i].vy < 0.0f) dr[i].vy *= 0.2f; }
        if (dr[i].y > pool_base - 2.0f && dr[i].vy > 0.0f) {
            if (dr[i].s > 0.45f)
                add_ripple(dr[i].x, 5.5f);
            dr[i].s -= dt * 3.5f;
            if (dr[i].s <= 0.03f || dr[i].y > pool_base + 18.0f)
                dr[i].on = 0;
        } else {
            dr[i].s = minf(0.95f, dr[i].s + dt * 5.0f);
            if (dr[i].age > 5.5f)
                dr[i].on = 0;
        }
    }

    /* 3 Autonomous convective lava-lamp globules: rise, stretch neck, pinch off, cool, and sink smoothly */
    for (i = 0; i < NCONV; i++) {
        f32 ph = fractf(boil * (0.032f + 0.008f * (f32)i) + (f32)i * 0.33f);
        f32 h = 0.5f - 0.5f * cos_turns(ph);
        f32 rise = h * h * (3.0f - 2.0f * h);
        b = NVOICE + i;
        bl[b].x = (52.0f + 68.0f * (f32)i) + 22.0f * sin_turns(boil * 0.022f + (f32)i * 0.37f);
        bl[b].y = (pool_base + 14.0f) - rise * (102.0f + 34.0f * heat);
        bl[b].s = 0.72f + 0.14f * beat_p + 0.16f * lev_s;
        bl[b].r = 12.5f + 2.5f * (f32)(i % 3) + 2.5f * sub + 2.5f * heat;
    }

    /* SUB: heavy slow abyssal bass dome inside the deep pool */
    b = NVOICE + NCONV;
    bl[b].x = 120.0f + 38.0f * sin_turns(boil * 0.014f);
    bl[b].y = 216.0f - 20.0f * sub + 5.0f * sin_turns(boil * 0.036f) - 5.0f * beat_p;
    bl[b].s = 0.30f + sub * (0.85f + 0.40f * lev_s) + 0.15f * beat_p;
    bl[b].r = 24.0f + 24.0f * sub + 6.0f * beat_p;

    for (i = 0; i < NBLOB; i++) {
        if (bl[i].s > 0.03f) {
            ax[nb] = bl[i].x;
            ay[nb] = bl[i].y;
            air[nb] = 1.0f / maxf(bl[i].r, 6.0f);
            as[nb] = bl[i].s;
            nb++;
        }
    }
    for (i = 0; i < NDROP; i++) {
        if (dr[i].on && dr[i].s > 0.04f) {
            ax[nb] = dr[i].x;
            ay[nb] = dr[i].y;
            air[nb] = 1.0f / dr[i].r;
            as[nb] = dr[i].s;
            nb++;
        }
    }

    vcx = 120.0f + 20.0f * lean_s * cos_turns(hoov_turn * 0.5f);
    vcy = 124.0f;
    if (algo == 8)                               /* HOOVER: hypnotic slow vortex lava lamp */
        swirl = (0.24f + 0.44f * fold) * (0.75f + 0.25f * sin_turns(hoov_turn)) * (0.75f + 0.28f * lev_s + 0.14f * beat_p) * dim;
    if (algo == 7) {                             /* QUAKE: clean undulating tectonic magma strata */
        strata = 1.0f;
        pool = 0.0f;
    }

    /* Evaluate clean 240x240 lava-lamp scalar field in pic_mem.lava */
    for (j = 0; j < GN; j++) {
        f32 y = (f32)(j * CELL);
        f32 shear = lean_s * (y - 140.0f) * 0.65f;
        f32 *row = &field[j * GN];
        if ((j & 7) == 0)
            G_POLL();
        for (i = 0; i < GN; i++) {
            f32 x = (f32)(i * CELL) - shear, yy = y;
            f32 wave = (6.0f + 4.5f * heat) * sin_turns(x * 0.0052f + boil * 0.032f)
                     + (3.5f + 2.5f * sub) * sin_turns(x * 0.0095f - boil * 0.024f);
            f32 rip = 0.0f, py_x, fsum = 0.0f;
            int k;
            for (k = 0; k < NIMP; k++) {
                if (imp[k].amp > 0.05f) {
                    f32 dx = x - imp[k].x;
                    f32 w_rip = 340.0f + imp[k].t * 1400.0f;
                    f32 env = 1.0f / (1.0f + (dx * dx) / w_rip);
                    rip += imp[k].amp * env * cos_turns(absf(dx) * 0.012f - imp[k].t * 0.9f);
                }
            }
            py_x = pool_base + wave - rip;
            if (pool > 0.0f) {
                fsum = 1.65f * smooth01((y - py_x) * (1.0f / 22.0f))
                     + 0.95f * smooth01((y - (py_x + 26.0f)) * (1.0f / 22.0f));
            }
            if (algo == 1)                       /* ACID: slow viscous upper obsidian ceiling drips */
                fsum += 0.85f * smooth01((14.0f - 5.0f * sin_turns(x * 0.008f - boil * 0.03f) - y) * (1.0f / 18.0f));
            if (swirl > 0.0f) {
                f32 cx = x - vcx, cy = y - vcy;
                f32 an = swirl * 48.0f / (sqrtfx(cx * cx + cy * cy) + 24.0f);
                f32 c = cos_turns(an), sn = sin_turns(an);
                x = vcx + cx * c - cy * sn;
                yy = vcy + cx * sn + cy * c;
            }
            for (b = 0; b < nb; b++) {
                f32 dx = x - ax[b], dy = yy - ay[b];
                if (absf(dx) < 88.0f && absf(dy) < 88.0f)
                    fsum += as[b] * nearness(algo, dx, dy, air[b]);
            }
            if (strata > 0.0f) {                 /* QUAKE: clean bold horizontal magma fault strata */
                f32 qw = 14.0f * sin_turns(x * 0.005f + boil * 0.03f)
                       + (5.0f + 8.0f * lev_s) * sin_turns(x * 0.012f - boil * 0.07f);
                f32 qsh = maxf(0.0f, pulse_pop) * 2.2f * sin_turns(y * 0.025f);
                fsum = fsum * 0.65f + (y + qw + qsh) * (1.0f / 46.0f);
            }
            row[i] = fsum;
        }
    }

    /* Subtle abyssal G_ADD underglow along the bottom lava pool + soft halo on rising note plumes */
    screen_pt(bl[NVOICE + NCONV].x, bl[NVOICE + NCONV].y, lean_s, swirl, vcx, vcy, &subx, &suby);
    g_mode(G_ADD);
    g_glow(subx, maxf(suby, 202.0f), 64.0f + 42.0f * sub + 18.0f * lev_s, (0.16f + 0.20f * sub + 0.14f * lev_s) * dim);
    for (i = 0; i < NVOICE; i++) {
        if (bl[i].s > 0.18f) {
            f32 gx, gy;
            screen_pt(bl[i].x, bl[i].y, lean_s, swirl, vcx, vcy, &gx, &gy);
            g_glow(gx, gy, 18.0f + 14.0f * bl[i].s, 0.14f * sat(bl[i].s) * dim);
        }
    }
    g_mode(G_MAX);

    /* Crisp bold contours (strictly capped at 2..4 contours max — zero visual clutter!) */
    {
        static const f32 LAVA_LVL[4] = {0.66f, 1.38f, 2.25f, 3.40f};
        static const f32 LAVA_W[4]   = {2.35f, 1.65f, 1.40f, 1.25f};
        static const f32 LAVA_A[4]   = {0.96f, 0.68f, 0.54f, 0.44f};
        for (i = 0; i < 4; i++) {
            f32 vis_f = sat(nlev - (f32)i);
            f32 level, lw, la;
            if (vis_f <= 0.01f)
                break;
            if (strata > 0.0f) {
                f32 u = (f32)i / 3.0f;
                level = 1.10f + (f32)i * (3.6f / nlev);
                lw = 1.95f - 0.35f * u + 0.25f * beat_p;
                la = (0.86f - 0.14f * u) * vis_f * dim;
            } else {
                level = LAVA_LVL[i];
                lw = LAVA_W[i] + (i == 0 ? 0.50f * beat_p + 0.25f * sat(pulse_pop * 0.25f) : 0.0f);
                la = LAVA_A[i] * vis_f * dim;
            }
            contour(level, lw, la);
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
