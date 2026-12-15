/* h1 - ACID: TB-303 / SH-101 / Moog-Sub nonlinear ZDF diode-ladder synth.
 *
 *   K1 CUTOFF   filter cutoff frequency              cutoff marker & spectrum glow
 *   K2 RESO     diode-ladder resonance / squelch     resonant peak height
 *   K3 ENV MOD  filter envelope sweep depth          sweep arc & transient lift
 *   K4 ACCENT   velocity-sensitive accent wow/bite   flash burst & peak surge
 */
#include "internal.h"
#include "dsp.h"

/* ---- sound ------------------------------------------------------------------------------ */
static struct {
    int algo;
    f32 cutoff, reso, envmod, accent;
} A;

static SMALL void acid_block(const Blk *b)
{
    A.algo = b->algo;
    A.cutoff = b->k[0];
    A.reso = b->k[1];
    A.envmod = b->k[2];
    A.accent = b->k[3];
}

static SMALL void acid_note(Voice *v, const Blk *b)
{
    int my_inst = PART_INST(v->part);
    int i, legato = 0;
    f32 vel_n = (f32)v->vel * (1.0f / 127.0f);
    f32 start_pitch = v->pitch;
    (void)b;

    if (!v->u[0])
        v->u[0] = 0xAC1D0303u + v->idx * 4099u;

    /* Sequential legato overlap (held key or sequencer step tie) triggers 303 slide */
    for (i = 0; i < NVOICE; i++) {
        if (&voices[i] != v && voices[i].stage && voices[i].gate &&
            PART_INST(voices[i].part) == my_inst && voices[i].age > 0.015f) {
            start_pitch = voices[i].s[7];
            legato = 1;
            break;
        }
    }

    if (v->env < 0.001f && !legato) {
        v->s[0] = v->s[1] = v->s[2] = v->s[3] = 0.0f;
        v->s[4] = 0.0f;
        v->s[8] = 0.0f;
        v->ph[0] = 0.0f;
        v->ph[1] = 0.0f;
        v->s[7] = v->pitch;
        v->s[11] = 0.0f;
    } else if (legato) {
        v->s[7] = start_pitch;
        v->s[11] = 1.0f;
    } else {
        v->s[11] = absf(v->pitch - v->s[7]) > 0.25f ? 1.0f : 0.0f;
    }

    if (!legato) {
        v->s[5] = 1.0f;                          /* filter decay envelope */
        v->s[6] = 0.0f;                          /* accent wow rise/fall state */
        v->s[9] = 1.0f;                          /* accent capacitor trigger */
    } else {
        v->s[5] = maxf(v->s[5], 0.45f);
        v->s[9] = maxf(v->s[9], 0.55f);
    }
    v->s[10] = sat((vel_n - 0.35f) * (1.0f / 0.65f));
}

