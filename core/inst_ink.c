/* h1 - INK: the lead. One voice a note, each of them sliding to its pitch and shaking once it is
 * there, like a bowed string or a whistle. The picture is a scroll going by under a brush: every
 * note is a stroke, as high as its pitch, as wide as it is loud, so a slide is a curve, vibrato is
 * a wave, and a tune is a line of handwriting that runs off to the left.
 *
 *   K1 SLIDE   how long a note takes to arrive        the stroke sweeps in from the last one
 *   K2 SHAKE   vibrato                                the stroke waves
 *   K3 PRESS   harder: brighter and thicker           a fatter stroke, blots where it lands, runs
 *   K4 DRY     breath and scratch                     the brush runs dry: streaks, gaps
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 kslide, shake, press, dry;
} I;
static f32 ink_last = 60.0f;
static volatile f32 ink_pitch[NVOICE];

static SMALL void ink_block(const Blk *b)
{
    I.algo = iclamp(b->algo, 0, NALGO - 1);
    I.kslide = onepole_k(0.004f + 0.45f * b->k[0] * b->k[0] * (b->algo == 5 ? 2.5f : 1.0f), b->sr / (f32)CTRL);
    I.shake = b->k[1];
    I.press = b->k[2];
    I.dry = b->k[3];
}

static SMALL void ink_note(Voice *v, const Blk *b)
{
    (void)b;
    if (!v->u[0]) v->u[0] = 0x1B2C3D4Fu + v->idx * 6151u;
    if (v->env < 0.001f) {
        v->s[0] = ink_last;                      /* a new stroke starts where the last note was */
        v->s[1] = v->s[2] = v->s[6] = v->s[7] = 0.0f;
        v->ph[1] = 0.0f;
    }
    v->s[5] = 0.0f;
    ink_last = v->target;
}

