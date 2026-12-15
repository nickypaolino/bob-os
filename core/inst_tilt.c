/* h1 - TILT: a drum machine that is a pinball table. Twelve drums, one on every note of the octave as on
 * BONK (the octave you play it in tunes it), each of them a small synthesised hit, and each of them a part
 * of the table: the table is a drum kit, and the balls on it are real ones, rolling down it and thrown about
 * by whatever is hit. The algorithm is the kit: it stands the drums somewhere else, paints the floor and
 * changes the ball.
 *
 *   C  kick      the flippers; a ball is served to them if none is there
 *   C# rim       the snare's hoop
 *   D  snare     the big drum in the middle: its head pops, and throws what is on it (the toms too)
 *   D# clap      both slingshots; a ball out of one, then the other
 *   E  F  G      the three toms
 *   F# hat       the plate on the wire spins, and stops soon; A# open hat: it spins on
 *   G# shaker    the beads in the cup jump
 *   A  cowbell   the bell swings
 *   B  crash     the plunger fires what waits in its lane round the top of the table; the cymbal rocks
 *
 * Every hit scores on the backbox, more the harder it is played. Hammered, the table TILTs.
 * The bulbs along the backbox, the arrows up the middle and the lights over the top lanes run in time.
 *
 *   K1 TUNE    every drum up or down                   the drums and the balls shrink or grow
 *   K2 DECAY   how long they ring                      how long a light glows, the tails behind the balls,
 *                                                      how far a hit's ring runs, how long the hat spins
 *   K3 BOUNCE  the pitch drop, then the hit comes      how hard the table throws a ball back, how high one
 *              back again and again, like a ball       hops, how far the drums' heads move with the beat
 *   K4 BITS    fewer samples, fewer levels             the picture falls into blocks, and into fewer shades
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
enum { KICK, RIM, SNARE, CLAP, TOML, TOMM, HAT, TOMH, SHAKE, COW, OHAT, CRASH, NDRUM };

typedef struct Drum {
    f32 f0, sweep, tsw, tdec, tone;              /* the tone: Hz, octaves of drop, its time, decay, level */
    f32 nlev, nfc, ndec;                         /* the noise: level, its clock or filter in Hz, decay */
    int8_t deg;                                  /* its note in a tuned kit, semitones over the kit's root */
    uint8_t nmode;                               /* 0 low-pass, 1 band-pass, 2 high-pass */
} Drum;

static const Drum DRUMS[NDRUM] = {
    /* f0    sweep  tsw     tdec   tone  nlev   nfc    ndec   deg mode */
    {55.0f, 2.4f, 0.035f, 0.22f, 1.0f, 0.0f, 2000, 0.010f, 0, 0},       /* kick */
    {880.0f, 0.2f, 0.004f, 0.03f, 0.7f, 0.25f, 6000, 0.010f, 24, 1},    /* rim */
    {196.0f, 0.6f, 0.015f, 0.08f, 0.5f, 0.9f, 5000, 0.13f, 12, 1},      /* snare */
    {392.0f, 0.0f, 0.010f, 0.05f, 0.0f, 1.0f, 1800, 0.15f, 15, 1},      /* clap */
    {98.0f, 0.9f, 0.05f, 0.25f, 1.0f, 0.05f, 900, 0.03f, 3, 0},         /* low tom */
    {147.0f, 0.8f, 0.045f, 0.20f, 1.0f, 0.05f, 1200, 0.03f, 7, 0},      /* mid tom */
    {1568.0f, 0.0f, 0.010f, 0.03f, 0.0f, 0.8f, 11000, 0.035f, 27, 2},   /* hat */
    {220.0f, 0.7f, 0.04f, 0.17f, 1.0f, 0.05f, 1700, 0.03f, 10, 0},      /* high tom */
    {1175.0f, 0.0f, 0.010f, 0.04f, 0.0f, 0.7f, 8000, 0.06f, 22, 1},     /* shaker */
    {587.0f, 0.0f, 0.010f, 0.16f, 0.9f, 0.0f, 2000, 0.01f, 19, 1},      /* cowbell */
    {1760.0f, 0.0f, 0.010f, 0.20f, 0.0f, 0.8f, 11000, 0.30f, 31, 2},    /* open hat */
    {2093.0f, 0.0f, 0.010f, 0.50f, 0.0f, 0.9f, 9000, 0.80f, 34, 2},     /* crash */
};

typedef struct Kit {
    f32 root;                                    /* > 0: a tuned kit. Every drum is a note over this, in Hz */
    f32 pitch, sweep, dec, noise;                /* multipliers */
    f32 fm;                                      /* how far a second sine bends the tone */
    f32 p2r, p2;                                 /* a partial above the tone: its ratio (the bender's too), its level */
    f32 alt;                                     /* how much tone the drums of noise are given */
    uint8_t wave;                                /* 0 sine, 1 a triangle in sixteen steps, 2 pulse, 3 saw */
    uint8_t lfsr;                                /* the noise is a shift register on a clock */
    uint8_t step;                                /* pitch and loudness move sixty times a second, loudness in sixteen steps */
    int8_t updown;                               /* -1: the pitch rises into the note instead */
} Kit;

static const Kit KITS[NALGO] = {
    /* root   pitch  sweep  dec    noise  fm    p2r    p2     alt   wave lfsr step updown */
    {0.0f, 1.0f, 1.0f, 0.8f, 1.0f, 0.0f, 2.0f, 0.0f, 0.0f, 1, 1, 1, 1},          /* 8BIT: a sound chip */
    {0.0f, 1.25f, 0.85f, 0.95f, 0.75f, 3.2f, 2.71f, 0.65f, 0.80f, 0, 0, 0, 1},   /* CLANG: ring-mod metal perc */
    {0.0f, 1.16f, 1.45f, 0.52f, 1.15f, 0.45f, 2.0f, 0.15f, 0.25f, 0, 0, 0, 1},   /* UKG: tight bouncy 2-step micro-perc */
    {0.0f, 1.15f, 1.35f, 0.78f, 0.55f, 2.8f, 1.618f, 0.35f, 0.72f, 0, 0, 0, 1}, /* MODULAR: Buchla pinged woody perc */
    {0.0f, 2.4f, 3.2f, 0.9f, 0.6f, 0.0f, 2.0f, 0.0f, 0.3f, 3, 1, 0, 1},          /* ZAP: saws that dive */
    {0.0f, 1.6f, 0.4f, 0.3f, 1.1f, 3.5f, 3.37f, 0.3f, 0.6f, 2, 1, 0, -1},        /* GLITCH: never the same twice */
    {523.0f, 1.0f, 0.1f, 0.22f, 0.12f, 0.0f, 2.0f, 0.0f, 1.0f, 0, 0, 0, 1},      /* CLICK: tuned blips, hardly there */
    {0.0f, 1.04f, 1.55f, 0.68f, 1.35f, 0.65f, 1.5f, 0.12f, 0.20f, 0, 0, 0, 1},   /* BREAK: crushed jungle/amen transient kit */
    {0.0f, 0.92f, 2.8f, 1.35f, 1.15f, 1.4f, 1.5f, 0.25f, 0.20f, 2, 0, 0, 1},     /* GABBER: overdriven hardcore */
};

