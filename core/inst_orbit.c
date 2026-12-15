/* h1 - ORBIT: synths from a long way out. Slow strings, a pulsar's ticking filter, tuned dust,
 * radio from a dead probe, an endless riser, a hole. The picture is the view forward: stars coming
 * at you, something large in the middle of the screen that depends on the algorithm, and things
 * going by. Every note throws one more past you, out along the clock hand of its pitch.
 *
 *   K1 SWEEP    the filter                              the thing in the middle grows and brightens
 *   K2 SPIN     how fast everything that turns, turns   the sky rolls, beams and rings turn faster
 *   K3 SHIMMER  octaves glittering on top               more stars, and they twinkle
 *   K4 GRAVITY  notes sag and fall away when let go     a mass bends the starlight around the middle
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 sweep, spin, shimmer, grav, lfo, rate, rise;
} O;
static f32 spin_ph, rise_ph;

/* the order on the knob (NEBULA first); the code below keeps the order they were written in */
static const uint8_t ORDER[NALGO] = {2, 0, 1, 3, 4, 5, 6, 7, 8};

static SMALL void orbit_block(const Blk *b)
{
    f32 dt = b->step;
    O.algo = ORDER[iclamp(b->algo, 0, NALGO - 1)];
    O.sweep = b->k[0];
    O.spin = b->k[1];
    O.shimmer = b->k[2];
    O.grav = b->k[3];
    O.rate = 0.07f * exp2fx(O.spin * 6.2f);      /* 0.07 .. 5 Hz */
    spin_ph = fractf(spin_ph + O.rate * dt);
    O.lfo = tsin(spin_ph);
    rise_ph = fractf(rise_ph + (0.03f + 0.25f * O.spin) * dt);
    O.rise = rise_ph;
}

static SMALL void orbit_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x0B170001u + v->idx * 7919u;
    if (v->env < 0.001f) {
        for (i = 0; i < 14; i++)
            v->s[i] = 0.0f;
        for (i = 0; i < 6; i++)
            v->ph[i] = fractf(v->r1 * (f32)(i + 1) * 0.29f);
    }
    v->s[5] = 0.0f;                              /* how far it has fallen */
    v->s[6] = 1.0f;
    v->s[7] = 0.0f;
}

