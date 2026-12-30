/* VERB: three reverbs, one at a time (Nick chose them by ear on the FM-1, 2026-12-25).
 *   HALL and SPRING: Elixir's (third_party/elixir); ELEK (third_party/minitone): Mini-Tone's, after Elektron's send
 *   reverbs. The same low cut before each: Drumtonic's filter (third_party/drumtonic)
 * The tracks send to it as they are mixed; a block later it is one more job on either core, as a JUNO's bus is
 * (synth.c), and its return joins the mix past PUMP. OFF costs nothing and changes nothing. Saved with the song.
 * And the master's FILTER, which is the same filter code. */
#include "reverb.h"
#include "dsp.h"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wdeclaration-after-statement"
#endif
#define ELX_SMALL SMALL
#define EK_SMALL SMALL
#define ELX_RAM H1_RAM_DSP
#define ELX_POOL
#ifdef H1_DEVICE
#define ELX_HOT __attribute__((section(".data.hot"), aligned(4)))    /* (flash is slower, and one cache serves both cores) */
#else
#define ELX_HOT
#endif
static uint32_t sp_wob;                          /* SPRING's wobble a block (RATE), and how far it goes: 192 is 0.75 of a sample, its own */
static int32_t sp_dep;
#define SP_WOB sp_wob
#define SP_DEP sp_dep
#include "../third_party/elixir/reverb.h"
#define EK_RAM H1_RAM_DSP
#include "../third_party/minitone/elek.h"
#define FX_FILTER_RAM H1_RAM_DSP
#include "../third_party/drumtonic/fx_filter.h"

#define RMEM_W (sizeof(elx_mem_t) / 4u)
static union { elx_mem_t elx; ek_mem_t ek; uint32_t w[RMEM_W]; } rmem H1_POOL;   /* one of them at a time */
_Static_assert(sizeof(ek_mem_t) <= sizeof(elx_mem_t), "ELEK fits where Elixir's are");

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
/* where each starts: DECAY, DAMP, and LOW CUT (SPRING: RATE; its low cut stays at 160 Hz). HALL long and dark with the
 * body of the sound in it, SPRING short and bright, ELEK clear and cold */
static const uint8_t KNOB0[RVB_NTYPE][RVB_NKNOB] = {{0, 0, 0}, {70, 50, 2}, {42, 25, RVB_RATE0}, {48, 15, 3}};
uint8_t rvb_knob[RVB_NTYPE][RVB_NKNOB];
const char *const rvb_cut_name[10] = {"OFF", "60", "90", "120", "160", "200", "250", "300", "400", "500"};
f32 rvb_in[CTRL];
uint8_t rvb_fed;

#define FADE (1.0f / 8.0f)                       /* a new TYPE: 6 ms out, the memory emptied, 6 ms in */
static struct {
    uint8_t want, cur, clearing, idle, has;      /* has: rout holds a return */
    uint8_t size, damp;                          /* Elixir's SIZE and DAMP */
    uint32_t knob_key;                           /* cached (cur, k0, k1, k2): skip rvb_knobs() on steady blocks */
    f32 lo;                                      /* the side's lows, taken out */
    uint16_t pos;                                /* the emptying */
    f32 g, out;                                  /* the fade; the number's own loudness */
    fx_filter_t hp;
    fx_filter_set_t hs;
} rq;
static f32 rout[2][CTRL];
static int32_t ri[CTRL], ro[CTRL];

/* DECAY 50 is 2 s on each (60 dB, DAMP 40, measured at the level the tracks send); below and above it goes to that number's
 * own shortest and longest: SIZE (ELEK's DEC) at 0, 50 and 100 */
static const uint8_t SIZES[RVB_NTYPE][3] = {{0, 0, 0}, {0, 74, 127}, {0, 102, 127}, {82, 108, 126}};
#define EK_GAIN40 64                             /* ELEK's GAIN at DAMP 40: its highs die as fast as the others' */
/* The tracks send 12 dB less than Elixir's voices do, and these were made for that level (rounding noise, SPRING's drive):
 * so up by 4 going in, and down again in LOUD */