static struct {
    int algo;
    f32 tune, dec, bounce, bits, gap;
} K;
static uint32_t hat_gen;

static SMALL void tilt_block(const Blk *b)
{
    K.algo = iclamp(b->algo, 0, NALGO - 1);
    K.tune = (b->k[0] - 0.5f) * 24.0f;
    K.dec = exp2fx((b->k[1] - 0.5f) * 5.0f);
    K.bounce = b->k[2];
    K.bits = b->k[3];
    K.gap = b->sr * 7.5f / clampf(b->bpm, 30.0f, 300.0f);      /* a thirty-second note, in samples */
}

static SMALL void tilt_note(Voice *v, const Blk *b)
{
    int type = v->note % 12, i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x91E4C0DEu + v->idx * 977u;
    v->s[8] = (f32)type;
    v->s[4] = v->s[5] = v->s[7] = 1.0f;          /* the tone's and the noise's loudness, the pitch drop */
    v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
    v->s[6] = maxf(0.0f, K.bounce - (K.algo == 2 ? 0.18f : 0.3f)) * (K.algo == 2 ? 1.15f : 1.1f);        /* how loud it comes back the next time */
    v->s[9] = v->s[10] = v->s[11] = 0.0f;
    v->s[12] = 0.0f;
    v->s[13] = 1.0f;
    for (i = 0; i < 6; i++)
        v->ph[i] = 0.0f;
    v->u[1] = 0;
    v->q[0] = (uint32_t)K.gap;                   /* when */
    v->q[1] = (uint32_t)K.gap;                   /* and how long after that */
    v->q[2] = 0x4A31u + (uint32_t)type;          /* the shift register */
    v->q[3] = 0;
    if (type == HAT)
        hat_gen++;
    v->u[2] = hat_gen;
    v->pan = (type == KICK || type == SNARE) ? 0.0f : clampf(((f32)type - 5.5f) * 0.11f, -0.6f, 0.6f);
}

