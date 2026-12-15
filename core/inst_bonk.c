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
    {0.94f, 1.45f, 1.10f, 1.15f, 1.45f, 0.12f, 0.0f, 1, 1},   /* TRAP */
    {1.12f, 1.40f, 0.72f, 1.30f, 1.50f, 0.18f, 0.0f, 0, 1},   /* UKG */
    {1.08f, 1.35f, 0.85f, 1.15f, 1.40f, 0.08f, 0.0f, 0, 1},   /* 909 */
    {0.94f, 1.65f, 1.35f, 1.05f, 0.72f, 0.25f, 0.10f, 0, 1},  /* RUMBLE */
    {1.0f, 0.6f, 0.8f, 1.6f, 1.0f, 1.1f, 0.4f, 1, 1},         /* JUNK */
    {0.98f, 1.80f, 0.72f, 1.45f, 1.25f, 0.65f, 0.30f, 2, 1},  /* SCHRANZ */
};

static struct {
    int algo;
    f32 tune, dec, punch, dirt;
} K;
static uint32_t hat_gen;
static const f32 METAL[6] = {1.0f, 1.4471f, 1.6170f, 1.9265f, 2.5028f, 2.6637f};

static SMALL void bonk_block(const Blk *b)
{
    K.algo = iclamp(b->algo, 0, NALGO - 1);
    K.tune = (b->k[0] - 0.5f) * 24.0f;
    K.dec = exp2fx((b->k[1] - 0.5f) * 5.4f);
    K.punch = b->k[2];
    K.dirt = b->k[3];
}

static SMALL void bonk_note(Voice *v, const Blk *b)
{
    int type = v->note % 12, i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0xB0A7C0DEu + v->idx * 977u;
    v->s[8] = (f32)type;
    v->s[4] = v->s[5] = v->s[6] = v->s[7] = 1.0f;
    v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
    v->s[9] = 0.0f;
    v->s[10] = 0.0f;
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
    f32 at = v->s[4], an = v->s[5], am = v->s[6], sw = v->s[7], ph = v->s[9], rlp = v->s[10], fb = v->s[11];
    f32 nlev = d->nlev * k->noise * (1.0f + 0.9f * K.dirt), tone = d->tone, mlev = d->mlev;
    f32 mf = (type == COW ? d->f0 : 320.0f) * ratio * (type == CRASH ? 1.31f : 1.0f);
    f32 drive = 1.0f + 2.5f * K.punch + 3.0f * K.dirt, click = (type == KICK || type <= TOMH) ? 0.5f * K.punch : 0.0f;
    f32 crush = clampf(k->crush + 0.8f * K.dirt * K.dirt, 0.0f, 0.95f), hold = v->s[12], hc = v->s[13], hstep = 1.0f - crush * 0.93f;
    f32 rk = onepole_k(1.0f / (H1_TAU * 110.0f), b->sr);
    int nmet = type == COW ? 2 : 6, clap = type == CLAP;
    int is_trap = K.algo == 3, is_ukg = K.algo == 4, is_909 = K.algo == 5, is_rumble = (K.algo == 6 && type == KICK), is_schranz = K.algo == 8;
    f32 tsw = d->tsw * (k->updown < 0 ? 4.0f : (is_trap && type == KICK ? 2.2f : 1.0f));
    if (is_trap)
        dec *= (type == KICK ? 1.85f : (type == HAT ? 0.65f : (type <= CLAP ? 0.68f : 0.90f)));
    else if (is_ukg)
        dec *= (type == KICK ? 0.68f : (type == CRASH ? 0.52f : 0.78f));
    kt = 1.0f - onepole_k(d->tdec * dec, b->sr);
    kn = 1.0f - onepole_k(d->ndec * dec, b->sr);
    km = 1.0f - onepole_k(d->mdec * dec, b->sr);
    ks = 1.0f - onepole_k(tsw, b->sr);
    if ((is_909 || is_ukg) && type == KICK)
        click += 0.35f * (0.4f + 0.6f * K.punch);
    else if (is_trap && type == KICK) {
        click += 0.24f * (0.3f + 0.7f * K.punch);
        drive *= 1.35f;
    }
    if (is_trap && (type == SNARE || type == RIM))
        nlev *= 1.25f;
    if (is_ukg && type == CRASH)
        mf *= 1.22f;

    if (type == OHAT && v->u[2] != hat_gen)      /* a closed hat chokes the open one */
        km = 0.995f;
    if (K.algo == 7 && tone > 0.0f) {            /* JUNK: the tone is a clank of noise in a tight filter */
        nlev += 2.6f;
        tone *= 0.3f;
    }
    svf_set(&fn, (K.algo == 7 && d->tone > 0.0f ? f0 * 2.0f : d->nfc * k->bright * (is_ukg && type == CLAP ? 1.35f : 1.0f) * (0.7f + 0.6f * v->r2)),
            K.algo == 7 ? 9.0f : (is_trap && (type == HAT || type == OHAT) ? 1.15f : d->nq), b->isr);
    svf_set(&fm, minf((is_trap ? 7600.0f : (is_ukg ? 6400.0f : 5200.0f)) * k->bright, 15500.0f), 0.8f, b->isr);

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
            if (click > 0.0f && v->u[1] < 96u) {
                /* Zero-mean damped bipolar click transient (no raw DC step pop) */
                f32 cu = 1.0f - (f32)v->u[1] * (1.0f / 96.0f);
                x += click * cu * cu * tsin((f32)v->u[1] * (1.0f / 26.0f));
            }
            if (is_rumble) {
                /* Ducked 110 Hz LP techno rumble tail with true sub-octave phase (zero DC offset) */
                v->ph[0] += f * 0.5f;
                if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
                f32 rsrc = noise_s(&v->u[0]) * 0.75f + tsin(v->ph[0]) * 0.45f;
                rlp += (rsrc - rlp) * rk;
                f32 duck = 1.0f - at * at;
                x += rlp * duck * sqrtfx(at) * (1.15f + 0.65f * K.dirt);
            }
            at *= kt;
        }
        if (nlev > 0.0f) {
            nz = noise_s(&v->u[0]);
            SVF_TICK(fn, &v->s[0], nz, lo, bp);
            x += nlev * an * (d->nmode == 0 ? lo : (d->nmode == 1 ? bp * 1.4f : nz - lo - bp * fn.k));
            an *= kn;
            if (clap && (is_ukg ? (v->u[1] == 260u || v->u[1] == 540u || v->u[1] == 820u)
                                : (v->u[1] == 420u || v->u[1] == 860u || v->u[1] == 1300u)))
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
        if (is_schranz) {
            f32 sdrv = 1.8f + 2.6f * K.punch + 2.8f * K.dirt;
            x = (softclip(x * sdrv + 0.28f) - softclip(0.28f)) * (0.95f / (0.65f + 0.35f * sdrv));
        } else {
            x = softclip(x * drive) * (1.0f / (0.55f + 0.45f * drive));
            if (is_ukg)
                x *= 1.22f;
        }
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
    v->s[4] = at; v->s[5] = an; v->s[6] = am; v->s[7] = sw; v->s[9] = ph; v->s[10] = rlp; v->s[11] = fb; v->s[12] = hold; v->s[13] = hc;
}

