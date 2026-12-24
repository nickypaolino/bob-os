/* SPACE, being chosen: five reverbs behind one switch (docs/rebuild/FX_PLAN_V08.md), numbers on the screen so the ears
 * decide. The one that wins stays, the rest of this file goes.
 *   1  the SPACE that was here until 2026-12-24, its own way: DECAY is its old knob
 *   2  the same, with a low cut before it
 *   3  PLATE (Clouds'), 4 HALL, 5 SPRING: Elixir's (third_party/elixir), with the same low cut: Drumtonic's filter
 *      (third_party/drumtonic)
 * The tracks send to it as they are mixed; a block later it is one more job on either core, as a JUNO's bus is
 * (synth.c), and its return joins the mix before PUMP. OFF costs nothing and changes nothing.
 * And the master's FILTER, which is the same filter code. */
#include "reverb.h"
#include "dsp.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wdeclaration-after-statement"
#endif
#define ELX_RAM H1_RAM_DSP
#define ELX_POOL
#ifdef H1_DEVICE
#define ELX_HOT __attribute__((section(".data.hot"), aligned(4)))    /* (the second core may not read flash) */
#else
#define ELX_HOT
#endif
#include "../third_party/elixir/reverb.h"
#define FX_FILTER_RAM H1_RAM_DSP
#include "../third_party/drumtonic/fx_filter.h"

/* ---- 1 and 2: the old SPACE (core/fx.c at 628148b), to the bit ------------------------- */
#define PL_PD  256u
#define PL_AP0  79u
#define PL_AP1 113u
#define PL_AP2 167u
#define PL_AP3 277u
#define PL_DA1 1009u
#define PL_DL1 1249u
#define PL_DA2 2089u
#define PL_DL2 1171u
#define PL_DB1 1019u
#define PL_DR1  991u
#define PL_DB2 2179u
#define PL_DR2 1213u
#define PL_TOTAL (PL_PD + PL_AP0 + PL_AP1 + PL_AP2 + PL_AP3 + \
                  PL_DA1 + PL_DL1 + PL_DA2 + PL_DL2 + \
                  PL_DB1 + PL_DR1 + PL_DB2 + PL_DR2)

#define PL_OFF_PD   0u
#define PL_OFF_AP0  (PL_OFF_PD  + PL_PD)
#define PL_OFF_AP1  (PL_OFF_AP0 + PL_AP0)
#define PL_OFF_AP2  (PL_OFF_AP1 + PL_AP1)
#define PL_OFF_AP3  (PL_OFF_AP2 + PL_AP2)
#define PL_OFF_DA1  (PL_OFF_AP3 + PL_AP3)
#define PL_OFF_DL1  (PL_OFF_DA1 + PL_DA1)
#define PL_OFF_DA2  (PL_OFF_DL1 + PL_DL1)
#define PL_OFF_DL2  (PL_OFF_DA2 + PL_DA2)
#define PL_OFF_DB1  (PL_OFF_DL2 + PL_DL2)
#define PL_OFF_DR1  (PL_OFF_DB1 + PL_DB1)
#define PL_OFF_DB2  (PL_OFF_DR1 + PL_DR1)
#define PL_OFF_DR2  (PL_OFF_DB2 + PL_DB2)


#define RMEM_W (sizeof(elx_mem_t) / 4u)
static union { int16_t old[PL_TOTAL]; elx_mem_t elx; uint32_t w[RMEM_W]; } rmem H1_POOL;   /* one of them at a time */
_Static_assert(sizeof(elx_mem_t) >= PL_TOTAL * 2u, "the old SPACE fits where Elixir's are");
#define plate_buf (rmem.old)
static uint16_t pl_i[13];
static f32 pl_lp_a, pl_lp_b, pl_lfo_a, pl_lfo_b, pl_ol, pl_or, wet_s, room_s;
static DcBlock pl_dc_a, pl_dc_b;
static Svf pl_aa_f;
static Bq2 pl_aa_in, pl_aa_l, pl_aa_r;

H1_INL int16_t pl_pack(f32 x)
{
    f32 v = clampf(x, -0.9999f, 0.9999f) * 32767.0f;
    return (int16_t)v;
}

H1_INL f32 old_ap(int16_t *buf, uint16_t *idx, uint16_t len, f32 x, f32 g)
{
    uint16_t k = *idx;
    f32 d = (f32)buf[k] * (1.0f / 32768.0f);
    f32 v = x + g * d;
    buf[k] = pl_pack(v);
    if (++k >= len) k = 0u;
    *idx = k;
    return d - g * v;
}