static void acid_render(Voice *v, const Blk *b, f32 *out, int n)
{
    int algo = A.algo, done = 0;
    int ladder24 = (algo == 3 || algo == 4);
    f32 c_back = ladder24 ? 0.0f : 1.0f;
    f32 s1 = v->s[0], s2 = v->s[1], s3 = v->s[2], s4 = v->s[3], fb_hp = v->s[4];
    f32 fenv = v->s[5], aenv = v->s[6], pitch_s = v->s[7], dc = v->s[8], atrig = v->s[9];
    f32 vacc = v->s[10], slide_on = v->s[11];
    f32 pa = v->ph[0], pb = v->ph[1];

    f32 meg_tau = algo == 2 ? 0.115f : (algo == 4 ? 0.280f : (algo == 3 ? 0.210f : 0.175f));
    f32 hp_hz = algo == 4 ? 22.0f : (algo == 3 ? 42.0f : 145.0f);
    f32 g_hp = tanfx(H1_PI * minf(hp_hz * b->isr, 0.25f));
    f32 a_hp = 1.0f / (1.0f + g_hp);
    f32 fb_d = algo == 2 ? 1.55f : (algo == 4 ? 0.90f : 1.25f);
    f32 fb_inv = 1.0f / fb_d;
    f32 bias = ladder24 ? 0.0f : (algo == 2 || algo == 5 ? 0.045f : 0.022f);

    while (done < n) {
        int sub = n - done;
        if (sub > 8)
            sub = 8;
        {
            f32 dt_s = (f32)sub * b->isr;
            f32 acc, pitch, da, db, fc, x_fc, g, g1, G4, G3, G2, G1, G, k, in_gain, post_gain;
            f32 k_slide, k_meg, k_ar, k_ad;
            int i;

            if (slide_on > 0.5f) {
                k_slide = onepole_k(0.055f, 1.0f / dt_s);
                pitch_s += (v->pitch - pitch_s) * k_slide;
                if (absf(v->pitch - pitch_s) < 0.01f) {
                    pitch_s = v->pitch;
                    slide_on = 0.0f;
                }
            } else {
                pitch_s = v->pitch;
            }

            k_meg = exp2fx(-dt_s * 1.442695f / meg_tau);
            k_ad = exp2fx(-dt_s * 1.442695f / 0.088f);
            k_ar = onepole_k(0.007f, 1.0f / dt_s);
            fenv *= k_meg;
            atrig *= k_ad;
            aenv += (atrig - aenv) * k_ar;
            if (fenv < 1.0e-6f) fenv = 0.0f;
            if (aenv < 1.0e-6f) aenv = 0.0f;

            acc = aenv * A.accent * vacc;
            pitch = pitch_s + b->bend - 12.0f;
            da = clampf(mtof(pitch) * b->isr, 0.0001f, 0.45f);
            if (algo == 6) {
                f32 det = 0.10f + 0.16f * A.envmod;
                db = clampf(da * exp2fx(det * (1.0f / 12.0f)), 0.0001f, 0.45f);
            } else {
                db = da * 0.5f;
            }

            /* Cutoff: base + key track + ENV MOD + Accent wow */
            {
                f32 base_hz = (algo == 4 ? 38.0f : 55.0f) * exp2fx(A.cutoff * 6.8f);
                f32 env_oct = (A.envmod * 4.6f + 0.35f) * fenv + acc * 3.1f;
                f32 ktrk = (pitch - 36.0f) * (1.0f / 36.0f);
                fc = clampf(base_hz * exp2fx(env_oct + ktrk), 28.0f, 15200.0f);
            }
            x_fc = clampf(fc * b->isr, 0.0005f, 0.35f);
            g = tanfx(H1_PI * x_fc);
            g1 = ladder24 ? g : 2.0f * g;

            {
                f32 d4 = 1.0f + g;
                f32 d3, d2, d1;
                G4 = g / d4;
                d3 = 1.0f + g * (1.0f + c_back * (1.0f - G4));
                G3 = g / d3;
                d2 = 1.0f + g * (1.0f + c_back * (1.0f - G3));
                G2 = g / d2;
                d1 = 1.0f + g1 * (1.0f + c_back * (1.0f - G2));
                G1 = g1 / d1;
                G = G4 * G3 * G2 * G1;
            }

            if (ladder24) {
                f32 r = A.reso;
                k = (algo == 4 ? 3.45f : 3.68f) * r * (0.65f + 0.35f * r);
                k = minf(3.85f, k * (1.0f + 0.10f * acc));
                in_gain = 1.15f + 0.50f * r + 0.35f * acc;
                post_gain = (1.0f + 0.45f * acc) * (1.0f + 0.25f * r);
            } else {
                f32 r = A.reso;
                f32 kmax = algo == 2 ? 24.4f : (algo == 7 ? 23.6f : (algo == 5 ? 23.0f : 22.0f));
                k = kmax * r * (0.45f + 0.55f * r);
                k = minf(24.8f, k * (1.0f + 0.14f * acc));
                in_gain = (algo == 2 ? 1.50f : (algo == 5 ? 1.45f : 1.25f)) * (1.0f + 0.45f * acc);
                post_gain = (1.0f + 0.45f * acc) * (1.0f + 0.025f * k);
            }

            for (i = 0; i < sub; i++) {
                f32 osc, sub_s = 0.0f, x_in;
                f32 S4, S3, S2, S1, S, y, y1, y2, y3, y4, y4_hp, u, out_s;
                int it;

                switch (algo) {
                case 1:                          /* 303 SQR */
                    osc = softclip(pulse_bl(pa, da, 0.46f) * 1.1f) * 0.85f;
                    break;
                case 2:                          /* DEVIL */
                    osc = softclip((saw_bl(pa, da) * 1.15f + 0.16f * saw_bl(pb, db)) * 1.3f);
                    break;
                case 3:                          /* SH-101 */
                    osc = 0.62f * saw_bl(pa, da) + 0.48f * pulse_bl(pb, db, 0.5f);
                    break;
                case 4:                          /* MOOG SUB */
                    osc = 0.52f * saw_bl(pa, da) + 0.55f * tsin(pb);
                    break;
                case 6:                          /* TWIN-303 */
                    osc = 0.74f * (saw_bl(pa, da) + saw_bl(pb, db));
                    break;
                case 8:                          /* SUB-ACID */
                    osc = saw_bl(pa, da);
                    sub_s = 0.46f * tsin(pb);
                    break;
                default:                         /* 303 SAW, RAT-303, BP-SQUELCH */
                    osc = saw_bl(pa, da);
                    if (algo == 7)
                        sub_s = 0.28f * tsin(pa);
                    break;
                }

                x_in = softclip((osc * in_gain + bias) * 0.5f) * 2.0f;

                /* ZDF ladder state contribution S */
                S4 = s4 / (1.0f + g);
                S3 = (s3 + c_back * g * S4) / (1.0f + g * (1.0f + c_back * (1.0f - G4)));
                S2 = (s2 + c_back * g * S3) / (1.0f + g * (1.0f + c_back * (1.0f - G3)));
                S1 = (s1 + c_back * g1 * S2) / (1.0f + g1 * (1.0f + c_back * (1.0f - G2)));
                S = G4 * (G3 * (G2 * S1 + S2) + S3) + S4;

                /* Linear ZDF initial estimate + 2 monotone Newton iterations for diode feedback saturation */
                y = (G * x_in + S + k * G * a_hp * fb_hp) / (1.0f + k * G * a_hp);
                for (it = 0; it < 2; it++) {
                    f32 z = fb_d * a_hp * (y - fb_hp);
                    f32 sc, scp;
                    if (z >= 3.0f) {
                        sc = 1.0f;
                        scp = 0.0f;
                    } else if (z <= -3.0f) {
                        sc = -1.0f;
                        scp = 0.0f;
                    } else {
                        f32 z2 = z * z;
                        f32 t = (9.0f - z2) / (9.0f + 3.0f * z2);
                        sc = z * (27.0f + z2) / (27.0f + 9.0f * z2);
                        scp = t * t;
                    }
                    {
                        f32 err = y - S - G * (x_in - k * fb_inv * sc);
                        f32 df = 1.0f + k * G * a_hp * scp;
                        y -= err / df;
                    }
                }

                {
                    f32 fb_sig = fb_inv * softclip(fb_d * a_hp * (y - fb_hp));
                    u = x_in - k * fb_sig;
                }

                y1 = G1 * u + S1;
                y2 = G2 * y1 + S2;
                y3 = G3 * y2 + S3;
                y4 = G4 * y3 + S4;

                s1 = 4.0f * softclip((2.0f * y1 - s1) * 0.25f);
                s2 = 4.0f * softclip((2.0f * y2 - s2) * 0.25f);
                s3 = 4.0f * softclip((2.0f * y3 - s3) * 0.25f);
                s4 = 4.0f * softclip((2.0f * y4 - s4) * 0.25f);

                y4_hp = a_hp * (y4 - fb_hp);
                fb_hp += 2.0f * g_hp * y4_hp;

                if (algo == 5) {                 /* RAT-303: asymmetric overdrive after diode ladder */
                    f32 drv = 2.2f + 2.8f * A.reso + 1.8f * acc;
                    out_s = (softclip(y4 * drv + 0.34f) - softclip(0.34f)) * (1.15f / (1.0f + 0.35f * drv));
                } else if (algo == 2) {          /* DEVIL: hot post-filter saturation */
                    out_s = softclip(y4 * (1.45f + 0.9f * acc)) * 0.95f;
                } else if (algo == 7) {          /* BP-SQUELCH */
                    out_s = softclip((y2 - y4) * 2.2f);
                } else if (algo == 8) {          /* SUB-ACID */
                    out_s = y4 * 0.86f;
                } else {
                    out_s = y4;
                }

                dc += (out_s - dc) * 0.0012f;
                out[done + i] = (out_s - dc) * post_gain + sub_s * (1.0f + 0.35f * acc);

                pa += da; if (pa >= 1.0f) pa -= 1.0f;
                pb += db; if (pb >= 1.0f) pb -= 1.0f;
            }
            done += sub;
        }
    }

    if (absf(s1) < 1.0e-12f) s1 = 0.0f;
    if (absf(s2) < 1.0e-12f) s2 = 0.0f;
    if (absf(s3) < 1.0e-12f) s3 = 0.0f;
    if (absf(s4) < 1.0e-12f) s4 = 0.0f;
    if (absf(fb_hp) < 1.0e-12f) fb_hp = 0.0f;
    if (absf(dc) < 1.0e-12f) dc = 0.0f;

    v->s[0] = s1; v->s[1] = s2; v->s[2] = s3; v->s[3] = s4; v->s[4] = fb_hp;
    v->s[5] = fenv; v->s[6] = aenv; v->s[7] = pitch_s; v->s[8] = dc; v->s[9] = atrig;
    v->s[11] = slide_on;
    v->ph[0] = pa; v->ph[1] = pb;
}

