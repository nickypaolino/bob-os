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

/* ---- picture: Full-Screen 240x240 Kinetic Dark-Techno Percussion Storm ---------------- */
typedef struct Shape {
    f32 x, y, sz, rot, vx, vy, vs, vr;           /* layout springs */
    f32 kx, ky, kvx, kvy;                        /* blast-wave recoil & collision scatter springs */
    f32 e, pop, popv, ring, fall, fallv;         /* hit glow, recoil pop, expanding outline, JUNK bounce */
} Shape;
static Shape sh[NDRUM];
static uint32_t seen_serial[NVOICE];
static uint32_t grain_seed = 1;
static f32 grain_t, jit[NDRUM][2], kick_wave, kick_wv_a, kick_x, kick_y;

/* Home composition (BOOM): edge-to-edge full-screen tectonic layout */
static const f32 HOME[NDRUM][4] = {
    {74, 152, 48, 0.0f},       /* kick: massive bass reactor */
    {22, 102, 14, 0.02f},      /* rim: razor cross */
    {176, 86, 38, 0.02f},      /* snare: shattered delta */
    {54, 48, 30, -0.07f},      /* clap: three guillotine slats */
    {30, 212, 20, 0.04f},      /* low tom: armored plate */
    {124, 34, 18, 0.0f},       /* mid tom: radar target */
    {204, 34, 19, 0.0f},       /* hat: shrapnel star */
    {216, 134, 12, 0.0f},      /* high tom: resonance ring */
    {152, 218, 34, 0.0f},      /* shaker: lightning ribbon */
    {124, 106, 17, -0.03f},    /* cowbell: brutalist anvil */
    {132, 138, 92, 0.10f},     /* open hat: full-screen scythe arc */
    {202, 194, 28, 0.0f},      /* crash: explosive nova */
};
static const uint8_t ORDER[NDRUM] = {OHAT, KICK, SNARE, CLAP, COW, TOML, TOMM, TOMH, HAT, SHAKE, RIM, CRASH};
static const f32 NEST[NDRUM] = {46, 104, 70, 19, 34, 31, 58, 24, 86, 27, 114, 13};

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
    if (len < 2.0f || a < 0.02f)
        return;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 env = 1.0f - absf(2.0f * u - 1.0f) * 0.45f;
        f32 off = (i < segs) ? (hashf(seed + (uint32_t)i * 31u) * 2.0f - 1.0f) * amp * env : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py, qx, qy, w, a);
        px = qx; py = qy;
    }
}