static void tilt_render(Voice *v, const Blk *b, f32 *out, int n)
{
    int type = (int)v->s[8], i;
    const Drum *d = &DRUMS[type >= 0 && type < NDRUM ? type : 0];
    const Kit *k = &KITS[K.algo];
    Svf fn, flpg;
    int is_ukg = K.algo == 2, is_mod = K.algo == 3, is_break = K.algo == 7;
    f32 oct = ((f32)v->note - 60.0f - (f32)type) * (1.0f / 12.0f);     /* which octave it was played in */
    f32 semis = K.tune + oct * (k->root > 0.0f ? 12.0f : 5.0f) + b->bend + (K.algo == 5 ? (v->r1 - 0.5f) * 14.0f : 0.0f);
    f32 f0 = (k->root > 0.0f ? k->root * exp2fx((f32)d->deg * (1.0f / 12.0f)) : d->f0 * k->pitch) * exp2fx(semis * (1.0f / 12.0f));
    f32 dec = K.dec * k->dec * (is_ukg ? (type == KICK ? 0.68f : (type == CRASH ? 0.55f : 0.72f)) : 1.0f);
    f32 sweep = d->sweep * k->sweep * (0.35f + 1.3f * K.bounce) * (f32)k->updown;
    f32 kt = 1.0f - onepole_k(d->tdec * dec, b->sr), kn = 1.0f - onepole_k(d->ndec * dec, b->sr);
    f32 ks = 1.0f - onepole_k(d->tsw * (k->updown < 0 ? 3.0f : 1.0f), b->sr);
    f32 at = v->s[4], an = v->s[5], back = v->s[6], sw = v->s[7], ph = v->s[9], ph2 = v->s[10], nacc = v->s[11];
    f32 tone = k->root > 0.0f ? 1.0f : maxf(d->tone, k->alt), nlev = d->nlev * k->noise;
    f32 nclk = d->nfc * (is_ukg && type == CLAP ? 1.30f : 1.0f) * (0.8f + 0.4f * v->r2) * exp2fx(semis * (1.0f / 24.0f));
    f32 crush = clampf((k->step ? 0.25f : (is_break ? 0.32f : 0.0f)) + 0.85f * K.bits, 0.0f, 0.95f), hstep = 1.0f - crush * 0.93f;
    f32 levels = is_break ? (4.0f + 22.0f * (1.0f - K.bits) * (1.0f - K.bits)) : (2.0f + 46.0f * (1.0f - K.bits) * (1.0f - K.bits)), hold = v->s[12], hc = v->s[13];
    f32 duty = type == RIM ? 0.125f : (type == COW ? 0.25f : 0.5f);
    f32 la = v->s[2], lf = v->s[3], nb = 1.0f;
    uint32_t reg = v->q[2] | 1u, tick = v->q[3], per = (uint32_t)(b->sr * (1.0f / 60.0f));
    f32 drive = K.algo == 8 ? 11.0f : (is_break ? 4.8f : 1.4f);
    f32 dnorm = K.algo == 8 ? 0.64f : (is_break ? 1.15f : (is_mod ? 0.68f : 1.0f));
    int wave = k->wave, clap = type == CLAP;

    if (wave == 1 && (type == RIM || type == COW))
        wave = 2;                                /* 8BIT: the two that are not the triangle's */
    if (type == OHAT && v->u[2] != hat_gen)      /* a closed hat chokes the open one */
        kn = kt = 0.995f;
    if (type == SHAKE)
        kn = 1.0f - onepole_k(d->ndec * dec * 0.7f, b->sr);
    svf_set(&fn, k->root > 0.0f && type != HAT && type != OHAT && type != CRASH ? minf(f0 * 1.5f, 9000.0f) : minf(nclk, 14000.0f),
            k->root > 0.0f ? 3.0f : (is_break ? 1.35f : 0.9f), b->isr);
    if (is_mod)
        svf_set(&flpg, clampf(f0 * (1.2f + 7.5f * at * at), 90.0f, 11000.0f), 2.4f, b->isr);
    if (per < 64u)
        per = 64u;

    f32 f_cur = lf, f_df = 0.0f;
    if (!k->step && n > 0) {
        f32 ks_blk = 1.0f, kb = ks;
        int m = n;
        while (m > 0) {
            if (m & 1) ks_blk *= kb;
            kb *= kb;
            m >>= 1;
        }
        f_cur = minf(f0 * exp2fx(sweep * sw), 11000.0f) * b->isr;
        f_df = (minf(f0 * exp2fx(sweep * sw * ks_blk), 11000.0f) * b->isr - f_cur) / (f32)n;
    }

    for (i = 0; i < n; i++) {
        f32 x = 0.0f, y, f, lo, bp, nz;
        if (back > 0.04f && v->u[1] >= v->q[0]) {        /* BOUNCE: it lands again, sooner and softer each time */
            at = an = back;
            sw = 0.5f;
            back *= 0.62f;
            v->q[1] = (v->q[1] * 3u) >> 2;
            if (v->q[1] < 400u)
                back = 0.0f;
            v->q[0] += v->q[1];
            tick = per;
            if (!k->step) {
                f32 ks_rem = 1.0f, kb = ks;
                int rem = n - i, m = rem;
                while (m > 0) {
                    if (m & 1) ks_rem *= kb;
                    kb *= kb;
                    m >>= 1;
                }
                f_cur = minf(f0 * exp2fx(sweep * sw), 11000.0f) * b->isr;
                f_df = (minf(f0 * exp2fx(sweep * sw * ks_rem), 11000.0f) * b->isr - f_cur) / (f32)rem;
                if (is_mod)
                    svf_set(&flpg, clampf(f0 * (1.2f + 7.5f * at * at), 90.0f, 11000.0f), 2.4f, b->isr);
            }
        }
        if (!k->step) {
            tick = 0;
            la = at;
            lf = f_cur;
            f_cur += f_df;
        } else if (++tick >= per) {              /* 8BIT: the sound chip is told sixty times a second */
            tick = 0;
            la = (f32)ifloor(at * 15.0f + 0.5f) * (1.0f / 15.0f);
            lf = minf(f0 * exp2fx(sweep * sw), 11000.0f) * b->isr;
        }
        f = lf;
        if (tone > 0.0f) {
            ph += f;
            if (ph >= 1.0f) ph -= 1.0f;
            ph2 += f * k->p2r;
            if (ph2 >= 1.0f) ph2 -= (f32)(int)ph2;
            f32 nyq = sat((0.40f - f * k->p2r) * 8.0f);
            switch (wave) {
            case 1: y = ph < 0.5f ? ph * 4.0f - 1.0f : 3.0f - ph * 4.0f; y = (f32)ifloor(y * 7.5f + 0.5f) * (1.0f / 7.5f); break;
            case 2: y = pulse_bl(ph, f, duty) * 0.6f; break;
            case 3: y = saw_bl(ph, f) * 0.6f; break;
            default: y = tsin(ph + k->fm * nyq * 0.16f * la * tsin(ph2)); break;
            }
            if (K.algo == 1)                     /* CLANG: ring-modulated metallic industrial perc */
                y *= 0.35f + 0.65f * nyq * tsin(ph2);
            x = tone * la * (y + k->p2 * nyq * la * tsin(ph2));
            if (is_break && (type == KICK || type == SNARE) && v->u[1] < 64u) {
                f32 cu = 1.0f - (f32)v->u[1] * (1.0f / 64.0f);
                x += 0.45f * cu * cu * tsin((f32)v->u[1] * (1.0f / 18.0f));
            }
            at *= kt;
        }
        sw *= ks;
        if (nlev > 0.0f) {
            if (k->lfsr) {                       /* a shift register, moved on by its own clock */
                nacc += nclk * b->isr * (type == CRASH || type == SNARE ? 0.6f : 1.6f);
                if (nacc >= 1.0f) {
                    nacc -= 1.0f;
                    reg = (reg >> 1) | (((reg ^ (reg >> (type == COW || type == RIM ? 6 : 1))) & 1u) << 14);
                    nb = reg & 1u ? 1.0f : -1.0f;
                }
                nz = nb * 0.6f;
            } else {
                nz = noise_s(&v->u[0]);
                SVF_TICK(fn, &v->s[0], nz, lo, bp);
                nz = d->nmode == 0 ? lo : (d->nmode == 1 ? bp * 1.4f : nz - lo - bp * fn.k);
            }
            x += nlev * (k->step ? (f32)ifloor(an * 15.0f + 0.5f) * (1.0f / 15.0f) : an) * nz;
            an *= kn;
            if (clap && (is_ukg ? (v->u[1] == 260u || v->u[1] == 540u || v->u[1] == 820u)
                                : (v->u[1] == 420u || v->u[1] == 860u || v->u[1] == 1300u)))
                an = 1.0f;
        }
        if (is_mod) {                            /* MODULAR: Buchla pinged woody LPG */
            f32 lpg_lp, lpg_bp;
            SVF_TICK(flpg, &v->s[2], x, lpg_lp, lpg_bp);
            x = lpg_lp * 0.85f + lpg_bp * 0.35f;
        }
        v->u[1]++;
        x = softclip(x * drive) * dnorm;
        if (crush > 0.01f) {                     /* BITS */
            hc += hstep;
            if (hc >= 1.0f) {
                hc -= 1.0f;
                hold = (f32)ifloor(x * levels + 0.5f) / levels;
            }
            x = hold;
        }
        out[i] = x;
    }
    if (k->step) {
        v->s[2] = la;
        v->s[3] = lf;
    }
    v->s[4] = at; v->s[5] = an; v->s[6] = back; v->s[7] = sw; v->s[9] = ph; v->s[10] = ph2; v->s[11] = nacc;
    v->s[12] = hold; v->s[13] = hc;
    v->q[2] = reg; v->q[3] = tick;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define NBALL 6
#define NTRAIL 6

typedef struct PitBall {
    f32 x, y, vx, vy;
    f32 tx[NTRAIL], ty[NTRAIL];
    f32 life;
    uint8_t on, trail_init;
} PitBall;

static const f32 PIT_WALL[8][2] = {
    {26.0f, 8.0f},   {214.0f, 8.0f},
    {232.0f, 26.0f}, {232.0f, 214.0f},
    {214.0f, 232.0f},{26.0f, 232.0f},
    {8.0f, 214.0f},  {8.0f, 26.0f}
};
static const f32 COILS_BASE[3][2] = {{58.0f, 62.0f}, {182.0f, 62.0f}, {120.0f, 184.0f}};

static PitBall ball[NBALL];
static f32 coil_e[3], coil_ring[3], coil_x[3], coil_y[3];
static f32 heat, tilt_t, lean_x, lean_vx, hit_max, lev_s, beat_prev, spin_ph;
static uint32_t seen_serial[NVOICE], tilt_rng = 0x7117u;

static f32 tilt_hsh(uint32_t n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return (f32)(n & 0xFFFFu) * (1.0f / 65536.0f);
}

static APART void draw_corner_ticks(f32 len, f32 w, f32 a)
{
    g_line(0.0f, 0.0f, len, 0.0f, w, a);
    g_line(0.0f, 0.0f, 0.0f, len, w, a);
    g_line(239.0f, 0.0f, 239.0f - len, 0.0f, w, a);
    g_line(239.0f, 0.0f, 239.0f, len, w, a);
    g_line(0.0f, 239.0f, len, 239.0f, w, a);
    g_line(0.0f, 239.0f, 0.0f, 239.0f - len, w, a);
    g_line(239.0f, 239.0f, 239.0f - len, 239.0f, w, a);
    g_line(239.0f, 239.0f, 239.0f, 239.0f - len, w, a);
}

static APART void draw_bolt(f32 x0, f32 y0, f32 x1, f32 y1, uint32_t seed, f32 amp, f32 w, f32 a)
{
    const int SEG = 5;
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 inv = rsqrtf(dx * dx + dy * dy + 1e-4f);
    f32 px = -dy * inv, py = dx * inv;
    f32 lx = x0, ly = y0;
    int i;
    for (i = 1; i <= SEG; i++) {
        f32 t = (f32)i / (f32)SEG;
        f32 j = (i == SEG) ? 0.0f : (tilt_hsh(seed + (uint32_t)i * 31u) - 0.5f) * 2.0f * amp;
        f32 nx = x0 + dx * t + px * j;
        f32 ny = y0 + dy * t + py * j;
        g_line(lx, ly, nx, ny, w, a);
        lx = nx;
        ly = ny;
    }
}

static APART void draw_branched_bolt(f32 x0, f32 y0, f32 x1, f32 y1, uint32_t seed, f32 amp, int segs, f32 w, f32 a, int depth)
{
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 l2 = dx * dx + dy * dy;
    f32 inv, len, px, py, lx, ly;
    int i;
    if (l2 < 2.0f || a < 0.03f)
        return;
    inv = rsqrtf(l2);
    len = l2 * inv;
    px = -dy * inv;
    py = dx * inv;
    lx = x0;
    ly = y0;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 env = 1.0f - absf(2.0f * u - 1.0f) * 0.35f;
        f32 j = (i == segs) ? 0.0f : (tilt_hsh(seed + (uint32_t)i * 37u) - 0.5f) * 2.0f * amp * env;
        f32 nx = x0 + dx * u + px * j;
        f32 ny = y0 + dy * u + py * j;
        g_line(lx, ly, nx, ny, w, a);
        if (depth > 0 && i >= 2 && i < segs && tilt_hsh(seed + (uint32_t)i * 89u) > 0.42f) {
            f32 side = tilt_hsh(seed + (uint32_t)i * 113u) > 0.5f ? 1.0f : -1.0f;
            f32 b_ang = (0.07f + 0.09f * tilt_hsh(seed + (uint32_t)i * 53u)) * side;
            f32 cs = cos_turns(b_ang), sn = sin_turns(b_ang);
            f32 blen = len * (0.36f + 0.25f * tilt_hsh(seed + (uint32_t)i * 67u));
            f32 rx = (dx * inv * cs - dy * inv * sn) * blen;
            f32 ry = (dx * inv * sn + dy * inv * cs) * blen;
            draw_branched_bolt(nx, ny, nx + rx, ny + ry, seed * 3u + (uint32_t)i * 19u,
                               amp * 0.65f, imax(3, segs - 2), maxf(1.0f, w * 0.65f), a * 0.78f, depth - 1);
        }
        lx = nx;
        ly = ny;
    }
}

