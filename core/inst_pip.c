/* h1 - PIP: the chiptune instrument. Pulse, stepped triangle, wave RAM and shift-register
 * noise, and a creature made of fat pixels who sings them.
 *
 *   K1 SHAPE   pulse width (or the algorithm's own shape)   his mouth: wide pulse, wide mouth
 *   K2 WOBBLE  delayed vibrato                              his body sways like jelly
 *   K3 ZAP     pitch sweep into each note, down or up       how hard he hops, or ducks
 *   K4 CRUNCH  sample-rate and bit reduction                he is drawn in fewer, fatter pixels
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    f32 duty, vib, vibrate, zap, crunch, pwm;
    int algo, chord;
} B;
static f32 pwm_ph;
static f32 wt[4][32];
static int wt_ready;
static f32 cr_acc, cr_l, cr_r;

static const int8_t CHORDS[5][4] = {{0, 4, 7, 12}, {0, 3, 7, 12}, {0, 5, 7, 12}, {0, 7, 12, 19}, {0, 12, 24, 12}};

static void pip_block(const Blk *b)
{
    if (!wt_ready) {
        int i;
        for (i = 0; i < 32; i++) {
            f32 p = ((f32)i + 0.5f) / 32.0f;
            wt[0][i] = sin_turns(p);
            wt[1][i] = 0.55f * sin_turns(p) + 0.35f * sin_turns(2.0f * p) + 0.3f * sin_turns(3.0f * p);
            wt[2][i] = 0.5f * (2.0f * p - 1.0f) + 0.5f * sin_turns(4.0f * p);
            wt[3][i] = (p < 0.5f ? 0.6f : -0.6f) + 0.4f * sin_turns(3.0f * p);
        }
        wt_ready = 1;
    }
    B.algo = b->algo;
    B.duty = lerpf(0.5f, 0.06f, b->k[0]);
    B.vib = b->k[1] * b->k[1] * 0.9f;
    B.vibrate = 5.2f + b->k[1] * 2.2f;
    B.zap = (b->k[2] - 0.5f) * 2.0f;
    if (absf(B.zap) < 0.06f) B.zap = 0.0f;
    B.crunch = b->k[3];
    B.chord = iclamp((int)(b->k[0] * 4.99f), 0, 4);
    pwm_ph = fractf(pwm_ph + (0.12f + 5.0f * b->k[0] * b->k[0]) * b->step);
    B.pwm = 0.5f + 0.42f * tsin(pwm_ph);
}

static void pip_note(Voice *v, const Blk *b)
{
    (void)b;
    v->ph[2] = 0.0f;
    v->s[1] = 0.0f;
    if (!v->u[0]) v->u[0] = 1;
}

static void pip_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 pitch = v->pitch + b->bend, f, dt, ph = v->ph[0];
    int i;
    /* delayed vibrato, then the zap */
    v->ph[2] = fractf(v->ph[2] + B.vibrate * (f32)n * b->isr);
    pitch += B.vib * tsin(v->ph[2]) * sat((v->age - 0.12f) * 4.0f);
    if (B.zap > 0.0f)
        pitch += B.zap * 26.0f * exp2fx(-v->age * 30.0f);
    else if (B.zap < 0.0f)
        pitch += B.zap * 14.0f * exp2fx(-v->age * 20.0f);

    switch (B.algo) {
    case 3:                                      /* TRIAD: a chord, one note at a time, very fast */
        pitch += (f32)CHORDS[B.chord][(int)(v->age * 44.0f) & 3];
        break;
    case 4:                                      /* LEAP: an octave blip in front of the note */
        if (v->age < 0.032f) pitch += 12.0f;
        break;
    default: break;
    }
    f = mtof(pitch);
    if (f > 0.45f * b->sr) f = 0.45f * b->sr;
    dt = f * b->isr;

    switch (B.algo) {
    default:
    case 0:
    case 3:
    case 4: {
        f32 duty = B.algo == 0 ? B.duty : (B.algo == 3 ? 0.25f : lerpf(0.5f, 0.12f, b->k[0]));
        for (i = 0; i < n; i++) {
            out[i] = pulse_bl(ph, dt, duty);
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
        }
        break;
    }
    case 1: {                                    /* STAIRS: the 16-step triangle, skewed towards a saw */
        f32 pk = lerpf(0.5f, 0.95f, b->k[0]), ipk = 1.0f / pk, ifl = 1.0f / (1.0f - pk);
        for (i = 0; i < n; i++) {
            f32 x = ph < pk ? ph * ipk : (1.0f - ph) * ifl;
            out[i] = ((f32)(int)(x * 15.99f) * (1.0f / 7.5f) - 1.0f) * 1.25f;
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
        }
        break;
    }
    case 2:                                      /* PWM: the width sweeps by itself */
        for (i = 0; i < n; i++) {
            out[i] = pulse_bl(ph, dt, B.pwm);
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
        }
        break;
    case 5: {                                    /* WAVE: 32 steps of 4 bits, morphing through four shapes */
        f32 m = b->k[0] * 2.999f;
        int a = (int)m;
        f32 fr = m - (f32)a;
        for (i = 0; i < n; i++) {
            int j = (int)(ph * 32.0f) & 31;
            f32 x = wt[a][j] + (wt[a + 1][j] - wt[a][j]) * fr;
            out[i] = (f32)ifloor(x * 7.5f + 0.5f) * (1.0f / 7.5f) * 1.1f;
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
        }
        break;
    }
    case 6: {                                    /* NOISE: a shift register clocked by the key */
        f32 rate = minf(f * 8.0f * b->isr, 1.0f), acc = v->s[1];
        f32 amp = maxf(0.3f, exp2fx(-v->age * 9.0f)) * 1.1f;
        int shortm = b->k[0] >= 0.5f;
        uint32_t l = v->u[0];
        for (i = 0; i < n; i++) {
            acc += rate;
            if (acc >= 1.0f) {
                uint32_t bit = (l ^ (l >> (shortm ? 6 : 1))) & 1u;
                acc -= 1.0f;
                l = (l >> 1) | (bit << 14);
            }
            out[i] = (l & 1u) ? amp : -amp;
        }
        v->u[0] = l ? l : 1;
        v->s[1] = acc;
        break;
    }
    case 7: {                                    /* DUO: two pulses, detuned and then a fifth or an octave apart */
        f32 off = b->k[0] < 0.5f ? b->k[0] * 0.7f : (b->k[0] < 0.75f ? 7.0f : 12.0f);
        f32 dt2 = dt * exp2fx(off * (1.0f / 12.0f)), ph2 = v->ph[1];
        if (dt2 > 0.45f) dt2 = 0.45f;
        for (i = 0; i < n; i++) {
            out[i] = 0.6f * (pulse_bl(ph, dt, 0.25f) + pulse_bl(ph2, dt2, 0.5f));
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
            ph2 += dt2;
            if (ph2 >= 1.0f) ph2 -= 1.0f;
        }
        v->ph[1] = ph2;
        break;
    }
    }
    v->ph[0] = ph;
}