static APART void layout(int algo, int i, f32 t, f32 beat_p, f32 punch, f32 *o)
{
    f32 a, ph = (f32)i * 0.27f;
    o[0] = HOME[i][0] + 6.5f * sin_turns(t * (0.045f + 0.004f * (f32)i) + ph);
    o[1] = HOME[i][1] + 5.5f * cos_turns(t * (0.037f + 0.005f * (f32)i) + ph * 1.3f);
    o[2] = HOME[i][2];
    o[3] = HOME[i][3] + 0.015f * sin_turns(t * 0.06f + ph);
    switch (algo) {
    default:
        break;
    case 1: {                                    /* SNAP: kinetic industrial phase-matrix across full 240x240 */
        int row = i / 4, col = i % 4;
        f32 dir = (row & 1) ? 1.0f : -1.0f;
        f32 wave = sin_turns(t * 0.14f + (f32)row * 0.33f);
        o[0] = 28.0f + (f32)col * 61.0f + dir * (14.0f * wave + 6.0f * beat_p * punch);
        o[1] = 44.0f + (f32)row * 74.0f + ((col & 1) ? -1.0f : 1.0f) * 8.0f * cos_turns(t * 0.11f + (f32)col * 0.25f);
        o[2] = i == OHAT ? 24.0f : (i == KICK ? 25.0f : 18.0f);
        o[3] = dir * 0.04f * wave;
        break;
    }
    case 2: {                                    /* DUST: zero-g roaming shrapnel storm across 0..240 */
        f32 fx = 0.035f + 0.008f * (f32)(i % 5);
        f32 fy = 0.029f + 0.007f * (f32)(i % 4);
        o[0] = 120.0f + 98.0f * sin_turns(t * fx + hashf((uint32_t)i * 7u + 1u));
        o[1] = 120.0f + 96.0f * cos_turns(t * fy + hashf((uint32_t)i * 7u + 2u));
        o[2] = HOME[i][2] * 0.68f;
        o[3] = hashf((uint32_t)i * 7u + 3u) + t * 0.065f * (i & 1 ? 1.0f : -1.0f);
        break;
    }
    case 3: {                                    /* WOOD: twin counter-swinging hydraulic pendulums */
        f32 side = (i & 1) ? 1.0f : -1.0f;
        f32 sway = 22.0f * sin_turns(t * 0.16f + (f32)(i / 2) * 0.14f);
        o[0] = 120.0f + side * (56.0f - 10.0f * beat_p) + side * sway;
        o[1] = 28.0f + (f32)(i / 2) * 37.0f;
        o[2] = 14.0f + 6.0f * hashf((uint32_t)i + 40u);
        o[3] = side * sway * 0.004f;
        break;
    }
    case 4:                                      /* TIN: full-screen orbital turbine (r=98) */
        a = (f32)i / 12.0f + t * 0.038f;
        o[0] = 120.0f + (96.0f + 6.0f * beat_p) * cos_turns(a);
        o[1] = 120.0f + (96.0f + 6.0f * beat_p) * sin_turns(a);
        o[2] = 16.0f;
        o[3] = a + 0.25f;
        break;
    case 5:                                      /* TABLA: colossal edge-to-edge nested mandalas */
        o[0] = 120.0f + 6.0f * sin_turns(t * 0.07f + (f32)i * 0.19f);
        o[1] = 120.0f + 6.0f * cos_turns(t * 0.06f + (f32)i * 0.23f);
        o[2] = NEST[i];
        o[3] = (f32)i * 0.03f + t * (0.018f + 0.004f * (f32)(i & 3)) * (i & 1 ? 1.0f : -1.0f);
        break;
    case 6: {                                    /* ZAP: corner-to-corner diagonal railgun volley */
        f32 u = (f32)i / 11.0f;
        f32 slide = 8.0f * sin_turns(t * 0.18f + u);
        o[0] = 20.0f + u * 200.0f + slide;
        o[1] = 218.0f - u * 196.0f + slide;
        o[2] = 14.0f + (f32)(i % 3) * 3.5f;
        o[3] = -0.125f;
        break;
    }
    case 7:                                      /* JUNK: full-width gravity scrapyard pit */
        o[2] = 13.0f + 15.0f * hashf((uint32_t)i + 90u);
        o[0] = 20.0f + (f32)((i * 5) % 12) * 18.2f + 6.0f * sin_turns(t * 0.05f + (f32)i * 0.4f);
        o[1] = 228.0f - o[2] - (f32)(i % 3) * 24.0f * hashf((uint32_t)i + 70u);
        o[3] = hashf((uint32_t)i + 80u) * 0.35f - 0.17f;
        break;
    }
}