/* ---- picture: Full-Screen 240x240 Brutalist Dark-Techno Drum Reactor ------------------ */
typedef struct Pylon {
    f32 x, y, vx, vy;                            /* layout springs across full 240x240 */
    f32 kx, ky, kvx, kvy;                        /* blast-wave recoil springs */
    f32 rot, vr;                                 /* orientation spring */
    f32 e, pop, popv, ring, fall, fallv;         /* flash, recoil pop, shock ring, JUNK floor slam */
} Pylon;

static Pylon py[NDRUM];
static uint32_t seen_serial[NVOICE];
static uint32_t grain_seed = 1;
static f32 grain_t, jit[NDRUM][2];
static f32 hex_rot_a, hex_rot_b, hex_slam, hex_slam_v;
static f32 tri_flash_a, tri_flash_b, core_pop, core_pop_v;
static f32 kick_wave, kick_wv_a, shake_mag, cross_a, cross_x, cross_y, lev_s;
static f32 bnk_egg_t, bnk_egg_cool, bnk_egg_clk;
static f32 bnk_hist_t[8];
static uint8_t bnk_hist_i, bnk_hist_n;
static uint32_t bnk_egg_seen;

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
    f32 px = x0, py0 = y0;
    int i;
    if (len < 2.0f || a < 0.02f)
        return;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 env = 1.0f - absf(2.0f * u - 1.0f) * 0.45f;
        f32 off = (i < segs) ? (hashf(seed + (uint32_t)i * 31u) * 2.0f - 1.0f) * amp * env : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py0, qx, qy, w, a);
        px = qx; py0 = qy;
    }
}

/* 12 outer industrial pylon positions spanning the full 240x240 display for each algorithm */
static APART void pylon_layout(int algo, int i, f32 t, f32 beat_p, f32 punch, f32 tune, f32 *o)
{
    f32 a, r, ph = (f32)i * 0.27f;
    switch (algo) {
    default:                                     /* BOOM: wide perimeter ring framing 240x240 */
        a = (f32)i / 12.0f + t * 0.016f;
        r = 101.0f + 8.0f * (1.0f - tune) + 4.5f * beat_p + ((i & 1) ? 4.0f : -3.0f);
        o[0] = 120.0f + r * cos_turns(a);
        o[1] = 120.0f + r * sin_turns(a);
        o[2] = a + 0.25f;
        break;
    case 1: {                                    /* SNAP: full-screen 4x3 laser cross-matrix */
        int row = i / 4, col = i % 4;
        f32 dir = (row & 1) ? 1.0f : -1.0f;
        f32 wave = sin_turns(t * 0.14f + (f32)row * 0.33f);
        o[0] = 20.0f + (f32)col * 66.7f + dir * (10.0f * wave + 5.0f * beat_p * punch);
        o[1] = 24.0f + (f32)row * 96.0f + ((col & 1) ? -1.0f : 1.0f) * 6.0f * cos_turns(t * 0.11f + (f32)col * 0.25f);
        o[2] = dir * 0.06f * wave;
        break;
    }
    case 2:                                      /* DUST: wide roaming orbital shrapnel across 0..240 */
        o[0] = 120.0f + 104.0f * sin_turns(t * (0.032f + 0.007f * (f32)(i % 5)) + hashf((uint32_t)i * 7u + 1u));
        o[1] = 120.0f + 102.0f * cos_turns(t * (0.027f + 0.006f * (f32)(i % 4)) + hashf((uint32_t)i * 7u + 2u));
        o[2] = hashf((uint32_t)i * 7u + 3u) + t * 0.08f * (i & 1 ? 1.0f : -1.0f);
        break;
    case 3: {                                    /* WOOD: twin full-height vertical hydraulic columns */
        f32 side = (i & 1) ? 1.0f : -1.0f;
        f32 clamp_x = 92.0f - (18.0f + 14.0f * punch) * beat_p - 10.0f * tune;
        o[0] = 120.0f + side * clamp_x;
        o[1] = 18.0f + (f32)(i / 2) * 40.8f + 5.0f * sin_turns(t * 0.12f + ph);
        o[2] = side * 0.25f;
        break;
    }
    case 4:                                      /* TIN: spinning outer saw-turbine stator ring */
        a = (f32)i / 12.0f + t * (0.055f + 0.055f * punch);
        r = 104.0f + 6.0f * (1.0f - tune) + 4.0f * beat_p;
        o[0] = 120.0f + r * cos_turns(a);
        o[1] = 120.0f + r * sin_turns(a);
        o[2] = a + 0.125f;
        break;
    case 5:                                      /* TABLA: nested full-screen harmonic interference nodes */
        a = (f32)i / 12.0f + t * 0.024f * (i & 1 ? 1.0f : -1.0f);
        r = (i & 1) ? 110.0f : 96.0f;
        r += 5.0f * sin_turns(t * 0.15f + (f32)i * 0.25f);
        o[0] = 120.0f + r * cos_turns(a);
        o[1] = 120.0f + r * sin_turns(a);
        o[2] = a;
        break;
    case 6: {                                    /* ZAP: corner-to-corner X-railgun barrel pylons */
        int arm = i & 1;
        f32 u = (f32)(i / 2) / 5.0f;
        f32 s = 16.0f + u * 208.0f + 7.0f * sin_turns(t * 0.18f + ph);
        o[0] = s;
        o[1] = arm ? s : (240.0f - s);
        o[2] = arm ? 0.125f : -0.125f;
        break;
    }
    case 7:                                      /* JUNK: heavy scrapyard pylons piled over full-width floor */
        o[0] = 16.0f + (f32)((i * 5) % 12) * 18.8f + 4.0f * sin_turns(t * 0.04f + ph);
        o[1] = 212.0f - (f32)(i % 3) * 18.0f * hashf((uint32_t)i + 70u);
        o[2] = hashf((uint32_t)i + 80u) * 0.35f - 0.17f;
        break;
    }
}

