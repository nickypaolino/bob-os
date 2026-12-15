/* h1 - SLAB: 1-voice paraphonic chord & tape stab.
 * Four chord oscillators inside a single Voice feed a 24 dB resonant SVF and a 2 KB stereo
 * tape/chorus post-stage, leaving 7 other voices free in the pool for drums, bass, and leads.
 *
 *   K1 SHAPE   oscillator morph / tine & unison spread  roof slant & bevel angle
 *   K2 CUTOFF  24 dB SVF filter cutoff                  sky light shafts & face brightness
 *   K3 RESO    filter resonance & stab punch            standing-wave strata & crown halo
 *   K4 TAPE    stereo BBD chorus, wow & tape warmth     sway, echo ghosts, glitch shear
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static const f32 SLAB_CHORDS[NALGO][4] = {
    { 0.0f,  3.0f,  7.0f, 10.0f},   /* MIN7 */
    { 0.0f,  3.0f, 10.0f, 14.0f},   /* MIN9 */
    { 0.0f,  4.0f,  7.0f, 11.0f},   /* MAJ7 */
    { 0.0f,  3.0f,  7.0f, 10.0f},   /* TINE m7 */
    { 0.0f,  5.0f,  7.0f, 12.0f},   /* SUS4 */
    { 0.0f,  3.0f, 10.0f, 17.0f},   /* MIN11 */
    {-12.0f, 0.0f,  7.0f, 12.0f},   /* 5TH */
    { 0.0f,  3.0f,  6.0f,  9.0f},   /* DIM */
    { 0.0f,  0.0f,  0.0f,  0.0f},   /* UNISON */
};

static struct {
    int algo;
    f32 shape, cutoff, reso, tape, wow;
} S;

static f32 slab_wow_ph, slab_flut_ph;

static SMALL void slab_block(const Blk *b)
{
    f32 dt = b->step;
    S.algo = (uint32_t)b->algo < NALGO ? b->algo : 0;
    S.shape = b->k[0];
    S.cutoff = b->k[1];
    S.reso = b->k[2];
    S.tape = b->k[3];
    slab_wow_ph = fractf(slab_wow_ph + 0.58f * dt);
    slab_flut_ph = fractf(slab_flut_ph + 5.9f * dt);
    S.wow = S.tape * S.tape * (0.28f * tsin(slab_wow_ph) + 0.06f * tsin(slab_flut_ph));
}

static SMALL void slab_note(Voice *v, const Blk *b)
{
    int i;
    (void)b;
    if (!v->u[0])
        v->u[0] = 0x51ABCA57u + v->idx * 5113u;
    if (v->env < 0.001f) {
        for (i = 0; i < 4; i++)
            v->ph[i] = fractf(v->r1 * (f32)(i + 1) * 0.29f + v->r2 * (f32)i * 0.17f);
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
        v->s[6] = 0.0f;
        v->s[7] = 0.0f;
    }
    v->s[4] = 1.0f;                              /* filter stab envelope */
    v->s[5] = 1.0f;                              /* tine / transient punch */
}

static void slab_render(Voice *v, const Blk *b, f32 *out, int n)
{
    static const f32 MICRO_DET[4] = {-0.045f, 0.020f, -0.020f, 0.045f};
    static const f32 UNI_DET[4]   = {-1.00f, -0.34f,  0.34f,  1.00f};
    Svf f1, f2;
    int algo = S.algo, i, k;
    f32 dt = (f32)n * b->isr;
    f32 vel_n = (f32)v->vel * (1.0f / 127.0f);
    f32 stab = v->s[4], tine_e = v->s[5], dc = v->s[6];
    f32 pitch, cut, q1, q2, shape = S.shape, tape = S.tape;
    f32 duty, saw_mix, shim, tine_idx;
    f32 d[4], p[4], h7[4];

    v->s[7] += (rng_s(&v->u[0]) - v->s[7]) * 0.005f;
    pitch = v->pitch + b->bend + S.wow + v->s[7] * tape * 0.14f;

    /* 24 dB resonant SVF */
    cut = 62.0f * exp2fx(S.cutoff * 7.5f +
                         (1.1f + 2.8f * S.cutoff + 1.4f * S.reso) * (0.35f + 0.65f * vel_n) * stab +
                         (pitch - 60.0f) * (1.0f / 26.0f));
    cut = clampf(cut, 35.0f, 15200.0f);
    q1 = 0.72f + S.reso * S.reso * 3.4f;
    q2 = 0.75f + S.reso * S.reso * 5.2f;
    svf_set(&f1, cut, q1, b->isr);
    svf_set(&f2, cut, q2, b->isr);

    for (k = 0; k < 4; k++) {
        f32 det = algo == 8
            ? UNI_DET[k] * (0.04f + 0.30f * shape)
            : MICRO_DET[k] * (0.5f + 1.4f * shape);
        f32 note_k = pitch + SLAB_CHORDS[algo][k] + det;
        d[k] = clampf(mtof(note_k) * b->isr, 0.0001f, 0.45f);
        p[k] = v->ph[k];
        h7[k] = sat((0.44f - d[k] * 7.0f) * 8.0f);
    }

    duty = 0.50f - 0.32f * sat(shape * 1.4f);
    saw_mix = sat((shape - 0.25f) * 1.6f);
    shim = sat((shape - 0.72f) * (1.0f / 0.28f));
    tine_idx = (0.35f + 1.45f * shape) * VEL_FM(v);

    for (i = 0; i < n; i++) {
        f32 sum = 0.0f, lo1, bp1, lo2, bp2;
        if (algo == 3) {                         /* TINE m7: Rhodes / electric piano chord */
            f32 mod_amt = tine_idx * (0.25f + 0.55f * stab);
            f32 tine_amt = tine_e * (0.38f * shape + 0.16f);
            for (k = 0; k < 4; k++) {
                f32 body = tsin(p[k] + mod_amt * tsin(p[k]));
                f32 tine = tine_amt * h7[k] * tsin(p[k] * 7.0f);
                sum += body * 0.32f + tine * 0.25f;
            }
        } else {
            f32 pulse_w = 1.0f - saw_mix;
            for (k = 0; k < 4; k++) {
                f32 w = pulse_w * pulse_bl(p[k], d[k], duty) + saw_mix * saw_bl(p[k], d[k]);
                if (shim > 0.0f)
                    w += 0.24f * shim * saw_bl(fractf(p[k] * 2.0f), minf(d[k] * 2.0f, 0.45f));
                sum += w * 0.46f;
            }
        }

        /* 24 dB cascaded trapezoidal SVF with warm inter-stage tape compression */
        SVF_TICK(f1, &v->s[0], sum, lo1, bp1);
        (void)bp1;
        lo1 = softclip(lo1 * (1.0f + 0.65f * tape)) * (1.0f / (1.0f + 0.22f * tape));
        SVF_TICK(f2, &v->s[2], lo1, lo2, bp2);
        (void)bp2;

        lo2 = softclip(lo2 * 0.75f) * 1.33f;
        dc += (lo2 - dc) * 0.0012f;
        out[i] = lo2 - dc;

        for (k = 0; k < 4; k++) {
            p[k] += d[k];
            if (p[k] >= 1.0f)
                p[k] -= 1.0f;
        }
    }

    for (k = 0; k < 4; k++)
        v->ph[k] = p[k];
    if (absf(v->s[0]) < 1.0e-12f) v->s[0] = 0.0f;
    if (absf(v->s[1]) < 1.0e-12f) v->s[1] = 0.0f;
    if (absf(v->s[2]) < 1.0e-12f) v->s[2] = 0.0f;
    if (absf(v->s[3]) < 1.0e-12f) v->s[3] = 0.0f;
    if (absf(dc) < 1.0e-12f) dc = 0.0f;

    v->s[4] = stab * exp2fx(-dt * 1.442695f / 0.175f);
    v->s[5] = tine_e * exp2fx(-dt * 1.442695f / 0.075f);
    if (v->s[4] < 1.0e-6f) v->s[4] = 0.0f;
    if (v->s[5] < 1.0e-6f) v->s[5] = 0.0f;
    v->s[6] = dc;
}

