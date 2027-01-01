/* X0X's TR-808 and TR-909 (Charles Vestal, GPL-3.0; from 8W8 and 9W9), as published: third_party/x0x.
 * Settings, triggers and samples are X0X's own functions. A hit runs on one kit of each (K8, K9) that is otherwise
 * kept as drum808_init / drum909_init left it: the track's voice is swapped in, set, triggered and swapped out. */
#include "drums.h"
#define BOBOS_NO_CRASH                           /* (sub 7, the crash, is not in the banks: it would play the hi-hat) */
#define BOBOS_TRIM_808 1                         /* omit unused X0X mixer pan & shp[16] (+724 B SRAM) */
#define BOBOS_TRIM_909 1                         /* CTRL=32 nz_buf + omit unused pan/send (+2,144 B SRAM) */
#define BOBOS_NO_FX_HPF 1                        /* omit unused x0x_pot_exp row 18 (+512 B Flash) */
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wshadow"
#endif
#define FM_HOT inline __attribute__((always_inline))
#define clampf x8_clampf
#include "../third_party/x0x/drum808.c"
#undef clampf
#undef LIN
#undef EXP
#undef LEVEL
#undef PP
#define D9_HOT __attribute__((noinline)) H1_RAM_DSP            /* out of the flash cache's way */
#define D9_NOINLINE static __attribute__((noinline, unused)) H1_RAM_DSP
#define D9_FAR(f) H1_FAR(f)
#include "../third_party/x0x/drum909.c"

const char *const dr_dist_name[7] = {"DIODE", "CLIP", "SAT", "BFZ", "PDIST", "FOLD", "CRUSH"};
static drum808_t K8 H1_POOL;
static drum909_t K9 H1_POOL;
static const float *nz_now;                      /* this block's noise, 256 samples of history before it */

void dr_x_noise(int n)                           /* (d9_render's own first lines) */
{
    drum909_t *d = &K9;
    if (d->nz_pos + n > DR_NZ_BUF) {
        for (int i = 0; i < DR_NZ_HIST; ++i)
            d->nz_buf[i] = d->nz_buf[d->nz_pos - DR_NZ_HIST + i];
        d->nz_pos = DR_NZ_HIST;
    }
    nz_now = d->nz_buf + d->nz_pos;
    for (int i = 0; i < n; ++i)
        d->nz_buf[d->nz_pos + i] = d9_noise(&d->noise);
    d->nz_pos += n;
}
void dr_x0x_init(void) { drum808_init(&K8); drum909_init(&K9); nz_now = K9.nz_buf + DR_NZ_HIST; }

/* shp_resolve's sums for any drum: pot 0..127, as X0X's DRIVE */
static int drive_pot(f32 drive) { return (int)(drive * 127.0f + 0.5f); }
static void shp_make(d8_shp_t *p, int type, int pot)
{
    static const float k_mk_exp[7] = {0.0f, 0.6f, 0.42f, 0.65f, 0.45f, 0.5f, 0.0f};
    p->drive = pot_value(D8S_BD, D8P_DRIVE, pot);
    p->k = 1.0f + p->drive;
    p->mk = type >= 1 && type <= 5 ? 1.0f / d8_pow(p->k, k_mk_exp[type]) : 1.0f;
    p->dn = p->drive >= 1.0e-3f ? 0.5f / fm_tanhf(0.5f * p->drive) : 1.0f;
    p->bm = x8_clampf((p->k - 0.85f) / 1.15f, 0.0f, 1.0f);
    p->steps = 1.5f + 9.0f / p->k;
    p->hold = p->k < 1.0f ? 1.0f : 1.0f + (p->k - 1.0f) * 1.7f;
}

