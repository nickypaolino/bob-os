/* h1 - KOI: struck metal and wood over still water. A handpan, a tongue drum, a kalimba, a marimba,
 * drops, a gamelan bar, a singing bowl, rain. Every one is a handful of partials that ring and die.
 * The picture is a pond from above: stones, lily pads, a lotus, and koi under them. Every note you
 * strike lands in the water at its own place, and the fish come to it as if it were food.
 *
 *   K1 MALLET  soft felt to hard wood                    the lotus opens, the splash throws more drops
 *   K2 RIPPLE  two bars a hair apart: beating            the water moves, rings spread from every pad
 *   K3 LINGER  how long it rings                         the rings last, the fish trail a longer wake
 *   K4 SINK    lowered into the water: it bends, dulls   the fish go deep, bubbles come up
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
typedef struct KAlgo {
    f32 r[4];                    /* where the partials sit */
    f32 a[4];                    /* how loud */
    f32 d[4];                    /* seconds each takes to die, at middle C with LINGER half way */
    f32 strike;                  /* the knock of the mallet itself */
    f32 beat;                    /* Hz of beating it has even with RIPPLE at nothing */
} KAlgo;
static const KAlgo KA[NALGO] = {
    /* PAN     */ {{1.0f, 2.0f, 3.0f, 5.04f}, {1.0f, 0.5f, 0.32f, 0.07f}, {1.5f, 1.0f, 0.7f, 0.12f}, 0.5f, 0.0f},
    /* LOG DRUM */ {{1.0f, 2.0f, 3.0f, 4.98f}, {1.0f, 0.55f, 0.35f, 0.12f}, {1.15f, 0.14f, 0.06f, 0.03f}, 0.65f, 0.0f},
    /* KALIMBA */ {{1.0f, 2.0f, 5.8f, 12.3f}, {1.0f, 0.12f, 0.3f, 0.1f}, {1.1f, 0.5f, 0.09f, 0.03f}, 0.6f, 0.0f},
    /* MARIMBA */ {{1.0f, 3.98f, 9.9f, 2.0f}, {1.0f, 0.32f, 0.1f, 0.04f}, {0.55f, 0.13f, 0.045f, 0.3f}, 0.7f, 0.0f},
    /* DONK     */ {{1.0f, 2.0f, 4.0f, 3.0f}, {1.0f, 0.8f, 0.25f, 0.1f}, {0.42f, 0.085f, 0.03f, 0.05f}, 0.25f, 0.0f},
    /* GAMELAN  */ {{1.0f, 2.76f, 5.4f, 8.93f}, {1.0f, 0.5f, 0.28f, 0.14f}, {2.4f, 1.5f, 0.7f, 0.3f}, 0.6f, 2.2f},
    /* KOTO     */ {{1.0f, 2.0f, 3.01f, 5.05f}, {1.0f, 0.65f, 0.35f, 0.18f}, {2.2f, 0.95f, 0.35f, 0.11f}, 0.85f, 0.9f},
    /* MICRO    */ {{1.0f, 2.0f, 3.02f, 5.18f}, {1.0f, 0.55f, 0.35f, 0.22f}, {0.34f, 0.095f, 0.055f, 0.035f}, 0.6f, 0.0f},
    /* VACTROL */ {{1.0f, 2.0f, 3.0f, 5.0f}, {1.0f, 0.45f, 0.25f, 0.12f}, {0.95f, 0.35f, 0.15f, 0.07f}, 0.35f, 0.0f},
};

static struct {
    int algo;
    f32 mallet, ripple, linger, sink, lmul;
} K;
static f32 sink_l[2], sink_r[2];

static SMALL void koi_block(const Blk *b)
{
    K.algo = iclamp(b->algo, 0, NALGO - 1);
    K.mallet = b->k[0];
    K.ripple = b->k[1];
    K.linger = b->k[2];
    K.sink = b->k[3];
    K.lmul = exp2fx((K.linger - 0.5f) * 4.0f);
}

static SMALL void koi_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x0C01F157u + v->idx * 7919u;
    if (v->env < 0.001f)
        for (i = 0; i < 6; i++)
            v->ph[i] = 0.0f;
    for (i = 0; i < 4; i++)
        v->s[i] = 1.0f;                          /* every partial struck at once */
    v->s[4] = 1.0f;                              /* the knock */
    v->s[5] = 1.0f;                              /* LOG DRUM / DONK / KOTO: pitch thump/twang */
    v->s[6] = 0.0f;
    v->s[7] = 0.0f;
    v->s[8] = 1.0f;
    v->s[9] = 0.0f;                              /* the soft mallet's way in */
    v->s[11] = v->s[12] = v->s[13] = 0.0f;       /* LPG / Karplus SVF & feedback state */
}