H1_INL f32 pl_ap_mod(int16_t *buf, uint16_t *idx, uint16_t len, f32 x, f32 g, f32 mod_off)
{
    uint16_t w = *idx;
    f32 delay = (f32)(len - 16u) + mod_off; /* mod_off in [-10..+10] -> strictly inside [1..len-2] */
    int32_t d0 = ifloor(delay);
    f32 fr = delay - (f32)d0;
    int32_t p0 = (int32_t)w - d0;
    int32_t p1 = p0 - 1;
    f32 a, b, d, v;
    if (p0 < 0) p0 += (int32_t)len;
    if (p1 < 0) p1 += (int32_t)len;
    a = (f32)buf[p0];
    b = (f32)buf[p1];
    d = (a + (b - a) * fr) * (1.0f / 32768.0f);
    v = x + g * d;
    buf[w] = pl_pack(v);
    if (++w >= len) w = 0u;
    *idx = w;
    return d - g * v;
}

H1_INL f32 pl_dly(int16_t *buf, uint16_t *idx, uint16_t len, f32 x)
{
    uint16_t k = *idx;
    f32 y = (f32)buf[k] * (1.0f / 32768.0f);
    buf[k] = pl_pack(x);
    if (++k >= len) k = 0u;
    *idx = k;
    return y;
}

H1_INL f32 pl_tap(const int16_t *buf, uint16_t w, uint16_t len, uint16_t ago)
{
    int32_t p = (int32_t)w - (int32_t)ago;
    if (p < 0) p += (int32_t)len;
    return (f32)buf[p] * (1.0f / 32768.0f);
}