static APART void ball_spawn(int idx, f32 bx, f32 by, f32 ang, f32 speed, f32 life)
{
    PitBall *b = &ball[idx];
    b->x = bx;
    b->y = by;
    b->vx = cos_turns(ang) * speed;
    b->vy = sin_turns(ang) * speed;
    b->life = life;
    b->on = 1;
    b->trail_init = 1;
}

static APART void pit_step(f32 dt, f32 r_coil_base, f32 r_ball, f32 bounce, f32 power_mul)
{
    const int SUB = 4;
    f32 h = dt / (f32)SUB;
    f32 rest = 0.78f + 0.34f * bounce;
    f32 min_sp = (62.0f + 85.0f * bounce) * power_mul;
    f32 max_sp = 320.0f + 190.0f * bounce;
    int s, i, k;

    for (s = 0; s < SUB; s++) {
        for (i = 0; i < NBALL; i++) {
            PitBall *b = &ball[i];
            f32 sp2, sp;
            if (!b->on)
                continue;
            if (b->life > 0.0f) {
                b->life -= h;
                if (b->life <= 0.0f) {
                    b->on = 0;
                    continue;
                }
            }
            b->x += b->vx * h;
            b->y += b->vy * h;

            /* Collide against all 8 octagonal pit walls */
            for (k = 0; k < 8; k++) {
                int kn = (k + 1) & 7;
                f32 ax = PIT_WALL[k][0], ay = PIT_WALL[k][1];
                f32 ex = PIT_WALL[kn][0] - ax, ey = PIT_WALL[kn][1] - ay;
                f32 qx = b->x - ax, qy = b->y - ay;
                f32 t = sat((qx * ex + qy * ey) / (ex * ex + ey * ey + 1e-4f));
                f32 nx = qx - ex * t, ny = qy - ey * t;
                f32 d2 = nx * nx + ny * ny;
                if (d2 < r_ball * r_ball && d2 > 1e-5f) {
                    f32 inv = rsqrtf(d2), dist = d2 * inv, vn;
                    nx *= inv; ny *= inv;
                    b->x += nx * (r_ball - dist);
                    b->y += ny * (r_ball - dist);
                    vn = b->vx * nx + b->vy * ny;
                    if (vn < 0.0f) {
                        b->vx -= (1.0f + rest) * vn * nx;
                        b->vy -= (1.0f + rest) * vn * ny;
                    }
                }
            }

            /* Collide against the 3 Tesla coils */
            for (k = 0; k < 3; k++) {
                f32 dx = b->x - coil_x[k], dy = b->y - coil_y[k];
                f32 rc = r_coil_base + 4.0f * coil_e[k] + r_ball;
                f32 d2 = dx * dx + dy * dy;
                if (d2 < rc * rc && d2 > 1e-5f) {
                    f32 inv = rsqrtf(d2), dist = d2 * inv, vn;
                    dx *= inv; dy *= inv;
                    b->x += dx * (rc - dist);
                    b->y += dy * (rc - dist);
                    vn = b->vx * dx + b->vy * dy;
                    if (vn < 0.0f) {
                        b->vx -= (1.0f + rest) * vn * dx;
                        b->vy -= (1.0f + rest) * vn * dy;
                        coil_e[k] = maxf(coil_e[k], 0.30f);
                    }
                }
            }

            /* Gentle damping + speed floor/ceiling so kinetic energy stays alive */
            b->vx -= b->vx * 0.22f * h;
            b->vy -= b->vy * 0.22f * h;
            sp2 = b->vx * b->vx + b->vy * b->vy;
            if (sp2 < min_sp * min_sp) {
                f32 inv = rsqrtf(sp2 + 1e-4f);
                b->vx *= min_sp * inv;
                b->vy *= min_sp * inv;
            } else if (sp2 > max_sp * max_sp) {
                f32 inv = rsqrtf(sp2);
                b->vx *= max_sp * inv;
                b->vy *= max_sp * inv;
            }
            (void)sp;
            b->x = clampf(b->x, 12.0f, 228.0f);
            b->y = clampf(b->y, 12.0f, 228.0f);
        }
    }
}

