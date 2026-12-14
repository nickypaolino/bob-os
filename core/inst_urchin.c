/* h1 - URCHIN: the FM instrument. Two modulators crossfading under one carrier, eight ways to
 * wire them, and a spiny round thing whose outline is itself an FM waveform wrapped in a circle.
 *
 *   K1 RATIO   which overtones the modulator adds      the wiggles riding on his spines
 *   K2 DEPTH   how hard it modulates                   how long and how bent the spines are
 *   K3 FUZZ    modulator feedback, towards noise       his outline bristles
 *   K4 TAIL    how long the brightness (and the note) rings on       rings nested inside him, and
 *                                                      how far the echoes of each note travel
 * Every note pushes a spine out at its place on the clock of twelve pitches, so a chord is a shape.
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
typedef struct UAlgo {
    f32 crat;                    /* carrier ratio */
    f32 rat[6];                  /* RATIO walks through these */
    f32 idx;                     /* modulation at full DEPTH, in turns */
    f32 adec;                    /* how fast the note itself dies, 0 = it sustains */
    f32 matt;                    /* seconds for the modulation to arrive (brass) */
    uint8_t mode;                /* 0 plain, 1 two carriers, 2 organ stack, 3 ring, 4 carrier feedback */
} UAlgo;

static const UAlgo UA[NALGO] = {
    /* KEYS  */ {1.0f, {1.0f, 2.0f, 3.0f, 5.0f, 7.0f, 14.0f}, 0.50f, 0.9f, 0.0f, 0},
    /* BELL  */ {1.0f, {1.41f, 2.0f, 2.76f, 3.5f, 5.4f, 7.1f}, 0.60f, 0.7f, 0.0f, 1},
    /* BASS  */ {0.5f, {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f}, 0.90f, 0.25f, 0.0f, 0},
    /* BRASS */ {1.0f, {0.5f, 1.0f, 1.0f, 2.0f, 3.0f, 4.0f}, 0.70f, 0.0f, 0.07f, 1},
    /* ORGAN */ {1.0f, {1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f}, 0.35f, 0.0f, 0.0f, 2},
    /* GLASS */ {1.0f, {4.0f, 5.0f, 6.0f, 7.0f, 9.0f, 11.0f}, 0.38f, 0.5f, 0.0f, 1},
    /* METAL */ {1.0f, {1.5f, 2.33f, 3.14f, 4.71f, 6.3f, 8.2f}, 0.70f, 0.8f, 0.0f, 3},
    /* CHAOS */ {1.0f, {0.5f, 1.01f, 1.99f, 3.03f, 5.1f, 7.77f}, 1.00f, 0.0f, 0.0f, 4},
};

static struct {
    int algo;
    f32 ra, rb, wb;              /* the two modulator slots and the weight of the second */
    f32 index, fb, mrate, floor, along;
} B;

static void urchin_block(const Blk *b)
{
    const UAlgo *a = &UA[b->algo];
    f32 x = b->k[0] * 4.999f, fr, t = b->k[3];
    int i = (int)x;
    fr = x - (f32)i;
    B.algo = b->algo;
    /* even ratios live in slot A, odd ones in slot B: a slot only changes ratio while it is silent */
    B.ra = a->rat[2 * ((i + 1) / 2)];
    B.rb = a->rat[2 * (i / 2) + 1];
    B.wb = (i & 1) ? 1.0f - fr : fr;
    B.index = b->k[1] * sqrtfx(b->k[1]) * a->idx;
    B.fb = b->k[2] * b->k[2] * 0.3f;
    B.mrate = 1.0f / (0.04f * exp2fx(t * 7.0f));          /* 40 ms .. 5 s */
    B.floor = t > 0.96f ? 1.0f : 0.06f + 0.5f * t * t;
    B.along = exp2fx(2.0f - t * 4.0f);                    /* the note's own decay: 4x .. 1/4x */
}

static void urchin_note(Voice *v, const Blk *b)
{
    (void)b;
    if (v->env < 0.001f) {
        v->ph[0] = v->ph[1] = v->ph[2] = v->ph[3] = 0.0f;
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
        v->s[4] = 1.0f;
    }
}

