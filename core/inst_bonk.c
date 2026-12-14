/* h1 - BONK: the drum kit. Twelve drums, one on every note of the octave (the octave you play it
 * in tunes it), each of them a synthesised hit: a tone that drops, a burst of filtered noise, a
 * cluster of clashing squares, in different amounts. The picture is a composition of twelve
 * shapes, one a drum; hit one and it fills, jumps and throws a ring. The algorithm is the kit,
 * and it re-hangs the whole composition.
 *
 *   C kick  C# rim  D snare  D# clap  E low tom  F mid tom  F# hat  G high tom
 *   G# shaker  A cowbell  A# open hat  B crash
 *
 *   K1 TUNE    every drum up or down                   the shapes shrink or grow
 *   K2 DECAY   how long they ring                      how long a hit glows, how far its ring goes
 *   K3 PUNCH   the pitch drop, the click, the drive    how hard a shape jumps, how heavy its line
 *   K4 DIRT    noise, grit and crushed samples         grain eats the print, the edges shake
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
enum { KICK, RIM, SNARE, CLAP, TOML, TOMM, HAT, TOMH, SHAKE, COW, OHAT, CRASH, NDRUM };

typedef struct Drum {
    f32 f0, sweep, tsw, tdec, tone;              /* the tone: Hz, octaves of drop, its time, decay, level */
    f32 nlev, nfc, nq, ndec;                     /* the noise: level, filter Hz, Q, decay */
    f32 mlev, mdec;                              /* the metal: level, decay */
    uint8_t nmode;                               /* 0 low-pass, 1 band-pass, 2 high-pass */
} Drum;

static const Drum DRUMS[NDRUM] = {
    /* f0   sweep  tsw    tdec   tone  nlev  nfc    nq   ndec   mlev  mdec  mode */
    {48.0f, 2.2f, 0.030f, 0.34f, 1.0f, 0.10f, 2500, 0.7f, 0.012f, 0.0f, 0.0f, 0},     /* kick */
    {470.0f, 0.3f, 0.004f, 0.022f, 0.7f, 0.5f, 3200, 2.5f, 0.012f, 0.25f, 0.02f, 1},  /* rim */
    {186.0f, 0.7f, 0.014f, 0.10f, 0.6f, 0.9f, 4200, 0.8f, 0.15f, 0.0f, 0.0f, 1},      /* snare */
    {0.0f, 0.0f, 0.01f, 0.01f, 0.0f, 1.0f, 1300, 1.6f, 0.17f, 0.0f, 0.0f, 1},         /* clap */
    {88.0f, 0.9f, 0.05f, 0.30f, 1.0f, 0.12f, 900, 0.8f, 0.04f, 0.0f, 0.0f, 0},        /* low tom */
    {132.0f, 0.8f, 0.045f, 0.24f, 1.0f, 0.12f, 1200, 0.8f, 0.035f, 0.0f, 0.0f, 0},    /* mid tom */
    {0.0f, 0.0f, 0.01f, 0.01f, 0.0f, 0.25f, 9000, 0.8f, 0.03f, 0.9f, 0.038f, 2},      /* hat */
    {196.0f, 0.7f, 0.04f, 0.19f, 1.0f, 0.12f, 1700, 0.8f, 0.03f, 0.0f, 0.0f, 0},      /* high tom */
    {0.0f, 0.0f, 0.01f, 0.01f, 0.0f, 0.8f, 6800, 1.4f, 0.06f, 0.0f, 0.0f, 1},         /* shaker */
    {540.0f, 0.0f, 0.01f, 0.2f, 0.0f, 0.0f, 2000, 1.0f, 0.01f, 1.0f, 0.2f, 1},        /* cowbell: two of the squares only */
    {0.0f, 0.0f, 0.01f, 0.01f, 0.0f, 0.2f, 9000, 0.8f, 0.3f, 0.9f, 0.42f, 2},         /* open hat */
    {0.0f, 0.0f, 0.01f, 0.01f, 0.0f, 0.5f, 6000, 0.6f, 0.9f, 0.8f, 1.1f, 2},          /* crash */
};