static APART void pit_floor(int algo, f32 t, f32 beat_p, f32 bounce, f32 hit_e)
{
    int i, j;
    switch (algo) {
    case 0:                                      /* 8BIT: pixel calibration grid */
        for (i = 0; i < 5; i++) {
            f32 p = 40.0f + (f32)i * 40.0f;
            g_line(24.0f, p, 216.0f, p, 1.0f, 0.12f + 0.08f * beat_p);
            g_line(p, 24.0f, p, 216.0f, 1.0f, 0.12f + 0.08f * beat_p);
        }
        break;
    case 1:                                      /* ANALOG: radial calibration ticks around coils */
        for (i = 0; i < 3; i++) {
            for (j = 0; j < 12; j++) {
                f32 a = (f32)j / 12.0f;
                f32 c = cos_turns(a), s = sin_turns(a);
                g_line(coil_x[i] + c * 29.0f, coil_y[i] + s * 29.0f,
                       coil_x[i] + c * 34.0f, coil_y[i] + s * 34.0f, 1.0f, 0.24f + 0.35f * coil_e[i]);
            }
        }
        break;
    case 2:                                      /* HOUSE: 4-beat dance quadrant pulse */
        g_line(120.0f, 18.0f, 120.0f, 222.0f, 1.0f, 0.14f + 0.12f * beat_p);
        g_line(18.0f, 120.0f, 222.0f, 120.0f, 1.0f, 0.14f + 0.12f * beat_p);
        break;
    case 3:                                      /* FM: concentric modulator carrier rings */
        for (i = 0; i < 3; i++) {
            g_ring(120.0f, 120.0f, 44.0f + (f32)i * 28.0f + 5.0f * beat_p, 1.0f, 0.14f + 0.14f * hit_e);
        }
        break;
    case 4:                                      /* ZAP: continuous plasma filaments between coils */
        for (i = 0; i < 3; i++) {
            int ni = (i + 1) % 3;
            uint32_t sd = (uint32_t)(t * 24.0f) * 37u + (uint32_t)i * 19u;
            draw_bolt(coil_x[i], coil_y[i], coil_x[ni], coil_y[ni], sd, 6.0f + 8.0f * bounce, 1.1f, 0.22f + 0.38f * maxf(coil_e[i], coil_e[ni]));
        }
        break;
    case 5:                                      /* GLITCH: scattered digital scan-tears */
        for (i = 0; i < 6; i++) {
            uint32_t sd = (uint32_t)(t * 18.0f) * 73u + (uint32_t)i * 29u;
            f32 gx = 24.0f + 120.0f * tilt_hsh(sd);
            f32 gy = 24.0f + 190.0f * tilt_hsh(sd + 1u);
            g_line(gx, gy, gx + 16.0f + 42.0f * tilt_hsh(sd + 2u), gy, 1.2f, 0.18f + 0.30f * hit_e);
        }
        break;
    case 6:                                      /* CLICK: surgical crosshair register marks */
        for (i = 0; i < 3; i++) {
            for (j = 0; j < 3; j++) {
                f32 rx = 58.0f + (f32)i * 62.0f, ry = 58.0f + (f32)j * 62.0f;
                g_line(rx - 4.0f, ry, rx + 4.0f, ry, 1.0f, 0.24f);
                g_line(rx, ry - 4.0f, rx, ry + 4.0f, 1.0f, 0.24f);
            }
        }
        break;
    default:                                     /* RAVE: rotating laser sunburst behind pit */
        for (i = 0; i < 12; i++) {
            f32 a = spin_ph * 0.25f + (f32)i / 12.0f;
            f32 c = cos_turns(a), s = sin_turns(a);
            g_line(120.0f + c * 24.0f, 120.0f + s * 24.0f, 120.0f + c * 118.0f, 120.0f + s * 118.0f,
                   1.2f, (i & 1) ? (0.14f + 0.26f * beat_p) : 0.10f);
        }
        break;
    }
}

