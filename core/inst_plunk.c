/* h1 - PLUNK: a drum machine of recordings. Twelve hits, one on every note of the octave as on BONK (the
 * octave you play it in tunes it), each a real thing struck once (plunk_data.c, docs/SAMPLES.md). The
 * picture is one steel tongue drum sat in the grass of a small garden in the rain, a stone lantern and a
 * bamboo fence behind it: a note is a fat drop landing on one of its twelve tongues, which lights, throws
 * a crown of water and sends rings over the steel. The algorithm is the kit, and it changes the weather:
 * in CHIME's snow a note is a puff of powder, and in DICE, where the rain falls upward, the water leaves
 * the drum with it.
 *
 *   C kick  C# rim  D snare  D# clap  E low tom  F mid tom  F# hat  G high tom
 *   G# shaker  A bell  A# open hat  B crash
 *
 *   K1 TUNE    every hit up or down                    the drum shrinks or grows
 *   K2 DECAY   how long they ring                      how far the rings go, how long a tongue glows
 *   K3 WIND    each hit a little off its pitch, and    the rain slants, the garden leans
 *              wavering; further apart, left to right
 *   K4 STORM   every hit lands with a splash, harder   more rain, bigger crowns, and at the top lightning
 */
#include "internal.h"
#include "dsp.h"
#include "plunk_data.h"

/* ---- sound ------------------------------------------------------------------------------ */
enum { KICK, RIM, SNARE, CLAP, TOML, TOMM, HAT, TOMH, SHAKE, COW, OHAT, CRASH, NDRUM };

typedef struct Slot {
    uint8_t zone;
    int8_t semis5;                               /* fifths of a semitone */
    uint8_t level, dec;                          /* percent */
} Slot;

#define NKIT 5
static const Slot KITS[NKIT][NDRUM] = {
    {   /* WORLD: a darbuka and a frame drum under bells, bars and a gong, the bells a gamelan's five steps apart */
        {VZ_DUM, 0, 100, 100}, {VZ_TEK, 0, 90, 100}, {VZ_FRAME, 50, 90, 70}, {VZ_ZILL, 0, 80, 100},
        {VZ_LOG, 0, 100, 100}, {VZ_BALA, 0, 90, 100}, {VZ_SHAKER, 0, 70, 45}, {VZ_BALA, 24, 90, 100},
        {VZ_BELL, 0, 75, 100}, {VZ_AGOGO, -12, 80, 100}, {VZ_BELL, -36, 80, 130}, {VZ_GONG, 0, 100, 100},
    },
    {   /* HANDS: congas, bongo, cajon, and what is shaken and clapped */
        {VZ_TUMBA, -15, 100, 100}, {VZ_CLAVE, 0, 85, 100}, {VZ_QUINTO, 0, 95, 100}, {VZ_CLAP, 0, 90, 100},
        {VZ_TUMBA, 10, 95, 100}, {VZ_BONGO, -25, 95, 100}, {VZ_CABASA, 0, 75, 100}, {VZ_BONGO, 0, 95, 100},
        {VZ_SHAKER, 0, 75, 100}, {VZ_COWBELL, 0, 80, 100}, {VZ_CAJON, 0, 90, 100}, {VZ_TAMB, -15, 85, 160},
    },
    {   /* HALL: the back row of an orchestra */
        {VZ_BASSDRUM, 0, 100, 100}, {VZ_STICK, 0, 90, 100}, {VZ_SNARE, 0, 95, 100}, {VZ_SLAP, 0, 80, 100},
        {VZ_TIMP, -25, 95, 100}, {VZ_TIMP, 0, 95, 100}, {VZ_TRIANGLE, 0, 70, 12}, {VZ_TIMP, 25, 95, 100},
        {VZ_WOODBLOCK, 0, 85, 100}, {VZ_CHIME, 0, 80, 100}, {VZ_TRIANGLE, 0, 75, 100}, {VZ_CYMBAL, 0, 100, 100},
    },
    {   /* SHOP: what was lying about the workshop */
        {VZ_CAJON, -60, 100, 140}, {VZ_WOODBLOCK, -25, 90, 100}, {VZ_BRAKE, 0, 90, 55}, {VZ_SLAP, -20, 85, 100},
        {VZ_BRAKE, -60, 90, 100}, {VZ_ANVIL, -60, 85, 100}, {VZ_HAT, 0, 75, 60}, {VZ_ANVIL, -25, 85, 100},
        {VZ_CABASA, -35, 80, 100}, {VZ_COWBELL, -20, 80, 50}, {VZ_ANVIL, 15, 75, 130}, {VZ_BRAKE, 35, 85, 220},
    },
    {   /* CHIME: every hit a note */
        {VZ_MBIRA, -120, 100, 100}, {VZ_GLOCK, 60, 70, 60}, {VZ_MBIRA, 0, 90, 100}, {VZ_ZILL, 25, 75, 100},
        {VZ_CHIME, -60, 90, 100}, {VZ_CHIME, -35, 90, 100}, {VZ_TRIANGLE, 25, 65, 15}, {VZ_CHIME, -15, 90, 100},
        {VZ_GLOCK, 0, 75, 100}, {VZ_GLOCK, 35, 75, 100}, {VZ_BELL, 0, 75, 100}, {VZ_GONG, 60, 95, 100},
    },
};

