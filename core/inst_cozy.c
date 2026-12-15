/* h1 - COZY: lo-fi keys. An electric piano with tines, one with reeds, a felted upright, a tape
 * flute, vibes, all of them played back off a record that has been loved too much. The picture is
 * the room it is playing in: a window with weather in it and a town beyond, a cat on the sill with
 * its back to you, a record going round under a hanging lamp, a mug that is still warm. The town's
 * windows light up with the notes you hold.
 *
 *   K1 DUST    crackle and hiss                         motes drift in the lamplight
 *   K2 WOW     the record is warped                     the record wobbles, the arm rides it
 *   K3 MUFFLE  a blanket over the speaker               the curtains close
 *   K4 SWAY    tremolo, side to side                    the lamp swings, and the light with it
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
typedef struct CAlgo {
    f32 dec;                     /* seconds the note takes to die while held; 0 = it does not */
    f32 att;
    f32 idx;                     /* how much bite */
} CAlgo;
static const CAlgo CA[NALGO] = {
    /* TINE  */ {2.4f, 0.0f, 0.9f},
    /* REED  */ {1.3f, 0.0f, 1.3f},
    /* FELT  */ {2.8f, 0.004f, 0.3f},
    /* TAPE  */ {0.0f, 0.07f, 0.4f},
    /* VIBES */ {3.4f, 0.0f, 0.4f},
    /* DUSK  */ {0.0f, 0.16f, 0.5f},
    /* TAPE BRASS */ {0.0f, 0.045f, 0.85f},
    /* TAPE STR   */ {0.0f, 0.22f, 0.7f},
    /* DETROIT */ {2.1f, 0.0f, 1.05f},
};

static struct {
    int algo;
    f32 dust, wowk, muffle, sway, wow, kd, trem;
} C;
static f32 wow_ph, flut_ph, trem_ph, wander, wander_t, lp_l[2], lp_r[2], pop_e, pop_lp, hiss_lp, act;
static uint32_t dust_rng = 0xD057D057u;
static volatile int sounding;

static SMALL void cozy_block(const Blk *b)
{
    f32 dt = b->step;
    C.algo = iclamp(b->algo, 0, NALGO - 1);
    C.dust = b->k[0];
    C.wowk = b->k[1];
    C.muffle = b->k[2];
    C.sway = b->k[3];
    wow_ph = fractf(wow_ph + 0.62f * dt);
    flut_ph = fractf(flut_ph + 5.7f * dt);
    if (dt > 0.0f) {
        wander_t += (rng_s(&dust_rng) - wander_t) * 0.01f;
        wander += (wander_t - wander) * 0.02f;
    }
    C.wow = C.wowk * C.wowk * (0.5f * tsin(wow_ph) + 0.09f * tsin(flut_ph) + 0.5f * wander);
    trem_ph = fractf(trem_ph + (3.2f + 2.4f * C.sway) * dt);
    C.trem = tsin(trem_ph);
    C.kd = CA[C.algo].dec > 0.0f ? 1.0f - onepole_k(CA[C.algo].dec, b->sr / (f32)CTRL) : 1.0f;
}

static SMALL void cozy_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0xC0270001u + v->idx * 7919u;
    if (v->env < 0.001f) {
        for (i = 0; i < 6; i++)
            v->ph[i] = 0.0f;
        v->s[0] = v->s[1] = v->s[5] = 0.0f;
    }
    v->s[2] = 1.0f;                              /* the note's own dying away */
    v->s[3] = 1.0f;                              /* the hammer, the tine's ping */
    v->s[4] = 0.0f;
}