static void urchin_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const UAlgo *a = &UA[B.algo];
    f32 pitch = v->pitch + b->bend, f, dc, da, db, dd;
    f32 ks = clampf(exp2fx((60.0f - pitch) * (1.0f / 24.0f)), 0.3f, 1.6f);
    f32 menv, I = v->s[0], I1, dI, amp = v->s[4], amp1, damp;
    f32 pc = v->ph[0], pa = v->ph[1], pb = v->ph[2], pd = v->ph[3];
    f32 za = v->s[1], zb = v->s[2], zo = v->s[3], wa = 1.0f - B.wb, wb = B.wb, fb = B.fb;
    int i, mode = a->mode;

    if (mode == 4)                               /* CHAOS never plays it straight */
        pitch += 0.35f * tsin(v->age * (3.0f + 5.0f * v->r1)) * v->r2;
    f = mtof(pitch);
    dc = minf(f * a->crat * b->isr, 0.45f);
    da = minf(f * B.ra * b->isr, 0.45f);
    db = minf(f * B.rb * b->isr, 0.45f);
    dd = minf(dc * (mode == 3 ? 3.53f : 1.0035f), 0.45f);

    menv = B.floor + (1.0f - B.floor) * exp2fx(-v->age * B.mrate * 1.4427f);
    if (a->matt > 0.0f)
        menv *= 0.25f + 0.75f * sat(v->age / a->matt);
    I1 = B.index * ks * menv * VEL_FM(v);        /* (played softer, less bright) */
    dI = (I1 - I) / (f32)n;
    amp1 = a->adec > 0.0f ? exp2fx(-v->age * a->adec * B.along * (0.5f + 0.5f / ks)) : 1.0f;
    damp = (amp1 - amp) / (f32)n;

    for (i = 0; i < n; i++) {
        f32 ma = tsin(pa + fb * za), mb = tsin(pb + fb * zb), mod, o;
        za = 0.5f * (za + ma);
        zb = 0.5f * (zb + mb);
        mod = (wa * ma + wb * mb) * I;
        switch (mode) {
        default: o = tsin(pc + mod); break;
        case 1: o = 0.5f * (tsin(pc + mod) + tsin(pd + mod)); break;
        case 2: o = 0.5f * tsin(pc + 0.3f * mod) + 0.32f * tsin(2.0f * pc + mod) + 0.2f * tsin(4.0f * pc + mod); break;
        case 3: o = 1.4f * tsin(pc + mod) * (0.35f + 0.65f * tsin(pd)); break;
        case 4:
            o = tsin(pc + mod + 0.22f * zo * (0.3f + I));
            zo = 0.5f * (zo + o);
            break;
        }
        out[i] = o * amp;
        I += dI;
        amp += damp;
        pc += dc; if (pc >= 1.0f) pc -= 1.0f;
        pa += da; if (pa >= 1.0f) pa -= 1.0f;
        pb += db; if (pb >= 1.0f) pb -= 1.0f;
        pd += dd; if (pd >= 1.0f) pd -= 1.0f;
    }
    v->ph[0] = pc; v->ph[1] = pa; v->ph[2] = pb; v->ph[3] = pd;
    v->s[0] = I; v->s[1] = za; v->s[2] = zb; v->s[3] = zo; v->s[4] = amp;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define URCH_N 160
#define URCH_NECHO 4
static f32 urch_rad[URCH_N], urch_cs[URCH_N][2], urch_pts[2 * URCH_N + 2];
static struct { f32 s, life, rot; } urch_echo[URCH_NECHO];
static f32 urch_kick, urch_kickv, urch_rot, urch_rotv, urch_lev, urch_bump[12], urch_look[2], urch_lookv[2], urch_snap, urch_blink;
static uint32_t urch_seen;
static int urch_dir = 1;