/* ---- picture (Sacred DMT Kaleidoscope Mandala) ------------------------------------------ */
typedef struct AcidAlgoVis {
    uint8_t folds;
    uint8_t shape;
    f32 scale_mul;
    f32 rot_mul;
    f32 outer_mul;
} AcidAlgoVis;

static const AcidAlgoVis ACID_ALGO_VIS[NALGO] = {
    { 8, 0, 1.00f,  1.00f, 1.00f},               /* 0: 303 SAW */
    { 8, 1, 1.04f,  0.90f, 0.96f},               /* 1: 303 SQR */
    {12, 2, 1.12f,  1.35f, 1.06f},               /* 2: DEVIL */
    { 8, 3, 1.02f, -0.95f, 1.02f},               /* 3: SH-101 */
    { 4, 4, 0.84f,  0.65f, 0.94f},               /* 4: MOOG SUB */
    { 8, 5, 1.06f,  1.25f, 1.04f},               /* 5: RAT-303 */
    { 8, 6, 1.00f,  1.05f, 1.05f},               /* 6: TWIN-303 */
    { 8, 7, 1.08f, -1.10f, 0.92f},               /* 7: BP-SQUELCH */
    { 8, 8, 0.92f,  0.75f, 1.00f},               /* 8: SUB-ACID */
};

typedef struct AcidFrame {
    int folds, shape;
    f32 rot_outer, rot_inner, zoom_p;
    f32 petal_scale, sub_mix, frac_mix, razor;
    f32 slide, reso, env_lift, beat_p, lev_s;
    f32 acc_flash, acc_wave_r, acc_wave_a;
    f32 twin_det, bp_r, center_r, dim_g, unfold;
} AcidFrame;

static struct {
    f32 rot_outer, rot_inner, zoom_p;
    f32 pitch, pitch_v, target_pitch;
    f32 fenv, fenv_v;
    f32 slide_amt, slide_v;
    f32 lev_s, env_s;
    f32 acc_flash, acc_wave_r, acc_wave_a;
    f32 egg_t, egg_cool, egg_clk;
    f32 hist_t[6];
    uint8_t hist_p[6];
    uint8_t hist_i, hist_n;
    uint32_t seen_notes, egg_seen;
    uint32_t seen_s[NVOICE];
} av;

static inline f32 acid_atan2_turns(f32 y, f32 x)
{
    f32 ax = absf(x), ay = absf(y), u, u2, a;
    if (ax < 1e-6f && ay < 1e-6f)
        return 0.0f;
    u = (ax >= ay) ? (ay / ax) : (ax / ay);
    u2 = u * u;
    a = u * (0.9998660f + u2 * (-0.3302995f + u2 * (0.1801410f + u2 * (-0.0851330f + u2 * 0.0208351f)))) * 0.159154943f;
    if (ay > ax) a = 0.25f - a;
    if (x < 0.0f) a = 0.5f - a;
    if (y < 0.0f) a = -a;
    return fractf(a);
}