static __attribute__((noinline)) H1_RAM_DSP void old_space(const f32 *in, f32 *l, f32 *r, f32 wet, f32 room, f32 damp)
{
    f32 ws = wet_s, rs = room_s;
    /* Scale send down 4x (~12.5 dB extra internal int16 tank headroom), make up cleanly at return */
    const f32 in_gain = 0.10f;
    f32 dlfo_a = 0.57f / (H1_SR_HZ * 0.5f);
    f32 dlfo_b = 0.73f / (H1_SR_HZ * 0.5f);
    int n;

    for (n = 0; n < CTRL; n += 2) {
        f32 in0, in1, aa0, aa1, mono, pd, diff, a_in, b_in, ya, yb, wl, wr;
        f32 mod_a, mod_b, tap_l, tap_r;

        ws += (wet - ws) * 0.004f;
        rs += (room - rs) * 0.004f;

        in0 = in[n];
        in1 = in[n + 1];
        /* 2-pole Butterworth anti-alias filter BEFORE /2 decimation */
        aa0 = bq2_lp(&pl_aa_f, &pl_aa_in, in0 * in_gain);
        aa1 = bq2_lp(&pl_aa_f, &pl_aa_in, in1 * in_gain);
        mono = 0.5f * (aa0 + aa1);

        /* Pre-delay (~11.6 ms @ 22.05 kHz) + 4 Clouds/Dattorro input diffusers */
        pd = pl_dly(&plate_buf[PL_OFF_PD], &pl_i[0], PL_PD, mono);
        diff = old_ap(&plate_buf[PL_OFF_AP0], &pl_i[1], PL_AP0, pd,   0.625f);
        diff = old_ap(&plate_buf[PL_OFF_AP1], &pl_i[2], PL_AP1, diff, 0.625f);
        diff = old_ap(&plate_buf[PL_OFF_AP2], &pl_i[3], PL_AP2, diff, 0.500f);
        diff = old_ap(&plate_buf[PL_OFF_AP3], &pl_i[4], PL_AP3, diff, 0.500f);

        /* Quadrature LFO modulation for lush non-metallic shimmer */
        pl_lfo_a += dlfo_a; if (pl_lfo_a >= 1.0f) pl_lfo_a -= 1.0f;
        pl_lfo_b += dlfo_b; if (pl_lfo_b >= 1.0f) pl_lfo_b -= 1.0f;
        mod_a = tsin(pl_lfo_a) * 8.5f;
        mod_b = tsin(pl_lfo_b) * 8.5f;

        /* Cross-coupled Tank Loop A */
        a_in = diff + pl_tap(&plate_buf[PL_OFF_DR2], pl_i[12], PL_DR2, PL_DR2 - 1u) * rs;
        ya = pl_ap_mod(&plate_buf[PL_OFF_DA1], &pl_i[5], PL_DA1, a_in, -0.60f, mod_a);
        ya = pl_dly(&plate_buf[PL_OFF_DL1],    &pl_i[6], PL_DL1, ya);
        pl_lp_a += (ya - pl_lp_a) * damp;
        ya = dc_tick(&pl_dc_a, pl_lp_a, 0.994f);
        ya = old_ap(&plate_buf[PL_OFF_DA2],     &pl_i[7], PL_DA2, ya * rs, 0.50f);
        (void)pl_dly(&plate_buf[PL_OFF_DL2],   &pl_i[8], PL_DL2, ya);

        /* Cross-coupled Tank Loop B */
        b_in = diff + pl_tap(&plate_buf[PL_OFF_DL2], pl_i[8], PL_DL2, PL_DL2 - 1u) * rs;
        yb = pl_ap_mod(&plate_buf[PL_OFF_DB1], &pl_i[9],  PL_DB1, b_in, -0.60f, mod_b);
        yb = pl_dly(&plate_buf[PL_OFF_DR1],    &pl_i[10], PL_DR1, yb);
        pl_lp_b += (yb - pl_lp_b) * damp;
        yb = dc_tick(&pl_dc_b, pl_lp_b, 0.994f);
        yb = old_ap(&plate_buf[PL_OFF_DB2],     &pl_i[11], PL_DB2, yb * rs, 0.50f);
        (void)pl_dly(&plate_buf[PL_OFF_DR2],   &pl_i[12], PL_DR2, yb);

        /* Symmetric Dattorro multi-tap stereo decorrelation (0.00 dB L/R balance) */
        tap_l =  0.55f * pl_tap(&plate_buf[PL_OFF_DL1], pl_i[6],  PL_DL1, 211u)
               + 0.45f * pl_tap(&plate_buf[PL_OFF_DL1], pl_i[6],  PL_DL1, 877u)
               - 0.40f * pl_tap(&plate_buf[PL_OFF_DA2], pl_i[7],  PL_DA2, 1291u)
               + 0.45f * pl_tap(&plate_buf[PL_OFF_DL2], pl_i[8],  PL_DL2, 709u)
               - 0.35f * pl_tap(&plate_buf[PL_OFF_DR1], pl_i[10], PL_DR1, 563u)
               - 0.30f * pl_tap(&plate_buf[PL_OFF_DR2], pl_i[12], PL_DR2, 419u);

        tap_r =  0.55f * pl_tap(&plate_buf[PL_OFF_DR1], pl_i[10], PL_DR1, 199u)
               + 0.45f * pl_tap(&plate_buf[PL_OFF_DR1], pl_i[10], PL_DR1, 757u)
               - 0.40f * pl_tap(&plate_buf[PL_OFF_DB2], pl_i[11], PL_DB2, 1327u)
               + 0.45f * pl_tap(&plate_buf[PL_OFF_DR2], pl_i[12], PL_DR2, 683u)
               - 0.35f * pl_tap(&plate_buf[PL_OFF_DL1], pl_i[6],  PL_DL1, 593u)
               - 0.30f * pl_tap(&plate_buf[PL_OFF_DL2], pl_i[8],  PL_DL2, 433u);

        wl = tap_l * ws * 3.85f;
        wr = tap_r * ws * 3.85f;

        /* 2-pole Butterworth anti-alias reconstruction on BOTH upsampled return channels */
        l[n]     = bq2_lp(&pl_aa_f, &pl_aa_l, 0.5f * (pl_ol + wl));
        r[n]     = bq2_lp(&pl_aa_f, &pl_aa_r, 0.5f * (pl_or + wr));
        l[n + 1] = bq2_lp(&pl_aa_f, &pl_aa_l, wl);
        r[n + 1] = bq2_lp(&pl_aa_f, &pl_aa_r, wr);
        pl_ol = wl;
        pl_or = wr;
    }
    wet_s = ws;
    room_s = rs;
}

/* ---- the master's FILTER ---------------------------------------------------------------- */
uint8_t mflt_knob[2] = {50, 0};
static fx_filter_t mflt;
H1_RAM_DSP void mflt_block(f32 *L, f32 *R)
{
    fx_filter_set_t q;
    const int f = imin(mflt_knob[0], 100);
    q.f_mode = f == 50 ? 0 : f < 50 ? 1 : 2;     /* as Drumtonic has it: down from 20 kHz or up from 20 Hz, 10 octaves */
    q.f_oct = f < 50 ? FX_F_TOP - (f32)(50 - f) * 0.2f : FX_F_BOT + (f32)(f - 50) * 0.2f;
    q.f_k = 0.7654f - 0.5154f * 0.01f * (f32)imin(mflt_knob[1], 100);   /* (its RESO goes to Q 12.5: here to 4, it is the mix) */
    if (!q.f_mode && !mflt.fm) return;
    fx_filter(&mflt, &q, L, R, CTRL);
}