static void cozy_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const CAlgo *a = &CA[C.algo];
    Svf vf;
    f32 pitch = v->pitch + b->bend + C.wow, f = mtof(pitch), d0 = minf(f * b->isr, 0.45f), body = v->s[2], hit = v->s[3];
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3], amp = a->att > 0.0f ? sat(v->age / a->att) : 1.0f, fb = v->s[4];
    f32 key = clampf(1.0f - (pitch - 60.0f) * (1.0f / 60.0f), 0.5f, 1.4f);       /* high notes are thinner and shorter */
    f32 r1 = 1.0f, r2 = 14.0f, r3 = 4.0f, d1, d2, d3;
    int algo = C.algo, i;

    switch (algo) {                              /* where the other partials sit */
    default: break;
    case 1: r1 = 2.0f; break;
    case 2: r1 = 2.003f; r2 = 3.011f; r3 = 4.03f; break;
    case 3: r1 = 2.0f; break;
    case 4: r1 = 4.0f; r2 = 9.9f; break;
    case 5: r1 = 1.006f; r2 = 0.5f; break;
    case 6: r1 = 1.0045f; r2 = 0.9955f; r3 = 0.5f; break;                        /* TAPE BRASS: detuned 3-saw/tri swell */
    case 7: r1 = 1.0052f; r2 = 2.002f; r3 = 0.995f; break;                         /* TAPE STR: Mellotron M400 string ensemble */
    case 8: r1 = 1.4983f; r2 = 0.5f; r3 = 3.0f; break;   /* DETROIT: dark sub-tine fifth keys */
    }
    d1 = minf(d0 * r1, 0.45f); d2 = minf(d0 * r2, 0.45f); d3 = minf(d0 * r3, 0.45f);
    f32 h3 = d0 < 0.15f ? 0.111f : 0.0f, h5 = d0 < 0.09f ? 0.04f : 0.0f;
    if (algo == 6) {
        f32 bloom = sat(v->age * 11.0f) * (0.55f + 0.45f * exp2fx(-v->age * 2.2f));
        svf_set(&vf, clampf(f * (1.25f + (2.6f + 3.4f * VEL_FM(v)) * bloom), 120.0f, 11000.0f), 1.05f, b->isr);
    } else if (algo == 7) {
        svf_set(&vf, clampf(f * 3.6f, 850.0f, 4200.0f), 0.95f, b->isr);
    } else {
        vf.g = vf.k = vf.a1 = vf.a2 = vf.a3 = 0.0f;
    }

    for (i = 0; i < n; i++) {
        f32 x;
        switch (algo) {
        default:
        case 0:                                  /* TINE: a soft bar, and a hard little bell that is gone at once */
            x = tsin(p0 + a->idx * VEL_FM(v) * (0.25f + 0.75f * body) * key * 0.5f * tsin(p1)) + 0.3f * hit * tsin(p2);
            break;
        case 1:                                  /* REED: it barks when you dig in */
            fb = tsin(p0 + a->idx * VEL_FM(v) * (0.2f + 0.8f * hit) * 0.3f * fb + 0.25f * body * tsin(p1));
            x = fb;
            break;
        case 2:                                  /* FELT: four partials going flat of each other, and the thump of the hammer */
            x = tsin(p0) + 0.5f * body * tsin(p1) + 0.28f * body * body * tsin(p2) + 0.12f * hit * tsin(p3)
                + 0.5f * hit * hit * noise_s(&v->u[0]) * 0.25f;
            break;
        case 3:                                  /* TAPE: a flute, more air than pipe */
            v->s[5] += (noise_s(&v->u[0]) - v->s[5]) * 0.15f;
            x = tsin(p0 + 0.12f * tsin(p1)) + 0.3f * tsin(p1) + v->s[5] * (0.5f + 1.5f * hit);
            break;
        case 4:                                  /* VIBES: a bar and its fourth harmonic, under a turning fan */
            x = (tsin(p0) + 0.35f * hit * tsin(p1) + 0.12f * hit * hit * tsin(p2)) * (1.0f - 0.35f * (0.5f + 0.5f * C.trem));
            break;
        case 5: {                                /* DUSK: bandlimited warm triangles leaning on each other */
            f32 t0 = tsin(p0) - h3 * tsin(3.0f * p0) + h5 * tsin(5.0f * p0);
            f32 t1 = tsin(p1) - h3 * tsin(3.0f * p1) + h5 * tsin(5.0f * p1);
            x = t0 * 0.85f + t1 * 0.65f + 0.3f * tsin(p2);
            break;
        }
        case 6: {                                /* TAPE BRASS: warm detuned 3-saw/tri brass swell */
            f32 lo, bp;
            f32 t0 = tsin(p0) - h3 * tsin(3.0f * p0) + h5 * tsin(5.0f * p0);
            f32 raw = 0.32f * (saw_bl(p0, d0) + saw_bl(p1, d1) + saw_bl(p2, d2)) + 0.28f * t0 + 0.14f * tsin(p3);
            SVF_TICK(vf, &v->s[0], raw, lo, bp);
            (void)bp;
            x = softclip(lo * 1.4f) * 1.35f;
            break;
        }
        case 7: {                                /* TAPE STR: Mellotron M400 dual pulse/saw strings + tape hiss */
            f32 lo, bp, str;
            v->s[5] += (noise_s(&v->u[0]) - v->s[5]) * 0.22f;
            str = 0.26f * (saw_bl(p0, d0) + pulse_bl(p0, d0, 0.34f))
                + 0.26f * (saw_bl(p1, d1) + pulse_bl(p1, d1, 0.62f))
                + 0.16f * saw_bl(p3, d3) + 0.09f * tsin(p2) + 0.045f * v->s[5];
            SVF_TICK(vf, &v->s[0], str, lo, bp);
            x = softclip((lo + 0.32f * bp) * 1.25f) * 1.35f;
            break;
        }
        case 8:                                  /* DETROIT: dark sub-tine fifth keys */
            x = tsin(p0 + a->idx * VEL_FM(v) * (0.2f + 0.8f * hit) * 0.45f * tsin(p3))
                + 0.48f * body * tsin(p1) + 0.42f * tsin(p2);
            break;
        }
        out[i] = x * 0.6f * amp * (a->dec > 0.0f ? body : 1.0f);
        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += d3; if (p3 >= 1.0f) p3 -= 1.0f;
    }
    v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
    v->ph[0] = p0;
    v->s[2] = body * (key < 1.0f ? C.kd * (1.0f - (1.0f - C.kd) * (1.0f - key) * 3.0f) : C.kd);
    v->s[3] = hit * (1.0f - onepole_k(algo == 2 ? 0.05f : 0.12f, b->sr / (f32)n));
    v->s[4] = fb;
    sounding = 1;
}

static void cozy_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 cut = 15000.0f * exp2fx(-C.muffle * 6.5f), d2 = C.dust * C.dust;
    f32 depth = C.sway * 0.7f, tl = 1.0f - depth * (0.5f + 0.5f * C.trem), tr = 1.0f - depth * (0.5f - 0.5f * C.trem);
    f32 pp = d2 * 0.0012f, want = sounding ? 1.0f : 0.3f;
    Svf mf;
    int i;
    sounding = 0;
    /* Warm resonant SVF for MUFFLE (zero extra SRAM — reuses lp_l/lp_r state) */
    svf_set(&mf, clampf(cut, 160.0f, 15000.0f), 0.75f + 1.65f * C.muffle * (1.0f - 0.3f * C.muffle), b->isr);
    for (i = 0; i < n; i++) {
        f32 nz = noise_s(&dust_rng), x, lo, bp;
        act += (want - act) * 0.00005f;
        if (rng_f(&dust_rng) < pp)               /* a pop: a click that rings for a moment */
            pop_e = (0.25f + 0.75f * rng_f(&dust_rng)) * (rng_next(&dust_rng) & 1u ? 1.0f : -1.0f);
        pop_lp += (pop_e - pop_lp) * 0.35f;
        pop_e *= 0.9f;
        hiss_lp += (nz - hiss_lp) * 0.3f;
        /* (the pops were 0.5 of full scale: on top of a chord they were the loudest thing in the mix) */
        x = (pop_lp * 0.25f + hiss_lp * 0.02f * (0.4f + C.dust)) * C.dust * act;
        l[i] = l[i] * tl + x;
        r[i] = r[i] * tr + x;
        SVF_TICK(mf, lp_l, l[i], lo, bp);
        l[i] = lo;
        SVF_TICK(mf, lp_r, r[i], lo, bp);
        r[i] = lo;
        (void)bp;
    }
}