static void orbit_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf fl, f2;
    f32 dt = (f32)n * b->isr, pitch = v->pitch + b->bend, f, d0, d1, d2, d3, d5 = 0.0f, cut, q = 2.2f, amp = 1.0f, sh = O.shimmer, lo, bp;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3], p4 = v->ph[4], p5 = v->ph[5], pw = 0.5f, tw;
    f32 w0 = 0.0f, w1 = 0.0f, w2 = 0.0f, wa0 = 0.0f, wa1 = 0.0f, wa2 = 0.0f;
    f32 air_env = 0.0f, sub_env = 0.0f, tail_env = 0.0f, hi_g = 0.0f, slfo = 0.0f;
    static const f32 TRIM[NALGO] = {1.05f, 1.0f, 1.6f, 0.62f, 0.72f, 0.65f, 0.55f, 1.0f, 0.85f};
    f32 trim;
    int algo = O.algo, i;

    trim = TRIM[algo];
    /* GRAVITY: a scoop into the note, and once let go it falls */
    if (!v->gate)
        v->s[5] += dt * (0.3f + 2.0f * O.grav) * O.grav;
    pitch -= v->s[5] * 14.0f + O.grav * 2.5f * exp2fx(-v->age * 12.0f);
    if (algo == 7) pitch -= 12.0f + sat(v->age * 0.1f) * 5.0f * O.grav;

    /* SHIMMER: the glitter comes and goes by itself */
    v->s[9] += (rng_f(&v->u[0]) - v->s[9]) * 0.05f;
    tw = sh * (0.35f + 0.9f * v->s[9]);

    cut = 110.0f * exp2fx(O.sweep * 6.6f);
    switch (algo) {
    default:
    case 0:                                      /* SWARM: wide dark 5-osc spectral cloud */
        cut *= 0.58f * exp2fx(O.lfo * 0.75f);
        q = 1.6f;
        amp = sat(v->age * 2.5f);
        pw = 0.5f + 0.25f * O.lfo;
        break;
    case 1: {                                    /* PULSAR: the filter jumps to a new place on every tick */
        f32 tick = fractf(spin_ph * 4.0f + v->r1 * 0.0f);
        if (tick < v->s[7]) v->s[8] = rng_f(&v->u[0]);
        v->s[7] = tick;
        cut *= exp2fx(v->s[8] * 3.2f - 1.2f);
        q = 5.0f;
        amp = 0.55f + 0.45f * exp2fx(-tick * 6.0f);
        break;
    }
    case 2: q = 26.0f; amp = sat(v->age * 2.5f); break;         /* (levelled below, once the pitch is known) */
    case 3:                                      /* IMPACT: -24 st sub-drop + rumble + filtered air burst */
        pitch -= 24.0f * (1.0f - exp2fx(-v->age * (5.5f + 7.5f * O.spin)));
        amp = sat(v->age * 600.0f);
        air_env = exp2fx(-v->age * (5.0f + 5.5f * (1.0f - O.sweep)));
        cut *= 1.4f;
        q = 1.4f;
        break;
    case 4:                                      /* SONAR: deep dub-techno sub-ping + decaying metallic tail */
        pitch += 12.0f * exp2fx(-v->age * 45.0f);
        amp = sat(v->age * 500.0f);
        sub_env = 0.28f + 0.72f * exp2fx(-v->age * 2.4f);
        tail_env = exp2fx(-v->age * (1.1f + 2.2f * (1.0f - O.sweep)));
        q = 2.8f;
        break;
    case 5: {                                    /* DUB SIREN: LFO pitch-swept siren via SPIN rate & SWEEP filter */
        f32 siren_rate = 0.9f * exp2fx(O.spin * 4.0f);
        v->s[12] = fractf(v->s[12] + siren_rate * dt);
        slfo = lerpf(tsin(v->s[12]), softclip(tsin(v->s[12]) * 3.0f), sat((O.spin - 0.5f) * 2.0f));
        pitch += slfo * (4.0f + 5.0f * O.sweep);
        amp = sat(v->age * 400.0f);
        cut = 140.0f * exp2fx(O.sweep * 6.2f) * (0.75f + 0.35f * slfo);
        q = 2.6f + 2.2f * O.sweep;
        break;
    }
    case 6: cut *= 1.0f + 1.5f * O.rise; break;
    case 7: amp = 0.25f + 0.75f * sat(v->age * 0.9f); cut *= 0.5f; break;
    case 8: {                                    /* SHUTTER: smoothed BPM-gated industrial steam/noise riser */
        f32 sh_ph = fractf(v->age * (b->bpm * (1.0f / 15.0f)) * (0.5f + 1.5f * O.spin));
        f32 sg = (sh_ph < (0.35f + 0.45f * O.sweep) ? 1.0f : 0.12f) * (0.45f + 0.55f * O.rise);
        v->s[10] += (sg - v->s[10]) * 0.25f;
        amp = v->s[10];
        cut *= 0.6f + 3.2f * O.rise;
        q = 3.8f;
        break;
    }
    }
    f = mtof(pitch);
    if (algo == 2)                               /* NEBULA: a band of noise an octave down is half as wide: as loud all the same */
        amp *= clampf(sqrtfx(330.0f / maxf(f, 20.0f)), 0.6f, 2.2f);
    d0 = minf(f * b->isr, 0.45f);
    d1 = minf(d0 * 1.0045f, 0.45f);
    d2 = minf(d0 * 2.0f, 0.45f);
    d3 = d0 * 0.5f;
    if (algo == 0) {
        d1 = minf(d0 * exp2fx((0.13f + 0.16f * O.spin) * (1.0f / 12.0f)), 0.45f);
        d2 = minf(d0 * exp2fx((-0.12f - 0.15f * O.spin) * (1.0f / 12.0f)), 0.45f);
        d3 = minf(d0 * 0.501f, 0.45f);
        d5 = minf(d0 * exp2fx((0.24f + 0.28f * O.spin) * (1.0f / 12.0f)), 0.45f);
    } else if (algo == 3) {
        d1 = minf(d0 * 1.008f, 0.45f);
    } else if (algo == 4) {
        d1 = minf(d0 * 1.4142f, 0.45f);
        d2 = minf(d0 * 2.756f, 0.45f);
        d5 = minf(d0 * 5.404f, 0.45f);
        hi_g = sat((0.44f - d0 * 5.404f) * 16.0f);
    } else if (algo == 5) {
        d1 = minf(d0 * 1.003f, 0.45f);
    }
    svf_set(&fl, clampf(cut, 40.0f, 15000.0f), q, b->isr);
    if (algo == 3)
        svf_set(&f2, clampf(cut * (0.6f + 2.8f * air_env), 140.0f, 11000.0f), 1.8f, b->isr);
    else
        svf_set(&f2, clampf(f * 2.0f, 60.0f, 12000.0f), q, b->isr);
    if (algo == 2)
        svf_set(&fl, clampf(f, 60.0f, 9000.0f), q, b->isr);
    if (algo == 6) {                             /* the riser: when it wraps, each saw hands its place to the one below */
        f32 r = O.rise;
        if (r < v->s[11] - 0.5f) { p3 = p1; p1 = p0; p0 = 0.0f; }
        v->s[11] = r;
        w0 = minf(d0 * exp2fx(r - 1.5f), 0.45f); w1 = minf(d0 * exp2fx(r - 0.5f), 0.45f); w2 = minf(d0 * exp2fx(r + 0.5f), 0.45f);
        wa0 = sin_turns(r * (0.5f / 3.0f)); wa1 = sin_turns((r + 1.0f) * (0.5f / 3.0f)); wa2 = sin_turns((r + 2.0f) * (0.5f / 3.0f));
    }

    for (i = 0; i < n; i++) {
        f32 x = 0.0f, nz, y;
        switch (algo) {
        default:
        case 0:                                  /* SWARM: wide dark 5-osc spectral cloud */
            x = 0.24f * (saw_bl(p0, d0) + saw_bl(p1, d1) + saw_bl(p2, d2) + saw_bl(p5, d5)) + 0.28f * pulse_bl(p3, d3, pw);
            SVF_TICK(fl, &v->s[0], x, lo, bp);
            y = softclip((lo + 0.22f * bp * O.sweep) * 1.3f) * 0.9f;
            break;
        case 1:
            x = saw_bl(p0, d0) * 0.8f + saw_bl(p1, d1) * 0.4f;
            SVF_TICK(fl, &v->s[0], x, lo, bp);
            y = lo * 0.5f + bp * 0.25f;
            break;
        case 2: {                                /* NEBULA: noise that has a pitch, and a breath of sine in it */
            f32 b2;
            nz = noise_s(&v->u[0]);
            SVF_TICK(fl, &v->s[0], nz, lo, bp);
            SVF_TICK(f2, &v->s[2], nz, lo, b2);
            y = (bp + 0.6f * b2 * O.sweep) * 0.22f + 0.3f * tsin(p0) * (0.3f + 0.7f * O.sweep);
            break;
        }
        case 3: {                                /* IMPACT: -24 st sub-drop + rumble + filtered air burst */
            f32 sub = tsin(p0) * 0.9f + 0.45f * saw_bl(p1, d1) + 0.25f * tsin(p3);
            f32 rumble = softclip(sub * (1.4f + 1.3f * O.sweep));
            f32 air_lo, air_bp;
            SVF_TICK(fl, &v->s[0], rumble, lo, bp);
            nz = noise_s(&v->u[0]);
            SVF_TICK(f2, &v->s[2], nz, air_lo, air_bp);
            y = softclip((lo * 0.9f + (air_bp * 0.85f + air_lo * 0.35f) * air_env * (0.4f + 0.85f * O.sweep)) * 1.25f);
            break;
        }
        case 4: {                                /* SONAR: deep dub-techno sub-ping + decaying metallic tail */
            f32 fm_idx = (0.35f + 1.4f * O.sweep) * tail_env;
            f32 metal = tsin(p1 + fm_idx * tsin(p2)) * 0.55f + 0.35f * hi_g * tsin(p5);
            SVF_TICK(fl, &v->s[0], metal * (0.7f + 0.3f * O.lfo), lo, bp);
            y = softclip((tsin(p0) * sub_env * 0.85f + (lo * 0.55f + bp * 0.75f) * tail_env * (0.4f + 0.85f * O.sweep)) * 1.25f) * 0.85f;
            break;
        }
        case 5:                                  /* DUB SIREN: LFO pitch-swept siren */
            x = pulse_bl(p0, d0, 0.35f) * 0.65f + saw_bl(p1, d1) * 0.45f + tsin(p0 + 0.35f * tsin(p2)) * 0.25f;
            SVF_TICK(fl, &v->s[0], x, lo, bp);
            y = softclip((lo * 0.7f + bp * 0.55f) * 1.3f);
            break;
        case 6:                                  /* WARP: three saws an octave apart, all climbing, each through a window */
            x = saw_bl(p0, w0) * wa0 + saw_bl(p1, w1) * wa1 + saw_bl(p3, w2) * wa2;
            SVF_TICK(fl, &v->s[0], x * 0.75f, lo, bp);
            y = lo + 0.15f * bp;
            break;
        case 7:
            nz = noise_s(&v->u[0]);
            SVF_TICK(fl, &v->s[0], nz, lo, bp);
            y = tsin(p0 + 0.3f * tsin(p1 * 0.5f)) * 0.9f + lo * 0.5f;
            break;
        case 8:
            nz = noise_s(&v->u[0]);
            SVF_TICK(fl, &v->s[0], nz * 0.85f + saw_bl(p0, d0) * 0.35f, lo, bp);
            y = softclip((bp * 1.4f + lo * 0.4f) * 1.8f) * 0.85f;
            break;
        }
        if (tw > 0.001f)
            y += tw * (0.22f * tsin(p4) + 0.12f * tsin(p4 * 1.5f));
        out[i] = y * amp * trim;
        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        if (algo == 6) { p0 += w0 - d0; p1 += w1; p3 += w2; }
        else { p1 += d1; p3 += d3; }
        if (p1 >= 1.0f) p1 -= 1.0f;
        if (p3 >= 1.0f) p3 -= 1.0f;
        p2 += d2;
        if (p2 >= 1.0f) p2 -= 1.0f;
        p5 += d5;
        if (p5 >= 1.0f) p5 -= 1.0f;
        p4 += d2 * 2.0f > 0.45f ? d2 : d2 * 2.0f;                    /* two octaves up while there is room */
        if (p4 >= 2.0f) p4 -= 2.0f;
    }
    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3; v->ph[4] = p4; v->ph[5] = p5;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define NS 40
