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
static f32 cr_acc, cr_l, cr_r;

static const int8_t CHORDS[5][4] = {{0, 4, 7, 12}, {0, 3, 7, 12}, {0, 5, 7, 12}, {0, 7, 12, 19}, {0, 12, 24, 12}};

static SMALL void pip_block(const Blk *b)
{
    B.algo = iclamp(b->algo, 0, NALGO - 1);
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

static SMALL void pip_note(Voice *v, const Blk *b)
{
    (void)b;
    v->ph[2] = 0.0f;
    v->s[1] = 0.0f;
    if (v->env < 0.001f) {
        v->ph[0] = v->ph[1] = v->ph[3] = v->ph[4] = 0.0f;
        v->s[0] = v->s[2] = v->s[3] = v->s[4] = 0.0f;
    }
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
    case 1:                                      /* SUB TRI: -12 st sub + built-in pitch-punch zap */
        pitch -= 12.0f;
        pitch += (10.0f + 8.0f * b->k[0]) * exp2fx(-v->age * 42.0f);
        break;
    case 3:                                      /* TRIAD: a chord, one note at a time, very fast */
        pitch += (f32)CHORDS[B.chord][(int)(v->age * 44.0f) & 3];
        break;
    case 8:                                      /* HYPER: hyperpop pitch-bent snap */
        pitch += 14.0f * exp2fx(-v->age * 40.0f);
        break;
    default: break;
    }
    f = mtof(pitch);
    if (f > 0.45f * b->sr) f = 0.45f * b->sr;
    dt = maxf(f * b->isr, 1e-6f);

    switch (B.algo) {
    default:
    case 0:
    case 3: {
        f32 duty = B.algo == 0 ? B.duty : 0.25f;
        for (i = 0; i < n; i++) {
            out[i] = pulse_bl(ph, dt, duty);
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
        }
        break;
    }
    case 1: {                                    /* SUB TRI: punchy NES 4-bit triangle sub w/ pitch-punch zap */
        f32 pk = lerpf(0.5f, 0.88f, b->k[0]), ipk = 1.0f / pk, ifl = 1.0f / (1.0f - pk);
        for (i = 0; i < n; i++) {
            f32 x = ph < pk ? ph * ipk : (1.0f - ph) * ifl;
            out[i] = softclip(((f32)(int)(x * 15.99f) * (1.0f / 7.5f) - 1.0f) * 1.32f);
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
    case 4: {                                    /* SID SYNC: C64 6581 screaming hard-sync / ring-mod chip lead */
        f32 ph2 = v->ph[1];
        f32 sync_rat = 1.0f + b->k[0] * 5.0f + (1.5f + 2.5f * b->k[0]) * exp2fx(-v->age * 5.5f);
        f32 dt2 = minf(dt * sync_rat, 0.45f);
        f32 ratio = dt2 / dt;
        Svf sf;
        svf_set(&sf, clampf(f * (2.5f + 5.0f * b->k[0]), 220.0f, 9500.0f), 2.4f, b->isr);
        for (i = 0; i < n; i++) {
            f32 sync_w = 2.0f * ph2 - 1.0f;
            f32 ring_w = sync_w * (ph < 0.5f ? 1.0f : -1.0f);
            f32 raw = lerpf(sync_w, ring_w, 0.35f + 0.45f * b->k[0]);
            f32 lo, bp;
            SVF_TICK(sf, &v->s[2], raw, lo, bp);
            out[i] = softclip((lo * 0.85f + bp * 0.35f) * 1.45f) * 1.15f;
            ph += dt;
            ph2 += dt2;
            if (ph >= 1.0f) {
                ph -= 1.0f;
                ph2 = fractf(ph * ratio);
            }
            if (ph2 >= 1.0f) ph2 -= 1.0f;
        }
        v->ph[1] = ph2;
        break;
    }
    case 5: {                                    /* OPL2: MegaDrive/YM2612 crunchy 4-bit quantized 2-op FM */
        static const f32 FM_RAT[6] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f};
        int ri = iclamp((int)(b->k[0] * 5.99f), 0, 5);
        f32 dt2 = minf(dt * FM_RAT[ri], 0.45f);
        f32 ph2 = v->ph[1], fb = v->s[0];
        f32 fm_env = 0.35f + 0.65f * exp2fx(-v->age * 6.5f);
        f32 fm_idx = (0.65f + 1.45f * b->k[0]) * VEL_FM(v) * fm_env;
        for (i = 0; i < n; i++) {
            f32 x;
            fb = tsin(ph2 + 0.32f * fb);
            x = tsin(ph + fm_idx * fb);
            out[i] = (f32)ifloor(x * 7.5f + 0.5f) * (1.0f / 7.5f) * 0.88f;
            ph += dt;
            if (ph >= 1.0f) ph -= 1.0f;
            ph2 += dt2;
            if (ph2 >= 1.0f) ph2 -= 1.0f;
        }
        v->ph[1] = ph2;
        v->s[0] = fb;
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
    case 7: {                                    /* RAVE CHIP: 3-osc stacked root/5th/oct chiptune rave stab */
        f32 det = b->k[0] * 0.25f;
        f32 dt2 = minf(dt * 1.4983f * exp2fx(det * (1.0f / 12.0f)), 0.45f);
        f32 dt3 = minf(dt * 2.0f * exp2fx(-det * (1.0f / 12.0f)), 0.45f);
        f32 ph2 = v->ph[1], ph3 = v->ph[3];
        f32 duty = lerpf(0.25f, 0.5f, b->k[0]);
        f32 stab = 0.45f + 0.55f * exp2fx(-v->age * 8.0f);
        for (i = 0; i < n; i++) {
            f32 x = 0.45f * (pulse_bl(ph, dt, duty) + 0.85f * stab * pulse_bl(ph2, dt2, 0.25f) + 0.80f * stab * saw_bl(ph3, dt3));
            out[i] = softclip(x * 1.25f) * 1.15f;
            ph += dt; if (ph >= 1.0f) ph -= 1.0f;
            ph2 += dt2; if (ph2 >= 1.0f) ph2 -= 1.0f;
            ph3 += dt3; if (ph3 >= 1.0f) ph3 -= 1.0f;
        }
        v->ph[1] = ph2;
        v->ph[3] = ph3;
        break;
    }
    case 8: {                                    /* HYPER: hyperpop/glitch bit-crushed FM+pulse pitch-bent bass/lead */
        f32 ph2 = v->ph[1], hold = v->s[0], acc = v->s[4];
        f32 dt2 = minf(dt * (2.0f + 3.0f * b->k[0]), 0.45f);
        f32 duty = lerpf(0.15f, 0.48f, b->k[0]);
        f32 idx = (0.9f + 2.2f * b->k[0]) * VEL_FM(v);
        f32 lv = lerpf(12.0f, 4.0f, b->k[0]);
        f32 srate = 1.0f + b->k[0] * 3.5f;
        for (i = 0; i < n; i++) {
            acc -= 1.0f;
            if (acc <= 0.0f) {
                f32 fm = tsin(ph + idx * tsin(ph2));
                f32 pls = pulse_bl(ph, dt, duty);
                f32 raw = softclip((fm * 0.65f + pls * 0.55f) * 1.45f);
                hold = (f32)ifloor(raw * lv + 0.5f) / lv;
                acc += srate;
            }
            out[i] = hold;
            ph += dt; if (ph >= 1.0f) ph -= 1.0f;
            ph2 += dt2; if (ph2 >= 1.0f) ph2 -= 1.0f;
        }
        v->ph[1] = ph2;
        v->s[0] = hold;
        v->s[4] = acc;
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

/* ---- picture: Full-Screen 240x240 Evil Dog Daemon + Dark-Rave Generative Field -------- */
/* PIP: detailed 24x24 Cyber-Pixel Evil Dog Daemon scaled up edge-to-edge across 240x240,
 * with headbanging tilt, perking ears, pitch-tracking laser slit eyes, snapping fanged jaw,
 * dancing chest paws, and a full-screen reactive chiptune/rave oscilloscope + shockwave field.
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

#define NBIT 36
#define NRING 6
static struct { f32 x, y, vx, vy, life; } bits[NBIT];
static struct { f32 t, str, dir; int active; } rings[NRING];
static f32 hop, hopv, str, strv, tilt, tiltv, mouth_o, blink, look_x, look_v, wob_ph, zflash, lev_s;
static uint32_t seen, spark_seed = 1;
static int dance, ring_cur;
/* (hidden) a run of eight notes, each higher than the last and none of them late: bork overdrive */
static f32 run_p, run_t, up_t;
static int run_n;
static uint32_t run_seen;
static uint8_t bork_fired;

static uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static APART void pip_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 amp, int segs, f32 w, f32 a, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0, len = sqrtfx(dx * dx + dy * dy);
    f32 nx = len > 0.1f ? -dy / len : 0.0f, ny = len > 0.1f ? dx / len : 0.0f;
    f32 px = x0, py = y0;
    int i;
    if (len < 2.0f || a < 0.02f)
        return;
    for (i = 1; i <= segs; i++) {
        f32 u = (f32)i / (f32)segs;
        f32 off = (i < segs) ? ((f32)((hash2((int)seed + i * 31, i) >> 8) & 65535u) * (1.0f / 32768.0f) - 1.0f) * amp : 0.0f;
        f32 qx = x0 + dx * u + nx * off;
        f32 qy = y0 + dy * u + ny * off;
        g_line(px, py, qx, qy, w, a);
        px = qx; py = qy;
    }
}

static void dog_grid(int algo, uint8_t m[24][24], const Vis *vis, int mouth_w, int open, int bork_jaw)
{
    int x, y;
    for (y = 0; y < 24; y++)
        for (x = 0; x < 24; x++) {
            char ch = DOG24[y][x];
            m[y][x] = ch == 'X' ? 3 : ch == 'M' ? 2 : ch == 'D' ? 1 : 0;
        }
    if (bork_jaw) {
        /* Huge roaring barking maw with sharp upper & lower pixel fangs */
        for (y = 16; y <= 20; y++)
            for (x = 6; x < 18; x++)
                m[y][x] = (y == 20) ? 1 : 0;
        for (x = 5; x < 19; x++) {
            m[16][x] = 3;
            m[20][x] = (x >= 7 && x <= 16) ? 3 : 1;
        }
        m[17][7] = 3; m[17][8] = 3; m[17][15] = 3; m[17][16] = 3;
        m[18][7] = 3; m[18][16] = 3;
        m[19][8] = 3; m[19][15] = 3;
    } else if (!open) {
        for (x = 7; x < 17; x++) {
            m[17][x] = m[18][x];
            m[18][x] = m[19][x];
            m[19][x] = 1;
        }
    } else if (mouth_w >= 4) {
        for (x = 6; x < 18; x++)
            m[17][x] = (x == 7 || x == 8 || x == 15 || x == 16) ? 3 : 0;
        if (mouth_w >= 6) {
            m[18][7] = 3; m[18][16] = 3;
            for (x = 9; x < 15; x++) m[18][x] = 0;
        }
    }
    if (algo == 6)                               /* NOISE: static crackle across ears & brow */
        for (y = 0; y < 7; y++)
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

static APART void one_up_trigger(const Vis *vis)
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
            bork_fired = 0;
            hopv = -620.0f;
            eng_cue(CUE_PIP);
            for (i = 0; i < NBIT; i++)
                if (bits[i].life <= 0.0f) {
                    bits[i].x = 120.0f + 75.0f * rng_s(vis->rng);
                    bits[i].y = 130.0f;
                    bits[i].vx = 220.0f * rng_s(vis->rng);
                    bits[i].vy = -(180.0f + 240.0f * rng_f(vis->rng));
                    bits[i].life = 1.0f;
                }
        }
    }
    run_t += vis->dt;
}

/* Full-screen dark-rave background waves, algo visuals & expanding shock-frames (0..240) */
static APART void pip_backdrop(const Vis *vis, int bs, f32 lvl, f32 wob, f32 zap, f32 beat_p, f32 bork_amp)
{
    int i, b, algo = vis->algo;
    f32 step = 7.0f + (f32)(bs - 1) * 4.0f, shape_k = vis->k[0], t = vis->t;
    f32 base_a = (0.14f + 0.24f * sat(lvl * 1.4f + zflash * 0.4f + bork_amp * 0.45f));

    /* Radial cyber-aura behind the Evil Dog */
    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, 108.0f + 26.0f * sat(lvl + beat_p * 0.3f) + 34.0f * bork_amp,
           0.14f + 0.20f * sat(lvl + zflash * 0.4f) + 0.26f * bork_amp);
    g_mode(G_MAX);

    /* Expanding full-screen octagonal pixel shock-rings spawned on notes & strong beats */
    for (i = 0; i < NRING; i++) {
        if (!rings[i].active)
            continue;
        f32 u = ease_out(rings[i].t);
        f32 r = 48.0f + u * 145.0f;
        f32 ra = (1.0f - rings[i].t) * (0.28f + 0.42f * rings[i].str);
        if (algo == 1 || algo == 5) {
            f32 d = r * 0.85f;
            g_line(120.0f - d, 120.0f - d, 120.0f + d, 120.0f - d, 1.5f, ra);
            g_line(120.0f + d, 120.0f - d, 120.0f + d, 120.0f + d, 1.5f, ra);
            g_line(120.0f + d, 120.0f + d, 120.0f - d, 120.0f + d, 1.5f, ra);
            g_line(120.0f - d, 120.0f + d, 120.0f - d, 120.0f - d, 1.5f, ra);
        } else {
            f32 xy[16];
            int k;
            for (k = 0; k < 8; k++) {
                f32 an = (f32)k * 0.125f + rings[i].dir * u * 0.08f;
                f32 spike = (absf(zap) > 0.15f && (k & 1) == 0) ? (1.0f + 0.14f * absf(zap)) : 1.0f;
                xy[k * 2 + 0] = 120.0f + r * spike * cos_turns(an);
                xy[k * 2 + 1] = 120.0f + r * spike * sin_turns(an);
            }
            g_poly(xy, 8, 1, 1.4f + 1.1f * (1.0f - rings[i].t), ra);
        }
    }

    /* Full-width 3-band stepped chiptune wavefield spanning 0..240 */
    {
        static const f32 BANDY[3] = {54.0f, 124.0f, 186.0f};
        int start = 0, span = 320, nstep = (int)(248.0f / step) + 1;
        for (i = 1; i < 160; i++) {
            f32 a = vis->scope[(vis->scope_pos + i - 1) & (SCOPE_N - 1)];
            f32 c = vis->scope[(vis->scope_pos + i) & (SCOPE_N - 1)];
            if (a < 0.0f && c >= 0.0f) { start = i; break; }
        }
        for (b = 0; b < 3; b++) {
            f32 py = BANDY[b], yshift = wob * 12.0f * sin_turns(wob_ph + (f32)b * 0.31f);
            f32 gain = (b == 1 ? 75.0f : 48.0f) * (1.0f + 0.4f * zflash + 0.7f * bork_amp);
            int have = 0;
            for (i = 0; i < nstep; i++) {
                int idx = (vis->scope_pos + start + (i * span / nstep) + b * 43) & (SCOPE_N - 1);
                f32 idle_w = 5.5f * sin_turns((f32)i * 0.07f + t * (0.28f + 0.15f * (f32)b) + (f32)b * 0.33f);
                f32 v = clampf(vis->scope[idx] * gain + idle_w, -26.0f, 26.0f);
                f32 q = 4.0f + (f32)(bs - 1) * 2.0f;
                f32 yy = BANDY[b] + yshift - (f32)ifloor(v / q + 0.5f) * q;
                f32 xx = -4.0f + (f32)i * step;
                if (have)
                    g_line(xx, py, xx, yy, 1.4f, base_a * (b == 1 ? 1.1f : 0.85f));
                g_line(xx, yy, xx + step, yy, 1.4f, base_a * (b == 1 ? 1.1f : 0.85f));
                py = yy;
                have = 1;
            }
        }
    }

    /* Algo-specific full-screen dark-rave atmosphere */
    switch (algo) {
    case 0:                                      /* PULSE: duty-width horizontal laser bars */
        for (i = 0; i < 4; i++) {
            f32 py = fractf(t * 0.22f + (f32)i * 0.25f) * 240.0f;
            f32 pw = lerpf(210.0f, 44.0f, shape_k);
            g_line(120.0f - pw * 0.5f, py, 120.0f + pw * 0.5f, py, 1.8f, 0.16f + 0.18f * beat_p);
        }
        break;
    case 1:                                      /* STAIRS: ascending terrace bars on both flanks */
        for (i = 0; i < 6; i++) {
            f32 w = 22.0f + (f32)i * 12.0f;
            f32 yy = 28.0f + (f32)i * 34.0f + 4.0f * sin_turns(t * 0.6f + (f32)i * 0.15f);
            g_rect(0.0f, yy, w, 3.0f, 0.18f + 0.14f * sat(lvl));
            g_rect(240.0f - w, 236.0f - yy, w, 3.0f, 0.18f + 0.14f * sat(lvl));
        }
        break;
    case 3:                                      /* TRIAD: arpeggiated corner beacons */
        for (i = 0; i < 4; i++) {
            int on = ((int)(t * 14.0f) & 3) == i;
            f32 cx = (i & 1) ? 222.0f : 18.0f, cy = (i & 2) ? 202.0f : 38.0f;
            g_rect(cx - 8.0f, cy - 8.0f, 16.0f, 16.0f, on ? 0.45f + 0.4f * sat(lvl) : 0.12f);
        }
        break;
    case 4:                                      /* LEAP: upward octave speed-streaks */
        for (i = 0; i < 6; i++) {
            f32 lx = (i < 3) ? 10.0f + (f32)i * 11.0f : 208.0f + (f32)(i - 3) * 11.0f;
            f32 ly = fractf(0.15f * (f32)i - t * (0.6f + 0.5f * sat(lvl))) * 240.0f;
            g_beam(lx, ly + 36.0f, lx, ly - 18.0f, 3.2f, 0.8f, 0.0f, 0.35f + 0.45f * zflash, 0.4f);
        }
        break;
    case 7:                                      /* DUO: counter-phase cross-beams */
        for (i = -1; i <= 1; i += 2) {
            f32 dy = 48.0f * sin_turns(t * 0.45f * (f32)i);
            g_line(0.0f, 120.0f + dy, 240.0f, 120.0f - dy, 1.4f, 0.18f + 0.22f * sat(lvl));
        }
        break;
    default:
        break;
    }
}

static SMALL void pip_draw(const Vis *vis)
{
    static const f32 BARK_U[3] = {0.25f, 0.42f, 0.59f};
    uint8_t ma[24][24], mb[24][24];
    f32 dt = vis->dt, cs, sx, sy, x0, y0, lvl = 0.0f, zap = (vis->k[2] - 0.5f) * 2.0f, wob = vis->k[1];
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat), sway_x;
    f32 bork_charge = 0.0f, bork_bark = 0.0f, bork_env = 0.0f, shake_x = 0.0f, shake_y = 0.0f, u_egg = 0.0f;
    int x, y, i, res, bs, mouth_w, open, blinking, up, bork_jaw = 0, bork_idx = -1;

    if (vis->fresh) {
        hop = hopv = str = strv = tilt = tiltv = mouth_o = zflash = up_t = lev_s = 0.0f;
        run_n = 0;
        run_seen = vis->hand;
        seen = vis->notes;
        bork_fired = 0;
        for (i = 0; i < NBIT; i++)
            bits[i].life = 0.0f;
        for (i = 0; i < NRING; i++)
            rings[i].active = 0;
    }
    one_up_trigger(vis);

    if (up_t > 0.0f) {
        u_egg = 1.0f - up_t;
        up_t = maxf(0.0f, up_t - dt * 0.45f);
        if (u_egg < 0.25f) {
            bork_charge = smooth01(u_egg / 0.25f);
        } else if (u_egg <= 0.80f) {
            bork_env = 1.0f;
            bork_charge = u_egg > 0.55f ? 1.0f - smooth01((u_egg - 0.55f) / 0.25f) * 0.5f : 1.0f;
            for (i = 0; i < 3; i++) {
                f32 du = u_egg - BARK_U[i];
                if (du >= 0.0f && !(bork_fired & (1u << i))) {
                    bork_fired |= (uint8_t)(1u << i);
                    zflash = 1.0f;
                    strv += 5.5f;
                    rings[ring_cur].active = 1;
                    rings[ring_cur].t = 0.0f;
                    rings[ring_cur].str = 1.0f;
                    rings[ring_cur].dir = (i & 1) ? 1.0f : -1.0f;
                    ring_cur = (ring_cur + 1) % NRING;
                }
                if (du >= 0.0f && du < 0.16f) {
                    bork_bark = maxf(bork_bark, 1.0f - du / 0.16f);
                    if (du < 0.10f) bork_jaw = 1;
                    bork_idx = i;
                }
            }
        } else {
            f32 d = smooth01((u_egg - 0.80f) / 0.20f);
            bork_charge = 0.5f * (1.0f - d);
            bork_env = 1.0f - d;
        }
        if (bork_bark > 0.05f) {
            f32 mag = 7.5f * bork_bark;
            shake_x = mag * sin_turns(vis->t * 14.3f);
            shake_y = mag * cos_turns(vis->t * 17.7f);
        } else if (bork_charge > 0.35f && u_egg < 0.25f) {
            f32 mag = 1.8f * bork_charge;
            shake_x = mag * sin_turns(vis->t * 19.1f);
            shake_y = mag * cos_turns(vis->t * 15.7f);
        }
    }

    for (i = 0; i < NVOICE; i++)
        if (vis->v[i].on && vis->v[i].env > lvl)
            lvl = vis->v[i].env;
    lev_s += (minf(1.0f, vis->level * 2.8f) - lev_s) * minf(1.0f, dt * 8.0f);

    /* Note-on: huge leap/duck, headbang tilt, shockwave ring, and full-screen pixel sparks */
    if (vis->notes != seen) {
        f32 kick = 180.0f + absf(zap) * 290.0f;
        seen = vis->notes;
        zflash = 1.0f;
        hopv = zap < -0.06f ? kick * 0.78f : -kick;
        strv += 4.2f;
        dance ^= 1;
        tiltv += (dance ? 1.0f : -1.0f) * (1.6f + 1.8f * wob + 1.2f * absf(zap));
        rings[ring_cur].active = 1;
        rings[ring_cur].t = 0.0f;
        rings[ring_cur].str = 0.45f + 0.55f * sat(absf(zap) + vis->k[0] * 0.4f);
        rings[ring_cur].dir = dance ? 1.0f : -1.0f;
        ring_cur = (ring_cur + 1) % NRING;
        spark_seed = rng_next(vis->rng) | 1u;
        for (i = 0, x = 0; i < NBIT && x < 6; i++)
            if (bits[i].life <= 0.0f) {
                f32 dir = (x & 1) ? 1.0f : -1.0f;
                bits[i].x = 120.0f + dir * (48.0f + 30.0f * rng_f(vis->rng));
                bits[i].y = 126.0f + 24.0f * rng_s(vis->rng);
                bits[i].vx = dir * (85.0f + 165.0f * rng_f(vis->rng));
                bits[i].vy = -(120.0f + 200.0f * rng_f(vis->rng));
                bits[i].life = 1.0f;
                x++;
            }
    }

    for (i = 0; i < NRING; i++) {
        if (!rings[i].active) continue;
        rings[i].t += dt * (1.15f + 0.65f * absf(zap));
        if (rings[i].t >= 1.0f)
            rings[i].active = 0;
    }

    spring_z(&hop, &hopv, 0.0f, 15.0f, 0.40f, dt);
    spring_z(&str, &strv, 0.0f, 21.0f, 0.34f, dt);
    spring_z(&tilt, &tiltv, (vis->last_pitch - 60.0f) * 0.0028f, 18.0f, 0.36f, dt);
    mouth_o += (lvl - mouth_o) * minf(1.0f, dt * 30.0f);
    spring(&look_x, &look_v, vis->last_pitch > 67.0f ? 1.0f : (vis->last_pitch < 57.0f ? -1.0f : 0.0f), 14.0f, dt);

    blink -= dt;
    if (blink < -0.12f)
        blink = 1.6f + 2.8f * rng_f(vis->rng);
    blinking = blink < 0.0f && mouth_o < 0.2f && bork_charge < 0.05f && bork_env < 0.05f;
    mouth_w = vis->algo == 0 || vis->algo == 2 ? 2 * iclamp((int)((1.0f - vis->k[0]) * 2.99f) + 1, 1, 3)
                                               : 2 * iclamp((int)(vis->k[0] * 2.99f) + 1, 1, 3);
    open = mouth_o > 0.22f || (vis->k[0] > 0.72f && vis->level > 0.01f);
    up = mouth_o > 0.42f || bork_jaw;

    /* CRUNCH: 24, 12, 8, or 6 pixels across */
    res = vis->k[3] < 0.22f ? 24 : (vis->k[3] < 0.50f ? 12 : (vis->k[3] < 0.80f ? 8 : 6));
    bs = 24 / res;
    dog_grid(vis->algo, ma, vis, mouth_w, open, bork_jaw);
    if (vis->algo_t < 1.0f) {                    /* algorithm change: pixel dissolve */
        dog_grid(vis->algo_prev, mb, vis, mouth_w, open, bork_jaw);
        for (y = 0; y < 24; y++)
            for (x = 0; x < 24; x++)
                if ((f32)(hash2(x, y) & 255u) > vis->algo_t * 255.0f)
                    ma[y][x] = mb[y][x];
    }

    wob_ph = fractf(wob_ph + dt * (0.85f + 1.15f * wob));
    zflash = maxf(0.0f, zflash - dt * 2.8f);

    g_origin(shake_x, shake_y);

    /* Full-screen dark-rave wavefield + expanding shock-rings behind the hound */
    pip_backdrop(vis, bs, lvl, wob, zap, beat_p, bork_env);

    /* Scale 24x24 Evil Dog UP to command the full 240x240 frame (cs = 9.4..9.9) */
    cs = (9.4f + 0.35f * beat_p + 0.25f * sat(lvl)) * (1.0f + 0.14f * bork_charge + 0.05f * bork_bark);
    sy = clampf(1.0f + str * 0.42f + zap * 0.12f + 0.08f * bork_bark, 0.76f, 1.32f);
    sx = clampf(1.0f - str * 0.26f - zap * 0.06f + 0.10f * bork_charge, 0.76f, 1.28f);
    sway_x = wob * 14.0f * sin_turns(vis->t * 0.52f) + look_x * 6.0f;
    x0 = 120.0f - 12.0f * cs * sx + sway_x;
    y0 = 7.0f + hop * 1.35f + (24.0f * cs) * (1.0f - sy) * 0.55f + 4.5f * sin_turns(vis->t * 0.65f) + 4.0f * bork_charge;

    /* PWM / DUO / TRIAD ghostly phase-shifted cyber-echo behind the main Evil Dog */
    if (vis->algo == 2 || vis->algo == 7 || vis->algo == 3) {
        f32 gx_off = vis->algo == 2 ? 18.0f * sin_turns(vis->t * 0.7f) : (vis->algo == 7 ? 14.0f : 10.0f * cos_turns(vis->t * 3.5f));
        f32 gy_off = vis->algo == 3 ? 8.0f * sin_turns(vis->t * 3.5f) : 0.0f;
        f32 ga = 0.18f + 0.14f * sat(lvl + zflash * 0.4f);
        for (y = 0; y < 24; y += bs * 2) {
            for (x = 0; x < 24; x += bs * 2) {
                if (!ma[y][x]) continue;
                g_rect(x0 + (f32)x * cs * sx + gx_off, y0 + (f32)y * cs * sy + gy_off,
                       (f32)bs * cs * sx * 1.8f, (f32)bs * cs * sy * 1.8f, ga);
                if (vis->algo == 7)
                    g_rect(x0 + (f32)x * cs * sx - gx_off, y0 + (f32)y * cs * sy - gy_off,
                           (f32)bs * cs * sx * 1.8f, (f32)bs * cs * sy * 1.8f, ga * 0.8f);
            }
        }
    }

    /* Main detailed 24x24 Evil Dog tiles with head-tilt, WOBBLE CRT shear & ear whip */
    for (y = 0; y < 24; y += bs) {
        f32 shear = wob * 13.0f * sin_turns(wob_ph + (f32)y * 0.055f) + ((f32)y - 12.0f) * cs * tilt;
        f32 ear_dy = y < 6 ? clampf(-hopv * 0.020f, -8.0f, 8.0f) : 0.0f;
        f32 jaw_dy = (bork_jaw && y >= 18) ? 5.0f * bork_bark : 0.0f;
        if (zflash > 0.30f && (y == 9 || y == 17))
            shear += (y == 9 ? -5.0f : 5.0f) * zflash;
        for (x = 0; x < 24; x += bs) {
            int c3 = 0, c2 = 0, c1 = 0, u, w, tot;
            f32 a, tilt_y = ((f32)x - 12.0f) * cs * tilt * 0.42f;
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
            if (bork_charge > 0.1f) a = sat(a + 0.25f * bork_charge);
            g_rect(x0 + (f32)x * cs * sx + shear + 0.6f, y0 + (f32)y * cs * sy + ear_dy + tilt_y + jaw_dy + 0.6f,
                   (f32)bs * cs * sx - 1.2f, (f32)bs * cs * sy - 1.2f, a);
        }
    }

    /* Crisp dark nose cutout (rows 14..15, cols 10..13) */
    {
        f32 nsh = wob * 13.0f * sin_turns(wob_ph + 14.5f * 0.055f) + 2.5f * cs * tilt;
        f32 nx = x0 + 10.0f * cs * sx + nsh, ny = y0 + 14.0f * cs * sy;
        g_mode(G_PAINT);
        g_rect(nx, ny, 4.0f * cs * sx, 2.0f * cs * sy, 0.0f);
        g_mode(G_MAX);
        g_rect(nx + 3.0f, ny + 2.5f, 4.0f * cs * sx - 6.0f, 2.8f, 0.34f);
    }

    /* Cut clean dark eye sockets + snarling mouth cavity when CRUNCH blurs pixels (res < 24) */
    if (res < 24) {
        f32 ey_row = up ? 10.0f : 11.0f;
        f32 esh = wob * 13.0f * sin_turns(wob_ph + ey_row * 0.055f) + (ey_row - 12.0f) * cs * tilt;
        f32 msh = wob * 13.0f * sin_turns(wob_ph + 18.0f * 0.055f) + 6.0f * cs * tilt;
        g_mode(G_PAINT);
        g_rect(x0 + 6.0f * cs * sx + esh, y0 + 9.0f * cs * sy, 4.0f * cs * sx, 3.0f * cs * sy, 0.0f);
        g_rect(x0 + 14.0f * cs * sx + esh, y0 + 9.0f * cs * sy, 4.0f * cs * sx, 3.0f * cs * sy, 0.0f);
        if (!bork_jaw)
            g_rect(x0 + (12.0f - (f32)mouth_w * 0.6f) * cs * sx + msh, y0 + 17.0f * cs * sy,
                   (f32)mouth_w * 1.2f * cs * sx, (open ? 2.4f : 1.1f) * cs * sy, 0.0f);
        g_mode(G_MAX);
    }

    /* Bork maw interior void + roaring sonic core */
    if (bork_jaw) {
        f32 mx = x0 + 7.2f * cs * sx, my = y0 + 17.0f * cs * sy;
        f32 mw = 9.6f * cs * sx, mh = 3.2f * cs * sy + 4.0f * bork_bark;
        g_mode(G_PAINT);
        g_rect(mx, my, mw, mh, 0.0f);
        g_mode(G_ADD);
        g_glow(x0 + 12.0f * cs * sx, my + mh * 0.5f, 34.0f, 0.65f * bork_bark);
        g_mode(G_MAX);
    }

    /* Glowing menacing laser slit eyes that track pitch, lift on loud notes, flare in overdrive, and blink */
    {
        f32 ey_row = up ? 10.0f : 11.0f;
        f32 esh = wob * 13.0f * sin_turns(wob_ph + ey_row * 0.055f) + (ey_row - 12.0f) * cs * tilt;
        f32 elx = x0 + (8.0f + look_x * 0.8f) * cs * sx + esh;
        f32 erx = x0 + (16.0f + look_x * 0.8f) * cs * sx + esh;
        f32 ely = y0 + ey_row * cs * sy - 4.0f * cs * tilt * 0.42f;
        f32 ery = y0 + ey_row * cs * sy + 4.0f * cs * tilt * 0.42f;
        if (!blinking) {
            f32 eg = 0.62f + 0.38f * sat(lvl + zflash * 0.5f + bork_charge);
            g_mode(G_ADD);
            g_glow(elx, ely, 17.0f + 5.0f * zflash + 22.0f * bork_charge, minf(1.0f, eg * (0.72f + 0.55f * bork_charge)));
            g_glow(erx, ery, 17.0f + 5.0f * zflash + 22.0f * bork_charge, minf(1.0f, eg * (0.72f + 0.55f * bork_charge)));
            if (bork_charge > 0.15f) {
                g_beam(elx - 45.0f * bork_charge, ely - 12.0f * bork_charge,
                       elx + 28.0f * bork_charge, ely + 8.0f * bork_charge,
                       3.5f, 0.8f, 0.85f * bork_charge, 0.15f, 0.6f);
                g_beam(erx + 45.0f * bork_charge, ery - 12.0f * bork_charge,
                       erx - 28.0f * bork_charge, ery + 8.0f * bork_charge,
                       3.5f, 0.8f, 0.85f * bork_charge, 0.15f, 0.6f);
            }
            g_mode(G_MAX);
            g_line(elx - 7.5f, ely - 3.6f, elx + 7.5f, ely + 2.8f, 3.2f + 1.5f * bork_charge, 1.0f);
            g_line(erx - 7.5f, ery + 2.8f, erx + 7.5f, ery - 3.6f, 3.2f + 1.5f * bork_charge, 1.0f);
        } else {
            g_line(elx - 6.5f, ely, elx + 6.5f, ely, 2.0f, 0.55f);
            g_line(erx - 6.5f, ery, erx + 6.5f, ery, 2.0f, 0.55f);
        }
    }

    /* ZAP: full-height high-voltage lightning bolts & shooting chevrons across the wings (0..240) */
    if (absf(zap) >= 0.06f || bork_charge > 0.25f) {
        f32 dir = zap > 0.0f ? -1.0f : 1.0f, fly = (1.0f - zflash) * (1.0f - zflash);
        f32 a0 = maxf(0.45f + 0.55f * zflash, bork_charge * 0.95f);
        int nz = absf(zap) >= 0.06f ? iclamp((int)(absf(zap) * 4.0f) + 1, 1, 4) : 0, side;
        for (side = 0; side < 2; side++) {
            f32 earx = x0 + (side ? 21.0f : 3.0f) * cs * sx;
            f32 eary = y0 + 2.0f * cs * sy;
            f32 edgex = side ? 238.0f : 2.0f;
            if (zflash > 0.15f || absf(zap) > 0.4f || bork_charge > 0.30f) {
                uint32_t sd = spark_seed + (uint32_t)(maxf(0.0f, vis->t) * 20.0f) * 29u + (uint32_t)side * 41u;
                f32 edgey = bork_charge > 0.30f
                          ? 22.0f + 50.0f * ((f32)(hash2((int)sd, side) & 255u) * (1.0f / 256.0f))
                          : 22.0f + 90.0f * (1.0f - fly);
                pip_bolt(earx, eary, edgex, edgey, 6.0f + 8.0f * absf(zap) + 6.0f * bork_charge, 6,
                         1.5f + zflash + bork_charge, maxf(a0 * 0.85f, bork_charge * 0.95f), sd);
            }
            for (i = 0; i < nz; i++) {
                f32 cx = side ? 226.0f : 14.0f;
                f32 cy = 112.0f - dir * ((f32)i - 0.5f * (f32)(nz - 1)) * 22.0f;
                cy += dir * (zflash > 0.0f ? (fly - 1.0f) * 32.0f : 0.0f) + dir * 3.0f * sin_turns(vis->t * 1.2f + (f32)i * 0.17f);
                g_rect(cx - 2.0f, cy + dir * 4.0f - 2.0f, 4.0f, 4.0f, a0);
                g_rect(cx - 6.0f, cy - 2.0f, 4.0f, 4.0f, a0);
                g_rect(cx + 2.0f, cy - 2.0f, 4.0f, 4.0f, a0);
                g_rect(cx - 10.0f, cy - dir * 4.0f - 2.0f, 4.0f, 4.0f, a0 * 0.8f);
                g_rect(cx + 6.0f, cy - dir * 4.0f - 2.0f, 4.0f, 4.0f, a0 * 0.8f);
            }
        }
    }

    /* BORK OVERDRIVE OVERLAY: Concentric Sonic Shockwaves & Brutalist Bark Typography */
    if (bork_env > 0.02f) {
        f32 scx = x0 + 12.0f * cs * sx;
        f32 scy = y0 + 17.5f * cs * sy;
        for (i = 0; i < 3; i++) {
            f32 du = u_egg - BARK_U[i];
            if (du >= 0.0f && du < 0.40f) {
                f32 u = du / 0.40f;
                f32 eu = ease_out(u);
                f32 r = 24.0f + eu * 185.0f;
                f32 a = (1.0f - u) * bork_env;
                f32 oct[16];
                int k;
                g_ring(scx, scy, r, 3.2f * (1.0f - u * 0.6f) + 1.0f, sat(a * 1.15f));
                g_ring(scx, scy, r * 0.72f, 1.6f, a * 0.72f);
                for (k = 0; k < 8; k++) {
                    f32 an = (f32)k * 0.125f + (f32)i * 0.06f;
                    oct[2 * k]     = scx + cos_turns(an) * (r * 0.92f);
                    oct[2 * k + 1] = scy + sin_turns(an) * (r * 0.92f);
                }
                g_poly(oct, 8, 1, 1.5f, a * 0.85f);
                g_arc(scx, scy, r * 0.82f, -0.11f, 0.11f, 2.6f, sat(a * 1.1f));
                g_arc(scx, scy, r * 0.82f, 0.39f, 0.61f, 2.6f, sat(a * 1.1f));
            }
        }
        if (bork_bark > 0.05f || (bork_idx >= 0 && u_egg <= 0.78f)) {
            f32 pulse = maxf(bork_bark, 0.35f * bork_env);
            f32 sz = 18.0f + 5.0f * pulse;
            f32 ty_top = 8.0f + 3.0f * (1.0f - pulse);
            g_mode(G_PAINT);
            g_rect(70.0f, ty_top - 2.0f, 100.0f, sz + 4.0f, 0.0f);
            g_mode(G_MAX);
            g_rect(72.0f, ty_top, 96.0f, sz, 0.16f * pulse);
            g_text(122.0f, ty_top + 2.0f, "BORK!", sz, 2.4f, 0.40f * pulse, 1);
            g_text(120.0f, ty_top, "BORK!", sz, 2.8f, sat(pulse * 1.25f), 1);
        }
    }

    /* NOISE algo: full-screen CRT dropout tears + static flecks */
    if (vis->algo == 6) {
        uint32_t ns = (uint32_t)(vis->t * 24.0f) * 2654435761u + 17u;
        int k;
        g_mode(G_PAINT);
        for (k = 0; k < 4; k++) {
            f32 ty = rng_f(&ns) * 218.0f;
            f32 tw = 50.0f + rng_f(&ns) * 150.0f;
            g_rect(rng_f(&ns) * (240.0f - tw), ty, tw, 2.0f, 0.0f);
        }
        g_mode(G_MAX);
        for (k = 0; k < 22; k++) {
            f32 sx_ = rng_f(&ns) * 240.0f, sy_ = rng_f(&ns) * 224.0f;
            g_rect(sx_, sy_, 2.5f, 2.5f, 0.35f + 0.5f * rng_f(&ns));
        }
    }

    /* Full-screen bouncing pixel sparks */
    for (i = 0; i < NBIT; i++) {
        if (bits[i].life <= 0.0f)
            continue;
        bits[i].vy += 520.0f * dt;
        bits[i].x += bits[i].vx * dt;
        bits[i].y += bits[i].vy * dt;
        if (bits[i].x < 3.0f) { bits[i].x = 3.0f; bits[i].vx = absf(bits[i].vx) * 0.8f; }
        if (bits[i].x > 237.0f) { bits[i].x = 237.0f; bits[i].vx = -absf(bits[i].vx) * 0.8f; }
        bits[i].life -= dt * 0.82f;
        if (bits[i].y > 205.0f)
            bits[i].life = 0.0f;
        else
            g_rect(bits[i].x - 3.5f, bits[i].y - 3.5f, 7.0f, 7.0f, sat(bits[i].life * 1.6f));
    }

    /* Crisp full-width stepped chiptune scope wave cleanly above draw_seq_mark() (y=203..223) */
    {
        f32 step = 6.0f + (f32)(bs - 1) * 3.0f, py = 213.0f, gain = 70.0f;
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
            f32 v = clampf(vis->scope[idx] * gain, -12.0f, 12.0f);
            f32 yy = 213.0f - (f32)ifloor(v / 3.0f + 0.5f) * 3.0f, xx = -6.0f + (f32)i * step;
            f32 a = vis->level > 0.004f ? 1.0f : 0.42f;
            if (have)
                g_line(xx, py, xx, yy, 2.0f, a);
            g_line(xx, yy, xx + step, yy, 2.0f, a);
            py = yy;
            have = 1;
        }
    }
    g_origin(0.0f, 0.0f);
}

const InstDef inst_pip = {
    "PIP",
    {200, 255, 74},
    {"SHAPE", "WOBBLE", "ZAP", "CRUNCH"},
    {"8BIT PULSE", "4BIT SUB", "CHIP PWM", "CHIP ARP", "C64 SYNC", "OPL2 FM", "LFSR NOISE", "RAVE CHIP", "HYPER CHIP"},
    {{35, 20, 50, 0}, 0, {0, 30, 70, 22}, {0, 55, 0, 0}, {22, 3, 12, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.2f,
    pip_block, pip_note, pip_render, pip_post, pip_draw,
};