static inline f32 urch_hsh32(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static APART f32 urchin_shape(int algo, f32 th, f32 fm, f32 depth, f32 t)
{
    f32 star5 = cos_turns(5.0f * th + fm);
    f32 sharp = star5 >= 0.0f ? (star5 * star5 * 0.40f + sqrtfx(star5) * 0.60f) : -(-star5 * star5 * 0.65f);
    f32 barb = 0.08f * depth * sin_turns(10.0f * th + t * 0.833f);
    switch (algo) {
    default:                                     /* KEYS: pure razor FM pentagram starfish */
        return sharp + barb;
    case 1:                                      /* BELL: double-scalloped harmonic crests */
        return 0.78f * sharp + 0.28f * (2.0f * absf(star5) - 1.0f) + barb;
    case 2:                                      /* BASS: heavy armored low-end flanks */
        return 0.56f * sharp + 0.46f * clampf(star5 * 2.2f, -1.0f, 1.0f) + barb * 0.5f;
    case 3:                                      /* BRASS: flared horn tips */
        return sharp + 0.22f * maxf(0.0f, star5) * sin_turns(10.0f * th + fm) + barb * 1.4f;
    case 4:                                      /* ORGAN: harmonic 10-tooth ridge */
        return 0.72f * sharp + 0.28f * cos_turns(10.0f * th + fm) + barb;
    case 5: {                                    /* GLASS: hyper-sharp needle spikes */
        f32 gs = star5 >= 0.0f ? (star5 * star5 * star5 * 0.65f + sqrtfx(star5) * 0.45f) : -(-star5 * star5 * 0.85f);
        return gs + barb;
    }
    case 6:                                      /* METAL: serrated gear-razor teeth */
        return 0.75f * sharp + 0.24f * sin_turns(15.0f * th + 2.0f * fm) + barb;
    case 7:                                      /* CHAOS: writhing asymmetric predator */
        return sharp * (0.75f + 0.45f * sin_turns(3.0f * th - t * 0.55f)) + 0.22f * sin_turns(7.0f * th + t * 0.9f);
    }
}

static APART void urchin_eye(f32 r, f32 px, f32 py, f32 slit_w, f32 shut, f32 glow_a)
{
    int i;
    g_mode(G_PAINT);
    g_disc(120.0f, 120.0f, r + 9.0f, 0.0f);
    g_mode(G_MAX);
    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, r * 1.45f, glow_a);
    g_mode(G_MAX);
    g_ring(120.0f, 120.0f, r + 4.0f, 1.8f, 0.72f);
    g_ellipse(120.0f, 120.0f, r, r * shut, 0.0f, 0.96f);
    if (shut > 0.35f) {
        g_mode(G_PAINT);
        for (i = 0; i < 12; i++) {
            f32 an = (f32)i / 12.0f + urch_rot * 2.0f;
            g_line(px + cos_turns(an) * r * 0.45f, py + sin_turns(an) * r * 0.45f * shut,
                   px + cos_turns(an) * r * 0.92f, py + sin_turns(an) * r * 0.92f * shut, 1.3f, 0.25f);
        }
        g_ellipse(px, py, slit_w, r * 0.86f * shut, 0.0f, 0.0f);
        g_mode(G_MAX);
        g_disc(px - r * 0.36f, py - r * 0.36f * shut, 2.6f, 1.0f);
    }
}