/* Brutalist industrial pylon terminal node at (x, y) */
static APART void draw_pylon(f32 x, f32 y, f32 sz, f32 rot, f32 flash, f32 a, f32 w)
{
    f32 c = cos_turns(rot), sn = sin_turns(rot), xy[8];
#define PX(u, v) (x + ((u) * c - (v) * sn) * sz)
#define PY(u, v) (y + ((u) * sn + (v) * c) * sz)
    xy[0] = PX(0.0f, -1.1f); xy[1] = PY(0.0f, -1.1f);
    xy[2] = PX(0.75f, 0.0f); xy[3] = PY(0.75f, 0.0f);
    xy[4] = PX(0.0f, 1.1f);  xy[5] = PY(0.0f, 1.1f);
    xy[6] = PX(-0.75f, 0.0f); xy[7] = PY(-0.75f, 0.0f);
    if (flash > 0.04f)
        g_fill(xy, 4, flash * 0.78f);
    g_poly(xy, 4, 1, w, a);
    g_line(PX(-1.25f, 0.0f), PY(-1.25f, 0.0f), PX(1.25f, 0.0f), PY(1.25f, 0.0f), maxf(1.0f, w * 0.65f), a * (0.55f + 0.45f * flash));
    g_disc(x, y, sz * (0.22f + 0.25f * flash), a);
#undef PX
#undef PY
}

/* Full-screen tectonic triangle (r = 102..118+); fractures when frac > 0, morphs aspect in WOOD/ZAP */
static APART void draw_tectonic_tri(f32 cx, f32 cy, f32 rx, f32 ry, f32 rot, f32 frac, f32 flash, f32 w, f32 a, int inner_bevel)
{
    f32 vx[3], vy[3], xy[6];
    int i;
    for (i = 0; i < 3; i++) {
        f32 an = rot + (f32)i * (1.0f / 3.0f);
        vx[i] = cx + rx * cos_turns(an);
        vy[i] = cy + ry * sin_turns(an);
        xy[2 * i] = vx[i];
        xy[2 * i + 1] = vy[i];
    }
    if (flash > 0.03f && frac < 0.15f)
        g_fill(xy, 3, flash * 0.18f);

    if (frac > 0.06f) {
        for (i = 0; i < 3; i++) {
            int j = (i + 1) % 3;
            f32 mx = 0.5f * (vx[i] + vx[j]), my = 0.5f * (vy[i] + vy[j]);
            f32 dx = mx - cx, dy = my - cy;
            f32 inv = rsqrtf(dx * dx + dy * dy + 1.0f);
            f32 shift = frac * (9.0f + 16.0f * flash);
            f32 sx = dx * inv * shift, sy = dy * inv * shift;
            f32 gap = 0.08f + 0.14f * frac;
            f32 ax = lerpf(vx[i], vx[j], 0.5f - gap) + sx;
            f32 ay = lerpf(vy[i], vy[j], 0.5f - gap) + sy;
            f32 bx = lerpf(vx[i], vx[j], 0.5f + gap) + sx;
            f32 by = lerpf(vy[i], vy[j], 0.5f + gap) + sy;
            g_line(vx[i] + sx * 0.45f, vy[i] + sy * 0.45f, ax, ay, w, a);
            g_line(bx, by, vx[j] + sx * 0.45f, vy[j] + sy * 0.45f, w, a);
        }
    } else {
        g_poly(xy, 3, 1, w, a);
    }

    if (inner_bevel) {
        for (i = 0; i < 3; i++) {
            xy[2 * i] = cx + (vx[i] - cx) * 0.85f;
            xy[2 * i + 1] = cy + (vy[i] - cy) * 0.85f;
        }
        g_poly(xy, 3, 1, maxf(1.0f, w * 0.52f), a * (0.36f + 0.48f * flash));
        if (flash > 0.15f) {
            for (i = 0; i < 3; i++) {
                int j = (i + 1) % 3;
                f32 mx = 0.5f * (vx[i] + vx[j]), my = 0.5f * (vy[i] + vy[j]);
                g_line(cx, cy, mx, my, maxf(1.0f, w * 0.55f), flash * 0.55f);
            }
        }
    }
}

/* (hidden) 8 rapid hand-played drum hits within 1.4s trigger Warehouse Strobe rave lighting */
static APART void bonk_warehouse_strobe(f32 t, f32 rave, uint32_t f20)
{
    int b, side, r;
    f32 beat_drop, bar_h;

    if (rave <= 0.04f)
        return;

    /* 1. Overhead Warehouse Strobe Cone Beams */
    g_mode(G_ADD);
    for (b = 0; b < 4; b++) {
        f32 ox = 32.0f + (f32)b * 58.6f;
        f32 sw = 68.0f * sin_turns(t * 1.1f + (f32)b * 0.25f) * ((b & 1) ? -1.0f : 1.0f);
        f32 ba = (0.34f + 0.36f * ((f20 % 4u == 0u) ? 1.0f : 0.25f)) * rave;
        g_beam(ox, -4.0f, ox + sw, 246.0f, 4.0f, 44.0f, ba, 0.04f, 0.85f);
    }

    /* 2. Twin Scanning Galvo Laser Fans */
    for (side = -1; side <= 1; side += 2) {
        f32 lx = side < 0 ? 6.0f : 234.0f;
        f32 ly = 18.0f;
        f32 sweep = 0.14f * sin_turns(t * 1.5f + (side < 0 ? 0.0f : 0.35f));
        for (r = 0; r < 6; r++) {
            f32 ang = (side < 0 ? 0.125f : 0.375f) + ((f32)r - 2.5f) * 0.036f + sweep;
            f32 ex = lx + cos_turns(ang) * 320.0f;
            f32 ey = ly + sin_turns(ang) * 320.0f;
            g_beam(lx, ly, ex, ey, 1.6f, 1.0f, 0.72f * rave, 0.18f * rave, 0.25f);
        }
    }

    /* 3. Heavy Sub-Bass Shutter Bars pulsing at top/bottom + mid sweep */
    beat_drop = (f20 % 4u == 0u) ? 1.0f : ((f20 % 4u == 1u) ? 0.55f : 0.18f);
    bar_h = (10.0f + 24.0f * beat_drop) * rave;
    g_mode(G_PAINT);
    g_rect(0.0f, 0.0f, 240.0f, bar_h, 0.0f);
    g_rect(0.0f, 240.0f - bar_h, 240.0f, bar_h, 0.0f);
    g_mode(G_MAX);
    g_line(0.0f, bar_h, 240.0f, bar_h, 2.2f, 0.96f * rave);
    g_line(0.0f, 240.0f - bar_h, 240.0f, 240.0f - bar_h, 2.2f, 0.96f * rave);
    if ((f20 % 4u) <= 1u) {
        f32 sy = 44.0f + 152.0f * fractf(t * 3.4f);
        g_mode(G_PAINT);
        g_rect(0.0f, sy - 6.0f, 240.0f, 12.0f, 0.0f);
        g_mode(G_MAX);
        g_line(0.0f, sy - 6.0f, 240.0f, sy - 6.0f, 1.4f, 0.85f * rave);
        g_line(0.0f, sy + 6.0f, 240.0f, sy + 6.0f, 1.4f, 0.85f * rave);
    }
}