static inline uint8_t acid_px_u8(f32 v, f32 scale255)
{
    int iv;
    if (!(v > 0.0f))
        return 0;
    if (v > 1.0f)
        v = 1.0f;
    iv = (int)(v * scale255 + 0.5f);
    return (uint8_t)(iv <= 0 ? 0 : (iv >= 255 ? 255 : iv));
}

/* Kept out of minsize so the 120x121 quadrant loop auto-vectorizes cleanly (~0.35 ms/frame) */
#ifdef __clang__
__attribute__((noinline))
#endif
static void acid_raster_mandala(const AcidFrame *f)
{
    int dx, dy;
    f32 folds = (f32)f->folds;
    f32 rot_outer = f->rot_outer, rot_inner = f->rot_inner, zoom_p = f->zoom_p;
    f32 slide = f->slide, reso = f->reso, env_lift = f->env_lift;
    f32 petal_scale = f->petal_scale, sub_mix = f->sub_mix, frac_mix = f->frac_mix, razor = f->razor;
    f32 acc_wave_r = f->acc_wave_r, acc_wave_a = f->acc_wave_a;
    f32 twin_det = f->twin_det, bp_r = f->bp_r, center_r = f->center_r, unfold = f->unfold;
    f32 gain_m = 0.86f + 0.14f * f->beat_p + 0.18f * f->acc_flash;
    f32 scale255 = 255.0f * f->dim_g;
    f32 spine_k = 19.0f + 8.0f * reso;
    f32 spine_a = (0.20f + 0.42f * reso) * 0.50f;
    f32 jewel_a = (0.45f + 0.50f * env_lift) * 0.65f;
    f32 sub_a = 0.28f + 0.36f * f->beat_p + 0.25f * f->lev_s;
    int shape = f->shape;
    uint8_t row[121];

    for (dy = -120; dy <= -1; dy++) {
        f32 fdy = (f32)dy;
        if (((dy + 120) & 7) == 0)
            G_POLL();
        for (dx = -120; dx <= 0; dx++) {
            f32 fdx = (f32)dx;
            f32 r = sqrtfx(fdx * fdx + fdy * fdy);
            f32 theta = acid_atan2_turns(fdy, fdx);
            f32 lr = unfold > 0.0f ? log2fx(maxf(4.0f, r - unfold * 18.0f) + 16.0f) : log2fx(r + 16.0f);
            f32 shear = slide * 0.028f * sin_turns(lr * 0.5f - zoom_p);
            f32 ang1 = (theta + rot_outer + shear) * folds;
            f32 ang2 = (theta + rot_inner - shear * 0.65f) * folds + 0.5f;
            f32 w1 = absf(fractf(ang1) - 0.5f) * 2.0f;
            f32 w2 = absf(fractf(ang2) - 0.5f) * 2.0f;
            f32 b1 = lr * petal_scale - zoom_p;
            f32 outer_fade = sat((r - (22.0f + unfold * 36.0f)) * (1.0f / 28.0f));
            f32 arch1, d1, ridge1, d2, ridge2, d3, ridge3, spine, jewel, center_fade, val;

            if (shape == 1)
                arch1 = softclip(cos_turns(w1 * 0.5f) * 2.6f);
            else if (shape == 2)
                arch1 = 1.0f - 2.0f * w1;
            else if (shape == 3)
                arch1 = 2.0f * (1.0f - w1) * (1.0f - w1) - 1.0f;
            else if (shape == 5)
                arch1 = 0.85f * cos_turns(w1 * 0.5f) + 0.30f * sin_turns(ang1);
            else
                arch1 = cos_turns(w1 * 0.5f);

            d1 = absf(fractf(b1 + 0.36f * arch1) - 0.5f);
            ridge1 = exp2fx(-d1 * razor);

            d2 = absf(fractf(b1 * 2.0f + twin_det + 0.32f * cos_turns(w2)) - 0.5f);
            ridge2 = exp2fx(-d2 * (razor + 2.5f)) * sub_mix * 0.82f * lerpf(0.35f, 1.0f, outer_fade);

            d3 = absf(fractf(b1 * 2.0f + 0.5f - twin_det * 0.7f - 0.28f * sin_turns(w1 * 1.5f)) - 0.5f);
            ridge3 = exp2fx(-d3 * (razor + 5.0f)) * frac_mix * 0.78f * outer_fade;

            spine = exp2fx(-minf(w1, 1.0f - w1) * spine_k) * spine_a;
            jewel = exp2fx(-(d1 * d1 * 140.0f + (w1 - 0.5f) * (w1 - 0.5f) * 38.0f)) * jewel_a;

            center_fade = sat((r - center_r) * (1.0f / 14.0f));
            val = maxf(ridge1, maxf(ridge2, ridge3));
            if (shape == 8) {
                f32 sub_r = exp2fx(-absf(fractf(b1 * 0.5f) - 0.5f) * 10.0f) * sub_a;
                val = maxf(val, sub_r * outer_fade);
            }
            val = sat(val + spine + jewel) * center_fade;
            if (shape == 7)
                val *= 0.42f + 0.68f * exp2fx(-absf(r - bp_r) * 0.032f);

            if (acc_wave_a > 0.02f) {
                f32 shock = exp2fx(-absf(r - acc_wave_r) * 0.075f) * acc_wave_a;
                val = sat(val + shock * (0.28f + 0.90f * maxf(ridge1, ridge2)) * center_fade);
            }

            row[dx + 120] = acid_px_u8(val * gain_m, scale255);
        }

        if (dy == -120) {
            for (dx = -120; dx <= 0; dx++)
                g_fb[120 + dx] = row[dx + 120];
            for (dx = -119; dx <= 0; dx++)
                g_fb[(120 - dx) * FB_W] = row[dx + 120];
        } else {
            int y_tl = 120 + dy, y_br = 120 - dy, x_tr = 120 - dy, x_bl = 120 + dy;
            g_fb[y_tl * FB_W] = row[0];
            g_fb[x_tr] = row[0];
            for (dx = -119; dx <= 0; dx++) {
                uint8_t px = row[dx + 120];
                g_fb[y_tl * FB_W + (120 + dx)] = px;
                g_fb[(120 + dx) * FB_W + x_tr] = px;
                g_fb[y_br * FB_W + (120 - dx)] = px;
                g_fb[(120 - dx) * FB_W + x_bl] = px;
            }
        }
    }
    g_fb[120 * FB_W + 120] = 0;
}