/* ---- 808 ------------------------------------------------------------------------------ */
typedef struct {
    d8_lane_t ln;
    d8_bank_t bank;
    d8_shp_t shp;
    float level;                                 /* LEVEL's value, 8W8's */
    uint8_t s, l, dt, dd;
    union { d8_bd_t bd; d8_sd_t sd; d8_tom_t tom; d8_rim_t rs; d8_clave_t cl; d8_ma_t ma; d8_cp_t cp; d8_cb_t cb;
            d8_hat_t hat; d8_cy_t cy; } u;
} st8_t;
_Static_assert(sizeof(st8_t) <= DR_STATE_BYTES, "808 state");
typedef struct { uint8_t track, sw, s, l; } map8_t;
static const map8_t M8[] = {                     /* DrumAlgo.sub */
    {D8_BD, 0, D8S_BD, L_BD}, {D8_SD, 0, D8S_SD, L_SD}, {D8_CP, 0, D8S_CP, L_CP}, {D8_RS, 0, D8S_RS, L_RS},
    {D8_CH, 0, D8S_CH, L_CH}, {D8_OH, 0, D8S_OH, L_OH}, {D8_CY, 0, D8S_CY, L_CY}, {D8_LT, 0, D8S_LT, L_T0},
    {D8_LT, 1, D8S_LC, L_T0}, {D8_CB, 0, D8S_CB, L_CB}, {D8_RS, 1, D8S_CL, L_CL}, {D8_CP, 1, D8S_MA, L_MA},
};
static void *lane8(int l, uint32_t *n)
{
    switch (l) {
    case L_BD: *n = sizeof K8.bd; return &K8.bd;
    case L_SD: *n = sizeof K8.sd; return &K8.sd;
    case L_T0: case L_T1: case L_T2: *n = sizeof K8.tom[0]; return &K8.tom[l - L_T0];
    case L_RS: *n = sizeof K8.rs; return &K8.rs;
    case L_CL: *n = sizeof K8.cl; return &K8.cl;
    case L_MA: *n = sizeof K8.ma; return &K8.ma;
    case L_CP: *n = sizeof K8.cp; return &K8.cp;
    case L_CB: *n = sizeof K8.cb; return &K8.cb;
    case L_CH: *n = sizeof K8.ch; return &K8.ch;
    case L_OH: *n = sizeof K8.oh; return &K8.oh;
    default: *n = sizeof K8.cy; return &K8.cy;
    }
}
#define SLOT_SIZE 200                            /* a knob id past the pots: which of the kit's three toms */
static f32 hit8(void *vst, const DrumHit *h)
{
    st8_t *st = (st8_t *)vst;
    map8_t m = M8[h->a->sub];
    uint32_t n;
    void *lv;
    int k, metal, sz = 0;
    for (k = 0; k < 4; k++)
        if (h->a->k[k].id == SLOT_SIZE) sz = h->p[k] < 0.67f ? 0 : h->p[k] < 1.34f ? 1 : 2;
    m.track = (uint8_t)(m.track + sz); m.s = (uint8_t)(m.s + sz); m.l = (uint8_t)(m.l + sz);
    metal = m.s >= D8S_CB;
    lv = lane8(m.l, &n);
    if (h->fresh || st->l != m.l) {              /* this voice as drum808_init leaves it */
        __builtin_memcpy(&st->u, lv, n);
        st->ln = K8.lane[m.l];
        st->bank = K8.bank;
        st->dd = 255;
    }
    st->s = m.s; st->l = m.l;
    dr_swap(&st->u, lv, n);
    dr_swap(&st->ln, &K8.lane[m.l], sizeof st->ln);
    if (metal) dr_swap(&st->bank, &K8.bank, sizeof st->bank);
    if (m.sw || m.track == D8_RS || m.track == D8_CP || (m.track >= D8_LT && m.track <= D8_HT)) K8.sw[m.track] = m.sw;
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id;
        if (id < D8P_NUM)
            set_pot(&K8, m.s, id, (sz && id == D8P_DECAY && (h->at_def >> k & 1)) ? k_spec[m.s][id].def : (int)(h->p[k] + 0.5f));
    }
    if (h->semi != 0.0f)                         /* the note: TUNE's own unit */
        K8.potv[m.s][D8P_TUNE] = metal ? K8.potv[m.s][D8P_TUNE] * d8_exp2_cr(h->semi / 12.0f)
                                       : K8.potv[m.s][D8P_TUNE] + h->semi;
    if (m.l == L_RS && K8.potv[m.s][D8P_TUNE] > 16.0f)
        K8.potv[m.s][D8P_TUNE] = 16.0f;          /* its bridged-T filters blow up from +21 (his TUNE ends well below) */
    drum808_trigger(&K8, m.track, h->vel);
    dr_swap(&st->u, lv, n);
    dr_swap(&st->ln, &K8.lane[m.l], sizeof st->ln);
    if (metal) dr_swap(&st->bank, &K8.bank, sizeof st->bank);
    st->level = K8.potv[m.s][D8P_LEVEL];
    return 1.0f;
}
static int ren8(void *vst, const DrumHit *h, f32 *out, int n)
{
    st8_t *st = (st8_t *)vst;
    float bus[CHUNK], pair[CHUNK], pk = st->ln.pk;
    float trim = k_trim[st->s], g = st->level * st->ln.hit * K8.vol;     /* (lane_mix's, in its order) */
    int pot = (h->flags & DRF_OWNDRV) ? drive_pot(h->drive) : 0;
    int32_t qn = st->ln.qn;
    int i = 0, m = 0;
    if (pot != st->dd || h->type != st->dt) {    /* DRIVE or TYPE moved */
        st->dd = (uint8_t)pot; st->dt = h->type;
        shp_make(&st->shp, h->type, pot);
    }
    if ((st->l == L_OH || st->l == L_CH) && st->u.hat.active) {
        float tr = pot_value(st->s, D8P_TUNE, iclamp((int)(h->p[0] + 0.5f), 0, 127));
        float ds = pot_value(st->s, D8P_DECAY, iclamp((int)(h->p[1] + 0.5f), 0, 127));
        if (h->semi != 0.0f) tr *= d8_exp2_cr(h->semi / 12.0f);
        bank_ratio(&st->bank, tr);
        if (ds < 0.02f) ds = 0.02f;
        if (st->u.hat.linear) {
            int32_t mh = (int32_t)(0.30f * ds * SR);
            float ms = 4.0f / (0.70f * ds * SR);
            if (st->u.hat.lin_hold > mh) st->u.hat.lin_hold = mh;
            if (st->u.hat.lin_step != ms) {
                if (st->u.hat.ramp) {
                    st->u.hat.lin_base = st->u.hat.lin_level;
                    st->u.hat.lin_n = 0;
                }
                st->u.hat.lin_step = ms;
            }
        }
    }
    if (st->s >= D8S_CB) bank_block(&st->bank, bus, pair, n);
#define RUN8(v, call) for (i = 0; i < n && (v).active; i++) out[i] = call; m = (v).active; break
    switch (st->l) {
    case L_BD: RUN8(st->u.bd, bd_tick(&st->u.bd));
    case L_SD: RUN8(st->u.sd, sd_tick(&st->u.sd));
    case L_T0: case L_T1: case L_T2: RUN8(st->u.tom, tom_tick(&st->u.tom));
    case L_RS: RUN8(st->u.rs, rs_tick(&st->u.rs));
    case L_CL: RUN8(st->u.cl, cl_tick(&st->u.cl));
    case L_MA: RUN8(st->u.ma, ma_tick(&st->u.ma));
    case L_CP: RUN8(st->u.cp, cp_tick(&st->u.cp));
    case L_CB: RUN8(st->u.cb, cb_tick(&st->u.cb, pair[i]));
    case L_CH: case L_OH: RUN8(st->u.hat, hat_tick(&st->u.hat, bus[i]));
    default: RUN8(st->u.cy, cy_tick(&st->u.cy, bus[i]));
    }
    for (int j = 0; j < i; j++) {                /* (lane_tail) */
        float a = out[j] < 0.0f ? -out[j] : out[j];
        if (a > pk) pk = a;
        if (a > pk * D8_TAIL_K) qn = 0; else qn++;
    }
    if (st->shp.drive < 1.0e-3f) {               /* (lane_mix) */
        float k = trim * g * st->ln.cg;
        for (int j = 0; j < i; j++) out[j] = out[j] * k;
    } else
        for (int j = 0; j < i; j++) {
            float x = out[j] * trim;
            x = shape(x, &st->shp, h->type, st->ln.crush);
            out[j] = x * g * st->ln.cg;
        }
    for (; i < n; i++) out[i] = 0.0f;
    st->ln.pk = pk; st->ln.qn = qn;
    return m && !(qn > D8_TAIL_N && pk > D8_TAIL_FLOOR);
}
const DrumSrc dr_x808 = {hit8, ren8, sizeof(st8_t)};

