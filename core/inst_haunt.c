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

static SMALL void haunt_block(const Blk *b)
{
    H.algo = iclamp(b->algo, 0, NALGO - 1);
    H.fog = b->k[0];
    H.dread = b->k[1];
    H.shiver = b->k[2];
    H.depth = b->k[3];
    hum_ph = fractf(hum_ph + 50.0f * b->step);
    H.hum = hum_ph < 0.5f ? 1.0f : 0.35f;
}

static SMALL void haunt_note(Voice *v, const Blk *b)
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
}

static void haunt_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf fw, f2;
    int algo = H.algo, i;
    f32 dt = (f32)n * b->isr, pitch = v->pitch + b->bend, f, d0, d1, d2, d3, amp, shadow = H.dread * H.dread * 0.55f;
    f32 wind = H.fog * H.fog * 5.0f, wf, wq = 9.0f, sub = H.depth * 0.8f, lpk, swell, vib = 0.0f, tone = 1.0f, up = 0.0f, det;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3], lp = v->s[6], fbk = v->s[12], dc = v->s[7];
    f32 d_ens = 0.0f, d_hi = 0.0f, hi_g = 0.0f, th_env = 0.0f, sub_env = 0.0f;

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
    case 1: pitch -= 12.0f; det += 0.14f; wq = 2.5f; sub = H.depth * 0.6f; break;    /* FOGHORN: -12 st industrial brassy growl */
    case 2: pitch -= 0.8f * exp2fx(-v->age * 1.1f); vib = 0.3f * sat(v->age * 0.6f); break;   /* WRAITH */
    case 3: tone = 0.12f; wind = wind * 1.5f + 1.6f; wq = 24.0f; amp *= H.hum; break; /* STATIC */
    case 4: tone = 0.0f; wind *= 0.5f; break;                                         /* CHOIR */
    case 5: amp *= sat(v->age * 1.8f); wind *= 0.45f; break;                          /* BOWED: slow-attack dark cello/string ensemble */
    case 6: pitch -= 24.0f; det = 0.18f + 0.65f * H.dread; sub += 0.4f; amp *= 0.76f; break;   /* ABYSS: -24 st Reese sub drone */
    case 7:                                                                           /* VOID: backward swell + octave shimmer */
        v->s[13] = fractf(v->s[13] + 0.62f * dt);
        amp *= 0.12f + v->s[13] * v->s[13] * 1.5f;
        up = 0.35f * v->s[13];
        break;
    case 8:                                                                           /* IMPACT: cinematic sub-drop & thunder transient */
        pitch -= 24.0f * (1.0f - exp2fx(-v->age * (4.5f + 4.0f * H.shiver))) - 7.0f * exp2fx(-v->age * 40.0f);
        amp *= sat(v->age * 600.0f);
        sub *= 0.6f;
        break;
    }
    pitch += vib * tsin(v->ph[5]);
    f = mtof(pitch);
    d0 = minf(f * b->isr, 0.4f);
    d1 = minf(d0 * exp2fx(det * (1.0f / 12.0f)), 0.45f);
    d2 = minf(d0 * (up > 0.0f ? 2.0f : 1.0595f), 0.45f);                              /* the shadow: a semitone up */
    d3 = (algo == 6 || algo == 8 || (algo == 1 && f < 55.0f)) ? d0 : d0 * 0.5f;       /* (sub-safe at -24 st) */
    wf = algo == 1 ? f * 1.8f : (algo == 3 ? f * 4.0f : f * (2.5f + 1.5f * swell));
    svf_set(&fw, minf(wf, 9000.0f), wq, b->isr);
    lpk = onepole_k(1.0f / (H1_TAU * (7000.0f * exp2fx(-H.depth * 3.8f))), b->sr);

    if (algo == 4) {                             /* CHOIR: two formants, sliding between OO and AH */
        f32 m = 0.5f + 0.5f * tsin(v->ph[4] + v->r1);   /* (a whole turn a swell: 0.7 of one jumped back at its end) */
        svf_set(&fw, lerpf(320.0f, 720.0f, m), 9.0f, b->isr);
        svf_set(&f2, lerpf(820.0f, 1150.0f, m), 10.0f, b->isr);
    } else if (algo == 1) {
        svf_set(&f2, clampf(f * (1.8f + 2.8f * sat(v->age * 4.0f) + 2.0f * H.fog), 90.0f, 3600.0f), 2.0f, b->isr);
    } else if (algo == 5) {
        d_ens = minf(d0 * exp2fx((-0.09f - 0.35f * H.dread) * (1.0f / 12.0f)), 0.45f);
        svf_set(&f2, clampf(f * (2.6f + 1.4f * swell) * (1.0f - 0.45f * H.depth), 180.0f, 4500.0f), 1.15f, b->isr);
    } else if (algo == 6) {
        svf_set(&f2, clampf(f * (2.2f + 2.4f * swell + 2.0f * H.fog), 80.0f, 1800.0f), 1.6f, b->isr);
    } else if (algo == 8) {
        th_env = exp2fx(-v->age * (2.6f - 1.4f * H.fog));
        sub_env = 0.22f + 0.78f * exp2fx(-v->age * 1.4f);
        svf_set(&f2, clampf(160.0f + 2000.0f * exp2fx(-v->age * 6.5f) + 800.0f * H.fog, 110.0f, 5500.0f), 1.8f, b->isr);
    } else {
        if (algo == 7) {
            d_hi = minf(d0 * 4.0f, 0.45f);
            hi_g = sat((0.43f - d0 * 4.0f) * 16.0f);
        }
        svf_set(&f2, 1000.0f, 1.0f, b->isr);
    }

    for (i = 0; i < n; i++) {
        f32 x, nz = noise_s(&v->u[0]), lo, bp;
        switch (algo) {
        default: x = tsin(p0) + 0.8f * tsin(p1); break;
        case 1: {                                /* FOGHORN: industrial -12 st brassy growl */
            f32 horn = saw_bl(p0, d0) * 0.55f + saw_bl(p1, d1) * 0.55f + 0.35f * pulse_bl(p0, d0, 0.25f);
            SVF_TICK(f2, &v->s[10], horn, lo, bp);
            x = softclip((lo + 0.3f * bp) * (1.8f + 1.4f * H.dread)) * 1.45f;
            break;
        }
        case 2: fbk = tsin(p0 + 0.19f * fbk); x = 1.3f * fbk + 0.4f * tsin(p1); break;
        case 5: {                                /* BOWED: 3-osc detuned dark cello/string ensemble */
            f32 bow;
            v->s[8] += d_ens; if (v->s[8] >= 1.0f) v->s[8] -= 1.0f;
            bow = 0.42f * (saw_bl(p0, d0) * 0.55f + pulse_bl(p0, d0, 0.32f) * 0.45f)
                + 0.42f * (saw_bl(p1, d1) * 0.55f + pulse_bl(p1, d1, 0.64f) * 0.45f)
                + 0.40f * (saw_bl(v->s[8], d_ens) * 0.55f + pulse_bl(v->s[8], d_ens, 0.48f) * 0.45f)
                + 0.14f * nz * exp2fx(-v->age * 5.0f);
            SVF_TICK(f2, &v->s[10], bow, lo, bp);
            x = lo * 1.55f + bp * 0.25f;
            break;
        }
        case 6: {                                /* ABYSS: -24 st Reese-modulated sub drone w/ sub-safe saturation */
            f32 r_raw = 0.5f * (saw_bl(p0, d0) + saw_bl(p1, d1));
            SVF_TICK(f2, &v->s[10], r_raw, lo, bp);
            (void)bp;
            x = 0.8f * tsin(p0) + 0.35f * tsin(p0 + 0.25f * swell * tsin(p1)) + softclip(lo * (1.8f + 1.4f * H.dread)) * 0.65f;
            break;
        }
        case 8: {                                /* IMPACT: sub-drop + thunder burst */
            f32 th, sub_b;
            v->s[8] += (rng_f(&v->u[0]) - v->s[8]) * 0.08f;
            SVF_TICK(f2, &v->s[10], nz, lo, bp);
            th = (bp * 0.85f + lo * 0.55f) * (0.4f + 1.1f * v->s[8]) * th_env;
            sub_b = softclip((tsin(p0) * 1.1f + 0.45f * saw_bl(p1, minf(d0 * 1.008f, 0.45f))) * (1.4f + 1.2f * H.dread)) * sub_env;
            x = (sub_b + th * 1.35f) * 1.35f;
            break;
        }
        }
        x = x * tone * 0.5f + shadow * 0.5f * tsin(p2) + up * tsin(p2);
        if (algo == 7) {
            v->s[8] += d_hi; if (v->s[8] >= 1.0f) v->s[8] -= 1.0f;
            x += (0.16f + 0.24f * v->s[13]) * (0.45f * hi_g * tsin(v->s[8]) + 0.2f * tsin(p2 * 1.5f));
        }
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

/* (hidden) hold a tritone, bare, the interval they would not have in a church: parts the wraith's shroud into
 * 666 Static with inverted pentagrams, CRT snow, and jagged VHS scanline fractures. */
static f32 tri_t, eyes;
static int eyes_done;

static APART void haunt_scanline_tear(int y0, int hgt, f32 max_shift, uint32_t seed)
{
    int y;
    for (y = y0; y < y0 + hgt; y++) {
        uint8_t *row;
        f32 u;
        int sh, x;
        if ((unsigned)y >= FB_H)
            continue;
        if (((y - y0) & 3) == 0)
            G_POLL();
        row = &g_fb[y * FB_W];
        u = (f32)(y - y0) / (f32)imax(1, hgt);
        sh = (int)(max_shift * sin_turns(u * 0.5f))
           + (int)(max_shift * 0.45f * (hsh((uint32_t)y * 17u + seed) - 0.5f));
        if (sh > 0 && sh < FB_W) {
            for (x = FB_W - 1; x >= sh; x--)
                row[x] = row[x - sh];
            for (x = 0; x < sh; x++)
                row[x] = 0;
        } else if (sh < 0 && -sh < FB_W) {
            for (x = 0; x < FB_W + sh; x++)
                row[x] = row[x - sh];
            for (x = FB_W + sh; x < FB_W; x++)
                row[x] = 0;
        }
    }
}

static APART void draw_inverted_pentagram(f32 cx, f32 cy, f32 r, f32 w, f32 a, f32 rot)
{
    f32 px[5], py[5];
    int i;
    for (i = 0; i < 5; i++) {
        f32 th = 0.25f + rot + (f32)i * 0.2f;
        px[i] = cx + r * cos_turns(th);
        py[i] = cy + r * sin_turns(th);
    }
    g_ring(cx, cy, r * 1.04f, w * 0.9f, a * 0.9f);
    g_ring(cx, cy, r * 1.15f, maxf(1.0f, w * 0.55f), a * 0.55f);
    for (i = 0; i < 5; i++) {
        int j = (i + 2) % 5;
        g_line(px[i], py[i], px[j], py[j], w, a);
    }
}

static APART void eyes_step(const Vis *vis, f32 *tear_out, f32 *static_out, uint32_t *f20_out)
{
    int i, held = 0, n0 = 0, n1 = 0;
    f32 tear = 0.0f, static_e = 0.0f;
    uint32_t f20 = 0u;

    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].on && vis->v[i].gate && !vis->v[i].seq) {
            n1 = n0;
            n0 = vis->v[i].note;
            held++;
        }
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

    if (eyes > 0.0f) {
        eyes -= vis->dt * 0.24f;
        if (eyes <= 0.0f) {
            eyes = 0.0f;
        } else {
            f32 u = 1.0f - eyes;
            if (u < 0.14f)
                tear = smooth01(u / 0.14f);
            else if (u < 0.84f)
                tear = 1.0f;
            else
                tear = 1.0f - smooth01((u - 0.84f) / 0.16f);
            f20 = (uint32_t)(u * 83.333f);
            static_e = tear * (0.72f + 0.28f * sin_turns((f32)f20 * 0.35f));
        }
    }
    *tear_out = tear;
    *static_out = static_e;
    *f20_out = f20;
}