typedef struct Kit {
    f32 pitch, sweep, dec, noise, bright;        /* multipliers */
    f32 fm, crush;                               /* the tone bends itself; samples held */
    uint8_t wave;                                /* 0 sine, 1 hollow, 2 square */
    int8_t updown;                               /* -1: the pitch rises into the note instead */
} Kit;

static const Kit KITS[NALGO] = {
    {1.0f, 1.0f, 1.25f, 0.85f, 0.85f, 0.0f, 0.0f, 0, 1},      /* BOOM */
    {1.15f, 1.5f, 0.6f, 1.1f, 1.3f, 0.15f, 0.0f, 0, 1},       /* SNAP */
    {0.92f, 0.9f, 0.9f, 1.2f, 0.6f, 0.2f, 0.75f, 0, 1},       /* DUST */
    {1.9f, 0.25f, 0.5f, 0.2f, 0.7f, 0.0f, 0.0f, 1, 1},        /* WOOD */
    {1.45f, 0.4f, 1.0f, 0.5f, 1.35f, 2.0f, 0.0f, 0, 1},       /* TIN */
    {1.3f, 0.5f, 1.3f, 0.3f, 0.8f, 0.5f, 0.0f, 0, -1},        /* TABLA */
    {2.2f, 3.0f, 1.0f, 0.3f, 1.2f, 0.0f, 0.15f, 2, 1},        /* ZAP */
    {1.0f, 0.6f, 0.8f, 1.6f, 1.0f, 1.1f, 0.4f, 1, 1},         /* JUNK */
};

static struct {
    int algo;
    f32 tune, dec, punch, dirt;
} K;
static uint32_t hat_gen;
static const f32 METAL[6] = {1.0f, 1.4471f, 1.6170f, 1.9265f, 2.5028f, 2.6637f};

static void bonk_block(const Blk *b)
{
    K.algo = b->algo;
    K.tune = (b->k[0] - 0.5f) * 24.0f;
    K.dec = exp2fx((b->k[1] - 0.5f) * 5.4f);
    K.punch = b->k[2];
    K.dirt = b->k[3];
}

static void bonk_note(Voice *v, const Blk *b)
{
    int type = v->note % 12, i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0xB0A7C0DEu + v->idx * 977u;
    v->s[8] = (f32)type;
    v->s[4] = v->s[5] = v->s[6] = v->s[7] = 1.0f;
    v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
    v->s[9] = 0.0f;
    v->s[11] = 0.0f;
    v->s[13] = 1.0f;
    for (i = 0; i < 6; i++)
        v->ph[i] = fractf(v->r1 * (f32)(i + 1) * 0.37f);
    v->u[1] = 0;
    if (type == HAT)
        hat_gen++;
    v->u[2] = hat_gen;
    v->pan = type == KICK || type == SNARE ? 0.0f : clampf(((f32)type - 5.5f) * 0.11f, -0.6f, 0.6f);
}