/* ---- picture ---------------------------------------------------------------------------- */
static f32 cozy_lev, cozy_eye_x, cozy_eye_xv, cozy_blink_t, cozy_pend_a, cozy_pend_v, cozy_flash, cozy_tear_y;
static uint32_t cozy_seen;
static f32 cozy_pts[2 * 49], cozy_mask[2 * 40];

/* (hidden) the same note over and over walks the ritual vessel along the ledge, a little each time.
 * It walks back when left alone. Keep on and it goes off the end. */
static f32 pot_x, pot_y, pot_v, pot_t, pot_p, pot_idle;
static uint32_t pot_seen;
static int pot_done;

static inline uint32_t hsh32u(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return i ^ (i >> 22);
}

static inline f32 hsh32(uint32_t i)
{
    return (f32)(hsh32u(i) >> 8) * (1.0f / 16777216.0f);
}

static APART void cozy_pot_step(const Vis *vis)
{
    if (vis->hand != pot_seen) {
        pot_seen = vis->hand;
        if (pot_idle > 3.0f)                     /* (ready again once the playing has stopped) */
            pot_done = 0;
        if (vis->hand_pitch == pot_p && !pot_done && pot_v == 0.0f && EGGS_ON)
            pot_x += 2.6f;
        pot_p = vis->hand_pitch;
        pot_idle = 0.0f;
    }
    pot_idle += vis->dt;
    pot_x = maxf(0.0f, pot_x - vis->dt * (pot_v == 0.0f ? 1.2f : 0.0f));
    if (pot_x > 24.0f || pot_v != 0.0f) {        /* over the end: down off the sill, and that is that */
        pot_v += 600.0f * vis->dt;
        pot_y += pot_v * vis->dt;
        if (pot_y > 58.0f) {
            pot_v = pot_x = pot_y = 0.0f;
            pot_t = 1.0f;
            pot_done = 1;
            cozy_flash = 1.0f;
            eng_cue(CUE_COZY);
        }
    }
    pot_t = maxf(0.0f, pot_t - vis->dt * 0.14f);
}

static APART void cozy_pot_draw(const Vis *vis, f32 scene_dim)
{
    f32 t = vis->t;
    int i;
    g_line(192.0f, 224.0f, 236.0f, 224.0f, 1.3f, 0.36f * scene_dim);
    if (pot_t > 0.86f) {                         /* what is left of it, shattering below */
        for (i = 0; i < 7; i++) {
            f32 u = (1.0f - pot_t) * 7.0f, an = -0.05f - 0.4f * hsh32((uint32_t)i + 640u);
            f32 r = (10.0f + 26.0f * hsh32((uint32_t)i + 650u)) * u;
            f32 x = 228.0f + cos_turns(an) * r, y = 236.0f + sin_turns(an) * r + 40.0f * u * u;
            if (y < 239.0f)
                g_line(x, y, x + 4.0f * cos_turns(an * 3.0f + u), y + 4.0f * sin_turns(an * 3.0f + u),
                       1.5f, 0.85f * (1.0f - u * 0.7f) * scene_dim);
        }
    }
    if (pot_t < 0.25f) {                         /* the dark sill vessel (and after a while somebody puts another one back) */
        f32 bx = 204.0f + pot_x + 130.0f * pot_t, by = 223.0f + pot_y, q[8];
        q[0] = bx - 6.0f; q[1] = by - 9.0f; q[2] = bx + 6.0f; q[3] = by - 9.0f;
        q[4] = bx + 4.5f; q[5] = by;        q[6] = bx - 4.5f; q[7] = by;
        g_mode(G_PAINT);
        g_rect(bx - 7.0f, by - 10.0f, 14.0f, 10.0f, 0.0f);
        g_mode(G_MAX);
        g_fill(q, 4, 0.62f * scene_dim);
        for (i = 0; i < 4; i++) {
            f32 an = -0.40f + (f32)i * 0.105f + cozy_pend_a * 0.65f + 0.012f * sin_turns(t * 0.3f + (f32)i);
            f32 L = 12.0f + 5.0f * hsh32((uint32_t)i + 600u);
            f32 mx = bx + cos_turns(an) * L * 0.6f, my = by - 9.0f + sin_turns(an) * L * 0.7f;
            f32 ex = bx + cos_turns(an) * L * 1.1f, ey = by - 9.0f + sin_turns(an) * L * 0.85f + 2.5f;
            g_line(bx, by - 9.0f, mx, my, 1.3f, 0.62f * scene_dim);
            g_line(mx, my, ex, ey, 1.0f, 0.58f * scene_dim);
        }
    }
}