static void koi_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const KAlgo *a = &KA[K.algo];
    Svf lpg;
    f32 dt = (f32)n * b->isr, pitch = v->pitch + b->bend, m = K.mallet, ks, f, d0, d[4], g[4], d4, rd, inv, hit, hk, nlp = v->s[10], nk, att = v->s[9], da, atk, amp;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3], p4 = v->ph[4], strike, fb = v->s[13];
    int algo = K.algo, i, k;
    f32 trim = (algo == 1 || algo == 4) ? 0.78f : (algo == 7 || algo == 3 || algo == 8 ? 0.72f : (algo == 6 ? 0.68f : 0.55f));

    v->s[7] = 0.0f;
    v->s[8] = 1.0f;
    amp = v->s[8];
    hit = v->s[4];
    pitch += v->s[7];
    pitch -= K.sink * K.sink * 5.0f * (1.0f - exp2fx(-v->age * 4.0f));          /* SINK: the note bends as it goes under */
    if (algo == 1) {                             /* LOG DRUM: crisp downward woody pitch thump */
        pitch += (10.0f + 8.0f * m) * v->s[5];
        v->s[5] *= exp2fx(-dt * 1.4427f / 0.016f);
    } else if (algo == 4) {                      /* DONK: tight rubbery pitch snap */
        pitch += 5.0f * v->s[5];
        v->s[5] *= exp2fx(-dt * 1.4427f / 0.011f);
    } else if (algo == 6) {                      /* KOTO: subtle plectrum string tension settle */
        pitch += (0.35f + 0.5f * m) * v->s[5];
        v->s[5] *= exp2fx(-dt * 1.4427f / 0.020f);
    }
    ks = clampf(exp2fx((60.0f - pitch) * (1.0f / 30.0f)), 0.35f, 2.2f);       /* low bars ring longer */
    f = mtof(pitch);
    d0 = minf(f * b->isr, 0.45f);
    g[0] = a->a[0];
    g[1] = a->a[1] * (0.35f + 1.3f * m);
    g[2] = a->a[2] * (0.12f + 1.8f * m);
    g[3] = a->a[3] * (0.05f + 2.2f * m);
    for (k = 0; k < 4; k++) {
        d[k] = d0 * a->r[k];
        if (d[k] > 0.42f) { d[k] = 0.0f; g[k] = 0.0f; }                          /* too high to be a pitch any more */
        g[k] *= v->s[k];
    }
    if (algo == 7) {                             /* MICRO: stochastic harmonic shimmer partial */
        static const f32 SHIM_R[4] = {3.0f, 4.0f, 5.0f, 6.0f};
        int si = iclamp((int)(v->r1 * 4.0f), 0, 3);
        d[3] = d0 * (SHIM_R[si] + 0.015f * v->r2);
        if (d[3] > 0.42f) { d[3] = 0.0f; g[3] = 0.0f; }
        v->s[6] += (rng_f(&v->u[0]) - v->s[6]) * 0.04f;
    }
    /* RIPPLE: a second bar a few cycles a second away from the first */
    d4 = d0 + (a->beat + K.ripple * (0.5f + 6.0f * K.ripple)) * b->isr;
    rd = minf(0.85f, a->beat > 0.0f ? 0.3f + K.ripple : K.ripple * 1.5f);
    inv = 1.0f / (1.0f + rd * 0.6f);
    strike = a->strike * (0.12f + 1.5f * m * m);
    nk = 0.06f + 0.7f * m;
    hk = 1.0f - b->isr / (0.003f + 0.012f * (1.0f - m));
    atk = 0.007f * (1.0f - m) * (1.0f - m);
    da = atk > 0.0f ? b->isr / atk : 1.0f;
    if (algo == 6) {                             /* KOTO: Karplus-inspired harmonic damping LPF */
        f32 koto_c = clampf(f * (1.8f + (3.5f + 10.0f * m * VEL_FM(v)) * v->s[1] * v->s[1]), 140.0f, 13000.0f);
        svf_set(&lpg, koto_c, 0.85f + 0.7f * m, b->isr);
    } else if (algo == 7) {                      /* MICRO: resonant woody pluck filter */
        f32 micro_c = clampf(f * (1.4f + (2.5f + 6.5f * m) * v->s[1] * v->s[1]) * (0.85f + 0.3f * v->r2), 140.0f, 12000.0f);
        svf_set(&lpg, micro_c, 2.1f + 2.6f * K.ripple, b->isr);
    } else if (algo == 8) {                      /* VACTROL: Buchla 292 wavefolded FM LPG pluck */
        f32 lpg_c = clampf((140.0f + 5600.0f * v->s[0] * v->s[0]) * (0.4f + 1.4f * m), 120.0f, 14000.0f);
        svf_set(&lpg, lpg_c, 0.9f + 1.4f * K.ripple, b->isr);
    } else {
        lpg.g = lpg.k = lpg.a1 = lpg.a2 = lpg.a3 = 0.0f;
    }

    for (i = 0; i < n; i++) {
        f32 x;
        nlp += (noise_s(&v->u[0]) - nlp) * nk;
        if (algo == 1) {                         /* LOG DRUM: hollow woody FM sub-log drum */
            f32 fm_log = (0.45f + 1.35f * m) * VEL_FM(v);
            f32 body = tsin(p0 + fm_log * (0.55f * v->s[1] * tsin(p1) + 0.45f * v->s[2] * tsin(p2)));
            x = softclip(body * (1.15f + 0.5f * m)) * v->s[0] + 0.25f * rd * v->s[0] * tsin(p4) + nlp * hit * strike * 0.65f;
        } else if (algo == 4) {                  /* DONK: UKG 1:2 hollow rubbery FM bass */
            f32 fm_donk = (0.8f + 2.4f * m) * VEL_FM(v) * v->s[1];
            f32 donk = tsin(p0 + fm_donk * tsin(p1) + 0.35f * fm_donk * v->s[2] * tsin(p2));
            x = softclip((donk + 0.22f * rd * tsin(p4)) * 1.2f) * v->s[0] + nlp * hit * strike * 0.4f;
        } else if (algo == 6) {                  /* KOTO: FM harmonic plucked string + plectrum click */
            f32 fm_k = (0.28f + 0.42f * m * v->s[1]) * VEL_FM(v);
            f32 lo, bp, str;
            fb = tsin(p0 + fm_k * fb + 0.25f * v->s[2] * tsin(p1));
            str = fb + rd * tsin(p4 + fm_k * 0.7f * tsin(p4)) + 0.35f * v->s[3] * tsin(p2) + nlp * hit * strike;
            SVF_TICK(lpg, &v->s[11], str, lo, bp);
            (void)bp;
            x = lo * v->s[0] * 1.1f;
        } else if (algo == 7) {                  /* MICRO: minimal resonant woody pluck + stochastic shimmer */
            f32 lo, bp;
            f32 wood = tsin(p0 + (0.35f + 1.1f * m * v->s[2]) * tsin(p1)) + 0.4f * v->s[2] * tsin(p2) + 0.32f * nlp * hit * strike;
            SVF_TICK(lpg, &v->s[11], wood, lo, bp);
            x = softclip((lo * 0.72f + bp * 0.52f) * 1.15f) * v->s[0] + (0.14f + 0.22f * K.ripple) * v->s[6] * v->s[3] * tsin(p3) + 0.25f * rd * v->s[0] * tsin(p4);
        } else if (algo == 8) {
            f32 fm = tsin(p0 + (0.4f + 1.8f * m * v->s[1]) * tsin(p1) + 0.3f * K.ripple * tsin(p2));
            f32 fold = tsin(fm * (0.28f + 0.62f * m * v->s[0])) + 0.35f * nlp * hit * strike;
            f32 lo, bp;
            SVF_TICK(lpg, &v->s[11], fold, lo, bp);
            (void)bp;
            x = lo * v->s[0] * 1.35f;
        } else {
            x = g[0] * (tsin(p0) + rd * tsin(p4)) * inv + g[1] * tsin(p1) + g[2] * tsin(p2) + g[3] * tsin(p3) + nlp * hit * strike;
        }
        out[i] = x * trim * att * amp;
        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += d[1]; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += d[2]; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += d[3]; if (p3 >= 1.0f) p3 -= 1.0f;
        p4 += d4; if (p4 >= 1.0f) p4 -= 1.0f;
        hit *= hk;
        att += da; if (att > 1.0f) att = 1.0f;
    }
    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3; v->ph[4] = p4;
    for (k = 0; k < 4; k++)
        v->s[k] *= exp2fx(-dt * 1.4427f / (a->d[k] * K.lmul * ks));
    v->s[4] = hit;
    v->s[9] = att;
    v->s[10] = nlp;
    v->s[13] = fb;
}