static struct {
    int algo;
    f32 tune, dec, wind, storm, wow;
} K;
static uint32_t dice = 0x51D1CEu;

static void plunk_block(const Blk *b)
{
    K.algo = b->algo & 7;
    K.tune = (b->k[0] - 0.5f) * 24.0f;
    K.dec = exp2fx((b->k[1] - 0.5f) * 5.0f);
    K.wind = b->k[2];
    K.storm = b->k[3];
    K.wow = tsin(b->time * 0.7f) + 0.5f * tsin(b->time * 2.3f);
}

static void plunk_note(Voice *v, const Blk *b)
{
    int type = v->note % 12, kit = K.algo < NKIT ? K.algo : (K.algo == 5 ? 0 : 1);
    const Slot *sl = &KITS[kit][type];
    uint32_t zone = sl->zone;
    f32 semis = (f32)sl->semis5 * 0.2f;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x71BE0DEu + v->idx * 977u;
    if (K.algo == 7) {                           /* DICE: any hit of them all, and where it lands is its own business */
        zone = (rng_next(&dice) >> 8) % VZ_N;
        semis = (f32)((int)((rng_next(&dice) >> 8) % 15u) - 7);
    }
    v->q[0] = 0;                                 /* the next stored sample */
    v->q[1] = 0;                                 /* the decoder: its value (a signed number in here) */
    v->q[2] = plunk_zones[zone].idx0;             /* and its step */
    v->q[3] = zone;
    v->u[1] = 0;                                 /* how far between two stored samples, in 1/65536 */
    v->u[2] = 0;                                 /* samples since the hit */
    v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;        /* the last four decoded */
    v->s[4] = 1.0f;                              /* its dying away */
    v->s[5] = semis + (v->r1 - 0.5f) * 5.0f * K.wind * K.wind;
    v->s[6] = (f32)sl->level * 0.01f;
    v->s[7] = (f32)sl->dec * 0.01f;
    v->s[8] = v->s[9] = 0.0f;                    /* the splash's filter */
    v->s[10] = 1.0f;                             /* and its loudness */
    v->s[11] = 0.0f;                             /* TAPE's dullness */
    v->pan = clampf(((f32)type - 5.5f) * (0.06f + 0.14f * K.wind), -0.85f, 0.85f);
}

