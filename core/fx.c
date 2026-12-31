/* bobOS V08 — Wave 1 Master Bus & Shared Effects (core/fx.c).
 *
 * Implements Opus's hardened Wave 1 clean-slate master bus:
 *  - (TONE, ECHO and SPACE are gone since 2026-12-24: better ones take their place, docs/rebuild/BRIEF_FX_AND_VISUALS_V08.md)
 *  - RUMBLE: dedicated 2 KB (1024 int16) mono path: 4-pole 150 Hz LPF -> /8 rate (5.5 kHz) ->
 *            2-stage diffuser + feedback loop -> /8 reconstruct -> 42..135 Hz band -> diode drive -> sidechain ducked
 *  - SIDECHAIN: FOLLOW (detector HPF) + PUMP (tempo-synced Kickstart-style curve: SOFT/PUNCH/TIGHT/SNAP)
 *  - GLUE:   feed-forward RMS bus compressor (2:1..4:1, auto-release, GR-linked makeup) + soft warmth + master DC blocker
 *
 * Pure C99 single-precision f32, zero libm, zero double promotion, zero Core-2 XIP reads. */
#include "internal.h"
#include "dsp.h"

/* ---- 3. Dedicated Mono Techno RUMBLE (2 KB = 1024 int16_t H1_POOL, /8 rate 5.5 kHz) ---- */
#define RMB_AP1  67u
#define RMB_AP2 113u
#define RMB_DLY 844u
#define RMB_TOTAL (RMB_AP1 + RMB_AP2 + RMB_DLY) /* 1024 exact = 2,048 B */
static int16_t rumble_buf[RMB_TOTAL] H1_POOL;
static uint16_t rmb_i[3];
static Svf rmb_lp_f, rmb_rec_f;
static Bq2 rmb_lp1, rmb_lp2, rmb_rec;
static DcBlock rmb_dc;
static f32 rmb_fb_lp, rmb_prev, rmb_cur, rmb_amt_s, rmb_tail_s = 0.45f, rmb_sc_s = 1.0f;
static f32 rmb_hp_s, rmb_hp_k, rmb_out_lp, rmb_out_lp_k, rmb_tail_c = -1.0f, rmb_k_env, rmb_k_ka, rmb_k_kr, rmb_lvl;
static uint8_t rmb_dec, rmb_dirty, rmb_asleep;
#ifdef H1_FUZZ
uint8_t fx_test_awake;                           /* (tests/v08_sound.c: RUMBLE never sleeps) */
int fx_test_asleep(void) { return rmb_asleep; }
#endif
static uint8_t rmb_cut;                          /* T1 was silenced: it fades out, and T1's last sound stays out of it */
static f32 rmb_fade = 1.0f;
static uint16_t rmb_zeros;                       /* ticks in a row that left only zeros in its buffer: RMB_DLY and it is empty */


/* ---- 5. Master GLUE (RMS Comp + SC HPF + Monotonic Warmth, parallel wet) + Master DC --- */
static f32 glue_rms, glue_gr = 1.0f, glue_amt_s, glue_in_env, glue_avg = 1.0f, glue_mk = 1.0f;
static f32 glue_ka, glue_kr_fast, glue_kr_slow;
static f32 glue_hp_l[2], glue_hp_r[2], glue_hp_k;
static uint8_t glue_hpf_c = 0xFFu;
static DcBlock master_dc_l, master_dc_r;

/* ---- 6. Sidechain State ---------------------------------------------------------------- */
static f32 SRf = H1_SR_HZ;
static f32 sc_gs = 1.0f, sc_gr = 1.0f, sc_pump_ph;
static f32 sc_g_blk[CTRL];
static uint8_t sc_g_valid;

/* ---- 7. Punch-In Performance FX (REPEAT keeps a sixteenth, mono at half the rate) ------ */
#define PUNCH_BUF_N 4096u
static int16_t punch_buf[PUNCH_BUF_N] H1_POOL;
static f32 punch_env[4], punch_lp_s[2][2], punch_hp_s[2][2], punch_sh[2], punch_rep_o;
static uint32_t punch_rep_len, punch_rep_pos, punch_rep_cap, punch_sh_cnt;
static uint8_t punch_rep_was, punch_rep_tog;

void fx_punch_init(void)
{
    int i;
    for (i = 0; i < 4; i++) punch_env[i] = 0.0f;
    punch_lp_s[0][0] = punch_lp_s[0][1] = punch_lp_s[1][0] = punch_lp_s[1][1] = 0.0f;
    punch_hp_s[0][0] = punch_hp_s[0][1] = punch_hp_s[1][0] = punch_hp_s[1][1] = 0.0f;
    punch_sh[0] = punch_sh[1] = 0.0f;
    punch_rep_o = 0.0f;
    punch_rep_len = punch_rep_pos = punch_rep_cap = punch_sh_cnt = 0u;
    punch_rep_was = 0u;
    punch_rep_tog = 0u;
}

int fx_punch_active(void)
{
    return punch_env[0] > 0.0f || punch_env[1] > 0.0f || punch_env[2] > 0.0f || punch_env[3] > 0.0f;
}