static void ink_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf f, f2;
    int algo = I.algo, i;
    f32 dt = (f32)n * b->isr, pitch, vib, d, cut, q = 1.2f, drive = 1.0f + 3.0f * I.press * I.press, breath = I.dry * I.dry * 0.5f, thin = I.dry * 0.75f;
    f32 pa = v->ph[0], pb = v->ph[2], hp = v->s[8], x1 = v->s[9], outg = (algo == 6 ? 2.4f : (algo == 1 ? 1.30f : (algo == 5 ? 1.05f : 0.8f)));
    f32 ds = 0.0f;

    v->s[0] += (v->pitch - v->s[0]) * I.kslide;
    v->ph[1] = fractf(v->ph[1] + (5.2f + 1.5f * I.shake + (algo == 3 ? 0.8f : 0.0f)) * dt);
    vib = (I.shake * I.shake * 0.9f + (algo == 3 ? 0.12f : 0.0f)) * sat((v->age - 0.12f) * 4.0f) * tsin(v->ph[1]);
    pitch = v->s[0] + vib + b->bend;
    if (algo == 7) {                             /* GLITCH: the pitch only moves in jumps */
        v->s[5] -= dt;
        if (v->s[5] <= 0.0f) {
            v->s[5] = 0.055f;
            v->s[4] = (f32)ifloor(pitch + 0.5f + (rng_f(&v->u[0]) < 0.12f ? 12.0f : 0.0f));
        }
        pitch = v->s[4];
    }
    ink_pitch[v->idx] = pitch - b->bend;
    if (algo == 4) pitch += 12.0f;
    d = minf(mtof(pitch) * b->isr, 0.45f);
    ds = minf(d * (1.3f + 4.8f * I.press + 2.4f * exp2fx(-v->age * 6.0f)), 0.45f);
    cut = 500.0f * exp2fx(I.press * 4.6f + (pitch - 60.0f) * (1.0f / 16.0f) + 1.2f * exp2fx(-v->age * 7.0f));
    if (algo == 1) {
        cut = 320.0f * exp2fx(I.press * 1.45f + 0.45f * exp2fx(-v->age * 8.0f));
        q = 3.8f;
    } else if (algo == 5) {
        cut = 420.0f * exp2fx(I.press * 3.8f + (pitch - 60.0f) * (1.0f / 16.0f));
        q = 1.4f + 0.8f * I.press;
    }
    if (I.dry > 0.5f) q += (I.dry - 0.5f) * (algo == 1 ? 4.5f : 7.5f); /* expose filter resonance Q above 50% DRY */
    if (algo == 8) { q = 4.2f + 4.2f * I.press; drive *= 2.4f; }
    if (algo == 6) drive *= 6.0f;
    if (algo == 6) thin *= 0.3f;
    svf_set(&f, cut, q, b->isr);
    svf_set(&f2, algo == 8 ? 110.0f * exp2fx(I.dry * 4.5f)
                           : (algo == 1 ? 720.0f * exp2fx(I.press * 1.85f + 0.6f * exp2fx(-v->age * 6.0f))
                                        : (algo == 5 ? (pitch < 55.0f ? 280.0f : 480.0f) : 1250.0f)),
            algo == 8 ? (3.5f + 4.0f * I.dry) : (algo == 1 ? (4.2f + 3.2f * I.dry) : (algo == 5 ? 2.2f : 4.0f)), b->isr);

    for (i = 0; i < n; i++) {
        f32 x, lo, bp, nz = noise_s(&v->u[0]), rosin = 0.0f;
        if (algo == 2 || algo == 4 || algo == 5) { /* breath / rosin is not raw hiss */
            v->s[3] += (algo == 5 ? 0.32f : 0.28f) * (nz - v->s[3]);
            rosin = nz - v->s[3];
            nz = v->s[3] * 2.2f;
        }
        switch (algo) {
        default: x = saw_bl(pa, d); break;                                           /* BRUSH */
        case 1: x = saw_bl(pa, d) * 0.75f + pulse_bl(pa, d, 0.22f) * 0.40f; break;   /* TALK: harmonic carrier for dual-formant talkbox */
        case 2: x = tsin(pa) + 0.2f * tsin(pa * 2.0f) + 0.25f * nz; break;           /* FLUTE */
        case 3: x = saw_bl(pb, ds) * 0.85f + saw_bl(pa, d) * 0.25f; break;           /* SYNC: hard-sync mono lead */
        case 4: x = tsin(pa) + 0.06f * nz; break;                                    /* WHISTLE */
        case 5: x = saw_bl(pa, d) * 0.72f + tsin(pa) * 0.28f + (0.04f + 0.14f * I.press) * rosin; break; /* BOWED: cello/violin + rosin */
        case 6: x = saw_bl(pa, d); break;                                            /* FUZZ */
        case 7: x = pulse_bl(pa, d, 0.5f) * 0.8f; break;                             /* GLITCH (bandlimited!) */
        case 8: x = saw_bl(pa, d) * 0.7f + pulse_bl(pa, d, 0.28f) * 0.5f; break;     /* SCREAM (MS-20 dual HPF+LPF) */
        }
        (void)x1;
        x = softclip((x + breath * nz * 1.5f) * drive) * (1.0f / (0.6f + 0.4f * drive));
        if (algo == 2 || algo == 4)
            lo = x;
        else
            SVF_TICK(f, &v->s[1], x, lo, bp);
        if (algo == 1) {                         /* TALK: resonant formant f2 swept by PRESS */
            f32 l2, b2;
            SVF_TICK(f2, &v->s[6], x, l2, b2);
            (void)l2;
            lo = softclip((lo * 0.50f + bp * 0.85f + b2 * 1.25f) * 1.15f);
        } else if (algo == 5) {                  /* BOWED: wooden cello/violin body resonance */
            f32 l2, b2;
            SVF_TICK(f2, &v->s[6], lo, l2, b2);
            (void)l2;
            lo = lo * 0.82f + b2 * 0.32f;
        } else if (algo == 8) {                  /* SCREAM: resonant MS-20 HPF after LPF */
            f32 l2, b2;
            SVF_TICK(f2, &v->s[6], lo, l2, b2);
            lo = softclip((lo - l2 - b2 * f2.k + b2 * 0.45f) * 1.6f) * 0.8f;
        }
        hp += (lo - hp) * 0.02f;                 /* DRY: the body goes out of it */
        out[i] = (lo - hp * thin) * outg;
        int synced = 0;
        pa += d;
        if (pa >= 1.0f) {
            pa -= 1.0f;
            if (algo == 3) { pb = pa * (ds / maxf(d, 1e-6f)); synced = 1; }
        }
        if (!synced) pb += ds;
        if (pb >= 1.0f) pb -= (f32)(int)pb;
    }
    v->ph[0] = pa;
    v->ph[2] = pb;
    v->s[8] = hp;
    v->s[9] = x1;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define INK_COLS 216