/* ---- the switch ------------------------------------------------------------------------ */
uint8_t rvb_type;
static const uint8_t KNOB0[RVB_NTYPE][RVB_NKNOB] = {{0, 0, 0}, {40, 0, 0}, {62, 40, 4}, {9, 40, 4}, {63, 40, 4}, {82, 40, 4}};
uint8_t rvb_knob[RVB_NTYPE][RVB_NKNOB];
const char *const rvb_cut_name[10] = {"OFF", "60", "90", "120", "160", "200", "250", "300", "400", "500"};
f32 rvb_in[CTRL];
uint8_t rvb_fed;

#define FADE (1.0f / 8.0f)                       /* a new TYPE: 6 ms out, the memory emptied, 6 ms in */
static struct {
    uint8_t want, cur, clearing, idle, has;      /* has: rout holds a return */
    uint8_t size, damp;                          /* Elixir's SIZE and DAMP */
    uint16_t pos;                                /* the emptying */
    f32 g, wet, room, lp, out;                   /* the fade; the old SPACE's settings; the number's own loudness */
    fx_filter_t hp;
    fx_filter_set_t hs;
} rq;
static f32 rout[2][CTRL];
static int32_t ri[CTRL], ro[CTRL];

/* DECAY 0..100 is each number's own whole range, so no part of the knob is dead: 60 dB in (measured, DAMP 40)
 *   1  1.4 .. 6.3 s    2  0.9 .. 6.8 s    3  1.8 .. 13 s    4  0.4 .. 4.9 s    5  0.4 .. 3.1 s
 * and each starts at 2 s */
/* and as loud as each other: 5 dB under what was sent (K-weighted: the demos' claps, 303 and JUNO, and all but the kick) */
static const f32 LOUD[RVB_NTYPE] = {0.0f, 7.20f, 8.65f, 1.193f, 0.677f, 0.697f};
/* the low cuts in Hz, log2 */
static const f32 CUT[10] = {FX_F_BOT, 5.906891f, 6.491853f, 6.906891f, 7.321928f, 7.643856f, 7.965784f, 8.228819f,
                            8.643856f, 8.965784f};

static H1_RAM_DSP void rvb_empty(void)           /* every state of every number; the memory is emptied apart */
{
    int i;
    rev_clear();
    for (i = 0; i < 13; i++) pl_i[i] = 0u;
    pl_lp_a = pl_lp_b = pl_ol = pl_or = 0.0f;
    pl_dc_a.x1 = pl_dc_a.y1 = pl_dc_b.x1 = pl_dc_b.y1 = 0.0f;
    pl_aa_in.s[0] = pl_aa_in.s[1] = pl_aa_l.s[0] = pl_aa_l.s[1] = pl_aa_r.s[0] = pl_aa_r.s[1] = 0.0f;
    wet_s = rq.wet;
    room_s = rq.room;
}

void rvb_init(void)
{
    uint32_t i;
    rvb_type = 0u;
    mflt_knob[0] = 50u; mflt_knob[1] = 0u; mflt.fm = 0;
    for (i = 0; i < RVB_NTYPE * RVB_NKNOB; i++) rvb_knob[i / RVB_NKNOB][i % RVB_NKNOB] = KNOB0[i / RVB_NKNOB][i % RVB_NKNOB];
    for (i = 0; i < RMEM_W; i++) rmem.w[i] = 0u;
    elx_mem = &rmem.elx;
    bq2_butter_set(&pl_aa_f, 8200.0f, H1_SR_HZ);
    H1_FAR(rvb_empty)();
    pl_lfo_a = 0.0f;
    pl_lfo_b = 0.25f;                            /* (a quarter turn apart) */
    rq.want = rq.cur = rq.clearing = rq.idle = rq.has = 0u;
    rq.g = 0.0f;
    rq.hp.fm = 0;
    rvb_fed = 0u;
    for (i = 0; i < CTRL; i++) rvb_in[i] = 0.0f;
}

/* the page's knobs, for the number that sounds now */
static void rvb_knobs(int t)
{
    const uint8_t *k = rvb_knob[t];
    const int d = imin(k[RVB_DECAY], 100), m = imin(k[RVB_DAMP], 100);
    const f32 x = (f32)d * 0.01f;
    if (t == 1) {                                /* as the old knob had it: louder, longer and darker at once */
        rq.wet = x * (0.34f + 0.56f * x);
        rq.room = 0.54f + 0.39f * x;
        rq.lp = 0.72f - 0.14f * x;
    } else {
        rq.wet = 0.2256f;                        /* (1's at the start) */
        rq.room = 0.30f + 0.64f * x;
        rq.lp = 0.944f - 0.0070f * (f32)m;
        rq.size = (uint8_t)(d * (t == 3 ? 108 : 127) / 100);
        rq.damp = (uint8_t)(m * 127 / 100);
    }
    rq.hs.f_mode = t >= 2 && k[RVB_LOWCUT] ? 2 : 0;
    rq.hs.f_oct = CUT[imin(k[RVB_LOWCUT], 9)];
    rq.hs.f_k = 0.7654f;                         /* (its RESO at 0: flat) */
    rq.out = LOUD[t];
}