static SMALL void urchin_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 ratio = vis->k[0], depth = vis->k[1], fuzz = vis->k[2], tail = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 tip_x[5], tip_y[5];
    f32 mod_r, idx_fm, amp_fm, R0, shut;
    int i, j, algo = mt < 0.5f ? vis->algo_prev : vis->algo;

    if (vis->fresh) {
        urch_seen = vis->notes;
        urch_kick = urch_kickv = urch_rot = urch_rotv = urch_lev = urch_snap = 0.0f;
        urch_look[0] = urch_look[1] = urch_lookv[0] = urch_lookv[1] = 0.0f;
        urch_blink = 2.0f;
        for (i = 0; i < URCH_NECHO; i++) {
            urch_echo[i].s = 1.0f;
            urch_echo[i].life = 0.0f;
            urch_echo[i].rot = 0.0f;
        }
        for (i = 0; i < 12; i++)
            urch_bump[i] = 0.0f;
    }

    {
        f32 want[12] = {0};
        for (i = 0; i < NVOICE; i++) {
            if (vis->v[i].on) {
                int pc = ((int)(vis->v[i].pitch + 0.5f) % 12 + 12) % 12;
                if (vis->v[i].env > want[pc])
                    want[pc] = vis->v[i].env;
            }
        }
        for (i = 0; i < 12; i++)
            urch_bump[i] += (want[i] - urch_bump[i]) * minf(1.0f, dt * (want[i] > urch_bump[i] ? 32.0f : 8.0f));
    }
    urch_lev += (sat(vis->level * 2.5f) - urch_lev) * minf(1.0f, dt * 12.0f);
    urch_snap = maxf(0.0f, urch_snap - dt * 2.8f);

    if (vis->notes != urch_seen) {
        int pc = ((int)(vis->last_pitch + 0.5f) % 12 + 12) % 12, best = 0;
        urch_seen = vis->notes;
        urch_kickv += 3.0f;
        urch_snap = 1.0f;
        urch_dir = -urch_dir;
        urch_rotv += (f32)urch_dir * 0.12f;
        for (i = 1; i < URCH_NECHO; i++)
            if (urch_echo[i].life < urch_echo[best].life)
                best = i;
        urch_echo[best].s = 1.0f;
        urch_echo[best].life = 1.0f;
        urch_echo[best].rot = 0.0f;
        urch_lookv[0] += cos_turns((f32)pc / 12.0f - 0.25f) * 18.0f;
        urch_lookv[1] += sin_turns((f32)pc / 12.0f - 0.25f) * 18.0f;
    }

    {
        f32 tx = 0.5f * sin_turns(t * 0.4166667f * 0.5f) + 0.45f * urch_lev * cos_turns((vis->last_pitch - 48.0f) / 24.0f);
        f32 ty = 0.35f * sin_turns(t * 0.4166667f + 0.2f);
        spring_z(&urch_look[0], &urch_lookv[0], clampf(tx, -0.85f, 0.85f), 14.0f, 0.55f, dt);
        spring_z(&urch_look[1], &urch_lookv[1], clampf(ty, -0.75f, 0.75f), 14.0f, 0.55f, dt);
        spring_z(&urch_kick, &urch_kickv, 0.0f, 20.0f, 0.32f, dt);
    }
    urch_rotv -= urch_rotv * minf(1.0f, dt * 2.4f);
    urch_rot = fractf(urch_rot + dt * (0.0416667f + urch_rotv));
    urch_blink -= dt;
    if (urch_blink < -0.11f)
        urch_blink = 2.0f + 3.0f * (vis->rng ? rng_f(vis->rng) : urch_hsh32((uint32_t)(maxf(0.0f, t) * 20.0f)));
    shut = (urch_blink < 0.0f && urch_lev < 0.35f) ? 0.14f : 1.0f;

    /* Sleek, fierce 5-arm razor starfish geometry (smooth 5 -> 10 FM fold morph, bold negative space) */
    mod_r = 5.0f + 5.0f * smooth01((ratio - 0.24f) / 0.64f);
    idx_fm = 0.10f + depth * (0.24f + 0.16f * urch_lev);
    amp_fm = 42.0f + 16.0f * depth + 12.0f * urch_lev + 7.0f * beat_p;
    R0 = (72.0f + 5.0f * beat_p) * (1.0f + 0.13f * urch_kick);

    for (i = 0; i < URCH_N; i++) {
        f32 th = (f32)i / (f32)URCH_N;
        f32 fm = idx_fm * sin_turns(mod_r * th + t * 0.4166667f);
        f32 sh = urchin_shape(vis->algo, th, fm, depth, t);
        f32 r;
        if (mt < 1.0f)
            sh = lerpf(urchin_shape(vis->algo_prev, th, fm, depth, t), sh, mt);
        r = R0 + amp_fm * sh;
        if (fuzz > 0.12f)
            r += fuzz * fuzz * (1.2f + 1.8f * urch_lev) * sin_turns(20.0f * th + t * 2.5f);
        if (vis->scope && urch_lev > 0.06f) {
            int si = (vis->scope_pos + i * (SCOPE_N / URCH_N)) & (SCOPE_N - 1);
            r += vis->scope[si] * (3.0f + 9.0f * fuzz) * urch_lev;
        }
        urch_rad[i] = r;
        urch_cs[i][0] = cos_turns(th + urch_rot - 0.25f);
        urch_cs[i][1] = sin_turns(th + urch_rot - 0.25f);
    }

    for (j = 0; j < 12; j++) {
        if (urch_bump[j] > 0.02f) {
            f32 cf = fractf((f32)j / 12.0f - urch_rot + 2.0f) * (f32)URCH_N;
            int c = (int)cf;
            for (i = -10; i <= 10; i++) {
                f32 u = 1.0f - absf((f32)(c + i) - cf) / 10.0f;
                if (u > 0.0f)
                    urch_rad[((c + i) % URCH_N + URCH_N) % URCH_N] += urch_bump[j] * 24.0f * u * u;
            }
        }
    }

    for (j = 0; j < 5; j++) {
        int idx = ((j * URCH_N) / 5) % URCH_N;
        tip_x[j] = 120.0f + urch_cs[idx][0] * urch_rad[idx];
        tip_y[j] = 120.0f + urch_cs[idx][1] * urch_rad[idx];
    }

    /* 1. TAIL shockwave echoes expanding past bezel */
    for (i = 0; i < URCH_NECHO; i++) {
        if (urch_echo[i].life <= 0.0f) continue;
        urch_echo[i].s += dt * (0.78f + 0.55f * urch_echo[i].s);
        urch_echo[i].rot += dt * 0.03f;
        urch_echo[i].life -= dt / (0.35f + 1.3f * tail);
        if (urch_echo[i].s > 3.2f)
            urch_echo[i].life = 0.0f;
        if (urch_echo[i].life > 0.02f) {
            f32 cd = cos_turns(-urch_echo[i].rot), sd = sin_turns(-urch_echo[i].rot);
            for (j = 0; j < URCH_N; j++) {
                urch_pts[2 * j] = 120.0f + (urch_cs[j][0] * cd - urch_cs[j][1] * sd) * urch_rad[j] * urch_echo[i].s;
                urch_pts[2 * j + 1] = 120.0f + (urch_cs[j][1] * cd + urch_cs[j][0] * sd) * urch_rad[j] * urch_echo[i].s;
            }
            g_poly(urch_pts, URCH_N, 1, 1.8f, 0.58f * urch_echo[i].life * urch_echo[i].life);
        }
    }

    /* 2. Inner skeletal harmonic rib(s) + 5 flexing barbed tendrils (0..240) */
    for (i = 0; i < URCH_N; i++) {
        urch_pts[2 * i] = 120.0f + urch_cs[i][0] * urch_rad[i] * 0.70f;
        urch_pts[2 * i + 1] = 120.0f + urch_cs[i][1] * urch_rad[i] * 0.70f;
    }
    g_poly(urch_pts, URCH_N, 1, 1.4f, 0.36f + 0.22f * tail);
    if (tail > 0.25f) {
        f32 sc2 = 0.50f;
        for (i = 0; i < URCH_N; i++) {
            urch_pts[2 * i] = 120.0f + urch_cs[i][0] * urch_rad[i] * sc2;
            urch_pts[2 * i + 1] = 120.0f + urch_cs[i][1] * urch_rad[i] * sc2;
        }
        g_poly(urch_pts, URCH_N, 1, 1.1f, 0.24f * (tail - 0.25f));
    }

    for (j = 0; j < 5; j++) {
        f32 bx = tip_x[j], by = tip_y[j];
        f32 dx = bx - 120.0f, dy = by - 120.0f;
        f32 il = rsqrtf(dx * dx + dy * dy + 1e-4f);
        f32 ux = dx * il, uy = dy * il, px = -uy, py = ux;
        f32 lash[2 * 10];
        for (i = 0; i < 10; i++) {
            f32 u = (f32)i / 9.0f;
            f32 r = lerpf(28.0f, 152.0f, u);
            f32 whip = (6.0f + 14.0f * depth + 12.0f * urch_lev) * u * u * sin_turns(u * 1.3f - t * 0.833f + (f32)j * 0.2f);
            lash[2 * i] = 120.0f + ux * r + px * whip;
            lash[2 * i + 1] = 120.0f + uy * r + py * whip;
        }
        g_poly(lash, 10, 0, 2.3f, 0.72f + 0.28f * urch_lev);
        if (algo == 5) {                         /* GLASS: crystalline pentagram chord links */
            int k2 = (j + 2) % 5;
            g_line(tip_x[j], tip_y[j], tip_x[k2], tip_y[k2], 1.1f, 0.24f + 0.20f * urch_lev);
        }
    }

    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, 88.0f + 22.0f * urch_lev, 0.16f + 0.18f * urch_lev + 0.12f * beat_p);
    g_mode(G_MAX);
    for (i = 0; i < URCH_N; i++) {
        urch_pts[2 * i] = 120.0f + urch_cs[i][0] * urch_rad[i];
        urch_pts[2 * i + 1] = 120.0f + urch_cs[i][1] * urch_rad[i];
    }
    g_poly(urch_pts, URCH_N, 1, 3.2f, 1.0f);

    /* 3. Clean High-Voltage FUZZ Corona Arcs Snapping Between Barb Tips */
    {
        f32 arc_str = sat(fuzz * 0.80f + urch_snap * 0.80f + urch_lev * 0.40f + (algo == 7 ? 0.22f : 0.0f));
        if (arc_str > 0.22f) {
            uint32_t seed = (uint32_t)(maxf(0.0f, t) * 20.0f) * 7919u + 131u;
            g_mode(G_ADD);
            for (j = 0; j < 5; j++) {
                int k2 = (j + 1) % 5;
                f32 ax = tip_x[j], ay = tip_y[j], bx = tip_x[k2], by = tip_y[k2];
                f32 dx = bx - ax, dy = by - ay, px = -dy, py = dx, il = rsqrtf(dx * dx + dy * dy + 1.0f);
                f32 bolt[2 * 9];
                if (urch_hsh32(seed + (uint32_t)j * 17u) > 0.25f + 0.55f * arc_str) continue;
                px *= il; py *= il;
                for (i = 0; i < 9; i++) {
                    f32 u = (f32)i / 8.0f;
                    f32 jag = (i == 0 || i == 8) ? 0.0f : (urch_hsh32(seed + (uint32_t)(j * 31 + i)) - 0.5f) * (16.0f + 22.0f * fuzz);
                    bolt[2 * i] = lerpf(ax, bx, u) + px * jag;
                    bolt[2 * i + 1] = lerpf(ay, by, u) + py * jag;
                }
                g_poly(bolt, 9, 0, 1.8f + 1.5f * urch_snap, 0.90f * arc_str);
            }
            g_mode(G_MAX);
        }
    }

    /* 4. Watching Vertical Slit-Eye Core */
    {
        f32 r = 27.0f + 4.0f * urch_kick;
        f32 px = 120.0f + urch_look[0] * 7.0f, py = 120.0f + urch_look[1] * 6.0f;
        f32 slit_w = 2.4f + 4.8f * (1.0f - urch_lev) + (algo == 3 ? 1.6f * urch_lev : 0.0f);
        urchin_eye(r, px, py, slit_w, shut, 0.30f + 0.24f * urch_lev + 0.18f * urch_snap);
    }
}

const InstDef inst_urchin = {
    "URCHIN",
    {255, 96, 64},
    {"RATIO", "DEPTH", "FUZZ", "TAIL"},
    {"KEYS", "BELL", "BASS", "BRASS", "ORGAN", "GLASS", "METAL", "CHAOS"},
    {{20, 45, 8, 45}, 0, {0, 40, 60, 30}, {0, 55, 0, 0}, {18, 3, 20, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.26f,
    urchin_block, urchin_note, urchin_render, 0, urchin_draw,
};