#define INK_PEN_X 215.0f

static f32 curA = 74.0f, vA = 0.0f, curB = 166.0f, vB = 0.0f;
static f32 scroll_acc = 0.0f, impA_amp = 0.0f, impB_amp = 0.0f, qrs_t = 1.0f;
static f32 beat_prev = 0.0f, lev_s = 0.0f;
static uint32_t col_n = 0, seen_notes = 0;
static int head_col = 0;
static uint32_t ink_egg_seen;
static f32 ink_egg_t, ink_egg_cd, ink_egg_clk, ink_ht[6], ink_hp[6];
static int ink_hi, ink_hn;

static f32 hs(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static APART void ink_draw_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 w, f32 a, f32 jag_amp, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 l2 = dx * dx + dy * dy;
    f32 il, px, py, pts[2 * 11];
    int i;
    if (l2 < 1.0f || a < 0.01f)
        return;
    il = rsqrtf(l2);
    px = -dy * il;
    py = dx * il;
    for (i = 0; i < 11; i++) {
        f32 u = (f32)i / 10.0f;
        f32 env = 1.0f - absf(u * 2.0f - 1.0f);
        f32 jag = (i == 0 || i == 10) ? 0.0f : (hs(seed + (uint32_t)i * 37u) - 0.5f) * 2.0f * jag_amp * env;
        pts[2 * i] = lerpf(x0, x1, u) + px * jag;
        pts[2 * i + 1] = lerpf(y0, y1, u) + py * jag;
    }
    g_mode(G_ADD);
    for (i = 0; i < 10; i++)
        g_beam(pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], w * 3.4f, w * 3.4f, a * 0.34f, a * 0.34f, 1.0f);
    g_mode(G_MAX);
    g_poly(pts, 11, 0, w, sat(a));
}

static inline void ink_put(int ring_i, f32 yA, f32 yB, f32 wA, f32 wB, f32 blipA, f32 blipB)
{
    int s = ring_i >> 1, h = (ring_i & 1) * 2;
    pic_mem.ink[s].y[h + 0] = (int16_t)clampf(yA * 64.0f, -32000.0f, 32000.0f);
    pic_mem.ink[s].y[h + 1] = (int16_t)clampf(yB * 64.0f, -32000.0f, 32000.0f);
    pic_mem.ink[s].w[h + 0] = (uint8_t)clampf(wA * 16.0f, 8.0f, 255.0f);
    pic_mem.ink[s].w[h + 1] = (uint8_t)clampf(wB * 16.0f, 8.0f, 255.0f);
    pic_mem.ink[s].id[h + 0] = (uint8_t)clampf(blipA * 255.0f, 0.0f, 255.0f);
    pic_mem.ink[s].id[h + 1] = (uint8_t)clampf(blipB * 255.0f, 0.0f, 255.0f);
}

static inline void ink_get(int ring_i, f32 *yA, f32 *yB, f32 *wA, f32 *wB, f32 *bA, f32 *bB)
{
    int s = ring_i >> 1, h = (ring_i & 1) * 2;
    *yA = (f32)pic_mem.ink[s].y[h + 0] * (1.0f / 64.0f);
    *yB = (f32)pic_mem.ink[s].y[h + 1] * (1.0f / 64.0f);
    *wA = (f32)pic_mem.ink[s].w[h + 0] * (1.0f / 16.0f);
    *wB = (f32)pic_mem.ink[s].w[h + 1] * (1.0f / 16.0f);
    *bA = (f32)pic_mem.ink[s].id[h + 0] * (1.0f / 255.0f);
    *bB = (f32)pic_mem.ink[s].id[h + 1] * (1.0f / 255.0f);
}

