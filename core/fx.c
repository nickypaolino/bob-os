/* bobOS V08 — Wave 1 Master Bus & Shared Effects (core/fx.c).
 *
 * Implements Opus's hardened Wave 1 clean-slate master bus:
 *  - TONE:   click-free 2-pole tilt LP/HP with settled-state bypass
 *  - ECHO:   64 KB half-rate dub tape delay (HPF + LPF + Airwindows tape sat + subtle wow + symmetric stereo)
 *  - SPACE:  22.05 kHz half-rate Clouds/Dattorro plate (~23.6 KB int16, frees ~24.4 KB SRAM vs Freeverb!)
 *            with 2-pole Butterworth AA on send & return, quadrature LFO modulation, and tank DC blockers
 *  - RUMBLE: dedicated 2 KB (1024 int16) mono path: 4-pole 150 Hz LPF -> /8 rate (5.5 kHz) ->
 *            2-stage diffuser + feedback loop -> /8 reconstruct -> 42..135 Hz band -> diode drive -> sidechain ducked
 *  - CHORUS: shared 1 KB (512 int16 mono line, dual inverted L/R taps) Juno-106 BBD stereo chorus (I / II / I+II),
 *            2-pole 8 kHz pre-LPF, exact 3.50 ms L/R center delay, 0.00 dB L/R balance
 *  - SIDECHAIN: FOLLOW (detector HPF) + PUMP (tempo-synced Kickstart-style curve: SOFT/PUNCH/TIGHT/SNAP)
 *  - GLUE:   feed-forward RMS bus compressor (2:1..4:1, auto-release, GR-linked makeup) + soft warmth + master DC blocker
 *
 * Pure C99 single-precision f32, zero libm, zero double promotion, zero Core-2 XIP reads.
 * Clouds/Dattorro plate topology inspired by Mutable Instruments Clouds (MIT). */
#include "internal.h"
#include "dsp.h"

/* ---- 1. Half-Rate Dub ECHO (reuses existing 64 KB echo_buf, 0 extra SRAM) -------------- */
#define ECHO_N 32768u
static int16_t echo_buf[ECHO_N] H1_POOL;
static uint32_t echo_w;
static f32 echo_t = 4000.0f, echo_lp, echo_hp, echo_ol, echo_or, echo_wow_ph;
static f32 send_s, fb_s, wet_s, room_s;
static uint8_t echo_throw_on;

/* ---- 2. Half-Rate 22.05 kHz Clouds/Dattorro Plate SPACE (~23.6 KB int16_t H1_POOL) ---- */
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

static int16_t plate_buf[PL_TOTAL] H1_POOL;
static uint16_t pl_i[13];
static f32 pl_lp_a, pl_lp_b, pl_lfo_a, pl_lfo_b;
static f32 pl_ol, pl_or;
static DcBlock pl_dc_a, pl_dc_b;
static Svf pl_aa_f;
static Bq2 pl_aa_in, pl_aa_l, pl_aa_r;
static uint16_t rev_clr_pos;
static uint8_t  rev_dirty, rev_freeze_on;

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
static f32 rmb_hp_s, rmb_hp_k, rmb_out_lp, rmb_k_env, rmb_k_ka, rmb_k_kr, rmb_lvl;
static uint8_t rmb_dec, rmb_dirty;

/* ---- 4. Shared Juno-106 BBD CHORUS Send (1 KB = 512 int16_t mono line, dual taps) ------ */
#define CH_N 512u
static int16_t chorus_buf[CH_N] H1_POOL;
static uint16_t ch_w;
static f32 ch_ph, ch_amt_s, ch_depth_s = 48.0f, ch_rate_s = 0.51f;
static Svf ch_pre_f;
static Bq2 ch_pre_l;
static uint8_t ch_dirty;

/* ---- 5. Master GLUE (RMS Comp + SC HPF + Monotonic Warmth, parallel wet) + Master DC --- */
static f32 glue_rms, glue_gr = 1.0f, glue_amt_s, glue_in_env;
static f32 glue_ka, glue_kr_fast, glue_kr_slow;
static f32 glue_hp_l, glue_hp_r, glue_hp_k;
static uint8_t glue_hpf_c = 0xFFu;
static DcBlock master_dc_l, master_dc_r;

/* ---- 6. TONE & Sidechain State --------------------------------------------------------- */
static f32 tone_s[2][2];
static f32 SRf = H1_SR_HZ;
static f32 sc_env, sc_gs = 1.0f, sc_gr = 1.0f, sc_det_lp, sc_pump_ph, sc_mode_xf;
static f32 sc_g_blk[CTRL];
static uint8_t sc_g_valid;

/* ---- 7. Punch-In Performance FX (borrows echo_buf ahead of echo_w; 0 B extra SRAM) ----- */
#define PUNCH_BUF_N 4096u
static f32 punch_env[4], punch_lp_s[2][2], punch_hp_s[2][2], punch_sh[2], punch_rep_ol, punch_rep_or;
static uint32_t punch_rep_len, punch_rep_pos, punch_rep_cap, punch_rep_base, punch_sh_cnt;
static uint8_t punch_rep_was, punch_rep_tog;

static inline int16_t *punch_slot(uint32_t idx, uint32_t ch)
{
    return &echo_buf[(punch_rep_base + (idx << 1) + ch) & (ECHO_N - 1u)];
}

void fx_space_freeze_set(int on) { rev_freeze_on = (uint8_t)(on ? 1u : 0u); }
void fx_echo_throw_set(int on)   { echo_throw_on = (uint8_t)(on ? 1u : 0u); }

void fx_punch_init(void)
{
    int i;
    for (i = 0; i < 4; i++) punch_env[i] = 0.0f;
    punch_lp_s[0][0] = punch_lp_s[0][1] = punch_lp_s[1][0] = punch_lp_s[1][1] = 0.0f;
    punch_hp_s[0][0] = punch_hp_s[0][1] = punch_hp_s[1][0] = punch_hp_s[1][1] = 0.0f;
    punch_sh[0] = punch_sh[1] = 0.0f;
    punch_rep_ol = punch_rep_or = 0.0f;
    punch_rep_len = punch_rep_pos = punch_rep_cap = punch_rep_base = punch_sh_cnt = 0u;
    punch_rep_was = 0u;
    punch_rep_tog = 0u;
}