static void plunk_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const PlunkZone *z = &plunk_zones[v->q[3] < VZ_N ? v->q[3] : 0];
    const uint8_t *d = plunk_data + z->off;
    int type = v->note % 12, i;
    f32 oct = ((f32)v->note - 60.0f - (f32)type) * (1.0f / 12.0f);
    f32 semis = v->s[5] + K.tune + oct * (K.algo == 4 ? 12.0f : 5.0f) + b->bend + K.wow * K.wind * 0.35f
              + (K.algo == 5 ? -12.0f + 0.25f * K.wow : (K.algo == 6 ? 14.0f : 0.0f));
    f32 ratio = exp2fx(clampf(semis * (1.0f / 12.0f), -4.0f, 3.0f));
    uint32_t inc = (uint32_t)(ratio * (f32)z->rate * b->isr * 65536.0f), frac = v->u[1] & 0xFFFFu, idx = v->q[0];
    uint32_t len = z->len, loop = z->loop;
    int32_t pred = (int32_t)v->q[1];
    uint32_t step = v->q[2] > 88u ? 88u : v->q[2];
    f32 dec = K.dec * v->s[7] * (K.algo == 6 ? 0.45f : (K.algo == 5 ? 1.6f : 1.0f));
    f32 kd = 1.0f - onepole_k(maxf(z->tau * dec, 0.004f), b->sr), env = v->s[4];
    f32 a = v->s[0], bb = v->s[1], c = v->s[2], e = v->s[3], gain = z->gain * v->s[6];
    f32 sp = v->s[10], ksp = 1.0f - onepole_k(0.012f + 0.05f * K.storm, b->sr), splash = K.storm * K.storm * 0.5f;
    f32 drive = 1.0f + 3.0f * K.storm, dull = v->s[11], kdull = K.algo == 5 ? 0.22f : 1.0f;
    Svf fs;
    if (inc > (6u << 16))
        inc = 6u << 16;
    if (pred > 32767 || pred < -32768)
        pred = 0;
    svf_set(&fs, 5200.0f + 2500.0f * v->r2, 0.9f, b->isr);
    for (i = 0; i < n; i++) {
        f32 t, x;
        frac += inc;
        while (frac >= 65536u) {                 /* take up the next stored sample (six at most) */
            frac -= 65536u;
            a = bb;
            bb = c;
            c = e;
            if (idx >= len && loop < len) {      /* a ringing hit goes round, the decoder as it was there */
                idx = loop;
                pred = z->lpred;
                step = z->lidx > 88u ? 88u : z->lidx;
            }
            if (idx < len) {
                uint32_t nib = (d[idx >> 1] >> ((idx & 1u) << 2)) & 15u, sz = plunk_steps[step];
                int32_t q = (int32_t)(sz >> 3);
                if (nib & 4u) q += (int32_t)sz;
                if (nib & 2u) q += (int32_t)(sz >> 1);
                if (nib & 1u) q += (int32_t)(sz >> 2);
                pred = iclamp(nib & 8u ? pred - q : pred + q, -32768, 32767);
                step = (uint32_t)iclamp((int32_t)step + ((nib & 4u) ? (int32_t)((nib & 3u) * 2u + 2u) : -1), 0, 88);
                idx++;
                e = (f32)pred * (1.0f / 32768.0f);
            } else
                e = 0.0f;
        }
        t = (f32)frac * (1.0f / 65536.0f);
        x = bb + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * bb + 4.0f * c - e + t * (3.0f * (bb - c) + e - a)));
        x *= env * gain;
        env *= kd;
        if (splash > 0.002f && sp > 0.001f) {    /* STORM: the water it lands in */
            f32 lo, bp, nz = noise_s(&v->u[0]);
            SVF_TICK(fs, &v->s[8], nz, lo, bp);
            x += (nz - lo - bp * fs.k) * sp * splash;
            sp *= ksp;
        }
        dull += kdull * (x - dull);              /* TAPE: the top is gone */
        out[i] = softclip(dull * drive) * (1.0f / (0.6f + 0.4f * drive));
    }
    v->u[1] = frac; v->q[0] = idx; v->q[1] = (uint32_t)pred; v->q[2] = step;
    v->s[0] = a; v->s[1] = bb; v->s[2] = c; v->s[3] = e; v->s[4] = env; v->s[10] = sp; v->s[11] = dull;
}

/* ---- picture ---------------------------------------------------------------------------- */
typedef struct Sky {
    uint8_t n, len;
    int16_t speed;
    int8_t slant;
    uint8_t flake, bolt;
} Sky;
static const Sky SKIES[NALGO] = {
    {36, 13, 280, 14, 0, 0},                     /* WORLD: steady slanted rain */
    {22, 7, 210, -10, 0, 0},                     /* HANDS: light counter-drizzle */
    {62, 22, 420, 6, 0, 1},                      /* HALL: heavy downpour + lightning */
    {44, 10, 340, 52, 0, 0},                     /* SHOP: sideways sleet */
    {38, 1, 52, 8, 1, 0},                        /* CHIME: crystalline snow */
    {26, 28, 125, 12, 0, 0},                     /* TAPE: slow heavy streaks */
    {64, 4, 240, 18, 0, 0},                      /* TINY: fine dense mist */
    {38, 13, -260, -14, 0, 1},                   /* DICE: upward anti-gravity rain + lightning */
};