static void bonk_render(Voice *v, const Blk *b, f32 *out, int n)
{
    int type = (int)v->s[8], i, j;
    const Drum *d = &DRUMS[type >= 0 && type < NDRUM ? type : 0];
    const Kit *k = &KITS[K.algo];
    Svf fn, fm;
    f32 oct = ((f32)v->note - 60.0f - (f32)type) * (1.0f / 12.0f);     /* which octave it was played in */
    f32 semis = K.tune + oct * 5.0f + b->bend + (K.algo == 7 ? (v->r1 - 0.5f) * 9.0f : 0.0f);
    f32 ratio = k->pitch * exp2fx(semis * (1.0f / 12.0f));
    f32 dec = K.dec * k->dec * (type == KICK && K.algo == 0 ? 1.5f : 1.0f);
    f32 f0 = d->f0 * ratio, sweep = d->sweep * k->sweep * (0.35f + 1.3f * K.punch) * (f32)k->updown;
    f32 kt = 1.0f - onepole_k(d->tdec * dec, b->sr), kn = 1.0f - onepole_k(d->ndec * dec, b->sr);
    f32 km = 1.0f - onepole_k(d->mdec * dec, b->sr), ks = 1.0f - onepole_k(d->tsw * (k->updown < 0 ? 4.0f : 1.0f), b->sr);
    f32 at = v->s[4], an = v->s[5], am = v->s[6], sw = v->s[7], ph = v->s[9], fb = v->s[11];
    f32 nlev = d->nlev * k->noise * (1.0f + 0.9f * K.dirt), tone = d->tone, mlev = d->mlev;
    f32 mf = (type == COW ? d->f0 : 320.0f) * ratio * (type == CRASH ? 1.31f : 1.0f);
    f32 drive = 1.0f + 2.5f * K.punch + 3.0f * K.dirt, click = (type == KICK || type <= TOMH) ? 0.5f * K.punch : 0.0f;
    f32 crush = clampf(k->crush + 0.8f * K.dirt * K.dirt, 0.0f, 0.95f), hold = v->s[12], hc = v->s[13], hstep = 1.0f - crush * 0.93f;
    int nmet = type == COW ? 2 : 6, clap = type == CLAP;

    if (type == OHAT && v->u[2] != hat_gen)      /* a closed hat chokes the open one */
        km = 0.995f;
    if (K.algo == 7 && tone > 0.0f) {            /* JUNK: the tone is a clank of noise in a tight filter */
        nlev += 2.6f;
        tone *= 0.3f;
    }
    svf_set(&fn, (K.algo == 7 && d->tone > 0.0f ? f0 * 2.0f : d->nfc * k->bright * (0.7f + 0.6f * v->r2)), K.algo == 7 ? 9.0f : d->nq, b->isr);
    svf_set(&fm, minf(5200.0f * k->bright, 15000.0f), 0.8f, b->isr);

    f32 f_cur = 0.0f, f_df = 0.0f;
    if (tone > 0.0f && n > 0) {
        f32 ks_blk = 1.0f, kb = ks;
        int m = n;
        while (m > 0) {
            if (m & 1) ks_blk *= kb;
            kb *= kb;
            m >>= 1;
        }
        f_cur = minf(f0 * exp2fx(sweep * sw), 12000.0f) * b->isr;
        f_df = (minf(f0 * exp2fx(sweep * sw * ks_blk), 12000.0f) * b->isr - f_cur) / (f32)n;
        sw *= ks_blk;
    }

    for (i = 0; i < n; i++) {
        f32 x = 0.0f, nz, lo, bp, f;
        if (tone > 0.0f) {
            f = f_cur;
            f_cur += f_df;
            ph += f;
            if (ph >= 1.0f) ph -= 1.0f;
            fb = tsin(ph + fb * k->fm * 0.32f + (k->fm > 1.0f ? 0.3f * tsin(ph * 2.41f) * at : 0.0f));
            switch (k->wave) {
            case 1: x = fb * (0.6f + 0.4f * absf(fb)); break;
            case 2: x = softclip(fb * 5.0f) * 0.7f; break;
            default: x = fb; break;
            }
            x *= tone * at;
            if (click > 0.0f && v->u[1] < 96u)
                x += click * (1.0f - (f32)v->u[1] * (1.0f / 96.0f));
            at *= kt;
        }
        if (nlev > 0.0f) {
            nz = noise_s(&v->u[0]);
            SVF_TICK(fn, &v->s[0], nz, lo, bp);
            x += nlev * an * (d->nmode == 0 ? lo : (d->nmode == 1 ? bp * 1.4f : nz - lo - bp * fn.k));
            an *= kn;
            if (clap && (v->u[1] == 420u || v->u[1] == 860u || v->u[1] == 1300u))
                an = 1.0f;                       /* three hands, then the room */
        }
        if (mlev > 0.0f) {
            f32 m = 0.0f;
            for (j = 0; j < nmet; j++) {
                f32 p = v->ph[j] + mf * METAL[j] * b->isr;
                if (p >= 1.0f) p -= (f32)(int)p;
                v->ph[j] = p;
                m += p < 0.5f ? 1.0f : -1.0f;
            }
            m *= nmet == 2 ? 0.5f : 0.22f;
            SVF_TICK(fm, &v->s[2], m, lo, bp);
            x += mlev * am * (type == COW ? bp * 1.3f : m - lo - bp * fm.k);
            am *= km;
        }
        v->u[1]++;
        x = softclip(x * drive) * (1.0f / (0.55f + 0.45f * drive));
        if (crush > 0.01f) {                     /* fewer samples, the cheap way */
            hc += hstep;
            if (hc >= 1.0f) {
                hc -= 1.0f;
                hold = (f32)ifloor(x * 24.0f + 0.5f) * (1.0f / 24.0f);
            }
            x = hold;
        }
        out[i] = x;
    }
    v->s[4] = at; v->s[5] = an; v->s[6] = am; v->s[7] = sw; v->s[9] = ph; v->s[11] = fb; v->s[12] = hold; v->s[13] = hc;
}