/* ---- stereo tape/chorus post (2 KB .bss delay buffer) ------------------------------------ */
#define SLAB_CH_N 256u
static f32 ch_buf[2][SLAB_CH_N];
static uint32_t ch_w;
static f32 ch_lfo_ph, ch_flut_ph, ch_lp_l, ch_lp_r, slab_sub_l, slab_sub_r;
static f32 ch_dl_prev = 100.0f, ch_dr_prev = 100.0f;

static void slab_post(const Blk *b, f32 *l, f32 *r, int n)
{
    f32 tape = S.tape;
    f32 xk = onepole_k(1.0f / (H1_TAU * 140.0f), b->sr);
    f32 dt = (f32)n * b->isr;
    f32 wet = 0.24f + 0.48f * tape;
    f32 dry = 1.0f - 0.35f * wet;
    f32 drv = 1.0f + 1.5f * tape * tape;
    f32 inv = 1.0f / (1.0f + 0.58f * tape * tape);
    f32 lp_cut = 14500.0f * exp2fx(-tape * 1.35f);
    f32 lp_k = onepole_k(1.0f / (H1_TAU * lp_cut), b->sr);
    f32 depth = 22.0f + 56.0f * tape;
    f32 dl_tgt, dr_tgt, dl, dr, ddl, ddr, inv_n = 1.0f / (f32)n;
    int i;

    ch_lfo_ph = fractf(ch_lfo_ph + (0.42f + 0.55f * tape) * dt);
    ch_flut_ph = fractf(ch_flut_ph + 5.7f * dt);

    {
        f32 mod = tsin(ch_lfo_ph);
        f32 flut = 4.5f * tape * tape * tsin(ch_flut_ph);
        dl_tgt = clampf(104.0f + depth * mod + flut, 6.0f, (f32)(SLAB_CH_N - 4u));
        dr_tgt = clampf(104.0f - depth * mod - flut * 0.7f, 6.0f, (f32)(SLAB_CH_N - 4u));
    }

    dl = ch_dl_prev;
    dr = ch_dr_prev;
    ddl = (dl_tgt - dl) * inv_n;
    ddr = (dr_tgt - dr) * inv_n;
    ch_dl_prev = dl_tgt;
    ch_dr_prev = dr_tgt;

    for (i = 0; i < n; i++) {
        f32 xl = l[i], xr = r[i], sub, hl, hr;
        f32 pos_l, pos_r, cl, cr;
        int32_t il, ir;
        uint32_t i0, i1;
        f32 fl, fr;

        slab_sub_l += (xl - slab_sub_l) * xk;
        slab_sub_r += (xr - slab_sub_r) * xk;
        sub = 0.5f * (slab_sub_l + slab_sub_r);
        hl = xl - slab_sub_l;
        hr = xr - slab_sub_r;

        ch_buf[0][ch_w] = hl;
        ch_buf[1][ch_w] = hr;

        pos_l = (f32)SLAB_CH_N + (f32)ch_w - dl;
        il = ifloor(pos_l);
        fl = pos_l - (f32)il;
        i0 = (uint32_t)il & (SLAB_CH_N - 1u);
        i1 = (i0 + 1u) & (SLAB_CH_N - 1u);
        cl = ch_buf[0][i0] + (ch_buf[0][i1] - ch_buf[0][i0]) * fl;

        pos_r = (f32)SLAB_CH_N + (f32)ch_w - dr;
        ir = ifloor(pos_r);
        fr = pos_r - (f32)ir;
        i0 = (uint32_t)ir & (SLAB_CH_N - 1u);
        i1 = (i0 + 1u) & (SLAB_CH_N - 1u);
        cr = ch_buf[1][i0] + (ch_buf[1][i1] - ch_buf[1][i0]) * fr;

        ch_w = (ch_w + 1u) & (SLAB_CH_N - 1u);
        dl += ddl;
        dr += ddr;

        f32 ol = softclip((sub + hl * dry + cr * wet) * drv) * inv;
        f32 or_ = softclip((sub + hr * dry + cl * wet) * drv) * inv;

        ch_lp_l += (ol - ch_lp_l) * lp_k;
        ch_lp_r += (or_ - ch_lp_r) * lp_k;
        l[i] = ch_lp_l;
        r[i] = ch_lp_r;
    }

    if (absf(ch_lp_l) < 1.0e-12f) ch_lp_l = 0.0f;
    if (absf(ch_lp_r) < 1.0e-12f) ch_lp_r = 0.0f;
    if (absf(slab_sub_l) < 1.0e-12f) slab_sub_l = 0.0f;
    if (absf(slab_sub_r) < 1.0e-12f) slab_sub_r = 0.0f;
}