static void pip_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 c = B.crunch, hold, lv;
    int i;
    (void)b;
    if (c < 0.03f)
        return;
    hold = 1.0f + c * c * 26.0f;
    lv = lerpf(40.0f, 2.5f, c);
    for (i = 0; i < n; i++) {
        cr_acc += 1.0f;
        if (cr_acc >= hold) {
            cr_acc -= hold;
            cr_l = (f32)ifloor(l[i] * lv + 0.5f) / lv;
            cr_r = (f32)ifloor(r[i] * lv + 0.5f) / lv;
        }
        l[i] = cr_l;
        r[i] = cr_r;
    }
}

/* ---- picture ---------------------------------------------------------------------------- */
/* PIP: detailed 24x24 Cyber-Pixel Evil Dog Daemon with full lively hop, squash-and-stretch,
 * perking ears, pitch-tracking glowing slit eyes, snapping fanged jaw, and dancing chest paws.
 * 'D' = dark fur, 'M' = mid grey scruff/inner ear, 'X' = bright white blaze/muzzle/fangs/ruff. */
static const char *const DOG24[24] = {
    "..DD................DD..",
    "..DMD..............DMD..",
    ".DDXDD............DDXDD.",
    ".DDMXDD..........DDXMDD.",
    "..DDMXDD........DDXMDD..",
    "..DDDMXDDDDDDDDDDXMDDD..",
    "...DDDDDDDDXXDDDDDDDD...",
    "...DDDDXDDDXXDDDXDDDD...",
    "..DDDDXXDDDXXDDDXXDDDD..",
    "..DDDD....DXXD....DDDD..",
    ".XDDDD....DXXD....DDDDX.",
    "XXDDMD....DXXD....DMDDXX",
    ".XDDMD..DDXXXXDD..DMDDX.",
    "..DDMDDDDXXXXXXDDDDMDD..",
    "..DDMDDDXX....XXDDDMDD..",
    "...DDDDXXX....XXXDDDD...",
    "....DDDXXXXXXXXXXDDD....",
    "....DD.XX......XX.DD....",
    ".....D..X..XX..X..D.....",
    ".....DD.X.X..X.X.DD.....",
    "......DDDDDDDDDDDD......",
    "....XXXXXX.XX.XXXXXX....",
    "...XXXXXXX....XXXXXXX...",
    "....XXXX........XXXX....",
};