static APART void tilt_meltdown_fx(f32 t, f32 melt)
{
    const f32 scx = 120.0f, scy = 112.0f;
    uint32_t f20, sd;
    f32 core_r;
    int c, r, k;

    if (melt <= 0.05f)
        return;

    f20 = (uint32_t)(t * 20.0f);
    sd = f20 * 337u + 19u;
    core_r = 9.0f + 16.0f * melt + 4.0f * sin_turns(t * 4.6f);

    /* 1. Sculpted dark contrast void + controlled G_ADD plasma halo */
    g_mode(G_PAINT);
    g_disc(scx, scy, core_r * 1.35f, 0.0f);
    g_mode(G_ADD);
    g_glow(scx, scy, 38.0f + 34.0f * melt, 0.42f * melt);
    g_glow(scx, scy, 16.0f + 10.0f * melt, 0.65f * melt);
    g_mode(G_MAX);

    /* 2. Overload feeder arcs from all 3 Tesla coils into central singularity */
    for (c = 0; c < 3; c++) {
        draw_branched_bolt(coil_x[c], coil_y[c], scx, scy,
                           sd + (uint32_t)c * 43u, 11.0f * melt, 6, 2.2f + 1.0f * melt, sat(0.75f + 0.25f * melt), 1);
    }

    /* Swirling magnetic containment rings around singularity */
    for (r = 0; r < 3; r++) {
        f32 a0 = fractf(t * (1.8f + 0.8f * (f32)r) * ((r & 1) ? -1.0f : 1.0f));
        f32 rr = core_r + 5.0f + (f32)r * 7.5f;
        g_arc(scx, scy, rr, a0, a0 + 0.34f, 1.9f, 0.94f * melt);
        g_arc(scx, scy, rr, a0 + 0.5f, a0 + 0.84f, 1.9f, 0.94f * melt);
    }
    g_disc(scx, scy, core_r * 0.36f, melt);
    g_ring(scx, scy, core_r * 0.68f, 2.2f, melt);

    /* 3. Razor Branching Chain-Lightning filling the frame */
    if (melt > 0.22f) {
        f32 bolt_a = sat((melt - 0.18f) * 1.22f);
        for (k = 0; k < 8; k++) {
            f32 ang = (f32)k * 0.125f + 0.07f * (tilt_hsh(sd + (uint32_t)k * 23u) - 0.5f);
            f32 tx = scx + cos_turns(ang) * 145.0f;
            f32 ty = scy + sin_turns(ang) * 145.0f;
            draw_branched_bolt(scx, scy, tx, ty, sd + (uint32_t)k * 61u + 5u,
                               13.0f * bolt_a, 7, 1.9f, bolt_a, 1);
        }
        if ((f20 % 4u) < 3u) {
            f32 su = fractf(t * 4.4f);
            g_ring(scx, scy, 18.0f + su * 135.0f, 2.4f * (1.0f - su) + 0.8f, (1.0f - su) * 0.88f * bolt_a);
        }
    }
}