static APART void haunt_static_666(f32 tear, f32 static_e, uint32_t f20)
{
    uint32_t sd = f20 * 997u + 41u;
    int strobe_inv = (tear > 0.75f) && (f20 == 14u || f20 == 24u || f20 == 34u || f20 == 44u || f20 == 54u || f20 == 64u);
    int show_sigil = ((f20 % 4u) >= 2u);
    f32 rift_w = 18.0f + 92.0f * tear;
    int i, k, n_snow = (int)(70.0f * static_e);

    if (static_e <= 0.05f)
        return;

    /* Violent CRT static snow bursts across the torn central void */
    g_mode(G_PAINT);
    g_rect(120.0f - rift_w * 0.52f, 14.0f, rift_w * 1.04f, 178.0f, 0.0f);
    g_mode(G_MAX);
    for (i = 0; i < n_snow; i++) {
        f32 rx = 120.0f + (hsh(sd + (uint32_t)i * 7u) - 0.5f) * (rift_w * 1.35f + 55.0f);
        f32 ry = 8.0f + hsh(sd + (uint32_t)i * 13u) * 206.0f;
        f32 rw = 4.0f + hsh(sd + (uint32_t)i * 23u) * 44.0f;
        f32 rh = (i % 7 == 0) ? (2.5f + 4.5f * hsh(sd + (uint32_t)i)) : 1.1f;
        g_rect(rx - rw * 0.5f, ry, rw, rh, (0.35f + 0.65f * hsh(sd + (uint32_t)i * 31u)) * static_e);
    }

    if (strobe_inv) {
        /* Brutalist inverted strobe slab with black 666 + inverted sigil carved out */
        g_mode(G_MAX);
        g_rect(26.0f, 38.0f, 188.0f, 146.0f, 0.94f);
        g_mode(G_PAINT);
        draw_inverted_pentagram(120.0f, 111.0f, 62.0f, 2.8f, 0.0f, 0.0f);
        g_text(120.0f, 76.0f, "666", 62.0f, 6.0f, 0.0f, 1);
        g_mode(G_MAX);
    } else {
        if (show_sigil || f20 > 18u) {
            f32 sa = sat(static_e * 1.15f) * (show_sigil ? 0.96f : 0.45f);
            f32 rot = 0.015f * (hsh(sd + 5u) - 0.5f);
            int s;
            g_mode(G_ADD);
            g_glow(120.0f, 108.0f, 76.0f, 0.34f * sa);
            g_mode(G_MAX);
            draw_inverted_pentagram(120.0f, 108.0f, 54.0f, 2.2f, sa, rot);
            for (s = -1; s <= 1; s += 2) {
                f32 cx = 120.0f + (f32)s * 74.0f, cy = 104.0f;
                g_line(cx, cy - 20.0f, cx, cy + 20.0f, 2.0f, sa * 0.85f);
                g_line(cx - 11.0f, cy + 8.0f, cx + 11.0f, cy + 8.0f, 2.0f, sa * 0.85f);
            }
        }
        if (!show_sigil || (f20 & 1u)) {
            f32 bx = 120.0f + (hsh(sd + 11u) - 0.5f) * 6.0f;
            f32 by = 78.0f + (hsh(sd + 19u) - 0.5f) * 4.0f;
            g_mode(G_PAINT);
            g_rect(bx - 64.0f, by - 8.0f, 128.0f, 70.0f, 0.0f);
            g_mode(G_ADD);
            g_glow(bx, by + 26.0f, 58.0f, 0.35f * static_e);
            g_mode(G_MAX);
            g_rect(bx - 62.0f, by - 6.0f, 124.0f, 66.0f, 0.16f);
            g_text(bx + 4.0f, by + 2.0f, "666", 54.0f, 2.2f, 0.42f * static_e, 1);
            g_text(bx, by, "666", 54.0f, 5.2f, 1.0f, 1);
        }
    }

    /* Jagged VHS scanline fractures across the framebuffer */
    g_origin(0.0f, 0.0f);
    for (k = 0; k < 5; k++) {
        int y0 = (int)(hsh(sd + (uint32_t)k * 59u) * 224.0f);
        int h = 4 + (int)(hsh(sd + (uint32_t)k * 67u) * 14.0f);
        f32 sh = (hsh(sd + (uint32_t)k * 73u) - 0.5f) * 48.0f * static_e;
        haunt_scanline_tear(y0, h, sh, sd + (uint32_t)k * 101u);
        g_mode(G_MAX);
        g_line(0.0f, (f32)y0, 240.0f, (f32)y0, 1.1f, 0.52f * static_e);
    }
}

