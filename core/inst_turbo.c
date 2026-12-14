/* h1 - TURBO: the eighties, at dusk, at speed. Polysynth saws, an FM electric piano, slap bass,
 * synth brass, all of it a little warped the way an old tape is. The picture is the drive: a road
 * running off to a slatted sun over a wire-mesh world, things going by on both sides, and a car
 * that goes where the tune goes: low notes pull it left, high notes right, and the road bends
 * after it.
 *
 *   K1 CHORUS  the oscillators spread apart             more lanes on the road
 *   K2 TAPE    wow, flutter, a tired machine            the picture tears and slips like a worn tape
 *   K3 GLARE   the filter opens                         the sun grows and burns through its slats
 *   K4 DRIVE   pushed into the red                      the whole world goes by faster
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 chorus, tape, glare, drive, wow, step;
} T;
static f32 wow_ph, flut_ph, step_ph;

static void turbo_block(const Blk *b)
{
    f32 dt = b->step;
    T.algo = b->algo;
    T.chorus = b->k[0];
    T.tape = b->k[1];
    T.glare = b->k[2];
    T.drive = b->k[3];
    wow_ph = fractf(wow_ph + 0.55f * dt);
    flut_ph = fractf(flut_ph + 6.3f * dt);
    T.wow = T.tape * T.tape * (0.55f * tsin(wow_ph) + 0.12f * tsin(flut_ph)) - 0.25f * T.tape * T.tape;
    step_ph = fractf(step_ph + b->bpm * (1.0f / 15.0f) * dt);         /* sixteenths, for the arcade's echo */
    T.step = step_ph;
}

static void turbo_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0]) v->u[0] = 0x7B0B0001u + v->idx * 7919u;
    if (v->env < 0.001f) {
        for (i = 0; i < 4; i++)
            v->ph[i] = fractf(v->r1 * (f32)(i + 1) * 0.37f);
        v->s[0] = v->s[1] = 0.0f;
    }
    v->s[2] = 1.0f;                              /* the pluck of the filter, or of the FM */
    v->s[3] = 0.0f;
}

static void turbo_render(Voice *v, const Blk *b, f32 *out, int n)
{
    Svf fl;
    f32 dt = (f32)n * b->isr, pitch = v->pitch + b->bend + T.wow, f, d0, d1, d2, det = 0.05f + 0.3f * T.chorus, pk = v->s[2];
    f32 cut, q = 1.1f, drive = 1.0f + 5.0f * T.drive * T.drive, comp = 1.0f / (1.0f + 1.6f * T.drive), amp = 1.0f, lo, bp;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], fmi = 0.0f, pw = 0.5f;
    int algo = T.algo, i;

    switch (algo) {
    default: break;
    case 2: pitch -= 12.0f; break;
    case 3: pitch -= 0.5f * exp2fx(-v->age * 18.0f); break;          /* BRASS scoops up into the note */
    case 4: amp = sat(v->age * 3.5f); det *= 1.8f; break;            /* MALL: slow, wide, half asleep */
    case 5:
        v->s[3] = fractf(v->s[3] + 5.4f * dt);
        pitch += 0.22f * tsin(v->s[3]) * sat(v->age * 3.0f - 0.6f);
        pw = 0.5f + 0.38f * tsin(v->s[3] * 0.23f + v->r2);
        break;
    case 6:                                      /* ARCADE: the note comes back on every sixteenth, an octave up, fading */
        amp = 0.45f + 1.1f * exp2fx(-fractf(T.step + 0.001f) * 5.0f) * exp2fx(-v->age * 1.2f);
        if (((int)(v->age * b->bpm * (1.0f / 15.0f))) & 1)
            pitch += 12.0f;
        break;
    }
    f = mtof(pitch);
    d0 = minf(f * b->isr, 0.45f);
    d1 = minf(d0 * exp2fx(det * (1.0f / 12.0f)), 0.45f);
    d2 = minf(d0 * exp2fx(-det * 0.8f * (1.0f / 12.0f)), 0.45f);
    cut = 180.0f * exp2fx(T.glare * 6.2f);
    switch (algo) {
    default: cut *= 1.0f + 5.0f * pk; break;
    case 3: cut *= 0.6f + 5.0f * sat(v->age * 11.0f) * (0.35f + 0.65f * pk); q = 1.5f; break;
    case 4: cut *= 0.55f; break;
    case 5: cut *= 2.0f; q = 2.4f; break;
    case 1: case 2: case 7: cut = 900.0f * exp2fx(T.glare * 4.2f); break;
    }
    svf_set(&fl, minf(cut, 15000.0f), q, b->isr);
    fmi = (algo == 2 ? 0.9f : (algo == 7 ? 0.35f : 0.5f)) * (0.25f + 1.4f * T.glare) * VEL_FM(v);

    for (i = 0; i < n; i++) {
        f32 x;
        switch (algo) {
        default:
        case 0: case 3: case 4:
            x = (saw_bl(p0, d0) + saw_bl(p1, d1) + saw_bl(p2, d2)) * 0.55f;
            break;
        case 1:                                  /* KEYS: a tine (a bright bar that dies fast) on a soft body */
            x = tsin(p0 + fmi * (0.5f + 2.5f * pk) * tsin(p1)) * 0.9f + 0.25f * pk * tsin(p2 + 0.3f * tsin(p1));
            break;
        case 2:                                  /* SLAP: the index snaps shut */
            x = tsin(p0 + fmi * (0.3f + 3.6f * pk * pk) * tsin(p1 + 0.25f * tsin(p1))) * 1.1f;
            break;
        case 5:
            x = pulse_bl(p0, d0, pw) * 0.7f + saw_bl(p1, d1) * 0.45f;
            break;
        case 6:
            x = pulse_bl(p0, d0, 0.5f) * 0.6f + pulse_bl(p1, d1, 0.25f) * 0.4f;
            break;
        case 7:                                  /* NIGHT: a glass bell over a soft saw */
            x = tsin(p0 + fmi * (0.4f + 1.6f * pk) * tsin(p2)) * 0.8f + saw_bl(p1, d1) * 0.3f * sat(v->age * 2.0f);
            break;
        }
        x = softclip(x * drive) * comp;
        SVF_TICK(fl, &v->s[0], x, lo, bp);
        (void)bp;
        out[i] = lo * amp;
        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        if (algo == 1) {                         /* (the piano's modulators: the same pitch, and fourteen times it) */
            p1 += d0; if (p1 >= 1.0f) p1 -= 1.0f;
            p2 += minf(d0 * 14.0f, 0.45f); if (p2 >= 1.0f) p2 -= 1.0f;
        } else if (algo == 2) {
            p1 += d0; if (p1 >= 1.0f) p1 -= 1.0f;
        } else {
            p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
            p2 += algo == 7 ? minf(d0 * 3.5f, 0.45f) : d2; if (p2 >= 1.0f) p2 -= 1.0f;
        }
    }
    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2;
    v->s[2] = pk * (1.0f - onepole_k(algo == 2 ? 0.07f : (algo == 1 ? 0.22f : (algo == 7 ? 0.9f : 0.16f)), b->sr / (f32)n));
}