SMALL void fx_punch_block(f32 *l, f32 *r, uint8_t mask, f32 bpm)
{
    f32 k = onepole_k(0.008f, SRf);
    int n, i;
    Svf lpf, hpf;
    if ((mask & PUNCH_REPEAT) && !punch_rep_was) {
        f32 s16 = (60.0f / (bpm > 30.0f ? bpm : 120.0f)) * 0.25f * (SRf * 0.5f);
        uint32_t len = (uint32_t)clampf(s16, 128.0f, (f32)PUNCH_BUF_N);
        punch_rep_len = len;
        punch_rep_pos = 0u;
        punch_rep_cap = 0u;
        punch_rep_tog = 0u;
    }
    punch_rep_was = (uint8_t)((mask & PUNCH_REPEAT) != 0);
    svf_set(&lpf, 350.0f, 2.2f, 1.0f / SRf);
    svf_set(&hpf, 1400.0f, 1.8f, 1.0f / SRf);
    for (n = 0; n < CTRL; n++) {
        f32 xl = l[n], xr = r[n];
        for (i = 0; i < 4; i++) {
            f32 tgt = (mask >> i & 1u) ? 1.0f : 0.0f;
            punch_env[i] += (tgt - punch_env[i]) * k;
            if (tgt == 0.0f && punch_env[i] < 1.0e-4f)
                punch_env[i] = 0.0f;
        }
        /* 1. Beat repeat / stutter (mono half-rate, linearly interpolated) */
        if (punch_env[2] > 0.0f && punch_rep_len > 0u) {
            punch_rep_tog ^= 1u;
            if (punch_rep_cap < punch_rep_len) {
                if (punch_rep_tog) {
                    punch_buf[punch_rep_cap] = (int16_t)(softclip(0.5f * (xl + xr)) * 32767.0f);
                    punch_rep_cap++;
                }
            } else {
                f32 rm = (f32)punch_buf[punch_rep_pos] * (1.0f / 32768.0f);
                if (punch_rep_pos < 16u) {
                    f32 t = (f32)punch_rep_pos * (1.0f / 16.0f);
                    uint32_t prev = punch_rep_len - 16u + punch_rep_pos;
                    rm = lerpf((f32)punch_buf[prev] * (1.0f / 32768.0f), rm, t);
                }
                if (punch_rep_tog) {
                    f32 mm = (punch_rep_o + rm) * 0.5f;
                    xl = lerpf(xl, mm, punch_env[2]);
                    xr = lerpf(xr, mm, punch_env[2]);
                } else {
                    punch_rep_o = rm;
                    if (++punch_rep_pos >= punch_rep_len)
                        punch_rep_pos = 0u;
                    xl = lerpf(xl, rm, punch_env[2]);
                    xr = lerpf(xr, rm, punch_env[2]);
                }
            }
        } else if (punch_rep_cap > 0u) {
            punch_rep_cap = 0u;
        }
        /* 2. Resonant LP sweep */
        if (punch_env[0] > 0.0f) {
            f32 lp, bp;
            SVF_TICK(lpf, punch_lp_s[0], xl, lp, bp);
            xl = lerpf(xl, lp, punch_env[0]);
            SVF_TICK(lpf, punch_lp_s[1], xr, lp, bp);
            xr = lerpf(xr, lp, punch_env[0]);
            (void)bp;
        }
        /* 3. DJ HP sweep */
        if (punch_env[1] > 0.0f) {
            f32 lp, bp, hp;
            SVF_TICK(hpf, punch_hp_s[0], xl, lp, bp);
            hp = xl - lp - hpf.k * bp;
            xl = lerpf(xl, hp, punch_env[1]);
            SVF_TICK(hpf, punch_hp_s[1], xr, lp, bp);
            hp = xr - lp - hpf.k * bp;
            xr = lerpf(xr, hp, punch_env[1]);
        }
        /* 4. Bit-crush + sample-rate decimate */
        if (punch_env[3] > 0.0f) {
            if (++punch_sh_cnt >= 6u) {
                punch_sh_cnt = 0u;
                punch_sh[0] = (f32)ifloor(xl * 24.0f + 0.5f) * (1.0f / 24.0f);
                punch_sh[1] = (f32)ifloor(xr * 24.0f + 0.5f) * (1.0f / 24.0f);
            }
            xl = lerpf(xl, punch_sh[0], punch_env[3]);
            xr = lerpf(xr, punch_sh[1], punch_env[3]);
        }
        l[n] = xl;
        r[n] = xr;
    }
}

H1_INL f32 log2fx(f32 x)
{
    union { f32 f; uint32_t u; } v;
    f32 m, e;
    if (!(x > 1.0e-30f)) return -100.0f;
    v.f = x;
    e = (f32)((int32_t)(v.u >> 23) - 127);
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
    m = v.f - 1.0f;
    return e + m * (1.442695f - m * (0.7213475f - m * 0.2786525f));
}

/* ---- PUMP: triggered volume envelope for the synth bus --------------------------------- */
static f32 sc_mx, sc_kg_c;

SMALL void fx_sc_init(void)
{
    int i;
    sc_mx = sc_kg_c = 0.0f;
    sc_pump_ph = 1.0f;
    sc_gs = 1.0f;
    sc_gr = 1.0f;
    sc_g_valid = 0u;
    for (i = 0; i < CTRL; i++) sc_g_blk[i] = 1.0f;
}

f32 fx_sc_gr(void)      { return sc_gr; }
f32 fx_sc_mix(void)     { return sc_mx; }
f32 fx_sc_pump_ph(void) { return sc_pump_ph; }
f32 fx_glue_gr(void)    { return glue_gr; }
f32 fx_glue_in(void)    { return glue_in_env; }
f32 fx_rumble_lvl(void) { return rmb_lvl; }
void fx_rumble_cut(int cut) { rmb_cut = cut != 0; }   /* 1: T1 was just muted, or another track soloed; 0: T1 was struck */

/* Shared noinline RAM helper: eliminates duplicate exp2fx expansions across fx_sc_curve / fx_rumble_run / fx_glue_block */
static __attribute__((noinline)) H1_RAM_DSP f32 fx_onepole_k(f32 tau, f32 sr) { return onepole_k(tau, sr); }