static void koi_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 cut = 16000.0f * exp2fx(-K.sink * 4.8f), k = onepole_k(1.0f / (H1_TAU * cut), b->sr);
    f32 drv = 1.0f + 0.9f * K.sink * K.sink, inv = 1.0f / (1.0f + 0.35f * K.sink * K.sink);
    int i;
    for (i = 0; i < n; i++) {                    /* SINK: warm saturated underwater LP */
        sink_l[0] += (l[i] - sink_l[0]) * k; sink_l[1] += (sink_l[0] - sink_l[1]) * k;
        sink_r[0] += (r[i] - sink_r[0]) * k; sink_r[1] += (sink_r[0] - sink_r[1]) * k;
        l[i] = softclip(sink_l[1] * drv) * inv;
        r[i] = softclip(sink_r[1] * drv) * inv;
    }
}

/* ---- picture ---------------------------------------------------------------------------- */
#define NFISH 6
#define NJ 14
#define NRIP 10
#define NDROP 14

typedef struct KoiFish {
    f32 j[NJ][2];
    f32 hx, hy;
    f32 sp, tx, ty, ph, ex, fa, flare;
    uint8_t chase;
} KoiFish;
typedef struct KoiRip { f32 x, y, age, hard; } KoiRip;

static KoiFish fish[NFISH];
static KoiRip rip[NRIP];
static struct { f32 x, y, age; } rain_drop[NDROP];
static uint32_t vser[NVOICE];
static f32 k_scale, drop_acc, lev_s;
static int rip_i, drop_i;

static const struct { uint8_t n; f32 sc; } FK[NALGO] = {
    {2, 1.04f}, /* PAN */
    {3, 0.92f}, /* TONGUE */
    {6, 0.62f}, /* KALIMBA */
    {2, 1.00f}, /* MARIMBA */
    {2, 0.98f}, /* DROPS */
    {2, 1.04f}, /* GAMELAN */
    {1, 1.24f}, /* BOWL */
    {3, 0.94f}, /* RAIN */
    {3, 0.90f}, /* VACTROL */
};

static f32 hsh(uint32_t n)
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

static void fish_place(KoiFish *f, int i, f32 seg)
{
    int j;
    f32 u = (f32)i * 0.27f;
    f32 x = 120.0f + 70.0f * sin_turns(u);
    f32 y = 120.0f + 52.0f * sin_turns(u * 2.0f);
    f32 dx = cos_turns(u), dy = 1.4f * cos_turns(u * 2.0f);
    f32 inv = rsqrtf(dx * dx + dy * dy + 1e-4f);
    dx *= inv;
    dy *= inv;
    for (j = 0; j < NJ; j++) {
        f->j[j][0] = x - dx * seg * (f32)j;
        f->j[j][1] = y - dy * seg * (f32)j;
    }
    f->hx = dx;
    f->hy = dy;
    f->sp = 34.0f;
    f->tx = x + dx * 20.0f;
    f->ty = y + dy * 20.0f;
    f->ph = hsh((uint32_t)i + 51u);
    f->ex = 0.0f;
    f->fa = 0.0f;
    f->flare = 0.0f;
    f->chase = 0;
}

static f32 frog_hsh2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (f32)(((h ^ (h >> 16)) >> 8) & 65535u) * (1.0f / 32768.0f) - 1.0f;
}

static APART void koi_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 amp, int segs, f32 w, f32 a, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0, len = sqrtfx(dx * dx + dy * dy);
    f32 nx = len > 0.1f ? -dy / len : 0.0f, ny = len > 0.1f ? dx / len : 0.0f;
    f32 px = x0, py = y0;
    int i;
    if (len < 2.0f || a < 0.02f)
        return;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 off = (i < segs) ? frog_hsh2((int)seed + i * 31, i) * amp : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py, qx, qy, w, a);
        px = qx;
        py = qy;
    }
}

