/* h1 - FilM: four-operator FM. ALGO picks one of eight sounds, each four operators wired one of eight ways
 * (operator 4 feeds itself); the knobs bend the sound picked. In TILT's slot (TILT is gone, owner 2026-12-16).
 *
 *   K1 RATIO   which overtones the modulators add: their ratios x 1/4 .. 4 in 8 steps (middle: as designed)
 *   K2 DEPTH   how hard they modulate (middle: as designed; full: twice)
 *   K3 FEEDBK  operator 4's feedback, towards grit and noise (middle: as designed)
 *   K4 DECAY   every operator's decay and the sound's release, 1/4x .. 4x. Taken when the note starts, so a
 *              sequencer step's DECAY stays with its note.
 *
 * The maths (docs/rebuild/FILM_PLAN.md section 2): phases in Q8.24 turns (the word wraps on whole turns), the
 * engine's sine table, operator envelopes and every coefficient once a control block and ramped across it. The
 * picture is a plain one for now (two reels and the wave as the tape); its design is a later round.
 * From prototypes/eel/eel.c (the sounds as the owner liked them); what changed and why: FILM_PLAN.md section 1.
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
typedef struct FOp { f32 ratio, level, a, d, s; } FOp;   /* level: a carrier's volume, a modulator's turns */
typedef struct FSound { uint8_t wire; f32 fb, rel, gain, detune; FOp op[4]; } FSound;

/* the wirings: FMOD[w][i] = the operators that modulate operator i (bit m = operator m + 1), FCAR[w] = those heard
 *   0 4>3>2>1   1 (4+3)>2>1   2 4>1 + 3>2>1   3 4>3>1 + 2>1   4 4>3 | 2>1   5 4>(1,2,3)   6 4>3 | 2 | 1   7 all heard */
static const uint8_t FMOD[8][4] = {
    {2, 4, 8, 0}, {2, 12, 0, 0}, {10, 4, 0, 0}, {6, 0, 8, 0}, {2, 0, 8, 0}, {8, 8, 8, 0}, {0, 0, 8, 0}, {0, 0, 0, 0} };
static const uint8_t FCAR[8] = {1, 1, 1, 1, 5, 7, 7, 15};

static const FSound FS[8] = {
    /* wire  fb     rel    gain   detune   op1 (ratio level a d s)          op2                              op3                               op4 */
    {4, 0.06f, 0.25f, 0.92f, .0015f, {{1, 1, .002f, 2.6f, 0}, {1, .22f, .002f, 1.1f, .12f}, {1, .45f, .002f, 1.8f, 0}, {14, .16f, .001f, .12f, 0}}},     /* EPIANO */
    {4, 0.00f, 1.40f, 1.08f, .0007f, {{1, 1, .002f, 3.5f, 0}, {3.5f, .30f, .001f, 2.2f, 0}, {2, .45f, .002f, 2.0f, 0}, {7.07f, .22f, .001f, .9f, 0}}},  /* BELL */
    {0, 0.18f, 0.08f, 0.63f, 0,      {{1, 1, .002f, 1.8f, .6f}, {1, .42f, .001f, .30f, .12f}, {2, .28f, .001f, .16f, 0}, {1, .15f, .001f, .09f, 0}}},  /* BASS */
    {4, 0.10f, 0.90f, 1.10f, .0070f, {{1, 1, .45f, 2, .85f}, {1, .45f, .9f, 3, .55f}, {1, .35f, .60f, 2, .85f}, {3.01f, .10f, 1.3f, 3, .4f}}},         /* PAD */
    {2, 0.28f, 0.15f, 0.74f, .0025f, {{1, 1, .006f, 1.5f, .8f}, {2, .24f, .01f, .9f, .55f}, {3, .10f, .02f, .7f, .45f}, {1, .16f, .01f, 1, .7f}}},     /* LEAD */
    {3, 0.22f, 0.14f, 1.06f, .0030f, {{1, 1, .045f, 1.4f, .8f}, {1, .24f, .090f, .7f, .60f}, {1, .18f, .060f, .9f, .55f}, {3, .09f, .110f, .5f, .3f}}},/* BRASS */
    {1, 0.05f, 0.20f, 0.86f, .0010f, {{1, 1, .001f, .9f, 0}, {1, .45f, .001f, .22f, 0}, {3, .20f, .001f, .11f, 0}, {5, .15f, .001f, .06f, 0}}},       /* PLUCK */
    {0, 0.55f, 0.05f, 1.24f, 0,      {{1, 1, .001f, .28f, 0}, {.73f, .55f, .001f, .07f, 0}, {2.31f, .45f, .001f, .04f, 0}, {5.17f, .5f, .001f, .025f, 0}}}, /* DRUM */
};
#define F_DRUM 7
static const f32 RSTEP[8] = {0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};