#define NFLARE 6
static struct { f32 ang, rad, spd, phase; } star[NS];
static struct { f32 ang, age, v; } flare[NFLARE];
static f32 spin_ph, rev_ph, pop, popv, lens, ping[4], ping_a[4], lev_s;
static uint32_t seen;
static int flare_i, ready;

static f32 hsh(uint32_t n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return (f32)(n & 0xFFFFu) * (1.0f / 65536.0f);
}

static void lensed(f32 *x, f32 *y, f32 bh_collapse)
{
    f32 dx = *x - 120.0f, dy = *y - 120.0f, r2 = dx * dx + dy * dy, k;
    if ((lens < 1.0f && bh_collapse < 0.02f) || r2 < 4.0f)
        return;
    if (bh_collapse > 0.01f) {
        f32 r = sqrtfx(r2);
        f32 pull = clampf(1.0f - bh_collapse * (42.0f / maxf(r, 22.0f)), 0.22f, 1.0f);
        f32 twist = bh_collapse * (26.0f / maxf(r, 20.0f)) * 0.25f;
        f32 cs = cos_turns(twist), sn = sin_turns(twist);
        *x = 120.0f + (dx * cs - dy * sn) * pull;
        *y = 120.0f + (dx * sn + dy * cs) * pull;
        return;
    }
    k = 1.0f + lens * lens / maxf(r2, 220.0f);
    *x = 120.0f + dx * k;
    *y = 120.0f + dy * k;
}