static APART void acid_draw_frames(const AcidFrame *f, f32 cut, f32 lfo)
{
    const f32 cx = 120.0f, cy = 120.0f;
    f32 unfold = f->unfold;
    f32 r_star = (34.0f + 26.0f * cut + 14.0f * f->env_lift + 5.0f * f->beat_p + 2.5f * lfo) * (1.0f + 0.72f * unfold);
    f32 r_outer = (86.0f + 32.0f * f->reso + 14.0f * f->env_lift) * ACID_ALGO_VIS[f->shape].outer_mul * (1.0f + 0.24f * unfold);
    f32 sq[8], poly[24];
    int i, k, nv;

    g_mode(G_MAX);
    for (k = 0; k < 2; k++) {
        f32 a0 = (k ? f->rot_outer : f->rot_inner) + (f32)k * (f->shape == 1 ? 0.08f : 0.125f);
        f32 r_s = k && f->shape == 6 ? r_star * 1.16f : r_star;
        for (i = 0; i < 4; i++) {
            f32 th = a0 + (f32)i * 0.25f;
            sq[i * 2 + 0] = cx + r_s * cos_turns(th);
            sq[i * 2 + 1] = cy + r_s * sin_turns(th);
        }
        g_poly(sq, 4, 1, 1.5f + 0.8f * f->acc_flash, 0.78f + 0.22f * f->env_lift);
    }

    if (f->shape == 2) {
        nv = 12;
        for (i = 0; i < nv; i++) {
            f32 th = f->rot_outer + (f32)i * (1.0f / 12.0f);
            f32 rr = (i & 1) ? r_outer * 0.58f : r_outer * 1.06f;
            poly[i * 2 + 0] = cx + rr * cos_turns(th);
            poly[i * 2 + 1] = cy + rr * sin_turns(th);
        }
    } else if (f->shape == 4) {
        nv = 8;
        for (i = 0; i < nv; i++) {
            f32 th = f->rot_outer + (f32)i * 0.125f;
            f32 rr = (i & 1) ? r_outer * 0.48f : r_outer;
            poly[i * 2 + 0] = cx + rr * cos_turns(th);
            poly[i * 2 + 1] = cy + rr * sin_turns(th);
        }
    } else {
        nv = 8;
        for (i = 0; i < nv; i++) {
            f32 th = f->rot_outer + (f32)i * 0.125f + (f->shape == 5 && (i & 1) ? 0.032f : 0.0f);
            f32 rr = (i & 1) ? r_outer * (f->shape == 5 ? 0.66f : 0.74f) : r_outer;
            poly[i * 2 + 0] = cx + rr * cos_turns(th);
            poly[i * 2 + 1] = cy + rr * sin_turns(th);
        }
    }
    g_poly(poly, nv, 1, 1.4f + 0.6f * f->reso, 0.65f + 0.32f * f->reso);

    if (f->shape == 7)
        g_ring(cx, cy, f->bp_r, 1.6f + 0.8f * f->reso, 0.55f + 0.35f * f->env_lift);
}

static APART void acid_draw_bloom(const AcidFrame *f, int draw_center_eye)
{
    const f32 cx = 120.0f, cy = 120.0f;
    f32 shock[24];
    int i, rays = f->folds == 12 ? 12 : 8;
    f32 peak_a = maxf(f->acc_flash, f->acc_wave_a);

    if (peak_a > 0.04f) {
        f32 len = 42.0f + 128.0f * peak_a;
        f32 inv_r = 1.0f / (f32)rays;
        g_mode(G_ADD);
        for (i = 0; i < rays; i++) {
            f32 th = f->rot_outer + (f32)i * inv_r;
            f32 c = cos_turns(th), s = sin_turns(th);
            g_beam(cx + 12.0f * c, cy + 12.0f * s,
                   cx + len * c, cy + len * s,
                   3.0f * f->acc_flash + 1.2f, 0.6f, 0.82f * peak_a, 0.0f, 0.7f);
        }
        if (f->acc_wave_r < 220.0f && f->acc_wave_a > 0.04f) {
            for (i = 0; i < rays; i++) {
                f32 th = f->rot_inner + (f32)i * inv_r;
                f32 rr = f->acc_wave_r * ((i & 1) ? 0.88f : 1.06f);
                shock[i * 2 + 0] = cx + rr * cos_turns(th);
                shock[i * 2 + 1] = cy + rr * sin_turns(th);
            }
            g_poly(shock, rays, 1, 2.2f, sat(f->acc_wave_a * 1.1f));
        }
    }

    if (!draw_center_eye) {
        g_mode(G_MAX);
        g_ring(cx, cy, (f->center_r - 2.5f) + 3.5f * f->beat_p + 4.5f * f->acc_flash, 1.8f, 0.98f);
        g_mode(G_PAINT);
        g_disc(cx, cy, (f->center_r - 7.0f) + 2.0f * f->acc_flash, 0.0f);
        g_mode(G_MAX);
        g_disc(cx, cy, 2.5f + 1.5f * f->beat_p + 0.8f * f->lev_s, 0.98f);
    }
}