/* One scary/industrial drum shape at (x, y), radius s, angle r, hit glow fill, alpha a, stroke w */
static APART void shape(int type, f32 x, f32 y, f32 s, f32 r, f32 fill, f32 a, f32 w)
{
    f32 c = cos_turns(r), sn = sin_turns(r), xy[16];
    int i;
#define PX(u, v) (x + ((u) * c - (v) * sn) * s)
#define PY(u, v) (y + ((u) * sn + (v) * c) * s)
    switch (type) {
    case KICK:
        if (fill > 0.02f) g_disc(x, y, s * 0.88f, fill * 0.65f);
        g_ring(x, y, s, w + 0.6f, a);
        g_ring(x, y, s * (0.48f + 0.18f * fill), maxf(1.0f, w * 0.65f), a * 0.85f);
        if (fill > 0.05f) {
            for (i = 0; i < 4; i++) {
                f32 ang = (f32)i * 0.25f + r;
                g_line(x + cos_turns(ang) * s * 0.72f, y + sin_turns(ang) * s * 0.72f,
                       x + cos_turns(ang) * s * 1.15f, y + sin_turns(ang) * s * 1.15f, w * 0.8f, a);
            }
        }
        break;
    case RIM:
        g_line(PX(-1.05f, 0), PY(-1.05f, 0), PX(1.05f, 0), PY(1.05f, 0), w + 1.0f + 3.2f * fill, a);
        g_line(PX(0, -1.05f), PY(0, -1.05f), PX(0, 1.05f), PY(0, 1.05f), w + 1.0f + 3.2f * fill, a);
        g_ring(x, y, s * 0.45f, 1.1f, a * 0.75f);
        break;
    case SNARE:
        xy[0] = PX(0, -1.05f);     xy[1] = PY(0, -1.05f);
        xy[2] = PX(0.96f, 0.76f);  xy[3] = PY(0.96f, 0.76f);
        xy[4] = PX(-0.96f, 0.76f); xy[5] = PY(-0.96f, 0.76f);
        if (fill > 0.02f) g_fill(xy, 3, fill * 0.72f);
        g_poly(xy, 3, 1, w, a);
        xy[0] = PX(0, 0.62f);      xy[1] = PY(0, 0.62f);
        xy[2] = PX(-0.55f, -0.35f); xy[3] = PY(-0.55f, -0.35f);
        xy[4] = PX(0.55f, -0.35f);  xy[5] = PY(0.55f, -0.35f);
        g_poly(xy, 3, 1, maxf(1.0f, w * 0.55f), a * (0.45f + 0.55f * fill));
        break;
    case CLAP: {
        f32 sp = 0.60f + 0.22f * fill;
        for (i = -1; i <= 1; i++) {
            f32 v = (f32)i * sp;
            xy[0] = PX(-1.05f, v - 0.16f); xy[1] = PY(-1.05f, v - 0.16f);
            xy[2] = PX(1.05f, v - 0.16f);  xy[3] = PY(1.05f, v - 0.16f);
            xy[4] = PX(0.92f, v + 0.16f);  xy[5] = PY(0.92f, v + 0.16f);
            xy[6] = PX(-0.92f, v + 0.16f); xy[7] = PY(-0.92f, v + 0.16f);
            if (fill > 0.02f) g_fill(xy, 4, fill * 0.85f);
            g_poly(xy, 4, 1, w * 0.8f, a);
        }
        break;
    }
    case TOML:
        xy[0] = PX(-1, -1); xy[1] = PY(-1, -1);
        xy[2] = PX(1, -1);  xy[3] = PY(1, -1);
        xy[4] = PX(1, 1);   xy[5] = PY(1, 1);
        xy[6] = PX(-1, 1);  xy[7] = PY(-1, 1);
        if (fill > 0.02f) g_fill(xy, 4, fill * 0.72f);
        g_poly(xy, 4, 1, w, a);
        g_line(PX(-0.6f, -0.6f), PY(-0.6f, -0.6f), PX(0.6f, 0.6f), PY(0.6f, 0.6f), 1.1f, a * 0.65f);
        break;
    case TOMM:
        g_ring(x, y, s, w, a);
        g_ring(x, y, s * 0.66f, 1.0f, a * 0.55f);
        g_disc(x, y, s * (0.32f + 0.52f * fill), maxf(a * 0.9f, fill));
        break;
    case HAT:
        for (i = 0; i < 8; i++) {
            f32 an = (f32)i * 0.125f + r;
            f32 rr = (i & 1) ? 0.55f : 0.95f;
            f32 px = x + cos_turns(an) * s * rr, py = y + sin_turns(an) * s * rr;
            g_line(x, y, px, py, maxf(1.0f, w * 0.45f), a * (0.45f + 0.55f * fill));
            g_disc(px, py, s * (0.11f + 0.16f * fill) + w * 0.25f, a);
        }
        break;
    case TOMH:
        g_ring(x, y, s, w + 1.4f + 4.0f * fill, a);
        g_arc(x, y, s * 0.62f, r, r + 0.55f, 1.3f, a * 0.75f);
        break;
    case SHAKE:
        for (i = 0; i < 7; i++) {
            f32 u = -1.05f + (f32)i * (2.1f / 6.0f);
            f32 v = (i & 1 ? 0.34f : -0.34f) * (1.0f + 1.6f * fill);
            xy[2 * i] = PX(u, v);
            xy[2 * i + 1] = PY(u, v);
        }
        g_poly(xy, 7, 0, w, a);
        break;
    case COW:
        xy[0] = PX(-0.56f, -1); xy[1] = PY(-0.56f, -1);
        xy[2] = PX(0.56f, -1);  xy[3] = PY(0.56f, -1);
        xy[4] = PX(1.0f, 1);    xy[5] = PY(1.0f, 1);
        xy[6] = PX(-1.0f, 1);   xy[7] = PY(-1.0f, 1);
        if (fill > 0.02f) g_fill(xy, 4, fill * 0.8f);
        g_poly(xy, 4, 1, w, a);
        g_line(PX(-0.4f, 0), PY(-0.4f, 0), PX(0.4f, 0), PY(0.4f, 0), 1.3f + 1.5f * fill, a * 0.85f);
        break;
    case OHAT:
        g_arc(x, y, s, r + 0.02f, r + 0.62f + 0.30f * fill, w * 0.75f + 2.4f * fill, a);
        g_disc(x + s * cos_turns(r + 0.02f), y + s * sin_turns(r + 0.02f), 3.5f + 3.5f * fill, a);
        break;
    default:                                     /* CRASH: jagged shrapnel nova */
        for (i = 0; i < 10; i++) {
            f32 an = (f32)i * 0.1f + r;
            f32 l0 = 0.25f - 0.18f * fill;
            f32 l1 = (i & 1 ? 0.72f : 1.08f) * (1.0f + 0.52f * fill);
            g_line(x + cos_turns(an) * s * l0, y + sin_turns(an) * s * l0,
                   x + cos_turns(an) * s * l1, y + sin_turns(an) * s * l1, w * 0.8f, a);
        }
        break;
    }
#undef PX
#undef PY
}