/* ---- picture ---------------------------------------------------------------------------- */
#define HZ 108.0f
#define DEP 132.0f
#define NPYLON 10

static struct { f32 z; int8_t side; f32 flash; } pylons[NPYLON];
static f32 dist_p, curve, curvev, steer, steerv, bounce, bouncev, squash, squashv;
static f32 ear_back, ear_backv, flash_p, tear_y = 74.0f, stride_ph, prev_beat;
static uint32_t seen_notes, frame_cnt;

static f32 hsh(uint32_t n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return (f32)(n & 0xFFFFu) * (1.0f / 65536.0f);
}

static f32 road_cx(f32 y)
{
    f32 u = (240.0f - y) * (1.0f / (240.0f - HZ));
    return 120.0f + curve * 86.0f * u * u;
}

static f32 road_hw(f32 y)
{
    return 5.0f + (y - HZ) * 0.88f;
}

static void quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, f32 a)
{
    f32 q[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    g_fill(q, 4, a);
}

static void tri(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 a)
{
    f32 p[6] = {x0, y0, x1, y1, x2, y2};
    g_fill(p, 3, a);
}

/* Draw the giant car-sized border-collie / shepherd dog from BEHIND, charging forward into traffic (~108px wide) */
static APART void draw_giant_dog(f32 lev, f32 drive, f32 glare)
{
    f32 cx = 120.0f + steer * 42.0f;
    f32 lean = clampf(steerv * 0.72f + curve * 10.0f, -13.5f, 13.5f);
    f32 sq = clampf(squash, -0.20f, 0.30f);
    /* 10% smaller than ~124px so the dog-car sits cleanly in the highway lane (~108px wide) */
    f32 sy = (1.0f - sq * 0.70f) * 0.90f;
    f32 sx = (1.0f + sq * 0.46f) * 0.90f;
    f32 gy = 228.0f + bounce * 0.32f;
    f32 ear_sweep = clampf(ear_back + drive * 0.45f, 0.0f, 1.0f);
    f32 tail_glow = sat(0.45f + 0.55f * flash_p + 0.35f * lev + 0.20f * glare);
    f32 paw_l = maxf(0.0f, sin_turns(stride_ph)) * (4.5f + 7.5f * drive);
    f32 paw_r = maxf(0.0f, -sin_turns(stride_ph)) * (4.5f + 7.5f * drive);
    f32 hx = cx + lean * 0.85f;
    f32 hy = gy - 69.0f * sy;
    f32 head_tilt = lean * 0.014f;
    int i;

    /* 1. Ground shadow & neon underbody glow beneath the dog-car */
    g_mode(G_ADD);
    g_glow(cx, gy + 1.0f, 64.0f * sx, 0.25f + 0.32f * flash_p + 0.20f * drive);
    g_mode(G_PAINT);
    g_ellipse(cx, gy + 2.0f, 52.0f * sx, 9.5f, 0.0f, 0.0f);

    /* 2. Tall Pointed Ears (REAR VIEW: dark furry backs, flattening back aerodynamically on DRIVE) */
    for (i = -1; i <= 1; i += 2) {
        f32 s = (f32)i;
        f32 bx0 = hx + s * 11.5f * sx;
        f32 by0 = hy - 21.0f * sy;
        f32 bx1 = hx + s * 28.5f * sx;
        f32 by1 = hy - 6.0f * sy;
        f32 tip_x = hx + s * (32.0f + 24.0f * ear_sweep) * sx + lean * 0.36f;
        f32 tip_y = hy - (54.0f - 29.0f * ear_sweep) * sy + s * head_tilt * 18.0f;

        g_mode(G_PAINT);
        tri(bx0, by0, bx1, by1, tip_x, tip_y, 0.0f);

        g_mode(G_MAX);
        g_line(bx0, by0, tip_x, tip_y, 2.0f, 0.96f);
        g_line(bx1, by1, tip_x, tip_y, 2.0f, 0.96f);
        /* Subtle outer ear-pocket fur crease (reads cleanly as the back of the ear) */
        g_line(bx1 - s * 3.5f * sx, by1 - 2.0f * sy,
               lerpf(bx1, tip_x, 0.36f) - s * 2.8f * sx, lerpf(by1, tip_y, 0.36f), 1.3f, 0.40f);

        if (ear_sweep > 0.32f) {
            f32 ws = sat((ear_sweep - 0.32f) * 1.5f);
            g_beam(tip_x, tip_y, tip_x + s * (14.0f + 15.0f * ws), tip_y - 2.5f + 5.5f * ear_sweep,
                   2.0f, 0.5f, 0.72f * ws, 0.0f, 0.4f);
        }
    }

    /* 3. Back of Head Silhouette (dark furry cranium + backlit shaggy cheek tufts, NO forward face/horn!) */
    g_mode(G_PAINT);
    g_ellipse(hx, hy - 4.0f * sy, 30.0f * sx, 24.0f * sy, 0.0f, 0.0f);
    for (i = -1; i <= 1; i += 2) {
        f32 s = (f32)i;
        tri(hx + s * 21.0f * sx, hy - 8.0f * sy,
            hx + s * 38.5f * sx, hy + 4.0f * sy,
            hx + s * 23.0f * sx, hy + 16.0f * sy, 0.0f);
    }

    g_mode(G_MAX);
    g_arc(hx, hy - 5.0f * sy, 28.0f * sx, 0.56f, 0.94f, 1.9f, 0.94f);
    /* Subtle dark-fur crown rim texture on the back of the skull */
    g_arc(hx, hy - 5.0f * sy, 21.5f * sx, 0.64f, 0.86f, 1.0f, 0.16f);
    for (i = -1; i <= 1; i += 2) {
        f32 s = (f32)i;
        g_line(hx + s * 24.0f * sx, hy - 4.0f * sy, hx + s * 38.5f * sx, hy + 3.0f * sy, 1.9f, 0.90f);
        g_line(hx + s * 38.5f * sx, hy + 3.0f * sy, hx + s * 27.0f * sx, hy + 11.0f * sy, 1.6f, 0.82f);
        g_line(hx + s * 34.5f * sx, hy + 9.0f * sy, hx + s * 23.0f * sx, hy + 16.0f * sy, 1.6f, 0.74f);
    }

    /* 4. Car-Wide Sleek Black Muscular Haunches & Shoulders + Fluffy White Neck Ruff */
    g_mode(G_PAINT);
    g_ellipse(cx - 24.5f * sx + lean * 0.25f, gy - 22.0f * sy, 28.5f * sx, 23.0f * sy, 0.0f, 0.0f);
    g_ellipse(cx + 24.5f * sx + lean * 0.25f, gy - 22.0f * sy, 28.5f * sx, 23.0f * sy, 0.0f, 0.0f);
    quad(cx - 48.0f * sx, gy - 7.0f,
         cx + 48.0f * sx, gy - 7.0f,
         cx + 44.0f * sx + lean * 0.4f, gy - 46.0f * sy,
         cx - 44.0f * sx + lean * 0.4f, gy - 46.0f * sy, 0.0f);

    /* Sleek rim-lit muscular hindquarters & shoulders */
    g_mode(G_MAX);
    g_line(cx - 50.0f * sx, gy - 9.0f, cx - 44.0f * sx + lean * 0.4f, gy - 42.0f * sy, 2.0f, 0.92f);
    g_line(cx + 50.0f * sx, gy - 9.0f, cx + 44.0f * sx + lean * 0.4f, gy - 42.0f * sy, 2.0f, 0.92f);
    g_line(cx - 44.0f * sx + lean * 0.4f, gy - 42.0f * sy, hx - 21.0f * sx, hy + 10.0f * sy, 1.9f, 0.86f);
    g_line(cx + 44.0f * sx + lean * 0.4f, gy - 42.0f * sy, hx + 21.0f * sx, hy + 10.0f * sy, 1.9f, 0.86f);
    g_line(cx - 42.0f * sx, gy - 15.0f * sy, cx - 33.0f * sx + lean * 0.35f, gy - 35.0f * sy, 1.3f, 0.38f);
    g_line(cx + 42.0f * sx, gy - 15.0f * sy, cx + 33.0f * sx + lean * 0.35f, gy - 35.0f * sy, 1.3f, 0.38f);

    /* Tight fluffy white neck/shoulder collar ruff wrapping ONLY the upper nape (leaving sleek black rump below!) */
    {
        f32 rx = cx + lean * 0.65f;
        f32 ry_top = hy + 16.0f * sy;
        for (i = -1; i <= 1; i += 2) {
            f32 s = (f32)i;
            g_beam(rx + s * 6.0f * sx, ry_top + 2.0f * sy,
                   rx + s * 33.0f * sx, ry_top + 11.0f * sy,
                   7.5f * sx, 2.0f, 0.78f, 0.28f, 0.32f);
            /* Fluffy white hind-leg feathering ("collie britches") */
            g_beam(cx + s * 28.0f * sx, gy - 22.0f * sy,
                   cx + s * 40.0f * sx, gy - 9.0f * sy,
                   6.0f * sx, 1.8f, 0.62f, 0.18f, 0.32f);
        }
    }

    /* 5. Curved Glowing Cyber-Collar Taillight Bar Across Back of Neck */
    {
        f32 col_x = cx + lean * 0.68f;
        f32 col_y = hy + 17.5f * sy;
        g_mode(G_ADD);
        g_glow(col_x, col_y + 3.0f * sy, 32.0f * sx, 0.22f + 0.34f * flash_p + 0.20f * lev);
        g_mode(G_PAINT);
        g_arc(col_x, col_y - 31.0f * sy, 37.0f * sx, 0.145f, 0.355f, 8.0f * sy, 0.0f);
        g_mode(G_MAX);
        g_arc(col_x, col_y - 31.0f * sy, 40.8f * sx, 0.15f, 0.35f, 1.3f, 0.86f);
        g_arc(col_x, col_y - 31.0f * sy, 33.2f * sx, 0.15f, 0.35f, 1.3f, 0.86f);
        /* 6 Segmented Curved Taillight / Brake EQ Bars */
        for (i = 0; i < 6; i++) {
            int dist_mid = i < 3 ? 2 - i : i - 3;
            int outer = (i == 0 || i == 5);
            f32 u = ((f32)i - 2.5f) / 2.5f;
            f32 lx = col_x + u * 21.5f * sx;
            f32 ly = col_y + (5.2f - u * u * 3.7f) * sy;
            f32 bw = (outer ? 6.0f : 4.8f) * sx;
            f32 on = sat(lev * 4.2f + flash_p * 1.1f - (f32)dist_mid * 0.45f + (outer ? 0.42f : 0.24f));
            g_rect(lx - bw * 0.5f, ly - 1.6f * sy, bw, 3.2f * sy, 0.35f + 0.65f * on * tail_glow);
        }
    }

    /* 6. Running / Kicking Rear Paws (tucked cleanly under hindquarters, showing paw pads when lifted) */
    for (i = -1; i <= 1; i += 2) {
        f32 s = (f32)i;
        f32 lift = (i < 0) ? paw_l : paw_r;
        f32 px = cx + s * 34.0f * sx;
        f32 py = gy - lift;
        g_mode(G_PAINT);
        quad(cx + s * 18.0f * sx, gy - 26.0f * sy,
             cx + s * 43.0f * sx, gy - 19.0f * sy,
             px + s * 11.5f * sx, py - 5.0f * sy,
             px - s * 10.0f * sx, py - 5.0f * sy, 0.0f);
        g_mode(G_MAX);
        g_line(cx + s * 43.0f * sx, gy - 19.0f * sy, px + s * 11.5f * sx, py - 5.0f * sy, 1.9f, 0.94f);
        g_line(cx + s * 18.0f * sx, gy - 26.0f * sy, px - s * 10.0f * sx, py - 5.0f * sy, 1.6f, 0.78f);

        /* Broad white furry rear paw */
        g_ellipse(px, py - 2.0f * sy, 14.5f * sx, 8.0f * sy, 0.0f, 0.96f);
        g_mode(G_PAINT);
        if (lift > 2.2f) {
            /* Kicking paw raised: show dark heel pad + 3 toe pads underneath! */
            g_ellipse(px, py - 0.5f * sy, 4.8f * sx, 2.8f * sy, 0.0f, 0.0f);
            g_disc(px - 5.8f * sx, py - 4.4f * sy, 2.0f * sx, 0.0f);
            g_disc(px, py - 5.2f * sy, 2.1f * sx, 0.0f);
            g_disc(px + 5.8f * sx, py - 4.4f * sy, 2.0f * sx, 0.0f);
        } else {
            g_line(px - 5.0f * sx, py + 3.0f * sy, px - 4.2f * sx, py - 2.5f * sy, 1.4f, 0.0f);
            g_line(px, py + 3.2f * sy, px, py - 2.5f * sy, 1.4f, 0.0f);
            g_line(px + 5.5f * sx, py + 3.0f * sy, px + 4.2f * sx, py - 2.5f * sy, 1.4f, 0.0f);
        }

        /* Nitro exhaust flame streaks & road-speed sparks blasting out from behind paws */
        g_mode(G_ADD);
        {
            f32 burst = sat(drive * 0.92f + flash_p * 0.95f);
            if (burst > 0.10f) {
                int sp;
                g_glow(px + s * 8.0f * sx, py + 1.5f, 20.0f + 16.0f * burst, 0.36f * burst);
                for (sp = 0; sp < 5; sp++) {
                    f32 h = hsh(frame_cnt * 19u + (uint32_t)(sp * 11 + (i > 0 ? 100 : 0)));
                    f32 len = (11.0f + 32.0f * burst) * (0.45f + 0.55f * h);
                    f32 dy = 1.0f + 11.0f * h - 4.0f * (sp & 1);
                    g_beam(px + s * 8.0f * sx, py + 1.0f,
                           px + s * (14.0f + len), minf(239.0f, py + dy),
                           3.0f, 0.5f, 0.96f * burst, 0.0f, 0.35f);
                }
            }
        }
        g_mode(G_MAX);
        g_beam(px - s * 3.0f * sx, py + 4.0f, px + s * 9.0f * sx, minf(239.0f, py + 14.0f),
               5.2f, 1.1f, 0.50f + 0.40f * drive, 0.0f, 0.45f);
    }

    /* 7. Wagging / Streaming Bushy White-Tipped Tail Whipping Out From Center Black Rump */
    {
        f32 wag = sin_turns(stride_ph * 2.0f + 0.10f) * (24.0f + 18.0f * drive) - steer * 15.0f - lean * 0.50f;
        f32 s_dir = wag >= 0.0f ? 1.0f : -1.0f;
        f32 w_mag = absf(wag) + 14.0f;
        f32 tx0 = cx + lean * 0.24f;
        f32 ty0 = gy - 26.0f * sy;
        f32 tx1 = tx0 + s_dir * w_mag * 0.42f;
        f32 ty1 = ty0 - 2.0f * sy;
        f32 tx2 = tx1 + s_dir * w_mag * 0.48f;
        f32 ty2 = ty1 - 8.5f * sy + 3.0f * sin_turns(stride_ph * 4.0f);
        f32 tx3 = tx2 + s_dir * w_mag * 0.34f;
        f32 ty3 = ty2 - 6.5f * sy;

        /* Crisp dark silhouette halo around tail so it pops vividly off the black rump & hip */
        g_mode(G_PAINT);
        g_beam(tx0, ty0, tx1, ty1, 10.5f * sx, 10.0f * sx, 0.0f, 0.0f, 0.0f);
        g_beam(tx1, ty1, tx2, ty2, 10.0f * sx, 9.2f * sx, 0.0f, 0.0f, 0.0f);
        g_beam(tx2, ty2, tx3, ty3, 9.2f * sx, 4.5f * sx, 0.0f, 0.0f, 0.0f);
        g_mode(G_MAX);
        /* Dark fur tail base -> bright fluffy white tail plume whipping out sideways! */
        g_beam(tx0, ty0, tx1, ty1, 4.4f * sx, 6.0f * sx, 0.38f, 0.72f, 0.22f);
        g_beam(tx1, ty1, tx2, ty2, 6.0f * sx, 7.6f * sx, 0.76f, 0.96f, 0.20f);
        g_beam(tx2, ty2, tx3, ty3, 7.6f * sx, 2.5f * sx, 0.98f, 0.92f, 0.18f);
        g_disc(tx3, ty3, 2.6f * sx, 0.98f);
    }
}

/* (hidden) play fast enough for long enough and somebody notices: a mirror comes down, and what is in it
 * has a light bar going */
static f32 fast, fast_t, cop;
static int cop_done;
static uint32_t cop_seen;

static APART void mirror(const Vis *vis)
{
    f32 u, y, q[8];
    int i, side = (int)(vis->t * 5.0f) & 1;
    if (vis->hand != cop_seen) {
        cop_seen = vis->hand;
        if (fast_t > 3.0f)                       /* (ready again once the playing has stopped) */
            cop_done = 0;
        fast_t = 0.0f;
        fast += 1.0f;
        if (fast > 14.0f && !cop_done && EGGS_ON) {         /* a dozen notes a second, kept up for a couple of seconds */
            cop_done = 1;
            cop = 1.0f;
            eng_cue(CUE_TURBO);
        }
    }
    fast_t += vis->dt;
    fast -= fast * minf(1.0f, vis->dt * 0.8f);
    if (cop <= 0.0f)
        return;
    cop -= vis->dt * 0.3f;
    u = cop > 0.88f ? (1.0f - cop) * 8.4f : sat(cop * 6.0f);
    y = -30.0f + 38.0f * smooth01(u);
    g_line(120.0f, -2.0f, 120.0f, y, 2.0f, 0.9f);
    g_mode(G_PAINT);
    g_rect(78.0f, y, 84.0f, 24.0f, 0.0f);
    g_mode(G_MAX);
    g_line(80.0f, y, 160.0f, y, 1.6f, 1.0f); g_line(80.0f, y + 24.0f, 160.0f, y + 24.0f, 1.6f, 1.0f);
    g_arc(80.0f, y + 12.0f, 12.0f, 0.25f, 0.75f, 1.6f, 1.0f); g_arc(160.0f, y + 12.0f, 12.0f, 0.75f, 1.25f, 1.6f, 1.0f);
    q[0] = 104.0f; q[1] = y + 21.0f; q[2] = 136.0f; q[3] = y + 21.0f; q[4] = 132.0f; q[5] = y + 11.0f; q[6] = 108.0f; q[7] = y + 11.0f;
    g_poly(q, 4, 1, 1.2f, 0.9f);                                /* the car behind: nose on */
    g_line(111.0f, y + 11.0f, 113.0f, y + 6.0f, 1.2f, 0.9f); g_line(129.0f, y + 11.0f, 127.0f, y + 6.0f, 1.2f, 0.9f);
    g_line(113.0f, y + 6.0f, 127.0f, y + 6.0f, 1.2f, 0.9f);
    g_disc(108.5f, y + 16.0f, 2.2f, 1.0f); g_disc(131.5f, y + 16.0f, 2.2f, 1.0f);
    for (i = 0; i < 2; i++) {                    /* its bar: one side, then the other, and the light it throws */
        f32 x = i ? 121.0f : 113.0f, on = i == side ? 1.0f : 0.15f;
        g_rect(x, y + 2.5f, 6.0f, 3.0f, on);
        if (i == side)
            g_glow(x + 3.0f + (i ? 18.0f : -18.0f), y + 8.0f, 26.0f, 0.5f);
    }
}

static SMALL void turbo_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 chorus = vis->k[0], tape = vis->k[1], glare = vis->k[2], drive = vis->k[3];
    f32 mt = smooth01(vis->algo_t), sa = absf(2.0f * mt - 1.0f);
    f32 lev = sat(vis->level * 2.4f);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 speed = (2.6f + 7.2f * drive * (0.4f + 0.6f * drive)) * (0.85f + 0.35f * lev);
    f32 want, par, sunx, suny, R;
    int i, k, algo = mt < 0.5f ? vis->algo_prev : vis->algo, night = algo == 7 || algo == 6, lanes;

    if (vis->fresh) {
        seen_notes = vis->notes;
        for (i = 0; i < NPYLON; i++) {
            pylons[i].z = 1.0f + (f32)i * 1.15f;
            pylons[i].side = (i & 1) ? 1 : -1;
            pylons[i].flash = 0.0f;
        }
        dist_p = curve = curvev = steer = steerv = bounce = bouncev = squash = squashv = 0.0f;
        ear_back = ear_backv = flash_p = stride_ph = 0.0f;
        prev_beat = vis->beat;
        tear_y = 74.0f;
        fast = cop = 0.0f;
        cop_done = 0;
        cop_seen = vis->hand;
        frame_cnt = 0;
    }
    frame_cnt++;

    want = clampf((vis->last_pitch - 60.0f) * (1.0f / 14.0f), -1.0f, 1.0f);
    if (vis->notes != seen_notes) {
        int best = -1;
        seen_notes = vis->notes;
        flash_p = 1.0f;
        bouncev -= 42.0f;
        squashv += 3.2f;
        ear_backv += 4.2f;
        for (i = 0; i < NPYLON; i++) {
            if (pylons[i].z > 2.6f && (best < 0 || pylons[i].z > pylons[best].z) && (pylons[i].side > 0) == (want >= 0.0f))
                best = i;
        }
        if (best >= 0)
            pylons[best].flash = 1.0f;
    }
    if (vis->beat < prev_beat) {
        squashv += 0.60f;
        bouncev -= 8.0f;
    }
    prev_beat = vis->beat;

    spring(&curve, &curvev, want * 0.92f + 0.16f * chorus * sin_turns(t * (1.0f / 2.4f)), 2.4f, dt);
    spring(&steer, &steerv, want, 6.2f, dt);
    spring_z(&bounce, &bouncev, 0.0f, 22.0f, 0.34f, dt);
    spring_z(&squash, &squashv, 0.0f, 20.0f, 0.36f, dt);
    spring(&ear_back, &ear_backv, 0.12f + 0.58f * drive + 0.38f * flash_p, 6.5f, dt);

    flash_p = maxf(0.0f, flash_p - dt * 2.8f);
    dist_p += speed * dt;
    stride_ph = fractf(stride_ph + dt * (1.8f + 3.4f * drive));
    par = -curve * 22.0f;
    sunx = 120.0f + par * 1.5f;
    R = 36.0f + 22.0f * glare + 4.5f * flash_p + 3.0f * beat_p;
    suny = HZ - 20.0f - 8.0f * glare;

    /* ---- 1. Sky: Slatted Strobe Sun / ARCADE Grid / NIGHT Moon & Horizon Silhouettes ---- */
    if (night) {
        for (i = 0; i < 24; i++) {
            f32 sx = fractf(hsh((uint32_t)i + 9u) + par * 0.002f) * 240.0f;
            f32 sy = 6.0f + hsh((uint32_t)i + 77u) * (HZ - 36.0f);
            g_disc(sx, sy, 0.9f, (0.3f + 0.5f * (0.5f + 0.5f * sin_turns(t * 0.3f + (f32)i * 0.13f))) * sa);
        }
    }
    if (algo == 6) {
        for (k = 0; k < 8; k++) {
            f32 z = 0.95f + ((f32)(k + 1) - fractf(dist_p * 0.5f)) * 1.1f;
            f32 y = HZ - DEP / z;
            if (y > -2.0f)
                g_line(0.0f, y, 240.0f, y, 1.0f, sat(1.5f / z) * 0.65f * sa);
        }
        for (i = -6; i <= 6; i++)
            g_line(120.0f + par + (f32)i * 9.0f, HZ - 2.0f, 120.0f + (f32)i * 62.0f, -4.0f, 1.0f, 0.28f * sa);
    } else {
        if (algo == 7) {
            g_mode(G_MAX);
            g_disc(sunx, suny, R, 0.96f * sa);
            g_mode(G_PAINT);
            g_disc(sunx + R * 0.45f, suny - R * 0.2f, R * 0.92f, 0.0f);
            g_mode(G_ADD);
            g_glow(sunx - R * 0.28f, suny, R * (1.35f + 0.55f * glare), (0.20f + 0.20f * glare + 0.14f * flash_p) * sa);
        } else {
            g_mode(G_ADD);
            g_glow(sunx, suny, R * (1.85f + 0.65f * glare), (0.28f + 0.26f * glare + 0.18f * flash_p) * sa);
            g_mode(G_MAX);
            g_disc(sunx, suny, R, 0.96f * sa);
            g_mode(G_PAINT);
            for (i = 0; i < 7; i++) {
                f32 u = ((f32)i + fractf(t * (1.0f / 1.2f))) / 7.0f;
                f32 y = suny - R * 0.12f + R * 1.18f * u;
                f32 th = (1.2f + 6.2f * u) * (1.0f - 0.45f * glare);
                g_rect(sunx - R - 2.0f, y, 2.0f * R + 4.0f, th, 0.0f);
            }
        }
        g_mode(G_MAX);
        for (i = 1; i <= 2; i++) {
            f32 rr = R + 6.0f * (f32)i + 2.5f * beat_p;
            g_ring(sunx, suny, rr, 1.3f, sat(0.25f + 0.65f * glare - 0.15f * (f32)i) * sa);
        }
    }
    /* Crisp flanking horizon ridges / skyline silhouettes per algo */
    if (algo != 1 && algo != 6) {
        for (k = 0; k < 2; k++) {
            f32 px = 0.0f, py = 0.0f;
            for (i = 0; i <= 8; i++) {
                f32 u = (f32)i / 8.0f;
                f32 x = (k ? 152.0f : -6.0f) + 94.0f * u + par * 0.6f;
                f32 hh = hsh((uint32_t)(i + k * 16 + algo * 3));
                f32 env = sin_turns(u * 0.5f) * (0.5f + 0.5f * (k ? u : 1.0f - u));
                f32 y;
                if (algo == 2 || algo == 7)
                    y = HZ - 5.0f - (f32)(int)(hh * 4.0f) * 5.0f * (0.4f + env);
                else if (algo == 4)
                    y = HZ - (hh > 0.45f ? 24.0f : 7.0f) * (0.35f + env);
                else
                    y = HZ - (4.0f + 28.0f * hh) * env * (algo == 3 ? 1.4f : 1.0f);
                if (i) {
                    if (algo == 2 || algo == 7 || algo == 4) {
                        g_line(px, py, x, py, 1.1f, 0.72f * sa);
                        g_line(x, py, x, y, 1.1f, 0.72f * sa);
                    } else {
                        g_line(px, py, x, y, 1.2f, 0.76f * sa);
                    }
                    g_line(x, y, x + (x - 120.0f) * 0.05f, HZ, 1.0f, 0.24f * sa);
                }
                px = x;
                py = y;
            }
        }
    }

    /* ---- 2. Clean Horizon Cut & Perspective Ground Grid ---- */
    g_mode(G_PAINT);
    g_rect(-1.0f, HZ, 242.0f, 242.0f - HZ, 0.0f);
    g_mode(G_MAX);
    g_line(0.0f, HZ, 240.0f, HZ, 1.5f, 0.95f);

    for (k = 0; k < 10; k++) {
        f32 z = 0.9f + ((f32)(k + 1) - fractf(dist_p)) * 1.0f;
        f32 y = HZ + DEP / z;
        if (y < 241.0f)
            g_line(0.0f, y, 240.0f, y, 1.0f, sat(1.6f / z) * 0.52f);
    }
    for (i = -8; i <= 8; i++) {
        f32 vx = road_cx(HZ);
        if (i == 0) continue;
        g_line(vx + (f32)i * 4.0f, HZ + 1.0f, 120.0f + (f32)i * 64.0f - curve * 24.0f, 241.0f, 1.0f, 0.32f);
    }

    /* ---- 3. Octagonal Hyper-Tunnel Ribs (spanning full 240x240 height around sky & road shoulders) ---- */
    for (k = 0; k < 6; k++) {
        f32 z = 0.85f + ((f32)(k + 1) - fractf(dist_p * 0.48f)) * 1.6f;
        f32 s = 1.0f / z;
        f32 hw = 188.0f * s + 18.0f;
        f32 hh = 148.0f * s + 10.0f;
        f32 ch = 0.34f;
        f32 tcx = 120.0f + par * (1.4f - 0.8f * s);
        f32 tcy = HZ - 2.0f;
        f32 a = sat(1.1f / z) * (0.42f + 0.36f * glare + 0.22f * flash_p);
        f32 oct[16] = {
            tcx - hw * (1.0f - ch), tcy - hh,
            tcx + hw * (1.0f - ch), tcy - hh,
            tcx + hw,               tcy - hh * (1.0f - ch),
            tcx + hw,               tcy + hh * (1.0f - ch),
            tcx + hw * (1.0f - ch), tcy + hh,
            tcx - hw * (1.0f - ch), tcy + hh,
            tcx - hw,               tcy + hh * (1.0f - ch),
            tcx - hw,               tcy - hh * (1.0f - ch)
        };
        if (z > 0.75f && a > 0.05f)
            g_poly(oct, 8, 1, 1.1f + 0.8f * s, a);
    }

    /* ---- 4. Perspective Highway Cutout + CHORUS Multi-Lane Strips ---- */
    for (i = (int)HZ + 1; i < 240; i++) {
        f32 rcx = road_cx((f32)i), rhw = road_hw((f32)i);
        int x0 = imax(0, ifloor(rcx - rhw)), x1 = imin(FB_W, ifloor(rcx + rhw) + 1);
        if (x1 > x0) {
            uint8_t *p = &g_fb[i * FB_W + x0];
            int n = x1 - x0;
            while (n--) *p++ = 0;
        }
    }
    {
        f32 xl[32], xr[32];
        for (i = 0; i < 16; i++) {
            f32 u = (f32)i / 15.0f, y = HZ + 1.0f + (239.0f - HZ) * u * u;
            xl[2 * i] = road_cx(y) - road_hw(y); xl[2 * i + 1] = y;
            xr[2 * i] = road_cx(y) + road_hw(y); xr[2 * i + 1] = y;
        }
        g_poly(xl, 16, 0, 2.0f, 1.0f);
        g_poly(xr, 16, 0, 2.0f, 1.0f);
    }

    lanes = 1 + (int)(chorus * 2.99f);
    for (k = 0; k < 8; k++) {
        f32 z0 = 0.88f + ((f32)k - fractf(dist_p * 0.5f)) * 2.0f + 2.0f, z1 = z0 - 0.8f, y0, y1;
        int ln;
        if (z1 < 0.90f) z1 = 0.90f;
        if (z0 <= z1) continue;
        y0 = HZ + DEP / z0; y1 = HZ + DEP / z1;
        for (ln = 0; ln < lanes + 2; ln++) {
            f32 off, hw0, hw1, a;
            if (ln < lanes) {
                off = lanes == 1 ? 0.0f : ((f32)ln / (f32)(lanes - 1) - 0.5f) * (lanes == 2 ? 0.68f : 1.06f);
                hw0 = road_hw(y0) * 0.032f; hw1 = road_hw(y1) * 0.032f; a = 0.95f;
            } else {
                off = ln == lanes ? -0.94f : 0.94f;
                hw0 = road_hw(y0) * 0.058f; hw1 = road_hw(y1) * 0.058f; a = 0.72f;
            }
            quad(road_cx(y0) + off * road_hw(y0) - hw0, y0,
                 road_cx(y0) + off * road_hw(y0) + hw0, y0,
                 road_cx(y1) + off * road_hw(y1) + hw1, y1,
                 road_cx(y1) + off * road_hw(y1) - hw1, y1, a * sat(2.8f / z0));
        }
    }

    /* ---- 5. Laser Pylons Hurtling Past on Both Shoulders ---- */
    for (k = 0; k < NPYLON; k++) {
        pylons[k].z -= speed * dt;
        pylons[k].flash = maxf(0.0f, pylons[k].flash - dt * 2.8f);
        if (pylons[k].z < 0.85f) {
            pylons[k].z += (f32)NPYLON * 1.15f;
            pylons[k].flash = 0.0f;
        }
    }
    for (i = 0; i < NPYLON; i++) {
        int j, idx = -1;
        f32 y, s, x, h, pw, a;
        for (j = 0; j < NPYLON && idx < 0; j++) {
            int rank = 0;
            for (k = 0; k < NPYLON; k++)
                if (pylons[k].z > pylons[j].z || (pylons[k].z == pylons[j].z && k < j))
                    rank++;
            if (rank == i) idx = j;
        }
        if (idx < 0) continue;
        y = HZ + DEP / pylons[idx].z;
        s = 1.0f / pylons[idx].z;
        x = road_cx(y) + (f32)pylons[idx].side * (road_hw(y) + 22.0f * s);
        h = 115.0f * s;
        pw = 5.0f * s + 1.2f;
        a = sat(2.2f * s + 0.15f) * (0.70f + 0.30f * pylons[idx].flash);
        g_mode(G_MAX);
        quad(x - pw, y, x + pw, y, x + pw * 0.4f, y - h, x - pw * 0.4f, y - h, 0.25f * a);
        g_line(x - pw, y, x - pw * 0.4f, y - h, 1.3f, a);
        g_line(x + pw, y, x + pw * 0.4f, y - h, 1.3f, a);
        g_line(x - pw * 0.4f, y - h, x + pw * 0.4f, y - h, 1.5f, a);
        if (pylons[idx].flash > 0.05f || glare > 0.55f) {
            f32 la = maxf(pylons[idx].flash, (glare - 0.55f) * 1.2f) * a;
            g_mode(G_ADD);
            g_beam(x, y - h, x, y - h - 78.0f * s, 3.0f * s + 1.0f, 0.6f, la * 0.85f, 0.0f, 0.5f);
            g_disc(x, y - h, 2.5f * s + 1.0f, la);
            g_mode(G_MAX);
        }
    }

    /* ---- 6. THE GIANT REAR-VIEW DOG-CAR (facing forward into traffic, ~110px wide) ---- */
    draw_giant_dog(lev, drive, glare);

    /* ---- 7. Outer Hyperspace Speed-Lines on DRIVE / Note Surges ---- */
    {
        f32 rush = sat(drive * 0.88f + flash_p * 0.80f - 0.14f);
        if (rush > 0.05f) {
            g_mode(G_ADD);
            for (i = 0; i < 14; i++) {
                f32 an = (f32)i * (1.0f / 14.0f) + 0.025f * sin_turns(t * (1.0f / 1.2f) + (f32)i * 0.13f);
                f32 cs = cos_turns(an), sn = sin_turns(an);
                f32 r0 = 88.0f + 16.0f * fractf(t * 2.5f + (f32)i * 0.37f);
                f32 r1 = r0 + 30.0f + 40.0f * rush;
                g_beam(120.0f + cs * r0, 120.0f + sn * r0,
                       120.0f + cs * r1, 120.0f + sn * r1,
                       0.8f, 2.8f, 0.0f, 0.70f * rush, 0.4f);
            }
            g_mode(G_MAX);
        }
    }

    /* ---- 8. Easter Egg: Rearview Mirror Siren (CUE_TURBO) ---- */
    mirror(vis);

    /* ---- 9. TAPE Horizontal Glitch Tear ---- */
    if (tape > 0.05f) {
        int y0, hgt = 5 + (int)(tape * 18.0f), y, x, sh;
        tear_y -= dt * (36.0f + 78.0f * tape);
        if (tear_y < -20.0f) tear_y = 248.0f;
        y0 = (int)tear_y;
        for (y = y0; y < y0 + hgt; y++) {
            uint8_t *row;
            if (y < 0 || y >= FB_H) continue;
            row = &g_fb[y * FB_W];
            sh = (int)(tape * 34.0f * sin_turns((f32)(y - y0) / (f32)hgt * 0.5f))
               + (int)(10.0f * tape * (hsh((uint32_t)y + frame_cnt * 31u) - 0.5f));
            if (sh > 0) {
                for (x = FB_W - 1; x >= sh; x--) row[x] = row[x - sh];
                for (x = 0; x < sh; x++) row[x] = 0;
            } else if (sh < 0) {
                for (x = 0; x < FB_W + sh; x++) row[x] = row[x - sh];
                for (x = FB_W + sh; x < FB_W; x++) row[x] = 0;
            }
        }
        for (i = 0; i < (int)(tape * 10.0f); i++) {
            f32 nx = hsh(frame_cnt * 7u + (uint32_t)i) * 240.0f;
            f32 ny = (f32)y0 + hsh(frame_cnt * 13u + (uint32_t)i) * (f32)hgt;
            g_line(nx, ny, nx + 8.0f + 16.0f * tape, ny, 1.2f, 0.9f);
        }
    }
}

const InstDef inst_turbo = {
    "TURBO",
    {236, 96, 255},
    {"CHORUS", "TAPE", "GLARE", "DRIVE"},
    {"CRUISE", "KEYS", "SLAP", "BRASS", "MALL", "LEAD", "ARCADE", "NIGHT"},
    {{45, 20, 55, 25}, 0, {4, 58, 70, 52}, {0, 55, 0, 0}, {24, 4, 40, 55}, {0, 3, 1, 60}, {0, 0, 0}},
    0.26f,
    turbo_block, turbo_note, turbo_render, 0, turbo_draw,
};