static APART void fish_move(KoiFish *f, int i, int algo, f32 scale, f32 lev, f32 ripple, f32 t, f32 dt, f32 vortex_u)
{
    f32 seg = 7.2f * scale;
    f32 hx = f->j[0][0], hy = f->j[0][1];
    f32 dx, dy, d2, inv, cr, dot, amt, ang, want;
    f32 base = (algo == 2 ? 54.0f : 38.0f) + 22.0f * lev + 16.0f * ripple + 115.0f * vortex_u;
    int j;

    dx = f->tx - hx;
    dy = f->ty - hy;
    d2 = dx * dx + dy * dy;
    if (f->chase && (d2 < (18.0f * scale) * (18.0f * scale) || f->ex <= 0.05f))
        f->chase = 0;

    if (vortex_u > 0.05f) {
        /* Feeding Frenzy: tight luminous spiral vortex around center anomaly */
        f32 an = fractf(t * (0.95f + 0.35f * vortex_u) + (f32)i / (f32)NFISH);
        f32 rad = lerpf(72.0f, 32.0f + 16.0f * sin_turns(t * 1.4f + (f32)i * 0.31f), vortex_u);
        f->tx = 120.0f + cos_turns(an + 0.14f) * rad;
        f->ty = 120.0f + sin_turns(an + 0.14f) * rad;
        f->flare = maxf(f->flare, vortex_u);
        f->ex = maxf(f->ex, 0.85f * vortex_u);
        dx = f->tx - hx;
        dy = f->ty - hy;
        d2 = dx * dx + dy * dy;
    } else if (!f->chase) {
        if (algo == 1) {
            /* TONGUE: tight nose-to-tail sonar vortex */
            f32 rx = hx - 120.0f, ry = hy - 120.0f;
            f32 ri = rsqrtf(rx * rx + ry * ry + 1.0f);
            rx *= ri;
            ry *= ri;
            f->tx = 120.0f + rx * 64.0f - ry * 48.0f;
            f->ty = 120.0f + ry * 64.0f + rx * 48.0f;
        } else if (algo == 2 && i > 0) {
            /* KALIMBA: schooling cyber-minnows trailing apex koi */
            f32 side = (i & 1) ? 1.0f : -1.0f;
            f->tx = fish[0].j[3][0] - fish[0].hy * side * (16.0f + 12.0f * (f32)(i / 2));
            f->ty = fish[0].j[3][1] + fish[0].hx * side * (16.0f + 12.0f * (f32)(i / 2));
        } else {
            /* Fluid full-screen figure-8 Lissajous patrol */
            f32 u = fractf(t * (0.056f + 0.016f * ripple + 0.012f * lev) + (f32)i * 0.48f + 0.045f);
            f->tx = 120.0f + 76.0f * sin_turns(u);
            f->ty = 120.0f + 56.0f * sin_turns(u * 2.0f);
        }
        dx = f->tx - hx;
        dy = f->ty - hy;
        d2 = dx * dx + dy * dy;
    }

    f->ex = maxf(0.0f, f->ex - dt * 0.55f);
    f->flare = maxf(0.0f, f->flare - dt * 1.15f);
    inv = rsqrtf(d2 + 0.25f);
    dx *= inv;
    dy *= inv;
    cr = f->hx * dy - f->hy * dx;
    dot = f->hx * dx + f->hy * dy;
    amt = dot < 0.0f ? (cr >= 0.0f ? 1.0f : -1.0f) : cr;
    want = base * (1.0f + (vortex_u > 0.05f ? 1.2f : 1.6f) * f->ex);
    ang = amt * want / maxf(vortex_u > 0.05f ? 12.0f : 16.0f, (vortex_u > 0.05f ? 22.0f : 26.0f) * scale) * dt;
    hx = f->hx - f->hy * ang;
    hy = f->hy + f->hx * ang;
    inv = rsqrtf(hx * hx + hy * hy + 1e-6f);
    f->hx = hx * inv;
    f->hy = hy * inv;
    want *= 0.45f + 0.55f * maxf(0.0f, dot);
    f->sp += (want - f->sp) * minf(1.0f, dt * (vortex_u > 0.05f ? 6.5f : 4.5f));
    f->ph = fractf(f->ph + dt * (0.85f + f->sp * 0.025f + 0.45f * ripple + 1.2f * vortex_u));

    f->j[0][0] += f->hx * f->sp * dt;
    f->j[0][1] += f->hy * f->sp * dt;
    for (j = 1; j < NJ; j++) {
        f32 ex = f->j[j][0] - f->j[j - 1][0];
        f32 ey = f->j[j][1] - f->j[j - 1][1];
        f32 k = seg * rsqrtf(ex * ex + ey * ey + 1e-4f);
        f->j[j][0] = f->j[j - 1][0] + ex * k;
        f->j[j][1] = f->j[j - 1][1] + ey * k;
        if (j >= 2) {
            f32 stiff = minf(0.45f, dt * 3.5f);
            f->j[j][0] += (2.0f * f->j[j - 1][0] - f->j[j - 2][0] - f->j[j][0]) * stiff;
            f->j[j][1] += (2.0f * f->j[j - 1][1] - f->j[j - 2][1] - f->j[j][1]) * stiff;
            ex = f->j[j][0] - f->j[j - 1][0];
            ey = f->j[j][1] - f->j[j - 1][1];
            k = seg * rsqrtf(ex * ex + ey * ey + 1e-4f);
            f->j[j][0] = f->j[j - 1][0] + ex * k;
            f->j[j][1] = f->j[j - 1][1] + ey * k;
        }
    }
}