static APART void draw_occult_rune(int id, f32 cx, f32 cy, f32 r, f32 a)
{
    if (a < 0.05f)
        return;
    switch (id & 7) {
    case 0: {
        f32 p[6] = {cx - r * 0.85f, cy - r * 0.6f, cx + r * 0.85f, cy - r * 0.6f, cx, cy + r};
        g_poly(p, 3, 1, 1.4f, a);
        g_line(cx, cy - r, cx, cy + r, 1.2f, a);
        break;
    }
    case 1:
        g_line(cx, cy - r, cx, cy + r, 1.4f, a);
        g_line(cx, cy, cx - r * 0.75f, cy - r * 0.75f, 1.4f, a);
        g_line(cx, cy, cx + r * 0.75f, cy - r * 0.75f, 1.4f, a);
        break;
    case 2: {
        f32 p[8] = {cx, cy - r, cx + r * 0.7f, cy, cx, cy + r, cx - r * 0.7f, cy};
        g_poly(p, 4, 1, 1.4f, a);
        g_disc(cx, cy, 1.8f, a);
        break;
    }
    case 3:
        g_line(cx - r * 0.7f, cy, cx + r * 0.7f, cy, 1.4f, a);
        g_line(cx, cy - r * 0.9f, cx, cy + r * 0.9f, 1.4f, a);
        g_arc(cx, cy - r * 0.5f, r * 0.55f, 0.05f, 0.45f, 1.3f, a);
        break;
    case 4:
        g_line(cx - r * 0.7f, cy + r * 0.9f, cx + r * 0.7f, cy - r * 0.2f, 1.4f, a);
        g_line(cx + r * 0.7f, cy + r * 0.9f, cx - r * 0.7f, cy - r * 0.2f, 1.4f, a);
        g_line(cx - r * 0.7f, cy - r * 0.2f, cx, cy - r, 1.4f, a);
        g_line(cx + r * 0.7f, cy - r * 0.2f, cx, cy - r, 1.4f, a);
        break;
    case 5:
        g_arc(cx, cy + r * 0.4f, r * 0.95f, 0.62f, 0.88f, 1.4f, a);
        g_arc(cx, cy - r * 0.4f, r * 0.95f, 0.12f, 0.38f, 1.4f, a);
        g_disc(cx, cy, 2.0f, a);
        break;
    case 6:
        g_line(cx - r * 0.8f, cy - r * 0.55f, cx + r * 0.8f, cy - r * 0.55f, 1.4f, a);
        g_line(cx - r * 0.8f, cy, cx + r * 0.8f, cy, 1.4f, a);
        g_line(cx - r * 0.8f, cy + r * 0.55f, cx + r * 0.8f, cy + r * 0.55f, 1.4f, a);
        g_line(cx, cy - r * 0.9f, cx, cy + r * 0.9f, 1.2f, a);
        break;
    default:
        g_line(cx - r * 0.7f, cy - r * 0.8f, cx - r * 0.7f, cy + r * 0.8f, 1.4f, a);
        g_line(cx + r * 0.7f, cy - r * 0.8f, cx + r * 0.7f, cy + r * 0.8f, 1.4f, a);
        g_line(cx - r * 0.7f, cy - r * 0.8f, cx + r * 0.7f, cy + r * 0.8f, 1.4f, a);
        g_line(cx - r * 0.7f, cy + r * 0.8f, cx + r * 0.7f, cy - r * 0.8f, 1.4f, a);
        break;
    }
}