/* (hidden) rapid hand-played acid runs or high-resonance squelches open the Third Eye + Metatron Iris */
static APART void acid_draw_third_eye(f32 t, f32 unfold, f32 eye_open)
{
    const f32 cx = 120.0f, cy = 120.0f;
    const f32 ew = 62.0f * sat(unfold * 1.15f);
    const f32 eh = 34.0f * eye_open;
    f32 pulse = 0.5f + 0.5f * sin_turns(t * 3.0f);
    f32 r_iris, mrot, hx[6], hy[6], top[2 * 25], bot[2 * 25];
    int i, s;

    /* 1. 24 Radiating Laser Rays piercing outward from behind the eye */
    g_mode(G_ADD);
    for (i = 0; i < 24; i++) {
        f32 th = (f32)i * (1.0f / 24.0f) + t * ((i & 1) ? 0.08f : -0.08f);
        f32 cs = cos_turns(th), sn = sin_turns(th);
        f32 r0 = 24.0f * unfold;
        f32 r1 = (i & 1) ? (115.0f + 45.0f * pulse) : 165.0f;
        f32 la = ((i & 1) ? 0.42f : 0.78f) * eye_open;
        g_beam(cx + cs * r0, cy + sn * r0, cx + cs * r1, cy + sn * r1,
               (i & 1) ? 1.4f : 2.8f, 0.6f, la, 0.0f, 0.45f);
    }
    g_glow(cx, cy, 56.0f + 22.0f * pulse, 0.52f * eye_open);

    /* 2. Clean black vesica-piscis eye interior cutout */
    g_mode(G_PAINT);
    for (i = 0; i < 16; i++) {
        f32 u0 = (f32)i / 16.0f * 2.0f - 1.0f;
        f32 u1 = (f32)(i + 1) / 16.0f * 2.0f - 1.0f;
        f32 x0 = cx + u0 * ew, x1 = cx + u1 * ew;
        f32 y0_off = eh * (1.0f - u0 * u0);
        f32 y1_off = eh * (1.0f - u1 * u1);
        f32 q[8] = {x0, cy - y0_off, x1, cy - y1_off, x1, cy + y1_off, x0, cy + y0_off};
        g_fill(q, 4, 0.0f);
    }

    /* 3. Metatron Iris inside the Third Eye */
    g_mode(G_MAX);
    r_iris = minf(27.0f, eh * 0.90f + 7.0f);
    mrot = t * 0.36f;
    for (i = 0; i < 6; i++) {
        f32 th = mrot + (f32)i * (1.0f / 6.0f);
        f32 u, lim;
        hx[i] = cx + r_iris * cos_turns(th);
        hy[i] = cy + r_iris * sin_turns(th);
        u = clampf((hx[i] - cx) / maxf(1.0f, ew), -1.0f, 1.0f);
        lim = eh * (1.0f - u * u) - 1.2f;
        hy[i] = clampf(hy[i], cy - lim, cy + lim);
    }
    for (i = 0; i < 6; i++) {
        int i1 = (i + 1) % 6, i2 = (i + 2) % 6, i3 = (i + 3) % 6;
        g_line(hx[i], hy[i], hx[i1], hy[i1], 1.3f, 0.90f * eye_open);
        g_line(hx[i], hy[i], hx[i2], hy[i2], 1.2f, 0.80f * eye_open);
        g_line(hx[i], hy[i], hx[i3], hy[i3], 1.0f, 0.50f * eye_open);
        g_disc(hx[i], hy[i], 2.1f * eye_open, 0.95f * eye_open);
    }
    g_ring(cx, cy, r_iris, 1.8f, 0.96f * eye_open);
    g_ring(cx, cy, r_iris * 0.56f, 1.2f, 0.82f * eye_open);

    /* Sacred vertical diamond pupil */
    {
        f32 pw = 5.2f * eye_open, ph = minf(12.5f, eh * 0.65f);
        f32 dm[8] = {cx, cy - ph, cx + pw, cy, cx, cy + ph, cx - pw, cy};
        g_mode(G_PAINT);
        g_fill(dm, 4, 0.0f);
        g_mode(G_MAX);
        g_poly(dm, 4, 1, 1.5f, eye_open);
        g_disc(cx, cy, 2.5f * eye_open, 1.0f);
    }

    /* 4. Crisp Vesica Piscis outline & mystic crown/nadir triangles */
    for (i = 0; i <= 24; i++) {
        f32 u = (f32)i / 24.0f * 2.0f - 1.0f;
        f32 x = cx + u * ew;
        f32 arc = 1.0f - u * u;
        top[2 * i] = x;
        top[2 * i + 1] = cy - eh * arc;
        bot[2 * i] = x;
        bot[2 * i + 1] = cy + eh * arc;
    }
    g_poly(top, 25, 0, 2.4f, 1.0f);
    g_poly(bot, 25, 0, 2.4f, 1.0f);
    for (s = -1; s <= 1; s += 2) {
        f32 y_base = cy + (f32)s * (eh + 8.0f);
        f32 y_tip = cy + (f32)s * (eh + 24.0f);
        f32 tr[6] = {cx - 14.0f * eye_open, y_base, cx + 14.0f * eye_open, y_base, cx, y_tip};
        g_poly(tr, 3, 1, 1.4f, 0.85f * eye_open);
    }
}