static APART void draw_cyber_koi(const KoiFish *f, f32 scale, f32 wave_amp, f32 flare, f32 linger, f32 dim)
{
    f32 jx[NJ], jy[NJ], nx[NJ], ny[NJ];
    f32 a = f->fa * dim;
    f32 ds = 7.2f * scale;
    int i;

    if (a < 0.02f)
        return;

    for (i = 0; i < NJ; i++) {
        f32 frac = (f32)i / (f32)(NJ - 1);
        f32 ex, ey, inv, lat;
        if (i == 0) {
            ex = f->hx;
            ey = f->hy;
        } else {
            ex = f->j[i - 1][0] - f->j[i][0];
            ey = f->j[i - 1][1] - f->j[i][1];
            inv = rsqrtf(ex * ex + ey * ey + 1e-4f);
            ex *= inv;
            ey *= inv;
        }
        nx[i] = -ey;
        ny[i] = ex;
        lat = sin_turns(f->ph - frac * 0.68f) * wave_amp * scale * (0.12f + 0.88f * frac * frac);
        jx[i] = f->j[i][0] + nx[i] * lat;
        jy[i] = f->j[i][1] + ny[i] * lat;
    }

    /* Ghostly caudal wake behind tail (LINGER) */
    {
        int nw = 3 + (int)(linger * 4.5f);
        f32 tx = jx[NJ - 1] - jx[NJ - 2], ty = jy[NJ - 1] - jy[NJ - 2];
        f32 inv = rsqrtf(tx * tx + ty * ty + 1e-4f);
        f32 px0 = jx[NJ - 1], py0 = jy[NJ - 1];
        tx *= inv;
        ty *= inv;
        g_mode(G_ADD);
        for (i = 0; i < nw; i++) {
            f32 frac = 1.0f + (f32)(i + 1) * 0.09f;
            f32 lat = sin_turns(f->ph - frac * 0.68f) * wave_amp * scale;
            f32 px1 = jx[NJ - 1] + tx * ds * (f32)(i + 1) + nx[NJ - 1] * lat * 0.35f;
            f32 py1 = jy[NJ - 1] + ty * ds * (f32)(i + 1) + ny[NJ - 1] * lat * 0.35f;
            f32 wa = (1.0f - (f32)i / (f32)nw) * (0.18f + 0.32f * flare + 0.18f * linger) * a;
            f32 w0 = maxf(0.8f, (3.4f - (f32)i * 0.40f) * scale);
            f32 w1 = maxf(0.6f, (2.8f - (f32)i * 0.40f) * scale);
            g_beam(px0, py0, px1, py1, w0, w1, wa, wa * 0.55f, 1.0f);
            px0 = px1;
            py0 = py1;
        }
        g_mode(G_MAX);
    }

    /* Forked scythe caudal tail at joint NJ-1 */
    {
        f32 tx = jx[NJ - 1] - jx[NJ - 2], ty = jy[NJ - 1] - jy[NJ - 2];
        f32 inv = rsqrtf(tx * tx + ty * ty + 1e-4f);
        int sgn;
        tx *= inv;
        ty *= inv;
        for (sgn = -1; sgn <= 1; sgn += 2) {
            f32 spread = (f32)sgn * (14.5f + 4.5f * flare) * scale;
            f32 tail_len = (28.0f + 7.5f * flare) * scale;
            f32 tipx = jx[NJ - 1] + tx * tail_len + nx[NJ - 1] * spread;
            f32 tipy = jy[NJ - 1] + ty * tail_len + ny[NJ - 1] * spread;
            f32 midx = jx[NJ - 1] + tx * tail_len * 0.52f + nx[NJ - 1] * spread * 0.78f;
            f32 midy = jy[NJ - 1] + ty * tail_len * 0.52f + ny[NJ - 1] * spread * 0.78f;
            g_beam(jx[NJ - 1], jy[NJ - 1], midx, midy, 2.2f * scale, 3.2f * scale, 0.88f * a, 0.72f * a, 0.0f);
            g_beam(midx, midy, tipx, tipy, 3.2f * scale, 0.6f, 0.72f * a, 0.25f * a, 0.0f);
            g_line(jx[NJ - 1], jy[NJ - 1], midx * 0.5f + jx[NJ - 1] * 0.5f + tx * 8.0f * scale,
                   midy * 0.5f + jy[NJ - 1] * 0.5f + ty * 8.0f * scale, 1.1f * scale, 0.58f * a);
        }
    }

    /* Sleek pectoral & pelvic scythe fins */
    if (scale > 0.55f) {
        int fidx, sgn;
        for (fidx = 0; fidx < 2; fidx++) {
            int ji = fidx == 0 ? 3 : 8;
            f32 span = (fidx == 0 ? 24.5f : 12.5f) * scale * (1.0f + 0.16f * flare);
            f32 back = (fidx == 0 ? 14.5f : 9.5f) * scale;
            f32 bx = jx[ji + 1] - jx[ji - 1], by = jy[ji + 1] - jy[ji - 1];
            f32 inv = rsqrtf(bx * bx + by * by + 1e-4f);
            bx *= inv;
            by *= inv;
            for (sgn = -1; sgn <= 1; sgn += 2) {
                f32 tipx = jx[ji] + nx[ji] * (f32)sgn * span + bx * back;
                f32 tipy = jy[ji] + ny[ji] * (f32)sgn * span + by * back;
                f32 root2x = jx[ji + 2] + nx[ji + 2] * (f32)sgn * span * 0.30f + bx * back * 0.25f;
                f32 root2y = jy[ji + 2] + ny[ji + 2] * (f32)sgn * span * 0.30f + by * back * 0.25f;
                f32 tri[6] = {jx[ji], jy[ji], tipx, tipy, root2x, root2y};
                g_fill(tri, 3, (0.20f + 0.22f * flare) * a);
                g_line(jx[ji], jy[ji], tipx, tipy, 1.5f * scale, 0.94f * a);
                g_line(tipx, tipy, root2x, root2y, 1.0f * scale, 0.68f * a);
                g_line(jx[ji + 1], jy[ji + 1], tipx * 0.62f + jx[ji] * 0.38f, tipy * 0.62f + jy[ji] * 0.38f, 1.0f, 0.48f * a);
            }
        }
    }

    /* Skeletal cyber-ribcage & glowing spinal column */
    for (i = 1; i < NJ; i++) {
        f32 u = (f32)i / (f32)(NJ - 1);
        f32 w_body = (u < 0.22f ? 0.55f + 0.45f * smooth01(u / 0.22f) : (1.0f - 0.85f * (u - 0.22f) / 0.78f));
        f32 half_w = (11.5f + 2.5f * flare) * scale * w_body;

        if (i >= 2 && i <= NJ - 3) {
            f32 bx = jx[i + 1] - jx[i - 1], by = jy[i + 1] - jy[i - 1];
            f32 inv = rsqrtf(bx * bx + by * by + 1e-4f);
            int sgn;
            bx *= inv;
            by *= inv;
            for (sgn = -1; sgn <= 1; sgn += 2) {
                f32 rx = jx[i] + nx[i] * (f32)sgn * half_w + bx * (3.6f * scale);
                f32 ry = jy[i] + ny[i] * (f32)sgn * half_w + by * (3.6f * scale);
                f32 mx = jx[i] + nx[i] * (f32)sgn * half_w * 0.58f + bx * (1.0f * scale);
                f32 my = jy[i] + ny[i] * (f32)sgn * half_w * 0.58f + by * (1.0f * scale);
                g_line(jx[i], jy[i], mx, my, 1.4f * scale, (0.72f + 0.24f * flare) * a);
                g_line(mx, my, rx, ry, 1.0f * scale, (0.54f + 0.38f * flare) * a);
            }
        }

        g_beam(jx[i - 1], jy[i - 1], jx[i], jy[i],
               (3.4f - u * 2.0f) * scale, (3.4f - u * 2.0f) * scale,
               (0.86f + 0.14f * flare) * a, (0.76f + 0.16f * flare) * a, 0.2f);
        if ((i & 1) == 0 && i < NJ - 2)
            g_disc(jx[i], jy[i], (2.0f - u * 0.9f) * scale, a);
    }

    /* Predatory cyber-skull + sensor barbels at head (joints 0..2) */
    {
        f32 fx = jx[0] - jx[1], fy = jy[0] - jy[1];
        f32 inv = rsqrtf(fx * fx + fy * fy + 1e-4f);
        f32 tipx, tipy, jaw_w = 9.4f * scale, skull[8];
        int sgn;
        fx *= inv;
        fy *= inv;
        tipx = jx[0] + fx * (12.0f * scale);
        tipy = jy[0] + fy * (12.0f * scale);
        skull[0] = tipx; skull[1] = tipy;
        skull[2] = jx[1] + nx[1] * jaw_w; skull[3] = jy[1] + ny[1] * jaw_w;
        skull[4] = jx[2] + fx * 2.0f * scale; skull[5] = jy[2] + fy * 2.0f * scale;
        skull[6] = jx[1] - nx[1] * jaw_w; skull[7] = jy[1] - ny[1] * jaw_w;

        g_mode(G_PAINT);
        g_fill(skull, 4, 0.0f);
        g_mode(G_MAX);
        g_fill(skull, 4, (0.28f + 0.28f * flare) * a);
        g_poly(skull, 4, 1, 1.7f * scale, a);

        for (sgn = -1; sgn <= 1; sgn += 2) {
            f32 b1x = jx[0] + nx[0] * (f32)sgn * 7.2f * scale + fx * 3.5f * scale;
            f32 b1y = jy[0] + ny[0] * (f32)sgn * 7.2f * scale + fy * 3.5f * scale;
            f32 b2x = jx[2] + nx[2] * (f32)sgn * 18.0f * scale - fx * 6.5f * scale;
            f32 b2y = jy[2] + ny[2] * (f32)sgn * 18.0f * scale - fy * 6.5f * scale;
            f32 ex = jx[0] + nx[0] * (f32)sgn * 4.5f * scale + fx * 1.8f * scale;
            f32 ey = jy[0] + ny[0] * (f32)sgn * 4.5f * scale + fy * 1.8f * scale;
            g_beam(tipx - fx * 3.0f * scale, tipy - fy * 3.0f * scale, b1x, b1y, 1.5f * scale, 1.1f * scale, 0.92f * a, 0.72f * a, 0.0f);
            g_beam(b1x, b1y, b2x, b2y, 1.1f * scale, 0.4f, 0.72f * a, 0.16f * a, 0.0f);
            g_disc(ex, ey, 1.7f * scale, a);
        }
        g_mode(G_ADD);
        g_glow(jx[0], jy[0], 17.0f * scale, (0.20f + 0.34f * flare) * a);
        g_mode(G_MAX);
    }
}