SMALL static void tilt_draw(const Vis *vis)
{
    f32 dt = vis->dt, tune = vis->k[0], decay = vis->k[1], bounce = vis->k[2], bits = vis->k[3];
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 r_coil_base = lerpf(26.0f, 19.5f, tune);
    f32 r_ball = lerpf(10.0f, 6.8f, tune);
    f32 decay_k = 1.0f / (0.16f + 1.25f * decay * decay);
    int algo = vis->algo & 7, trails = 1 + (int)(decay * 5.0f), i, k, dim256;
    f32 wall[16], ui_dim, melt = 0.0f, overload = 0.0f, power_mul = 1.0f, shake_amp = 0.0f, dim_floor = 1.0f;

    /* Preserve UI fade-in dimming across pit dimming */
    {
        uint8_t prev0 = g_fb[0];
        g_fb[0] = 0;
        g_mode(G_MAX);
        g_rect(0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        dim256 = (int)g_fb[0] + (g_fb[0] ? 1 : 0);
        g_fb[0] = prev0;
        ui_dim = (f32)dim256 * (1.0f / 256.0f);
    }

    if (vis->fresh) {
        for (i = 0; i < 3; i++) {
            coil_x[i] = COILS_BASE[i][0];
            coil_y[i] = COILS_BASE[i][1];
            coil_e[i] = 0.0f;
            coil_ring[i] = 1.0f;
        }
        for (i = 0; i < NBALL; i++)
            ball[i].on = 0;
        for (i = 0; i < 3; i++)
            ball_spawn(i, 120.0f + ((f32)i - 1.0f) * 32.0f, 118.0f, 0.14f + (f32)i * 0.33f, 125.0f + 35.0f * (f32)i, -1.0f);
        for (i = 0; i < NVOICE; i++)
            seen_serial[i] = vis->v[i].serial;
        heat = tilt_t = lean_x = lean_vx = hit_max = lev_s = spin_ph = 0.0f;
        beat_prev = vis->beat;
    }

    lev_s += (sat(vis->level * 3.0f) - lev_s) * minf(1.0f, dt * 8.0f);
    spin_ph = fractf(spin_ph + dt * (0.25f + 0.65f * lev_s));

    /* Beat pulse hops kinetic balls slightly */
    if (vis->beat < beat_prev) {
        for (i = 0; i < 3; i++) {
            ball[i].vx += ((i & 1) ? 1.0f : -1.0f) * (20.0f + 35.0f * bounce);
            ball[i].vy += -25.0f - 30.0f * bounce;
        }
    }
    beat_prev = vis->beat;

    /* Note-ons: trigger 3-coil arcs, shockwaves, ball blasts, and accumulate TILT easter-egg heat */
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != seen_serial[i]) {
            int type = vis->v[i].note % 12;
            f32 v = (f32)vis->v[i].vel * (1.0f / 127.0f);
            f32 s = 0.45f + 0.55f * v;
            int c;
            seen_serial[i] = vis->v[i].serial;
            if (!vis->v[i].seq)
                heat += (type == HAT || type == OHAT || type == SHAKE) ? s * 0.3f : s;

            c = (type == KICK || type == TOML || type == TOMM) ? 2 : ((type == HAT || type == OHAT || type == SHAKE || type == COW || type == CRASH) ? 1 : 0);
            coil_e[c] = maxf(coil_e[c], 0.55f + 0.45f * v);
            coil_ring[c] = 0.0f;
            hit_max = maxf(hit_max, coil_e[c]);
            lean_vx += ((c == 0 ? -1.0f : (c == 1 ? 1.0f : 0.0f)) * (32.0f + 48.0f * bounce));

            if (type == KICK || type == CRASH) {
                for (k = 0; k < 3; k++) {
                    f32 dx = ball[k].x - coil_x[c], dy = ball[k].y - coil_y[c];
                    f32 inv = rsqrtf(dx * dx + dy * dy + 1.0f);
                    ball[k].vx += dx * inv * (90.0f + 140.0f * bounce);
                    ball[k].vy += dy * inv * (90.0f + 140.0f * bounce);
                }
            }
            if (v > 0.65f) {
                for (k = 3; k < NBALL; k++) {
                    if (!ball[k].on) {
                        ball_spawn(k, coil_x[c], coil_y[c], rng_f(vis->rng), 160.0f + 140.0f * bounce, 1.4f + 1.2f * decay);
                        break;
                    }
                }
            }
        }
    }

    heat = maxf(0.0f, heat - heat * 0.9f * dt);
    if (tilt_t > 0.0f) {
        tilt_t -= dt;
        if (tilt_t < 0.0f)
            tilt_t = 0.0f;
    } else if (heat > 24.0f && EGGS_ON) {
        tilt_t = 1.5f;
        heat = 0.0f;
        eng_cue(CUE_TILT);
        lean_vx = (rng_next(vis->rng) & 1u) ? 160.0f : -160.0f;
        for (i = 0; i < NBALL; i++) {
            if (ball[i].on) {
                ball[i].vx += lean_vx * 1.4f;
                ball[i].vy -= 140.0f;
            }
        }
    }

    if (tilt_t > 0.0f) {
        f32 u = sat(1.0f - tilt_t * (1.0f / 1.5f));
        if (u < 0.25f)
            melt = smooth01(u * 4.0f);
        else if (u < 0.78f)
            melt = 1.0f;
        else
            melt = 1.0f - smooth01((u - 0.78f) * (1.0f / 0.22f));
        overload = melt * 0.72f;
        power_mul = 1.0f + 0.6f * melt;
        shake_amp = melt * (2.5f + 5.0f * sat((melt - 0.3f) * 1.4f));
        dim_floor = 1.0f - 0.32f * melt;
    }

    for (i = 0; i < 3; i++) {
        coil_e[i] = maxf(overload * 0.9f, coil_e[i] - dt * decay_k * (0.35f + coil_e[i]));
        coil_ring[i] = minf(1.0f, coil_ring[i] + dt * (1.25f - 0.55f * decay));
    }
    hit_max = maxf(coil_e[0], maxf(coil_e[1], coil_e[2]));
    spring_z(&lean_x, &lean_vx, 0.0f, 18.0f, 0.34f, dt);
    lean_x = clampf(lean_x, -9.0f, 9.0f);

    /* GLITCH algo or Tesla Meltdown overload jitters coil positions */
    for (i = 0; i < 3; i++) {
        f32 jx = algo == 5 ? (rng_s(vis->rng) * 3.5f * coil_e[i]) : 0.0f;
        f32 jy = algo == 5 ? (rng_s(vis->rng) * 3.5f * coil_e[i]) : 0.0f;
        if (overload > 0.01f) {
            jx += (tilt_hsh((uint32_t)(vis->t * 60.0f) * 41u + (uint32_t)i * 7u) - 0.5f) * 6.0f * overload;
            jy += (tilt_hsh((uint32_t)(vis->t * 60.0f) * 53u + (uint32_t)i * 11u) - 0.5f) * 6.0f * overload;
        }
        coil_x[i] = COILS_BASE[i][0] + jx;
        coil_y[i] = COILS_BASE[i][1] + jy;
    }

    pit_step(dt, r_coil_base, r_ball, bounce, power_mul);

    /* Record ball trails */
    for (i = 0; i < NBALL; i++) {
        PitBall *b = &ball[i];
        if (!b->on)
            continue;
        if (b->trail_init) {
            for (k = 0; k < NTRAIL; k++) {
                b->tx[k] = b->x;
                b->ty[k] = b->y;
            }
            b->trail_init = 0;
        } else {
            for (k = NTRAIL - 1; k > 0; k--) {
                b->tx[k] = b->tx[k - 1];
                b->ty[k] = b->ty[k - 1];
            }
            b->tx[0] = b->x;
            b->ty[0] = b->y;
        }
    }

    {
        f32 sx = lean_x, sy = 0.0f;
        if (shake_amp > 0.01f) {
            uint32_t sd_shk = (uint32_t)(vis->t * 60.0f) * 97u + 3u;
            sx += (tilt_hsh(sd_shk) - 0.5f) * 2.0f * shake_amp;
            sy += (tilt_hsh(sd_shk + 5u) - 0.5f) * 2.0f * shake_amp;
        }
        g_origin(sx, sy);
    }
    g_dim(ui_dim * dim_floor);

    /* Full-screen octagonal containment pit & corner structural ticks */
    for (i = 0; i < 8; i++) {
        wall[2 * i] = PIT_WALL[i][0];
        wall[2 * i + 1] = PIT_WALL[i][1];
    }
    g_poly(wall, 8, 1, 2.4f, 0.48f + 0.22f * beat_p);
    draw_corner_ticks(20.0f, 1.8f, 0.45f + 0.30f * bounce);

    pit_floor(algo, vis->t, beat_p, bounce, hit_max);

    /* Corner power struts & inter-coil tension lines */
    g_line(coil_x[0], coil_y[0], 0.0f, 0.0f, 3.0f, 0.38f + 0.42f * sat(coil_e[0]));
    g_line(coil_x[1], coil_y[1], 239.0f, 0.0f, 3.0f, 0.38f + 0.42f * sat(coil_e[1]));
    g_line(coil_x[2], coil_y[2], 120.0f, 239.0f, 3.0f, 0.38f + 0.42f * sat(coil_e[2]));
    for (i = 0; i < 3; i++) {
        int ni = (i + 1) % 3;
        g_line(coil_x[i], coil_y[i], coil_x[ni], coil_y[ni], 1.1f, 0.16f + 0.18f * bounce);
    }

    /* 3 Industrial Tesla coils + shockwave rings + G_ADD corona */
    for (i = 0; i < 3; i++) {
        f32 cx = coil_x[i], cy = coil_y[i], e = sat(coil_e[i]);
        f32 r_coil = r_coil_base + 4.0f * e + 1.5f * beat_p;
        g_mode(G_PAINT);
        if (algo == 0)
            g_rect(cx - r_coil, cy - r_coil, r_coil * 2.0f, r_coil * 2.0f, 0.0f);
        else
            g_disc(cx, cy, r_coil, 0.0f);
        g_mode(G_MAX);
        if (algo == 0) {
            g_rect(cx - r_coil, cy - r_coil, r_coil * 2.0f, r_coil * 2.0f, 0.32f + 0.42f * e);
            g_rect(cx - r_coil * 0.55f, cy - r_coil * 0.55f, r_coil * 1.1f, r_coil * 1.1f, 0.45f + 0.55f * e);
        } else {
            g_ring(cx, cy, r_coil, 2.2f + 1.2f * e, 0.65f + 0.35f * e);
            g_ring(cx, cy, r_coil * 0.68f, 1.5f, 0.45f + 0.55f * e + 0.12f * beat_p);
            g_ring(cx, cy, r_coil * 0.38f, 1.2f, 0.40f + 0.60f * e + 0.15f * beat_p);
            g_disc(cx, cy, 4.5f + 3.0f * e, 0.85f + 0.15f * e);
        }
        if (coil_ring[i] < 1.0f) {
            f32 u = coil_ring[i], re = 1.0f - u;
            g_ring(cx, cy, r_coil + (62.0f + 36.0f * decay) * ease_out(u), 1.8f * re + 0.8f, re * 0.88f);
        }
        if (e > 0.04f) {
            g_mode(G_ADD);
            g_glow(cx, cy, 32.0f + 26.0f * e, e * 0.65f);
            g_mode(G_MAX);
        }
    }

    /* Kinetic steel balls + motion trails */
    for (i = 0; i < NBALL; i++) {
        PitBall *b = &ball[i];
        f32 px, py, r = r_ball;
        if (!b->on)
            continue;
        px = algo == 0 ? (f32)(ifloor(b->x * 0.5f) * 2) : b->x;
        py = algo == 0 ? (f32)(ifloor(b->y * 0.5f) * 2) : b->y;
        for (k = trails - 1; k >= 0; k--) {
            f32 a = (1.0f - (f32)(k + 1) / (f32)(trails + 1)) * (0.45f + 0.40f * hit_max);
            f32 tr_r = maxf(1.5f, r * (0.62f - 0.08f * (f32)k));
            if (algo == 0)
                g_rect(b->tx[k] - tr_r, b->ty[k] - tr_r, tr_r * 2.0f, tr_r * 2.0f, a);
            else
                g_disc(b->tx[k], b->ty[k], tr_r, a);
        }

        g_mode(G_PAINT);
        g_disc(px, py, r + 1.4f, 0.0f);
        g_mode(G_MAX);

        if (algo == 0) {
            g_rect(px - r, py - r, r * 2.0f, r * 2.0f, 1.0f);
            g_mode(G_PAINT);
            g_rect(px, py, r, r, 0.35f);
            g_mode(G_MAX);
        } else if (algo == 4 || algo == 5) {
            for (k = 0; k < 3; k++) {
                f32 a = (algo == 4 ? vis->t * 1.1f : tilt_hsh(tilt_rng + (uint32_t)k)) + (f32)k * (1.0f / 3.0f);
                g_line(px - cos_turns(a) * r * 1.4f, py - sin_turns(a) * r * 1.4f,
                       px + cos_turns(a) * r * 1.4f, py + sin_turns(a) * r * 1.4f, 1.5f, 1.0f);
            }
            g_disc(px, py, r * 0.45f, 1.0f);
        } else if (algo == 7) {
            g_mode(G_ADD);
            g_glow(px, py, r * 2.6f, 0.85f);
            g_mode(G_MAX);
            g_ring(px, py, r, 1.5f, 1.0f);
            g_disc(px, py, r * 0.45f, 1.0f);
        } else {
            g_ring(px, py, r + 1.2f * hit_max, 1.5f, 0.98f);
            g_ring(px, py, r * 0.60f + 0.8f * hit_max, 1.1f, 0.72f);
            g_disc(px, py, r * 0.30f + 0.6f * hit_max, 1.0f);
        }
    }

    /* High-voltage coil lightning bolts arcing to nearest ball & between coils */
    for (i = 0; i < 3; i++) {
        f32 e = coil_e[i];
        if (e > 0.20f) {
            int bi = i % 3;
            uint32_t seed = (uint32_t)(vis->t * 36.0f) * 71u + (uint32_t)i * 29u + 3u;
            draw_bolt(coil_x[i], coil_y[i], ball[bi].x, ball[bi].y, seed, 9.0f + 9.0f * bounce, 1.8f, sat(e * 1.15f));
            if (e > 0.52f) {
                int ni = (i + 1) % 3;
                draw_bolt(coil_x[i], coil_y[i], coil_x[ni], coil_y[ni], seed + 17u, 13.0f, 1.5f, e);
            }
        }
    }

    /* Punchy BOUNCE / LFSR BITS glitch bars & bit-ticks on drum hits */
    if ((hit_max > 0.25f || melt > 0.20f) && bits > 0.10f) {
        f32 g_int = maxf(hit_max, melt * 0.85f) * bits;
        int n_bars = 4 + (int)(7.0f * g_int);
        uint32_t frm = (uint32_t)(vis->t * 30.0f);
        for (i = 0; i < n_bars; i++) {
            uint32_t sd = frm * 193u + (uint32_t)i * 41u + 9u;
            f32 gy = 14.0f + 210.0f * tilt_hsh(sd);
            f32 gx = 10.0f + 145.0f * tilt_hsh(sd + 1u);
            f32 gw = 28.0f + 64.0f * tilt_hsh(sd + 2u);
            f32 gh = 1.6f + 2.8f * tilt_hsh(sd + 3u);
            g_rect(gx, gy, gw, gh, 0.72f * g_int);
        }
    }

    /* Hidden TILT Tesla Meltdown plasma singularity & branching chain lightning */
    g_dim(ui_dim);
    tilt_meltdown_fx(vis->t, melt);

    g_origin(0.0f, 0.0f);
    g_mode(G_MAX);
}

const InstDef inst_tilt = {
    "TILT",
    {255, 150, 48},
    {"TUNE", "DECAY", "BOUNCE", "BITS"},
    {"8BIT KIT", "CLANG MTL", "SPEED UKG", "EURORACK", "LASER ZAP", "IDM GLITCH", "MIN CLICK", "JUNGLE BRK", "666 GABBER"},
    {{50, 50, 30, 15}, 0, {0, 50, 100, 75}, {0, 55, 0, 0}, {0, 3, 10, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.55f,
    tilt_block, tilt_note, tilt_render, 0, tilt_draw,
};