/* Post-gain zero-fizz, click-free drum saturation stage (100% pure-float H1_RAM_DSP, 0 Flash reads on Core 2):
 * Interpolates continuous float drive per sample across each block and uses a C1 smoothstep zero-origin wet blend
 * across all 7 types (0..6, including CRUSH) so sweeping DRIVE 0<->100 has zero block-edge staircase or 0<->1 step. */
static void shp_make_f(d8_shp_t *p, int type, f32 drv)
{
    static const float k_mk_exp[7] = {0.0f, 0.6f, 0.42f, 0.65f, 0.45f, 0.5f, 0.0f};
    p->drive = 10.0f * clampf(drv, 0.0f, 1.0f);
    p->k = 1.0f + p->drive;
    p->mk = type >= 1 && type <= 5 ? 1.0f / d8_pow(p->k, k_mk_exp[type]) : 1.0f;
    p->dn = p->drive >= 1.0e-3f ? 0.5f / fm_tanhf(0.5f * p->drive) : 1.0f;
    p->bm = x8_clampf((p->k - 0.85f) / 1.15f, 0.0f, 1.0f);
    p->steps = 1.5f + 9.0f / p->k;
    p->hold = p->k < 1.0f ? 1.0f : 1.0f + (p->k - 1.0f) * 1.7f;
}
SMALL void dr_shape_prep(DrumTrk *d, int type, f32 drive)
{
    d8_shp_t *p = (d8_shp_t *)(void *)d->shp;
    f32 dr = clampf(drive, 0.0f, 1.0f);
    int pot = drive_pot(dr);
    uint8_t tag = (uint8_t)(type + 1);
    _Static_assert(sizeof(d8_shp_t) == sizeof d->shp, "d8_shp_t");
    if (dr <= 1.0e-5f) {
        d->shp_d = 0u; d->shp_t = 0u;
        d->crush[0] = d->crush[1] = 0.0f;
        p->drive = 0.0f; p->k = 1.0f; p->mk = 1.0f;
        return;
    }
    if (pot != d->shp_d || tag != d->shp_t || absf(dr * 10.0f - p->drive) > 1.0e-4f) {
        if (tag != d->shp_t) {
            d->crush[0] = d->crush[1] = 0.0f;
            d->mk_prev = 0.0f;                   /* signal fresh mk init on type change */
        }
        d->shp_d = (uint8_t)(pot ? pot : 1);
        d->shp_t = tag;
        shp_make_f(p, type, dr);
        if (d->mk_prev <= 0.0f) d->mk_prev = p->mk;
    }
}
__attribute__((noinline)) SMALL H1_RAM_DSP void dr_shape_apply(DrumTrk *d, int type, f32 *buf, int n)
{
    const d8_shp_t *p = (const d8_shp_t *)(const void *)d->shp;
    const int soft = (d->h.flags & DRF_SOFTDRV) != 0u;
    const int hat_drv = (d->h.src == DRS_SLP || d->h.src == DRS_X808) && (d->h.sub == 4u || d->h.sub == 5u);
    const f32 inv_n = n > 0 ? (1.0f / (f32)n) : 0.0f;
    f32 dr = clampf(d->drv_prev, 0.0f, 1.0f);
    const f32 dr1 = clampf(d->h.drive, 0.0f, 1.0f);
    const f32 ddr = (dr1 - dr) * inv_n;
    const f32 mk1 = dr1 > 1.0e-5f ? (p->mk > 0.0f ? p->mk : 1.0f) : 1.0f;
    f32 mk = d->mk_prev > 0.0f ? d->mk_prev : mk1;
    const f32 dmk = (mk1 - mk) * inv_n;
    f32 lp = d->crush[0];
    int i;
    if (dr <= 1.0e-5f && dr1 <= 1.0e-5f && (!soft || absf(lp) <= 1.0e-6f)) {
        d->drv_prev = 0.0f; d->mk_prev = 1.0f;
        return;
    }
    for (i = 0; i < n; i++) {
        dr += ddr;
        mk += dmk;
        f32 x = buf[i], a = absf(x), y, v, u;
        f32 dr_c = dr > 0.0f ? dr : 0.0f;
        f32 pdrv = 10.0f * dr_c;
        f32 pk = 1.0f + pdrv;
        /* C1 smoothstep zero-origin wet envelope over DRIVE 0..8: exact identity y==x at drv=0 for all 7 types */
        f32 wu = minf(dr_c * 12.5f, 1.0f);
        f32 w = wu * wu * (3.0f - 2.0f * wu);
        /* Smooth quadratic level gate: zero noise-floor fizz on tails, full body/attack drive on hats & drums */
        f32 gu = minf(a * (soft ? 2.4f : (hat_drv ? 8.5f : 4.2f)), 1.0f);
        f32 lvl = gu * gu * w;
        int k;
        switch (type) {
        case 0: {                                /* DIODE: warm level-gated asymmetric saturation, zero tail fizz */
            f32 gd = 1.0f + pdrv * 0.48f * lvl;
            y = tanh_fast(x * gd + 0.05f * dr_c * x * x) * (1.0f + 0.16f * dr_c * lvl);
            y = x + (y - x) * w;
            break;
        }
        case 1:
            v = x * pk;
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            y = x + (v * mk - x) * lvl;
            break;
        case 2: {
            f32 spk = hat_drv ? (1.0f + pdrv * (1.35f + 1.25f * dr_c)) : pk;
            f32 smk = hat_drv ? (mk * (1.0f + 1.05f * dr_c)) : mk;
            u = x * spk + (hat_drv ? 0.10f : 0.08f) * spk * x * x;
            v = ((hat_drv ? 0.28f : 0.35f) * x + (hat_drv ? 0.96f : 0.8775f) * (u / (1.0f + absf(u)))) * smk;
            y = x + (v - x) * lvl;
            break;
        }
        case 3: {
            f32 bm = clampf((pk - 0.85f) * (1.0f / 1.15f), 0.0f, 1.0f);
            u = x * (pk * 2.5f) + 0.22f;
            v = (u / (1.0f + absf(u)) - 0.22f / 1.22f) * 1.05f;
            v = ((1.0f - bm) * x + bm * v) * mk;
            y = x + (v - x) * lvl;
            break;
        }
        case 4:
            u = x * pk + 0.12f;
            if (u > 1.0f) u = 1.0f;
            if (u < -1.0f) u = -1.0f;
            v = ((u - u * u * u * (1.0f / 3.0f)) - (0.12f - (0.12f * 0.12f * 0.12f) * (1.0f / 3.0f))) * (1.5f / 1.479f) * mk;
            y = x + (v - x) * lvl;
            break;
        case 5:
            v = x * pk;
            for (k = 0; k < 3; k++) {
                if (v > 1.0f) v = 2.0f - v;
                if (v < -1.0f) v = -2.0f - v;
            }
            y = x + (v * mk - x) * lvl;
            break;
        default: {
            f32 steps = 1.5f + 9.0f / pk;
            f32 hold = 1.0f + pdrv * 1.7f;
            int iv = (int)(x * steps + (x >= 0.0f ? 0.5f : -0.5f));
            v = a < 1.0e-4f ? 0.0f : (f32)iv / steps;
            d->crush[1] += 1.0f;
            if (d->crush[1] >= hold) {
                d->crush[1] -= hold;
                if (d->crush[1] >= hold) d->crush[1] = 0.0f;
                d->crush[0] = v;
            }
            /* Smoothly crossfade from dry x into crushed signal over DRIVE 0..8 so 0<->1 never clicks */
            buf[i] = x + (d->crush[0] - x) * w;
            continue;
        }
        }
        if (soft) {
            /* Filter ONLY the added saturation harmonics so dry attack stays crisp and tails never fizz */
            f32 lpk = 0.52f - 0.22f * dr_c;
            f32 wet = y - x;
            lp += (wet - lp) * lpk;
            if (absf(lp) < 1.0e-9f) lp = 0.0f;
            y = x + lp;
        }
        buf[i] = y;
    }
    if (soft && type != 6) d->crush[0] = lp;
    d->drv_prev = dr1;
    d->mk_prev = mk1;
}
SMALL void dr_shape_block(DrumTrk *d, int type, f32 drive, f32 *buf, int n)
{
    d->h.drive = clampf(drive, 0.0f, 1.0f);
    d->h.type = (uint8_t)(type >= 0 && type < 7 ? type : 0);
    dr_shape_prep(d, type, drive);
    d->drv_prev = d->h.drive;
    d->mk_prev = d->shp[2] > 0.0f ? d->shp[2] : 1.0f;
    H1_FAR(dr_shape_apply)(d, type, buf, n);
}