/* sin(2 pi p) for p in Q8.24 turns: bits 23..13 pick the entry, 12..0 the way to the next */
static inline f32 qsin(uint32_t p)
{
    uint32_t i = (p >> 13) & (SIN_N - 1);
    f32 fr = (f32)(p & 8191u) * (1.0f / 8192.0f);
    return sin_tab[i] + (sin_tab[i + 1] - sin_tab[i]) * fr;
}

static f32 op_env(const FOp *o, f32 t, f32 dec)
{
    if (t < o->a)
        return t / o->a;
    return o->s + (1.0f - o->s) * exp2fx(-6.64f * (t - o->a) / (o->d * dec));   /* (-40 dB at the decay time) */
}

static f32 decay_of(const Blk *b) { return exp2fx(b->k[3] * 4.0f - 2.0f); }    /* 4^(2 K4 - 1) */

/* Voice: q[0..3] the operators' phases; for a detuned sound the second, sharper stack's in u[0..2] and r[0].frac
 * (FilM plays no recording); s[0..3] the operators' envelopes (with their high fade) as the last block ended,
 * s[4] and s[8] the two stacks' feedback, s[5] the release gain, s[6] DECAY as the note started, s[7] seconds
 * since the key was let go */
static void film_block(const Blk *b) { (void)b; }     /* (everything is the voice's own: see film_render) */

static void film_note(Voice *v, const Blk *b)
{
    int i;
    if (v->env < 0.001f) {                       /* (a voice still sounding keeps its phases: no jump) */
        for (i = 0; i < 4; i++)
            v->q[i] = 0;
        v->u[0] = v->u[1] = v->u[2] = v->r[0].frac = 0;
        v->s[4] = v->s[8] = 0.0f;
    }
    for (i = 0; i < 4; i++)
        v->s[i] = 0.0f;
    v->s[5] = 1.0f;
    v->s[6] = decay_of(b);
    v->s[7] = 0.0f;
}

/* one sample of one stack of four operators: Q the phases, Z its feedback memory; the rest is the block's */
#define FSTACK(Q0, Q1, Q2, Q3, Z, S) do { \
        f32 y3_ = qsin((Q3) + (uint32_t)(int32_t)((Z) * fb)) * e3, y2_, y1_; \
        (Z) = 0.5f * ((Z) + y3_); \
        y2_ = qsin((Q2) + (uint32_t)(int32_t)(y3_ * c23)) * e2; \
        y1_ = qsin((Q1) + (uint32_t)(int32_t)(y2_ * c12 + y3_ * c13)) * e1; \
        (S) += qsin((Q0) + (uint32_t)(int32_t)(y1_ * c01 + y2_ * c02 + y3_ * c03)) * e0 * o0 + y1_ * o1 + y2_ * o2 + y3_ * o3; \
    } while (0)