/* Exact 4-curve Kickstart PUMP evaluator (noinline in RAM: avoids 3x exp2fx+log2fx bloat in fx_sc_curve!) */
static __attribute__((noinline)) H1_RAM_DSP f32 pump_env_eval(f32 ph, f32 span, int crv, int synced)
{
    /* A synced pump knows the next beat is coming and dives just ahead of it. A kick can't be foreseen. */
    if (synced && ph >= 0.992f)
        return (ph - 0.992f) * (1.0f / 0.008f);
    if (ph >= span)
        return 0.0f;
    {
        f32 u = ph / span;
        if (crv == 0)
            return 0.5f * (1.0f + tsin(0.25f + u * 0.5f));
        if (crv == 1) {
            f32 w = 1.0f - u;
            return w <= 0.0005f ? 0.0f : exp2fx(1.85f * log2fx(w));
        }
        if (crv == 2) {
            if (u < 0.35f) return 1.0f;
            {
                f32 w = 1.0f - (u - 0.35f) * (1.0f / 0.65f);
                return w <= 0.0005f ? 0.0f : exp2fx(1.40f * log2fx(w));
            }
        }
        return 1.0f - u;
    }
}

SMALL f32 fx_pump_eval(f32 ph, f32 amount, f32 length, int shape, int synced)
{
    f32 a = sat(amount);
    f32 depth = a * (1.6f - 0.6f * a) * 0.937f;
    return 1.0f - H1_FAR(pump_env_eval)(ph, clampf(length, 0.10f, 1.0f), shape & 3, synced) * depth;
}

/* PUMP's gain for a block, from its settings alone: into sc_g_blk (the tail's job, on either core) */
H1_RAM_DSP f32 fx_sc_curve(const ScParams *p)
{
    f32 mix = sc_mx, mix_to = sat(p->amount), gs = sc_gs, wg = 1.0f;
    f32 span = clampf(p->length, 0.10f, 1.0f);
    f32 bpm = p->bpm > 30.0f ? p->bpm : 120.0f;
    f32 dph = (bpm * (1.0f / 60.0f)) / SRf, ph = sc_pump_ph, kg;
    const int beat = p->trig != PUMP_KICK, synced = beat && p->phase >= 0.0f;   /* on the beat: while the sequencer runs */
    int crv = p->shape & 3, n;

    if (sc_kg_c <= 0.0f) sc_kg_c = fx_onepole_k(0.0015f, SRf);
    kg = sc_kg_c;
    if (p->trig == PUMP_EIGHTH)    dph *= 2.0f;
    else if (p->trig == PUMP_HALF) dph *= 0.5f;
    if (p->rest) dph = 1.0f / (0.05f * SRf);     /* STOP: the rest of the cycle in 50 ms at most */
    if (synced) {
        ph = p->phase < 1.0f ? p->phase : 0.0f;
    } else if (!beat && p->hit) {
        ph = 0.0f;
    }

    {
        const int fast_crv = (crv == 1 || crv == 2);
        f32 env_cur = 0.0f, env_step = 0.0f;
        int sub = 0;
        for (n = 0; n < CTRL; n++) {
            f32 env;
            if (ph >= 1.0f) {
                env = 0.0f;
                sub = 0;
            } else if (fast_crv && (!synced || ph + 4.0f * dph < 0.992f) && ph + 4.0f * dph < span) {
                if (sub == 0) {
                    env_cur = pump_env_eval(ph, span, crv, synced);
                    env_step = (pump_env_eval(ph + 4.0f * dph, span, crv, synced) - env_cur) * 0.25f;
                    sub = 4;
                }
                env = env_cur;
                env_cur += env_step;
                sub--;
            } else {
                env = pump_env_eval(ph, span, crv, synced);
                sub = 0;
            }
            gs += (1.0f - env - gs) * kg;        /* 1.5 ms slew: no clicks */
            mix += (mix_to - mix) * kg;
            wg = 1.0f - mix * (1.6f - 0.6f * mix) * 0.937f * (1.0f - gs);
            sc_g_blk[n] = wg;
            ph += dph;
            if (ph >= 1.0f) ph = synced ? ph - 1.0f : 1.0f; /* else it waits, open: for the next kick, or for PLAY */
        }
    }
    sc_g_valid = 1u;
    sc_pump_ph = ph;
    sc_gs = gs;
    sc_mx = mix_to <= 0.0f && mix < 0.0005f ? 0.0f : mix;
    sc_gr = wg;
    return wg;
}
H1_RAM_DSP void fx_sc_apply(f32 *l, f32 *r)
{
    int n;
    for (n = 0; n < CTRL; n++) { l[n] *= sc_g_blk[n]; r[n] *= sc_g_blk[n]; }
}