static void strike_at(f32 pitch, f32 hard, int algo, int nfish)
{
    int pc = ((int)(pitch + 0.5f) % 12 + 12) % 12, i, best = -1, second = -1;
    f32 x = 28.0f + sat((pitch - 48.0f) * (1.0f / 36.0f)) * 184.0f;
    f32 y = 30.0f + (f32)((pc * 7) % 12) * (180.0f / 11.0f);
    f32 bd = 1e9f, sd = 1e9f;
    KoiRip *r = &rip[rip_i];
    rip_i = (rip_i + 1) % NRIP;
    r->x = x;
    r->y = y;
    r->age = 0.0f;
    r->hard = hard;

    for (i = 0; i < nfish; i++) {
        f32 dx = fish[i].j[0][0] - x, dy = fish[i].j[0][1] - y;
        f32 d = dx * dx + dy * dy + (fish[i].chase ? 4000.0f : 0.0f);
        if (d < bd) { sd = bd; second = best; bd = d; best = i; }
        else if (d < sd) { sd = d; second = i; }
    }
    for (i = 0; i < nfish; i++) {
        if (i == best || (i == second && nfish >= 3) || algo == 2) {
            fish[i].tx = x + (algo == 2 ? (hsh((uint32_t)i + 71u) - 0.5f) * 44.0f : 0.0f);
            fish[i].ty = y + (algo == 2 ? (hsh((uint32_t)i + 91u) - 0.5f) * 44.0f : 0.0f);
            fish[i].chase = 1;
            fish[i].ex = 1.0f;
            fish[i].flare = maxf(fish[i].flare, 0.45f + 0.55f * hard);
        }
    }
}

/* (hidden) five notes down at once is a stone in the pond: triggers Feeding Frenzy vortex + bio-electric sparks. */
static f32 frog;
static int frog_done;

static APART void frenzy_step(const Vis *vis, f32 *frenzy_out, f32 *vortex_out)
{
    int i, held = 0;
    f32 frenzy_env = 0.0f, vortex_u = 0.0f;

    for (i = 0; i < NVOICE; i++)
        held += vis->v[i].on && vis->v[i].gate && !vis->v[i].seq;
    if (held < 2)
        frog_done = 0;
    if (held >= 5 && !frog_done && frog <= 0.0f && EGGS_ON) {
        frog_done = 1;
        frog = 1.0f;
        eng_cue(CUE_KOI);
    }

    if (frog > 0.0f) {
        frog -= vis->dt * 0.28f;
        if (frog <= 0.0f) {
            frog = 0.0f;
            rip[rip_i].x = 120.0f;
            rip[rip_i].y = 120.0f;
            rip[rip_i].age = 0.0f;
            rip[rip_i].hard = 0.65f;
            rip_i = (rip_i + 1) % NRIP;
        } else {
            f32 u = 1.0f - frog;
            if (u < 0.17f) {
                frenzy_env = smooth01(u / 0.17f);
                vortex_u = frenzy_env * 0.45f;
            } else if (u < 0.83f) {
                frenzy_env = 1.0f;
                vortex_u = 0.45f + 0.55f * smooth01((u - 0.17f) / 0.20f);
            } else {
                f32 d = 1.0f - smooth01((u - 0.83f) / 0.17f);
                frenzy_env = d;
                vortex_u = d * 0.40f;
            }
        }
    }
    *frenzy_out = frenzy_env;
    *vortex_out = vortex_u;
}

static APART void frenzy_bg(f32 t, f32 frenzy_env)
{
    f32 pulse, cr, ru;
    int i;
    if (frenzy_env <= 0.02f)
        return;
    pulse = 0.65f + 0.35f * sin_turns(t * 4.5f);
    g_mode(G_ADD);
    for (i = 0; i < 5; i++) {
        f32 r = 24.0f + (f32)i * 12.5f;
        f32 a0 = fractf(t * (1.1f + 0.15f * (f32)i) + (f32)i * 0.2f);
        g_arc(120.0f, 120.0f, r, a0, a0 + 0.38f, 2.4f - (f32)i * 0.25f, (0.58f - (f32)i * 0.08f) * frenzy_env);
    }
    g_glow(120.0f, 120.0f, 44.0f * frenzy_env * (0.85f + 0.35f * pulse), 0.72f * frenzy_env);
    g_mode(G_MAX);

    cr = (8.0f + 5.0f * pulse) * frenzy_env;
    g_disc(120.0f, 120.0f, cr * 0.55f, frenzy_env);
    g_ring(120.0f, 120.0f, cr * 1.45f, 1.8f, 0.92f * frenzy_env);
    for (i = 0; i < 4; i++) {
        f32 an = t * 1.4f + (f32)i * 0.25f;
        g_line(120.0f + cos_turns(an) * cr * 2.1f, 120.0f + sin_turns(an) * cr * 2.1f,
               120.0f - cos_turns(an) * cr * 2.1f, 120.0f - sin_turns(an) * cr * 2.1f,
               1.5f, 0.95f * frenzy_env);
    }
    ru = fractf(t * 2.2f);
    g_ring(120.0f, 120.0f, 10.0f + ru * 110.0f, 1.4f, (1.0f - ru) * 0.75f * frenzy_env);
}