static APART void draw_rot_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, f32 rot_turns, f32 w, f32 a)
{
    const int N = 40;
    f32 cr = cos_turns(rot_turns), sr = sin_turns(rot_turns);
    f32 lx = 0.0f, ly = 0.0f;
    int i;
    for (i = 0; i <= N; i++) {
        f32 t = (f32)i / (f32)N;
        f32 ex = rx * cos_turns(t), ey = ry * sin_turns(t);
        f32 x = cx + ex * cr - ey * sr;
        f32 y = cy + ex * sr + ey * cr;
        if (i > 0)
            g_line(lx, ly, x, y, w, a);
        lx = x;
        ly = y;
    }
}

static void ellipse_pt(f32 cx, f32 cy, f32 rx, f32 ry, f32 rot_turns, f32 t, f32 *ox, f32 *oy)
{
    f32 cr = cos_turns(rot_turns), sr = sin_turns(rot_turns);
    f32 ex = rx * cos_turns(t), ey = ry * sin_turns(t);
    *ox = cx + ex * cr - ey * sr;
    *oy = cy + ex * sr + ey * cr;
}

static APART void centre_algo(int algo, f32 a, f32 t, f32 spin_fwd, f32 core_r, f32 sweep, f32 lev, f32 beat_p)
{
    f32 xy[2 * 13];
    int i, k;
    if (a < 0.02f)
        return;
    switch (algo) {
    default:
    case 0: {                                    /* DRIFT: banded equatorial ring + sweeping outer moon */
        f32 mo = fractf(spin_fwd * 0.65f);
        f32 mx = 120.0f + cos_turns(mo) * core_r * 2.5f;
        f32 my = 120.0f + sin_turns(mo) * core_r * 0.72f;
        g_ellipse(120.0f, 120.0f, core_r * 2.1f, core_r * 0.56f, 1.4f, a * 0.65f);
        g_disc(mx, my, 2.2f + sweep * 1.4f, a * 0.90f);
        break;
    }
    case 1:                                      /* PULSAR: twin rotating full-screen lighthouse beams */
        for (k = 0; k < 2; k++) {
            for (i = 0; i < 4; i++) {
                f32 an = spin_fwd * 1.8f + (f32)k * 0.5f - (f32)i * 0.009f;
                f32 wd = 0.0045f + 0.0025f * (f32)i;
                xy[0] = 120.0f; xy[1] = 120.0f;
                xy[2] = 120.0f + cos_turns(an - wd) * 185.0f; xy[3] = 120.0f + sin_turns(an - wd) * 185.0f;
                xy[4] = 120.0f + cos_turns(an + wd) * 185.0f; xy[5] = 120.0f + sin_turns(an + wd) * 185.0f;
                g_fill(xy, 3, a * (0.40f - 0.08f * (f32)i) * (0.5f + 0.5f * sweep + 0.3f * beat_p));
            }
        }
        break;
    case 2:                                      /* NEBULA: twin swirling stardust spiral arms */
        for (k = 0; k < 2; k++) {
            for (i = 0; i < 22; i++) {
                f32 u = (f32)i / 21.0f;
                f32 an = u * 0.85f + (f32)k * 0.5f + spin_fwd * 0.55f;
                f32 r = (core_r + 6.0f) + u * (74.0f + 22.0f * sweep);
                f32 px = 120.0f + cos_turns(an) * r + (hsh((uint32_t)(i * 2 + k)) - 0.5f) * 9.0f * u;
                f32 py = 120.0f + sin_turns(an) * r + (hsh((uint32_t)(i * 2 + k) + 99u) - 0.5f) * 9.0f * u;
                g_disc(px, py, 0.8f + 1.5f * hsh((uint32_t)i + 7u) + lev, a * (0.75f - 0.45f * u));
            }
        }
        break;
    case 3: {                                    /* COMET: sweeping occult plasma comet orbiting core */
        f32 an = spin_fwd * 0.7f;
        f32 hx = 120.0f + cos_turns(an) * (76.0f + 14.0f * sweep);
        f32 hy = 120.0f + sin_turns(an) * (46.0f + 10.0f * sweep);
        f32 dx = hx - 120.0f, dy = hy - 120.0f;
        f32 il = rsqrtf(dx * dx + dy * dy + 0.01f);
        g_comet(hx, hy, 4.0f + 2.0f * sweep + 1.5f * lev, dx * il, dy * il, 44.0f + 36.0f * sweep, 18.0f * sin_turns(an + 0.15f), a, t, 0.37f);
        break;
    }
    case 4:                                      /* QUASAR: blazing edge-to-edge polar jets */
        for (k = -1; k <= 1; k += 2) {
            f32 L = 46.0f + 62.0f * sweep + 30.0f * lev + 12.0f * beat_p;
            g_mode(G_ADD);
            g_beam(120.0f, 120.0f, 120.0f + 3.0f * sin_turns(t * 1.3f) * (f32)k, 120.0f + (f32)k * L,
                   4.5f, 0.8f, a * 0.72f, 0.0f, 0.6f);
            g_mode(G_MAX);
            g_line(120.0f, 120.0f, 120.0f + 3.0f * sin_turns(t * 1.3f) * (f32)k, 120.0f + (f32)k * L, 2.0f, a);
        }
        break;
    case 5:                                      /* RADIO: directional telemetry sonar arcs */
        for (i = 0; i < 4; i++) {
            if (ping[i] < 1.0f) {
                f32 r = core_r + 6.0f + ping[i] * 110.0f;
                g_arc(120.0f, 120.0f, r, ping_a[i] - 0.08f, ping_a[i] + 0.08f, 1.5f, a * (1.0f - ping[i]));
                g_arc(120.0f, 120.0f, r - 7.0f, ping_a[i] - 0.05f, ping_a[i] + 0.05f, 1.0f, a * (1.0f - ping[i]) * 0.65f);
            }
        }
        break;
    case 6:                                      /* WARP: expanding dodecagonal hyperspace tunnel */
        for (k = 0; k < 6; k++) {
            f32 u = ((f32)k + fractf(spin_fwd * 1.8f)) / 6.0f;
            f32 r = (core_r * 0.9f) * exp2fx(u * 2.8f);
            for (i = 0; i < 12; i++) {
                f32 an = (f32)i / 12.0f + ((k & 1) ? spin_fwd : -spin_fwd) * 0.3f;
                xy[2 * i] = 120.0f + cos_turns(an) * r;
                xy[2 * i + 1] = 120.0f + sin_turns(an) * r;
            }
            g_poly(xy, 12, 1, 1.0f + 1.4f * u, a * sat(u * 3.0f) * (1.0f - 0.35f * u) * 0.72f);
        }
        break;
    case 7:                                      /* HOLE: intensified abyssal photon ring & accretion glow */
        g_mode(G_ADD);
        g_glow(120.0f, 120.0f, core_r * 3.1f, a * (0.45f + 0.35f * lev));
        g_mode(G_MAX);
        g_ring(120.0f, 120.0f, core_r * 1.25f, 1.2f, a * 0.65f);
        break;
    }
}