static APART void cozy_crt_vinyl(const Vis *vis, f32 eye_cx, f32 eye_cy, f32 mt, f32 beat_p,
                                 f32 scene_dim, f32 seance_ghost)
{
    f32 t = vis->t, wow = vis->k[1], muffle = vis->k[2], sway = vis->k[3];
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    f32 algo_fade = 0.35f + 0.65f * absf(2.0f * mt - 1.0f);
    f32 tape_k = algo == 3 ? 1.55f : 1.0f;
    f32 radio_k = algo == 7 ? 1.0f : 0.0f;
    f32 vibes_k = algo == 4 ? 1.0f : 0.0f;
    f32 felt_k = algo == 2 ? 0.72f : 1.0f;
    int i, j;

    /* 1. Clean Warped CRT Analog Scanline Field (0..240 edge-to-edge) */
    for (j = 0; j < 40; j++) {
        f32 y0 = 4.0f + (f32)j * 6.0f;
        f32 wob = wow * 4.0f * tape_k * sin_turns(y0 * 0.015f + t * 1.25f);
        f32 tear = 0.0f;
        f32 trem = 1.0f + 0.30f * vibes_k * vis->lfo;
        f32 a = (0.09f + 0.05f * sin_turns(y0 * 0.04f - t * 0.833f) + 0.05f * cozy_lev)
              * (1.0f - 0.35f * muffle) * felt_k * trem * scene_dim;
        if (algo == 3 && absf(y0 - cozy_tear_y) < 12.0f) {
            tear = 14.0f * (0.4f + 0.6f * wow) * sin_turns((y0 - cozy_tear_y) * 0.04f);
            a *= 1.35f;
        }
        if (radio_k > 0.0f && hsh32((uint32_t)(maxf(0.0f, t) * 20.0f) * 37u + (uint32_t)j) > 0.86f) {
            tear += (hsh32((uint32_t)j * 17u + (uint32_t)(maxf(0.0f, t) * 20.0f)) - 0.5f) * 18.0f;
            a *= 1.4f;
        }
        for (i = 0; i < 17; i++) {
            f32 u = (f32)i / 16.0f;
            f32 x = -4.0f + u * 248.0f;
            f32 nx = (x - 120.0f) * (1.0f / 120.0f);
            f32 ny = (y0 - 120.0f) * (1.0f / 120.0f);
            f32 barrel = ny * nx * nx * (14.0f + 12.0f * wow * tape_k);
            cozy_pts[2 * i] = x + wob + tear;
            cozy_pts[2 * i + 1] = y0 + barrel + wow * 2.2f * tape_k * sin_turns(u * 2.0f + t * 2.08f);
        }
        g_poly(cozy_pts, 17, 0, 1.0f, sat(a));
    }

    /* Subtle CRT phosphor waveform trace across the center plane when voices sound */
    if (vis->scope && cozy_lev > 0.02f && seance_ghost < 0.5f) {
        f32 sa = sat(cozy_lev * 0.55f) * (1.0f - 0.45f * muffle) * (algo == 7 ? 1.35f : 0.75f) * scene_dim;
        for (i = 0; i < 32; i++) {
            int idx = (vis->scope_pos + i * (SCOPE_N / 32)) & (SCOPE_N - 1);
            f32 u = (f32)i / 31.0f;
            f32 x = u * 240.0f;
            f32 y = eye_cy + vis->scope[idx] * (22.0f + 18.0f * radio_k);
            cozy_pts[2 * i] = x;
            cozy_pts[2 * i + 1] = y;
        }
        g_poly(cozy_pts, 32, 0, 1.1f, sat(sa));
    }

    /* 2. High-Contrast Warped Floating Vinyl Grooves */
    for (j = 0; j < 8; j++) {
        f32 u = (f32)j / 7.0f;
        f32 rx = 58.0f + u * 100.0f;
        f32 ry = 28.0f + u * 54.0f;
        f32 venv = vis->v[j % NVOICE].on ? vis->v[j % NVOICE].env : 0.0f;
        f32 groove_a = (0.42f + 0.24f * (1.0f - u) + 0.24f * cozy_flash + 0.18f * venv) * (1.0f - 0.28f * muffle) * scene_dim;
        f32 w = j == 7 ? 2.2f : 1.25f + 0.6f * venv;
        for (i = 0; i <= 48; i++) {
            f32 th = (f32)i / 48.0f;
            f32 warp = wow * (7.0f + 9.5f * u) * tape_k * sin_turns(th * 2.0f + t * 0.833f + u * 0.35f)
                     + wow * 4.0f * sin_turns(th * 3.0f - t * 1.25f)
                     + (cozy_flash * 3.8f + venv * 3.0f) * sin_turns(th * 5.0f + t * 2.0f);
            cozy_pts[2 * i] = eye_cx + cos_turns(th) * (rx + warp);
            cozy_pts[2 * i + 1] = eye_cy + 14.0f + sin_turns(th) * (ry + warp * 0.65f) + 5.0f * wow * sin_turns(th + t * 0.4166667f);
        }
        g_poly(cozy_pts, 48, 1, w, sat(groove_a));
    }

    /* Algorithm accents around the vinyl & seance stage */
    if (algo == 1) {                             /* REED: twin harmonic reed arcs flanking the disc */
        for (i = -1; i <= 1; i += 2) {
            f32 a0 = (i < 0 ? 0.36f : -0.14f) + 0.03f * sway * sin_turns(t * 0.4166667f);
            g_arc(eye_cx, eye_cy + 14.0f, 168.0f, a0, a0 + 0.28f, 1.5f, 0.36f * algo_fade * scene_dim);
        }
    } else if (algo == 6) {                      /* TOY: clockwork reticle ticks around the outer vinyl */
        for (i = 0; i < 12; i++) {
            f32 an = (f32)i / 12.0f + t * 0.04f;
            g_line(eye_cx + cos_turns(an) * 144.0f, eye_cy + 14.0f + sin_turns(an) * 76.0f,
                   eye_cx + cos_turns(an) * 156.0f, eye_cy + 14.0f + sin_turns(an) * 82.0f, 1.4f, 0.42f * algo_fade * scene_dim);
        }
    } else if (algo == 5) {                      /* DUSK: glowing twilight aura ring */
        g_ring(eye_cx, eye_cy + 14.0f, 166.0f, 1.3f, (0.20f + 0.18f * beat_p) * algo_fade * scene_dim);
    }

    g_mode(G_ADD);
    for (i = 0; i < 2; i++) {
        f32 an = fractf(t * 0.4166667f * 0.5f + (f32)i * 0.5f);
        g_beam(eye_cx + cos_turns(an) * 44.0f, eye_cy + 14.0f + sin_turns(an) * 22.0f,
               eye_cx + cos_turns(an) * 145.0f, eye_cy + 14.0f + sin_turns(an) * 76.0f,
               8.0f, 26.0f, (0.16f + 0.14f * cozy_lev) * scene_dim, 0.0f, 1.0f);
    }
    g_mode(G_MAX);
}

static APART void cozy_pendulum(const Vis *vis, f32 beat_p, f32 scene_dim)
{
    f32 piv_x = 120.0f, piv_y = -24.0f, len = 224.0f;
    int tr;
    for (tr = 2; tr >= 0; tr--) {
        f32 ang = 0.25f + cozy_pend_a * (1.0f - (f32)tr * 0.18f);
        f32 bx = piv_x + cos_turns(ang) * len;
        f32 by = piv_y + sin_turns(ang) * len;
        f32 pa = (tr == 0 ? 1.0f : (tr == 1 ? 0.30f : 0.13f)) * scene_dim;
        if (tr == 0) {
            g_mode(G_PAINT);
            g_line(piv_x, piv_y, bx, by, 7.0f, 0.0f);
            g_disc(bx, by, 21.0f, 0.0f);
            g_mode(G_ADD);
            g_glow(bx, by, 34.0f + 16.0f * cozy_lev, (0.24f + 0.22f * beat_p + 0.18f * cozy_flash) * scene_dim);
            g_mode(G_MAX);
            if (vis->algo == 4) {                /* VIBES: tremolo aura ring on the bob */
                g_ring(bx, by, 23.0f + 5.0f * vis->lfo, 1.2f, (0.28f + 0.22f * cozy_lev) * scene_dim);
            }
        }
        g_line(piv_x, piv_y, bx, by, tr == 0 ? 2.4f : 1.2f, pa);
        g_ring(bx, by, 14.0f + 3.0f * beat_p, tr == 0 ? 2.2f : 1.1f, pa);
        g_arc(bx, by - 5.0f, 20.0f, 0.08f, 0.42f, tr == 0 ? 2.0f : 1.0f, pa * 0.9f);
        if (tr == 0)
            g_disc(bx, by, 4.5f + 2.0f * cozy_lev, scene_dim);
    }
}