/* ---- picture: Option A — Brutalist Concrete Monoliths ----------------------------------- */
#define OPTA_FLOOR_Y 190.0f

typedef struct SlabState {
    uint32_t seen_notes;
    uint32_t seen_ser[NVOICE];
    f32 h[4], hv[4];
    f32 flash[4];
    f32 frac[4];
    f32 echo_h[4][2];
    f32 echo_a[4][2];
    f32 lev_s;
    f32 beat_s;
    f32 axe_t;
    f32 axe_v;
} SlabState;

static SlabState sA;
static uint32_t slab_egg_seen;
static f32 slab_egg_t, slab_egg_cd, slab_egg_clk, slab_last_stab, slab_st[5];
static int slab_si, slab_sn;

static APART f32 slab_egg_env(f32 f, f32 f_in0, f32 f_in1, f32 f_out0, f32 f_out1)
{
    if (f < f_in0 || f > f_out1) return 0.0f;
    if (f < f_in1) return smooth01((f - f_in0) / (f_in1 - f_in0));
    if (f > f_out0) return 1.0f - smooth01((f - f_out0) / (f_out1 - f_out0));
    return 1.0f;
}

static APART void slab_quad_fillv(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3,
                                  f32 ya, f32 a, f32 yb, f32 b)
{
    f32 p[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    g_fillv(p, 4, ya, a, yb, b);
}

static APART void draw_fracture(f32 cx, f32 top_y, f32 bot_y, f32 half_w, int idx, f32 intensity, f32 tape_jit)
{
    static const f32 PAT[4][7] = {
        { 0.05f, -0.28f,  0.16f, -0.36f,  0.08f, -0.18f,  0.02f},
        {-0.10f,  0.24f, -0.18f,  0.34f, -0.12f,  0.22f, -0.05f},
        { 0.12f, -0.16f,  0.30f, -0.10f,  0.26f, -0.24f,  0.06f},
        {-0.04f,  0.32f, -0.22f,  0.14f, -0.32f,  0.12f, -0.08f},
    };
    f32 span, px[7], py[7];
    int k;

    if (intensity < 0.03f || bot_y - top_y < 16.0f)
        return;
    span = bot_y - top_y;
    for (k = 0; k < 7; k++) {
        f32 u = (f32)k / 6.0f;
        f32 jit = (k > 0 && k < 6) ? tape_jit * sin_turns(u * 2.0f + (f32)idx * 0.27f) : 0.0f;
        px[k] = cx + PAT[idx][k] * half_w * 0.68f + jit;
        py[k] = top_y + 5.0f + u * (span - 9.0f);
    }
    for (k = 0; k < 6; k++) {
        f32 a_seg = intensity * (0.75f + 0.25f * (1.0f - (f32)k / 6.0f));
        g_beam(px[k], py[k], px[k + 1], py[k + 1], 4.8f * a_seg + 1.0f, 3.4f * a_seg + 1.0f,
               a_seg * 0.45f, a_seg * 0.36f, 1.0f);
        g_line(px[k], py[k], px[k + 1], py[k + 1], 0.9f + 0.75f * a_seg, sat(a_seg * 1.15f));
    }
    {
        int b = 2 + (idx & 1);
        f32 sx = px[b] + ((idx & 1) ? -half_w * 0.34f : half_w * 0.36f);
        f32 sy = py[b] + span * 0.14f;
        g_line(px[b], py[b], sx, sy, 0.8f, sat(intensity * 0.72f));
    }
}

static SMALL void slab_draw(const Vis *vis)
{
    static const f32 VOICE_H_BIAS[4] = {12.0f, -14.0f, 22.0f, -4.0f};
    f32 dt = vis->dt;
    f32 t = vis->t;
    f32 shape = vis->k[0];
    f32 cutoff = vis->k[1];
    f32 reso = vis->k[2];
    f32 tape = vis->k[3];
    int algo = (uint32_t)vis->algo < NALGO ? vis->algo : 0;
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 loop_ph = t * (1.0f / 2.4f);
    f32 dim_t = 0.0f, egg_f = 0.0f;
    int act[NVOICE], n_act = 0, newest = -1, i, g, e, s, r;
    uint32_t best_ser = 0;
    int note_hit;

    if (vis->fresh) {
        uint8_t *p = (uint8_t *)&sA;
        for (i = 0; i < (int)sizeof sA; i++)
            p[i] = 0;
        sA.seen_notes = vis->notes;
        for (i = 0; i < NVOICE; i++)
            sA.seen_ser[i] = vis->v[i].serial;
        for (i = 0; i < 4; i++)
            sA.h[i] = 74.0f + VOICE_H_BIAS[i] * 0.5f;
        slab_egg_seen = vis->hand;
        slab_egg_t = slab_egg_cd = 0.0f;
        slab_egg_clk = 1.0f;
        slab_last_stab = -1.0f;
        slab_si = slab_sn = 0;
    }

    slab_egg_clk += dt;
    if (slab_egg_cd > 0.0f)
        slab_egg_cd = maxf(0.0f, slab_egg_cd - dt);
    if (slab_egg_t > 0.0f) {
        slab_egg_t = maxf(0.0f, slab_egg_t - dt);
        slab_egg_seen = vis->hand;
        slab_sn = 0;
        egg_f = 11.0f + (1.50f - slab_egg_t) * 20.0f;
        dim_t = slab_egg_env(egg_f, 11.0f, 16.0f, 32.0f, 39.0f);
    } else if (vis->hand != slab_egg_seen) {
        slab_egg_seen = vis->hand;
        if (slab_egg_cd <= 0.0f) {
            if ((slab_egg_clk - slab_last_stab) >= 0.04f) {
                slab_last_stab = slab_egg_clk;
                slab_st[slab_si] = slab_egg_clk;
                slab_si = (slab_si + 1) % 5;
                if (slab_sn < 5)
                    slab_sn++;
                if (slab_sn >= 5 && (slab_egg_clk - slab_st[slab_si]) <= 1.5f && EGGS_ON) {
                    slab_egg_t = 1.50f;
                    slab_egg_cd = 4.0f;
                    slab_sn = 0;
                    egg_f = 11.0f;
                    dim_t = 0.0f;
                }
            }
        } else {
            slab_sn = 0;
        }
    }

    sA.lev_s += (sat(vis->level * 1.4f) - sA.lev_s) * minf(1.0f, dt * 8.0f);
    sA.beat_s += (beat_p - sA.beat_s) * minf(1.0f, dt * 16.0f);

    /* Gather live SLAB voices only (vis->v[i].on is cleared for other instruments) */
    for (i = 0; i < NVOICE; i++) {
        if (vis->v[i].on) {
            act[n_act++] = i;
            if (newest < 0 || vis->v[i].serial >= best_ser) {
                best_ser = vis->v[i].serial;
                newest = i;
            }
        }
    }

    note_hit = vis->notes != sA.seen_notes;
    sA.seen_notes = vis->notes;

    for (i = 0; i < 4; i++) {
        const VVoice *vv = n_act > 1 ? &vis->v[act[i % n_act]] : (newest >= 0 ? &vis->v[newest] : 0);
        int trig = 0;
        f32 vel_n = 0.85f, pitch_i = vis->last_pitch + SLAB_CHORDS[algo][i], env_i = 0.0f;
        f32 idle_h, pitch_boost, target_h;

        if (vv) {
            vel_n = (f32)vv->vel * (1.0f / 127.0f);
            pitch_i = vv->pitch + SLAB_CHORDS[algo][i] * (n_act > 1 ? 0.5f : 1.0f);
            env_i = vv->env;
            if (n_act > 1) {
                int vi = act[i % n_act];
                if (vv->serial != sA.seen_ser[vi])
                    trig = 1;
            } else if (note_hit || vv->serial != sA.seen_ser[newest]) {
                trig = 1;
            }
        } else if (note_hit) {
            trig = 1;
        }

        if (trig) {
            sA.echo_h[i][1] = sA.echo_h[i][0];
            sA.echo_a[i][1] = sA.echo_a[i][0];
            sA.echo_h[i][0] = maxf(sA.h[i], 116.0f + vel_n * 38.0f + VOICE_H_BIAS[i] * 0.6f);
            sA.echo_a[i][0] = 0.62f * (0.35f + 0.65f * tape);

            sA.hv[i] += 760.0f + 360.0f * vel_n;
            sA.flash[i] = 0.78f + 0.22f * vel_n;
            sA.frac[i] = 0.85f + 0.15f * vel_n;
            sA.axe_t = 1.0f;
            sA.axe_v = maxf(sA.axe_v, 0.55f + 0.45f * vel_n);
        }

        idle_h = 62.0f + VOICE_H_BIAS[i] * 0.45f + 10.0f * sin_turns(loop_ph + (f32)i * 0.22f) + 8.0f * beat_p;
        pitch_boost = pitch_i > 10.0f ? clampf((pitch_i - 42.0f) * 1.3f, -4.0f, 24.0f) : 0.0f;
        target_h = idle_h + env_i * (86.0f + 18.0f * cutoff + pitch_boost + VOICE_H_BIAS[i]);
        target_h = clampf(target_h, 42.0f, 182.0f);

        spring_z(&sA.h[i], &sA.hv[i], target_h, 13.5f, 0.54f, dt);
        sA.h[i] = clampf(sA.h[i], 36.0f, 184.0f);

        sA.flash[i] = maxf(0.0f, sA.flash[i] - dt * 3.1f);
        sA.frac[i] = maxf(0.0f, sA.frac[i] - dt * (1.40f - 0.60f * tape));

        for (e = 0; e < 2; e++) {
            sA.echo_a[i][e] = maxf(0.0f, sA.echo_a[i][e] - dt * (1.35f - 0.65f * tape) * (e == 0 ? 1.0f : 1.25f));
            sA.echo_h[i][e] += (target_h * 0.92f - sA.echo_h[i][e]) * minf(1.0f, dt * 1.5f);
        }
    }
    for (i = 0; i < NVOICE; i++)
        sA.seen_ser[i] = vis->v[i].serial;
    sA.axe_t = maxf(0.0f, sA.axe_t - dt * 2.15f);
    if (sA.axe_t <= 0.01f)
        sA.axe_v = 0.0f;

    /* Hidden Easter Egg: Infinite Receding Brutalist Perspective Hall */
    if (dim_t > 0.05f) {
        f32 vx = 120.0f + 5.0f * sin_turns(loop_ph * 2.0f) * tape;
        f32 vy = 104.0f;
        f32 zoom = fractf((egg_f - 11.0f) * 0.14f);
        int n_portals = 10;

        g_mode(G_ADD);
        g_glow(vx, vy, 96.0f, 0.38f * dim_t);
        g_mode(G_MAX);
        for (i = -3; i <= 3; i++) {
            f32 bx = 120.0f + (f32)i * 42.0f;
            g_line(vx, vy, bx, 240.0f, 1.0f, 0.25f * dim_t);
            g_line(vx, vy, bx, 0.0f, 1.0f, 0.18f * dim_t);
        }

        for (i = 0; i < n_portals; i++) {
            f32 u = ((f32)i + zoom) / (f32)n_portals;
            f32 sc = u * u * 1.18f + 0.04f;
            f32 hw = sc * 126.0f;
            f32 pw = hw * 0.46f;
            f32 yt = vy - sc * 98.0f;
            f32 yb = vy + sc * 96.0f;
            f32 lh = sc * 32.0f;
            f32 lum = (0.08f + 0.34f * u) * dim_t;
            f32 rim = (0.28f + 0.72f * u) * dim_t;
            f32 lx0 = vx - hw - pw, lx1 = vx - hw;
            f32 rx0 = vx + hw, rx1 = vx + hw + pw;

            g_mode(G_PAINT);
            slab_quad_fillv(lx0, yt - lh, lx1, yt - lh, lx1, yb, lx0, yb, yt - lh, lum, yb, lum * 0.3f);
            slab_quad_fillv(rx0, yt - lh, rx1, yt - lh, rx1, yb, rx0, yb, yt - lh, lum, yb, lum * 0.3f);
            slab_quad_fillv(lx0, yt - lh, rx1, yt - lh, rx1, yt, lx0, yt, yt - lh, lum * 0.6f, yt, lum * 1.25f);

            g_mode(G_MAX);
            g_line(lx1, yt, lx1, yb, 1.2f + 1.1f * u, rim);
            g_line(rx0, yt, rx0, yb, 1.2f + 1.1f * u, rim);
            g_line(lx1, yt, rx0, yt, 1.2f + 1.1f * u, rim);
            g_line(lx0, yb, lx1, yb, 1.0f, rim * 0.6f);
            g_line(rx0, yb, rx1, yb, 1.0f, rim * 0.6f);
            for (s = 1; s <= 2; s++) {
                f32 su = (f32)s / 3.0f;
                f32 sy = lerpf(yt, yb, su);
                g_line(lx0, sy, lx1, sy, 0.9f, rim * 0.45f);
                g_line(rx0, sy, rx1, sy, 0.9f, rim * 0.45f);
            }
        }

        for (e = 0; e < 2; e++) {
            f32 sw_u = fractf((egg_f - 12.0f) * 0.085f + (f32)e * 0.5f);
            f32 sc = sw_u * sw_u * 1.18f + 0.04f;
            f32 hw = sc * 124.0f, yt = vy - sc * 96.0f, yb = vy + sc * 94.0f;
            f32 sa = (1.0f - sw_u * 0.55f) * dim_t;
            g_mode(G_ADD);
            g_beam(vx - hw, yt, vx + hw, yt, 5.0f, 5.0f, sa * 0.75f, sa * 0.75f, 1.0f);
            g_beam(vx - hw, yb, vx + hw, yb, 5.0f, 5.0f, sa * 0.65f, sa * 0.65f, 1.0f);
            g_beam(vx - hw, yt, vx - hw, yb, 4.0f, 4.0f, sa * 0.75f, sa * 0.65f, 1.0f);
            g_beam(vx + hw, yt, vx + hw, yb, 4.0f, 4.0f, sa * 0.75f, sa * 0.65f, 1.0f);
            g_mode(G_MAX);
            g_line(vx - hw, yt, vx + hw, yt, 2.0f, sa);
            g_line(vx - hw, yb, vx + hw, yb, 2.0f, sa);
            g_line(vx - hw, yt, vx - hw, yb, 2.0f, sa);
            g_line(vx + hw, yt, vx + hw, yb, 2.0f, sa);
        }

        g_mode(G_ADD);
        g_glow(vx, vy, 26.0f, 0.85f * dim_t);
        g_mode(G_MAX);
        g_rect(vx - 3.0f, vy - 12.0f, 6.0f, 24.0f, 0.95f * dim_t);
        if (dim_t > 0.94f) {
            g_origin(0.0f, 0.0f);
            g_mode(G_MAX);
            return;
        }
    }

    /* 1. Dark atmospheric sky & CUTOFF light shafts in the narrow gaps */
    g_mode(G_ADD);
    {
        f32 sky_a = (0.03f + 0.26f * cutoff * cutoff + 0.18f * sA.lev_s) * (0.75f + 0.25f * beat_p);
        g_glow(120.0f, 34.0f - 16.0f * cutoff, 160.0f, sky_a * 0.52f);
        for (g = 0; g < 3; g++) {
            f32 gx = 60.0f + (f32)g * 60.0f;
            f32 ga = (0.02f + 0.28f * cutoff * cutoff + 0.24f * sA.lev_s) * (0.7f + 0.3f * sin_turns(loop_ph * 2.0f + (f32)g * 0.33f));
            g_beam(gx, 0.0f, gx, OPTA_FLOOR_Y, 8.0f + 16.0f * cutoff, 3.0f, ga * 0.72f, ga * 0.18f, 1.0f);
        }
    }

    /* 2. Dub-echo ghost monolith silhouettes trailing behind on stabs */
    g_mode(G_MAX);
    if (dim_t < 0.2f) {
        for (i = 0; i < 4; i++) {
            f32 x0 = (f32)i * 60.0f + (i == 0 ? 0.0f : 2.0f);
            f32 x1 = (f32)(i + 1) * 60.0f - (i == 3 ? 0.0f : 2.0f);
            for (e = 1; e >= 0; e--) {
                f32 ea = sA.echo_a[i][e];
                f32 eh, ey, shift, sx0, sx1;
                f32 poly[8];
                if (ea < 0.03f)
                    continue;
                eh = sA.echo_h[i][e];
                ey = OPTA_FLOOR_Y - eh;
                shift = ((i & 1) ? 1.0f : -1.0f) * (3.5f + 5.5f * (f32)(e + 1)) * (0.35f + 0.65f * tape);
                sx0 = x0 + shift;
                sx1 = x1 + shift;
                poly[0] = sx0; poly[1] = ey; poly[2] = sx1; poly[3] = ey;
                poly[4] = sx1; poly[5] = OPTA_FLOOR_Y; poly[6] = sx0; poly[7] = OPTA_FLOOR_Y;
                g_fillv(poly, 4, ey, ea * 0.40f, OPTA_FLOOR_Y, ea * 0.05f);
                g_line(sx0, ey, sx1, ey, 1.0f, ea * 0.75f);
            }
        }
    }

    /* 3. The 4 cohesive Brutalist Concrete Monoliths (0..240) */
    for (i = 0; i < 4; i++) {
        f32 tape_sway = tape * (1.0f + 2.8f * sA.lev_s + 1.5f * sA.flash[i]) *
                        sin_turns(loop_ph * 4.0f + (f32)i * 0.21f);
        f32 part_x = (i < 2 ? -1.0f : 1.0f) * 115.0f * dim_t;
        f32 base_x0 = (f32)i * 60.0f + (i == 0 ? -2.0f : 2.5f) + tape_sway * 0.65f + part_x;
        f32 base_x1 = (f32)(i + 1) * 60.0f - (i == 3 ? -2.0f : 2.5f) + tape_sway * 0.65f + part_x;
        f32 w = base_x1 - base_x0;
        f32 cx = 0.5f * (base_x0 + base_x1);
        f32 h = sA.h[i];
        f32 top_y = OPTA_FLOOR_Y - h;
        f32 fl = sA.flash[i];
        f32 fr = sA.frac[i];

        f32 slant = (shape - 0.22f) * 26.0f * ((i & 1) ? 1.0f : -1.0f);
        f32 top_yl = clampf(top_y + slant * 0.5f, 4.0f, OPTA_FLOOR_Y - 22.0f);
        f32 top_yr = clampf(top_y - slant * 0.5f, 4.0f, OPTA_FLOOR_Y - 22.0f);
        f32 top_ym = minf(top_yl, top_yr);
        f32 bevel_w = w * (0.14f + 0.24f * shape);

        f32 body[8];
        f32 top_lum = 0.14f + 0.36f * cutoff + 0.34f * fl;
        f32 bot_lum = 0.02f + 0.10f * cutoff + 0.12f * fl;
        body[0] = base_x0; body[1] = top_yl; body[2] = base_x1; body[3] = top_yr;
        body[4] = base_x1; body[5] = OPTA_FLOOR_Y; body[6] = base_x0; body[7] = OPTA_FLOOR_Y;
        g_mode(G_PAINT);
        g_fillv(body, 4, top_ym, top_lum, OPTA_FLOOR_Y, bot_lum);

        if (bevel_w > 3.0f) {
            f32 bx = (i < 2) ? (base_x1 - bevel_w) : (base_x0 + bevel_w);
            f32 b_poly[8];
            if (i < 2) {
                b_poly[0] = bx; b_poly[1] = lerpf(top_yl, top_yr, (bx - base_x0) / w);
                b_poly[2] = base_x1; b_poly[3] = top_yr;
                b_poly[4] = base_x1; b_poly[5] = OPTA_FLOOR_Y;
                b_poly[6] = bx; b_poly[7] = OPTA_FLOOR_Y;
            } else {
                b_poly[0] = base_x0; b_poly[1] = top_yl;
                b_poly[2] = bx; b_poly[3] = lerpf(top_yl, top_yr, (bx - base_x0) / w);
                b_poly[4] = bx; b_poly[5] = OPTA_FLOOR_Y;
                b_poly[6] = base_x0; b_poly[7] = OPTA_FLOOR_Y;
            }
            g_mode(G_MAX);
            g_fillv(b_poly, 4, top_ym, top_lum * 1.48f + 0.08f, OPTA_FLOOR_Y, bot_lum * 1.25f);
            g_line(bx, b_poly[1], bx, OPTA_FLOOR_Y, 0.9f, 0.22f + 0.28f * cutoff + 0.26f * fl);
        }

        for (s = 1; s <= 4; s++) {
            f32 u = (f32)s / 5.0f;
            f32 syl = lerpf(top_yl, OPTA_FLOOR_Y, u);
            f32 syr = lerpf(top_yr, OPTA_FLOOR_Y, u);
            f32 seam_a = (0.10f + 0.50f * reso) * (0.30f + 0.70f * (fl + cutoff * 0.55f)) * (1.0f - 0.55f * u);
            g_mode(G_PAINT);
            g_line(base_x0 + 1.0f, syl - 1.2f, base_x1 - 1.0f, syr - 1.2f, 1.2f, 0.0f);
            g_mode(G_MAX);
            g_line(base_x0 + 1.0f, syl, base_x1 - 1.0f, syr, 0.9f + 0.9f * reso, sat(seam_a));
        }

        if (tape > 0.30f && (fl > 0.08f || sA.lev_s > 0.25f)) {
            f32 gy = lerpf(top_ym + 8.0f, OPTA_FLOOR_Y - 12.0f, fractf(loop_ph * 3.0f + (f32)i * 0.37f));
            f32 gdx = tape * 8.0f * sin_turns(loop_ph * 7.0f + (f32)i * 0.41f);
            g_mode(G_ADD);
            g_beam(base_x0 + gdx, gy, base_x1 + gdx, gy, 3.2f, 3.2f, 0.35f * tape, 0.35f * tape, 1.0f);
        }

        {
            f32 rim_a = sat(0.40f + 0.36f * cutoff + 0.45f * fl + 0.16f * sA.beat_s);
            g_mode(G_MAX);
            g_line(base_x0, top_yl, base_x1, top_yr, 1.8f + 1.5f * fl, rim_a);
            g_line(base_x0, top_yl, base_x0, OPTA_FLOOR_Y, 1.1f, rim_a * 0.60f);
            g_line(base_x1, top_yr, base_x1, OPTA_FLOOR_Y, 1.1f, rim_a * 0.60f);

            if (reso > 0.18f) {
                f32 halo_y = top_ym - 4.0f - 6.0f * fl;
                if (halo_y > 2.0f) {
                    g_mode(G_ADD);
                    g_beam(base_x0 + 3.0f, halo_y, base_x1 - 3.0f, halo_y,
                           2.0f + 3.8f * reso, 2.0f + 3.8f * reso,
                           reso * (0.28f + 0.48f * fl), reso * (0.28f + 0.48f * fl), 1.0f);
                }
            }
        }

        g_mode(G_ADD);
        draw_fracture(cx, top_ym, OPTA_FLOOR_Y, w * 0.5f, i,
                      sat(fr * (0.68f + 0.42f * cutoff) + reso * 0.16f * sA.lev_s),
                      tape * 2.4f);
    }

    /* 4. Carve clean pitch-black 3px architectural gutters between slabs */
    if (dim_t < 0.05f) {
        g_mode(G_PAINT);
        for (g = 0; g < 3; g++) {
            f32 gx = 58.5f + (f32)g * 60.0f;
            g_rect(gx, 0.0f, 3.0f, OPTA_FLOOR_Y, 0.0f);
        }

        /* 4b. STAB Mock 2: Diagonal Void Slash & Cyber-Axe cleaving the stone monoliths */
        {
            f32 at = sA.axe_t;
            f32 av = at > 0.01f ? maxf(0.65f, sA.axe_v) : 0.35f;
            f32 p = 1.0f - at;                            /* 0 at impact -> 1 at rest */
            f32 swing = at > 0.01f ? smooth01(minf(1.0f, p * 4.2f)) : 0.0f;
            f32 cleave_a = at > 0.01f ? sat(at * 1.35f) * av : 0.0f;

            /* Diagonal cleave across all 4 monoliths: upper-right (236, 22) -> lower-left (4, 172) */
            if (cleave_a > 0.02f) {
                f32 sx0 = 236.0f, sy0 = 22.0f;
                f32 sx1 = lerpf(sx0, 4.0f, swing);
                f32 sy1 = lerpf(sy0, 172.0f, swing);
                f32 arc_pts[2 * 13];
                int k;

                /* Pitch-black razor cleave split carved through the stone slabs */
                g_mode(G_PAINT);
                g_line(sx0, sy0, sx1, sy1, 2.2f + 2.4f * cleave_a, 0.0f);

                /* Glowing kinetic void slash beam + razor core */
                g_mode(G_ADD);
                g_beam(sx0, sy0, sx1, sy1, 9.0f * cleave_a + 2.0f, 12.0f * cleave_a + 2.5f,
                       0.65f * cleave_a, 0.85f * cleave_a, 1.0f);
                g_mode(G_MAX);
                g_line(sx0, sy0, sx1, sy1, 1.6f + 1.4f * cleave_a, sat(0.85f + 0.15f * cleave_a));

                /* Curved kinetic motion-arc trail following the axe blade */
                for (k = 0; k <= 12; k++) {
                    f32 u = (f32)k / 12.0f * swing;
                    f32 bow = 26.0f * sin_turns(u * 0.5f) * (0.4f + 0.6f * cleave_a);
                    arc_pts[2 * k] = lerpf(sx0, 4.0f, u) - bow * 0.55f;
                    arc_pts[2 * k + 1] = lerpf(sy0, 172.0f, u) - bow * 0.85f;
                }
                g_mode(G_ADD);
                g_poly(arc_pts, 13, 0, 2.2f * cleave_a + 0.8f, sat(0.55f * cleave_a));
                for (k = 0; k <= 12; k++) {
                    f32 u = (f32)k / 12.0f * swing;
                    f32 bow = 14.0f * sin_turns(u * 0.5f) * (0.4f + 0.6f * cleave_a);
                    arc_pts[2 * k] = lerpf(sx0, 4.0f, u) + bow * 0.45f;
                    arc_pts[2 * k + 1] = lerpf(sy0, 172.0f, u) + bow * 0.65f;
                }
                g_poly(arc_pts, 13, 0, 1.4f * cleave_a + 0.6f, sat(0.38f * cleave_a));

                /* Stone shards bursting off the diagonal cleave at each monolith */
                g_mode(G_MAX);
                for (k = 0; k < 4; k++) {
                    f32 u = 0.14f + (f32)k * 0.24f;
                    if (u > swing) continue;
                    f32 cx = lerpf(sx0, 4.0f, u);
                    f32 cy = lerpf(sy0, 172.0f, u);
                    f32 sp = (1.0f - at) * (16.0f + 12.0f * av);
                    f32 sdir = (k & 1) ? 1.0f : -1.0f;
                    g_line(cx + sdir * sp * 0.4f, cy - sdir * sp * 0.7f,
                           cx + sdir * (sp + 8.0f), cy - sdir * (sp * 0.9f + 6.0f),
                           1.3f, sat(cleave_a * 0.90f));
                    g_disc(cx - sdir * sp * 0.5f, cy + sdir * sp * 0.6f, 1.8f * cleave_a, sat(cleave_a));
                }
            }

            /* Geometric Cyber-Axe: poised upper-right at idle, sweeping diagonally on hit */
            {
                f32 ax_x = at > 0.01f ? lerpf(216.0f, 36.0f, swing) : (208.0f + 3.0f * sin_turns(loop_ph));
                f32 ax_y = at > 0.01f ? lerpf(26.0f, 152.0f, swing) : (32.0f + 4.0f * sin_turns(loop_ph * 0.5f));
                f32 ang = at > 0.01f ? lerpf(0.08f, -0.18f, swing) : 0.10f;
                f32 ca = cos_turns(ang), sa = sin_turns(ang);
                f32 ax_a = at > 0.01f ? sat(0.45f + 0.55f * cleave_a) : (0.34f + 0.14f * sA.beat_s);
                /* Local axe polygon (haft + sharp cyber-blade) rotated around (ax_x, ax_y) */
                f32 hx0 = ax_x + ca * (-26.0f) - sa * (-22.0f);
                f32 hy0 = ax_y + sa * (-26.0f) + ca * (-22.0f);
                f32 hx1 = ax_x + ca * (34.0f)  - sa * (28.0f);
                f32 hy1 = ax_y + sa * (34.0f)  + ca * (28.0f);
                f32 b[10];
                b[0] = ax_x + ca * (-12.0f) - sa * (-10.0f); b[1] = ax_y + sa * (-12.0f) + ca * (-10.0f);
                b[2] = ax_x + ca * (-32.0f) - sa * (8.0f);   b[3] = ax_y + sa * (-32.0f) + ca * (8.0f);
                b[4] = ax_x + ca * (-20.0f) - sa * (26.0f);  b[5] = ax_y + sa * (-20.0f) + ca * (26.0f);
                b[6] = ax_x + ca * (4.0f)   - sa * (24.0f);  b[7] = ax_y + sa * (4.0f)   + ca * (24.0f);
                b[8] = ax_x + ca * (6.0f)   - sa * (4.0f);   b[9] = ax_y + sa * (6.0f)   + ca * (4.0f);

                g_mode(G_PAINT);
                g_fillv(b, 5, ax_y - 26.0f, ax_a * 0.25f, ax_y + 28.0f, ax_a * 0.55f);
                g_mode(G_MAX);
                g_line(hx0, hy0, hx1, hy1, 2.3f, sat(ax_a * 0.92f));
                g_poly(b, 5, 1, 1.7f, sat(ax_a));
                /* Razor glowing cutting edge */
                g_mode(G_ADD);
                g_beam(b[2], b[3], b[4], b[5], 3.5f, 3.5f, ax_a * 0.65f, ax_a * 0.85f, 1.0f);
                g_beam(b[4], b[5], b[6], b[7], 3.5f, 3.5f, ax_a * 0.85f, ax_a * 0.65f, 1.0f);
                g_mode(G_MAX);
            }
        }
    }

    /* 5. Hazy Dub Echo Floor (y = 190..240) */
    g_mode(G_PAINT);
    g_rect(0.0f, OPTA_FLOOR_Y, 240.0f, 240.0f - OPTA_FLOOR_Y, 0.0f);

    g_mode(G_MAX);
    g_line(0.0f, OPTA_FLOOR_Y, 240.0f, OPTA_FLOOR_Y, 1.5f, 0.50f + 0.34f * cutoff + 0.26f * sA.lev_s);

    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 ref_a = sat(0.22f + 0.34f * sA.flash[i] + 0.24f * sA.frac[i] + 0.16f * cutoff);
        for (r = 0; r < 6; r++) {
            f32 ry = OPTA_FLOOR_Y + 4.5f + (f32)r * 7.6f;
            f32 wave = (2.0f + 7.5f * tape) * sin_turns(loop_ph * 3.0f + (f32)r * 0.23f + (f32)i * 0.17f);
            f32 rw = (24.0f - (f32)r * 2.2f) * (0.6f + 0.5f * (sA.h[i] / 160.0f));
            g_mode(G_ADD);
            g_beam(cx + wave - rw, ry, cx + wave + rw, ry,
                   3.2f, 3.2f, 0.0f, ref_a * (1.0f - (f32)r * 0.14f), 1.0f);
        }
    }

    {
        f32 pulse_y = OPTA_FLOOR_Y + 2.0f + 44.0f * vis->beat;
        f32 pulse_a = (1.0f - vis->beat) * (1.0f - vis->beat) * (0.34f + 0.34f * sA.lev_s);
        if (pulse_y < 238.0f && pulse_a > 0.02f) {
            g_mode(G_ADD);
            g_beam(0.0f, pulse_y, 240.0f, pulse_y, 3.6f, 3.6f, pulse_a * 0.55f, pulse_a * 0.55f, 1.0f);
        }
    }
    g_mode(G_MAX);
}

const InstDef inst_slab = {
    "STAB",
    {140, 225, 255},
    {"SHAPE", "CUTOFF", "RESO", "TAPE"},
    {"SLASH [M7]", "CLEAV [M9]", "BLADE[MJ7]", "SHIV [M7]", "PIERC [S4]", "REND [M11]", "GUT [5TH]", "HEX [DIM]", "AXE [UNI]"},
    {{45, 52, 28, 35}, 0, {0, 48, 72, 45}, {0, 55, 0, 0}, {18, 3, 32, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.32f,
    slab_block, slab_note, slab_render, slab_post, slab_draw,
};
