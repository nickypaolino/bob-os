/* SPDX-License-Identifier: GPL-3.0-only
 * Mini-Tone bass engines (github.com/eldontyrellcorp/Mini-Tone 6803c6c, GPL-3.0-only; SID based on reSID 0.16,
 * GPL-2.0-or-later): dsp.c primitives, eng_sid.c (SAW BASS), eng_tb303.c (WARM SUB), eng_dual.c (SAW+SINE BASS),
 * and eng_ana4.c (SAW BASS), cut out verbatim by script (MT_SID_COMBINED=0 omits unused 32 KB combined-wave ROM;
 * MT_OUT bypasses Q15 truncation when !BV_EXACT). */

/* ---- Mini-Tone dsp.c & felucca_tables.h ---- */
static inline int32_t mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
static inline int32_t mulq16(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k) >> 16));
}
static inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int32_t sine_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}
static inline int32_t blep(uint32_t ph, uint32_t inc)
{
    uint32_t d = inc >> 15;
    int32_t x;
    if (!d)
        return 0;
    if (ph < inc) {
        x = (int32_t)(ph / d);                       /* 0..32767 */
        return x + x - ((x * x) >> 15) - 32768;
    }
    if (ph > 0xFFFFFFFFu - inc) {
        x = -(int32_t)((0xFFFFFFFFu - ph) / d);       /* -32767..0 */
        return ((x * x) >> 15) + x + x + 32768;
    }
    return 0;
}
static inline int32_t osc_saw(uint32_t ph, uint32_t inc)
{
    return ((int32_t)(ph >> 16) - 32768) - blep(ph, inc);
}
static inline int32_t osc_pulse(uint32_t ph, uint32_t inc, uint32_t pw)
{
    return (osc_saw(ph, inc) - osc_saw(ph + pw, inc)) >> 1;
}
static inline int32_t osc_tri(uint32_t ph)
{
    int32_t s = (int32_t)(ph >> 15);                 /* 0..131071 */
    return s < 65536 ? s - 32768 : 98303 - s;
}
static inline int32_t softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = TANH_Q15[256];                           /* continuous with the table */
    else
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}
static inline uint32_t noise32(int32_t *st)
{
    uint32_t s = (uint32_t)*st;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *st = (int32_t)s;
    return s;
}
static inline uint32_t pitch_inc(uint32_t p)
{
    uint32_t i = p + 64u, o = (i * 21846u) >> 22;     /* i / 192: the octave above PITCH_OCT's - 10 */
    return PITCH_OCT[i - o * 192u] >> (10u - o);
}
static inline int32_t amp_at(const vmod_t *m, uint32_t i)
{
    int32_t x = (m->amp1 - m->amp0) * (int32_t)i;
    return m->amp0 + ((x + ((x >> 31) & (CTL - 1))) >> CTL_LOG2);
}
#if BV_EXACT
static inline int32_t voice_amp(int32_t s, const vmod_t *m, uint32_t i)
{
    return mulq15(mulq15(s, amp_at(m, i)), VOICE_FS);
}
#endif
static inline int32_t soft_knee(int32_t y, int32_t k)
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k)
        return y;
    a = k + (softclip((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}
typedef struct { int32_t a1, a2, a3, k, ig; } rsvf_t;
static inline void rsvf_coef(rsvf_t *c, int32_t cut, int32_t res)
{
    int32_t i, g, k = RES_K[clamp(res, 0, 127)];
    uint32_t den;
    cut = clamp(cut, 0, 127 << 8);
    i = cut >> 8;
    g = (int32_t)RSVF_G[i] + (int32_t)(((int64_t)((int32_t)RSVF_G[i + 1] - (int32_t)RSVF_G[i]) * (cut & 255)) >> 8);
    den = (1u << 24) + (uint32_t)(((int64_t)g * (g + (k << 12))) >> 24);     /* 1 + g (g + k), Q24 */
    c->a1 = (int32_t)(0xFFFFFFFFu / (den >> 8)) << 8;                        /* 1 / den, Q24 */
    c->a2 = (int32_t)(((int64_t)c->a1 * g) >> 24);
    c->a3 = (int32_t)(((int64_t)c->a2 * g) >> 24);
    c->k = k;
    c->ig = res <= 100 ? 4096 : 4096 - (clamp(res, 0, 127) - 100) * 91;          /* the input, Q12: from RES 100 it falls to 0.4 */
}
static inline int32_t rsvf_key(int32_t cut, int32_t m, int32_t key, int32_t pitch16)
{
    return (cut << 8) + m + (((pitch16 - 960) * key * 2411) >> 14);
}
static inline int32_t rsvf_seed(int32_t res) { return res >= 119 ? 2000 << 8 : 0; }
static inline int32_t rsvf_sat(int32_t x, int32_t k)
{
    int32_t a = x >> 8;
    if (a < 0 ? -a <= k : a <= k)
        return x;
    return soft_knee(a, k) << 8;
}
static inline int32_t rsvf_run(const rsvf_t *c, int32_t in, int32_t *ic1, int32_t *ic2, uint32_t type)
{
    int32_t x = (in * c->ig) >> 4, v3 = x - *ic2, v1, v2;                   /* in << 8, times ig / 4096 */
    v1 = (int32_t)(((int64_t)c->a1 * *ic1 + (int64_t)c->a2 * v3) >> 24);
    v2 = *ic2 + (int32_t)(((int64_t)c->a2 * *ic1 + (int64_t)c->a3 * v3) >> 24);
    *ic1 = rsvf_sat(2 * v1 - *ic1, 120000);
    *ic2 = rsvf_sat(2 * v2 - *ic2, 6500);
    if (type == 0)
        return (v2 + 128) >> 8;
    if (type == 1)
        return (v1 + 128) >> 8;                           /* constant skirt: the peak rises with Q (1 / k), as the analog one does */
    return (x - (int32_t)(((int64_t)v1 * c->k) >> 12) - v2 + 128) >> 8;
}

/* ---- Mini-Tone eng_sid.c ---- */
#ifndef MT_SID_COMBINED
#define MT_SID_COMBINED 0
#endif
#define SID_NSTEP 4
#define SID_DT256 ((985248 * 256) / FS / SID_NSTEP)
#define SID_EXT_K ((105 * 985248 / 16) / FS)
static const uint8_t SID_WMASK[8] = {1, 2, 4, 8, 3, 5, 6, 7};
#define SID_LFSR_INIT 0x7FFFF8u
#define SID_OVER 8
static const uint8_t SID_TGAIN[2][4] = {{64, 16, 40, 96}, {16, 16, 16, 16}};
static inline uint32_t sid_lfsr(uint32_t r) { return ((r << 1) | (((r >> 22) ^ (r >> 17)) & 1u)) & 0x7FFFFFu; }
static inline uint32_t sid_w12(uint32_t mask, uint32_t ph0, uint32_t ph1, uint32_t pw, uint32_t ring, uint32_t lf,
                               const uint8_t (*wt)[4096])
{
    uint32_t a = ph0 >> 20, tri = (((ring ? ph0 ^ ph1 : ph0) & 0x80000000u ? ~ph0 : ph0) >> 19) & 0xFFFu;
    uint32_t pul = a >= pw ? 0xFFFu : 0u;
    switch (mask) {
    case 1:
        return tri;
    case 2:
        return a;
    case 4:
        return pul;
    case 8:
        return (((lf >> 22) & 1u) << 11) | (((lf >> 20) & 1u) << 10) | (((lf >> 16) & 1u) << 9) | (((lf >> 13) & 1u) << 8) |
               (((lf >> 11) & 1u) << 7) | (((lf >> 7) & 1u) << 6) | (((lf >> 4) & 1u) << 5) | (((lf >> 2) & 1u) << 4);
#if MT_SID_COMBINED
    case 3:
        return (uint32_t)wt[0][a] << 4;
    case 5:
        return ((uint32_t)wt[1][tri >> 1] << 4) & pul;
    case 6:
        return ((uint32_t)wt[2][a] << 4) & pul;
    default:
        return ((uint32_t)wt[3][a] << 4) & pul;
#else
    default:
        return a;
#endif
    }
}
static void sid_note_on(track_t *t, voice_t *v)
{
    const int16_t *p = t->p;
    uint32_t mask = SID_WMASK[(uint32_t)p[P_E0] & 7u], pw = (uint32_t)clamp(p[P_E1] * 32, 16, 4080), k, sum = 0;
    v->ph[1] = 0;
    if (!v->s[2])
        v->s[2] = (int32_t)SID_LFSR_INIT;
    v->s[0] = v->s[1] = v->s[4] = v->s[5] = 0;        /* (a retrigger of a sounding voice keeps them: engine_t.keep) */
    if (mask != 8u) {                                 /* the waveform's mean over a cycle: the voice plays around it, as the chip's */
        for (k = 0; k < 64u; k++)                     /* external filter would take it out (a narrow pulse is mostly DC) */
            sum += sid_w12(mask, (k << 26) + (1u << 25), 0, pw, 0, 0, 0);
        v->s[6] = (int32_t)(sum >> 6) - 2048;
    } else {
        v->s[6] = 0;
    }
}
MT_HOT static void sid_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t mask = SID_WMASK[(uint32_t)p[P_E0] & 7u], md = (uint32_t)p[P_E2] & 3u, fm = (uint32_t)p[P_E4] & 7u, i;
    uint32_t sync = md & 1u, ring = md >> 1, model = p[P_E7] != 0;
    const uint8_t (*wt)[4096] = 0; (void)model;
    uint32_t pw = (uint32_t)clamp(p[P_E1] * 32 + ((m->shape - (64 << 8)) >> 3), 16, 4080);
    uint32_t inc = m->inc, inc2 = 0, ph0 = v->ph[0], ph1 = v->ph[1], lf = (uint32_t)v->s[2] & 0x7FFFFFu;
    int32_t vbp = v->s[0], vlp = v->s[1], vhp = v->s[4], ext = v->s[5], dc = v->s[6], q = 0, wd = 0, gain = 16;
    uint32_t tab = mask == 3u || (mask >= 5u && mask != 8u);                 /* a sampled wave: SID_WAVE */
    uint32_t d0 = inc >> 3, d1 = 0;                                      /* (SID_OVER points a sample) */
    if (!lf)
        lf = SID_LFSR_INIT;
    if (sync || ring)
        inc2 = pitch_inc(clamp(m->pitch16 + p[P_E3] * 16, 0, 2047));
    d1 = inc2 >> 3;
    if (tab)
        gain = SID_TGAIN[model][mask == 3u ? 0 : mask - 4u];
    if (fm) {
        int32_t cq8 = clamp((p[P_E5] << 8) + m->cutoff, 0, 127 << 8), fc = (cq8 * 4128) >> 16;     /* 0 .. 2047 */
        wd = (((int32_t)SID_W0_6581[fc] << 1) * SID_DT256) >> 14;                                 /* w0 * step / 64 */
        q = SID_Q1024[(p[P_E6] >> 3) & 15];
    }
    for (i = 0; i < n; i++) {
        uint32_t w = sid_w12(mask, ph0, ph1, pw, ring, lf, wt);
        int32_t y;
        if (tab) {                                    /* the table's spikes are narrower than a sample's step: a box average */
            uint32_t j;                               /* keeps them from folding down as noise */
            for (j = 1; j < SID_OVER; j++)
                w += sid_w12(mask, ph0 + j * d0, ph1 + j * d1, pw, ring, lf, wt);
            w >>= 3;
        }
        y = (((int32_t)w - 2048 - dc) * 2 * gain) >> 4;                       /* reSID: * envelope 255 >> 7 */
        uint32_t old = ph0;
        ph0 += inc;
        if (mask == 8u) {                             /* the shift register is clocked as the accumulator's bit 19 rises */
            uint32_t c = (((ph0 - 0x08000000u) >> 28) - ((old - 0x08000000u) >> 28)) & 15u;
            while (c--)
                lf = sid_lfsr(lf);
        }
        if (inc2) {
            uint32_t o1 = ph1;
            ph1 += inc2;
            if (sync && !(o1 & 0x80000000u) && (ph1 & 0x80000000u)) {      /* the modulator's MSB rose: restart, and count */
                uint32_t f = (ph1 - 0x80000000u) / ((inc2 >> 16) | 1u);     /* the part of this sample after it, Q16 */
                ph0 = mulq16((int32_t)inc, f > 65535u ? 65535u : f);
            }
        }
        if (fm) {                                     /* reSID Filter::clock: Vi in, Vhp Vbp Vlp out */
            int32_t j, vi = y;
            for (j = 0; j < SID_NSTEP; j++) {
                int32_t dbp = (wd * vhp) >> 14, dlp = (wd * vbp) >> 14;
                vbp -= dbp;
                vlp -= dlp;
                vhp = ((vbp * q) >> 10) - vlp - vi;
            }
            vbp = clamp(vbp, -100000, 100000);          /* (a runaway is a wrong cutoff / resonance only here) */
            vlp = clamp(vlp, -100000, 100000);
            vhp = clamp(vhp, -100000, 100000);
            y = 0;
            if (fm & 1u)
                y += vlp;
            if (fm & 2u)
                y += vbp;
            if (fm & 4u)
                y += vhp;
        }
        y = clamp(y, -20000, 20000);
        ext += (((y << 8) - ext) * SID_EXT_K) >> 16;  /* the external high-pass: the chip's output stage takes the DC out */
        #ifdef MT_OUT
        MT_OUT(i, soft_knee((y - (ext >> 8)) << 3, 32000));
#else
        out[i] += voice_amp(soft_knee((y - (ext >> 8)) << 3, 32000), m, i);
#endif
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->s[0] = vbp;
    v->s[1] = vlp;
    v->s[2] = (int32_t)lf;
    v->s[4] = vhp;
    v->s[5] = ext;
}

/* ---- Mini-Tone eng_tb303.c ---- */
#define TB_ACC_DEC 84
static void tb_note_on(track_t *t, voice_t *v)
{
    uint32_t i;
    (void)t;
    if (!(v->env || v->env_out)) {                    /* a voice from silence: the filter from zero (the accent sweep stays) */
        v->ph[0] = 0;
        for (i = 0; i < 4u; i++)
            v->s[i] = 0;
        v->s[7] = 0;
    }
    v->s[4] = 1 << 24;                                /* the envelope starts at the top */
    v->s[6] |= 1;
}
static inline int32_t tb_envcut(int32_t e15, int32_t amount) { return (((e15 * amount) >> 7) * 13312) >> 15; }
MT_HOT static void tb_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t sq = (uint32_t)p[P_E0] & 1u, i, flags = (uint32_t)v->s[6];
    int32_t acc = v->vel > 110, acnt = p[P_E5], envm = p[P_E3], e = v->s[4], sw = v->s[5];
    int32_t s1 = v->s[0], s2 = v->s[1], s3 = v->s[2], s4 = v->s[3], dcs = v->s[7];
    int32_t cut, k, g, gg, g2, g3, g4, inv, drive = 32768 + p[P_E6] * 512, e15, ix, gt, accg = 32768 + (acc ? acnt * 128 : 0);
    uint32_t ph = v->ph[0], inc = m->inc, pw;
    if (!n)
        return;
    if (flags & 1u) {                                 /* a new note: the accent sweep charges (accented) or falls */
        sw += acc ? ((1 << 24) - sw) >> 2 : -(sw >> 1);
        v->s[6] = (int32_t)(flags & ~1u);
    }
    e -= mulq16(e, ENV_EXP[acc ? TB_ACC_DEC : clamp(p[P_E4], 0, 127)]);
    sw -= sw >> 10;                                   /* (the sweep's own, slow fall) */
    e15 = e >> 9;
    cut = (p[P_E1] << 8) + tb_envcut(e15, envm + (acc ? (envm * acnt >> 8) : 0)) + ((((sw >> 9) * acnt >> 7) * 4608) >> 15) + m->cutoff;
    cut = clamp(cut, 0, 127 << 8);
    ix = cut >> 8;                                    /* the stage coefficient G = g / (1 + g), Q12, from the table of tan */
    gt = SVF_G[ix];
    if (ix < 127)
        gt += ((SVF_G[ix + 1] - gt) * (cut & 255)) >> 8;
    g = (gt << 12) / (4096 + gt);
    gg = 4096 - g;                                    /* 1 - G */
    g2 = (g * g) >> 12;
    g3 = (g2 * g) >> 12;
    g4 = (g3 * g) >> 12;
    k = (p[P_E2] + (acc ? (acnt * 6 >> 7) : 0)) * 16384 / 127;       /* the feedback, Q12: 0..4 (4 oscillates) */
    k = clamp(k, 0, 16384 - 64);
    inv = (1 << 24) / (4096 + ((k * g4) >> 12));      /* 1 / (1 + k G^4), Q12 */
    pw = (uint32_t)(clamp(p[P_E7], 0, 127) * 28 + 520) << 20;       /* the square's width: ~12 .. ~88 % */
    for (i = 0; i < n; i++) {
        int32_t x, sg, u, y1, y2, y3, y4, y, t1, t2, t3, t4;
        x = sq ? osc_pulse(ph, inc, pw) : osc_saw(ph, inc);
        ph += inc;
        x = (x * 3) >> 2;
        if (p[P_E6])
            x = softclip(((x >> 2) * (drive >> 2)) >> 11);
        /* the delay free loop: y4 = G^4 u + sg, u = x - k y4 */
        t1 = (gg * s1 + 2048) >> 12;                  /* (1 - G) s: rounded, a truncation's bias would hold a DC offset at low cutoffs) */
        t2 = (gg * s2 + 2048) >> 12;
        t3 = (gg * s3 + 2048) >> 12;
        t4 = (gg * s4 + 2048) >> 12;
        sg = ((g3 * t1 + 2048) >> 12) + ((g2 * t2 + 2048) >> 12) + ((g * t3 + 2048) >> 12) + t4;
        u = x - ((k * (sg >> 2)) >> 10);
        u = ((u >> 2) * inv) >> 10;
        u = soft_knee(u, 20000);
        y1 = (g * u + gg * s1 + 2048) >> 12;
        y2 = (g * y1 + gg * s2 + 2048) >> 12;
        y3 = (g * y2 + gg * s3 + 2048) >> 12;
        y4 = (g * y3 + gg * s4 + 2048) >> 12;
        s1 = clamp(2 * y1 - s1, -150000, 150000);
        s2 = clamp(2 * y2 - s2, -150000, 150000);
        s3 = clamp(2 * y3 - s3, -150000, 150000);
        s4 = clamp(2 * y4 - s4, -150000, 150000);
        y = y3 + ((y4 - y3) >> 1);                    /* between the third and fourth pole: a little under 24 dB */
        y = (int32_t)(((int64_t)y * accg) >> 15);                         /* an accented note is louder */
        y = soft_knee(y, 16000);
        y = clamp(y << 1, -32767, 32767);
        y -= dcs >> 10;                               /* the DC blocker (7 Hz): the clips leave an asymmetric wave a DC offset */
        dcs += y;
        #ifdef MT_OUT
        MT_OUT(i, y);
#else
        out[i] += voice_amp(y, m, i);
#endif
    }
    v->ph[0] = ph;
    v->s[0] = s1;
    v->s[1] = s2;
    v->s[2] = s3;
    v->s[3] = s4;
    v->s[4] = e;
    v->s[5] = sw;
    v->s[7] = dcs;
}

/* ---- Mini-Tone eng_dual.c ---- */
#define DUAL_RESET_FROM 40u
#define DUAL_BEND_K 1580u
#define DVC_CUT P_FM1_SUS
#define DVC_RES P_FM1_REL
#define DVC_KEY P_FM1_LEVEL
static inline int32_t dual_asym(uint32_t ph)
{
    uint32_t a = 0x60000000u, t = ph < a ? ph + ph / 3u : 0x80000000u + (ph - a) / 5u * 4u;
    return sine_i(t);
}
static inline int32_t dual_w1(uint32_t w, uint32_t ph, uint32_t inc)
{
    return w ? (sine_i(ph) - osc_saw(ph, inc)) >> 1 : sine_i(ph);
}
static inline int32_t dual_w2(uint32_t w, uint32_t ph, uint32_t inc)
{
    switch (w) {
    case 1: return dual_asym(ph);
    case 2: return osc_tri(ph);
    case 3: return (sine_i(ph) - osc_saw(ph, inc)) >> 1;
    case 4: return osc_saw(ph, inc);
    default: return sine_i(ph);
    }
}
static void dual_note_on(track_t *t, voice_t *v)
{
    if ((uint32_t)t->p[P_E4] >= DUAL_RESET_FROM)
        v->ph[0] = v->ph[1] = 0;
    v->s[0] = v->s[1] = v->s[2] = 1 << 24;
    v->s[4] = 0;                                          /* the voice filter (a retrigger keeps it: engine_t.keep) */
    v->s[5] = rsvf_seed(t->p[DVC_RES]);
}
MT_HOT static void dual_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t cf = (uint32_t)p[P_E4] % 80u, mode = (cf % 40u) / 10u, w1 = (cf % 10u) / 5u, w2 = cf % 5u, i;
    int32_t tune = p[P_E0], det = p[P_E1], bend = p[P_E5], bal = p[P_E6], drive = p[P_E7];
    int32_t e1o = v->s[0], e2o = v->s[1], beo = v->s[2], e1n, e2n, ben;
    int32_t b1 = 16384, b2 = 16384, l1, l2, d1, d2, bo, bn, tr;
    int32_t p1o, p1n, p2o, p2n;
    uint32_t inc1, inc2, ph0 = v->ph[0], ph1 = v->ph[1];
    int32_t di1, di2, in1, in2, fcut = clamp(p[DVC_CUT], 0, 127), fres = clamp(p[DVC_RES], 0, 127), fi1 = v->s[4], fi2 = v->s[5];
    uint32_t fty = (uint32_t)p[P_FTYPE] % 3u, fon = fcut < 127 || fres > 0 || fty;
    rsvf_t rf;
    if (!n)
        return;
    e1n = e1o - mulq16(e1o, ENV_EXP[p[P_E2] & 127]);
    e2n = e2o - mulq16(e2o, ENV_EXP[p[P_E3] & 127]);
    ben = beo - mulq16(beo, DUAL_BEND_K);
    bo = (int32_t)((uint32_t)(beo >> 9) * (uint32_t)(bend * 3) >> 15);     /* the bend in 1/16 semitone, this block's ends */
    bn = (int32_t)((uint32_t)(ben >> 9) * (uint32_t)(bend * 3) >> 15);
    if (bal > 0)                                          /* oscillator 1 fades to the right */
        b1 = 16384 - bal * 256;
    else if (bal < 0)                                     /* oscillator 2 to the left */
        b2 = 16384 + bal * 256;
    b1 = b1 < 0 ? 0 : b1;
    b2 = b2 < 0 ? 0 : b2;
    p1o = clamp(m->pitch16 + tune * 16 + bo, 0, 2047);
    p1n = clamp(m->pitch16 + tune * 16 + bn, 0, 2047);
    p2o = clamp(m->pitch16 + (tune + det) * 16 + bo, 0, 2047);
    p2n = clamp(m->pitch16 + (tune + det) * 16 + bn, 0, 2047);
    in1 = (int32_t)pitch_inc((uint32_t)p1o);
    in2 = (int32_t)pitch_inc((uint32_t)p2o);
    di1 = ((int32_t)pitch_inc((uint32_t)p1n) - in1) / (int32_t)n;
    di2 = ((int32_t)pitch_inc((uint32_t)p2n) - in2) / (int32_t)n;
    l1 = e1o >> 9;
    l2 = e2o >> 9;
    d1 = ((e1n >> 9) - l1) / (int32_t)n;
    d2 = ((e2n >> 9) - l2) / (int32_t)n;
    tr = 32768 + mulq15((beo >> 9), bend * 258);          /* the transient: up to twice the level at the start of a bend */
    if (fon)
        rsvf_coef(&rf, rsvf_key(fcut, m->cutoff, clamp(p[DVC_KEY], 0, 127), m->pitch16), fres);
    for (i = 0; i < n; i++) {
        int32_t a1 = mulq15(l1, b1), a2 = mulq15(l2, b2), s, c;
        inc1 = (uint32_t)in1;
        inc2 = (uint32_t)in2;
        if (mode >= 2u) {                                 /* FM: oscillator 2 modulates oscillator 1's phase (index up to 2 pi at full depth) */
            int32_t mo = dual_w2(w2, ph1, inc2);
            c = dual_w1(w1, ph0 + ((uint32_t)mulq15(mo, a2 << 1) << 17), inc1);
            c = mulq15(c, a1 << 1);
            s = mode == 3u ? mulq15(c, mulq15(dual_w2(w2, ph1, inc2), a2)) << 2 : c;
        } else {
            int32_t o1 = dual_w1(w1, ph0, inc1), o2 = dual_w2(w2, ph1, inc2);
            s = mode == 1u ? mulq15(mulq15(o1, a1), mulq15(o2, a2)) << 2 : mulq15(o1, a1) + mulq15(o2, a2);
        }
        s = mulq15(s, tr) * 3 >> 2;                       /* (-2.5 dB: two oscillators at 50 % each are a full-scale sum) */
        if (drive)
            s = softclip(((s >> 2) * (int32_t)(256 + drive * 50)) >> 6);
        else
            s = clamp(s, -32767, 32767);
        if (fon)
            s = soft_knee(rsvf_run(&rf, s >> 1, &fi1, &fi2, fty), 16000) << 1;
        #ifdef MT_OUT
        MT_OUT(i, s);
#else
        out[i] += voice_amp(s, m, i);
#endif
        ph0 += inc1;
        ph1 += inc2;
        in1 += di1;
        in2 += di2;
        l1 += d1;
        l2 += d2;
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->s[0] = e1n;
    v->s[1] = e2n;
    v->s[2] = ben;
    v->s[4] = fi1;
    v->s[5] = fi2;
}

/* ---- Mini-Tone eng_ana4.c ---- */
#define AP_FA P_FM1_ATK          /* the filter envelope: A D S R in this order (a4_adsr reads them as an array) */
#define AP_FD P_FM1_DEC
#define AP_FS P_FM1_SUS
#define AP_FR P_FM1_REL
#define AP_LEV1 P_FM1_LEVEL
#define AP_GA P_FM2_ATK          /* ENV 2: ATK DEC, AMT, DST */
#define AP_GD P_FM2_DEC
#define AP_GAM P_FM2_SUS
#define AP_GDS P_FM2_REL
#define AP_LEV2 P_FM2_LEVEL
#define AP_NOIS P_FM3_ATK
#define AP_SYNC P_FM3_DEC
#define AP_F1EN P_FM3_SUS
#define AP_RES1 P_FM3_REL
#define AP_CUT1 P_FM3_LEVEL
#define AP_DRV P_FM4_ATK
#define AP_F2MD P_FM4_DEC
#define AP_KEY P_FM4_SUS         /* the filters' key tracking */
#define AP_RES2 P_FM4_REL
#define AP_CUT2 P_FM4_LEVEL
_Static_assert(AP_FS == AP_FA + 2 && AP_FR == AP_FA + 3 && AP_GDS == AP_GA + 3, "a4_adsr reads A D S R as an array");

#define A4_E2_OFF 0u
#define A4_E2_UP 1u
#define A4_E2_DOWN 2u
#define A4_E2_PW 3u
#define A4_E2_F2 4u
static inline int32_t a4_adsr(const int16_t *a, int32_t e, uint32_t *st, uint32_t gate, uint32_t ad)
{
    if (!gate && !ad)
        *st = 2;
    if (*st == 0) {
        if (!a[0]) {
            e = 1 << 24;
        } else {
            e += (int32_t)ENV_LIN[a[0] & 127];
        }
        if (e >= (1 << 24)) {
            e = 1 << 24;
            *st = 1;
        }
    } else if (*st == 1) {
        int32_t tg = ad ? 0 : a[2] >= 127 ? 1 << 24 : (int32_t)a[2] << 17;
        e += mulq16(tg - e, ENV_EXP[a[1] & 127]);
    } else {
        e -= mulq16(e, ENV_EXP[a[3] & 127]);
    }
    return clamp(e, 0, 1 << 24);
}
static void a4_note_on(track_t *t, voice_t *v)
{
    uint32_t i, *cnt = t >= &trk[0] && t < &trk[NPART] ? (uint32_t *)ENG_MEM(t - trk) : 0;   /* the notes started: the noise's seed */
    if (!(v->env || v->env_out)) {                    /* a voice from silence: everything from zero */
        v->ph[0] = v->ph[1] = v->ph[2] = 0;
        for (i = 0; i < 6u; i++)
            v->s[i] = 0;
        v->s[1] = rsvf_seed(t->p[AP_RES1]);               /* (filter 1's low-pass state: a ring from a silent voice) */
        v->s[3] = rsvf_seed(t->p[AP_RES2]);
        v->s[7] = (int32_t)((((v->note + 1u) * 0x9E3779B9u) ^ ((cnt ? ++*cnt : 1u) * 0xC2B2AE35u)) | 1u);
    }
    v->s[6] = 0;                                      /* both envelopes attack (a retrigger starts from where they are) */
    if (!v->s[7])
        v->s[7] = 0x2545F491;
}
static inline int32_t a4_osc(uint32_t w, uint32_t ph, uint32_t inc, uint32_t pw)
{
    switch (w) {
    case 1: return osc_tri(ph);
    case 2: return osc_saw(ph, inc);
    case 3: return osc_pulse(ph, inc, pw);
    default: return sine_i(ph);
    }
}
static inline int32_t a4_flt(const rsvf_t *c, uint32_t ty, int32_t in, int32_t *ic1, int32_t *ic2)
{
    return soft_knee(rsvf_run(c, in, ic1, ic2, ty), 16000);
}
static inline int32_t a4_xamt(int32_t e15, int32_t am) { return (e15 * am) >> 7; }
static inline int32_t a4_cut(int32_t knob, int32_t env15, int32_t amt, int32_t key, int32_t mod)
{
    return (knob << 8) - (((32767 - env15) * amt) >> 7) + key + mod;
}
MT_HOT static void a4_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t w1 = (uint32_t)p[P_E0] & 3u, w2 = (uint32_t)p[P_E4] & 3u, i, st = (uint32_t)v->s[6];
    uint32_t fst = st & 3u, xst = (st >> 4) & 3u, f2m = (uint32_t)p[AP_F2MD] % 6u, f2ty = f2m % 3u, par = f2m >= 3u;
    uint32_t ds = (uint32_t)p[AP_GDS] % 5u, sync = (uint32_t)p[AP_SYNC] & 1u;
    int32_t fe, xe, fe15, xe15, zo = 0, zn = 0, pwx = 0, c2x = 0, key, cut1, cut2;
    uint32_t xst2;
    int32_t pw12, l1 = p[AP_LEV1] * 258, l2 = p[AP_LEV2] * 258, ls = p[P_E3] * 258, ln = p[AP_NOIS] * 258;
    int32_t drv = p[AP_DRV], drive = 32768 + drv * 512, ct = p[P_E7] * 2367 / 1000;
    int32_t ic1 = v->s[0], ic2 = v->s[1], jc1 = v->s[2], jc2 = v->s[3], rng = v->s[7];
    int32_t p1o, p1n, p2o, p2n, in1, in2, di1, di2;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], pw;
    rsvf_t f1, f2;
    if (!n)
        return;
    fe = a4_adsr(&p[AP_FA], v->s[4], &fst, v->gate, 0);
    xe = a4_adsr(&p[AP_GA], v->s[5], &xst, 1, 1);
    xst2 = xst;
    fe15 = fe >> 9;
    xe15 = xe >> 9;
    if (ds == A4_E2_PW)
        pwx = a4_xamt(xe15, p[AP_GAM]) >> 3;           /* 0..4064: the 12-bit width */
    else if (ds == A4_E2_F2)
        c2x = a4_xamt(xe15, p[AP_GAM]);                /* up to the whole range of cutoffs: 127 << 8 */
    key = (((m->pitch16 - 960) * 19) >> 1) * p[AP_KEY] / 127;   /* KEY 100 %: half a step a semitone (a step = 256, a semitone ~1.2 steps) */
    pw12 = clamp(p[P_E1] * 32 + pwx + ((m->shape - (64 << 8)) >> 3), 16, 4080);
    pw = (uint32_t)pw12 << 20;
    cut1 = a4_cut(p[AP_CUT1], fe15, p[AP_F1EN], key, m->cutoff);
    cut2 = (p[AP_CUT2] << 8) + key + m->cutoff + c2x;
    rsvf_coef(&f1, cut1, p[AP_RES1]);
    rsvf_coef(&f2, cut2, p[AP_RES2]);
    if (ds == A4_E2_UP || ds == A4_E2_DOWN) {          /* the zap falls over the block: its ends are this tick's and the next's */
        zo = a4_xamt(xe15, p[AP_GAM]) * 384 >> 15;     /* up to two octaves, in 1/16 semitone */
        zn = a4_xamt(a4_adsr(&p[AP_GA], xe, &xst2, 1, 1) >> 9, p[AP_GAM]) * 384 >> 15;
        if (ds == A4_E2_DOWN) {
            zo = -zo;
            zn = -zn;
        }
    }
    p1o = clamp(m->pitch16 + p[P_E2] * 16 + zo, 0, 2047);
    p1n = clamp(m->pitch16 + p[P_E2] * 16 + zn, 0, 2047);
    p2o = clamp(m->pitch16 + p[P_E6] * 16 + zo, 0, 2047);
    p2n = clamp(m->pitch16 + p[P_E6] * 16 + zn, 0, 2047);
    in1 = (int32_t)pitch_inc((uint32_t)p1o);
    in2 = (int32_t)pitch_inc((uint32_t)p2o);
    di1 = ((int32_t)pitch_inc((uint32_t)p1n) - in1) / (int32_t)n;
    di2 = ((int32_t)pitch_inc((uint32_t)p2n) - in2) / (int32_t)n;
    in1 += (in1 >> 12) * m->fine;                      /* UNISON, TUNE and bend below 1/16 semitone */
    in2 += (in2 >> 12) * (m->fine + ct);
    for (i = 0; i < n; i++) {
        int32_t s, o1, o2, o3 = 0, nz = 0, acc, y, y2;
        uint32_t oph = ph0;
        o1 = a4_osc(w1, ph0, (uint32_t)in1, pw);
        ph0 += (uint32_t)in1;
        if (sync && ph0 < oph)
            ph1 = 0;                                   /* osc 2 restarts with every cycle of osc 1 (naive, as SID's) */
        o2 = a4_osc(w2, ph1, (uint32_t)in2, pw);
        ph1 += (uint32_t)in2;
        if (ls) {
            o3 = sine_i(ph2);
            ph2 += (uint32_t)in1 >> 1;                 /* one octave below oscillator 1 */
        }
        if (ln)
            nz = (int32_t)noise32(&rng) >> 16;
        acc = mulq15(o1, l1) + mulq15(o2, l2) + mulq15(o3, ls) + mulq15(nz, ln);
        s = clamp(acc * 5 >> 3, -65535, 65535);        /* two full oscillators peak at 1.25 */
        if (drv)
            s = softclip(((s >> 2) * (drive >> 2)) >> 11);
        s >>= 1;
        y = a4_flt(&f1, (uint32_t)p[P_FTYPE] % 3u, s, &ic1, &ic2);
        if (par) {
            y2 = a4_flt(&f2, f2ty, s, &jc1, &jc2);
            y = (y + y2) * 23 >> 5;                    /* (-3 dB: two paths) */
        } else {
            y = a4_flt(&f2, f2ty, y, &jc1, &jc2);
        }
        #ifdef MT_OUT
        MT_OUT(i, clamp(y << 1, -32767, 32767));
#else
        out[i] += voice_amp(clamp(y << 1, -32767, 32767), m, i);
#endif
        in1 += di1;
        in2 += di2;
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->ph[2] = ph2;
    v->s[0] = ic1;
    v->s[1] = ic2;
    v->s[2] = jc1;
    v->s[3] = jc2;
    v->s[4] = fe;
    v->s[5] = xe;
    v->s[6] = (int32_t)(fst | (xst << 4));
    v->s[7] = rng;
}