static APART void haunt_algo_bg(const Vis *vis, f32 ph, f32 water_y, f32 algo_a, int algo, f32 shroud_part)
{
    f32 t = vis->t, dread = vis->k[1];
    int i;
    switch (algo) {
    default:                                     /* WRAITH: thin moon & wandering wisp */
        g_disc(198.0f + shroud_part * 18.0f, 34.0f, 12.0f, 0.45f * algo_a);
        g_mode(G_PAINT);
        g_disc(193.0f + shroud_part * 18.0f, 31.0f, 11.2f, 0.0f);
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
            f32 shift = (i == 0 ? -1.0f : (i == 2 ? 1.0f : 0.0f)) * shroud_part * 22.0f;
            f32 a = (0.16f + 0.08f * sin_turns(ph + (f32)i * 0.3f)) * algo_a * (1.0f - 0.45f * shroud_part);
            g_line(cx + shift - w, water_y, cx + shift - w, 92.0f, 1.2f, a);
            g_line(cx + shift + w, water_y, cx + shift + w, 92.0f, 1.2f, a);
            g_arc(cx + shift + w * 0.62f, 92.0f, w * 1.62f, 0.5f, 0.672f, 1.2f, a);
            g_arc(cx + shift - w * 0.62f, 92.0f, w * 1.62f, -0.172f, 0.0f, 1.2f, a);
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

static APART void haunt_veils(const Vis *vis, f32 ph, f32 water_y, f32 algo_a, int algo,
                              f32 shroud_part, f32 extra_tear, f32 tear_amt)
{
    f32 dread = lerpf(vis->k[1], maxf(vis->k[1], 0.88f), tear_amt);
    f32 shiver = lerpf(vis->k[2], maxf(vis->k[2], 0.96f), tear_amt);
    f32 void_pull = algo == 7 ? algo_a * (0.45f + 0.25f * haunt_lev) : 0.0f;
    f32 tear_p = algo == 3 ? (0.4f + 0.6f * shiver) * algo_a : 0.0f;
    int i, j, s, k;

    /* 1. Gossamer Edge-to-Edge Flowing Phase-Shifted Veil Ribbons (4 strands per veil!) */
    for (j = 0; j < 6; j++) {
        f32 u = (f32)j / 5.0f;
        f32 side_sign = u < 0.5f ? -1.0f : 1.0f;
        f32 base_x = 16.0f + u * 208.0f + side_sign * shroud_part * 56.0f;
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
                f32 jit = (shiver + extra_tear * 0.8f) * 6.5f * (hsh(haunt_shiver_seed * 13u + (uint32_t)(j * 31 + i)) - 0.5f)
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
                if ((tear_p > 0.05f || extra_tear > 0.04f) && hsh(haunt_shiver_seed + (uint32_t)(i * 19 + j)) > 0.78f)
                    x += (hsh(haunt_shiver_seed + (uint32_t)i * 41u) - 0.5f) * maxf(26.0f * tear_p, 34.0f * extra_tear);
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

static APART void haunt_wraith(const Vis *vis, f32 ph, f32 water_y, f32 beat_p, int algo,
                               f32 shroud_part, f32 extra_tear, f32 eye_suppress)
{
    f32 dread = lerpf(vis->k[1], maxf(vis->k[1], 0.88f), eye_suppress);
    f32 cx = 120.0f + 6.0f * sin_turns(ph * 0.5f);
    f32 top_y = 8.0f - 4.0f * dread + 3.0f * sin_turns(ph);
    f32 bot_y = maxf(water_y + 18.0f, 238.0f);
    f32 cowl_w = 88.0f + 16.0f * dread + 8.0f * haunt_lev;
    f32 split = shroud_part * 62.0f;
    int i, s, r;

    /* Cathedral Wraith: towering full-frame gothic pointed-arch shroud & spectral ribs */
    if (split < 2.0f) {
        /* 1. Outer gothic cathedral-arch mantle reaching screen edges (x=4..236, y=8..238) */
        for (i = 0; i <= 40; i++) {
            f32 u = (f32)i / 40.0f * 2.0f - 1.0f;
            f32 au = absf(u);
            f32 arch = au * (0.34f + 0.66f * au);
            f32 y = top_y + (bot_y - top_y) * arch;
            f32 flare = 0.62f + 0.68f * au + 0.12f * sin_turns(au * 2.5f - ph * 0.7f);
            f32 spread = u * cowl_w * flare;
            f32 sw = (11.0f + 6.0f * dread) * au * au * sin_turns(ph - au * 0.45f);
            haunt_pts[2 * i] = cx + spread + sw;
            haunt_pts[2 * i + 1] = y + 3.0f * sin_turns(u * 2.5f + ph);
        }

        /* Dark hollowed cowl interior + spectral backlight halo */
        g_mode(G_PAINT);
        g_ellipse(cx, top_y + 52.0f, 34.0f + 6.0f * dread, 42.0f, 0.0f, 0.0f);
        g_mode(G_ADD);
        g_glow(cx, top_y + 48.0f, 68.0f + 24.0f * haunt_lev, 0.16f + 0.22f * haunt_lev);
        g_mode(G_MAX);

        /* Primary towering outer cowl silhouette */
        g_poly(haunt_pts, 41, 0, 2.4f, 0.90f + 0.10f * haunt_lev);

        /* 2. Sharp cathedral-arch vector ribs fanning edge-to-edge */
        for (r = 0; r < 3; r++) {
            f32 rf = (f32)(r + 1) / 4.0f;
            f32 rib_w = cowl_w * (0.44f + 0.28f * (f32)r);
            f32 rib_top = top_y + 6.0f + (f32)r * 7.0f;
            f32 rib_a = (0.72f - 0.15f * (f32)r) * (0.68f + 0.32f * haunt_lev);
            for (i = 0; i <= 32; i++) {
                f32 u = (f32)i / 32.0f * 2.0f - 1.0f;
                f32 au = absf(u);
                f32 arch = au * (0.40f + 0.60f * au);
                f32 y = rib_top + (bot_y - rib_top) * arch;
                f32 spread = u * rib_w * (0.70f + 0.56f * au);
                f32 sw = (8.0f + 5.0f * rf) * au * au * sin_turns(ph * 0.9f - au * 0.5f + rf * 0.18f);
                haunt_pts[2 * i] = cx + spread + sw;
                haunt_pts[2 * i + 1] = y + 2.0f * sin_turns(u * 2.0f + ph + rf);
            }
            g_poly(haunt_pts, 33, 0, r == 0 ? 1.8f : 1.3f, sat(rib_a));
        }

        /* 3. Pointed gothic brow crown framing the central face */
        g_arc(cx, top_y + 44.0f, 36.0f + 6.0f * dread, 0.55f, 0.95f, 1.9f, 0.82f + 0.14f * haunt_lev);
        g_line(cx - 26.0f, top_y + 22.0f, cx, top_y + 2.0f, 1.7f, 0.84f);
        g_line(cx + 26.0f, top_y + 22.0f, cx, top_y + 2.0f, 1.7f, 0.84f);

        /* 4. Edge-reaching ectoplasm wisps & tattered outer tendrils */
        for (s = -1; s <= 1; s += 2) {
            for (r = 0; r < 3; r++) {
                f32 wp[2 * 11];
                f32 y0 = top_y + 52.0f + (f32)r * 44.0f;
                f32 x0 = cx + (f32)s * (46.0f + (f32)r * 22.0f);
                f32 x1 = (s < 0) ? 2.0f : 238.0f;
                f32 wa = (0.34f + 0.42f * haunt_lev + 0.16f * beat_p) * (1.0f - 0.18f * (f32)r);
                for (i = 0; i <= 10; i++) {
                    f32 v = (f32)i / 10.0f;
                    wp[2 * i] = lerpf(x0, x1, v);
                    wp[2 * i + 1] = y0 + v * (36.0f + 18.0f * (f32)r)
                                  + (9.0f + 5.0f * dread) * v * sin_turns(ph * 1.1f + v * 0.85f + (f32)r * 0.27f + (f32)s * 0.15f);
                }
                g_poly(wp, 11, 0, 1.25f, sat(wa));
            }
        }
    } else {
        int side;
        for (side = -1; side <= 1; side += 2) {
            f32 lpts[2 * 21];
            for (i = 0; i <= 20; i++) {
                f32 v = (f32)i / 20.0f;
                f32 u = (f32)side * v;
                f32 arch = v * (0.34f + 0.66f * v);
                f32 y = top_y + (bot_y - top_y) * arch;
                f32 spread = u * cowl_w * (0.62f + 0.68f * v) + (f32)side * split;
                f32 sw = 11.0f * v * v * sin_turns(ph - v * 0.45f);
                f32 jag = extra_tear * 12.0f * (hsh(haunt_shiver_seed + (uint32_t)(i * 13 + (side > 0 ? 7 : 0))) - 0.5f) * (1.0f - v * 0.5f);
                lpts[2 * i] = cx + spread + sw + jag;
                lpts[2 * i + 1] = y + 3.0f * sin_turns(u * 2.5f + ph);
            }
            g_mode(G_MAX);
            g_poly(lpts, 21, 0, 2.3f, 0.86f);
            if (extra_tear > 0.08f) {
                int f;
                for (f = 0; f < 5; f++) {
                    int idx = 2 + f * 3;
                    f32 fx0 = lpts[2 * idx], fy0 = lpts[2 * idx + 1];
                    f32 flen = (10.0f + 22.0f * hsh(haunt_shiver_seed + (uint32_t)(f * 17 + side))) * extra_tear;
                    g_line(fx0, fy0, fx0 - (f32)side * flen, fy0 + (hsh((uint32_t)f + haunt_shiver_seed) - 0.5f) * 8.0f,
                           1.2f, 0.62f * extra_tear);
                }
            }
        }
    }

    /* Inner spectral cathedral drapes descending inside the hood */
    for (s = -1; s <= 1; s += 2) {
        f32 dr[2 * 13];
        for (i = 0; i <= 12; i++) {
            f32 v = (f32)i / 12.0f;
            dr[2 * i] = cx + (f32)s * (22.0f + v * 58.0f + split * 0.92f) + 8.0f * v * sin_turns(ph + v * 0.7f + (f32)s * 0.2f);
            dr[2 * i + 1] = top_y + 74.0f + v * maxf(12.0f, bot_y - top_y - 74.0f);
        }
        g_poly(dr, 13, 0, 1.5f, (0.40f + 0.38f * haunt_lev) * (1.0f - 0.35f * shroud_part));
    }

    /* Hollow Glowing Spectral Eyes Emerging on Chord Swell (suppress as 666 rift takes over) */
    if (haunt_eye_open > 0.10f && eye_suppress < 0.98f) {
        f32 eo = haunt_eye_open;
        f32 ey = top_y + 52.0f;
        f32 look = 5.0f * sin_turns(ph * 0.5f);
        int pairs = (haunt_lev > 0.55f || dread > 0.55f || algo == 4) ? 3 : 1;
        int p;

        for (p = 0; p < pairs; p++) {
            f32 pcx = p == 0 ? cx : (p == 1 ? 38.0f : 202.0f);
            f32 pcy = p == 0 ? ey : 114.0f + (f32)(p - 1) * 14.0f;
            f32 sep = p == 0 ? (15.5f + split * 0.5f) : 10.0f;
            f32 ew = p == 0 ? 11.5f : 7.0f;
            f32 eh = (p == 0 ? 7.5f : 4.5f) * eo;
            f32 pa = (p == 0 ? eo : eo * sat((haunt_lev - 0.25f) * 1.8f + (algo == 4 ? 0.35f : 0.0f)) * 0.68f) * (1.0f - eye_suppress);
            if (pa < 0.04f) continue;

            for (i = -1; i <= 1; i += 2) {
                f32 ex = pcx + (f32)i * sep;
                f32 slant = (f32)i * (p == 0 ? 3.5f : 2.0f);
                g_mode(G_ADD);
                g_glow(ex, pcy, p == 0 ? 24.0f : 14.0f, 0.58f * pa);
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
    f32 tear = 0.0f, static_e = 0.0f, sx = 0.0f, sy = 0.0f;
    uint32_t f20 = 0u;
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
    haunt_eye_open += ((0.28f + 0.72f * sat(haunt_lev * 1.4f)) - haunt_eye_open) * minf(1.0f, dt * 4.5f);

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

    /* Hidden tritone trigger & 666 Static envelope (CUE_HAUNT) */
    eyes_step(vis, &tear, &static_e, &f20);
    if (static_e > 0.1f) {
        uint32_t sd = f20 * 131u + 17u;
        sx = (hsh(sd) - 0.5f) * 9.0f * static_e;
        sy = (hsh(sd + 3u) - 0.5f) * 5.0f * static_e;
    }
    g_origin(sx, sy);

    haunt_algo_bg(vis, ph, water_y, algo_a, algo, tear * 0.82f);
    haunt_veils(vis, ph, water_y, algo_a, algo, tear * 0.82f, static_e, tear);
    haunt_wraith(vis, ph, water_y, beat_p, algo, tear * 0.82f, static_e, tear);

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

    /* 666 Static + Inverted Sigils + VHS scanline fractures */
    haunt_static_666(tear, static_e, f20);
    g_origin(0.0f, 0.0f);
    g_mode(G_MAX);
}

const InstDef inst_haunt = {
    "HAUNT",
    {150, 255, 214},
    {"FOG", "DREAD", "SHIVER", "DEPTH"},
    {"SEANCE", "FOGHORN", "WRAITH PAD", "DEAD RADIO", "HEX CHOIR", "BOWED IRON", "ABYSS SUB", "VOID DRONE", "DOOM HIT"},
    {{35, 30, 20, 30}, 0, {64, 60, 85, 80}, {5, 12, 22, 2}, {34, 6, 78, 42}, {0, 3, 1, 60}, {0, 0, 0}},
    0.3f,
    haunt_block, haunt_note, haunt_render, 0, haunt_draw,
};