static APART void cozy_eye(const Vis *vis, f32 eye_cx, f32 eye_cy, f32 cozy_blink, f32 beat_p, f32 scene_dim)
{
    f32 t = vis->t, muffle = vis->k[2];
    f32 ew = 62.0f, eh = (32.0f + 5.0f * cozy_lev) * cozy_blink * (1.0f - 0.32f * muffle);
    f32 ir = 22.0f + 3.0f * cozy_lev;
    f32 px = eye_cx + cozy_eye_x * 16.0f;
    f32 py = eye_cy + 1.5f * sin_turns(t * 0.833f);
    f32 lid_top[2 * 21], lid_bot[2 * 21];
    int i;

    for (i = 0; i <= 20; i++) {
        f32 u = (f32)i / 20.0f * 2.0f - 1.0f;
        f32 arch = (1.0f - u * u);
        f32 curve = eh * arch * (1.0f + 0.14f * u * u);
        lid_top[2 * i] = eye_cx + u * ew;
        lid_top[2 * i + 1] = eye_cy - curve;
        lid_bot[2 * (20 - i)] = eye_cx + u * ew;
        lid_bot[2 * (20 - i) + 1] = eye_cy + curve;
    }
    g_mode(G_PAINT);
    for (i = 0; i < 20; i++) {
        cozy_mask[2 * i] = lid_top[2 * i];
        cozy_mask[2 * i + 1] = lid_top[2 * i + 1];
        cozy_mask[2 * (20 + i)] = lid_bot[2 * i];
        cozy_mask[2 * (20 + i) + 1] = lid_bot[2 * i + 1];
    }
    g_fill(cozy_mask, 40, 0.0f);
    g_mode(G_MAX);

    g_mode(G_ADD);
    g_glow(px, eye_cy, 58.0f + 20.0f * cozy_lev, (0.24f + 0.22f * cozy_lev + 0.18f * cozy_flash) * cozy_blink * scene_dim);
    g_mode(G_MAX);

    if (cozy_blink > 0.22f && scene_dim > 0.15f) {
        f32 open_u = sat((cozy_blink - 0.22f) / 0.78f);
        f32 open = open_u * scene_dim;
        g_ring(px, py, ir, 2.2f, 0.92f * open);
        g_ring(px, py, ir * 0.65f, 1.2f, 0.55f * open);
        for (i = 0; i < 16; i++) {
            f32 an = (f32)i / 16.0f + t * 0.06f;
            g_line(px + cos_turns(an) * ir * 0.52f, py + sin_turns(an) * ir * 0.52f,
                   px + cos_turns(an) * ir * 0.96f, py + sin_turns(an) * ir * 0.96f, 1.1f, 0.48f * open);
        }
        g_mode(G_PAINT);
        g_ellipse(px, py, (4.2f + 4.0f * (1.0f - cozy_lev)) * open_u, ir * 0.85f * open_u, 0.0f, 0.0f);
        g_mode(G_MAX);
        g_ellipse(px, py, (4.2f + 4.0f * (1.0f - cozy_lev)) * open_u, ir * 0.85f * open_u, 1.4f, 0.95f * open);
        g_disc(px - 6.0f, py - 6.0f, 2.2f * open_u, open);
    }

    g_poly(lid_top, 21, 0, 2.6f, 1.0f * scene_dim);
    g_poly(lid_bot, 21, 0, 2.4f, 0.95f * scene_dim);
    g_line(eye_cx - ew - 14.0f, eye_cy, eye_cx + ew + 14.0f, eye_cy, 1.1f, 0.45f * scene_dim);
    g_line(eye_cx, eye_cy - eh - 18.0f, eye_cx, eye_cy - eh - 4.0f, 1.6f, 0.85f * scene_dim);
    g_line(eye_cx, eye_cy + eh + 4.0f, eye_cx, eye_cy + eh + 18.0f, 1.6f, 0.85f * scene_dim);
    if (vis->algo == 7 && cozy_flash > 0.1f) {   /* RADIO: lightning crackle off the occult axis */
        g_line(eye_cx, eye_cy - eh - 18.0f, eye_cx + 7.0f * sin_turns(t * 7.0f), eye_cy - eh - 32.0f, 1.4f, cozy_flash * 0.85f * scene_dim);
        g_line(eye_cx, eye_cy + eh + 18.0f, eye_cx - 7.0f * sin_turns(t * 7.0f), eye_cy + eh + 32.0f, 1.4f, cozy_flash * 0.85f * scene_dim);
    }
    (void)beat_p;
}