static const f32 FEED[RVB_NTYPE] = {0.0f, 4.0f, 4.0f, 2.0f};     /* (ELEK's lines fill twice as far) */
/* and as loud as each other: 5 dB under what was sent (K-weighted: the demos' claps, 303 and JUNO, and all but the kick) */
static const f32 LOUD[RVB_NTYPE] = {0.0f, 0.670f / 4.0f, 0.890f / 4.0f, 0.566f / 2.0f};
/* the low cuts in Hz, log2 */
static const f32 CUT[10] = {FX_F_BOT, 5.906891f, 6.491853f, 6.906891f, 7.321928f, 7.643856f, 7.965784f, 8.228819f,
                            8.643856f, 8.965784f};

static H1_RAM_DSP void rvb_empty(void)           /* every state of every number; the memory is emptied apart */
{
    rev_clear();
    ek_clear();
    rq.lo = 0.0f;
}

static SMALL void rvb_reset(void)
{
    uint32_t i;
    rvb_type = 0u;
    for (i = 0; i < RVB_NTYPE * RVB_NKNOB; i++) rvb_knob[i / RVB_NKNOB][i % RVB_NKNOB] = KNOB0[i / RVB_NKNOB][i % RVB_NKNOB];
}
SMALL void rvb_defaults(void)
{
    rvb_reset();
    mflt_knob[0] = 50u; mflt_knob[1] = 0u;
}
/* with a song: which one, and the knobs of all three */
SMALL void rvb_put(uint8_t *d)
{
    uint32_t i;
    d[0] = rvb_type;
    for (i = 1; i < RVB_SAVE_N; i++) d[i] = rvb_knob[1u + (i - 1u) / RVB_NKNOB][(i - 1u) % RVB_NKNOB];
}
SMALL void rvb_get(const uint8_t *d)             /* 0: a song from before it was saved */
{
    uint32_t i;
    rvb_reset();
    if (!d) return;
    for (i = 1; i < RVB_SAVE_N; i++) {
        const uint32_t t = 1u + (i - 1u) / RVB_NKNOB, k = (i - 1u) % RVB_NKNOB;
        if (d[i] <= (k == RVB_LOWCUT && t != RVB_SPRING ? 9u : 100u)) rvb_knob[t][k] = d[i];
    }
    if (d[0] < RVB_NTYPE) rvb_type = d[0];
}
SMALL void rvb_init(void)
{
    uint32_t i;
    rvb_defaults();
    mflt.fm = 0;
    for (i = 0; i < RMEM_W; i++) rmem.w[i] = 0u;
    elx_mem = &rmem.elx;
    ek_mem = &rmem.ek;
    rvx_p[RV_HPF] = 0;                           /* (30 Hz: the low cut is before it, as with the others) */
    H1_FAR(rvb_empty)();
    rq.want = rq.cur = rq.clearing = rq.idle = rq.has = 0u;
    rq.knob_key = 0xFFFFFFFFu;
    rq.g = rq.lo = 0.0f;
    rq.hp.fm = 0;
    rvb_fed = 0u;
    for (i = 0; i < CTRL; i++) rvb_in[i] = 0.0f;
}