static APART void ink_step_col(const Vis *vis, f32 slide, f32 shake, f32 press, f32 beat_p,
                               f32 lead_p, f32 active_env, f32 hitA, f32 hitB, f32 sub_dt,
                               f32 egg_f, f32 egg_fstep)
{
    f32 sc = vis->scope ? vis->scope[(vis->scope_pos + (int)(col_n * 7u)) & (SCOPE_N - 1)] : 0.0f;
    f32 targetA = 74.0f - (lead_p - 60.0f) * 2.1f * sat(active_env * 2.5f) + 6.5f * sin_turns(vis->t * 0.42f + (f32)col_n * 0.008f);
    f32 targetB = 166.0f - 4.5f * sin_turns(vis->t * 0.65f + (f32)col_n * 0.011f);
    f32 shake_amp = 1.8f + 18.0f * shake + 14.0f * lev_s;
    f32 jA, jB, omega, wA, wB;

    /* Hidden Easter Egg: Flatline & Defib Spike */
    if (egg_f >= 11.0f && egg_f < 30.0f) {
        if (egg_f < 26.0f) {
            curA += (74.0f - curA) * 0.75f;
            curB += (166.0f - curB) * 0.75f;
            if (egg_f >= 12.0f) {
                curA = 74.0f;
                curB = 166.0f;
            }
            vA = vB = 0.0f;
            head_col = (head_col + 1) % INK_COLS;
            col_n++;
            ink_put(head_col, curA, curB, 1.25f, 1.25f, 0.0f, 0.0f);
            return;
        }
        {
            f32 u = (egg_fstep - 26.0f) / 3.2f;
            f32 sw = u < 0.28f ? -1.0f : (u < 0.62f ? 0.92f : (u < 0.85f ? -0.55f : 0.25f));
            curA = clampf(74.0f + sw * 68.0f, 5.0f, 126.0f);
            curB = clampf(166.0f - sw * 68.0f, 114.0f, 235.0f);
            vA = vB = 0.0f;
            head_col = (head_col + 1) % INK_COLS;
            col_n++;
            ink_put(head_col, curA, curB, 3.0f, 3.0f, u < 0.65f ? 1.0f : 0.4f, u < 0.65f ? 1.0f : 0.4f);
            return;
        }
    }

    if (impA_amp > 0.05f || impA_amp < -0.05f) {
        targetA += impA_amp * cos_turns((f32)(col_n & 7u) * 0.25f);
        impA_amp *= 0.84f;
    }
    if (qrs_t < 0.28f) {
        f32 qrs = qrs_t < 0.07f ? 1.0f : (qrs_t < 0.16f ? -0.68f : 0.36f);
        targetB += impB_amp * qrs;
    }
    qrs_t = minf(1.0f, qrs_t + sub_dt * 1.45f);

    targetA += sc * (14.0f + 16.0f * press);
    targetB -= sc * (12.0f + 14.0f * press);

    jA = (hs(col_n * 37u + 11u) - 0.5f) * shake_amp * (0.28f + 0.72f * shake)
       + sin_turns(vis->t * 5.2f + (f32)col_n * 0.09f) * shake_amp * 0.44f;
    jB = (hs(col_n * 53u + 29u) - 0.5f) * shake_amp * (0.24f + 0.68f * shake)
       - sin_turns(vis->t * 4.3f + (f32)col_n * 0.07f) * shake_amp * 0.36f;

    omega = 44.0f - 24.0f * slide;
    spring_z(&curA, &vA, clampf(targetA + jA, 14.0f, 117.0f), omega, 0.34f, sub_dt);
    spring_z(&curB, &vB, clampf(targetB + jB, 123.0f, 226.0f), omega, 0.32f, sub_dt);
    curA = clampf(curA, 14.0f, 117.0f);
    curB = clampf(curB, 123.0f, 226.0f);

    wA = 1.2f + 2.5f * press + 1.5f * hitA + 0.45f * beat_p;
    wB = 1.2f + 2.5f * press + 1.5f * hitB + 0.45f * beat_p;

    head_col = (head_col + 1) % INK_COLS;
    col_n++;
    ink_put(head_col, curA, curB, wA, wB, hitA, hitB);
}