static APART void frenzy_fg(f32 t, f32 vortex_u)
{
    int i, j;
    uint32_t frm;
    if (vortex_u <= 0.15f)
        return;
    frm = (uint32_t)(t * 20.0f);
    for (i = 0; i < NFISH; i++) {
        if (fish[i].fa > 0.25f && ((frm + (uint32_t)i) & 1u) == 0u)
            koi_bolt(fish[i].j[0][0], fish[i].j[0][1], 120.0f, 120.0f,
                     5.5f, 4, 1.4f, 0.85f * vortex_u * fish[i].fa, frm * 41u + (uint32_t)i * 17u);
    }
    for (j = 0; j < 14; j++) {
        f32 su = fractf(hsh((uint32_t)j + 800u) + t * 2.4f);
        f32 an = hsh((uint32_t)j + 840u) + su * 0.22f;
        f32 sr = 24.0f + su * 78.0f;
        g_disc(120.0f + cos_turns(an) * sr, 120.0f + sin_turns(an) * sr,
               1.8f * (1.0f - su * 0.5f), (1.0f - su) * vortex_u);
    }
}

static SMALL void koi_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t, mallet = vis->k[0], ripple = vis->k[1], linger = vis->k[2], sink = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 life = 0.85f + 2.8f * linger, dim = 1.0f - 0.54f * sink;
    f32 hit_flare = 0.0f, moon_a, rain_a, drop_a, gam_a, frenzy_env, vortex_u;
    int algo = vis->algo, nfish = FK[algo].n, i, j;

    if (vis->fresh) {
        k_scale = FK[algo].sc;
        for (i = 0; i < NFISH; i++)
            fish_place(&fish[i], i, 7.2f * k_scale);
        for (i = 0; i < NRIP; i++)
            rip[i].age = 1e3f;
        for (i = 0; i < NDROP; i++)
            rain_drop[i].age = 1.0f;
        for (i = 0; i < NVOICE; i++)
            vser[i] = vis->v[i].serial;
        frog = 0.0f;
        lev_s = 0.0f;
        drop_acc = 0.0f;
    }

    frenzy_step(vis, &frenzy_env, &vortex_u);
    lev_s += (sat(vis->level * 3.0f) - lev_s) * minf(1.0f, dt * 8.0f);
    k_scale += (FK[algo].sc - k_scale) * minf(1.0f, dt * 2.5f);

    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].serial != vser[i]) {
            vser[i] = vis->v[i].serial;
            if (vis->v[i].on)
                strike_at(vis->v[i].pitch, 0.28f + 0.72f * sat(mallet * 0.75f + (f32)vis->v[i].vel * (0.35f / 127.0f)), algo, nfish);
        }
    }

    for (i = 0; i < NFISH; i++) {
        KoiFish *f = &fish[i];
        f32 sc = i == 0 ? k_scale : (i == 1 ? 0.64f * k_scale : 0.56f * k_scale);
        f32 want_fa = i < nfish ? 1.0f : frenzy_env;
        f->fa += (want_fa - f->fa) * minf(1.0f, dt * (frenzy_env > 0.05f ? 4.5f : 2.2f));
        if (i >= nfish && frenzy_env <= 0.05f)
            f->chase = 0;
        if (f->fa > 0.01f)
            fish_move(f, i, algo, sc, lev_s, ripple, t, dt, vortex_u);
        hit_flare = maxf(hit_flare, f->flare);
    }
    for (i = 0; i < NRIP; i++)
        rip[i].age += dt;

    /* Full-screen abyssal sonar framing rings & corner ticks */
    g_ring(120.0f, 120.0f, 116.0f + 3.0f * beat_p, 1.0f, 0.08f + 0.12f * beat_p + 0.10f * ripple);
    g_ring(120.0f, 120.0f, 148.0f, 1.0f, 0.07f + 0.09f * beat_p + 0.08f * ripple);
    if (ripple > 0.08f) {
        f32 ar = 84.0f + 16.0f * fractf(t * 0.25f);
        g_ring(120.0f, 120.0f, ar, 1.0f, (0.06f + 0.18f * ripple) * (1.0f - (ar - 84.0f) * 0.06f));
    }
    draw_corner_ticks(16.0f, 1.4f, 0.26f + 0.26f * beat_p + 0.22f * ripple);

    /* Algo-specific water atmosphere (GAMELAN moon, BOWL harmonic halo, MARIMBA bars) */
    moon_a = algo == 5 ? mt : (vis->algo_prev == 5 ? 1.0f - mt : 0.0f);
    if (moon_a > 0.02f) {
        f32 cx = 120.0f, cy = 114.0f, r = 34.0f;
        f32 wb = (0.7f + 2.8f * ripple + 2.4f * lev_s) * sin_turns(t * 0.21f);
        g_ellipse(cx, cy, r + wb, r - wb, 1.1f, 0.34f * moon_a * dim);
        g_ellipse(cx, cy, r + 8.0f - wb * 1.4f, r + 8.0f + wb * 1.4f, 1.0f, 0.18f * moon_a * dim);
        for (j = 0; j < 4; j++) {
            f32 y = cy + r + 10.0f + (f32)j * 8.0f;
            f32 hw = (20.0f - (f32)j * 4.0f) * (0.8f + 0.2f * sin_turns(t * 0.3f + (f32)j * 0.3f));
            g_line(cx - hw + wb * 2.0f, y, cx + hw + wb * 2.0f, y, 1.5f, (0.28f - 0.05f * (f32)j) * moon_a * dim);
        }
    }
    gam_a = algo == 3 ? mt : (vis->algo_prev == 3 ? 1.0f - mt : 0.0f);
    if (gam_a > 0.02f && hit_flare > 0.05f) {
        g_line(0.0f, 120.0f, 240.0f, 120.0f, 1.0f, 0.14f * gam_a * hit_flare);
        g_line(120.0f, 0.0f, 120.0f, 240.0f, 1.0f, 0.14f * gam_a * hit_flare);
    }

    /* Expanding concentric sonar ripple rings + MALLET splash bursts */
    drop_a = algo == 4 ? mt : (vis->algo_prev == 4 ? 1.0f - mt : 0.0f);
    for (i = 0; i < NRIP; i++) {
        KoiRip *r = &rip[i];
        f32 u = r->age / life;
        f32 big = (algo == 6 ? 1.38f : (algo == 4 ? 1.18f : 1.0f));
        f32 rad, a, sp_u;
        int nd;
        if (u >= 1.0f)
            continue;
        rad = 6.0f + (124.0f * r->hard + 34.0f * ripple) * big * ease_out(u);
        a = (1.0f - u) * (1.0f - u) * r->hard;
        g_ring(r->x, r->y, rad, 1.3f + 1.7f * (1.0f - u), a * 0.85f);
        if (u > 0.10f)
            g_ring(r->x, r->y, rad * 0.68f, 1.0f, a * (0.38f + 0.20f * ripple));
        if ((r->hard > 0.55f || ripple > 0.35f) && u > 0.18f)
            g_ring(r->x, r->y, rad * 0.42f, 1.0f, a * 0.32f);
        if (u < 0.35f) {
            f32 k = (1.0f - u / 0.35f) * r->hard;
            g_mode(G_ADD);
            g_glow(r->x, r->y, 24.0f * r->hard, k * 0.72f);
            g_mode(G_MAX);
            g_line(r->x - 10.0f * k, r->y, r->x + 10.0f * k, r->y, 1.2f, k);
            g_line(r->x, r->y - 10.0f * k, r->x, r->y + 10.0f * k, 1.2f, k);
            if (drop_a > 0.05f)
                g_beam(r->x, r->y + 38.0f * (1.0f - k), r->x, r->y, 1.0f, 3.0f, 0.0f, k * drop_a * 0.85f, 0.2f);
        }
        sp_u = r->age * 2.4f;
        if (sp_u < 1.0f) {
            nd = 4 + (int)(r->hard * 8.0f);
            for (j = 0; j < nd; j++) {
                f32 an = ((f32)j + hsh((uint32_t)(i * 17 + j) + 700u) * 0.7f) / (f32)nd;
                f32 far = (8.0f + 34.0f * r->hard) * ease_out(sp_u);
                g_disc(r->x + cos_turns(an) * (4.0f + far), r->y + sin_turns(an) * (4.0f + far),
                       (1.0f + 1.2f * r->hard) * (1.0f - sp_u * 0.6f), (1.0f - sp_u) * (0.45f + 0.45f * r->hard));
            }
        }
    }

    /* SINK: rising abyssal bioluminescent bubbles */
    if (sink > 0.03f) {
        int nb = (int)(sink * 14.0f + 0.5f);
        for (i = 0; i < nb; i++) {
            f32 sp = 0.22f + 0.22f * hsh((uint32_t)i + 500u);
            f32 u = fractf(hsh((uint32_t)i + 510u) + t * sp);
            uint32_t lap = (uint32_t)(int)(hsh((uint32_t)i + 510u) + t * sp) * 97u + (uint32_t)i;
            f32 bx = 18.0f + 204.0f * hsh(lap + 520u) + 2.5f * sin_turns(t * 0.7f + (f32)i);
            f32 by = 18.0f + 204.0f * hsh(lap + 540u);
            g_ring(bx, by, 0.9f + 4.0f * u, 1.0f, sat(sink * 2.6f) * 0.72f * (u < 0.85f ? 1.0f : (1.0f - u) * 6.6f));
        }
    }

    frenzy_bg(t, frenzy_env);

    /* Render shadow/companion cyber-koi back-to-front, then apex predator on top */
    for (i = NFISH - 1; i >= 0; i--) {
        f32 sc = i == 0 ? k_scale : (i == 1 ? 0.64f * k_scale : 0.56f * k_scale);
        f32 base_comp = algo == 2 ? 0.56f : 0.34f;
        f32 fdim = i == 0 ? dim : (base_comp + 0.16f * beat_p + 0.45f * vortex_u) * dim;
        f32 wamp = i == 0 ? (6.8f + 5.8f * ripple + 4.5f * hit_flare + 3.5f * vortex_u) : (5.0f + 3.5f * ripple + 4.0f * vortex_u);
        f32 ffl = maxf(fish[i].flare, mallet * (i == 0 ? 0.65f : 0.25f));
        sc = lerpf(sc, maxf(sc, 0.58f), vortex_u);
        draw_cyber_koi(&fish[i], sc * (1.0f - 0.14f * sink), wamp, ffl, linger + 0.8f * vortex_u, sat(fdim));
    }

    /* RAIN algo: continuous cyber-rain streaks & surface sonar drop rings */
    rain_a = algo == 7 ? mt : (vis->algo_prev == 7 ? 1.0f - mt : 0.0f);
    if (rain_a > 0.02f) {
        drop_acc += dt * (4.0f + 32.0f * lev_s);
        while (drop_acc >= 1.0f) {
            drop_acc -= 1.0f;
            rain_drop[drop_i].x = 8.0f + 224.0f * rng_f(vis->rng);
            rain_drop[drop_i].y = 8.0f + 224.0f * rng_f(vis->rng);
            rain_drop[drop_i].age = 0.0f;
            drop_i = (drop_i + 1) % NDROP;
        }
        for (i = 0; i < NDROP; i++) {
            if (rain_drop[i].age < 1.0f) {
                g_ring(rain_drop[i].x, rain_drop[i].y, 1.5f + 13.0f * ease_out(rain_drop[i].age), 1.0f,
                       rain_a * 0.72f * (1.0f - rain_drop[i].age));
                if (rain_drop[i].age < 0.25f)
                    g_disc(rain_drop[i].x, rain_drop[i].y, 1.4f, rain_a * (1.0f - rain_drop[i].age * 4.0f));
                rain_drop[i].age += dt * 1.5f;
            }
        }
    }

    frenzy_fg(t, vortex_u);
    g_mode(G_MAX);
}

const InstDef inst_koi = {
    "KOI",
    {104, 238, 150},
    {"MALLET", "RIPPLE", "LINGER", "SINK"},
    {"STEEL PAN", "LOG DRUM", "KALIMBA", "MARIMBA", "RAVE DONK", "GAMELAN", "CYBER KOTO", "MICRO PING", "LPG PLUCK"},
    {{50, 30, 50, 8}, 0, {0, 60, 100, 78}, {0, 55, 0, 0}, {22, 5, 46, 55}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    koi_block, koi_note, koi_render, koi_post, koi_draw,
};
