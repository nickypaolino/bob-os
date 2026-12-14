/* h1 - HAUNT: the spooky one. Slow, cold, mostly air: a few sines that drift against each other,
 * a wind that whistles at the note's pitch, and a great deal of room. The picture is a dark place
 * with something in it. Every note calls up an apparition, a hooded shape hung from threads, that
 * lets itself down while you hold the key and frays away when you let go. Something small is
 * always out there whether you play or not.
 *
 *   K1 FOG     the wind                                fog drifts across and cuts the threads
 *   K2 DREAD   the voices pull out of tune, a shadow   they loom taller, and each grows a second self
 *              a semitone above
 *   K3 SHIVER  a tremble in level and pitch            the threads shake
 *   K4 DEPTH   an octave below, and darker             the black water under them rises
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 fog, dread, shiver, depth, hum;
} H;
static f32 hum_ph;

static void haunt_block(const Blk *b)
{
    H.algo = b->algo;
    H.fog = b->k[0];
    H.dread = b->k[1];
    H.shiver = b->k[2];
    H.depth = b->k[3];
    hum_ph = fractf(hum_ph + 50.0f * b->step);
    H.hum = hum_ph < 0.5f ? 1.0f : 0.35f;
}

static void haunt_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x0DDBA11u + v->idx * 7919u;
    if (v->env < 0.001f) {
        for (i = 0; i < 14; i++)
            v->s[i] = 0.0f;
        for (i = 0; i < 6; i++)
            v->ph[i] = fractf(v->r1 * (f32)(i + 1) * 0.31f);
    }
    v->s[8] = 1.0f;                              /* BELLS: struck */
    v->s[9] = 1.4f + 2.5f * v->r2;
}