/* ---- Master Init ----------------------------------------------------------------------- */
SMALL void fx_init(f32 sr)
{
    uint32_t i;
    SRf = sr > 1000.0f ? sr : H1_SR_HZ;
    /* Dedicated Mono RUMBLE */
    for (i = 0; i < RMB_TOTAL; i++) rumble_buf[i] = 0;
    rmb_i[0] = rmb_i[1] = rmb_i[2] = 0u;
    rmb_lp1.s[0] = rmb_lp1.s[1] = 0.0f;
    rmb_lp2.s[0] = rmb_lp2.s[1] = 0.0f;
    rmb_rec.s[0] = rmb_rec.s[1] = 0.0f;
    rmb_dc.x1 = rmb_dc.y1 = 0.0f;
    rmb_fb_lp = rmb_prev = rmb_cur = rmb_amt_s = 0.0f;
    rmb_tail_s = 0.45f;
    rmb_sc_s = 1.0f;
    rmb_hp_s = rmb_out_lp = rmb_k_env = rmb_lvl = 0.0f;
    rmb_out_lp_k = 0.0f;
    rmb_tail_c = -1.0f;
    rmb_hp_k = onepole_k(1.0f / (H1_TAU * 42.0f), SRf);
    rmb_k_ka = onepole_k(0.0005f, SRf);
    rmb_k_kr = onepole_k(0.085f, SRf);
    rmb_dec = 0u;
    rmb_dirty = rmb_asleep = rmb_cut = 0u;
    rmb_fade = 1.0f;
    rmb_zeros = 0u;
    bq2_butter_set(&rmb_lp_f, 150.0f, SRf);
    bq2_butter_set(&rmb_rec_f, 135.0f, SRf);

    /* Master GLUE + SC HPF + Master DC blocker */
    glue_rms = 0.0f;
    glue_gr = glue_avg = glue_mk = 1.0f;
    glue_amt_s = 0.0f;
    glue_in_env = 0.0f;
    glue_hp_l[0] = glue_hp_l[1] = glue_hp_r[0] = glue_hp_r[1] = glue_hp_k = 0.0f;
    glue_hpf_c = 0xFFu;
    glue_ka = onepole_k(0.012f, SRf);
    glue_kr_fast = onepole_k(0.055f, SRf);
    glue_kr_slow = onepole_k(0.210f, SRf);
    master_dc_l.x1 = master_dc_l.y1 = 0.0f;
    master_dc_r.x1 = master_dc_r.y1 = 0.0f;

    fx_sc_init();
    fx_punch_init();
    fx_chorus_init(SRf);
}

/* ---- Diffuser and delay (int16_t scaled @ 1/32768) ------------------------------------- */
H1_INL int16_t pl_pack(f32 x)
{
    f32 v = clampf(x, -0.9999f, 0.9999f) * 32767.0f;
    return (int16_t)v;
}