/* ---- picture ---------------------------------------------------------------------------- */
typedef struct Shape {
    f32 x, y, sz, rot, vx, vy, vs, vr;           /* where it hangs, on springs */
    f32 e, pop, popv, ring, fall, fallv;         /* a hit: glow, the jump, the ring going out, JUNK's drop */
} Shape;
static Shape sh[NDRUM];
static uint32_t seen_serial[NVOICE];
static uint32_t grain_seed = 1;
static f32 grain_t, hex_rot, kick_wave, kick_wv_a;

static f32 hashf(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static APART void bonk_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 amp, int segs, f32 w, f32 a, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0, len = sqrtfx(dx * dx + dy * dy);
    f32 nx = len > 0.1f ? -dy / len : 0.0f, ny = len > 0.1f ? dx / len : 0.0f;
    f32 px = x0, py = y0;
    int i;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 off = (i < segs) ? (hashf(seed + (uint32_t)i * 31u) * 2.0f - 1.0f) * amp : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py, qx, qy, w, a);
        px = qx; py = qy;
    }
}

/* BONK — High-Voltage Ritual Drum Matrix (Occult-Circuitry / Dark Rave CRT) */
static SMALL APART void bonk_draw(const Vis *vis)
{
    const f32 cx = 120.0f, cy = 128.0f;
    f32 dt = vis->dt, t = vis->t, tune = vis->k[0], decay = vis->k[1], punch = vis->k[2], dirt = vis->k[3];
    f32 scale = 1.12f - 0.24f * tune;
    f32 glow_k = 1.0f / (0.10f + 0.75f * decay * decay);
    f32 ring_k = 1.0f / (0.22f + 0.75f * decay);
    f32 lw = 1.6f + 1.5f * punch;
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 nx[NDRUM], ny[NDRUM], tot_e = 0.0f, kick_pop, snare_pop;
    int i, algo = vis->algo, act[NDRUM], nact = 0;

    if (vis->fresh) {
        for (i = 0; i < NDRUM; i++) {
            sh[i].e = sh[i].pop = sh[i].popv = 0.0f;
            sh[i].ring = 1.0f;
        }
        for (i = 0; i < NVOICE; i++)
            seen_serial[i] = vis->v[i].serial;
        hex_rot = 0.0f;
        kick_wave = 1.0f;
        kick_wv_a = 0.0f;
    }
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != seen_serial[i]) {
            int d = vis->v[i].note % 12;
            Shape *s = &sh[d];
            seen_serial[i] = vis->v[i].serial;
            s->e = 1.0f;
            s->popv += 11.0f + 24.0f * punch;
            s->ring = 0.0f;
            if (d == KICK || d == TOML) {
                kick_wave = 0.0f;
                kick_wv_a = 1.0f;
            }
        }
    }
    grain_t += dt;
    if (grain_t > 0.065f) {
        grain_t = 0.0f;
        grain_seed = rng_next(vis->rng) | 1u;
    }

    for (i = 0; i < NDRUM; i++) {
        Shape *s = &sh[i];
        spring_z(&s->pop, &s->popv, 0.0f, 26.0f, 0.24f, dt);
        s->e = maxf(0.0f, s->e - dt * glow_k * (0.35f + s->e));
        s->ring = minf(1.0f, s->ring + dt * ring_k);
        tot_e += s->e;
    }
    kick_wave = minf(1.0f, kick_wave + dt * (1.2f + 1.4f * (1.0f - decay)));
    kick_wv_a = maxf(0.0f, kick_wv_a - dt * (1.5f + 1.5f * (1.0f - decay)));
    hex_rot = fractf(hex_rot + dt * (0.015f + 0.025f * (f32)(algo & 3) + 0.08f * sat(tot_e * 0.5f)));

    kick_pop = sh[KICK].pop * 0.35f + sh[TOML].pop * 0.20f;
    snare_pop = sh[SNARE].pop * 0.35f + sh[CLAP].pop * 0.28f + sh[RIM].pop * 0.22f;

    /* Heavy concentric kick shockwave rings */
    {
        f32 r_main = (50.0f + 10.0f * kick_pop + 2.5f * beat_p) * scale;
        f32 r_mid  = (68.0f + 5.0f * kick_pop) * scale;
        f32 r_out  = (86.0f + 3.0f * beat_p) * scale;
        g_ring(cx, cy, r_out, 1.0f, 0.16f + 0.12f * sat(tot_e * 0.4f));
        g_ring(cx, cy, r_mid, 1.3f, 0.32f + 0.20f * sat(sh[KICK].e + sh[SNARE].e));
        g_ring(cx, cy, r_main, lw + 0.6f, 0.78f + 0.22f * sat(sh[KICK].e * 2.0f));
        g_ring(cx, cy, (16.0f + 6.0f * snare_pop) * scale, 1.7f, 0.75f + 0.25f * sat(snare_pop * 2.0f));
        /* Expanding seismic ring on every kick/low-tom hit */
        if (kick_wave < 1.0f && kick_wv_a > 0.02f) {
            f32 rw = r_main + ease_out(kick_wave) * (46.0f + 22.0f * decay);
            g_ring(cx, cy, rw, 1.5f + 1.4f * (1.0f - kick_wave), (1.0f - kick_wave) * kick_wv_a * 0.85f);
        }
    }

    /* Razor occult crosshairs (0/90 deg + 45 deg framing) */
    {
        f32 ca = 0.34f + 0.42f * sat(sh[SNARE].e + sh[RIM].e + sh[CLAP].e);
        f32 jx = (hashf(grain_seed + 3u) - 0.5f) * dirt * 4.0f;
        f32 jy = (hashf(grain_seed + 7u) - 0.5f) * dirt * 4.0f;
        g_line(cx + jx, 36.0f, cx + jx, 218.0f, 1.1f + 0.7f * sh[RIM].e, ca);
        g_line(24.0f, cy + jy, 216.0f, cy + jy, 1.1f + 0.7f * sh[RIM].e, ca);
        for (i = 0; i < 4; i++) {
            f32 ang = 0.125f + (f32)i * 0.25f + (algo == 4 ? hex_rot * 0.5f : 0.0f);
            g_line(cx + 54.0f * scale * cos_turns(ang), cy + 54.0f * scale * sin_turns(ang),
                   cx + 84.0f * scale * cos_turns(ang), cy + 84.0f * scale * sin_turns(ang), 1.0f, 0.26f + 0.24f * sh[HAT].e);
        }
    }

    /* Alchemical drum hexagram: inverted outer triangle (Kick/Toms) + upright inner triangle (Snare/Hats) */
    {
        f32 r_inv = (54.0f + 12.0f * kick_pop) * scale;
        f32 r_up  = (28.0f + 9.0f * snare_pop) * scale;
        f32 rot_inv = (algo >= 4 ? hex_rot : 0.0f) + kick_pop * 0.03f;
        f32 rot_up  = (algo >= 4 ? -hex_rot * 1.5f : 0.0f) - snare_pop * 0.05f;
        f32 inv[6], up[6];
        for (i = 0; i < 3; i++) {
            f32 a1 = 0.25f + (f32)i / 3.0f + rot_inv;
            f32 a2 = -0.25f + (f32)i / 3.0f + rot_up;
            inv[2 * i] = cx + r_inv * cos_turns(a1);
            inv[2 * i + 1] = cy + r_inv * sin_turns(a1);
            up[2 * i]  = cx + r_up * cos_turns(a2);
            up[2 * i + 1]  = cy + r_up * sin_turns(a2);
        }
        if (sh[KICK].e > 0.25f)
            g_fill(inv, 3, (sh[KICK].e - 0.25f) * 0.22f);
        g_poly(inv, 3, 1, lw, 0.78f + 0.22f * sat(sh[KICK].e * 2.0f));
        if (sh[SNARE].e > 0.2f || sh[CLAP].e > 0.2f)
            g_fill(up, 3, maxf(sh[SNARE].e, sh[CLAP].e) * 0.28f);
        g_poly(up, 3, 1, 1.5f + 1.0f * snare_pop, 0.65f + 0.35f * sat(sh[SNARE].e + sh[CLAP].e));
    }

    /* 12 Radial drum hit nodes + live shockwave rings + high-voltage lightning arcs */
    {
        f32 r_ring = 68.0f * scale;
        f32 spin = (algo == 4 || algo == 5) ? hex_rot : 0.0f;
        for (i = 0; i < NDRUM; i++) {
            f32 ang = (f32)i / 12.0f - 0.25f + spin;
            f32 rad = r_ring + sh[i].pop * 10.0f;
            nx[i] = cx + rad * cos_turns(ang);
            ny[i] = cy + rad * sin_turns(ang);
            if (sh[i].e > 0.06f) {
                act[nact++] = i;
                g_mode(G_ADD);
                g_glow(nx[i], ny[i], 10.0f + 10.0f * sh[i].e, 0.45f * sh[i].e);
                g_mode(G_MAX);
                if (sh[i].ring < 1.0f)
                    g_ring(nx[i], ny[i], 4.5f + ease_out(sh[i].ring) * (10.0f + 8.0f * decay), 1.2f, (1.0f - sh[i].ring) * 0.85f);
                g_disc(nx[i], ny[i], 2.4f + 2.4f * sh[i].e + sh[i].pop * 1.5f, 0.65f + 0.35f * sh[i].e);
            } else {
                g_rect(nx[i] - 1.5f, ny[i] - 1.5f, 3.0f, 3.0f, 0.32f + 0.14f * beat_p);
            }
        }
        /* Fire lightning arcs between simultaneously active drum hits and into center punch node */
        for (i = 0; i < nact && i < 5; i++) {
            int a0 = act[i];
            f32 ea = sat(sh[a0].e * 1.4f);
            if (i + 1 < nact) {
                int a1 = act[i + 1];
                bonk_bolt(nx[a0], ny[a0], nx[a1], ny[a1], 4.5f + 4.5f * punch, 7, 1.5f + 0.8f * punch, ea * 0.95f, grain_seed + (uint32_t)a0 * 17u);
            } else {
                bonk_bolt(nx[a0], ny[a0], cx, cy, 4.0f + 4.0f * punch, 6, 1.5f + 0.7f * punch, ea * 0.90f, grain_seed + (uint32_t)a0 * 23u);
            }
        }
    }

    /* Center punch core */
    g_mode(G_ADD);
    g_glow(cx, cy, 14.0f + 14.0f * sat(tot_e * 0.5f), 0.35f * sat(tot_e * 0.6f + 0.15f));
    g_mode(G_MAX);
    g_disc(cx, cy, 3.8f + 3.2f * sat(kick_pop + snare_pop), 0.90f + 0.10f * beat_p);

    /* DIRT: Razor black G_PAINT CRT fracture slices + glitch sparks */
    if (dirt > 0.03f) {
        uint32_t s = grain_seed;
        int ns = 1 + (int)(dirt * 4.0f);
        g_mode(G_PAINT);
        for (i = 0; i < ns; i++) {
            f32 sy = 44.0f + rng_f(&s) * 156.0f;
            f32 sw = 60.0f + rng_f(&s) * 140.0f;
            f32 sx = 20.0f + rng_f(&s) * (200.0f - sw);
            g_rect(sx, sy, sw, 1.5f + dirt * 2.0f, 0.0f);
        }
        g_mode(G_MAX);
        for (i = 0; i < (int)(dirt * 28.0f); i++) {
            f32 sx = 18.0f + rng_f(&s) * 204.0f, sy = 38.0f + rng_f(&s) * 178.0f;
            g_disc(sx, sy, 0.7f + rng_f(&s) * 1.1f, 0.40f + 0.55f * rng_f(&s));
        }
    }
    (void)t;
}

const InstDef inst_bonk = {
    "BONK",
    {255, 255, 255},
    {"TUNE", "DECAY", "PUNCH", "DIRT"},
    {"BOOM", "SNAP", "DUST", "WOOD", "TIN", "TABLA", "ZAP", "JUNK"},
    {{50, 50, 45, 5}, 0, {0, 50, 100, 75}, {0, 55, 0, 0}, {0, 3, 12, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.55f,
    bonk_block, bonk_note, bonk_render, 0, bonk_draw,
};