int fx_punch_active(void)
{
    return punch_env[0] > 0.0f || punch_env[1] > 0.0f || punch_env[2] > 0.0f || punch_env[3] > 0.0f;
}

void fx_punch_block(f32 *l, f32 *r, uint8_t mask, f32 bpm)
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
        punch_rep_base = echo_w;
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
        /* 1. Beat repeat / stutter (half-rate, linearly interpolated, borrows echo_buf) */
        if (punch_env[2] > 0.0f && punch_rep_len > 0u) {
            punch_rep_tog ^= 1u;
            if (punch_rep_cap < punch_rep_len) {
                if (punch_rep_tog) {
                    *punch_slot(punch_rep_cap, 0u) = (int16_t)(softclip(xl) * 32767.0f);
                    *punch_slot(punch_rep_cap, 1u) = (int16_t)(softclip(xr) * 32767.0f);
                    punch_rep_cap++;
                }
            } else {
                f32 rl = (f32)(*punch_slot(punch_rep_pos, 0u)) * (1.0f / 32768.0f);
                f32 rr = (f32)(*punch_slot(punch_rep_pos, 1u)) * (1.0f / 32768.0f);
                if (punch_rep_pos < 16u) {
                    f32 t = (f32)punch_rep_pos * (1.0f / 16.0f);
                    uint32_t prev = punch_rep_len - 16u + punch_rep_pos;
                    rl = lerpf((f32)(*punch_slot(prev, 0u)) * (1.0f / 32768.0f), rl, t);
                    rr = lerpf((f32)(*punch_slot(prev, 1u)) * (1.0f / 32768.0f), rr, t);
                }
                if (punch_rep_tog) {
                    f32 ml = (punch_rep_ol + rl) * 0.5f, mr = (punch_rep_or + rr) * 0.5f;
                    xl = lerpf(xl, ml, punch_env[2]);
                    xr = lerpf(xr, mr, punch_env[2]);
                } else {
                    punch_rep_ol = rl;
                    punch_rep_or = rr;
                    if (++punch_rep_pos >= punch_rep_len)
                        punch_rep_pos = 0u;
                    xl = lerpf(xl, rl, punch_env[2]);
                    xr = lerpf(xr, rr, punch_env[2]);
                }
            }
        } else if (punch_rep_cap > 0u) {
            uint32_t j;
            for (j = 0u; j < punch_rep_cap; j++) {
                *punch_slot(j, 0u) = 0;
                *punch_slot(j, 1u) = 0;
            }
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

/* ---- Sidechain: FOLLOW (60 Hz detector HPF) + PUMP (sample-accurate Kickstart curve) --- */
static f32 sc_mx;
static f32 sc_ka_c, sc_kr_c, sc_kg_c, sc_hp_k, sc_xf_k, sc_att_c = -1.0f, sc_rel_c = -1.0f;

void fx_sc_init(void)
{
    int i;
    sc_env = sc_mx = sc_det_lp = sc_pump_ph = sc_mode_xf = 0.0f;
    sc_gs = 1.0f;
    sc_gr = 1.0f;
    sc_att_c = sc_rel_c = -1.0f;
    sc_kg_c = sc_hp_k = sc_xf_k = 0.0f;
    sc_g_valid = 0u;
    for (i = 0; i < CTRL; i++) sc_g_blk[i] = 1.0f;
}

f32 fx_sc_gr(void)      { return sc_gr; }
f32 fx_sc_mix(void)     { return sc_mx; }
f32 fx_sc_pump_ph(void) { return sc_pump_ph; }
f32 fx_sc_key_env(void) { return sc_env; }
f32 fx_glue_gr(void)    { return glue_gr; }
f32 fx_glue_in(void)    { return glue_in_env; }
f32 fx_rumble_lvl(void) { return rmb_lvl; }

/* Exact 4-curve Kickstart PUMP evaluator: 0=SOFT (cosine), 1=PUNCH (^1.85), 2=HARD (35% hold + ^1.4), 3=FLAT (linear) */
H1_INL f32 pump_env_eval(f32 ph, f32 span, int crv)
{
    if (ph >= 0.992f)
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

f32 fx_pump_eval(f32 ph, f32 ratio, f32 rel_ms, f32 curve)
{
    f32 depth = clampf((ratio - 1.0f) * (1.0f / 19.0f), 0.0f, 1.0f);
    f32 span = clampf(rel_ms * 0.001f, 0.15f, 1.0f);
    int crv = (int)(curve + 0.5f);
    f32 env;
    if (crv < 0) crv = 0;
    if (crv > 3) crv = 3;
    env = pump_env_eval(ph, span, crv);
    return clampf(1.0f - env * depth * 0.97f, 0.03f, 1.0f);
}

H1_RAM_DSP void fx_sc_block(f32 *l, f32 *r, const f32 *sl, const f32 *sr, const ScParams *p)
{
    f32 thresh = clampf(p->thresh, 0.01f, 1.0f);
    f32 ratio = clampf(p->ratio, 1.0f, 20.0f);
    f32 mix = sc_mx, mix_to = sat(p->mix);
    f32 att = clampf(p->attack_ms, 0.25f, 100.0f);
    f32 rel = clampf(p->release_ms, 10.0f, 1000.0f);
    int crv = (int)(p->curve + 0.5f);
    f32 mode_tgt = p->mode ? 1.0f : 0.0f;
    f32 ka, kr, kg, hpk, xfk;
    f32 slope = 1.0f - 1.0f / ratio;
    f32 env = sc_env, gs = sc_gs, g_fol = 1.0f, last_wg = 1.0f, dlp = sc_det_lp, xf = sc_mode_xf;
    f32 bpm = p->bpm > 30.0f ? p->bpm : 120.0f;
    f32 dph = (bpm * (1.0f / 60.0f)) / SRf;
    f32 ph = p->beat_phase >= 0.0f ? p->beat_phase : sc_pump_ph;
    f32 span = clampf(rel * 0.001f, 0.15f, 1.0f);
    f32 depth_g = clampf((ratio - 1.0f) * (1.0f / 19.0f), 0.0f, 1.0f) * 0.97f;
    int n;

    if (crv < 0) crv = 0;
    if (crv > 3) crv = 3;
    if (att != sc_att_c) { sc_att_c = att; sc_ka_c = onepole_k(att * 0.001f, SRf); }
    if (rel != sc_rel_c) { sc_rel_c = rel; sc_kr_c = onepole_k(rel * 0.001f, SRf); }
    if (sc_kg_c <= 0.0f) sc_kg_c = onepole_k(0.0015f, SRf);
    if (sc_hp_k <= 0.0f) sc_hp_k = onepole_k(1.0f / (H1_TAU * 60.0f), SRf);
    if (sc_xf_k <= 0.0f) sc_xf_k = onepole_k(0.025f, SRf);
    ka = sc_ka_c; kr = sc_kr_c; kg = sc_kg_c; hpk = sc_hp_k; xfk = sc_xf_k;

    /* Run both detectors/curves continuously + 25 ms click-free crossfade (FOLLOW <-> PUMP) */
    for (n = 0; n < CTRL; n++) {
        f32 dm = 0.5f * (sl[n] + sr[n]);
        f32 hp, d, g_pump, g_tgt, wg, me;

        /* 1. FOLLOW envelope detector (60 Hz HPF, calibrated for unity pre-fader kick) */
        dlp += (dm - dlp) * hpk;
        hp = dm - dlp;
        d = maxf(absf(hp) * 1.45f, maxf(absf(sl[n]), absf(sr[n])) * 1.15f);
        env += (d - env) * (d > env ? ka : kr);
        if (env < 1.0e-12f)
            env = 0.0f;
        if ((n & 3) == 0)
            g_fol = (env > thresh && slope > 0.0f) ? exp2fx(-slope * log2fx(env / thresh)) : 1.0f;

        /* 2. PUMP Kickstart curve: 3.8 ms pre-beat dive -> exact 4-curve sculpted recovery */
        g_pump = clampf(1.0f - pump_env_eval(ph, span, crv) * depth_g, 0.03f, 1.0f);

        /* 3. Smooth 25 ms mode crossfade + 1.5 ms anti-zipper gain slew */
        xf += (mode_tgt - xf) * xfk;
        if (absf(mode_tgt - xf) < 1.0e-4f) xf = mode_tgt;
        g_tgt = lerpf(g_fol, g_pump, xf);
        gs += (g_tgt - gs) * kg;
        mix += (mix_to - mix) * kg;
        me = mix * (1.6f - 0.6f * mix);
        wg = 1.0f - me + me * gs;
        l[n] *= wg;
        r[n] *= wg;
        sc_g_blk[n] = wg;
        last_wg = wg;
        ph += dph;
        if (ph >= 1.0f) ph -= 1.0f;
    }
    sc_g_valid = 1u;
    sc_det_lp = dlp;
    sc_env = env;
    sc_pump_ph = ph;
    sc_mode_xf = xf;
    sc_gs = gs;
    sc_mx = mix_to <= 0.0f && mix < 0.0005f ? 0.0f : mix;
    sc_gr = last_wg;
}

/* ---- Master Init ----------------------------------------------------------------------- */
static f32 tone_k_s, tone_w_s;
static f32 sc_tk_s, sc_tw_s;
static uint8_t tone_m_s, sc_tm_s;
static uint8_t tone_fx3_c = 0xFFu, tone_mode_c;
static f32 tone_kt_c, tone_wt_c;

void fx_init(f32 sr)
{
    uint32_t i;
    SRf = sr > 1000.0f ? sr : H1_SR_HZ;
    tone_k_s = tone_w_s = sc_tk_s = sc_tw_s = 0.0f;
    tone_m_s = sc_tm_s = 0u;
    tone_fx3_c = 0xFFu;
    tone_s[0][0] = tone_s[0][1] = tone_s[1][0] = tone_s[1][1] = 0.0f;

    /* Echo */
    echo_w = 0u;
    echo_t = 4000.0f;
    echo_lp = echo_hp = echo_ol = echo_or = echo_wow_ph = 0.0f;
    send_s = fb_s = wet_s = room_s = 0.0f;
    echo_throw_on = 0u;

    /* Plate SPACE */
    for (i = 0; i < PL_TOTAL; i++) plate_buf[i] = 0;
    for (i = 0; i < 13u; i++) pl_i[i] = 0u;
    pl_lp_a = pl_lp_b = pl_ol = pl_or = 0.0f;
    pl_lfo_a = 0.0f;
    pl_lfo_b = 0.25f; /* quadrature LFO phase */
    pl_dc_a.x1 = pl_dc_a.y1 = 0.0f;
    pl_dc_b.x1 = pl_dc_b.y1 = 0.0f;
    pl_aa_in.s[0] = pl_aa_in.s[1] = 0.0f;
    pl_aa_l.s[0]  = pl_aa_l.s[1]  = 0.0f;
    pl_aa_r.s[0]  = pl_aa_r.s[1]  = 0.0f;
    bq2_butter_set(&pl_aa_f, 8200.0f, SRf);
    rev_dirty = 0u;
    rev_clr_pos = 0u;
    rev_freeze_on = 0u;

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
    rmb_hp_k = onepole_k(1.0f / (H1_TAU * 42.0f), SRf);
    rmb_k_ka = onepole_k(0.0005f, SRf);
    rmb_k_kr = onepole_k(0.085f, SRf);
    rmb_dec = 0u;
    rmb_dirty = 0u;
    bq2_butter_set(&rmb_lp_f, 150.0f, SRf);
    bq2_butter_set(&rmb_rec_f, 135.0f, SRf);

    /* Shared Juno BBD CHORUS (single 512-sample mono line = 1 KB, dual read taps) */
    for (i = 0; i < CH_N; i++) chorus_buf[i] = 0;
    ch_w = 0u;
    ch_ph = 0.25f; /* start at exact triangle midpoint (0.0) -> identical initial L/R delay */
    ch_amt_s = 0.0f;
    ch_depth_s = 48.0f;
    ch_rate_s = 0.51f;
    ch_pre_l.s[0] = ch_pre_l.s[1] = 0.0f;
    ch_dirty = 0u;
    bq2_butter_set(&ch_pre_f, 8000.0f, SRf);

    /* Master GLUE + SC HPF + Master DC blocker */
    glue_rms = 0.0f;
    glue_gr = 1.0f;
    glue_amt_s = 0.0f;
    glue_in_env = 0.0f;
    glue_hp_l = glue_hp_r = glue_hp_k = 0.0f;
    glue_hpf_c = 0xFFu;
    glue_ka = onepole_k(0.012f, SRf);
    glue_kr_fast = onepole_k(0.055f, SRf);
    glue_kr_slow = onepole_k(0.210f, SRf);
    master_dc_l.x1 = master_dc_l.y1 = 0.0f;
    master_dc_r.x1 = master_dc_r.y1 = 0.0f;

    fx_sc_init();
    fx_punch_init();
}

/* Integer-first echo read avoids float mantissa loss after long uptime */
H1_INL f32 echo_read(f32 delay)
{
    int32_t d = ifloor(delay);
    f32 fr = 1.0f - (delay - (f32)d), a, b;
    uint32_t i = echo_w - (uint32_t)d - 1u;
    a = (f32)echo_buf[i & (ECHO_N - 1u)];
    b = (f32)echo_buf[(i + 1u) & (ECHO_N - 1u)];
    return (a + (b - a) * fr) * (1.0f / 32768.0f);
}

static const f32 *sx_dl, *sx_dr, *sx_rl, *sx_rr;
void fx_set_sends(const f32 *dl, const f32 *dr, const f32 *rl, const f32 *rr)
{
    sx_dl = dl; sx_dr = dr; sx_rl = rl; sx_rr = rr;
}

static const f32 *tap_m;
void fx_set_dry_tap(const f32 *m) { tap_m = m; }

void fx_tone_fold(f32 s[2][2])
{
    int c, i;
    for (c = 0; c < 2; c++)
        for (i = 0; i < 2; i++) {
            tone_s[c][i] += s[c][i];
            s[c][i] = 0.0f;
        }
}

/* ---- Shared Click-Free 2-Pole Master TONE Tilt ----------------------------------------- */
static H1_RAM_DSP void tone_run(f32 *l, f32 *r, f32 s[2][2], uint8_t fx3, f32 *ks, f32 *ws, uint8_t *ms)
{
    uint8_t mode, cur = *ms;
    int n;
    f32 kt, wt, kc = *ks, wc = *ws;
    if (fx3 != tone_fx3_c) {
        f32 t = (f32)fx3 * 0.01f;
        tone_fx3_c = fx3;
        if (t < 0.47f) {
            tone_mode_c = 1u;
            tone_kt_c = onepole_k(1.0f / (H1_TAU * 180.0f * exp2fx(t / 0.47f * 6.7f)), SRf);
            tone_wt_c = clampf((0.47f - t) * (1.0f / 0.04f), 0.0f, 1.0f);
        } else if (t > 0.53f) {
            tone_mode_c = 2u;
            tone_kt_c = onepole_k(1.0f / (H1_TAU * 20.0f * exp2fx((t - 0.53f) / 0.47f * 7.2f)), SRf);
            tone_wt_c = clampf((t - 0.53f) * (1.0f / 0.04f), 0.0f, 1.0f);
        } else {
            tone_mode_c = 0u;
            tone_kt_c = 0.0f;
            tone_wt_c = 0.0f;
        }
    }
    mode = tone_mode_c; kt = tone_kt_c; wt = tone_wt_c;
    if (cur == 0u) {
        if (mode == 0u) {
            *ws = 0.0f; *ks = 0.0f;
            s[0][0] = s[0][1] = s[1][0] = s[1][1] = 0.0f;
            return;
        }
        cur = mode;
        kc = kt;
        wc = 0.0f;
        s[0][0] = s[0][1] = s[1][0] = s[1][1] = 0.0f;
    }
    if (kc <= 0.0f) kc = kt;
    for (n = 0; n < CTRL; n++) {
        f32 a = l[n], b = r[n], yl, yr;
        if (cur != mode) {
            wc += (0.0f - wc) * 0.04f;
            if (wc < 0.005f) {
                wc = 0.0f;
                cur = mode;
                kc = kt;
                s[0][0] = s[0][1] = s[1][0] = s[1][1] = 0.0f;
                if (cur == 0u)
                    continue;
            }
        } else {
            kc += (kt - kc) * 0.03f;
            wc += (wt - wc) * 0.02f;
        }
        s[0][0] += (a - s[0][0]) * kc;
        s[0][1] += (s[0][0] - s[0][1]) * kc;
        s[1][0] += (b - s[1][0]) * kc;
        s[1][1] += (s[1][0] - s[1][1]) * kc;
        if (cur == 1u) { yl = s[0][1]; yr = s[1][1]; }
        else           { yl = a - s[0][1]; yr = b - s[1][1]; }
        l[n] = a + (yl - a) * wc;
        r[n] = b + (yr - b) * wc;
    }
    *ms = cur;
    *ks = cur ? kc : 0.0f;
    *ws = (cur == 0u || (cur == mode && wt <= 0.0f && wc < 0.0005f)) ? 0.0f : wc;
}

H1_RAM_DSP void fx_tone_apply(f32 *l, f32 *r, f32 s[2][2], uint8_t fx3)
{
    tone_run(l, r, s, fx3, &sc_tk_s, &sc_tw_s, &sc_tm_s);
}

/* ---- Clouds/Dattorro Plate Helpers (int16_t scaled @ 1/32768) -------------------------- */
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

/* ---- Main FX Block: TONE -> Dub ECHO -> 22.05 kHz Clouds/Dattorro Plate SPACE ---------- */
H1_RAM_DSP void fx_block(f32 *l, f32 *r, const InstParams *ip, f32 bpm)
{
    static const f32 DIV[8] = {0.125f, 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
    f32 x, send, fb, tgt, wet, room, dry;
    int n;

    /* Clear per-block sidechain gain-curve validity before fx_sc_block runs this block */
    sc_g_valid = 0u;

    /* 1. TONE */
    tone_run(l, r, tone_s, ip->fx[3], &tone_k_s, &tone_w_s, &tone_m_s);

    /* 2. Dub ECHO (64 KB half-rate tape delay: HPF + LPF + Airwindows tape sat + subtle wow) */
    {
        f32 max_t = H1_FAR(eng_master_fx)() ? 31600.0f : 15800.0f;
        f32 safe_bpm = bpm > 30.0f ? bpm : 120.0f;
        x = (f32)ip->fx[0] * 0.01f;
        send = echo_throw_on ? maxf(x * 0.85f, 0.78f) : (x * 0.85f);
        fb = echo_throw_on ? 0.82f : (x > 0.0f ? 0.22f + 0.56f * x : (sx_dl ? 0.48f : 0.0f));
        tgt = DIV[ip->fx[1] & 7] * 60.0f / safe_bpm * SRf * 0.5f;
        while (tgt > max_t) tgt *= 0.5f;
        if (tgt < 24.0f) tgt = 24.0f;
    }
    for (n = 0; n < CTRL; n += 2) {
        f32 in, tl, tr, fbs, w, wow;
        send_s += (send - send_s) * 0.02f;
        fb_s += (fb - fb_s) * 0.02f;
        if (send <= 0.0f && send_s < 0.0005f && fb <= 0.0f && fb_s < 0.0005f && !sx_dl) {
            send_s = fb_s = 0.0f;
            echo_t = tgt;
        } else {
            echo_t += (tgt - echo_t) * 0.0012f;
        }
        in = (l[n] + r[n] + l[n + 1] + r[n + 1]) * 0.25f * send_s;
        if (tap_m)
            in += (tap_m[n] + tap_m[n + 1]) * 0.25f * send_s;
        if (sx_dl)
            in += (sx_dl[n] + sx_dr[n] + sx_dl[n + 1] + sx_dr[n + 1]) * 0.25f;

        /* Subtle tape wow (~0.43 Hz, +/- 1.1 half-rate samples) */
        echo_wow_ph += 0.43f / (SRf * 0.5f);
        if (echo_wow_ph >= 1.0f) echo_wow_ph -= 1.0f;
        wow = tsin(echo_wow_ph) * 1.1f;

        tl = echo_read(clampf(echo_t + wow, 16.0f, 31800.0f));
        tr = echo_read(clampf(echo_t * 2.0f - wow, 16.0f, 31800.0f));

        /* Dub feedback filter: 1-pole LP (~3.8 kHz @ 22 kHz) + 1-pole HP (~115 Hz) + warm tape sat */
        echo_lp += (tr * fb_s - echo_lp) * 0.48f;
        echo_hp += (echo_lp - echo_hp) * 0.032f;
        fbs = echo_lp - echo_hp;
        w = drv_tape(in + fbs) * 32767.0f;
        if (punch_env[2] == 0.0f) {
            echo_buf[echo_w & (ECHO_N - 1u)] = (int16_t)clampf(w, -32767.0f, 32767.0f);
            echo_w++;
        }
        /* Symmetric stereo ping-pong cross-mix: matched L/R energy (0.00 dB L/R balance) */
        {
            f32 wl = tl * 0.68f + tr * 0.44f;
            f32 wr = tr * 0.68f + tl * 0.44f;
            l[n] += (echo_ol + wl) * 0.5f;
            r[n] += (echo_or + wr) * 0.5f;
            l[n + 1] += wl;
            r[n + 1] += wr;
            echo_ol = wl;
            echo_or = wr;
        }
    }

    /* 3. SPACE: 22.05 kHz Half-Rate Clouds/Dattorro Plate Reverb (~23.6 KB int16_t) */
    x = (f32)ip->fx[2] * 0.01f;
    wet = x > 0.0f ? x * (0.34f + 0.56f * x) : 0.0f;
    room = rev_freeze_on ? 0.996f : (x > 0.0f ? 0.54f + 0.39f * x : 0.54f);
    dry = 1.0f;
    if (sx_rl) {
        if (wet < 0.52f) {
            dry = wet * (1.0f / 0.52f);
            wet = 0.52f;
        }
        if (room < 0.80f && !rev_freeze_on)
            room = 0.80f;
    }
    if (x <= 0.0f && wet_s < 0.0005f && !sx_rl && !rev_freeze_on) {
        wet_s = 0.0f;
        if (rev_dirty) {
            uint16_t end = (uint16_t)(rev_clr_pos + 1024u);
            if (end > (uint16_t)PL_TOTAL) end = (uint16_t)PL_TOTAL;
            for (; rev_clr_pos < end; rev_clr_pos++)
                plate_buf[rev_clr_pos] = 0;
            if (rev_clr_pos >= (uint16_t)PL_TOTAL) {
                pl_lp_a = pl_lp_b = pl_ol = pl_or = 0.0f;
                pl_dc_a.x1 = pl_dc_a.y1 = pl_dc_b.x1 = pl_dc_b.y1 = 0.0f;
                pl_aa_in.s[0] = pl_aa_in.s[1] = 0.0f;
                pl_aa_l.s[0]  = pl_aa_l.s[1]  = 0.0f;
                pl_aa_r.s[0]  = pl_aa_r.s[1]  = 0.0f;
                rev_clr_pos = 0u;
                rev_dirty = 0u;
            }
        }
        return;
    }
    if (rev_clr_pos > 0u) {
        for (; rev_clr_pos < (uint16_t)PL_TOTAL; rev_clr_pos++)
            plate_buf[rev_clr_pos] = 0;
        pl_lp_a = pl_lp_b = pl_ol = pl_or = 0.0f;
        pl_dc_a.x1 = pl_dc_a.y1 = pl_dc_b.x1 = pl_dc_b.y1 = 0.0f;
        rev_clr_pos = 0u;
    }
    rev_dirty = 1u;

    {
        f32 ws = wet_s, rs = room_s;
        f32 damp = rev_freeze_on ? 0.92f : (0.72f - 0.14f * x); /* warm high-end plate decay */
        /* Scale send down 4x (~12.5 dB extra internal int16 tank headroom), make up cleanly at return */
        f32 in_gain = rev_freeze_on ? 0.0f : 0.10f;
        f32 dlfo_a = 0.57f / (SRf * 0.5f);
        f32 dlfo_b = 0.73f / (SRf * 0.5f);

        for (n = 0; n < CTRL; n += 2) {
            f32 in0, in1, aa0, aa1, mono, pd, diff, a_in, b_in, ya, yb, wl, wr;
            f32 mod_a, mod_b, tap_l, tap_r;

            ws += (wet - ws) * 0.004f;
            rs += (room - rs) * 0.004f;

            in0 = (l[n] + r[n]) * 0.5f * dry;
            in1 = (l[n + 1] + r[n + 1]) * 0.5f * dry;
            if (tap_m) {
                in0 += tap_m[n] * 0.5f * dry;
                in1 += tap_m[n + 1] * 0.5f * dry;
            }
            if (sx_rl) {
                in0 += (sx_rl[n] + sx_rr[n]) * 0.5f;
                in1 += (sx_rl[n + 1] + sx_rr[n + 1]) * 0.5f;
            }
            /* 2-pole Butterworth anti-alias filter BEFORE /2 decimation */
            aa0 = bq2_lp(&pl_aa_f, &pl_aa_in, in0 * in_gain);
            aa1 = bq2_lp(&pl_aa_f, &pl_aa_in, in1 * in_gain);
            mono = 0.5f * (aa0 + aa1);

            /* Pre-delay (~11.6 ms @ 22.05 kHz) + 4 Clouds/Dattorro input diffusers */
            pd = pl_dly(&plate_buf[PL_OFF_PD], &pl_i[0], PL_PD, mono);
            diff = pl_ap(&plate_buf[PL_OFF_AP0], &pl_i[1], PL_AP0, pd,   0.625f);
            diff = pl_ap(&plate_buf[PL_OFF_AP1], &pl_i[2], PL_AP1, diff, 0.625f);
            diff = pl_ap(&plate_buf[PL_OFF_AP2], &pl_i[3], PL_AP2, diff, 0.500f);
            diff = pl_ap(&plate_buf[PL_OFF_AP3], &pl_i[4], PL_AP3, diff, 0.500f);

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
            ya = pl_ap(&plate_buf[PL_OFF_DA2],     &pl_i[7], PL_DA2, ya * rs, 0.50f);
            (void)pl_dly(&plate_buf[PL_OFF_DL2],   &pl_i[8], PL_DL2, ya);

            /* Cross-coupled Tank Loop B */
            b_in = diff + pl_tap(&plate_buf[PL_OFF_DL2], pl_i[8], PL_DL2, PL_DL2 - 1u) * rs;
            yb = pl_ap_mod(&plate_buf[PL_OFF_DB1], &pl_i[9],  PL_DB1, b_in, -0.60f, mod_b);
            yb = pl_dly(&plate_buf[PL_OFF_DR1],    &pl_i[10], PL_DR1, yb);
            pl_lp_b += (yb - pl_lp_b) * damp;
            yb = dc_tick(&pl_dc_b, pl_lp_b, 0.994f);
            yb = pl_ap(&plate_buf[PL_OFF_DB2],     &pl_i[11], PL_DB2, yb * rs, 0.50f);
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
            l[n]     += bq2_lp(&pl_aa_f, &pl_aa_l, 0.5f * (pl_ol + wl));
            r[n]     += bq2_lp(&pl_aa_f, &pl_aa_r, 0.5f * (pl_or + wr));
            l[n + 1] += bq2_lp(&pl_aa_f, &pl_aa_l, wl);
            r[n + 1] += bq2_lp(&pl_aa_f, &pl_aa_r, wr);
            pl_ol = wl;
            pl_or = wr;
        }
        wet_s = ws;
        room_s = rs;
    }
}

/* ---- Dedicated Mono Techno RUMBLE (2 KB, /8 rate, always self-ducked, 42..135 Hz) ------ */
void fx_rumble_block(f32 *l, f32 *r, const f32 *kick_m, f32 amt, f32 tail, f32 sc_gain)
{
    int n;
    f32 tgt = clampf(amt, 0.0f, 1.0f);
    f32 tail_tgt = clampf(tail, 0.0f, 1.0f);
    f32 pk = 0.0f;
    if (tgt <= 0.0005f && rmb_amt_s <= 0.0005f) {
        rmb_amt_s = 0.0f;
        rmb_sc_s = 1.0f;
        rmb_lvl = 0.0f;
        if (rmb_dirty) {
            uint32_t i;
            for (i = 0; i < RMB_TOTAL; i++) rumble_buf[i] = 0;
            rmb_lp1.s[0] = rmb_lp1.s[1] = rmb_lp2.s[0] = rmb_lp2.s[1] = 0.0f;
            rmb_rec.s[0] = rmb_rec.s[1] = 0.0f;
            rmb_dc.x1 = rmb_dc.y1 = 0.0f;
            rmb_fb_lp = rmb_prev = rmb_cur = 0.0f;
            rmb_hp_s = rmb_out_lp = rmb_k_env = 0.0f;
            rmb_dirty = 0u;
        }
        return;
    }
    rmb_dirty = 1u;
    {
        f32 out_lp_k = onepole_k(1.0f / (H1_TAU * (75.0f + 60.0f * rmb_tail_s)), SRf);
        f32 hpk = rmb_hp_k > 0.0f ? rmb_hp_k : onepole_k(1.0f / (H1_TAU * 42.0f), SRf);
        f32 kka = rmb_k_ka > 0.0f ? rmb_k_ka : onepole_k(0.0005f, SRf);
        f32 kkr = rmb_k_kr > 0.0f ? rmb_k_kr : onepole_k(0.085f, SRf);
        for (n = 0; n < CTRL; n++) {
            f32 x = kick_m ? kick_m[n] : 0.0f;
            f32 ax = absf(x);
            f32 sub, interp, out, self_duck, ext_duck, g_tgt;
            rmb_amt_s  += (tgt      - rmb_amt_s)  * 0.004f;
            rmb_tail_s += (tail_tgt - rmb_tail_s) * 0.004f;
            /* Always self-duck rumble under the kick transient (even when sidechain MIX == 0%!) */
            rmb_k_env += (ax - rmb_k_env) * (ax > rmb_k_env ? kka : kkr);
            if (rmb_k_env < 1.0e-12f) rmb_k_env = 0.0f;
            self_duck = 1.0f / (1.0f + rmb_k_env * 6.5f);
            ext_duck = sc_g_valid ? sc_g_blk[n] : sc_gain;
            g_tgt = minf(self_duck, ext_duck);
            rmb_sc_s += (g_tgt - rmb_sc_s) * 0.15f;

            /* 4-pole 150 Hz LPF with 0.34x headroom -> 0 internal 16-bit clips in rumble_buf */
            sub = bq2_lp(&rmb_lp_f, &rmb_lp1, x * 0.34f);
            sub = bq2_lp(&rmb_lp_f, &rmb_lp2, sub);

            if ((rmb_dec & 7u) == 0u) {
                /* 5,515 Hz sub-rumble diffuser + tail-controlled feedback loop */
                f32 fb_g = 0.32f + 0.44f * rmb_tail_s;
                f32 d, y;
                d = pl_ap(&rumble_buf[0],                  &rmb_i[0], RMB_AP1, sub * 0.80f + rmb_fb_lp * fb_g, 0.56f);
                d = pl_ap(&rumble_buf[RMB_AP1],            &rmb_i[1], RMB_AP2, d, 0.52f);
                y = pl_dly(&rumble_buf[RMB_AP1 + RMB_AP2], &rmb_i[2], RMB_DLY, d);
                y = dc_tick(&rmb_dc, y, 0.985f);
                rmb_fb_lp += (y - rmb_fb_lp) * (0.28f + 0.24f * rmb_tail_s);
                rmb_prev = rmb_cur;
                rmb_cur = drv_diode(rmb_fb_lp * (1.10f + 0.45f * rmb_amt_s));
            }
            interp = rmb_prev + (rmb_cur - rmb_prev) * ((f32)(rmb_dec & 7u) * 0.125f);
            rmb_dec++;
            /* Band-limit pocket cleanly between 42 Hz HPF and 75..135 Hz LPF (zero mud!) */
            out = bq2_lp(&rmb_rec_f, &rmb_rec, interp);
            rmb_out_lp += (out - rmb_out_lp) * out_lp_k;
            out = rmb_out_lp;
            rmb_hp_s += (out - rmb_hp_s) * hpk;
            out = (out - rmb_hp_s) * rmb_amt_s * rmb_sc_s * 0.38f;
            if (absf(out) > pk) pk = absf(out);
            l[n] += out;
            r[n] += out;
        }
    }
    {
        f32 tgt_l = clampf(pk * 4.5f, 0.0f, 1.0f);
        rmb_lvl += (tgt_l - rmb_lvl) * (tgt_l > rmb_lvl ? 0.55f : 0.12f);
        if (rmb_lvl < 0.002f) rmb_lvl = 0.0f;
    }
}

/* ---- Shared Juno-106 BBD Stereo CHORUS Send (1 KB = 512 int16_t mono line, dual taps) -- */
void fx_chorus_block(const f32 *in_l, const f32 *in_r, f32 *out_l, f32 *out_r, f32 amt)
{
    f32 tgt = clampf(amt, 0.0f, 1.0f);
    int n;
    f32 rate_tgt, depth_tgt, mix, dry_g, isr = 1.0f / SRf;

    if (tgt <= 0.002f && ch_amt_s <= 0.002f) {
        ch_amt_s = 0.0f;
        for (n = 0; n < CTRL; n++) {
            out_l[n] += in_l[n];
            out_r[n] += in_r[n];
        }
        if (ch_dirty) {
            uint32_t i;
            for (i = 0; i < CH_N; i++) chorus_buf[i] = 0;
            ch_pre_l.s[0] = ch_pre_l.s[1] = 0.0f;
            ch_dirty = 0u;
        }
        return;
    }
    ch_dirty = 1u;

    /* Juno-106 Mode I (~0.51 Hz), Mode II (~0.86 Hz), Mode I+II (~9.75 Hz narrow); smoothed per-sample -> click-free */
    if (tgt < 0.38f) {
        rate_tgt = 0.51f;
        depth_tgt = 48.0f;       /* +/- 1.09 ms around 3.50 ms center */
    } else if (tgt < 0.74f) {
        rate_tgt = 0.86f;
        depth_tgt = 56.0f;       /* +/- 1.27 ms around 3.50 ms center */
    } else {
        rate_tgt = 9.75f;
        depth_tgt = 16.0f;       /* classic Juno I+II rotary/ensemble narrow sweep */
    }

    for (n = 0; n < CTRL; n++) {
        f32 xl = in_l[n], xr = in_r[n];
        f32 pm, tri, dl, dr, wl, wr;
        int32_t i0;
        f32 fr, a, b;

        ch_amt_s   += (tgt       - ch_amt_s)   * 0.004f;
        ch_depth_s += (depth_tgt - ch_depth_s) * 0.002f;
        ch_rate_s  += (rate_tgt  - ch_rate_s)  * 0.002f;
        mix = clampf(ch_amt_s * 0.55f, 0.0f, 0.50f);
        dry_g = 1.0f / (1.0f + 0.34f * mix);

        /* Authentic Juno-106 mono-summed BBD feed -> single 8 kHz pre-LPF + tape warmth -> 1x 512-sample line */
        pm = drv_tape(bq2_lp(&ch_pre_f, &ch_pre_l, 0.5f * (xl + xr)));
        chorus_buf[ch_w & (CH_N - 1u)] = pl_pack(pm);

        /* Inverted L/R triangle LFO taps around IDENTICAL 154-sample (3.50 ms) center delay -> 0.00 dB skew */
        ch_ph += ch_rate_s * isr;
        if (ch_ph >= 1.0f) ch_ph -= 1.0f;
        tri = ch_ph < 0.5f ? (4.0f * ch_ph - 1.0f) : (3.0f - 4.0f * ch_ph);
        dl = 154.0f + ch_depth_s * tri;
        dr = 154.0f - ch_depth_s * tri;

        /* Linear-interpolated L tap */
        i0 = ifloor(dl); fr = dl - (f32)i0;
        a = (f32)chorus_buf[(ch_w - (uint16_t)i0) & (CH_N - 1u)];
        b = (f32)chorus_buf[(ch_w - (uint16_t)i0 - 1u) & (CH_N - 1u)];
        wl = (a + (b - a) * fr) * (1.0f / 32768.0f);

        /* Linear-interpolated R tap */
        i0 = ifloor(dr); fr = dr - (f32)i0;
        a = (f32)chorus_buf[(ch_w - (uint16_t)i0) & (CH_N - 1u)];
        b = (f32)chorus_buf[(ch_w - (uint16_t)i0 - 1u) & (CH_N - 1u)];
        wr = (a + (b - a) * fr) * (1.0f / 32768.0f);

        ch_w = (uint16_t)((ch_w + 1u) & (CH_N - 1u));
        /* Authentic Juno-106 stereo BBD cross-blend: wide stereo image with minimal L/R comb tilt */
        {
            f32 cl = (wl * 0.78f - wr * 0.22f) * mix;
            f32 cr = (wr * 0.78f - wl * 0.22f) * mix;
            out_l[n] += xl * dry_g + cl;
            out_r[n] += xr * dry_g + cr;
        }
    }
}

/* ---- Master GLUE (Parallel RMS Comp + SC HPF + Unclipped Warmth) + Master DC Blocker --- */
void fx_glue_block(f32 *l, f32 *r, f32 amt, uint8_t hpf_idx)
{
    static const f32 HPF_HZ[5] = { 0.0f, 60.0f, 90.0f, 120.0f, 160.0f };
    f32 tgt = clampf(amt, 0.0f, 1.0f);
    f32 in_pk = 0.0f;
    uint8_t hi = hpf_idx <= 4u ? hpf_idx : 2u;
    int n;

    if (hi != glue_hpf_c) {
        glue_hpf_c = hi;
        glue_hp_k = hi > 0u ? onepole_k(1.0f / (H1_TAU * HPF_HZ[hi]), SRf) : 0.0f;
    }

    if (tgt > 0.0005f || glue_amt_s > 0.0005f) {
        f32 ka = glue_ka > 0.0f ? glue_ka : onepole_k(0.012f, SRf);
        f32 kr_fast = glue_kr_fast > 0.0f ? glue_kr_fast : onepole_k(0.055f, SRf);
        f32 kr_slow = glue_kr_slow > 0.0f ? glue_kr_slow : onepole_k(0.210f, SRf);
        f32 rms = glue_rms, gr = glue_gr;
        f32 hpl = glue_hp_l, hpr = glue_hp_r, hpk = glue_hp_k;
        for (n = 0; n < CTRL; n++) {
            f32 xl = l[n], xr = r[n];
            f32 dl = xl, dr = xr, p, am;
            f32 env, thr, slope, g_tgt, kr, mk, wl, wr, wk;
            am = maxf(absf(xl), absf(xr));
            if (am > in_pk) in_pk = am;
            if (hi > 0u) {
                hpl += (xl - hpl) * hpk; dl = xl - hpl;
                hpr += (xr - hpr) * hpk; dr = xr - hpr;
            }
            p = 0.5f * (dl * dl + dr * dr);
            glue_amt_s += (tgt - glue_amt_s) * 0.004f;
            /* Auto-release: loud sustained signal slows release smoothly for glue */
            kr = rms > 0.015f ? kr_slow : kr_fast;
            rms += (p - rms) * (p > rms ? ka : kr);
            if (rms < 1.0e-12f) rms = 0.0f;

            if ((n & 3) == 0) {
                env = sqrtfx(rms);
                /* P2-13: calibrated for real mix RMS (-12.4..-26 dBFS) so GLUE & SC HPF work on factory patterns */
                thr = 0.24f - 0.19f * glue_amt_s;
                slope = 0.50f + 0.25f * glue_amt_s;       /* 2:1 -> 4:1 ratio */
                g_tgt = (env > thr && thr > 0.01f) ? exp2fx(-slope * log2fx(env / thr)) : 1.0f;
                gr += (g_tgt - gr) * 0.14f;
            }
            /* Parallel dry/wet crossfade + GR-linked auto-makeup (zero blind volume boost when GR == 0 dB!) */
            mk = 1.0f + (1.0f - gr) * (0.48f + 0.34f * glue_amt_s);
            wk = 0.07f * glue_amt_s;
            wl = xl * gr * mk;
            wr = xr * gr * mk;
            wl = wl / (1.0f + wk * absf(wl));
            wr = wr / (1.0f + wk * absf(wr));
            l[n] = lerpf(xl, wl, glue_amt_s);
            r[n] = lerpf(xr, wr, glue_amt_s);
        }
        glue_hp_l = hpl;
        glue_hp_r = hpr;
        glue_rms = rms;
        glue_gr = gr;
        if (tgt <= 0.0f && glue_amt_s < 0.0005f) {
            glue_amt_s = 0.0f;
            glue_gr = 1.0f;
        }
    } else {
        for (n = 0; n < CTRL; n++) {
            f32 am = maxf(absf(l[n]), absf(r[n]));
            if (am > in_pk) in_pk = am;
        }
        glue_amt_s = 0.0f;
        glue_gr = 1.0f;
    }
    {
        f32 itgt = clampf(in_pk * 1.45f, 0.0f, 1.0f);
        glue_in_env += (itgt - glue_in_env) * (itgt > glue_in_env ? 0.55f : 0.10f);
        if (glue_in_env < 0.002f) glue_in_env = 0.0f;
    }

    /* Master DC blocker (~10 Hz, r = 0.9985) protects headphones & downstream limiter */
    for (n = 0; n < CTRL; n++) {
        l[n] = dc_tick(&master_dc_l, l[n], 0.9985f);
        r[n] = dc_tick(&master_dc_r, r[n], 0.9985f);
    }
}