H1_INL f32 pl_ap(int16_t *buf, uint16_t *idx, uint16_t len, f32 x, f32 g)
{
    uint16_t k = *idx;
    f32 d = (f32)buf[k] * (1.0f / 32768.0f);
    f32 v = x + g * d;
    buf[k] = pl_pack(v);
    if (++k >= len) k = 0u;
    *idx = k;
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

/* Before the bus effects of a block: PUMP's curve is not made yet */
void fx_begin(void) { sc_g_valid = 0u; }

/* ---- Dedicated Mono Techno RUMBLE (2 KB, /8 rate, always self-ducked, 42..135 Hz) ------ */
static __attribute__((noinline)) H1_RAM_DSP void rmb_clear(void)
{
    uint32_t i;
    for (i = 0; i < RMB_TOTAL; i++) rumble_buf[i] = 0;
    rmb_lp1.s[0] = rmb_lp1.s[1] = rmb_lp2.s[0] = rmb_lp2.s[1] = 0.0f;
    rmb_rec.s[0] = rmb_rec.s[1] = 0.0f;
    rmb_dc.x1 = rmb_dc.y1 = 0.0f;
    rmb_fb_lp = rmb_prev = rmb_cur = 0.0f;
    rmb_hp_s = rmb_out_lp = rmb_k_env = 0.0f;
    rmb_dirty = 0u;
    rmb_zeros = 0u;
}

#define RMB_OUT 9.2f                             /* calibrated to +2..3.5 dB punchier BS.1770 mix (+3 dB over kick at 100) */
/* into o; 0: nothing sounds, and o is not written */
H1_RAM_DSP int fx_rumble_run(f32 *o, const f32 *kick_m, f32 amt, f32 tail, f32 sc_gain, int hit)
{
    int n;
    f32 tgt = clampf(amt, 0.0f, 1.0f);
    f32 tail_tgt = clampf(tail, 0.0f, 1.0f);
    f32 pk = 0.0f, kpk = 0.0f;
    if (hit) rmb_cut = 0;                        /* (struck again before it was gone: it goes on) */
    if (tgt <= 0.0005f && rmb_amt_s <= 0.0005f) {
        rmb_amt_s = 0.0f;
        rmb_sc_s = 1.0f;
        rmb_lvl = 0.0f;
        rmb_asleep = rmb_cut = 0u;
        rmb_fade = 1.0f;
        if (rmb_dirty) rmb_clear();
        return 0;
    }
    if (kick_m) for (n = 0; n < CTRL; n++) kpk = maxf(kpk, absf(kick_m[n]));
    if (rmb_cut) kpk = 0.0f;
    if (rmb_asleep) {                            /* rung out: nothing to do until T1 sounds again */
        if (kpk < 1.0e-6f) {
            rmb_amt_s = tgt;
            rmb_tail_s = tail_tgt;
            rmb_sc_s = sc_g_valid ? sc_g_blk[CTRL - 1] : sc_gain;
            rmb_lvl = 0.0f;
            return 0;
        }
        rmb_asleep = 0u;
    }
    rmb_dirty = 1u;
    {
        f32 out_lp_k;
        f32 hpk = rmb_hp_k;
        f32 kka = rmb_k_ka;
        f32 kkr = rmb_k_kr;
        const f32 fade_dn = 1.0f / (0.050f * SRf), fade_up = 1.0f / (0.005f * SRf);
        f32 self_duck = rmb_k_env > 1.0e-6f ? 1.0f / (1.0f + rmb_k_env * 6.5f) : 1.0f;
        if (absf(rmb_tail_s - rmb_tail_c) > 1.0e-5f || rmb_out_lp_k <= 0.0f) {
            rmb_tail_c = rmb_tail_s;
            rmb_out_lp_k = fx_onepole_k(1.0f / (H1_TAU * (75.0f + 60.0f * rmb_tail_s)), SRf);
        }
        out_lp_k = rmb_out_lp_k;
        {
        const Svf lpf = rmb_lp_f, rcf = rmb_rec_f;
        f32 x_amt_s = rmb_amt_s;
        f32 x_tail_s = rmb_tail_s;
        f32 x_k_env = rmb_k_env;
        f32 x_sc_s = rmb_sc_s;
        f32 x_fb_lp = rmb_fb_lp;
        f32 x_prev = rmb_prev;
        f32 x_cur = rmb_cur;
        f32 x_out_lp = rmb_out_lp;
        f32 x_hp_s = rmb_hp_s;
        f32 x_fade = rmb_fade;
        uint8_t x_dec = rmb_dec;
        DcBlock x_dc = rmb_dc;
        Bq2 x_lp1 = rmb_lp1;
        Bq2 x_lp2 = rmb_lp2;
        Bq2 x_rec = rmb_rec;
        for (n = 0; n < CTRL; n++) {
            f32 x = kick_m && !rmb_cut ? kick_m[n] : 0.0f;
            f32 ax = absf(x);
            f32 sub, interp, out, ext_duck, g_tgt;
            x_amt_s  += (tgt      - x_amt_s)  * 0.004f;
            x_tail_s += (tail_tgt - x_tail_s) * 0.004f;
            /* Always self-duck rumble under the kick transient (even when sidechain MIX == 0%!) */
            x_k_env += (ax - x_k_env) * (ax > x_k_env ? kka : kkr);
            if (x_k_env < 1.0e-12f) {
                x_k_env = 0.0f;
                self_duck = 1.0f;
            } else if ((n & 3) == 0 || ax > x_k_env) {
                self_duck = 1.0f / (1.0f + x_k_env * 6.5f);
            }
            ext_duck = sc_g_valid ? sc_g_blk[n] : sc_gain;
            g_tgt = minf(self_duck, ext_duck);
            x_sc_s += (g_tgt - x_sc_s) * 0.15f;

            /* 4-pole 150 Hz LPF with 0.34x headroom -> 0 internal 16-bit clips in rumble_buf */
            sub = bq2_lp(&lpf, &x_lp1, x * 0.34f);
            sub = bq2_lp(&lpf, &x_lp2, sub);

            if ((x_dec & 7u) == 0u) {
                /* 5,515 Hz sub-rumble diffuser + tail-controlled feedback loop */
                f32 fb_g = 0.32f + 0.44f * x_tail_s;
                const uint32_t k0 = rmb_i[0], k1 = RMB_AP1 + rmb_i[1], k2 = RMB_AP1 + RMB_AP2 + rmb_i[2];
                f32 d, y;
                d = pl_ap(&rumble_buf[0],                  &rmb_i[0], RMB_AP1, sub * 0.80f + x_fb_lp * fb_g, 0.56f);
                d = pl_ap(&rumble_buf[RMB_AP1],            &rmb_i[1], RMB_AP2, d, 0.52f);
                y = pl_dly(&rumble_buf[RMB_AP1 + RMB_AP2], &rmb_i[2], RMB_DLY, d);
                rmb_zeros = (rumble_buf[k0] | rumble_buf[k1] | rumble_buf[k2]) != 0 ? 0u : (uint16_t)(rmb_zeros + (rmb_zeros < RMB_DLY));
                y = dc_tick(&x_dc, y, 0.985f);
                x_fb_lp += (y - x_fb_lp) * (0.28f + 0.24f * x_tail_s);
                x_prev = x_cur;
                x_cur = drv_diode(x_fb_lp * (1.10f + 0.45f * x_amt_s));
            }
            interp = x_prev + (x_cur - x_prev) * ((f32)(x_dec & 7u) * 0.125f);
            x_dec++;
            /* Band-limit pocket cleanly between 42 Hz HPF and 75..135 Hz LPF (zero mud!) */
            out = bq2_lp(&rcf, &x_rec, interp);
            x_out_lp += (out - x_out_lp) * out_lp_k;
            out = x_out_lp;
            x_hp_s += (out - x_hp_s) * hpk;
            out = (out - x_hp_s) * x_amt_s * x_sc_s * RMB_OUT;
            if (rmb_cut) x_fade = maxf(x_fade - fade_dn, 0.0f);
            else if (x_fade < 1.0f) x_fade = minf(x_fade + fade_up, 1.0f);
            out *= x_fade;
            if (absf(out) > pk) pk = absf(out);
            o[n] = out;
        }
        rmb_amt_s = x_amt_s;
        rmb_tail_s = x_tail_s;
        rmb_k_env = x_k_env;
        rmb_sc_s = x_sc_s;
        rmb_fb_lp = x_fb_lp;
        rmb_prev = x_prev;
        rmb_cur = x_cur;
        rmb_out_lp = x_out_lp;
        rmb_hp_s = x_hp_s;
        rmb_fade = x_fade;
        rmb_dec = x_dec;
        rmb_dc = x_dc;
        rmb_lp1 = x_lp1;
        rmb_lp2 = x_lp2;
        rmb_rec = x_rec;
        }
    }
    {
        f32 tgt_l = clampf(pk * 4.5f, 0.0f, 1.0f);
        rmb_lvl += (tgt_l - rmb_lvl) * (tgt_l > rmb_lvl ? 0.55f : 0.12f);
        if (rmb_lvl < 0.002f) rmb_lvl = 0.0f;
    }
    if (rmb_cut && rmb_fade <= 0.0f) {
        rmb_clear();
        rmb_cut = 0u;
        rmb_fade = 1.0f;
        rmb_asleep = 1u;
        return 1;
    }
#ifdef H1_FUZZ
    if (fx_test_awake) return 1;
#endif
    if (rmb_zeros >= RMB_DLY && pk < 1.0e-6f && kpk < 1.0e-6f) {     /* (a kick takes 153 ms to come out: the buffer says it, not the output) */
        rmb_clear();
        rmb_asleep = 1u;
    }
    return 1;
}

#ifdef H1_FUZZ
void fx_rumble_block(f32 *l, f32 *r, const f32 *kick_m, f32 amt, f32 tail, f32 sc_gain)   /* (tests/v08_sound.c) */
{
    f32 o[CTRL];
    int n;
    if (fx_rumble_run(o, kick_m, amt, tail, sc_gain, 0)) for (n = 0; n < CTRL; n++) { l[n] += o[n]; r[n] += o[n]; }
}
#endif

/* ---- Master GLUE (Parallel RMS Comp + SC HPF + Unclipped Warmth) + Master DC Blocker --- */
H1_RAM_DSP void fx_glue_block(f32 *l, f32 *r, f32 amt, uint8_t hpf_idx)
{
    static const f32 HPF_HZ[5] H1_HOT = { 0.0f, 60.0f, 90.0f, 120.0f, 160.0f };
    f32 tgt = clampf(amt, 0.0f, 1.0f);
    f32 in_pk = 0.0f;
    uint8_t hi = hpf_idx <= 4u ? hpf_idx : 2u;
    int n;

    if (hi != glue_hpf_c) {
        glue_hpf_c = hi;
        glue_hp_k = hi > 0u ? onepole_k(1.0f / (H1_TAU * HPF_HZ[hi]), SRf) : 0.0f;
    }

    if (tgt > 0.0005f || glue_amt_s > 0.0005f) {
        f32 ka = glue_ka;
        f32 kr_fast = glue_kr_fast;
        f32 kr_slow = glue_kr_slow;
        f32 rms = glue_rms, gr = glue_gr, amt_s = glue_amt_s;
        f32 hpl0 = glue_hp_l[0], hpl1 = glue_hp_l[1], hpr0 = glue_hp_r[0], hpr1 = glue_hp_r[1], hpk = glue_hp_k;
        for (n = 0; n < CTRL; n++) {
            f32 xl = l[n], xr = r[n];
            f32 dl = xl, dr = xr, p, am;
            f32 env, thr, slope, g_tgt, kr, mk, wl, wr, wk;
            am = maxf(absf(xl), absf(xr));
            if (am > in_pk) in_pk = am;
            if (hi > 0u) {
                /* 2-pole (12 dB/oct) SC HPF so sub-bass RUMBLE never pumps the whole mix */
                hpl0 += (xl - hpl0) * hpk; dl = xl - hpl0;
                hpl1 += (dl - hpl1) * hpk; dl = dl - hpl1;
                hpr0 += (xr - hpr0) * hpk; dr = xr - hpr0;
                hpr1 += (dr - hpr1) * hpk; dr = dr - hpr1;
            }
            p = 0.5f * (dl * dl + dr * dr);
            amt_s += (tgt - amt_s) * 0.004f;
            /* Auto-release: loud sustained signal slows release smoothly for glue */
            kr = rms > 0.015f ? kr_slow : kr_fast;
            rms += (p - rms) * (p > rms ? ka : kr);
            if (rms < 1.0e-12f) rms = 0.0f;

            if ((n & 7) == 0) {
                env = sqrtfx(rms);
                /* Calibrated for balanced BS.1770 mix bus (-16..-13 LUFS); /8 rate (0.18 ms) halves sqrt/div/log2/exp2! */
                thr = 0.28f - 0.20f * amt_s;
                slope = 0.50f + 0.25f * amt_s;       /* 2:1 -> 4:1 ratio */
                g_tgt = (env > thr && thr > 0.01f) ? exp2fx(-slope * log2fx(env / thr)) : 1.0f;
                gr += (g_tgt - gr) * 0.26f;
                /* makeup: one over the slow average of the reduction (0.76 s), so GLUE keeps the loudness and not the peaks; in silence it goes back to 1, four times slower */
                glue_avg += (gr - glue_avg) * (rms > 1.0e-5f ? 0.00024f : 0.00006f);
                if ((n & 31) == 0) glue_mk = 1.0f / maxf(glue_avg, 0.25f);
            }
            /* Parallel dry/wet crossfade + GR-linked auto-makeup (zero blind volume boost when GR == 0 dB!) */
            mk = glue_mk;
            wk = 0.07f * amt_s;
            wl = xl * gr * mk;
            wr = xr * gr * mk;
            if (wk > 1.0e-5f) {
                f32 ul = minf(wk * absf(wl), 0.5f), ur = minf(wk * absf(wr), 0.5f);
                wl *= 1.0f - ul + ul * ul * (1.0f - 0.88f * ul);
                wr *= 1.0f - ur + ur * ur * (1.0f - 0.88f * ur);
            }
            l[n] = lerpf(xl, wl, amt_s);
            r[n] = lerpf(xr, wr, amt_s);
        }
        glue_amt_s = amt_s;
        glue_hp_l[0] = absf(hpl0) < 1.0e-12f ? 0.0f : hpl0;
        glue_hp_l[1] = absf(hpl1) < 1.0e-12f ? 0.0f : hpl1;
        glue_hp_r[0] = absf(hpr0) < 1.0e-12f ? 0.0f : hpr0;
        glue_hp_r[1] = absf(hpr1) < 1.0e-12f ? 0.0f : hpr1;
        glue_rms = rms;
        glue_gr = gr;
        if (tgt <= 0.0f && glue_amt_s < 0.0005f) {
            glue_amt_s = 0.0f;
            glue_gr = glue_avg = glue_mk = 1.0f;
            glue_hp_l[0] = glue_hp_l[1] = glue_hp_r[0] = glue_hp_r[1] = 0.0f;
        }
    } else {
        for (n = 0; n < CTRL; n++) {
            f32 am = maxf(absf(l[n]), absf(r[n]));
            if (am > in_pk) in_pk = am;
        }
        glue_amt_s = 0.0f;
        glue_gr = glue_avg = glue_mk = 1.0f;
        glue_hp_l[0] = glue_hp_l[1] = glue_hp_r[0] = glue_hp_r[1] = 0.0f;
    }
    {
        f32 itgt = clampf(in_pk * 1.45f, 0.0f, 1.0f);
        glue_in_env += (itgt - glue_in_env) * (itgt > glue_in_env ? 0.55f : 0.10f);
        if (glue_in_env < 0.002f) glue_in_env = 0.0f;
    }

    /* Master DC blocker (~10 Hz, r = 0.9985) protects headphones & downstream limiter; skip when silent & settled */
    if (in_pk > 0.0f || master_dc_l.x1 != 0.0f || master_dc_l.y1 != 0.0f ||
        master_dc_r.x1 != 0.0f || master_dc_r.y1 != 0.0f) {
        for (n = 0; n < CTRL; n++) {
            l[n] = dc_tick(&master_dc_l, l[n], 0.9985f);
            r[n] = dc_tick(&master_dc_r, r[n], 0.9985f);
        }
    }
}

/* ---- 8. Global Juno-106 MN3009 BBD Chorus (100% Wet Parallel Pre-PUMP Return) ---------
 * Native pure-f32 implementation (zero third_party/ static drag, zero dry-doubling!).
 * 256-sample int16_t ring buffer (512 B H1_POOL), 9,661 Hz 2nd-order Butterworth pre/post
 * Bq2 anti-alias/reconstruct filters, 4-pt Hermite interpolation, opposite-phase dual BBD
 * taps, exact Juno-106 LFOs (I: 0.514 Hz, II: 0.863 Hz, I+II: 9.75 Hz) w/ cubic turnaround,
 * Core-2 async job bit 25, auto-sleep on silence or OFF. */
#define CHB_N    256u
#define CHB_MASK 255u
static int16_t chorus_buf[CHB_N] H1_POOL;
f32 chorus_in[CTRL];
uint8_t chorus_fed;
static f32 chorus_out_l[CTRL], chorus_out_r[CTRL];
static Svf ch_flt;
static Svf ch_lo;                               /* no bass into the chorus: 200 Hz, 12 dB/oct (bq2_hp) */
static Bq2 ch_lo_z;
static Bq2 ch_pre, ch_post_l, ch_post_r;
static f32 ch_lfo_ph, ch_amt_s, ch_amt_tgt;
static uint16_t ch_w, ch_zeros;
static uint8_t ch_mode, ch_dirty, ch_asleep;
static f32 ch_ctr_s, ch_dep_s;                   /* a new mode: its delay glides there, 12 ms */

static __attribute__((noinline)) H1_RAM_DSP void chorus_clear(void)
{
    uint32_t i;
    for (i = 0; i < CHB_N; i++) chorus_buf[i] = 0;
    for (i = 0; i < CTRL; i++) chorus_out_l[i] = chorus_out_r[i] = 0.0f;
    ch_pre.s[0] = ch_pre.s[1] = 0.0f;
    ch_lo_z.s[0] = ch_lo_z.s[1] = 0.0f;
    ch_post_l.s[0] = ch_post_l.s[1] = 0.0f;
    ch_post_r.s[0] = ch_post_r.s[1] = 0.0f;
    ch_w = 0u;
    ch_zeros = 0u;
    ch_dirty = 0u;
}

SMALL void fx_chorus_init(f32 sr)
{
    int i;
    f32 r = sr > 1000.0f ? sr : H1_SR_HZ;
    bq2_butter_set(&ch_flt, 9661.0f, r);
    bq2_butter_set(&ch_lo, 200.0f, r);
    ch_lo_z.s[0] = ch_lo_z.s[1] = 0.0f;
    for (i = 0; i < CTRL; i++) chorus_in[i] = chorus_out_l[i] = chorus_out_r[i] = 0.0f;
    for (i = 0; i < (int)CHB_N; i++) chorus_buf[i] = 0;
    ch_pre.s[0] = ch_pre.s[1] = 0.0f;
    ch_post_l.s[0] = ch_post_l.s[1] = 0.0f;
    ch_post_r.s[0] = ch_post_r.s[1] = 0.0f;
    ch_lfo_ph = 0.0f;
    ch_amt_s = ch_amt_tgt = 0.0f;
    ch_ctr_s = ch_dep_s = -1.0f;
    ch_w = 0u;
    ch_zeros = 0u;
    ch_mode = 0u;
    ch_dirty = 0u;
    ch_asleep = 1u;
    chorus_fed = 0u;
}

SMALL void fx_chorus_panic(void)
{
    int i;
    for (i = 0; i < CTRL; i++) chorus_in[i] = 0.0f;
    chorus_fed = 0u;
    ch_amt_s = 0.0f;
    H1_FAR(chorus_clear)();
    ch_asleep = 1u;
}

H1_RAM_DSP void fx_chorus_open(void)
{
    int i;
    for (i = 0; i < CTRL; i++) chorus_in[i] = 0.0f;
    chorus_fed = 0u;
}

SMALL int fx_chorus_ready(uint8_t mode, f32 amt)
{
    int i;
    f32 tgt = (mode >= 1u && mode <= 3u) ? clampf(amt, 0.0f, 1.0f) : 0.0f;

    if (tgt <= 0.0005f && ch_amt_s <= 0.0005f) {
        ch_amt_s = 0.0f;
        ch_amt_tgt = 0.0f;
        ch_mode = 0u;
        ch_asleep = 1u;
        if (ch_dirty) H1_FAR(chorus_clear)();
        return 0;
    }

    if (chorus_fed && ch_asleep) {
        f32 pk = 0.0f;
        for (i = 0; i < CTRL; i++) {
            f32 ax = absf(chorus_in[i]);
            if (ax > pk) pk = ax;
        }
        if (pk > 1.0e-6f) ch_asleep = 0u;
    }

    if (ch_asleep) {
        ch_amt_s = tgt;
        ch_amt_tgt = tgt;
        ch_mode = mode;
        ch_ctr_s = ch_dep_s = -1.0f;         /* (asleep: nothing to glide from) */
        return 0;
    }

    ch_mode = mode ? mode : ch_mode;
    ch_amt_tgt = tgt;
    ch_dirty = 1u;
    return 4;                                    /* its share of a core, percent, for the split */
}

H1_RAM_DSP void fx_chorus_job(void)
{
    /* Exact Juno-106 MN3009 LFO rates (Hz), center delays & depths (samples @ 44,117.65 Hz) */
    static const f32 CH_HZ[4]  H1_HOT = { 0.0f, 0.514f, 0.863f, 9.750f };
    static const f32 CH_CTR[4] H1_HOT = { 150.0f, 154.4f, 152.2f, 150.0f };
    static const f32 CH_DEP[4] H1_HOT = { 0.0f,  79.4f,  74.1f,  13.5f };
    const uint8_t m = ch_mode <= 3u ? ch_mode : 1u;
    const f32 dph = CH_HZ[m] / SRf;
    const f32 ctr = CH_CTR[m], dep = CH_DEP[m];
    const f32 tgt = ch_amt_tgt;
    if (ch_ctr_s < 0.0f) { ch_ctr_s = ctr; ch_dep_s = dep; }
    const int glide = ch_ctr_s != ctr || ch_dep_s != dep;
    f32 ph = ch_lfo_ph, amt = ch_amt_s, cs = ch_ctr_s, ds = ch_dep_s;
    uint16_t w = ch_w, zc = ch_zeros;
    f32 pk = 0.0f;
    const Svf cf = ch_flt, lo = ch_lo;
    Bq2 lz = ch_lo_z;
    Bq2 b0 = ch_pre, bl = ch_post_l, br = ch_post_r;
    int n;

    for (n = 0; n < CTRL; n++) {
        f32 x = bq2_hp(&lo, &lz, chorus_in[n]);
        f32 pre, tri, sm, dL, dR, rL, rR, wl, wr;
        int16_t packed;

        amt += (tgt - amt) * 0.008f;
        /* Anti-aliasing 9,661 Hz Butterworth pre-LPF + Juno-106 BBD headroom (+3.6 dB lush wet swirl) */
        pre = bq2_lp(&cf, &b0, drv_tape(x * 0.94f));
        packed = pl_pack(pre);
        chorus_buf[w] = packed;
        if (packed != 0) zc = 0u;
        else if (zc < CHB_N) zc++;

        /* Triangle LFO with smooth cubic turnaround (authentic analog MN3009 feel) */
        tri = ph < 0.5f ? (4.0f * ph - 1.0f) : (3.0f - 4.0f * ph);
        sm = tri * (1.35f - 0.35f * tri * tri);
        ph += dph;
        if (ph >= 1.0f) ph -= 1.0f;

        if (glide) { cs += (ctr - cs) * 0.002f; ds += (dep - ds) * 0.002f; }
        dL = cs + ds * sm;
        dR = cs - ds * sm;

        /* 4-point Hermite BBD read taps (opposite-phase stereo) */
        {
            int32_t iL = (int32_t)dL;
            f32 fL = dL - (f32)iL;
            uint32_t p1 = ((uint32_t)w - (uint32_t)iL) & CHB_MASK;
            rL = hermite_i16(chorus_buf[(p1 + 1u) & CHB_MASK], chorus_buf[p1], chorus_buf[(p1 - 1u) & CHB_MASK], chorus_buf[(p1 - 2u) & CHB_MASK], fL);
        }
        {
            int32_t iR = (int32_t)dR;
            f32 fR = dR - (f32)iR;
            uint32_t p1 = ((uint32_t)w - (uint32_t)iR) & CHB_MASK;
            rR = hermite_i16(chorus_buf[(p1 + 1u) & CHB_MASK], chorus_buf[p1], chorus_buf[(p1 - 1u) & CHB_MASK], chorus_buf[(p1 - 2u) & CHB_MASK], fR);
        }

        /* 9,661 Hz Butterworth BBD reconstruction post-LPF (100% wet parallel return, authentic 1:1 swirl!) */
        wl = bq2_lp(&cf, &bl, rL) * amt * 1.08f;
        wr = bq2_lp(&cf, &br, rR) * amt * 1.08f;
        chorus_out_l[n] = wl;
        chorus_out_r[n] = wr;
        w = (uint16_t)((w + 1u) & CHB_MASK);
    }

    ch_pre = b0;
    ch_lo_z = lz; ch_post_l = bl; ch_post_r = br;
    ch_ctr_s = absf(ctr - cs) < 0.001f ? ctr : cs;
    ch_dep_s = absf(dep - ds) < 0.001f ? dep : ds;
    ch_lfo_ph = ph;
    ch_amt_s = (tgt <= 0.0f && amt < 0.0005f) ? 0.0f : amt;
    ch_w = w;
    ch_zeros = zc;
    if (zc >= CHB_N)                             /* (only then does it matter how loud the block was) */
        for (n = 0; n < CTRL; n++) pk = maxf(pk, maxf(absf(chorus_out_l[n]), absf(chorus_out_r[n])));
    if (zc >= CHB_N && pk < 1.0e-6f) {
        chorus_clear();
        ch_asleep = 1u;
    }
}

H1_RAM_DSP void fx_chorus_mix(f32 *l, f32 *r)
{
    int n;
    for (n = 0; n < CTRL; n++) {
        l[n] += chorus_out_l[n];
        r[n] += chorus_out_r[n];
    }
}