static SMALL void cozy_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 dust = vis->k[0], wow = vis->k[1], muffle = vis->k[2], sway = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 eye_cx = 120.0f, eye_cy = 102.0f, cozy_blink;
    f32 seance_env = 0.0f, seance_ghost = 0.0f, scene_dim;
    int i, nmote;

    if (vis->fresh) {
        cozy_seen = vis->notes;
        cozy_lev = cozy_eye_x = cozy_eye_xv = cozy_pend_a = cozy_pend_v = cozy_flash = 0.0f;
        cozy_blink_t = 1.8f;
        cozy_tear_y = 120.0f;
        pot_x = pot_y = pot_v = pot_t = pot_idle = 0.0f;
        pot_seen = vis->hand;
        pot_done = 0;
    }

    cozy_pot_step(vis);
    if (pot_t > 0.48f) {
        f32 su = (1.0f - pot_t) / 0.52f;
        if (su < 0.16f) {
            seance_env = smooth01(su / 0.16f);
            seance_ghost = 0.0f;
        } else if (su <= 0.82f) {
            seance_env = 1.0f;
            seance_ghost = smooth01((su - 0.16f) / 0.16f);
        } else {
            f32 d = 1.0f - smooth01((su - 0.82f) / 0.18f);
            seance_env = d;
            seance_ghost = d * d;
        }
    }
    scene_dim = 1.0f - 0.62f * seance_ghost;

    cozy_lev += (sat(vis->level * 2.4f) - cozy_lev) * minf(1.0f, dt * 8.0f);
    cozy_flash = maxf(0.0f, cozy_flash - dt * 2.5f);
    cozy_tear_y -= dt * (28.0f + 56.0f * wow);
    if (cozy_tear_y < -16.0f)
        cozy_tear_y = 252.0f;

    if (vis->notes != cozy_seen) {
        f32 tx = clampf((vis->last_pitch - 56.0f) / 24.0f, -1.0f, 1.0f);
        cozy_seen = vis->notes;
        cozy_flash = 1.0f;
        cozy_eye_xv += tx * 14.0f;
        cozy_pend_v += (tx >= 0.0f ? 1.0f : -1.0f) * 0.05f;
    }

    {
        f32 target_x = 0.55f * sin_turns(t * 0.4166667f * 0.5f)
                     + 0.35f * clampf((vis->last_pitch - 56.0f) / 24.0f, -1.0f, 1.0f) * cozy_lev;
        spring_z(&cozy_eye_x, &cozy_eye_xv, clampf(target_x, -0.85f, 0.85f), 11.0f, 0.55f, dt);
        spring_z(&cozy_pend_a, &cozy_pend_v, (0.045f + 0.052f * sway) * sin_turns(t * 0.4166667f * 0.5f), 8.5f, 0.45f, dt);
    }

    cozy_blink_t -= dt;
    if (cozy_blink_t < -0.22f)
        cozy_blink_t = 2.0f + 2.8f * (vis->rng ? rng_f(vis->rng) : hsh32((uint32_t)(maxf(0.0f, t) * 20.0f)));
    if (cozy_blink_t < 0.0f && seance_env < 0.1f) {
        f32 u = absf(cozy_blink_t + 0.11f) * (1.0f / 0.11f);
        cozy_blink = 0.14f + 0.86f * smooth01(u);
    } else {
        cozy_blink = 1.0f;
    }

    cozy_crt_vinyl(vis, eye_cx, eye_cy, mt, beat_p, scene_dim, seance_ghost);
    cozy_pendulum(vis, beat_p, scene_dim);
    cozy_eye(vis, eye_cx, eye_cy, cozy_blink, beat_p, scene_dim);
    cozy_pot_draw(vis, scene_dim);

    /* STATIC SEANCE OVERLAY: Ghostly Staring Silhouette + Flickering Occult Runes */
    if (seance_ghost > 0.02f) {
        f32 gbob = 2.5f * sin_turns(t * 1.4f);
        f32 gx = 120.0f + 1.5f * sin_turns(t * 3.1f), gy = 104.0f + gbob;
        f32 g_a = sat(seance_ghost * 1.15f);
        f32 hl[6] = {gx - 22.0f, gy - 14.0f, gx - 34.0f, gy - 44.0f, gx - 8.0f, gy - 26.0f};
        f32 hr[6] = {gx + 22.0f, gy - 14.0f, gx + 34.0f, gy - 44.0f, gx + 8.0f, gy - 26.0f};
        uint32_t ftick = (uint32_t)(maxf(0.0f, t) * 20.0f);
        int s;

        g_ring(120.0f, 120.0f, 96.0f, 1.1f, 0.34f * g_a);
        g_ring(120.0f, 120.0f, 108.0f, 1.0f, 0.20f * g_a);
        for (i = 0; i < 8; i++) {
            f32 an = (f32)i / 8.0f + t * 0.05f;
            f32 rx = 120.0f + cos_turns(an) * 96.0f;
            f32 ry = 120.0f + sin_turns(an) * 96.0f;
            f32 flick = hsh32(ftick * 19u + (uint32_t)i * 7u) > 0.18f ? 1.0f : 0.25f;
            g_mode(G_ADD);
            g_glow(rx, ry, 15.0f, 0.34f * flick * g_a);
            g_mode(G_MAX);
            draw_occult_rune(i, rx, ry, 8.5f, flick * g_a);
        }

        g_mode(G_ADD);
        g_glow(gx, gy + 12.0f, 78.0f, 0.42f * g_a);
        g_mode(G_PAINT);
        g_ellipse(gx, gy + 56.0f, 56.0f, 68.0f, 0.0f, 0.0f);
        g_ellipse(gx, gy - 6.0f, 26.0f, 32.0f, 0.0f, 0.0f);
        g_fill(hl, 3, 0.0f);
        g_fill(hr, 3, 0.0f);

        g_mode(G_MAX);
        g_arc(gx, gy - 6.0f, 27.0f, 0.56f, 0.94f, 1.5f, 0.85f * g_a);
        g_line(gx - 22.0f, gy - 14.0f, gx - 34.0f, gy - 44.0f, 1.6f, 0.90f * g_a);
        g_line(gx - 34.0f, gy - 44.0f, gx - 10.0f, gy - 26.0f, 1.5f, 0.85f * g_a);
        g_line(gx + 22.0f, gy - 14.0f, gx + 34.0f, gy - 44.0f, 1.6f, 0.90f * g_a);
        g_line(gx + 34.0f, gy - 44.0f, gx + 10.0f, gy - 26.0f, 1.5f, 0.85f * g_a);
        g_arc(gx, gy + 56.0f, 56.0f, 0.58f, 0.92f, 1.5f, 0.65f * g_a);

        for (s = -1; s <= 1; s += 2) {
            f32 ex = gx + (f32)s * 11.5f, ey = gy - 4.0f;
            g_mode(G_ADD);
            g_glow(ex, ey, 16.0f, 0.85f * g_a);
            g_mode(G_MAX);
            g_ellipse(ex, ey, 6.0f, 4.2f, 1.6f, g_a);
            g_disc(ex, ey, 2.2f, g_a);
        }
        g_line(gx, gy - 20.0f, gx, gy - 10.0f, 1.3f, 0.88f * g_a);
        g_line(gx - 4.0f, gy - 15.0f, gx + 4.0f, gy - 15.0f, 1.3f, 0.88f * g_a);
    }

    /* MUFFLE: closing dark velvet curtains from screen edges */
    if (muffle > 0.05f && seance_ghost < 0.5f) {
        f32 cw = 44.0f * muffle * scene_dim;
        g_mode(G_PAINT);
        g_beam(-2.0f, 120.0f, cw, 120.0f, 240.0f, 240.0f, 0.88f * muffle, 0.0f, 1.0f);
        g_beam(242.0f, 120.0f, 240.0f - cw, 120.0f, 240.0f, 240.0f, 0.88f * muffle, 0.0f, 1.0f);
        g_mode(G_MAX);
        g_line(cw * 0.72f, 0.0f, cw * 0.72f, 240.0f, 1.1f, 0.25f * muffle);
        g_line(240.0f - cw * 0.72f, 0.0f, 240.0f - cw * 0.72f, 240.0f, 1.1f, 0.25f * muffle);
    }

    /* DUST: drifting motes in the haunted CRT glow */
    g_mode(G_ADD);
    nmote = iclamp((int)(8.0f + dust * 16.0f), 0, 24);
    for (i = 0; i < nmote; i++) {
        f32 h1 = hsh32((uint32_t)i + 101u);
        f32 h2 = hsh32((uint32_t)i + 202u);
        f32 u = fractf(h1 + t * 0.4166667f * (0.25f + 0.25f * (f32)(i & 1)));
        f32 mx = fractf(h2 + 0.06f * sin_turns(t * 0.4166667f + h1 * 3.0f)) * 232.0f + 4.0f;
        f32 my = 8.0f + u * 224.0f;
        f32 tw = 0.35f + 0.65f * sin_turns(t * 0.833f + h2 * 5.0f);
        g_disc(mx, my, 0.8f + 1.1f * tw, (0.28f + 0.52f * dust) * tw * sat(u * 6.0f) * sat((1.0f - u) * 6.0f));
    }
    g_mode(G_MAX);

    /* STATIC SEANCE POST-FX: Eerie CRT Snow Static Field */
    if (seance_env > 0.04f) {
        uint8_t prev0 = g_fb[0];
        uint32_t dim256, sd = (uint32_t)(maxf(0.0f, t) * 20.0f) * 7919u + 17u;
        int y, x;
        g_fb[0] = 0;
        g_rect(0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        dim256 = (uint32_t)g_fb[0] + (g_fb[0] ? 1u : 0u);
        g_fb[0] = prev0;

        for (y = 0; y < FB_H; y++) {
            f32 dy = (f32)y - 120.0f;
            uint8_t *row = &g_fb[y * FB_W];
            int burst = hsh32((uint32_t)y * 13u + sd) > 0.93f;
            f32 dy2 = dy * dy;
            uint32_t th_far = (uint32_t)(seance_env * (burst ? 0.48f : 0.14f) * 65536.0f);
            uint32_t th_near = (uint32_t)(seance_env * (burst ? 0.48f : 0.24f) * 65536.0f);
            if ((y & 15) == 0)
                G_POLL();
            for (x = 0; x < FB_W; x++) {
                f32 dx = (f32)x - 120.0f;
                uint32_t th = (dx * dx + dy2 < 7225.0f) ? th_near : th_far;
                uint32_t n = ((uint32_t)(y * FB_W + x) ^ sd);
                n = (n ^ 61u) ^ (n >> 16);
                n *= 9u;
                n ^= n >> 4;
                n *= 0x27d4eb2du;
                n ^= n >> 15;
                if ((n & 0xFFFFu) < th) {
                    uint32_t v = ((110u + (((n >> 16) * 145u) >> 16)) * dim256) >> 8;
                    if (v > row[x]) row[x] = (uint8_t)(v > 255u ? 255u : v);
                }
            }
        }
    }
}

const InstDef inst_cozy = {
    "COZY",
    {255, 176, 138},
    {"DUST", "WOW", "MUFFLE", "SWAY"},
    {"CRYPT TINE", "RUST REED", "ASH FELT", "TAPE FLUTE", "COLD VIBES", "DUSK KEYS", "TAPE BRASS", "TAPE STR", "DETROIT EP"},
    {{35, 30, 35, 25}, 0, {0, 60, 100, 50}, {0, 55, 0, 0}, {8, 4, 30, 42}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    cozy_block, cozy_note, cozy_render, cozy_post, cozy_draw,
};