#define NRING 10
#define NFORK 8
static struct { f32 t, v; uint8_t poly; } ring[NRING];
static f32 fork_e[NFORK], bolt_t, lev_s;
static uint32_t seen_serial[NVOICE], bolt_seed;
static int next_ring;

static f32 pl_hsh(uint32_t n)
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

static APART void draw_ngon(f32 cx, f32 cy, f32 r, int sides, f32 rot_turns, f32 w, f32 a)
{
    f32 xy[16];
    int i;
    if (sides > 8)
        sides = 8;
    for (i = 0; i < sides; i++) {
        f32 t = rot_turns + (f32)i / (f32)sides;
        xy[i * 2] = cx + cos_turns(t) * r;
        xy[i * 2 + 1] = cy + sin_turns(t) * r;
    }
    g_poly(xy, sides, 1, w, a);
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
        f32 j = (i == SEG) ? 0.0f : (pl_hsh(seed + (uint32_t)i * 31u) - 0.5f) * 2.0f * amp;
        f32 nx = x0 + dx * t + px * j;
        f32 ny = y0 + dy * t + py * j;
        g_line(lx, ly, nx, ny, w, a);
        lx = nx;
        ly = ny;
    }
}

static SMALL void plunk_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t, tune = vis->k[0], decay = vis->k[1], wind = vis->k[2], storm = vis->k[3];
    int algo = vis->algo & 7, i, n;
    const Sky *sky = &SKIES[algo];
    int snow = sky->flake;
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 slant = (f32)sky->slant * 0.01f + (wind - 0.2f) * 0.65f;
    f32 dec_rate = 1.0f / (0.28f + 1.15f * decay * decay);
    f32 strike_max = 0.0f, mem_r, mem_rot, bolt_e = 0.0f;

    if (vis->fresh) {
        for (i = 0; i < NRING; i++)
            ring[i].t = 1.0f;
        for (i = 0; i < NFORK; i++)
            fork_e[i] = 0.0f;
        for (i = 0; i < NVOICE; i++)
            seen_serial[i] = vis->v[i].serial;
        bolt_t = 1.0f;
        lev_s = 0.0f;
    }

    lev_s += (sat(vis->level * 3.0f) - lev_s) * minf(1.0f, dt * 8.0f);

    /* Note-ons: strike tuning-fork shards & emit chamber shockwaves */
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != seen_serial[i]) {
            int fk = ((int)(vis->v[i].pitch + 0.5f) % NFORK + NFORK) % NFORK;
            f32 v = (f32)vis->v[i].vel * (1.0f / 127.0f);
            f32 s = 0.55f + 0.45f * v;
            seen_serial[i] = vis->v[i].serial;
            fork_e[fk] = maxf(fork_e[fk], s);
            ring[next_ring].t = 0.0f;
            ring[next_ring].v = s;
            ring[next_ring].poly = v > 0.65f || algo == 2 ? 1u : 0u;
            next_ring = (next_ring + 1) % NRING;
            if ((storm > 0.45f || sky->bolt) && v > 0.72f && bolt_t > 0.45f) {
                bolt_t = 0.0f;
                bolt_seed = rng_next(vis->rng) | 1u;
            }
        }
    }

    for (i = 0; i < NFORK; i++) {
        fork_e[i] = maxf(0.0f, fork_e[i] - dt * dec_rate * (0.35f + fork_e[i]));
        strike_max = maxf(strike_max, fork_e[i]);
    }

    bolt_t += dt * 2.8f;
    if (bolt_t >= 1.0f && (storm + (sky->bolt ? 0.32f : 0.0f)) > 0.62f && rng_f(vis->rng) < dt * (0.25f + 1.1f * storm)) {
        bolt_t = 0.0f;
        bolt_seed = rng_next(vis->rng) | 1u;
    }
    if (bolt_t < 1.0f)
        bolt_e = (1.0f - bolt_t) * (1.0f - bolt_t);

    /* Full-screen brutalist octagonal acoustic chamber & corner ticks (0..240) */
    draw_corner_ticks(24.0f, 1.8f, 0.32f + 0.34f * strike_max + 0.16f * beat_p);
    draw_ngon(120.0f, 120.0f, 116.0f, 8, 0.0625f, 2.0f, 0.34f + 0.25f * strike_max + 0.12f * beat_p);
    for (i = 0; i < NFORK; i++) {
        f32 ang = (f32)i * 0.125f;
        f32 c = cos_turns(ang), s = sin_turns(ang);
        f32 px = -s, py = c;
        f32 bx = 120.0f + c * 119.0f, by = 120.0f + s * 119.0f;
        f32 tx = 120.0f + c * 98.0f, ty = 120.0f + s * 98.0f;
        f32 baf[6] = {tx, ty, bx + px * 8.0f, by + py * 8.0f, bx - px * 8.0f, by - py * 8.0f};
        g_fill(baf, 3, 0.16f + 0.26f * fork_e[i]);
        g_poly(baf, 3, 1, 1.1f, 0.38f + 0.40f * fork_e[i]);
    }

    /* Expanding concentric & octagonal chamber shockwaves */
    for (i = 0; i < NRING; i++) {
        f32 u = ring[i].t;
        f32 e, r;
        if (u >= 1.0f)
            continue;
        e = (1.0f - u) * ring[i].v;
        r = 18.0f + (108.0f + 28.0f * decay) * ease_out(u);
        g_ring(120.0f, 120.0f, r, 1.5f * e + 0.8f, e * 0.80f);
        if (ring[i].poly)
            draw_ngon(120.0f, 120.0f, r * 0.82f, 8, 0.0625f + u * 0.125f, 1.2f, e * 0.56f);
        ring[i].t = u + dt * (1.85f - 1.15f * decay);
    }

    /* Central Chladni resonator octagon membrane & flexing spokes */
    mem_r = lerpf(64.0f, 48.0f, tune) + 4.5f * beat_p + 7.5f * strike_max;
    mem_rot = 0.0625f + 0.025f * sin_turns(t * (algo == 5 ? 0.55f : 0.95f));
    draw_ngon(120.0f, 120.0f, mem_r, 8, mem_rot, 2.0f, 0.72f + 0.28f * strike_max);
    draw_ngon(120.0f, 120.0f, mem_r * 0.62f, 4, mem_rot + 0.125f, 1.3f, 0.48f + 0.40f * strike_max);
    draw_ngon(120.0f, 120.0f, mem_r * 0.62f, 4, mem_rot, 1.3f, 0.48f + 0.40f * strike_max);

    for (i = 0; i < NFORK; i++) {
        f32 a = mem_rot + (f32)i * 0.125f;
        f32 flex = (fork_e[i] * 6.0f) * sin_turns(t * 7.5f + (f32)i * 0.25f);
        f32 c = cos_turns(a), s = sin_turns(a);
        g_line(120.0f + c * 12.0f, 120.0f + s * 12.0f,
               120.0f + c * mem_r - s * flex, 120.0f + s * mem_r + c * flex,
               1.1f, 0.35f + 0.55f * fork_e[i]);
    }
    g_mode(G_PAINT);
    g_disc(120.0f, 120.0f, 10.0f + 3.0f * strike_max, 0.0f);
    g_mode(G_MAX);
    g_ring(120.0f, 120.0f, 10.0f + 3.0f * strike_max, 1.5f, 0.90f);
    g_disc(120.0f, 120.0f, 5.0f + 3.5f * strike_max + 2.0f * lev_s, 0.90f + 0.10f * strike_max);

    /* 8 Struck vibrating radial tuning-fork shards */
    for (i = 0; i < NFORK; i++) {
        f32 ang = (f32)i * 0.125f + 0.0625f;
        f32 c = cos_turns(ang), s = sin_turns(ang);
        f32 px = -s, py = c;
        f32 e = fork_e[i];
        f32 vib = (0.5f * beat_p + 6.0f * e) * sin_turns(t * 13.0f + (f32)i * 0.19f);
        f32 r_base = 98.0f;
        f32 r_tip = 50.0f - 5.0f * e - 3.0f * tune;
        int tine;

        for (tine = -1; tine <= 1; tine += 2) {
            f32 base_off = (f32)tine * 4.2f;
            f32 tip_off = (f32)tine * (4.2f + vib);
            f32 bx = 120.0f + c * r_base + px * base_off;
            f32 by = 120.0f + s * r_base + py * base_off;
            f32 tx = 120.0f + c * r_tip + px * tip_off;
            f32 ty = 120.0f + s * r_tip + py * tip_off;
            g_beam(bx, by, tx, ty, 2.6f, 1.3f, 0.65f + 0.35f * e, 0.92f + 0.08f * e, 0.0f);
            if (e > 0.18f) {
                f32 g_off = (f32)tine * (4.2f + 6.2f * e);
                g_mode(G_ADD);
                g_line(bx, by, 120.0f + c * r_tip + px * g_off, 120.0f + s * r_tip + py * g_off, 1.2f, e * 0.44f);
                g_line(bx, by, 120.0f + c * r_tip + px * ((f32)tine * maxf(1.2f, 4.2f - 4.0f * e)),
                       120.0f + s * r_tip + py * ((f32)tine * maxf(1.2f, 4.2f - 4.0f * e)), 1.2f, e * 0.44f);
                g_mode(G_MAX);
            }
        }
        if (e > 0.25f || snow) {
            f32 ga = snow ? maxf(e * 0.65f, 0.18f + 0.15f * beat_p) : e * 0.68f;
            g_mode(G_ADD);
            g_glow(120.0f + c * r_tip, 120.0f + s * r_tip, 15.0f + 12.0f * e, ga);
            g_mode(G_MAX);
        }
    }

    /* Full-screen algo-driven storm rain / drifting snow (WIND + STORM) */
    n = (int)((f32)sky->n * (0.45f + 1.05f * storm));
    if (n > 84)
        n = 84;
    for (i = 0; i < n; i++) {
        f32 h1 = pl_hsh((uint32_t)i * 13u + 5u);
        f32 h2 = pl_hsh((uint32_t)i * 29u + 17u);
        f32 sp = (f32)sky->speed * (0.75f + 0.5f * pl_hsh((uint32_t)i * 7u + 3u));
        f32 trn = h1 * 7.0f + t * sp * (1.0f / 250.0f);
        f32 ph = fractf(trn);
        f32 y = ph * 268.0f - 14.0f;
        f32 x = fractf(h2 + ph * slant * 0.6f + (f32)ifloor(trn) * 0.37f) * 268.0f - 14.0f;
        f32 len = ((f32)sky->len + 12.0f * storm) * (0.6f + 0.6f * h1);
        f32 a = 0.20f + 0.42f * storm + 0.24f * maxf(strike_max, bolt_e);
        if ((i & 15) == 0)
            G_POLL();
        if (snow)
            g_disc(x + sin_turns(t * 0.35f + h1 * 9.0f) * (4.0f + 8.0f * wind), y, 0.9f + 1.2f * h1, a + 0.18f);
        else
            g_line(x - slant * len, y - len, x, y, 1.0f, a);
    }

    /* Jagged storm lightning flash */
    if (bolt_e > 0.05f) {
        f32 bx = 40.0f + 160.0f * pl_hsh(bolt_seed);
        f32 by = sky->speed < 0 ? 239.0f : 0.0f;
        f32 tx = 120.0f + (pl_hsh(bolt_seed + 3u) - 0.5f) * 70.0f;
        f32 ty = sky->speed < 0 ? 148.0f : 92.0f;
        draw_bolt(bx, by, tx, ty, bolt_seed, 11.0f, 2.0f, bolt_e);
        g_mode(G_ADD);
        g_glow(120.0f, 120.0f, 90.0f, bolt_e * 0.35f);
        g_mode(G_MAX);
    }
    g_mode(G_MAX);
}

const InstDef inst_plunk = {
    "PLUNK",
    {150, 222, 255},
    {"TUNE", "DECAY", "WIND", "STORM"},
    {"WORLD", "HANDS", "HALL", "SHOP", "CHIME", "TAPE", "TINY", "DICE"},
    {{50, 50, 20, 15}, 0, {0, 50, 100, 80}, {0, 55, 0, 0}, {0, 3, 18, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.7f,
    plunk_block, plunk_note, plunk_render, 0, plunk_draw,
};