#define NBIT 28
static struct { f32 x, y, vx, vy, life; } bits[NBIT];
static f32 hop, hopv, str, strv, mouth_o, blink, look_x, look_v, wob_ph, zflash;
static uint32_t seen;
static int dance;
/* (hidden) a run of eight notes, each higher than the last and none of them late: one up */
static f32 run_p, run_t, up_t;
static int run_n;
static uint32_t run_seen;

static uint32_t hash2(int x, int y) { uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }

static void dog_grid(int algo, uint8_t m[24][24], const Vis *vis, int mouth_w, int open)
{
    int x, y;
    for (y = 0; y < 24; y++)
        for (x = 0; x < 24; x++) {
            char ch = DOG24[y][x];
            m[y][x] = ch == 'X' ? 3 : ch == 'M' ? 2 : ch == 'D' ? 1 : 0;
        }
    /* Dynamic jaw/fangs: closed snarl vs wide snapping maw driven by note env + SHAPE knob */
    if (!open) {
        for (x = 7; x < 17; x++) {
            m[17][x] = m[18][x];
            m[18][x] = m[19][x];
            m[19][x] = 1;
        }
    } else if (mouth_w >= 4) {
        /* extra-wide snarl on high SHAPE / loud note */
        for (x = 6; x < 18; x++)
            if (x == 7 || x == 8 || x == 15 || x == 16)
                m[17][x] = 3;
            else
                m[17][x] = 0;
    }
    if (algo == 6)                               /* NOISE: static crackle across ears & brow */
        for (y = 0; y < 6; y++)
            for (x = 1; x < 23; x++)
                if (m[y][x] && (hash2(x + (int)(vis->t * 24.0f) * 13, y) & 3u) == 0)
                    m[y][x] = 3;
    if (dance && vis->level > 0.02f) {           /* chest paws shuffle lively with every note */
        for (y = 21; y < 24; y++) {
            uint8_t tmp = m[y][23];
            for (x = 23; x > 0; x--)
                m[y][x] = m[y][x - 1];
            m[y][0] = tmp;
        }
    }
}

static APART void one_up(const Vis *vis)
{
    int i;
    if (vis->hand != run_seen) {
        run_seen = vis->hand;
        if (run_t > 3.0f)                        /* (ready again once the playing has stopped) */
            run_n = 0;
        if (run_n >= 0)
            run_n = vis->hand_pitch > run_p && run_t < 0.5f ? run_n + 1 : 1;
        run_p = vis->hand_pitch;
        run_t = 0.0f;
        if (run_n == 8 && EGGS_ON) {
            run_n = -1;
            up_t = 1.0f;
            hopv = -620.0f;
            eng_cue(CUE_PIP);
        }
    }
    run_t += vis->dt;
    if (up_t > 0.0f) {                           /* one up: it goes up from his head, and he throws everything he has */
        f32 u = 1.0f - up_t;
        up_t -= vis->dt * 0.45f;
        g_text(206.0f, 44.0f - 34.0f * ease_out(u), "1UP", 15.0f, 2.6f, sat(up_t * 4.0f), 1);
        for (i = 0; i < NBIT && u < 0.3f; i++)
            if (bits[i].life <= 0.0f) {
                bits[i].x = 120.0f + 60.0f * rng_s(vis->rng);
                bits[i].y = 130.0f;
                bits[i].vx = 190.0f * rng_s(vis->rng);
                bits[i].vy = -(160.0f + 220.0f * rng_f(vis->rng));
                bits[i].life = 1.0f;
            }
    }
}