int rvb_ready(void)
{
    static const uint8_t COST[RVB_NTYPE] = {0, 6, 6, 4, 4, 4};   /* (435 instructions a sample, 208 and about as many) */
    rq.want = rvb_type < RVB_NTYPE ? rvb_type : 0u;
    if (!rq.cur && rq.want && !rq.clearing) {
        rvb_knobs(rq.want);
        H1_FAR(rvb_empty)();
        rq.cur = rq.want;
        rq.g = 0.0f;
        rq.idle = 0u;
    }
    if (!rq.cur) { rq.has = 0u; return 0; }
    rvb_knobs(rq.cur);
    if (rvb_fed) rq.idle = 0u;
    if (rq.idle >= 255u && rq.want == rq.cur && !rq.clearing) { rq.has = 0u; return 0; }   /* silent: asleep */
    return COST[rq.cur];
}

H1_RAM_DSP void rvb_job(void)
{
    const int t = rq.cur;
    f32 g = rq.g, to, dg, *l = rout[0], *r = rout[1];
    int32_t pk = 0;
    int n;
    rq.has = 0u;
    if (rq.clearing) {                           /* a sixth of the memory a block */
        uint32_t i = rq.pos, e = i + 1024u;
        uint32_t *w = rmem.w;
        if (e > RMEM_W) e = RMEM_W;
        for (; i < e; i++) w[i] = 0u;
        rq.pos = (uint16_t)i;
        if (i >= RMEM_W) { rq.clearing = 0u; rq.cur = 0u; rvb_empty(); }
        return;
    }
    fx_filter(&rq.hp, &rq.hs, rvb_in, 0, CTRL);
    if (t <= 2) {
        old_space(rvb_in, l, r, rq.wet, rq.room, rq.lp);
        for (n = 0; n < CTRL; n++) pk |= elx_iabs((int32_t)(l[n] * 32768.0f)) | elx_iabs((int32_t)(r[n] * 32768.0f));
    } else {
        for (n = 0; n < CTRL; n++) {
            ri[n] = (int32_t)clampf(rvb_in[n] * 32768.0f, -262143.0f, 262143.0f);
            ro[n] = 0;
        }
        rv.size = rq.size;
        rv.damp = rq.damp;
        hl.side = 0;
        if (t == 3) rev_plate(ri, ro, CTRL);
        else if (t == 4) rev_hall(ri, ro, CTRL);
        else rev_spring(ri, ro, CTRL);
        for (n = 0; n < CTRL; n++) {
            const int32_t m = ro[n], s = hl.side ? rev_side[n] : 0;
            pk |= elx_iabs(m) | elx_iabs(s);
            l[n] = (f32)(m + s) * (1.0f / 32768.0f);
            r[n] = (f32)(m - s) * (1.0f / 32768.0f);
        }
    }
    if (!rvb_fed && pk < 4) rq.idle = (uint8_t)(rq.idle < 255u ? rq.idle + 1u : 255u);   /* (Elixir's sleep) */
    else rq.idle = 0u;
    to = rq.want == rq.cur ? minf(g + FADE, 1.0f) : maxf(g - FADE, 0.0f);
    rq.g = to;
    g *= rq.out;
    dg = (to * rq.out - g) * (1.0f / (f32)CTRL);
    for (n = 0; n < CTRL; n++) { l[n] *= g; r[n] *= g; g += dg; }
    if (to <= 0.0f && rq.want != rq.cur) { rq.clearing = 1u; rq.pos = 0u; }
    rq.has = 1u;
}

H1_RAM_DSP void rvb_mix(f32 *L, f32 *R)
{
    int n;
    if (!rq.has) return;
    for (n = 0; n < CTRL; n++) { L[n] += rout[0][n]; R[n] += rout[1][n]; }
}

int rvb_rings(void) { return rq.has; }

H1_RAM_DSP int rvb_open(void)
{
    int n;
    for (n = 0; n < CTRL; n++) rvb_in[n] = 0.0f;     /* (every block: rvb_job's low cut runs in place) */
    rvb_fed = 0u;
    return rq.cur != 0u;
}