#define SP_WOB0 (0.35f * (f32)CTRL / 44100.0f * 4294967296.0f)
/* the page's knobs, for the one that sounds now */
static APART void rvb_knobs(int t)
{
    const uint8_t *k = rvb_knob[t], *z = SIZES[t];
    const int d = imin(k[RVB_DECAY], 100), m = imin(k[RVB_DAMP], 100);
    rq.size = (uint8_t)(d <= 50 ? z[0] + ((z[1] - z[0]) * d + 25) / 50 : z[1] + ((z[2] - z[1]) * (d - 50) + 25) / 50);
    rq.damp = (uint8_t)(t == RVB_ELEK ? (m <= 40 ? 127 - (127 - EK_GAIN40) * m / 40 : EK_GAIN40 * (100 - m) / 60) : m * 127 / 100);
    {
        const int cut = t == RVB_SPRING ? 4 : imin(k[RVB_LOWCUT], 9);
        rq.hs.f_mode = cut ? 2 : 0;
        rq.hs.f_oct = CUT[cut];
    }
    if (t == RVB_SPRING) {                       /* RATE: 0.05 Hz to 8 Hz, its own 0.35 at the start; the slower the wider, or nobody hears it move */
        const int v = imin(k[RVB_LOWCUT], 100), o = v - RVB_RATE0;
        sp_wob = o ? (uint32_t)(SP_WOB0 * exp2fx((f32)o * (o < 0 ? 2.807355f / (f32)RVB_RATE0 : 4.514573f / (f32)(100 - RVB_RATE0)))) : (uint32_t)SP_WOB0;
        sp_dep = 192 + (o < 0 ? -o * 1856 / RVB_RATE0 : o * 192 / (100 - RVB_RATE0));
    }
    rq.hs.f_k = 0.7654f;                         /* (its RESO at 0: flat) */
    rq.out = LOUD[t];
}

int rvb_ready(void)
{
    static const uint8_t COST[RVB_NTYPE] = {0, 6, 6, 9};
    rq.want = rvb_type < RVB_NTYPE ? rvb_type : 0u;
    if (!rq.cur && rq.want && !rq.clearing) {
        rvb_knobs(rq.want);
        rq.knob_key = (uint32_t)rq.want | ((uint32_t)rvb_knob[rq.want][0] << 8)
                    | ((uint32_t)rvb_knob[rq.want][1] << 16) | ((uint32_t)rvb_knob[rq.want][2] << 24);
        H1_FAR(rvb_empty)();
        rq.cur = rq.want;
        rq.g = 0.0f;
        rq.idle = 0u;
    }
    if (!rq.cur) { rq.has = 0u; return 0; }
    {
        uint32_t kk = (uint32_t)rq.cur | ((uint32_t)rvb_knob[rq.cur][0] << 8)
                    | ((uint32_t)rvb_knob[rq.cur][1] << 16) | ((uint32_t)rvb_knob[rq.cur][2] << 24);
        if (kk != rq.knob_key) {
            rq.knob_key = kk;
            rvb_knobs(rq.cur);
        }
    }
    if (rvb_fed) rq.idle = 0u;
    if (rq.idle >= 255u && rq.want == rq.cur && !rq.clearing) { rq.has = 0u; return 0; }   /* silent: asleep */
    return COST[rq.cur];
}

H1_RAM_DSP void rvb_job(void)
{
    const int t = rq.cur;
    const f32 up = FEED[t] * 32768.0f;
    const int32_t *sd = rev_side;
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
    for (n = 0; n < CTRL; n++) {
        ri[n] = (int32_t)clampf(rvb_in[n] * up, -262143.0f, 262143.0f);
        ro[n] = 0;
    }
    rv.size = rq.size;
    rv.damp = rq.damp;
    hl.side = 0;
    if (t == RVB_HALL) rev_hall(ri, ro, CTRL);
    else if (t == RVB_SPRING) rev_spring(ri, ro, CTRL);
    else {
        rvx_p[RV_DEC] = rq.size;
        rvx_p[RV_GAIN] = rq.damp;
        rev_elek(ri, ro, CTRL);
        sd = ek_side;
        hl.side = 1;
    }
    {                                            /* a bass note's few harmonics fall now left, now right: its lows stay in the middle */
        f32 lo = rq.lo;
        const f32 k = t == RVB_SPRING ? 0.0f : 0.108f;   /* 800 Hz, 6 dB an octave */
        if (k == 0.0f || !hl.side) lo = 0.0f;
        for (n = 0; n < CTRL; n++) {
            const int32_t m = ro[n], si = hl.side ? sd[n] : 0;
            f32 s = (f32)si;
            pk |= elx_iabs(m) | elx_iabs(si);
            lo += (s - lo) * k;
            s -= lo;
            l[n] = ((f32)m + s) * (1.0f / 32768.0f);
            r[n] = ((f32)m - s) * (1.0f / 32768.0f);
        }
        rq.lo = absf(lo) < 1.0e-3f ? 0.0f : lo;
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