static SMALL void pip_draw(const Vis *vis)
{
    uint8_t ma[24][24], mb[24][24];
    f32 dt = vis->dt, cs = 7.4f, sx, sy, x0, y0, lvl = 0.0f, zap = (vis->k[2] - 0.5f) * 2.0f, wob = vis->k[1];
    int x, y, i, res, bs, mouth_w, open, blinking, up;

    if (vis->fresh) {
        hop = hopv = str = strv = mouth_o = zflash = up_t = 0.0f;
        run_n = 0;
        run_seen = vis->hand;
        seen = vis->notes;
        for (i = 0; i < NBIT; i++)
            bits[i].life = 0.0f;
    }
    for (i = 0; i < NVOICE; i++)
        if (vis->v[i].on && vis->v[i].env > lvl)
            lvl = vis->v[i].env;

    /* Full lively original PIP physics: big hop (or duck), rubbery squash-and-stretch, pixel sparks */
    if (vis->notes != seen) {
        f32 kick = 150.0f + absf(zap) * 250.0f;
        seen = vis->notes;
        zflash = 1.0f;
        hopv = zap < -0.06f ? kick * 0.8f : -kick;
        strv += 3.5f;
        dance ^= 1;
        for (i = 0, x = 0; i < NBIT && x < 4; i++)
            if (bits[i].life <= 0.0f) {
                f32 dir = (x & 1) ? 1.0f : -1.0f;
                bits[i].x = 120.0f + dir * 42.0f;
                bits[i].y = 144.0f;
                bits[i].vx = dir * (55.0f + 120.0f * rng_f(vis->rng));
                bits[i].vy = -(95.0f + 160.0f * rng_f(vis->rng));
                bits[i].life = 1.0f;
                x++;
            }
    }
    spring_z(&hop, &hopv, 0.0f, 16.0f, 0.42f, dt);
    spring_z(&str, &strv, 0.0f, 22.0f, 0.35f, dt);
    mouth_o += (lvl - mouth_o) * minf(1.0f, dt * 30.0f);
    spring(&look_x, &look_v, vis->last_pitch > 67.0f ? 1.0f : (vis->last_pitch < 57.0f ? -1.0f : 0.0f), 14.0f, dt);

    blink -= dt;
    if (blink < -0.12f)
        blink = 1.6f + 2.8f * rng_f(vis->rng);
    blinking = blink < 0.0f && mouth_o < 0.2f;
    mouth_w = vis->algo == 0 || vis->algo == 2 ? 2 * iclamp((int)((1.0f - vis->k[0]) * 2.99f) + 1, 1, 3)
                                               : 2 * iclamp((int)(vis->k[0] * 2.99f) + 1, 1, 3);
    open = mouth_o > 0.25f;
    up = mouth_o > 0.45f;

    /* CRUNCH: 24, 12, 8, or 6 pixels across */
    res = vis->k[3] < 0.22f ? 24 : (vis->k[3] < 0.50f ? 12 : (vis->k[3] < 0.80f ? 8 : 6));
    bs = 24 / res;
    dog_grid(vis->algo, ma, vis, mouth_w, open);
    if (vis->algo_t < 1.0f) {                    /* algorithm change: pixel dissolve */
        dog_grid(vis->algo_prev, mb, vis, mouth_w, open);
        for (y = 0; y < 24; y++)
            for (x = 0; x < 24; x++)
                if ((f32)(hash2(x, y) & 255u) > vis->algo_t * 255.0f)
                    ma[y][x] = mb[y][x];
    }

    wob_ph = fractf(wob_ph + dt * (0.8f + wob));
    zflash = maxf(0.0f, zflash - dt * 3.0f);
    /* Full lively squash-and-stretch + bounce (anchored cleanly at bottom so feet bounce on the scope) */
    sy = clampf(1.0f + str * 0.45f + zap * 0.13f, 0.72f, 1.32f);
    sx = clampf(1.0f - str * 0.28f - zap * 0.07f, 0.78f, 1.24f);
    x0 = 120.0f - 12.0f * cs * sx;
    y0 = 26.0f + hop + (24.0f * cs) * (1.0f - sy) + 3.0f * sin_turns(vis->t * 0.65f);

    /* Main detailed 24x24 Evil Dog tiles with WOBBLE CRT shear & lively ear bounce */
    for (y = 0; y < 24; y += bs) {
        f32 shear = wob * 10.0f * sin_turns(wob_ph + (f32)y * 0.06f);
        f32 ear_dy = y < 6 ? clampf(-hopv * 0.015f, -5.0f, 5.0f) : 0.0f;
        if (zflash > 0.35f && (y == 9 || y == 17))
            shear += (y == 9 ? -3.5f : 3.5f) * zflash;
        for (x = 0; x < 24; x += bs) {
            int c3 = 0, c2 = 0, c1 = 0, u, w, tot;
            f32 a;
            for (u = 0; u < bs; u++)
                for (w = 0; w < bs; w++) {
                    uint8_t v = ma[y + u][x + w];
                    if (v == 3) c3++;
                    else if (v == 2) c2++;
                    else if (v == 1) c1++;
                }
            tot = c1 + c2 + c3;
            if (tot * 2 < bs * bs || !tot)
                continue;
            a = c3 * 2 >= tot ? 0.98f : c2 >= c1 ? 0.62f : 0.36f;
            g_rect(x0 + (f32)x * cs * sx + shear + 0.6f, y0 + (f32)y * cs * sy + ear_dy + 0.6f,
                   (f32)bs * cs * sx - 1.2f, (f32)bs * cs * sy - 1.2f, a);
        }
    }

    /* Crisp dark nose cutout (rows 14..15, cols 10..13) */
    {
        f32 nsh = wob * 10.0f * sin_turns(wob_ph + 14.5f * 0.06f);
        f32 nx = x0 + 10.0f * cs * sx + nsh, ny = y0 + 14.0f * cs * sy;
        g_mode(G_PAINT);
        g_rect(nx, ny, 4.0f * cs * sx, 2.0f * cs * sy, 0.0f);
        g_mode(G_MAX);
        g_rect(nx + 2.5f, ny + 2.0f, 4.0f * cs * sx - 5.0f, 2.2f, 0.32f);
    }

    /* Glowing menacing slit/laser eyes that track pitch, jump up on loud notes, and blink */
    {
        f32 ey_row = up ? 10.0f : 11.0f;
        f32 esh = wob * 10.0f * sin_turns(wob_ph + ey_row * 0.06f);
        f32 elx = x0 + (8.0f + look_x * 0.7f) * cs * sx + esh;
        f32 erx = x0 + (16.0f + look_x * 0.7f) * cs * sx + esh;
        f32 ey = y0 + ey_row * cs * sy;
        if (!blinking) {
            f32 eg = 0.58f + 0.42f * sat(lvl + zflash * 0.5f);
            g_mode(G_ADD);
            g_glow(elx, ey, 13.0f, eg * 0.7f);
            g_glow(erx, ey, 13.0f, eg * 0.7f);
            g_mode(G_MAX);
            g_line(elx - 5.5f, ey - 2.8f, elx + 5.5f, ey + 2.2f, 2.6f, 1.0f);
            g_line(erx - 5.5f, ey + 2.2f, erx + 5.5f, ey - 2.8f, 2.6f, 1.0f);
        } else {
            g_line(elx - 5.0f, ey, elx + 5.0f, ey, 1.8f, 0.55f);
            g_line(erx - 5.0f, ey, erx + 5.0f, ey, 1.8f, 0.55f);
        }
    }

    /* Occult pixel crosses flanking the lower corners */
    g_rect(14.0f, 180.0f, 9.0f, 3.0f, 0.50f);
    g_rect(17.0f, 177.0f, 3.0f, 11.0f, 0.50f);
    g_rect(217.0f, 180.0f, 9.0f, 3.0f, 0.50f);
    g_rect(220.0f, 177.0f, 3.0f, 11.0f, 0.50f);

    /* ZAP: lightning chevrons either side of the hound that fire off with each note */
    if (absf(zap) >= 0.06f) {
        f32 dir = zap > 0.0f ? -1.0f : 1.0f, fly = (1.0f - zflash) * (1.0f - zflash), a0 = 0.45f + 0.55f * zflash;
        int nz = iclamp((int)(absf(zap) * 4.0f) + 1, 1, 4), side;
        for (side = 0; side < 2; side++)
            for (i = 0; i < nz; i++) {
                f32 cx = side ? 224.0f : 16.0f, cy = 112.0f - dir * ((f32)i - 0.5f * (f32)(nz - 1)) * 16.0f;
                cy += dir * (zflash > 0.0f ? (fly - 1.0f) * 22.0f : 0.0f) + dir * 2.0f * sin_turns(vis->t * 1.2f + (f32)i * 0.17f);
                g_rect(cx - 2.0f, cy + dir * 4.0f - 2.0f, 4.0f, 4.0f, a0);
                g_rect(cx - 6.0f, cy - 2.0f, 4.0f, 4.0f, a0);
                g_rect(cx + 2.0f, cy - 2.0f, 4.0f, 4.0f, a0);
                g_rect(cx - 10.0f, cy - dir * 4.0f - 2.0f, 4.0f, 4.0f, a0 * 0.8f);
                g_rect(cx + 6.0f, cy - dir * 4.0f - 2.0f, 4.0f, 4.0f, a0 * 0.8f);
            }
    }

    one_up(vis);

    /* Pixel sparks */
    for (i = 0; i < NBIT; i++) {
        if (bits[i].life <= 0.0f)
            continue;
        bits[i].vy += 520.0f * dt;
        bits[i].x += bits[i].vx * dt;
        bits[i].y += bits[i].vy * dt;
        bits[i].life -= dt * 0.9f;
        if (bits[i].y > 198.0f || bits[i].x < -8.0f || bits[i].x > 248.0f)
            bits[i].life = 0.0f;
        else
            g_rect(bits[i].x - 3.0f, bits[i].y - 3.0f, 6.0f, 6.0f, sat(bits[i].life * 1.6f));
    }

    /* Stepped bitcrushed scope wave cleanly above draw_seq_mark() (y=201..223) */
    {
        f32 step = 6.0f + (f32)(bs - 1) * 3.0f, py = 0.0f, gain = 62.0f;
        int start = 0, span = 300, nstep = (int)(252.0f / step) + 1, have = 0;
        for (i = 1; i < 160; i++) {
            f32 a = vis->scope[(vis->scope_pos + i - 1) & (SCOPE_N - 1)], c = vis->scope[(vis->scope_pos + i) & (SCOPE_N - 1)];
            if (a < 0.0f && c >= 0.0f) {
                start = i;
                break;
            }
        }
        for (i = 0; i < nstep; i++) {
            int idx = (vis->scope_pos + start + i * span / nstep) & (SCOPE_N - 1);
            f32 v = clampf(vis->scope[idx] * gain, -11.0f, 11.0f);
            f32 yy = 213.0f - (f32)ifloor(v / 3.0f + 0.5f) * 3.0f, xx = -6.0f + (f32)i * step;
            f32 a = vis->level > 0.004f ? 1.0f : 0.42f;
            if (have)
                g_line(xx, py, xx, yy, 2.0f, a);
            g_line(xx, yy, xx + step, yy, 2.0f, a);
            py = yy;
            have = 1;
        }
    }
}

const InstDef inst_pip = {
    "PIP",
    {200, 255, 74},
    {"SHAPE", "WOBBLE", "ZAP", "CRUNCH"},
    {"PULSE", "STAIRS", "PWM", "TRIAD", "LEAP", "WAVE", "NOISE", "DUO"},
    {{35, 20, 50, 0}, 0, {0, 30, 70, 22}, {0, 55, 0, 0}, {22, 3, 12, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.2f,
    pip_block, pip_note, pip_render, pip_post, pip_draw,
};