static void haunt_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf fw, f2;
    int algo = H.algo, i;
    f32 dt = (f32)n * b->isr, pitch = v->pitch + b->bend, f, d0, d1, d2, d3, amp, shadow = H.dread * H.dread * 0.55f;
    f32 bl2, bl5, wind = H.fog * H.fog * 5.0f, wf, wq = 9.0f, sub = H.depth * 0.8f, lpk, swell, vib = 0.0f, bell = 0.0f, tone = 1.0f, up = 0.0f, det;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3], lp = v->s[6], fbk = v->s[12], dc = v->s[7];

    /* every voice wanders by itself, and shivers by itself */
    v->s[3] += (rng_s(&v->u[0]) - v->s[3]) * 0.004f;
    v->s[2] += (v->s[3] - v->s[2]) * 0.012f;
    v->s[5] += (rng_s(&v->u[0]) - v->s[5]) * 0.09f;
    v->s[4] += (v->s[5] - v->s[4]) * 0.2f;
    v->ph[4] = fractf(v->ph[4] + (0.11f + 0.05f * v->r2) * dt);
    v->ph[5] = fractf(v->ph[5] + 4.3f * dt);
    swell = 0.5f + 0.5f * tsin(v->ph[4]);
    pitch += v->s[2] * (0.6f + 3.5f * H.dread) + H.shiver * v->s[4] * 1.2f;
    amp = 1.0f - H.shiver * (0.5f + 0.5f * clampf(v->s[4] * 4.0f, -1.0f, 1.0f)) * 0.85f;
    det = 0.08f + 0.5f * H.dread;

    switch (algo) {
    default: break;                                                                   /* SEANCE */
    case 1: pitch -= 12.0f; det += 0.12f; wq = 2.5f; sub += 0.3f; break;              /* CRYPT */
    case 2: pitch -= 0.8f * exp2fx(-v->age * 1.1f); vib = 0.3f * sat(v->age * 0.6f); break;   /* WRAITH */
    case 3: tone = 0.12f; wind = wind * 1.5f + 1.6f; wq = 24.0f; amp *= H.hum; break; /* STATIC */
    case 4: tone = 0.0f; wind *= 0.5f; break;                                         /* CHOIR */
    case 5: tone = 0.35f; break;                                                      /* BELLS */
    case 6: pitch -= 24.0f; sub += 0.5f; amp *= 0.75f; break;                                       /* DEEP */
    case 7:                                                                           /* VOID: every swell runs backwards */
        v->s[13] = fractf(v->s[13] + 0.62f * dt);
        amp *= 0.12f + v->s[13] * v->s[13] * 1.5f;
        up = 0.35f * v->s[13];
        break;
    }
    pitch += vib * tsin(v->ph[5]);
    f = mtof(pitch);
    d0 = minf(f * b->isr, 0.4f);
    d1 = d0 * exp2fx(det * (1.0f / 12.0f));
    d2 = minf(d0 * (algo == 5 ? 2.76f : (up > 0.0f ? 2.0f : 1.0595f)), 0.45f);             /* the shadow: a semitone up */
    d3 = algo == 6 ? d0 : d0 * 0.5f;             /* (DEEP is two octaves down already: an octave under that is not a sound) */
    wf = algo == 1 ? f * 1.5f : (algo == 3 ? f * 4.0f : f * (2.5f + 1.5f * swell));
    svf_set(&fw, minf(wf, 9000.0f), wq, b->isr);
    lpk = onepole_k(1.0f / (H1_TAU * (7000.0f * exp2fx(-H.depth * 3.8f))), b->sr);

    /* BELLS' partials at 2.76 and 5.4 times the note fade out on the way to half the rate: past it they
     * came back down as other notes (the higher bells rang out of tune) */
    bl2 = 1.1f * sat((0.45f - d0 * 2.76f) * 20.0f);
    bl5 = 0.5f * sat((0.45f - d0 * 5.4f) * 20.0f);
    if (algo == 5) {                             /* BELLS: it tolls again, when it likes */
        v->s[9] -= dt;
        if (v->s[9] <= 0.0f && v->gate) {
            v->s[8] = 0.7f + 0.3f * rng_f(&v->u[0]);
            v->s[9] = 1.0f + 3.0f * rng_f(&v->u[0]);
        }
        bell = v->s[8];
        v->s[8] *= 1.0f - onepole_k(1.3f, b->sr / (f32)n);
    }
    if (algo == 4) {                             /* CHOIR: two formants, sliding between OO and AH */
        f32 m = 0.5f + 0.5f * tsin(v->ph[4] + v->r1);   /* (a whole turn a swell: 0.7 of one jumped back at its end) */
        svf_set(&fw, lerpf(320.0f, 720.0f, m), 9.0f, b->isr);
        svf_set(&f2, lerpf(820.0f, 1150.0f, m), 10.0f, b->isr);
    } else
        svf_set(&f2, 1000.0f, 1.0f, b->isr);

    for (i = 0; i < n; i++) {
        f32 x, nz = noise_s(&v->u[0]), lo, bp;
        switch (algo) {
        default: x = tsin(p0) + 0.8f * tsin(p1); break;
        case 2: fbk = tsin(p0 + 0.19f * fbk); x = 1.3f * fbk + 0.4f * tsin(p1); break;
        case 5:                                  /* (s[10], s[11]: two more of the bell's partials) */
            v->s[10] += d0 * 5.4f; if (v->s[10] >= 1.0f) v->s[10] -= (f32)(int)v->s[10];
            v->s[11] += d0 * 1.19f; if (v->s[11] >= 1.0f) v->s[11] -= 1.0f;
            x = tsin(p0) + 0.8f * tsin(p1) + bell * (bl2 * tsin(p2) + bl5 * tsin(v->s[10]) + 0.7f * tsin(v->s[11]));
            break;
        case 6: x = 1.4f * tsin(p0 + 0.2f * swell * tsin(p1 * 2.0f)) + 0.8f * tsin(p1); break;
        }
        x = x * tone * 0.5f + shadow * 0.5f * tsin(p2) * (algo == 5 ? 0.0f : 1.0f) + up * tsin(p2);
        if (algo == 4) {
            f32 src = pulse_bl(p0, d0, 0.3f) + 0.6f * pulse_bl(p1, d1, 0.3f) + shadow * pulse_bl(p2, d2, 0.3f) + H.fog * 0.5f * nz, a1, a2;
            SVF_TICK(fw, &v->s[0], src, lo, a1);
            SVF_TICK(f2, &v->s[10], src, lo, a2);
            x = (a1 + 0.7f * a2) * 0.22f;
        } else if (wind > 0.001f) {
            SVF_TICK(fw, &v->s[0], nz, lo, bp);
            x += bp * wind * (0.6f + 0.4f * swell) * (1.0f / wq) * 2.2f;
        }
        x += sub * tsin(p3);
        lp += (x - lp) * lpk;
        dc += (lp - dc) * 0.0008f;               /* (the wraith's feedback leaves an offset) */
        out[i] = (lp - dc) * amp;
        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += d3; if (p3 >= 1.0f) p3 -= 1.0f;
    }
    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
    v->s[6] = lp;
    v->s[7] = dc;
    v->s[12] = fbk;
}