static SMALL APART void bonk_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t, tune = vis->k[0], decay = vis->k[1], punch = vis->k[2], dirt = vis->k[3];
    f32 scale = 1.32f - 0.58f * tune;
    f32 glow_k = 1.0f / (0.11f + 0.88f * decay * decay);
    f32 ring_k = 1.0f / (0.28f + 0.88f * decay);
    f32 lw = 1.6f + 1.9f * punch;
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 sx[NDRUM], sy[NDRUM], shake_x = 0.0f, shake_y = 0.0f;
    int i, j, k, algo = vis->algo, act[NDRUM], nact = 0;

    if (vis->fresh) {
        for (i = 0; i < NDRUM; i++) {
            f32 o[4];
            layout(algo, i, t, beat_p, punch, o);
            sh[i].x = o[0]; sh[i].y = o[1]; sh[i].sz = o[2]; sh[i].rot = o[3];
            sh[i].vx = sh[i].vy = sh[i].vs = sh[i].vr = 0.0f;
            sh[i].kx = sh[i].ky = sh[i].kvx = sh[i].kvy = 0.0f;
            sh[i].e = sh[i].pop = sh[i].popv = sh[i].fall = sh[i].fallv = 0.0f;
            sh[i].ring = 1.0f;
        }
        for (i = 0; i < NVOICE; i++)
            seen_serial[i] = vis->v[i].serial;
        kick_wave = 1.0f;
        kick_wv_a = 0.0f;
        kick_x = 120.0f;
        kick_y = 120.0f;
    }

    /* Note-ons: trigger glows, shockwaves, gravity bounces, and radial blast impulses across neighbors */
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != seen_serial[i]) {
            int d = vis->v[i].note % 12;
            Shape *s = &sh[d];
            seen_serial[i] = vis->v[i].serial;
            s->e = 1.0f;
            s->popv += 10.0f + 24.0f * punch;
            s->ring = 0.0f;
            s->fallv = -(210.0f + 330.0f * punch);
            s->vr += (d & 1 ? 1.0f : -1.0f) * (0.35f + 0.85f * punch);
            if (d == KICK || d == TOML || d == CRASH) {
                kick_wave = 0.0f;
                kick_wv_a = 1.0f;
                kick_x = s->x + s->kx;
                kick_y = s->y + s->ky;
            }
            /* Radial blast-wave scatter: push nearby entities outward */
            for (k = 0; k < NDRUM; k++) {
                if (k == d) {
                    s->kvx += (120.0f - s->x) * (0.4f + 0.8f * punch);
                    s->kvy += (120.0f - s->y) * (0.4f + 0.8f * punch);
                    continue;
                }
                f32 dx = (sh[k].x + sh[k].kx) - (s->x + s->kx);
                f32 dy = (sh[k].y + sh[k].ky) - (s->y + s->ky);
                f32 d2 = dx * dx + dy * dy;
                if (d2 > 4.0f && d2 < 24000.0f) {
                    f32 inv = rsqrtf(d2);
                    f32 blast = (95.0f + 220.0f * punch) * (1.0f - d2 / 24000.0f);
                    sh[k].kvx += dx * inv * blast;
                    sh[k].kvy += dy * inv * blast;
                }
            }
        }
    }

    grain_t += dt;
    if (grain_t > 0.075f) {
        grain_t = 0.0f;
        grain_seed = rng_next(vis->rng) | 1u;
        for (i = 0; i < NDRUM; i++) {
            jit[i][0] = rng_s(vis->rng);
            jit[i][1] = rng_s(vis->rng);
        }
    }

    kick_wave = minf(1.0f, kick_wave + dt * (1.1f + 1.3f * (1.0f - decay)));
    kick_wv_a = maxf(0.0f, kick_wv_a - dt * (1.1f + 1.2f * (1.0f - decay)));
    if (kick_wave < 0.35f) {
        f32 sk = (1.0f - kick_wave / 0.35f) * (1.5f + 3.5f * punch);
        shake_x = (hashf(grain_seed + 5u) - 0.5f) * sk;
        shake_y = (hashf(grain_seed + 9u) - 0.5f) * sk;
    }

    /* Full-screen seismic shockwave + rail/pole guides */
    if (kick_wave < 1.0f && kick_wv_a > 0.02f) {
        f32 rw = 20.0f + ease_out(kick_wave) * (135.0f + 45.0f * decay);
        f32 ra = (1.0f - kick_wave) * kick_wv_a * 0.78f;
        g_ring(kick_x, kick_y, rw, 1.8f + 1.8f * (1.0f - kick_wave), ra);
        g_ring(kick_x, kick_y, rw * 0.65f, 1.1f, ra * 0.55f);
    }
    if (algo == 3) {                             /* WOOD: full-height hydraulic rails */
        g_line(64.0f, 0.0f, 64.0f, 240.0f, 1.2f, 0.28f + 0.25f * beat_p);
        g_line(176.0f, 0.0f, 176.0f, 240.0f, 1.2f, 0.28f + 0.25f * beat_p);
    } else if (algo == 7) {                      /* JUNK: full-width floor line */
        g_line(0.0f, 229.0f, 240.0f, 229.0f, 1.6f, 0.48f);
    }

    /* Update springs and draw all 12 kinetic drum entities */
    for (j = 0; j < NDRUM; j++) {
        Shape *s;
        f32 o[4], bob, x, y, sz, a, r;
        int g;
        i = ORDER[j];
        s = &sh[i];
        layout(algo, i, t, beat_p, punch, o);
        spring(&s->x, &s->vx, o[0], 8.5f, dt);
        spring(&s->y, &s->vy, o[1], 8.5f, dt);
        spring(&s->sz, &s->vs, o[2], 8.5f, dt);
        spring(&s->rot, &s->vr, o[3], 8.5f, dt);
        spring_z(&s->kx, &s->kvx, 0.0f, 11.0f, 0.36f, dt);
        spring_z(&s->ky, &s->kvy, 0.0f, 11.0f, 0.36f, dt);
        spring_z(&s->pop, &s->popv, 0.0f, 23.0f, 0.22f, dt);
        s->e = maxf(0.0f, s->e - dt * glow_k * (0.30f + s->e));
        s->ring = minf(1.0f, s->ring + dt * ring_k);

        if (algo == 7) {                         /* JUNK: gravity toss + floor bounce */
            s->fallv += 920.0f * dt;
            s->fall += s->fallv * dt;
            if (s->fall > 0.0f) {
                s->fall = 0.0f;
                s->fallv = s->fallv > 60.0f ? -s->fallv * 0.44f : 0.0f;
            }
        } else {
            s->fall = s->fallv = 0.0f;
        }

        bob = sin_turns(t * (0.13f + 0.015f * (f32)i) + (f32)i * 0.31f);
        x = s->x + s->kx + shake_x + jit[i][0] * dirt * 2.8f + (algo == 6 ? s->pop * 28.0f : 0.0f);
        y = s->y + s->ky + shake_y + bob * 3.2f + jit[i][1] * dirt * 2.8f + s->fall - (algo == 6 ? s->pop * 24.0f : 0.0f);
        sx[i] = x;
        sy[i] = y;
        if (s->e > 0.06f)
            act[nact++] = i;

        sz = s->sz * (i == OHAT || algo == 5 ? 0.78f + 0.22f * scale : scale)
                   * (1.0f + s->pop * (i == OHAT || algo == 5 ? 0.26f : 0.78f));
        sz *= 1.0f + 0.032f * beat_p * (j & 1 ? 1.0f : -1.0f);
        if (sz < 1.5f) sz = 1.5f;
        r = s->rot + bob * 0.008f + (i == RIM || i == CRASH || i == HAT ? s->pop * 0.22f : 0.0f);
        a = 0.62f + 0.38f * sat(s->e * 3.0f);

        /* Hit additive glow + full-screen razor crosshairs on sharp snare/rim/clap hits */
        if (s->e > 0.12f) {
            g_mode(G_ADD);
            g_glow(x, y, sz * 1.45f + 12.0f, 0.36f * s->e);
            g_mode(G_MAX);
            if ((i == SNARE || i == RIM || i == CLAP) && s->e > 0.42f) {
                f32 ca = (s->e - 0.42f) * 0.68f;
                g_line(0.0f, y, 240.0f, y, 1.0f, ca);
                g_line(x, 0.0f, x, 240.0f, 1.0f, ca);
            }
        }

        /* Expanding shape-matched shockwave outline */
        if (s->ring < 1.0f) {
            f32 rr = ease_out(s->ring), ra = (1.0f - s->ring) * 0.76f;
            f32 rsz = sz * (1.0f + rr * (0.65f + 1.25f * decay) * (i == OHAT ? 0.38f : 1.0f));
            shape(i, x, y, rsz, r, 0.0f, ra, 1.35f);
            if (algo == 6)
                g_line(x - 75.0f * (1.0f - s->ring), y + 66.0f * (1.0f - s->ring), x - 12.0f, y + 10.0f, 1.6f, ra);
        }

        /* DECAY: ghostly expanding trailing silhouettes */
        for (g = 1; g <= 3; g++) {
            f32 ga = sat(decay * 3.0f - (f32)(g - 1)) * (0.40f - 0.09f * (f32)g) * (0.68f + 0.65f * sat(s->e * 2.0f));
            if (ga > 0.02f)
                shape(i, x, y, sz * (1.0f + (0.16f + 0.05f * s->e) * (f32)g * (i == OHAT ? 0.3f : 1.0f)), r, 0.0f, ga, 1.0f);
        }

        shape(i, x, y, sz, r, s->e, a, lw);
    }

    /* SNAP electromagnetic cross-ties between matrix nodes when active */
    if (algo == 1) {
        for (i = 0; i < nact; i++) {
            int d = act[i], partner = (d + 4) % NDRUM;
            g_line(sx[d], sy[d], sx[partner], sy[partner], 1.0f, sh[d].e * 0.38f);
        }
    }

    /* High-voltage lightning arcs bridging active hits across the entire 240x240 screen */
    for (i = 0; i < nact && i < 6; i++) {
        int a0 = act[i];
        f32 ea = sat(sh[a0].e * 1.4f);
        if (i + 1 < nact) {
            int a1 = act[i + 1];
            bonk_bolt(sx[a0], sy[a0], sx[a1], sy[a1], 5.5f + 6.5f * punch, 7, 1.45f + 0.85f * punch, ea * 0.92f, grain_seed + (uint32_t)a0 * 19u);
        } else if (sh[a0].e > 0.30f && punch > 0.15f) {
            int opp = (a0 + 6) % NDRUM;
            bonk_bolt(sx[a0], sy[a0], sx[opp], sy[opp], 5.0f + 5.5f * punch, 7, 1.3f + 0.7f * punch, ea * 0.65f, grain_seed + (uint32_t)a0 * 29u);
        }
    }

    /* DIRT: full-screen G_PAINT CRT fracture slices + pitted grit + static specks */
    if (dirt > 0.02f) {
        uint32_t s = grain_seed;
        int n = (int)(dirt * dirt * 130.0f);
        int ns = 1 + (int)(dirt * 5.0f);
        g_mode(G_PAINT);
        for (i = 0; i < ns; i++) {
            f32 fy = rng_f(&s) * 236.0f;
            f32 fw = 70.0f + rng_f(&s) * 170.0f;
            f32 fx = rng_f(&s) * (240.0f - fw);
            g_rect(fx, fy, fw, 1.4f + dirt * 2.4f, 0.0f);
        }
        for (i = 0; i < n; i++) {
            f32 gx = rng_f(&s) * 240.0f, gy = rng_f(&s) * 240.0f;
            g_disc(gx, gy, 0.8f + rng_f(&s) * 2.0f * dirt, 0.0f);
        }
        g_mode(G_MAX);
        for (i = 0; i < n / 2 + (int)(dirt * 14.0f); i++) {
            f32 gx = rng_f(&s) * 240.0f, gy = rng_f(&s) * 240.0f;
            g_disc(gx, gy, 0.55f + rng_f(&s) * 0.95f, 0.28f + 0.55f * rng_f(&s));
        }
    }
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