/* (hidden) hold one note, alone, for twenty seconds: a call going out. Something comes to see who is calling,
 * has a look, and is gone, and does not come again for ten minutes. (It was five seconds and every time:
 * HOLE, DRIFT and RADIO are drones, held that long all the time, #62.) */
#define UFO_HOLD 20.0f
#define UFO_AGAIN 600.0f
static f32 ufo, ufo_last = -UFO_AGAIN;
static int ufo_done;

static APART void event_horizon_trigger(const Vis *vis)
{
    f32 t = vis->t;
    int i, held = 0;
    f32 age = 0.0f;
    for (i = 0; i < NVOICE; i++)
        if (vis->v[i].on && vis->v[i].gate && !vis->v[i].seq) {
            held++;
            age = vis->v[i].age;
        }
    if (!held)
        ufo_done = 0;
    if (held == 1 && age > UFO_HOLD && !ufo_done && EGGS_ON && t - ufo_last > UFO_AGAIN) {
        ufo_done = 1;
        ufo_last = t;
        ufo = 1.0f;
        eng_cue(CUE_ORBIT);
    }
}

static SMALL void orbit_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t, sweep = vis->k[0], spin = vis->k[1], shimmer = vis->k[2], grav = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 rate = 0.045f + 0.36f * spin * spin;
    f32 spin_fwd, spin_rev, ry_warp, flare_max = 0.0f, core_r, pinch;
    f32 bh_env = 0.0f, bh_jet = 0.0f, bh_collapse = 0.0f, u_egg = 0.0f;
    int i, k, ns = 16 + (int)(shimmer * 24.0f), algo = ORDER[vis->algo];

    if (!ready || vis->fresh) {
        for (i = 0; i < NS; i++) {
            star[i].ang = hsh((uint32_t)i * 11u + 3u);
            star[i].rad = 42.0f + 98.0f * hsh((uint32_t)i * 17u + 9u);
            star[i].spd = 0.22f * (1.0f + (f32)(i % 2));
            star[i].phase = hsh((uint32_t)i * 23u + 5u);
        }
        for (i = 0; i < NFLARE; i++)
            flare[i].age = 10.0f;
        for (i = 0; i < 4; i++)
            ping[i] = 1.0f;
        seen = vis->notes;
        pop = popv = ufo = lev_s = 0.0f;
        ready = 1;
    }

    event_horizon_trigger(vis);
    if (ufo > 0.0f) {
        u_egg = 1.0f - ufo;
        ufo = maxf(0.0f, ufo - dt * 0.19f);
        if (u_egg < 0.22f) {
            bh_collapse = smooth01(u_egg / 0.22f);
            bh_env = bh_collapse * 0.70f;
        } else if (u_egg <= 0.82f) {
            bh_env = 1.0f;
            bh_collapse = 1.0f;
            if (u_egg >= 0.28f)
                bh_jet = smooth01((u_egg - 0.28f) / 0.14f);
        } else {
            f32 d = 1.0f - smooth01((u_egg - 0.82f) / 0.18f);
            bh_env = d;
            bh_jet = d * 0.7f;
            bh_collapse = d;
        }
    }

    lev_s += (sat(vis->level * 3.0f) - lev_s) * minf(1.0f, dt * 8.0f);

    if (vis->notes != seen) {
        int pc = ((int)(vis->last_pitch + 0.5f) % 12 + 12) % 12, best = 0;
        f32 ang = (f32)pc / 12.0f - 0.25f;
        seen = vis->notes;
        popv += 3.2f;
        flare[flare_i].ang = ang;
        flare[flare_i].age = 0.0f;
        flare[flare_i].v = 0.72f + 0.28f * sweep;
        flare_i = (flare_i + 1) % NFLARE;
        for (i = 1; i < 4; i++)
            if (ping[i] > ping[best])
                best = i;
        ping[best] = 0.0f;
        ping_a[best] = ang;
    }

    for (i = 0; i < 4; i++)
        ping[i] = minf(1.0f, ping[i] + dt * 0.75f);
    for (i = 0; i < NFLARE; i++)
        flare[i].age += dt;
    spring_z(&pop, &popv, 0.0f, 16.0f, 0.35f, dt);

    spin_ph += dt * rate * (1.0f + 2.4f * bh_env);
    if (spin_ph > 4096.0f) spin_ph -= 4096.0f;
    rev_ph -= dt * rate * (1.0f + 2.4f * bh_env);
    if (rev_ph < -4096.0f) rev_ph += 4096.0f;
    lens += ((grav * 32.0f + (algo == 7 ? 16.0f : 0.0f)) - lens) * minf(1.0f, dt * 5.0f);

    spin_fwd = spin_ph + 0.04f * sin_turns(spin_ph);
    spin_rev = rev_ph - 0.04f * sin_turns(spin_ph);
    pinch = 1.0f - 0.14f * bh_collapse;

    /* Full-screen occult coordinate crosshairs (0..240) */
    g_line(0.0f, 0.0f, 239.0f, 239.0f, 1.0f, 0.10f + 0.08f * sweep);
    g_line(239.0f, 0.0f, 0.0f, 239.0f, 1.0f, 0.10f + 0.08f * sweep);
    g_line(120.0f, 0.0f, 120.0f, 239.0f, 1.0f, 0.12f);
    g_line(0.0f, 120.0f, 239.0f, 120.0f, 1.0f, 0.12f);

    /* Swirling starfield with GRAVITY lensing, Event Horizon streaks & SHIMMER cross-flares */
    for (i = 0; i < ns; i++) {
        f32 sa = star[i].ang + spin_fwd * star[i].spd;
        f32 sx = 120.0f + cos_turns(sa) * star[i].rad;
        f32 sy = 120.0f + sin_turns(sa) * star[i].rad;
        f32 tw = 0.45f + 0.55f * sin_turns(t * 0.85f + star[i].phase);
        f32 star_a = (0.20f + 0.52f * shimmer + 0.20f * sweep) * tw;
        lensed(&sx, &sy, bh_collapse);
        if (bh_collapse > 0.15f) {
            f32 dx = sx - 120.0f, dy = sy - 120.0f;
            f32 r = sqrtfx(dx * dx + dy * dy + 1.0f);
            f32 tx = -dy / r, ty = dx / r;
            f32 arc_l = bh_collapse * clampf(220.0f / maxf(r, 18.0f), 1.5f, 11.0f);
            g_line(sx - tx * arc_l, sy - ty * arc_l, sx + tx * arc_l, sy + ty * arc_l, 1.3f, sat(star_a * 1.25f));
        } else {
            g_disc(sx, sy, 0.8f + 0.9f * tw, star_a);
            if ((i % 4) == 0 && shimmer > 0.14f) {
                f32 fl = (2.4f + 4.8f * shimmer) * tw;
                g_line(sx - fl, sy, sx + fl, sy, 1.0f, star_a);
                g_line(sx, sy - fl, sx, sy + fl, 1.0f, star_a);
            }
        }
    }

    if (lens > 4.0f)
        g_ring(120.0f, 120.0f, 24.0f + lens * 1.4f, 1.0f, 0.20f * sat((lens - 4.0f) * 0.08f));

    /* Precision astrolabe rings & 24 rotating degree ticks */
    g_ring(120.0f, 120.0f, 115.0f * pinch, 1.3f, 0.38f + 0.28f * sweep + 0.16f * beat_p);
    g_ring(120.0f, 120.0f, 84.0f * pinch, 1.1f, 0.28f + 0.24f * sweep);
    g_ring(120.0f, 120.0f, 54.0f * pinch, 1.2f, 0.36f + 0.20f * beat_p);
    g_arc(120.0f, 120.0f, 34.0f, spin_rev, spin_rev + 0.62f, 1.3f, 0.42f + 0.30f * sweep);

    for (i = 0; i < 24; i++) {
        f32 a = spin_rev + (f32)i / 24.0f;
        f32 c = cos_turns(a), s = sin_turns(a);
        f32 len = (i % 3 == 0) ? 9.0f : 4.5f;
        g_line(120.0f + c * (115.0f * pinch - len), 120.0f + s * (115.0f * pinch - len),
               120.0f + c * (115.0f * pinch), 120.0f + s * (115.0f * pinch),
               (i % 3 == 0) ? 1.5f : 1.0f, 0.42f + 0.35f * sweep);
    }

    /* Counter-rotating tilted occult ellipses & octagram squares */
    ry_warp = (40.0f + 24.0f * sweep + 8.0f * grav) * (1.0f - 0.25f * bh_collapse);
    draw_rot_ellipse(120.0f, 120.0f, 113.0f * pinch, ry_warp, 0.09f + spin_fwd * 0.5f, 1.2f, 0.44f + 0.30f * sweep);
    draw_rot_ellipse(120.0f, 120.0f, 113.0f * pinch, ry_warp, -0.09f + spin_rev * 0.5f, 1.2f, 0.44f + 0.30f * sweep);

    for (i = 0; i < 2; i++) {
        f32 base_rot = (i == 0 ? spin_fwd : spin_rev) + (f32)i * 0.125f;
        f32 r_oct = (54.0f - (f32)i * 6.0f) * (1.0f - 0.15f * bh_collapse);
        f32 q[8];
        for (k = 0; k < 4; k++) {
            f32 ang = base_rot + (f32)k * 0.25f;
            q[k * 2] = 120.0f + cos_turns(ang) * r_oct;
            q[k * 2 + 1] = 120.0f + sin_turns(ang) * r_oct;
        }
        g_poly(q, 4, 1, 1.1f, 0.34f + 0.34f * sweep + 0.15f * beat_p);
    }

    for (k = 0; k < 3; k++) {
        f32 t0 = spin_fwd * (1.0f + (f32)k) + (f32)k * 0.33f;
        g_arc(120.0f, 120.0f, 70.0f + (f32)k * 14.0f, t0, t0 + 0.22f, 1.8f, 0.52f + 0.35f * sweep);
    }

    /* Expanding note shockwaves & 4-way G_ADD eclipse flare beams */
    for (i = 0; i < NFLARE; i++) {
        f32 u = flare[i].age * 1.45f;
        f32 e, r_sh;
        if (u >= 1.0f)
            continue;
        e = (1.0f - u) * flare[i].v;
        flare_max = maxf(flare_max, e);
        r_sh = 22.0f + 114.0f * ease_out(u);
        g_ring(120.0f, 120.0f, r_sh, 1.8f * e + 0.8f, e * 0.85f);
        if (e > 0.12f) {
            g_mode(G_ADD);
            for (k = 0; k < 4; k++) {
                f32 ang = flare[i].ang + (f32)k * 0.25f + spin_fwd * 0.25f;
                f32 c = cos_turns(ang), s = sin_turns(ang);
                f32 len = 46.0f + 78.0f * e;
                g_beam(120.0f + c * 21.0f, 120.0f + s * 21.0f,
                       120.0f + c * len, 120.0f + s * len,
                       5.5f * e, 0.5f, e * 0.88f, 0.0f, 0.8f);
            }
            g_mode(G_MAX);
        }
    }

    core_r = (18.0f + 9.0f * sweep + 3.0f * flare_max + (algo == 7 ? 5.0f : 0.0f)) * (1.0f + 0.10f * pop);
    if (bh_collapse > 0.02f) {
        if (u_egg <= 0.16f)
            core_r *= lerpf(1.0f, 0.36f, smooth01(u_egg / 0.16f));
        else if (u_egg <= 0.28f)
            core_r = lerpf(core_r * 0.36f, 17.5f, smooth01((u_egg - 0.16f) / 0.12f));
        else
            core_r = lerpf(core_r, 17.5f, bh_env);
    }

    /* Algo-specific centerpiece layer (crossfaded via algo_t) */
    if (mt < 1.0f)
        centre_algo(ORDER[vis->algo_prev], 1.0f - mt, t, spin_fwd, core_r, sweep, lev_s, beat_p);
    centre_algo(algo, mt, t, spin_fwd, core_r, sweep, lev_s, beat_p);

    /* Event Horizon Easter Egg: Gravitational Lensing Einstein Rings + Twin Relativistic Polar Jets */
    if (bh_env > 0.02f) {
        g_mode(G_ADD);
        for (i = 0; i < 24; i++) {
            f32 u = fractf(hsh((uint32_t)i + 301u) + t * (0.95f + 0.45f * bh_env));
            f32 r = lerpf(84.0f, core_r + 1.5f, u * u);
            f32 an = hsh((uint32_t)i + 340u) + u * 0.45f + spin_fwd * 0.6f;
            f32 an0 = an - 0.06f;
            g_beam(120.0f + cos_turns(an0) * (r + 10.0f), 120.0f + sin_turns(an0) * (r + 10.0f),
                   120.0f + cos_turns(an) * r, 120.0f + sin_turns(an) * r,
                   1.4f, 0.6f, 0.0f, 0.72f * bh_env * u, 0.4f);
        }
        g_mode(G_MAX);

        for (k = 0; k < 3; k++) {
            f32 er = core_r * (1.28f + (f32)k * 0.42f) + 2.5f * sin_turns(t * 2.5f + (f32)k * 0.25f);
            g_ring(120.0f, 120.0f, er, 2.0f - (f32)k * 0.4f, (0.92f - (f32)k * 0.22f) * bh_env);
            g_arc(120.0f, 120.0f, er + 4.0f, spin_fwd + (f32)k * 0.3f, spin_fwd + (f32)k * 0.3f + 0.28f,
                  1.4f, 0.78f * bh_env);
        }

        if (bh_jet > 0.02f) {
            for (k = -1; k <= 1; k += 2) {
                f32 L = 122.0f * ease_out(bh_jet);
                f32 w_tip = 11.0f * bh_jet;
                f32 y_end = 120.0f + (f32)k * L;
                f32 wob = 2.5f * sin_turns(t * 3.0f) * (f32)k;
                int j;
                g_mode(G_ADD);
                g_beam(120.0f, 120.0f, 120.0f + wob, y_end, 4.5f, w_tip * 1.9f, 0.96f * bh_jet, 0.35f * bh_jet, 0.85f);
                g_beam(120.0f, 120.0f, 120.0f + wob, y_end, 2.2f, 4.0f, 1.0f * bh_jet, 0.65f * bh_jet, 0.25f);
                for (j = 0; j < 4; j++) {
                    f32 ku = fractf(t * 2.8f + (f32)j * 0.25f);
                    f32 ky = 120.0f + (f32)k * (core_r + ku * (L - core_r));
                    f32 kx = 120.0f + sin_turns(ku * 2.0f + (f32)j * 0.25f) * (3.5f * ku + 1.0f);
                    g_disc(kx, ky, 2.6f * (1.0f - ku * 0.4f) * bh_jet, (1.0f - ku * 0.5f) * bh_jet);
                }
                g_mode(G_MAX);
                g_line(120.0f, 120.0f, 120.0f + wob, y_end, 2.2f, bh_jet);
            }
        }
    }

    /* Central black singularity eclipse core */
    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, core_r * (2.5f + 1.2f * bh_env),
           sat(0.34f + 0.42f * sweep + 0.52f * flare_max + 0.14f * lev_s + 0.55f * bh_env));
    g_mode(G_PAINT);
    g_disc(120.0f, 120.0f, core_r, 0.0f);
    g_mode(G_MAX);
    g_ring(120.0f, 120.0f, core_r, 1.8f + 1.2f * flare_max + 1.2f * bh_env, sat(0.92f + 0.08f * flare_max + 0.08f * bh_env));
    if (bh_env < 0.2f)
        g_ring(120.0f, 120.0f, core_r * 0.55f, 1.0f, (0.22f + 0.35f * flare_max) * (1.0f - bh_env * 5.0f));

    /* 4 Distinct Orbiting Occult Planetary Sigils with motion trails */
    for (i = 0; i < 4; i++) {
        f32 px, py, tx, ty, t_cur, pr;
        int seg;
        if (i < 2) {
            f32 r_orb = ((i == 0) ? 84.0f : 115.0f) * pinch;
            f32 dir = (i == 0) ? 1.0f : -1.0f;
            t_cur = dir * spin_fwd + (f32)i * 0.42f;
            px = 120.0f + cos_turns(t_cur) * r_orb;
            py = 120.0f + sin_turns(t_cur) * r_orb;
            for (seg = 0; seg < 8; seg++) {
                f32 dt0 = t_cur - dir * (f32)seg * 0.020f;
                f32 dt1 = t_cur - dir * (f32)(seg + 1) * 0.020f;
                f32 a = (1.0f - (f32)seg / 8.0f) * (0.65f + 0.35f * sweep);
                g_line(120.0f + cos_turns(dt0) * r_orb, 120.0f + sin_turns(dt0) * r_orb,
                       120.0f + cos_turns(dt1) * r_orb, 120.0f + sin_turns(dt1) * r_orb,
                       2.6f - (f32)seg * 0.24f, a);
            }
        } else {
            f32 rot_e = (i == 2 ? 0.09f + spin_fwd * 0.5f : -0.09f + spin_rev * 0.5f);
            f32 dir = (i == 2) ? 1.0f : -1.0f;
            f32 lx, ly;
            t_cur = dir * (spin_ph * 2.0f) + (f32)i * 0.27f;
            ellipse_pt(120.0f, 120.0f, 113.0f * pinch, ry_warp, rot_e, t_cur, &px, &py);
            lx = px; ly = py;
            for (seg = 1; seg <= 8; seg++) {
                f32 a = (1.0f - (f32)seg / 8.0f) * (0.68f + 0.32f * sweep);
                ellipse_pt(120.0f, 120.0f, 113.0f * pinch, ry_warp, rot_e, t_cur - dir * (f32)seg * 0.020f, &tx, &ty);
                g_line(lx, ly, tx, ty, 2.4f - (f32)seg * 0.22f, a);
                lx = tx;
                ly = ty;
            }
        }

        pr = 4.8f + 2.2f * flare_max;
        g_mode(G_PAINT);
        g_disc(px, py, pr + 2.2f, 0.0f);
        g_mode(G_MAX);
        if (i == 0) {
            f32 d[8] = {px, py - pr * 1.5f, px + pr * 1.5f, py, px, py + pr * 1.5f, px - pr * 1.5f, py};
            g_poly(d, 4, 1, 1.3f, 0.95f);
            g_disc(px, py, pr * 0.45f, 1.0f);
        } else if (i == 1) {
            g_disc(px, py, pr * 0.6f, 1.0f);
            g_arc(px, py, pr * 1.5f, t_cur + 0.15f, t_cur + 0.72f, 1.3f, 0.9f);
        } else if (i == 2) {
            g_disc(px, py, pr * 0.55f, 1.0f);
            g_ring(px, py, pr + 2.2f, 1.2f, 0.88f);
            g_line(px - pr * 1.8f, py, px + pr * 1.8f, py, 1.0f, 0.8f);
            g_line(px, py - pr * 1.8f, px, py + pr * 1.8f, 1.0f, 0.8f);
        } else {
            f32 tri[6];
            for (k = 0; k < 3; k++) {
                f32 ta = spin_fwd + (f32)k * (1.0f / 3.0f);
                tri[k * 2] = px + cos_turns(ta) * (pr * 1.45f);
                tri[k * 2 + 1] = py + sin_turns(ta) * (pr * 1.45f);
            }
            g_poly(tri, 3, 1, 1.3f, 0.95f);
            g_disc(px, py, 2.0f, 1.0f);
        }
    }

    g_mode(G_MAX);
}

const InstDef inst_orbit = {
    "ORBIT",
    {206, 224, 255},
    {"SWEEP", "SPIN", "SHIMMER", "GRAVITY"},
    {"NEBULA PAD", "SWARM PAD", "PULSAR LFO", "ORBIT DROP", "SONAR PING", "DUB SIREN", "WARP RISER", "BLACK HOLE", "GATE CHOP"},
    {{55, 30, 35, 15}, 0, {34, 60, 85, 72}, {0, 55, 0, 0}, {30, 5, 66, 52}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    orbit_block, orbit_note, orbit_render, 0, orbit_draw,
};