/* ---- picture ---------------------------------------------------------------------------- */
static f32 haunt_lev, haunt_eye_open, haunt_flick, haunt_vx[NVOICE], haunt_va[NVOICE], haunt_vtoll[NVOICE];
static uint32_t haunt_seen, haunt_vseen[NVOICE], haunt_shiver_seed = 1u;
static f32 haunt_pts[2 * 41];

static inline f32 hsh(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static inline f32 key_x(f32 pitch)
{
    return 20.0f + clampf((pitch - 36.0f) / 48.0f, 0.0f, 1.0f) * 200.0f;
}

/* (hidden) hold a tritone, bare, the interval they would not have in a church: lightning, thunder, and for a
 * moment you can see what has been standing behind the dark the whole time, looking at you */
static f32 tri_t, eyes;
static int eyes_done;

static APART void eyes_run(const Vis *vis)
{
    f32 t = vis->t, u, open, look;
    int i;
    {
        int held = 0, n0 = 0, n1 = 0;
        for (i = 0; i < NVOICE; i++)
            if (vis->v[i].on && vis->v[i].gate && !vis->v[i].seq) {
                n1 = n0;
                n0 = vis->v[i].note;
                held++;
            }
        if (held == 2 && (n0 - n1 + 120) % 12 == 6)
            tri_t += vis->dt;
        else
            tri_t = 0.0f, eyes_done = 0;
        if (tri_t > 1.0f && !eyes_done && eyes <= 0.0f && EGGS_ON) {
            eyes_done = 1;
            eyes = 1.0f;
            eng_cue(CUE_HAUNT);
        }
    }
    if (eyes <= 0.0f)
        return;
    eyes -= vis->dt * 0.24f;
    u = 1.0f - eyes;
    open = sat(u * 9.0f) * sat((1.0f - u) * 4.0f) * (fractf(t * 0.4f) > 0.94f ? 0.15f : 1.0f);
    look = 5.0f * sin_turns(t * 0.23f);
    if (u < 0.05f || (u > 0.09f && u < 0.11f))   /* the flash, and its second stroke */
        g_rect(0.0f, 0.0f, 240.0f, 240.0f, 0.55f);
    for (i = -1; i <= 1; i += 2) {
        f32 cx = 120.0f + 36.0f * (f32)i, cy = 34.0f;
        g_mode(G_PAINT);
        g_ellipse(cx, cy, 19.0f, 10.0f * open, 0.0f, 0.0f);
        g_mode(G_MAX);
        g_ellipse(cx, cy, 19.0f, 10.0f * open, 1.5f, 0.9f);
        g_line(cx + look, cy - 8.0f * open, cx + look, cy + 8.0f * open, 4.0f, 1.0f);
        g_line(cx + 22.0f * (f32)i, cy - 18.0f * open, cx - 12.0f * (f32)i, cy - 9.0f * open, 2.0f, 0.8f * open);
    }
}

static APART void haunt_algo_bg(const Vis *vis, f32 ph, f32 water_y, f32 algo_a, int algo)
{
    f32 t = vis->t, dread = vis->k[1];
    int i;
    switch (algo) {
    default:                                     /* WRAITH: thin moon & wandering wisp */
        g_disc(198.0f, 34.0f, 12.0f, 0.45f * algo_a);
        g_mode(G_PAINT);
        g_disc(193.0f, 31.0f, 11.2f, 0.0f);
        g_mode(G_MAX);
        break;
    case 0: {                                    /* SEANCE: flickering spectral altar flame */
        f32 fl = 0.7f + 0.3f * sin_turns(t * 1.9f) + 0.4f * haunt_lev;
        f32 lean = 2.0f * sin_turns(t * 1.1f);
        f32 fy = water_y - 12.0f;
        g_mode(G_ADD);
        g_glow(120.0f, fy - 6.0f, 30.0f + 8.0f * fl, 0.16f * fl * algo_a);
        g_mode(G_MAX);
        g_line(110.0f, water_y - 2.0f, 130.0f, water_y - 2.0f, 1.8f, 0.55f * algo_a);
        g_ellipse(120.0f + lean * 0.3f, fy - 4.0f * fl, 3.2f, 8.0f * fl, 0.0f, 0.75f * algo_a);
        break;
    }
    case 1:                                      /* CRYPT: looming gothic lancet arches */
        for (i = 0; i < 3; i++) {
            f32 cx = 44.0f + (f32)i * 76.0f, w = 30.0f;
            f32 a = (0.16f + 0.08f * sin_turns(ph + (f32)i * 0.3f)) * algo_a;
            g_line(cx - w, water_y, cx - w, 92.0f, 1.2f, a);
            g_line(cx + w, water_y, cx + w, 92.0f, 1.2f, a);
            g_arc(cx + w * 0.62f, 92.0f, w * 1.62f, 0.5f, 0.672f, 1.2f, a);
            g_arc(cx - w * 0.62f, 92.0f, w * 1.62f, -0.172f, 0.0f, 1.2f, a);
        }
        break;
    case 3:                                      /* STATIC: CRT static snow flickers */
        for (i = 0; i < 18; i++) {
            f32 sx = hsh(haunt_shiver_seed + (uint32_t)i * 7u) * 232.0f;
            f32 sy = hsh(haunt_shiver_seed + 500u + (uint32_t)i * 13u) * water_y;
            g_line(sx, sy, sx + 4.0f + 12.0f * hsh(haunt_shiver_seed + (uint32_t)i), sy, 1.1f, (0.16f + 0.25f * haunt_lev) * algo_a);
        }
        break;
    case 4: {                                    /* CHOIR: cathedral rose halo & flanking spires */
        f32 ry = water_y - 108.0f, a = (0.14f + 0.16f * haunt_lev) * algo_a;
        g_ring(120.0f, ry, 24.0f, 1.2f, a);
        for (i = 0; i < 8; i++) {
            f32 an = (f32)i / 8.0f + t * 0.02f;
            g_line(120.0f + cos_turns(an) * 7.0f, ry + sin_turns(an) * 7.0f,
                   120.0f + cos_turns(an) * 23.0f, ry + sin_turns(an) * 23.0f, 1.0f, a * 0.85f);
        }
        g_line(48.0f, water_y, 52.0f, 24.0f, 1.1f, a);
        g_line(192.0f, water_y, 188.0f, 24.0f, 1.1f, a);
        break;
    }
    case 5:                                      /* BELLS: top crossbeam + tolling voice pendulums */
        g_line(0.0f, 9.0f, 240.0f, 9.0f, 1.8f, 0.36f * algo_a);
        for (i = 0; i < NVOICE; i++) {
            if (haunt_va[i] > 0.08f) {
                f32 sw = 0.045f * sin_turns(t * 0.6f + (f32)i * 0.2f) * (0.3f + haunt_vtoll[i] * 2.0f);
                f32 blen = 36.0f + 34.0f * hsh((uint32_t)i + 9u);
                f32 bx = haunt_vx[i] + blen * sin_turns(sw), by = 9.0f + blen * cos_turns(sw);
                g_line(haunt_vx[i], 9.0f, bx, by, 1.2f, haunt_va[i] * 0.65f * algo_a);
                g_ring(bx, by + 6.0f, 6.0f, 1.5f, haunt_va[i] * 0.75f * algo_a);
                if (haunt_vtoll[i] > 0.05f)
                    g_ring(bx, by + 6.0f, 9.0f + 18.0f * (1.0f - haunt_vtoll[i]), 1.0f, haunt_va[i] * haunt_vtoll[i] * 0.55f * algo_a);
            }
        }
        break;
    case 6:                                      /* DEEP: swaying abyssal light shafts & rising snow */
        g_mode(G_ADD);
        for (i = 0; i < 3; i++) {
            f32 x0 = 56.0f + (f32)i * 64.0f + 12.0f * sin_turns(ph * 0.2f + (f32)i * 0.3f);
            g_beam(x0, -4.0f, x0 - 28.0f, water_y * 0.75f, 8.0f, 26.0f, (0.14f + 0.10f * haunt_lev) * algo_a, 0.0f, 1.0f);
        }
        g_mode(G_MAX);
        for (i = 0; i < 10; i++) {
            f32 h = hsh((uint32_t)i + 600u), u = fractf(h + ph * (0.08f + 0.06f * h));
            f32 mx = hsh((uint32_t)i + 620u) * 232.0f + 4.0f + 7.0f * sin_turns(ph * 0.5f + h * 4.0f);
            g_disc(mx, water_y - 6.0f - u * (water_y - 14.0f), 0.9f, 0.35f * algo_a * sat(u * 5.0f) * sat((1.0f - u) * 5.0f));
        }
        break;
    case 7: {                                    /* VOID: gravitational dark abyss center */
        f32 R = 24.0f + 6.0f * haunt_lev + 4.0f * dread;
        g_mode(G_ADD);
        g_glow(120.0f, 70.0f, R * 1.8f, (0.20f + 0.22f * haunt_lev) * algo_a);
        g_mode(G_MAX);
        for (i = 0; i < 3; i++) {
            f32 a0 = fractf(ph * (0.6f + 0.2f * (f32)i) * ((i & 1) ? -1.0f : 1.0f));
            g_arc(120.0f, 70.0f, R + 6.0f + (f32)i * 7.0f, a0, a0 + 0.28f, 1.4f, (0.45f - 0.1f * (f32)i) * algo_a);
        }
        g_ring(120.0f, 70.0f, R, 1.8f, 0.65f * algo_a);
        break;
    }
    }
}

static APART void haunt_veils(const Vis *vis, f32 ph, f32 water_y, f32 algo_a, int algo)
{
    f32 dread = vis->k[1], shiver = vis->k[2];
    f32 void_pull = algo == 7 ? algo_a * (0.45f + 0.25f * haunt_lev) : 0.0f;
    f32 tear_p = algo == 3 ? (0.4f + 0.6f * shiver) * algo_a : 0.0f;
    int i, j, s, k;

    /* 1. Gossamer Edge-to-Edge Flowing Phase-Shifted Veil Ribbons (4 strands per veil!) */
    for (j = 0; j < 6; j++) {
        f32 u = (f32)j / 5.0f;
        f32 base_x = 16.0f + u * 208.0f;
        f32 side_dread = (u - 0.5f) * (1.0f + 0.6f * dread);
        f32 half_w = 14.0f + 12.0f * dread;
        f32 rib_a = 0.24f + 0.16f * sin_turns(ph + u * 0.7f) + 0.24f * haunt_lev;

        for (k = 0; k < NVOICE; k++) {
            if (haunt_va[k] > 0.05f) {
                f32 dv = absf(base_x - haunt_vx[k]) / 42.0f;
                if (dv < 1.0f)
                    rib_a += (1.0f - dv * dv) * 0.22f * haunt_va[k];
            }
        }

        for (s = 0; s < 4; s++) {
            f32 su = (f32)s / 3.0f * 2.0f - 1.0f;
            f32 sa = rib_a * (s == 0 || s == 3 ? 0.95f : 0.42f);
            for (i = 0; i <= 24; i++) {
                f32 v = (f32)i / 24.0f;
                f32 y = -4.0f + v * (water_y + 10.0f);
                f32 wave = (18.0f + 20.0f * dread) * sin_turns(v * 0.80f - ph * 0.5f + u * 0.37f + su * 0.04f)
                         + 8.0f * sin_turns(v * 1.6f + ph + u * 0.21f);
                f32 jit = shiver * 6.5f * (hsh(haunt_shiver_seed * 13u + (uint32_t)(j * 31 + i)) - 0.5f)
                        * (hsh(haunt_shiver_seed * 7u + (uint32_t)i) > 0.64f ? 1.0f : 0.12f);
                f32 cx = base_x + wave + side_dread * v * 28.0f + jit;
                f32 x = cx + su * half_w * (0.40f + 0.85f * v);
                for (k = 0; k < NVOICE; k++) {
                    if (haunt_va[k] > 0.05f) {
                        f32 dxv = x - haunt_vx[k];
                        if (absf(dxv) < 36.0f) {
                            f32 push = (1.0f - absf(dxv) / 36.0f);
                            x += (dxv >= 0.0f ? 1.0f : -1.0f) * push * 10.0f * haunt_va[k] * v;
                        }
                    }
                }
                if (tear_p > 0.05f && hsh(haunt_shiver_seed + (uint32_t)(i * 19 + j)) > 0.85f)
                    x += (hsh(haunt_shiver_seed + (uint32_t)i * 41u) - 0.5f) * 26.0f * tear_p;
                if (void_pull > 0.01f) {
                    f32 w = void_pull * v * v;
                    f32 rx = x + (120.0f - x) * w - 120.0f;
                    f32 ry = y + (70.0f - y) * w - 70.0f;
                    f32 c = cos_turns(0.14f * w), sn = sin_turns(0.14f * w);
                    x = 120.0f + rx * c - ry * sn;
                    y = 70.0f + ry * c + rx * sn;
                }
                haunt_pts[2 * i] = x;
                haunt_pts[2 * i + 1] = y;
            }
            g_poly(haunt_pts, 25, 0, s == 0 || s == 3 ? 1.35f : 2.6f, sat(sa));
        }
    }
}

static APART void haunt_wraith(const Vis *vis, f32 ph, f32 water_y, f32 beat_p, int algo)
{
    f32 dread = vis->k[1];
    f32 cx = 120.0f + 8.0f * sin_turns(ph * 0.5f);
    f32 top_y = 24.0f - 8.0f * dread + 4.0f * sin_turns(ph);
    f32 cowl_w = 48.0f + 16.0f * dread + 8.0f * haunt_lev;
    int i, s;

    /* Silky curved hooded silhouette (continuous at u=0) */
    for (i = 0; i <= 40; i++) {
        f32 u = (f32)i / 40.0f * 2.0f - 1.0f;
        f32 au = absf(u);
        f32 arch = au * au * 0.65f + au * 0.35f * au;
        f32 y = top_y + (water_y + 12.0f - top_y) * arch;
        f32 spread = u * cowl_w * (0.72f + 0.62f * au);
        f32 sw = 10.0f * au * au * sin_turns(ph - au * 0.4f);
        haunt_pts[2 * i] = cx + spread + sw;
        haunt_pts[2 * i + 1] = y + 2.5f * sin_turns(u * 2.0f + ph);
    }

    g_mode(G_PAINT);
    g_ellipse(cx, top_y + 40.0f, cowl_w * 0.44f, 38.0f, 0.0f, 0.0f);
    g_mode(G_ADD);
    g_glow(cx, top_y + 38.0f, 54.0f + 20.0f * haunt_lev, 0.14f + 0.18f * haunt_lev);
    g_mode(G_MAX);

    g_poly(haunt_pts, 41, 0, 2.3f, 0.88f + 0.12f * haunt_lev);
    g_arc(cx, top_y + 30.0f, cowl_w * 0.64f, 0.56f, 0.94f, 1.8f, 0.78f);

    /* Inner spectral drapes descending inside the hood */
    for (s = -1; s <= 1; s += 2) {
        f32 dr[2 * 13];
        for (i = 0; i <= 12; i++) {
            f32 v = (f32)i / 12.0f;
            dr[2 * i] = cx + (f32)s * (18.0f + v * 36.0f) + 7.0f * v * sin_turns(ph + v * 0.7f + (f32)s * 0.2f);
            dr[2 * i + 1] = top_y + 64.0f + v * maxf(8.0f, water_y - top_y - 54.0f);
        }
        g_poly(dr, 13, 0, 1.4f, 0.35f + 0.35f * haunt_lev);
    }

    /* Hollow Glowing Spectral Eyes Emerging on Chord Swell */
    if (haunt_eye_open > 0.10f) {
        f32 eo = haunt_eye_open;
        f32 ey = top_y + 40.0f;
        f32 look = 5.0f * sin_turns(ph * 0.5f);
        int pairs = (haunt_lev > 0.55f || dread > 0.55f || algo == 4) ? 3 : 1;
        int p;

        for (p = 0; p < pairs; p++) {
            f32 pcx = p == 0 ? cx : (p == 1 ? 40.0f : 200.0f);
            f32 pcy = p == 0 ? ey : 108.0f + (f32)(p - 1) * 14.0f;
            f32 sep = p == 0 ? 15.5f : 10.0f;
            f32 ew = p == 0 ? 11.5f : 7.0f;
            f32 eh = (p == 0 ? 7.5f : 4.5f) * eo;
            f32 pa = p == 0 ? eo : eo * sat((haunt_lev - 0.25f) * 1.8f + (algo == 4 ? 0.35f : 0.0f)) * 0.68f;
            if (pa < 0.04f) continue;

            for (i = -1; i <= 1; i += 2) {
                f32 ex = pcx + (f32)i * sep;
                f32 slant = (f32)i * (p == 0 ? 3.5f : 2.0f);
                g_mode(G_ADD);
                g_glow(ex, pcy, p == 0 ? 22.0f : 13.0f, 0.55f * pa);
                g_mode(G_MAX);
                g_line(ex - ew, pcy - slant * 0.5f, ex + ew, pcy + slant * 0.5f, 1.4f, pa * 0.9f);
                g_ellipse(ex, pcy, ew, eh, 1.3f, pa);
                g_disc(ex + look * 0.35f, pcy, 2.2f + 1.2f * beat_p, pa);
            }
        }
    }
}

static SMALL void haunt_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 fog = vis->k[0], depth = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 algo_a = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 ph = t * 0.4166667f;
    f32 water_y = 224.0f - 44.0f * depth;
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    int i, j;

    if (vis->fresh) {
        haunt_seen = vis->notes;
        haunt_lev = haunt_eye_open = haunt_flick = tri_t = eyes = 0.0f;
        eyes_done = 0;
        haunt_shiver_seed = 1u;
        for (i = 0; i < NVOICE; i++) {
            haunt_vx[i] = 120.0f;
            haunt_va[i] = haunt_vtoll[i] = 0.0f;
            haunt_vseen[i] = vis->v[i].serial;
        }
    }
    haunt_lev += (sat(vis->level * 2.2f) - haunt_lev) * minf(1.0f, dt * 5.5f);
    if (vis->notes != haunt_seen)
        haunt_seen = vis->notes;
    haunt_eye_open += ((0.06f + 0.94f * sat(haunt_lev * 1.4f)) - haunt_eye_open) * minf(1.0f, dt * 4.5f);

    haunt_flick += dt;
    if (haunt_flick > 0.05f) {
        haunt_flick = 0.0f;
        haunt_shiver_seed = vis->rng ? (rng_next(vis->rng) | 1u) : (haunt_shiver_seed * 1664525u + 1013904223u);
    }

    for (i = 0; i < NVOICE; i++) {
        const VVoice *v = &vis->v[i];
        f32 want = v->on ? v->env : 0.0f;
        if (v->serial != haunt_vseen[i]) {
            haunt_vseen[i] = v->serial;
            haunt_vtoll[i] = 1.0f;
            if (haunt_va[i] < 0.05f)
                haunt_vx[i] = key_x(v->pitch);
        }
        if (v->on)
            haunt_vx[i] += (key_x(v->pitch) - haunt_vx[i]) * minf(1.0f, dt * 4.0f);
        haunt_va[i] += (want - haunt_va[i]) * minf(1.0f, dt * (want > haunt_va[i] ? 7.0f : 2.0f));
        haunt_vtoll[i] = maxf(0.0f, haunt_vtoll[i] - dt * 0.9f);
    }

    haunt_algo_bg(vis, ph, water_y, algo_a, algo);
    haunt_veils(vis, ph, water_y, algo_a, algo);
    haunt_wraith(vis, ph, water_y, beat_p, algo);

    /* 4. DEPTH Rising Black Water & Reflections */
    g_mode(G_PAINT);
    g_rect(-2.0f, water_y, 244.0f, 244.0f - water_y, 0.0f);
    g_mode(G_MAX);
    g_line(0.0f, water_y, 240.0f, water_y, 1.3f, 0.45f + 0.25f * haunt_lev);
    for (j = 0; j < 6; j++) {
        f32 ry = water_y + 5.0f + (f32)j * 6.5f;
        f32 rw = (28.0f + 18.0f * (f32)j) * (0.65f + 0.55f * haunt_lev);
        f32 rx = 120.0f + 12.0f * sin_turns(ph + (f32)j * 0.2f);
        if (ry < 238.0f)
            g_beam(rx - rw, ry, rx + rw, ry, 2.2f, 2.2f, 0.0f, (0.48f - 0.06f * (f32)j) * (0.4f + 0.6f * haunt_lev), 1.0f);
    }
    for (i = 0; i < NVOICE; i++) {
        if (haunt_va[i] > 0.08f) {
            f32 ry = water_y + 6.0f + (f32)(i & 3) * 5.0f;
            f32 rw = 10.0f + 10.0f * haunt_va[i];
            if (ry < 238.0f)
                g_beam(haunt_vx[i] - rw, ry, haunt_vx[i] + rw, ry, 1.8f, 1.8f, 0.0f, 0.35f * haunt_va[i], 1.0f);
        }
    }

    /* FOG mist drifting across */
    if (fog > 0.04f) {
        for (i = 0; i < 4; i++) {
            f32 fy = 38.0f + (f32)i * 42.0f + 8.0f * sin_turns(ph * 0.5f + (f32)i * 0.3f);
            f32 fx = fractf(hsh((uint32_t)i + 711u) + ph * (0.25f + 0.25f * (f32)(i & 1))) * 340.0f - 100.0f;
            g_mode(G_PAINT);
            g_beam(fx, fy, fx + 120.0f, fy, 12.0f + 10.0f * fog, 12.0f + 10.0f * fog, 0.72f * fog, 0.72f * fog, 1.0f);
            g_mode(G_ADD);
            g_beam(fx + 10.0f, fy, fx + 110.0f, fy, 4.0f, 4.0f, 0.18f * fog, 0.18f * fog, 1.0f);
        }
        g_mode(G_MAX);
    }

    /* Hidden tritone monster eyes (CUE_HAUNT) */
    eyes_run(vis);
}

const InstDef inst_haunt = {
    "HAUNT",
    {150, 255, 214},
    {"FOG", "DREAD", "SHIVER", "DEPTH"},
    {"SEANCE", "CRYPT", "WRAITH", "STATIC", "CHOIR", "BELLS", "DEEP", "VOID"},
    {{35, 30, 20, 30}, 0, {64, 60, 85, 80}, {5, 12, 22, 2}, {34, 6, 78, 42}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    haunt_block, haunt_note, haunt_render, 0, haunt_draw,
};