static void film_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const FSound *p = &FS[b->algo & 7];
    const uint8_t *mod = FMOD[p->wire];
    uint8_t car = FCAR[p->wire];
    f32 dec = v->s[6], t1 = v->age + (f32)n * b->isr, f, bright, depth, fb, mr, g, nc, lo, hi;
    f32 e[4], de[4], c[4][4], o[4], fq[4], ms[4], rg, rg1, drg, z = v->s[4], zb = v->s[8], sc = (f32)(1 << 24) * b->isr;
    uint32_t inc[4], incb[4], q0 = v->q[0], q1 = v->q[1], q2 = v->q[2], q3 = v->q[3];
    uint32_t b0 = v->u[0], b1 = v->u[1], b2 = v->u[2], b3 = v->r[0].frac;
    int i, m, k, quiet = 1, det = p->detune > 0.0f;

    f = mtof(v->pitch + b->bend);
    if (b->algo == F_DRUM)                       /* the drum's pitch drop, at the middle of the block */
        f *= 1.0f + 2.5f * exp2fx(-(v->age + 0.5f * (f32)n * b->isr) * (1.4427f / 0.03f));
    bright = f > 500.0f ? 500.0f / f : 1.0f;     /* less modulation high up: less aliasing */
    mr = RSTEP[iclamp((int)(b->k[0] * 7.999f), 0, 7)];
    depth = (b->k[1] < 0.5f ? 4.0f * b->k[1] * b->k[1] : 2.0f * b->k[1]) * VEL_FM(v) * bright;
    fb = clampf(p->fb + (b->k[2] - 0.5f) * 0.6f, 0.0f, 0.7f) * bright;
    lo = det ? 1.0f - p->detune : 1.0f;          /* a detuned sound: two stacks, one a little flat, one a little sharp */
    hi = 1.0f + p->detune;

    for (i = 0; i < 4; i++) {
        f32 fi = f * p->op[i].ratio * ((car >> i & 1) ? 1.0f : mr), fade;
        fi = minf(fi, 20000.0f);
        fq[i] = fi;
        inc[i] = (uint32_t)(fi * lo * sc);
        incb[i] = (uint32_t)(minf(fi * hi, 20000.0f) * sc);
        fade = fi > 16000.0f ? (20000.0f - fi) * (1.0f / 4000.0f) : 1.0f;
        e[i] = v->s[i];
        de[i] = (op_env(&p->op[i], t1, dec) * fade - e[i]) / (f32)n;
        ms[i] = p->op[i].level * depth;          /* a modulator's index, in turns */
    }
    /* Carson's rule: a carrier at fc under a modulator at fm reaches fc + (2 pi index + 1) fm; keep that under 18 kHz */
    for (i = 0; i < 4; i++)
        for (m = i + 1; m < 4; m++)
            if (mod[i] >> m & 1) {
                f32 cap = ((18000.0f - fq[i]) / fq[m] - 1.0f) * (1.0f / 6.2831853f);
                ms[m] = minf(ms[m], maxf(cap, 0.0f));
            }
    for (i = 0; i < 4; i++)
        for (m = 0; m < 4; m++)
            c[i][m] = (m > i && (mod[i] >> m & 1)) ? ms[m] * 16777216.0f : 0.0f;
    fb *= 16777216.0f;

    nc = 0.0f;
    for (i = 0; i < 4; i++)
        nc += (f32)(car >> i & 1);
    g = p->gain / (nc > 1.0f ? sqrtfx(nc) * 1.2f : 1.0f) / (det ? 2.0f : 1.0f);
    for (i = 0; i < 4; i++)
        o[i] = (car >> i & 1) ? p->op[i].level * g : 0.0f;

    /* the sound's own release, once the key is let go */
    rg = v->s[5];
    if (!v->gate) {
        v->s[7] += (f32)n * b->isr;
        rg1 = exp2fx(-6.64f * v->s[7] / maxf(p->rel * dec, 0.015f));
    } else
        rg1 = 1.0f;
    drg = (rg1 - rg) / (f32)n;

    for (i = 0; i < 4; i++)                      /* is anything heard? */
        if ((car >> i & 1) && (e[i] > 0.0001f || e[i] + de[i] * (f32)n > 0.0001f))
            quiet = 0;
    if (quiet || (rg < 0.0001f && rg1 < 0.0001f)) {
        for (k = 0; k < n; k++)
            out[k] = 0.0f;
        for (i = 0; i < 4; i++) {                /* (the phases move on all the same: no jump when it sounds again) */
            inc[i] *= (uint32_t)n;
            incb[i] *= (uint32_t)n;
        }
        q0 += inc[0]; q1 += inc[1]; q2 += inc[2]; q3 += inc[3];
        b0 += incb[0]; b1 += incb[1]; b2 += incb[2]; b3 += incb[3];
        if (v->stage == 4 && rg1 < 0.0001f)      /* let go and died away: the voice is free */
            v->env = 0.0f;
    } else {
        f32 e0 = e[0], e1 = e[1], e2 = e[2], e3 = e[3], d0 = de[0], d1 = de[1], d2 = de[2], d3 = de[3];
        f32 c01 = c[0][1], c02 = c[0][2], c03 = c[0][3], c12 = c[1][2], c13 = c[1][3], c23 = c[2][3];
        f32 o0 = o[0], o1 = o[1], o2 = o[2], o3 = o[3];
        uint32_t i0 = inc[0], i1 = inc[1], i2 = inc[2], i3 = inc[3];
        if (det) {
            uint32_t j0 = incb[0], j1 = incb[1], j2 = incb[2], j3 = incb[3];
            for (k = 0; k < n; k++) {
                f32 s = 0.0f;
                FSTACK(q0, q1, q2, q3, z, s);
                FSTACK(b0, b1, b2, b3, zb, s);
                out[k] = s * rg;
                rg += drg;
                q0 += i0; q1 += i1; q2 += i2; q3 += i3;
                b0 += j0; b1 += j1; b2 += j2; b3 += j3;
                e0 += d0; e1 += d1; e2 += d2; e3 += d3;
            }
        } else
            for (k = 0; k < n; k++) {
                f32 s = 0.0f;
                FSTACK(q0, q1, q2, q3, z, s);
                out[k] = s * rg;
                rg += drg;
                q0 += i0; q1 += i1; q2 += i2; q3 += i3;
                e0 += d0; e1 += d1; e2 += d2; e3 += d3;
            }
    }
    for (i = 0; i < 4; i++)
        v->s[i] = e[i] + de[i] * (f32)n;
    v->q[0] = q0; v->q[1] = q1; v->q[2] = q2; v->q[3] = q3;
    v->u[0] = b0; v->u[1] = b1; v->u[2] = b2; v->r[0].frac = b3;
    v->s[4] = z;
    v->s[8] = zb;
    v->s[5] = rg1;
}