static SMALL void ink_draw(const Vis *vis)
{
    f32 dt = vis->dt, slide = vis->k[0], shake = vis->k[1], press = vis->k[2], dry = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 speed = 64.0f + 0.34f * (f32)st.glo[0];
    f32 lead_p = 60.0f, active_env = 0.0f, hitA = 0.0f, hitB = 0.0f;
    f32 tipA, tipB, egg_f = 0.0f;
    int style = mt < 0.5f ? vis->algo_prev : vis->algo;
    int i, x, steps, grid_off;

    if (vis->fresh) {
        for (i = 0; i < INK_COLS; i++)
            ink_put(i, 74.0f, 166.0f, 1.2f, 1.2f, 0.0f, 0.0f);
        curA = 74.0f; vA = 0.0f;
        curB = 166.0f; vB = 0.0f;
        head_col = 0;
        col_n = 0;
        scroll_acc = 0.0f;
        impA_amp = impB_amp = 0.0f;
        qrs_t = 1.0f;
        beat_prev = vis->beat;
        seen_notes = vis->notes;
        lev_s = 0.0f;
        ink_egg_seen = vis->hand;
        ink_egg_t = ink_egg_cd = ink_egg_clk = 0.0f;
        ink_hi = ink_hn = 0;
    }

    ink_egg_clk += dt;
    if (ink_egg_cd > 0.0f)
        ink_egg_cd = maxf(0.0f, ink_egg_cd - dt);
    if (ink_egg_t > 0.0f) {
        ink_egg_t = maxf(0.0f, ink_egg_t - dt);
        ink_egg_seen = vis->hand;
        ink_hn = 0;
        egg_f = 11.0f + (1.20f - ink_egg_t) * 20.0f;
    } else if (vis->hand != ink_egg_seen) {
        ink_egg_seen = vis->hand;
        if (ink_egg_cd <= 0.0f) {
            ink_ht[ink_hi] = ink_egg_clk;
            ink_hp[ink_hi] = vis->hand_pitch;
            ink_hi = (ink_hi + 1) % 6;
            if (ink_hn < 6)
                ink_hn++;
            if (ink_hn >= 6 && (ink_egg_clk - ink_ht[ink_hi]) <= 1.5f) {
                f32 travel = 0.0f;
                int k;
                for (k = 0; k < 5; k++) {
                    int idx0 = (ink_hi + k) % 6;
                    int idx1 = (ink_hi + k + 1) % 6;
                    travel += absf(ink_hp[idx1] - ink_hp[idx0]);
                }
                if (travel >= 5.0f && EGGS_ON) {
                    ink_egg_t = 1.20f;
                    ink_egg_cd = 4.0f;
                    ink_hn = 0;
                    egg_f = 11.0f;
                }
            }
        } else {
            ink_hn = 0;
        }
    }

    lev_s += (sat(vis->level * 3.0f) - lev_s) * minf(1.0f, dt * 8.0f);

    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].on && vis->v[i].env > active_env) {
            active_env = vis->v[i].env;
            lead_p = ink_pitch[i];
        }
    }

    if (vis->notes != seen_notes) {
        seen_notes = vis->notes;
        impA_amp = ((vis->notes & 1u) ? -1.0f : 1.0f) * (28.0f + 26.0f * press);
        hitA = 0.55f + 0.45f * press;
        hitB = 0.45f + 0.55f * press;
        impB_amp = (vis->notes & 2u ? -1.0f : 1.0f) * (36.0f + 20.0f * press);
        qrs_t = 0.0f;
    }
    if (vis->beat < beat_prev && !(egg_f >= 11.0f && egg_f < 30.0f)) {
        hitB = maxf(hitB, 0.50f + 0.35f * press);
        impB_amp = -32.0f - 18.0f * press;
        qrs_t = 0.0f;
    }
    beat_prev = vis->beat;

    if (egg_f >= 11.0f && egg_f < 26.5f)
        speed *= 1.38f;
    scroll_acc += speed * dt;
    steps = iclamp((int)scroll_acc, 0, 12);
    scroll_acc -= (f32)steps;
    if (steps == 0)
        steps = 1;
    for (i = 0; i < steps; i++) {
        f32 f_step = egg_f + ((f32)i / (f32)steps) * (dt * 20.0f);
        ink_step_col(vis, slide, shake, press, beat_p, lead_p, active_env,
                     i == 0 ? hitA : 0.0f, i == 0 ? hitB : 0.0f, dt / (f32)steps,
                     egg_f, f_step);
    }

    /* Scrolling vertical grid lines & top/bottom calibration ticks */
    grid_off = (int)(col_n % 24u);
    for (x = 216 - grid_off; x >= 0; x -= 24) {
        g_line((f32)x, 10.0f, (f32)x, 229.0f, 1.0f, 0.11f + 0.05f * beat_p);
        g_line((f32)x, 0.0f, (f32)x, 7.0f, 1.4f, 0.45f);
        g_line((f32)x, 232.0f, (f32)x, 239.0f, 1.4f, 0.45f);
    }

    g_line(0.0f, 74.0f, 216.0f, 74.0f, 1.0f, 0.22f + 0.10f * beat_p);
    g_line(0.0f, 166.0f, 216.0f, 166.0f, 1.0f, 0.22f + 0.10f * beat_p);
    g_line(0.0f, 120.0f, 239.0f, 120.0f, 1.0f, 0.16f);

    /* Ghostly heartbeat echoes shifted left & vertically offset */
    for (x = 14; x < INK_COLS; x++) {
        int r0 = (head_col + x - 13 + INK_COLS) % INK_COLS;
        int r1 = (head_col + x - 12 + INK_COLS) % INK_COLS;
        f32 yA0, yB0, w0a, w0b, b0a, b0b;
        f32 yA1, yB1, w1a, w1b, b1a, b1b;
        f32 fade = (f32)(x - 14) / (f32)(INK_COLS - 14);
        ink_get(r0, &yA0, &yB0, &w0a, &w0b, &b0a, &b0b);
        ink_get(r1, &yA1, &yB1, &w1a, &w1b, &b1a, &b1b);
        g_line((f32)(x - 1), yA0 + 8.0f, (f32)x, yA1 + 8.0f, 1.0f, 0.24f * fade * (0.4f + 0.6f * shake));
        g_line((f32)(x - 1), yB0 - 8.0f, (f32)x, yB1 - 8.0f, 1.0f, 0.24f * fade * (0.4f + 0.6f * shake));
    }

    /* Main twin dark-rave polygraph traces across 1..215 styled by algo & DRY/PRESS */
    {
        f32 prev_yA, prev_yB, dummy_wA, dummy_wB, dummy_bA, dummy_bB;
        int r_start = (head_col + 1) % INK_COLS;
        ink_get(r_start, &prev_yA, &prev_yB, &dummy_wA, &dummy_wB, &dummy_bA, &dummy_bB);
        for (x = 1; x < INK_COLS; x++) {
            int r_cur = (head_col + 1 + x) % INK_COLS;
            f32 yA, yB, wA, wB, bA, bB;
            f32 edge_fade = sat((f32)x / 22.0f);
            uint32_t col_id = col_n - (uint32_t)(INK_COLS - 1 - x);
            f32 dry_mask = (dry > 0.05f && hs(col_id * 17u + 3u) < dry * 0.58f) ? 0.16f : 1.0f;
            f32 a = (0.76f + 0.24f * press) * edge_fade * dry_mask;

            if ((x & 31) == 0)
                G_POLL();

            ink_get(r_cur, &yA, &yB, &wA, &wB, &bA, &bB);

            if (press > 0.14f) {
                g_vspan(x, yA - wA * 1.45f, yA + wA * 1.45f, 0.14f * press * edge_fade * dry_mask);
                g_vspan(x, yB - wB * 1.45f, yB + wB * 1.45f, 0.14f * press * edge_fade * dry_mask);
            }

            switch (style) {
            default:                             /* BRUSH: bold solid trace + occasional PRESS drips */
                g_line((f32)(x - 1), prev_yA, (f32)x, yA, wA, a);
                g_line((f32)(x - 1), prev_yB, (f32)x, yB, wB, a);
                if (press > 0.52f && hs(col_id * 7u + 1u) < (press - 0.52f) * 0.10f)
                    g_vspan(x, yA + wA * 0.5f, yA + wA * 0.5f + 8.0f + 22.0f * hs(col_id + 5u), a * 0.65f);
                break;
            case 1:                              /* REED: hollow split-nib double edge */
                g_line((f32)(x - 1), prev_yA - wA * 0.48f, (f32)x, yA - wA * 0.48f, 1.15f, a);
                g_line((f32)(x - 1), prev_yA + wA * 0.48f, (f32)x, yA + wA * 0.48f, 1.15f, a);
                g_line((f32)(x - 1), prev_yB - wB * 0.48f, (f32)x, yB - wB * 0.48f, 1.15f, a);
                g_line((f32)(x - 1), prev_yB + wB * 0.48f, (f32)x, yB + wB * 0.48f, 1.15f, a);
                break;
            case 2:                              /* FLUTE: airy breath spray particles */
                g_line((f32)(x - 1), prev_yA, (f32)x, yA, wA * 0.65f, a * 0.65f);
                g_line((f32)(x - 1), prev_yB, (f32)x, yB, wB * 0.65f, a * 0.65f);
                if ((col_id & 1u) == 0u) {
                    f32 sp = (hs(col_id * 13u + 1u) - 0.5f) * (6.0f + 10.0f * press);
                    g_vspan(x, yA + sp, yA + sp + 1.5f, a * 0.85f);
                    g_vspan(x, yB - sp, yB - sp + 1.5f, a * 0.85f);
                }
                break;
            case 3:                              /* ERHU: twin asymmetric bowed hairlines */
                g_line((f32)(x - 1), prev_yA, (f32)x, yA, wA * 0.72f, a);
                g_line((f32)(x - 1), prev_yA + 3.2f, (f32)x, yA + 3.2f, 1.0f, a * 0.55f);
                g_line((f32)(x - 1), prev_yB, (f32)x, yB, wB * 0.72f, a);
                g_line((f32)(x - 1), prev_yB - 3.2f, (f32)x, yB - 3.2f, 1.0f, a * 0.55f);
                break;
            case 4:                              /* WHISTLE: crisp rhythmic pulse beads */
                if ((col_id % 4u) < 2u) {
                    g_line((f32)(x - 1), prev_yA, (f32)x, yA, wA, a);
                    g_line((f32)(x - 1), prev_yB, (f32)x, yB, wB, a);
                }
                break;
            case 5:                              /* THEREMIN: glowing soft tube core */
                g_vspan(x, yA - wA * 1.9f, yA + wA * 1.9f, 0.24f * a);
                g_vspan(x, yB - wB * 1.9f, yB + wB * 1.9f, 0.24f * a);
                g_line((f32)(x - 1), prev_yA, (f32)x, yA, wA * 0.75f, a);
                g_line((f32)(x - 1), prev_yB, (f32)x, yB, wB * 0.75f, a);
                break;
            case 6: {                            /* FUZZ: jagged hairy spikes bursting outward */
                f32 f1 = hs(col_id * 3u + 1u) * (4.0f + 10.0f * press);
                f32 f2 = hs(col_id * 5u + 9u) * (4.0f + 10.0f * press);
                g_vspan(x, yA - f1, yA + f2, a * 0.55f);
                g_vspan(x, yB - f2, yB + f1, a * 0.55f);
                g_line((f32)(x - 1), prev_yA, (f32)x, yA, wA, a);
                g_line((f32)(x - 1), prev_yB, (f32)x, yB, wB, a);
                break;
            }
            case 7: {                            /* GLITCH: quantized digital step blocks */
                f32 qa = (f32)ifloor(yA * (1.0f / 6.0f)) * 6.0f;
                f32 qb = (f32)ifloor(yB * (1.0f / 6.0f)) * 6.0f;
                if ((col_id & 3u) != 3u) {
                    g_vspan(x, qa, qa + 4.5f, a);
                    g_vspan(x, qb, qb + 4.5f, a);
                }
                break;
            }
            }

            /* Sharp razor pressure blip spikes */
            if (bA > 0.1f) {
                f32 b = bA * edge_fade;
                g_beam((f32)x, yA - 26.0f * b, (f32)x, yA + 26.0f * b, 0.8f, 0.8f, b * 0.15f, b * 0.90f, 0.5f);
                g_line((f32)x - 3.5f * b, yA, (f32)x + 3.5f * b, yA, 1.3f, b);
            }
            if (bB > 0.1f) {
                f32 b = bB * edge_fade;
                g_beam((f32)x, yB - 26.0f * b, (f32)x, yB + 26.0f * b, 0.8f, 0.8f, b * 0.15f, b * 0.90f, 0.5f);
                g_line((f32)x - 3.5f * b, yB, (f32)x + 3.5f * b, yB, 1.3f, b);
            }

            prev_yA = yA;
            prev_yB = yB;
        }
    }

    /* Twin mechanical polygraph pen hinge arms on the right (x = 215 -> 242) */
    tipA = curA;
    tipB = curB;
    {
        f32 arms[2][2] = {{tipA, 74.0f}, {tipB, 166.0f}};
        for (i = 0; i < 2; i++) {
            f32 ty = arms[i][0], by = arms[i][1], hinge_x = 242.0f;
            g_beam(INK_PEN_X, ty, hinge_x, by - 5.0f, 1.5f, 4.2f, 1.0f, 0.75f, 0.0f);
            g_beam(INK_PEN_X, ty, hinge_x, by + 5.0f, 1.5f, 4.2f, 1.0f, 0.75f, 0.0f);
            g_line(226.0f, (ty + by) * 0.5f - 3.0f, 226.0f, (ty + by) * 0.5f + 3.0f, 1.4f, 0.8f);
            g_disc(INK_PEN_X, ty, 2.5f + 1.2f * press, 1.0f);
            g_mode(G_ADD);
            g_glow(INK_PEN_X, ty, 14.0f + 10.0f * press, 0.55f + 0.35f * press);
            g_mode(G_MAX);
        }
    }

    /* Hidden Easter Egg Overlay: Flatline alarm -> CLEAR -> DEFIB Lightning Jolt */
    if (egg_f >= 18.0f && egg_f < 24.0f && (((int)egg_f) & 1) == 0) {
        g_mode(G_PAINT);
        g_rect(58.0f, 108.0f, 124.0f, 24.0f, 0.0f);
        g_mode(G_MAX);
        g_line(58.0f, 108.0f, 182.0f, 108.0f, 1.5f, 0.85f);
        g_line(58.0f, 132.0f, 182.0f, 132.0f, 1.5f, 0.85f);
        g_text(120.0f, 113.0f, "NO PULSE", 12.0f, 1.7f, 0.90f, 1);
    }
    if (egg_f >= 24.0f && egg_f < 34.0f) {
        int is_defib = (egg_f >= 26.0f);
        f32 str = is_defib ? sat(1.0f - (egg_f - 30.0f) * 0.33f) : 1.0f;
        if (egg_f >= 26.0f && egg_f < 30.0f) {
            uint32_t bs = (uint32_t)(int)egg_f * 331u + 17u;
            ink_draw_bolt(188.0f, 0.0f, INK_PEN_X, tipA, 2.4f, str, 16.0f, bs);
            ink_draw_bolt(188.0f, 239.0f, INK_PEN_X, tipB, 2.4f, str, 16.0f, bs + 99u);
            g_mode(G_ADD);
            g_glow(INK_PEN_X, tipA, 48.0f, 0.85f * str);
            g_glow(INK_PEN_X, tipB, 48.0f, 0.85f * str);
            g_mode(G_MAX);
            if (egg_f < 28.0f) {
                g_line(1.0f, 1.0f, 239.0f, 1.0f, 2.5f, 0.95f);
                g_line(1.0f, 239.0f, 239.0f, 239.0f, 2.5f, 0.95f);
            }
        }
        if (str > 0.05f) {
            g_mode(G_PAINT);
            g_rect(54.0f, 100.0f, 132.0f, 40.0f, 0.0f);
            g_mode(G_MAX);
            g_line(54.0f, 100.0f, 186.0f, 100.0f, 2.4f, str);
            g_line(186.0f, 100.0f, 186.0f, 140.0f, 2.4f, str);
            g_line(186.0f, 140.0f, 54.0f, 140.0f, 2.4f, str);
            g_line(54.0f, 140.0f, 54.0f, 100.0f, 2.4f, str);
            g_line(58.0f, 104.0f, 182.0f, 104.0f, 1.0f, 0.6f * str);
            g_line(58.0f, 136.0f, 182.0f, 136.0f, 1.0f, 0.6f * str);
            g_text(120.0f, 109.0f, is_defib ? "DEFIB" : "CLEAR", 22.0f, 2.8f, str, 1);
        }
    }
    g_mode(G_MAX);
}

const InstDef inst_ink = {
    "INK",
    {255, 232, 196},
    {"SLIDE", "SHAKE", "PRESS", "DRY"},
    {"GLIDE LEAD", "VOX LEAD", "COLD FLUTE", "HARD SYNC", "THEREMIN", "BOWED SAW", "FUZZ LEAD", "GLITCH LD", "SCREAM LD"},
    {{35, 30, 50, 10}, 0, {12, 50, 85, 40}, {0, 55, 0, 0}, {22, 4, 30, 55}, {0, 3, 1, 60}, {0, 0, 0}},
    0.28f,
    ink_block, ink_note, ink_render, 0, ink_draw,
};