static SMALL APART void bonk_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t, tune = vis->k[0], decay = vis->k[1], punch = vis->k[2], dirt = vis->k[3];
    f32 glow_k = 1.0f / (0.11f + 0.88f * decay * decay);
    f32 ring_k = 1.0f / (0.28f + 0.88f * decay);
    f32 lw = 1.75f + 2.0f * punch;
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 px[NDRUM], py_s[NDRUM], shake_x = 0.0f, shake_y = 0.0f;
    f32 r_hex, rx_hex, ry_hex, fall_tri = 0.0f, frac_amt, rave = 0.0f, extra_shake = 0.0f;
    uint32_t f20 = 0u;
    int i, j, k, algo = vis->algo, act[NDRUM], nact = 0, strobe_inv = 0;

    if (vis->fresh) {
        for (i = 0; i < NDRUM; i++) {
            f32 o[3];
            pylon_layout(algo, i, t, beat_p, punch, tune, o);
            py[i].x = o[0]; py[i].y = o[1]; py[i].rot = o[2];
            py[i].vx = py[i].vy = py[i].vr = 0.0f;
            py[i].kx = py[i].ky = py[i].kvx = py[i].kvy = 0.0f;
            py[i].e = py[i].pop = py[i].popv = py[i].fall = py[i].fallv = 0.0f;
            py[i].ring = 1.0f;
        }
        for (i = 0; i < NVOICE; i++)
            seen_serial[i] = vis->v[i].serial;
        hex_rot_a = 0.75f;
        hex_rot_b = 0.25f;
        hex_slam = hex_slam_v = tri_flash_a = tri_flash_b = core_pop = core_pop_v = 0.0f;
        kick_wave = 1.0f;
        kick_wv_a = shake_mag = cross_a = lev_s = 0.0f;
        cross_x = cross_y = 120.0f;
        bnk_egg_t = bnk_egg_cool = bnk_egg_clk = 0.0f;
        bnk_hist_i = bnk_hist_n = 0;
        bnk_egg_seen = vis->hand;
    }

    /* Hidden Warehouse Strobe trigger: 8 rapid hand-played hits within 1.4s */
    bnk_egg_clk += dt;
    if (bnk_egg_t > 0.0f)
        bnk_egg_t = maxf(0.0f, bnk_egg_t - dt);
    if (bnk_egg_cool > 0.0f)
        bnk_egg_cool = maxf(0.0f, bnk_egg_cool - dt);
    if (bnk_egg_clk > 1000.0f && bnk_egg_t <= 0.0f) {
        bnk_egg_clk = 0.0f;
        bnk_hist_i = bnk_hist_n = 0;
    }
    if (vis->hand != bnk_egg_seen) {
        uint32_t d = vis->hand - bnk_egg_seen;
        int add = d > 4u ? 4 : (int)d;
        bnk_egg_seen = vis->hand;
        if (bnk_egg_t <= 0.0f && bnk_egg_cool <= 0.0f && EGGS_ON) {
            for (k = 0; k < add; k++) {
                bnk_hist_t[bnk_hist_i] = bnk_egg_clk;
                bnk_hist_i = (uint8_t)((bnk_hist_i + 1u) & 7u);
                if (bnk_hist_n < 8u)
                    bnk_hist_n++;
            }
            if (bnk_hist_n == 8u) {
                f32 span = bnk_egg_clk - bnk_hist_t[bnk_hist_i];
                if (span <= 1.4f) {
                    bnk_egg_t = 3.2f;
                    bnk_egg_cool = 6.0f;
                    bnk_hist_n = 0;
                }
            }
        }
    }
    if (bnk_egg_t > 0.0f) {
        f32 u = sat(1.0f - bnk_egg_t * (1.0f / 3.2f));
        if (u < 0.14f)
            rave = smooth01(u * (1.0f / 0.14f));
        else if (u < 0.84f)
            rave = 1.0f;
        else
            rave = 1.0f - smooth01((u - 0.84f) * (1.0f / 0.16f));
        f20 = (uint32_t)((3.2f - bnk_egg_t) * 20.0f);
        strobe_inv = (rave > 0.6f) && (f20 == 12u || f20 == 22u || f20 == 32u || f20 == 42u || f20 == 50u);
        extra_shake = strobe_inv ? 3.0f : rave * 1.6f;
    }

    lev_s += (minf(1.0f, vis->level * 3.0f) - lev_s) * minf(1.0f, dt * 8.0f);

    /* Note-ons: trigger pylon recoil, hydraulic core slam, hexagram flashes, shockwaves, and crosshairs */
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != seen_serial[i]) {
            int d = vis->v[i].note % 12;
            Pylon *p = &py[d];
            f32 vel_n = (f32)vis->v[i].vel * (1.0f / 127.0f);
            seen_serial[i] = vis->v[i].serial;
            p->e = 1.0f;
            p->popv += 12.0f + 22.0f * punch;
            p->ring = 0.0f;
            p->fallv = -(220.0f + 340.0f * punch);
            p->vr += (d & 1 ? 1.0f : -1.0f) * (0.35f + 0.85f * punch);

            if (d == KICK || d == TOML) {
                kick_wave = 0.0f;
                kick_wv_a = 0.85f + 0.15f * vel_n;
                core_pop_v += 16.0f + 24.0f * punch;
                hex_slam_v += 11.0f + 18.0f * punch;
                shake_mag = maxf(shake_mag, (2.2f + 4.2f * punch) * (0.6f + 0.4f * vel_n));
            } else if (d == TOMM || d == TOMH) {
                core_pop_v += 10.0f + 14.0f * punch;
                hex_slam_v += 6.0f + 9.0f * punch;
                shake_mag = maxf(shake_mag, 1.4f + 2.2f * punch);
            }
            if (d == SNARE || d == RIM) {
                tri_flash_a = 1.0f;
                hex_slam_v += 9.0f + 14.0f * punch;
                cross_a = 1.0f;
                cross_x = p->x + p->kx;
                cross_y = p->y + p->ky;
                shake_mag = maxf(shake_mag, 1.5f + 2.5f * punch);
            }
            if (d == CLAP || d == CRASH) {
                tri_flash_b = 1.0f;
                hex_slam_v += 9.0f + 14.0f * punch;
                cross_a = maxf(cross_a, 0.9f);
                cross_x = p->x + p->kx;
                cross_y = p->y + p->ky;
                if (d == CRASH) {
                    core_pop_v += 16.0f + 24.0f * punch;
                    hex_slam_v += 11.0f + 18.0f * punch;
                    shake_mag = maxf(shake_mag, (2.2f + 4.2f * punch) * (0.6f + 0.4f * vel_n));
                }
            }
            /* Radial blast-wave impulse pushing neighbor pylons */
            for (k = 0; k < NDRUM; k++) {
                f32 dx = (py[k].x + py[k].kx) - (p->x + p->kx);
                f32 dy = (py[k].y + py[k].ky) - (p->y + p->ky);
                f32 d2 = dx * dx + dy * dy;
                if (k == d) {
                    f32 cx = p->x - 120.0f, cy = p->y - 120.0f;
                    f32 cd = sqrtfx(cx * cx + cy * cy + 1.0f);
                    p->kvx += (cx / cd) * (55.0f + 95.0f * punch);
                    p->kvy += (cy / cd) * (55.0f + 95.0f * punch);
                } else if (d2 > 4.0f && d2 < 28000.0f) {
                    f32 inv = rsqrtf(d2);
                    f32 blast = (70.0f + 180.0f * punch) * (1.0f - d2 / 28000.0f);
                    py[k].kvx += dx * inv * blast;
                    py[k].kvy += dy * inv * blast;
                }
            }
        }
    }

    grain_t += dt;
    if (grain_t > 0.065f) {
        grain_t = 0.0f;
        grain_seed = rng_next(vis->rng) | 1u;
        for (i = 0; i < NDRUM; i++) {
            jit[i][0] = rng_s(vis->rng);
            jit[i][1] = rng_s(vis->rng);
        }
    }

    /* Update global reactor kinematics & springs */
    {
        f32 spin = (0.014f + 0.040f * tune + 0.045f * lev_s) * (algo == 4 ? 2.6f : 1.0f);
        hex_rot_a = fractf(hex_rot_a + dt * (spin + 0.14f * tri_flash_a * punch));
        hex_rot_b = fractf(hex_rot_b - dt * (spin * 0.85f + 0.14f * tri_flash_b * punch));
    }
    spring_z(&hex_slam, &hex_slam_v, 0.0f, 19.0f, 0.25f, dt);
    spring_z(&core_pop, &core_pop_v, 0.0f, 22.0f, 0.24f, dt);
    tri_flash_a = maxf(0.0f, tri_flash_a - dt * glow_k * (0.45f + tri_flash_a));
    tri_flash_b = maxf(0.0f, tri_flash_b - dt * glow_k * (0.45f + tri_flash_b));
    cross_a = maxf(0.0f, cross_a - dt * (3.2f - 1.6f * decay));
    kick_wave = minf(1.0f, kick_wave + dt * (1.05f + 1.25f * (1.0f - decay)));
    kick_wv_a = maxf(0.0f, kick_wv_a - dt * (1.0f + 1.1f * (1.0f - decay)));
    shake_mag = maxf(0.0f, shake_mag - dt * 16.0f);

    if (shake_mag > 0.05f || dirt > 0.15f || extra_shake > 0.02f) {
        f32 sk = shake_mag + dirt * 1.4f * (0.3f + lev_s) + extra_shake;
        shake_x = (hashf(grain_seed + 5u) - 0.5f) * 2.0f * sk;
        shake_y = (hashf(grain_seed + 9u) - 0.5f) * 2.0f * sk;
    }
    if (strobe_inv) {
        g_origin(0.0f, 0.0f);
        g_mode(G_MAX);
        g_rect(0.0f, 0.0f, 240.0f, 240.0f, 0.88f);
    }
    g_origin(shake_x, shake_y);
    g_mode(strobe_inv ? G_PAINT : G_MAX);

    /* ---- Layer 1: Full-Screen Algo Architecture (0..240 edge-to-edge) ---- */
    switch (algo) {
    default: {                                   /* BOOM: perimeter structural truss ring + radial ribs */
        f32 tr = 104.0f + 8.0f * (1.0f - tune) + 4.0f * beat_p;
        g_ring(120.0f, 120.0f, tr, 1.1f, strobe_inv ? 0.0f : (0.22f + 0.16f * beat_p));
        for (i = 0; i < 6; i++) {
            f32 an = (f32)i * (1.0f / 6.0f) + hex_rot_a;
            g_line(120.0f + 36.0f * cos_turns(an), 120.0f + 36.0f * sin_turns(an),
                   120.0f + 132.0f * cos_turns(an), 120.0f + 132.0f * sin_turns(an), 1.0f,
                   strobe_inv ? 0.0f : (0.16f + 0.18f * lev_s));
        }
        break;
    }
    case 1:                                      /* SNAP: full-screen laser cross-matrix spanning 0..240 */
        for (i = 0; i < 4; i++) {
            f32 gx = 20.0f + (f32)i * 66.7f;
            g_line(gx, 0.0f, gx, 240.0f, 1.3f, strobe_inv ? 0.0f : (0.36f + 0.22f * beat_p));
        }
        for (i = 0; i < 3; i++) {
            f32 gy = 24.0f + (f32)i * 96.0f;
            g_line(0.0f, gy, 240.0f, gy, 1.3f, strobe_inv ? 0.0f : (0.36f + 0.22f * beat_p));
        }
        for (i = 0; i < NDRUM; i++) {
            if (py[i].e > 0.25f) {
                f32 lx = py[i].x + py[i].kx, ly = py[i].y + py[i].ky;
                g_line(0.0f, ly, 240.0f, ly, 1.6f, strobe_inv ? 0.0f : py[i].e * 0.58f);
                g_line(lx, 0.0f, lx, 240.0f, 1.6f, strobe_inv ? 0.0f : py[i].e * 0.58f);
            }
        }
        break;
    case 2:                                      /* DUST: fractured sweeping orbital rings */
        g_ring(120.0f + 12.0f * cos_turns(t * 0.09f), 120.0f + 12.0f * sin_turns(t * 0.07f),
               108.0f + 10.0f * beat_p, 1.2f, strobe_inv ? 0.0f : (0.28f + 0.24f * lev_s));
        g_ring(120.0f - 10.0f * sin_turns(t * 0.06f), 120.0f + 10.0f * cos_turns(t * 0.08f),
               74.0f, 1.0f, strobe_inv ? 0.0f : 0.22f);
        break;
    case 3: {                                    /* WOOD: full-height vertical hydraulic rams (0..240) */
        f32 ram_h = 20.0f + 26.0f * beat_p + 24.0f * sat(core_pop);
        for (i = 0; i < 4; i++) {
            static const f32 RX[4] = {28.0f, 76.0f, 164.0f, 212.0f};
            g_line(RX[i], 0.0f, RX[i], 240.0f, 1.8f, strobe_inv ? 0.0f : (0.42f + 0.26f * beat_p));
        }
        g_line(76.0f, 0.0f, 76.0f, ram_h, 5.5f, strobe_inv ? 0.0f : 0.72f);
        g_line(164.0f, 0.0f, 164.0f, ram_h, 5.5f, strobe_inv ? 0.0f : 0.72f);
        g_line(76.0f, 240.0f, 76.0f, 240.0f - ram_h, 5.5f, strobe_inv ? 0.0f : 0.72f);
        g_line(164.0f, 240.0f, 164.0f, 240.0f - ram_h, 5.5f, strobe_inv ? 0.0f : 0.72f);
        g_line(0.0f, ram_h, 240.0f, ram_h, 4.0f, strobe_inv ? 0.0f : (0.72f + 0.28f * beat_p));
        g_line(0.0f, 240.0f - ram_h, 240.0f, 240.0f - ram_h, 4.0f, strobe_inv ? 0.0f : (0.72f + 0.28f * beat_p));
        g_line(0.0f, 120.0f, 240.0f, 120.0f, 1.4f + 2.6f * sat(core_pop),
               strobe_inv ? 0.0f : (0.30f + 0.55f * sat(core_pop)));
        break;
    }
    case 4: {                                    /* TIN: colossal spinning 12-tooth industrial saw-turbine */
        f32 spin = hex_rot_a * 1.2f;
        for (i = 0; i < 12; i++) {
            f32 a0 = spin + (f32)i / 12.0f, a1 = a0 + 0.045f, a2 = a0 + 1.0f / 12.0f;
            f32 r0 = 92.0f - 8.0f * tune, r1 = 117.0f + 6.0f * sat(hex_slam);
            g_line(120.0f + r0 * cos_turns(a0), 120.0f + r0 * sin_turns(a0),
                   120.0f + r1 * cos_turns(a1), 120.0f + r1 * sin_turns(a1), lw * 0.85f,
                   strobe_inv ? 0.0f : (0.65f + 0.30f * beat_p));
            g_line(120.0f + r1 * cos_turns(a1), 120.0f + r1 * sin_turns(a1),
                   120.0f + r0 * cos_turns(a2), 120.0f + r0 * sin_turns(a2), lw * 0.65f,
                   strobe_inv ? 0.0f : 0.48f);
        }
        g_ring(120.0f, 120.0f, 64.0f + 6.0f * beat_p, 1.6f, strobe_inv ? 0.0f : (0.45f + 0.35f * lev_s));
        break;
    }
    case 5: {                                    /* TABLA: colossal nested full-screen interference rings */
        f32 dx = (5.5f + 6.5f * punch) * cos_turns(t * 0.14f);
        f32 dy = (5.5f + 6.5f * punch) * sin_turns(t * 0.11f);
        for (i = 0; i < 7; i++) {
            f32 rr = 22.0f + (f32)i * 21.0f + 4.5f * sin_turns(t * 0.22f - (f32)i * 0.14f) + 6.0f * beat_p;
            f32 ra = (0.28f + 0.36f * (1.0f - (f32)i / 7.0f)) * (0.75f + 0.25f * lev_s);
            g_ring(120.0f + dx * (i & 1 ? 1.0f : -1.0f), 120.0f + dy * (i & 1 ? -1.0f : 1.0f),
                   rr, 1.35f, strobe_inv ? 0.0f : ra);
        }
        break;
    }
    case 6: {                                    /* ZAP: corner-to-corner diagonal railgun beams */
        f32 ba = 0.32f + 0.55f * maxf(sat(core_pop), maxf(tri_flash_a, tri_flash_b));
        f32 bw = 1.8f + 4.5f * punch * maxf(sat(core_pop), beat_p * 0.5f);
        if (strobe_inv) {
            g_line(0.0f, 0.0f, 240.0f, 240.0f, bw, 0.0f);
            g_line(0.0f, 240.0f, 240.0f, 0.0f, bw, 0.0f);
        } else {
            g_mode(G_ADD);
            g_beam(0.0f, 0.0f, 240.0f, 240.0f, bw, bw, ba, ba, 0.7f);
            g_beam(0.0f, 240.0f, 240.0f, 0.0f, bw, bw, ba, ba, 0.7f);
            g_mode(G_MAX);
            g_line(0.0f, 0.0f, 240.0f, 240.0f, 1.3f, 0.50f + 0.40f * ba);
            g_line(0.0f, 240.0f, 240.0f, 0.0f, 1.3f, 0.50f + 0.40f * ba);
        }
        break;
    }
    case 7:                                      /* JUNK: full-width steel floor anvil */
        g_line(0.0f, 226.0f, 240.0f, 226.0f, 2.4f, strobe_inv ? 0.0f : (0.72f + 0.28f * beat_p));
        g_line(0.0f, 232.0f, 240.0f, 232.0f, 1.2f, strobe_inv ? 0.0f : 0.38f);
        fall_tri = 20.0f + py[KICK].fall * 0.72f;
        break;
    }

    /* ---- Layer 2: Massive Concentric Seismic Shockwave Rings (out to r=155+) ---- */
    if (kick_wave < 1.0f && kick_wv_a > 0.02f) {
        f32 rw = 18.0f + ease_out(kick_wave) * (137.0f + 22.0f * decay);
        f32 ra = strobe_inv ? 0.0f : ((1.0f - kick_wave) * kick_wv_a * 0.88f);
        g_ring(120.0f, 120.0f, rw, 2.2f + 2.2f * (1.0f - kick_wave), ra);
        g_ring(120.0f, 120.0f, rw * 0.68f, 1.35f, strobe_inv ? 0.0f : ra * 0.62f);
        if (!strobe_inv && decay > 0.3f)
            g_ring(120.0f, 120.0f, rw * 0.42f, 1.0f, ra * 0.40f * decay);
    }

    /* ---- Layer 3: Full-Screen Counter-Rotating Tectonic Triangles / Hexagram (r=102..118) ---- */
    r_hex = (107.0f + 10.5f * (1.0f - tune)) + hex_slam * (10.0f + 14.0f * punch) + 3.5f * beat_p;
    rx_hex = algo == 3 ? r_hex * 0.72f : r_hex;
    ry_hex = algo == 3 ? r_hex * 1.10f : r_hex;
    frac_amt = sat((algo == 2 ? 0.55f : (algo == 7 ? 0.45f : 0.0f)) + 0.65f * maxf(tri_flash_a, tri_flash_b) + 0.45f * dirt);

    /* DECAY ghost silhouettes of the tectonic hexagram */
    if (!strobe_inv) {
        for (k = 1; k <= 2; k++) {
            f32 ga = sat(decay * 2.0f - (f32)(k - 1)) * (0.28f - 0.08f * (f32)k) * (0.6f + 0.4f * maxf(tri_flash_a, tri_flash_b));
            if (ga > 0.02f) {
                f32 sc = 1.0f + (0.065f + 0.03f * sat(hex_slam)) * (f32)k;
                draw_tectonic_tri(120.0f, 120.0f + fall_tri, rx_hex * sc, ry_hex * sc, hex_rot_a, 0.0f, 0.0f, 1.0f, ga, 0);
                draw_tectonic_tri(120.0f, 120.0f + fall_tri, rx_hex * sc, ry_hex * sc, hex_rot_b, 0.0f, 0.0f, 1.0f, ga, 0);
            }
        }
    }
    draw_tectonic_tri(120.0f, 120.0f + fall_tri, rx_hex, ry_hex, hex_rot_a, frac_amt,
                      strobe_inv ? 0.0f : tri_flash_a,
                      lw * (0.95f + 0.35f * tri_flash_a),
                      strobe_inv ? 0.0f : (0.66f + 0.34f * tri_flash_a), 1);
    draw_tectonic_tri(120.0f, 120.0f + fall_tri, rx_hex, ry_hex, hex_rot_b, frac_amt,
                      strobe_inv ? 0.0f : tri_flash_b,
                      lw * (0.95f + 0.35f * tri_flash_b),
                      strobe_inv ? 0.0f : (0.66f + 0.34f * tri_flash_b), 1);

    /* ---- Layer 4: Central Hydraulic Piston Core ---- */
    {
        f32 cr = (24.0f + 12.0f * (1.0f - tune)) * (1.0f + 0.22f * sat(core_pop) + 0.08f * beat_p);
        f32 ca = strobe_inv ? 0.0f : (0.72f + 0.28f * sat(core_pop + beat_p * 0.4f));
        if (!strobe_inv && (core_pop > 0.04f || beat_p > 0.2f)) {
            g_mode(G_ADD);
            g_glow(120.0f, 120.0f + fall_tri, cr * 2.1f, (0.28f * sat(core_pop) + 0.14f * beat_p));
            g_mode(G_MAX);
        }
        if (!strobe_inv && core_pop > 0.05f)
            g_disc(120.0f, 120.0f + fall_tri, cr * 0.62f * sat(core_pop * 1.4f), sat(core_pop) * 0.85f);
        g_ring(120.0f, 120.0f + fall_tri, cr, lw * 1.15f, ca);
        g_ring(120.0f, 120.0f + fall_tri, cr * 0.52f, maxf(1.2f, lw * 0.75f), strobe_inv ? 0.0f : ca * 0.85f);
        for (i = 0; i < 4; i++) {
            f32 an = (f32)i * 0.25f + hex_rot_a * 0.5f;
            g_line(120.0f + cr * 0.68f * cos_turns(an), 120.0f + fall_tri + cr * 0.68f * sin_turns(an),
                   120.0f + cr * 1.25f * cos_turns(an), 120.0f + fall_tri + cr * 1.25f * sin_turns(an), lw * 0.85f, ca);
        }
    }

    /* ---- Layer 5: Edge-to-Edge Razor Crosshairs on SNARE / RIM / CLAP ---- */
    if (!strobe_inv && cross_a > 0.04f) {
        f32 ca = cross_a * 0.86f;
        g_line(0.0f, cross_y, 240.0f, cross_y, 1.2f + 1.4f * punch * cross_a, ca);
        g_line(cross_x, 0.0f, cross_x, 240.0f, 1.2f + 1.4f * punch * cross_a, ca);
        if (cross_a > 0.35f) {
            g_line(0.0f, 120.0f, 240.0f, 120.0f, 1.0f, (cross_a - 0.35f) * 0.75f);
            g_line(120.0f, 0.0f, 120.0f, 240.0f, 1.0f, (cross_a - 0.35f) * 0.75f);
        }
    }

    /* ---- Layer 6: 12 Outer Industrial Pylons & Cross-Screen Lightning Arcs ---- */
    for (j = 0; j < NDRUM; j++) {
        Pylon *p = &py[j];
        f32 o[3], bob, x, y, psz, a;
        pylon_layout(algo, j, t, beat_p, punch, tune, o);
        spring(&p->x, &p->vx, o[0], 9.0f, dt);
        spring(&p->y, &p->vy, o[1], 9.0f, dt);
        spring(&p->rot, &p->vr, o[2], 9.0f, dt);
        spring_z(&p->kx, &p->kvx, 0.0f, 12.0f, 0.35f, dt);
        spring_z(&p->ky, &p->kvy, 0.0f, 12.0f, 0.35f, dt);
        spring_z(&p->pop, &p->popv, 0.0f, 22.0f, 0.24f, dt);
        p->e = maxf(0.0f, p->e - dt * glow_k * (0.32f + p->e));
        p->ring = minf(1.0f, p->ring + dt * ring_k);

        if (algo == 7) {
            p->fallv += 940.0f * dt;
            p->fall += p->fallv * dt;
            if (p->fall > 0.0f) {
                p->fall = 0.0f;
                p->fallv = p->fallv > 65.0f ? -p->fallv * 0.42f : 0.0f;
            }
        } else {
            p->fall = p->fallv = 0.0f;
        }

        bob = sin_turns(t * (0.14f + 0.015f * (f32)j) + (f32)j * 0.31f);
        x = p->x + p->kx + jit[j][0] * dirt * 2.5f;
        y = p->y + p->ky + bob * 2.5f + jit[j][1] * dirt * 2.5f + p->fall;
        px[j] = x;
        py_s[j] = y;
        if (p->e > 0.06f)
            act[nact++] = j;

        psz = (9.5f + 2.5f * (1.0f - tune)) * (1.0f + p->pop * 0.55f);
        a = strobe_inv ? 0.0f : (0.62f + 0.38f * sat(p->e * 2.5f));
        if (!strobe_inv && p->e > 0.12f) {
            g_mode(G_ADD);
            g_glow(x, y, psz * 2.2f + 10.0f, 0.36f * p->e);
            g_mode(G_MAX);
        }
        if (!strobe_inv && p->ring < 1.0f) {
            f32 rr = ease_out(p->ring), ra = (1.0f - p->ring) * 0.78f;
            g_ring(x, y, psz * (1.1f + rr * (1.8f + 1.8f * decay)), 1.3f, ra);
        }
        draw_pylon(x, y, psz, p->rot, strobe_inv ? 0.0f : p->e, a, lw * 0.82f);
    }

    /* SNAP matrix cross-ties on active nodes */
    if (algo == 1) {
        for (i = 0; i < nact; i++) {
            int d = act[i], partner = (d + 4) % NDRUM;
            g_line(px[d], py_s[d], px[partner], py_s[partner], 1.2f, strobe_inv ? 0.0f : py[d].e * 0.48f);
        }
    }

    /* Bold high-voltage lightning arcs tearing between active perimeter pylons and core */
    for (i = 0; i < nact && i < 6; i++) {
        int a0 = act[i];
        f32 ea = sat(py[a0].e * 1.4f);
        f32 amp = 6.0f + 7.5f * punch;
        f32 bw = 1.45f + 0.95f * punch;
        bonk_bolt(px[a0], py_s[a0], 120.0f, 120.0f + fall_tri, amp, 7, bw,
                  strobe_inv ? 0.0f : ea * 0.92f, grain_seed + (uint32_t)a0 * 17u);
        if (i + 1 < nact) {
            int a1 = act[i + 1];
            bonk_bolt(px[a0], py_s[a0], px[a1], py_s[a1], amp * 1.15f, 8, bw * 0.95f,
                      strobe_inv ? 0.0f : ea * 0.88f, grain_seed + (uint32_t)a0 * 31u);
        } else if (py[a0].e > 0.25f && punch > 0.12f) {
            int opp = (a0 + 6) % NDRUM;
            bonk_bolt(px[a0], py_s[a0], px[opp], py_s[opp], amp * 1.1f, 8, bw * 0.85f,
                      strobe_inv ? 0.0f : ea * 0.72f, grain_seed + (uint32_t)a0 * 43u);
        }
    }

    /* ---- Layer 7: DIRT black G_PAINT CRT fracture tears + grit ---- */
    if (!strobe_inv && dirt > 0.02f) {
        uint32_t s = grain_seed;
        int n = (int)(dirt * dirt * 95.0f);
        int ns = 1 + (int)(dirt * 5.0f);
        g_origin(0.0f, 0.0f);
        g_mode(G_PAINT);
        for (i = 0; i < ns; i++) {
            f32 fy = rng_f(&s) * 236.0f;
            f32 fw = 75.0f + rng_f(&s) * 165.0f;
            f32 fx = rng_f(&s) * (240.0f - fw);
            g_rect(fx, fy, fw, 1.5f + dirt * 2.6f, 0.0f);
        }
        for (i = 0; i < n; i++) {
            f32 gx = rng_f(&s) * 240.0f, gy = rng_f(&s) * 240.0f;
            g_disc(gx, gy, 0.8f + rng_f(&s) * 1.8f * dirt, 0.0f);
        }
        g_mode(G_MAX);
        for (i = 0; i < n / 2 + (int)(dirt * 12.0f); i++) {
            f32 gx = rng_f(&s) * 240.0f, gy = rng_f(&s) * 240.0f;
            g_disc(gx, gy, 0.55f + rng_f(&s) * 0.9f, 0.30f + 0.50f * rng_f(&s));
        }
    }
    g_origin(0.0f, 0.0f);
    if (strobe_inv) {
        g_mode(G_PAINT);
        g_rect(0.0f, 0.0f, 240.0f, 22.0f, 0.0f);
        g_rect(0.0f, 218.0f, 240.0f, 22.0f, 0.0f);
        g_mode(G_MAX);
    } else if (rave > 0.04f) {
        bonk_warehouse_strobe(t, rave, f20);
    }
    g_mode(G_MAX);
}

const InstDef inst_bonk = {
    "BONK",
    {255, 255, 255},
    {"TUNE", "DECAY", "PUNCH", "DIRT"},
    {"808 DOOM", "SNAP-707", "ASH-LOFI", "TRAP-808", "UKG 2STEP", "909 RAVE", "RUMBLE", "IRON JUNK", "SCHRANZ"},
    {{50, 50, 45, 5}, 0, {0, 50, 100, 75}, {0, 55, 0, 0}, {0, 3, 12, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.55f,
    bonk_block, bonk_note, bonk_render, 0, bonk_draw,
};