/* ---- picture: plain for now (two reels, the sound's wave as the tape between them) ------- */
static f32 spin[2];

static SMALL void reel(f32 cx, f32 cy, f32 r, f32 a, f32 ink)
{
    int i;
    g_ring(cx, cy, r, 2.0f, ink);
    g_ring(cx, cy, 6.0f, 1.5f, ink);
    for (i = 0; i < 3; i++) {
        f32 t = a + (f32)i * (1.0f / 3.0f);
        g_ring(cx + 0.55f * r * cos_turns(t), cy + 0.55f * r * sin_turns(t), 0.2f * r, 1.2f, ink * 0.8f);
    }
}

static SMALL void film_draw(const Vis *vis)
{
    f32 lvl = 0.0f, xy[2 * 51], gain = 40.0f;
    int i;
    for (i = 0; i < NVOICE; i++)
        if (vis->v[i].on && vis->v[i].env > lvl)
            lvl = vis->v[i].env;
    if (vis->fresh)
        spin[0] = spin[1] = 0.0f;
    spin[0] += vis->dt * (0.15f + 0.6f * lvl);
    spin[1] += vis->dt * (0.12f + 0.5f * lvl);
    spin[0] -= (f32)ifloor(spin[0]);
    spin[1] -= (f32)ifloor(spin[1]);
    reel(66.0f, 96.0f, 40.0f, spin[0], 0.9f);
    reel(174.0f, 96.0f, 40.0f, spin[1], 0.9f);
    for (i = 0; i < 51; i++) {                   /* the tape: the newest stretch of what is heard */
        int idx = (vis->scope_pos + SCOPE_N - 102 + 2 * i) & (SCOPE_N - 1);
        xy[2 * i] = 66.0f + (f32)i * (108.0f / 50.0f);
        xy[2 * i + 1] = 158.0f + clampf(vis->scope[idx] * gain, -14.0f, 14.0f);
    }
    g_line(26.0f, 96.0f, 66.0f, 158.0f, 1.2f, 0.5f);
    g_line(214.0f, 96.0f, 174.0f, 158.0f, 1.2f, 0.5f);
    g_poly(xy, 51, 0, 1.6f, 1.0f);
    g_text(120.0f, 22.0f, inst_film.algo[vis->algo & 7], 11.0f, 1.4f, 0.9f, 1);
}

const InstDef inst_film = {
    "FILM",
    {255, 176, 48},
    {"RATIO", "DEPTH", "FEEDBK", "DECAY"},
    {"EPIANO", "BELL", "BASS", "PAD", "LEAD", "BRASS", "PLUCK", "DRUM"},
    {{50, 50, 50, 50}, 0, {0, 50, 100, 70}, {0, 55, 0, 0}, {18, 3, 20, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.35f,
    film_block, film_note, film_render, 0, film_draw,
};