/* ---- 909 ------------------------------------------------------------------------------ */
typedef struct {
    uint8_t v, dt, dd;
    float d0;                                    /* the voice's drive as 9W9 has it */
    union {
        struct { d9_bt_t bt; d9_tom_t tom; } t;  /* (bt: the kick, the snare, a tom's panel) */
        d9_rim_t rim;
        d9_clap_t clap;
        d9_smp_t smp;
    } u;
} st9_t;
_Static_assert(sizeof(st9_t) <= DR_STATE_BYTES, "909 state");
static const uint8_t M9[] = {DR_BD, DR_SD, DR_CP, DR_RS, DR_CH, DR_OH, DR_RD, DR_CR, DR_LT};

static void swap9(st9_t *st)
{
    int v = st->v;
    if (v <= DR_HT) {
        dr_swap(&st->u.t.bt, &K9.bt[v], sizeof K9.bt[0]);
        if (v >= DR_LT) dr_swap(&st->u.t.tom, &K9.tom[v - DR_LT], sizeof K9.tom[0]);
    } else if (v == DR_RS) dr_swap(&st->u.rim, &K9.rim, sizeof K9.rim);
    else if (v == DR_CP) dr_swap(&st->u.clap, &K9.clap, sizeof K9.clap);
    else dr_swap(&st->u.smp, &K9.smp[v - DR_CH], sizeof K9.smp[0]);
}
/* the panel as 9W9 has it exactly (its engineering defaults, which the pots only come near) from the kit's own */
static void panel9(int v, const st9_t *o)
{
    if (v <= DR_HT) {
        d9_bt_t *b = &K9.bt[v];
        const d9_bt_t *p = &o->u.t.bt;
        b->tune = p->tune; b->sweep_depth = p->sweep_depth; b->decay = p->decay; b->attack = p->attack; b->level = p->level;
        b->snappy = p->snappy; b->noise_decay = p->noise_decay; b->pitch_mod = p->pitch_mod; b->drive = p->drive;
        b->dist_type = p->dist_type; b->shape = p->shape;
    } else if (v == DR_RS) {
        K9.rim.tune = o->u.rim.tune; K9.rim.level = o->u.rim.level; K9.rim.drive = o->u.rim.drive;
        K9.rim.dist_type = o->u.rim.dist_type; K9.rim.shape = o->u.rim.shape;
    } else if (v == DR_CP) {
        K9.clap.tune = o->u.clap.tune; K9.clap.tail_decay = o->u.clap.tail_decay; K9.clap.level = o->u.clap.level;
        K9.clap.drive = o->u.clap.drive; K9.clap.dist_type = o->u.clap.dist_type; K9.clap.shape = o->u.clap.shape;
    } else {
        d9_smp_t *s = &K9.smp[v - DR_CH];
        s->pitch = o->u.smp.pitch; s->decay = o->u.smp.decay; s->volume = o->u.smp.volume; s->drive = o->u.smp.drive;
        s->dist_type = o->u.smp.dist_type; s->shape = o->u.smp.shape;
    }
}
static d9_shape_t *shape9(st9_t *st)
{
    return st->v <= DR_HT ? &st->u.t.bt.shape : st->v == DR_RS ? &st->u.rim.shape : st->v == DR_CP ? &st->u.clap.shape : &st->u.smp.shape;
}
static float *drv9(st9_t *st)
{
    return st->v <= DR_HT ? &st->u.t.bt.drive : st->v == DR_RS ? &st->u.rim.drive : st->v == DR_CP ? &st->u.clap.drive : &st->u.smp.drive;
}
static int32_t *typ9(st9_t *st)
{
    return st->v <= DR_HT ? &st->u.t.bt.dist_type : st->v == DR_RS ? &st->u.rim.dist_type : st->v == DR_CP ? &st->u.clap.dist_type : &st->u.smp.dist_type;
}
static int pot9(int v, int field)                /* the voice's pot for a field, -1 none */
{
    int i;
    for (i = 0; i < d9_nspec[v]; i++) if (d9_specs[v][i].field == field) return i;
    return -1;
}
static float drive9(f32 drive) { return x0x_pot_exp[X0X_EXP_DRIVE][(int)(drive * 127.0f + 0.5f)]; }
static f32 hit9(void *vst, const DrumHit *h)
{
    st9_t *st = (st9_t *)vst;
    int k, v = M9[h->a->sub], sz = 0;
    float r = d8_exp2_cr(h->semi / 12.0f);
    for (k = 0; k < 4; k++)
        if (h->a->k[k].id == SLOT_SIZE) sz = h->p[k] < 0.67f ? 0 : h->p[k] < 1.34f ? 1 : 2;
    v += sz;
    if (h->fresh || st->v != v) {                /* as drum909_init leaves it: a copy of the kit's */
        st->v = (uint8_t)v;
        if (v <= DR_HT) { st->u.t.bt = K9.bt[v]; if (v >= DR_LT) st->u.t.tom = K9.tom[v - DR_LT]; }
        else if (v == DR_RS) st->u.rim = K9.rim;
        else if (v == DR_CP) st->u.clap = K9.clap;
        else st->u.smp = K9.smp[v - DR_CH];
    }
    swap9(st);                                   /* the track's in the kit, the kit's in st */
    panel9(v, st);
    for (k = 0; k < 4; k++) {
        int id = h->a->k[k].id;
        if (id == SLOT_SIZE || id == 255 || (h->at_def >> k & 1)) continue;
        if ((id = pot9(v, id)) >= 0) d9_apply(&K9, v, d9_specs[v][id].field, d9_pot_value(&d9_specs[v][id], (int)(h->p[k] + 0.5f)));
    }
    if (v <= DR_HT) K9.bt[v].tune *= r;
    else if (v == DR_RS) { K9.rim.tune *= r; d9_rim_retune(&K9.rim); }
    else if (v == DR_CP) { K9.clap.tune *= r; d9_clap_retune(&K9.clap); }
    else { K9.smp[v - DR_CH].pitch *= r; d9_smp_rate(&K9.smp[v - DR_CH]); }
    drum909_trigger(&K9, v, h->vel);
    swap9(st);
    if (h->flags & DRF_OWNDRV) {
        st->dd = h->a->drv; st->dt = h->a->type; /* (the shape as 9W9 has it) */
        st->d0 = *drv9(st);
    } else {
        st->dd = 0u; st->dt = 0u; st->d0 = 0.0f;
        *drv9(st) = 0.0f; *typ9(st) = 0;
        d9_shape_prep(shape9(st), 0.0f, 0);
    }
    if (v == DR_CH) K9.smp[DR_OH - DR_CH].mute = 0;   /* (the trigger's choke of the kit's own other hat: the host's) */
    if (v == DR_OH) K9.smp[0].mute = 0;
    return 1.0f;
}
static SMALL void ren9_drive(st9_t *st, const DrumHit *h, uint8_t dq)
{
    st->dd = dq; st->dt = h->type;
    *drv9(st) = dq == h->a->drv ? st->d0 : drive9(h->drive);
    *typ9(st) = h->type;
    d9_shape_prep(shape9(st), *drv9(st), h->type);
}
static H1_RAM_DSP int ren9(void *vst, const DrumHit *h, f32 *out, int n)
{
    st9_t *st = (st9_t *)vst;
    d9_bus_t bus;
    int i;
    uint8_t dq = (h->flags & DRF_OWNDRV) ? (uint8_t)(h->drive * 100.0f + 0.5f) : 0u;
    if ((h->flags & DRF_OWNDRV) && (dq != st->dd || h->type != st->dt))
        H1_FAR(ren9_drive)(st, h, dq);
    for (i = 0; i < n; i++) out[i] = 0.0f;
    bus.dry = out;
    bus.rev = 0;
    bus.dly = 0;
    bus.srev = 0.0f;
    bus.sdly = 0.0f;
    bus.dry_r = 0;
    bus.pl = 0.0f;
    bus.pr = 0.0f;
    bus.dpl = 0.0f;
    bus.dpr = 0.0f;
    switch (st->v) {
    case DR_BD: d9_render_bd(&st->u.t.bt, nz_now, &bus, n); return st->u.t.bt.mute > 0;
    case DR_SD: d9_render_sd(&st->u.t.bt, nz_now, &bus, n); return st->u.t.bt.mute > 0;
    case DR_LT: case DR_MT: case DR_HT: d9_render_tom(&st->u.t.tom, &st->u.t.bt, nz_now, &bus, n); return st->u.t.tom.mute > 0;
    case DR_RS: d9_render_rim(&st->u.rim, nz_now, &bus, n); return st->u.rim.mute > 0;
    case DR_CP: d9_render_clap(&st->u.clap, nz_now, &bus, n); return st->u.clap.mute > 0;
    default: d9_render_smp(&st->u.smp, &bus, n); return st->u.smp.mute > 0 && st->u.smp.playing;
    }
}
const DrumSrc dr_x909 = {hit9, ren9, sizeof(st9_t)};