static SMALL void acid_draw(const Vis *vis)
{
    f32 dt = clampf(vis->dt, 0.0f, 0.1f);
    f32 cut = sat(vis->k[0]), reso = sat(vis->k[1]), envmod = sat(vis->k[2]), accent = sat(vis->k[3]);
    f32 beat_p = (1.0f - sat(vis->beat)) * (1.0f - sat(vis->beat));
    f32 mt = smooth01(vis->algo_t), dim_tr = 0.25f + 0.75f * absf(2.0f * mt - 1.0f);
    int algo = mt < 0.5f ? vis->algo_prev : vis->algo;
    const AcidAlgoVis *av_cfg;
    AcidFrame fr;
    f32 ui_dim, dim_g, max_env = 0.0f, min_age = 1e9f, new_pitch = av.target_pitch, trig_vel = 0.78f;
    f32 unfold = 0.0f, eye_open = 0.0f;
    int i, trig_note = 0, trig_slide = 0, gated_n = 0, dim256;

    if (algo < 0 || algo >= NALGO)
        algo = 0;
    av_cfg = &ACID_ALGO_VIS[algo];

    /* Probe g_dim() at (0,0) before direct g_fb writes so UI name dimming is respected */
    {
        uint8_t prev0 = g_fb[0];
        g_fb[0] = 0;
        g_mode(G_MAX);
        g_rect(0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        dim256 = (int)g_fb[0] + (g_fb[0] ? 1 : 0);
        g_fb[0] = prev0;
        ui_dim = (f32)dim256 * (1.0f / 256.0f);
        dim_g = ui_dim * dim_tr;
    }

    if (vis->fresh) {
        av.rot_outer = av.rot_inner = av.zoom_p = 0.0f;
        av.pitch = av.target_pitch = 36.0f;
        av.pitch_v = 0.0f;
        av.fenv = av.fenv_v = 0.0f;
        av.slide_amt = av.slide_v = 0.0f;
        av.lev_s = av.env_s = 0.0f;
        av.acc_flash = av.acc_wave_a = 0.0f;
        av.acc_wave_r = 999.0f;
        av.egg_t = av.egg_cool = av.egg_clk = 0.0f;
        av.hist_i = av.hist_n = 0;
        av.seen_notes = vis->notes;
        av.egg_seen = vis->hand;
        for (i = 0; i < NVOICE; i++)
            av.seen_s[i] = vis->v[i].serial;
    }

    /* Hidden Third Eye trigger: 6 rapid hand-played notes within 1.5s (high RESO/CUTOFF or acid pitch run) */
    av.egg_clk += dt;
    if (av.egg_t > 0.0f)
        av.egg_t = maxf(0.0f, av.egg_t - dt);
    if (av.egg_cool > 0.0f)
        av.egg_cool = maxf(0.0f, av.egg_cool - dt);
    if (av.egg_clk > 1000.0f && av.egg_t <= 0.0f) {
        av.egg_clk = 0.0f;
        av.hist_i = av.hist_n = 0;
    }
    if (vis->hand != av.egg_seen) {
        uint32_t d = vis->hand - av.egg_seen;
        int add = d > 4u ? 4 : (int)d;
        int k;
        av.egg_seen = vis->hand;
        if (av.egg_t <= 0.0f && av.egg_cool <= 0.0f && EGGS_ON) {
            uint8_t hp = (uint8_t)clampf(vis->hand_pitch + 0.5f, 0.0f, 127.0f);
            for (k = 0; k < add; k++) {
                av.hist_t[av.hist_i] = av.egg_clk;
                av.hist_p[av.hist_i] = hp;
                av.hist_i = (uint8_t)((av.hist_i + 1u) % 6u);
                if (av.hist_n < 6u)
                    av.hist_n++;
            }
            if (av.hist_n == 6u) {
                int oldest = (int)av.hist_i, changes = 0;
                f32 span = av.egg_clk - av.hist_t[oldest];
                for (k = 0; k < 5; k++) {
                    int a = (oldest + k) % 6, b = (oldest + k + 1) % 6;
                    if (av.hist_p[a] != av.hist_p[b])
                        changes++;
                }
                if (span <= 1.5f && (reso > 0.65f || cut > 0.65f || changes >= 4)) {
                    av.egg_t = 3.2f;
                    av.egg_cool = 6.0f;
                    av.hist_n = 0;
                }
            }
        }
    }
    if (av.egg_t > 0.0f) {
        f32 u = sat(1.0f - av.egg_t * (1.0f / 3.2f));
        if (u < 0.26f)
            unfold = smooth01(u * (1.0f / 0.26f));
        else if (u < 0.76f)
            unfold = 1.0f;
        else
            unfold = 1.0f - smooth01((u - 0.76f) * (1.0f / 0.24f));

        if (u >= 0.08f && u < 0.32f)
            eye_open = smooth01((u - 0.08f) * (1.0f / 0.24f));
        else if (u >= 0.32f && u < 0.74f)
            eye_open = 1.0f;
        else if (u >= 0.74f && u < 0.92f)
            eye_open = 1.0f - smooth01((u - 0.74f) * (1.0f / 0.18f));
    }

    for (i = 0; i < NVOICE; i++) {
        const VVoice *v = &vis->v[i];
        if (v->on) {
            if (v->gate)
                gated_n++;
            if (v->env > max_env)
                max_env = v->env;
            if (v->age < min_age) {
                min_age = v->age;
                new_pitch = v->pitch;
            }
            if (v->serial != av.seen_s[i]) {
                av.seen_s[i] = v->serial;
                trig_note = 1;
                trig_vel = (f32)v->vel * (1.0f / 127.0f);
                if (v->age < 0.08f)
                    new_pitch = v->pitch;
            }
        }
    }
    if (vis->notes != av.seen_notes) {
        av.seen_notes = vis->notes;
        if (!trig_note) {
            trig_note = 1;
            new_pitch = vis->last_pitch;
        }
    }

    if (trig_note) {
        f32 vel_acc = sat((trig_vel - 0.35f) * (1.0f / 0.65f));
        f32 acc_str = accent * (0.30f + 0.70f * vel_acc);
        if (gated_n > 1 || (av.fenv > 0.14f && absf(new_pitch - av.target_pitch) > 0.25f))
            trig_slide = 1;
        av.target_pitch = new_pitch;
        av.fenv = maxf(av.fenv, 0.38f + 0.35f * envmod);
        av.fenv_v += 8.0f + 6.0f * envmod;
        if (trig_slide) {
            av.slide_amt = 1.0f;
            av.slide_v += 4.5f;
        }
        if (acc_str > 0.14f) {
            av.acc_flash = maxf(av.acc_flash, clampf(0.45f + 0.65f * acc_str, 0.0f, 1.0f));
            av.acc_wave_r = 4.0f;
            av.acc_wave_a = maxf(av.acc_wave_a, 0.32f + 0.68f * acc_str);
            av.fenv = maxf(av.fenv, 0.65f + 0.35f * acc_str);
        }
    }

    spring(&av.pitch, &av.pitch_v, av.target_pitch, trig_slide ? 8.5f : 18.0f, dt);
    spring_z(&av.fenv, &av.fenv_v, 0.0f, 10.5f, 0.58f, dt);
    if (av.fenv < 0.0f) av.fenv = 0.0f;
    spring(&av.slide_amt, &av.slide_v, 0.0f, 7.0f, dt);
    if (av.slide_amt < 0.0f) av.slide_amt = 0.0f;

    av.lev_s += (sat(vis->level * 2.4f) - av.lev_s) * minf(1.0f, dt * 9.0f);
    av.env_s += (maxf(max_env, av.fenv) - av.env_s) * minf(1.0f, dt * 14.0f);
    av.acc_flash = maxf(0.0f, av.acc_flash - dt * 3.8f);
    if (av.acc_wave_r < 250.0f) {
        av.acc_wave_r += dt * (270.0f + 110.0f * accent);
        av.acc_wave_a *= exp2fx(-dt * 4.8f);
    } else {
        av.acc_wave_a = 0.0f;
    }

    {
        f32 env_lift = sat(av.env_s * (0.45f + 0.55f * envmod));
        f32 pitch_n = clampf((av.pitch - 44.0f) * (1.0f / 18.0f), -1.0f, 1.0f);
        f32 rot_spd = (0.052f + 0.045f * av.lev_s + 0.035f * av.slide_amt + 0.018f * pitch_n) * av_cfg->rot_mul;
        f32 zoom_spd = 0.833333f + 0.42f * av.lev_s + 0.25f * env_lift;

        av.rot_outer = fractf(av.rot_outer + dt * rot_spd);
        av.rot_inner = fractf(av.rot_inner - dt * rot_spd);
        av.zoom_p = fractf(av.zoom_p + dt * zoom_spd);

        fr.folds = av_cfg->folds;
        fr.shape = av_cfg->shape;
        fr.rot_outer = av.rot_outer;
        fr.rot_inner = av.rot_inner;
        fr.zoom_p = av.zoom_p + 0.04f * vis->lfo;
        fr.petal_scale = (0.86f + 0.30f * cut + 0.14f * env_lift) * av_cfg->scale_mul;
        fr.sub_mix = sat(0.18f + 0.80f * cut + 0.25f * env_lift);
        fr.frac_mix = sat((reso - 0.25f) * 1.30f);
        fr.razor = 13.5f - 1.5f * cut + 3.0f * reso;
        fr.slide = sat(av.slide_amt + 0.12f * absf(pitch_n) * av.lev_s);
        fr.reso = reso;
        fr.env_lift = env_lift;
        fr.beat_p = beat_p;
        fr.lev_s = av.lev_s;
        fr.acc_flash = av.acc_flash;
        fr.acc_wave_r = av.acc_wave_r;
        fr.acc_wave_a = av.acc_wave_a;
        fr.twin_det = fr.shape == 6 ? (0.16f + 0.34f * envmod + 0.12f * sin_turns(vis->t * 0.4f)) : 0.0f;
        fr.bp_r = 46.0f + 56.0f * cut + 24.0f * env_lift;
        fr.center_r = (fr.shape == 7 ? (16.0f + 8.0f * cut + 6.0f * env_lift) : 13.0f) + unfold * 56.0f;
        fr.dim_g = dim_g;
        fr.unfold = unfold;
    }

    acid_raster_mandala(&fr);
    g_dim(dim_g);
    acid_draw_frames(&fr, cut, vis->lfo);
    acid_draw_bloom(&fr, eye_open > 0.02f);
    if (eye_open > 0.02f)
        acid_draw_third_eye(vis->t, unfold, eye_open);
    g_dim(ui_dim);
    g_mode(G_MAX);
}

const InstDef inst_acid = {
    "ACID",
    {210, 255, 48},
    {"CUTOFF", "RESO", "ENV MOD", "ACCENT"},
    {"SAW-303", "SQR-303", "DEVILFISH", "101 RAZOR", "SUB LADDER", "RAT-303", "DUAL-303", "BP SQUELCH", "SUB-303"},
    {{42, 48, 62, 55}, 0, {0, 52, 78, 28}, {0, 55, 0, 0}, {16, 3, 24, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.58f,
    acid_block, acid_note, acid_render, 0, acid_draw,
};
