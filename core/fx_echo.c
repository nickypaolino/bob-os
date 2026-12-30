/* bobOS V08 — Dual-Engine Global Send Echo (core/fx_echo.c).
 *
 * Engine A (Modes 1..3): RE-201 Space Echo (Elixir tape spirit, pure-f32)
 *   1: RE-TAPE   — 1,114 ms mono tape delay, clean Repeat #1, warm loop saturation & wow/flutter, self-osc up to 115%
 *   2: RE-PP     — 557 ms/ch true hard-wide stereo ping-pong tape delay (synced up to 1/4 @ 120 BPM!)
 *   3: RE-MULTI  — 1,114 ms dual-head (1.0x + 0.667x) stereo dub tape echo
 *
 * Engine B (Modes 4..7): DigiTech Obscura Altered Delay (Clean Repeat #1 + gradual feedback-only DEG!)
 *   4: OBS-ANLG  — Warm dark BBD analog repeats (smooth per-pass rolloff & warm compander, zero digital crush)
 *   5: OBS-TAPE  — Warped vintage oxide tape (lush wow/flutter warble + warm asymmetric tape saturation)
 *   6: OBS-LOFI  — Disintegrating crunchy 8-bit / radio sample-and-hold dub delay
 *   7: OBS-REV   — Smooth dual-window Hann overlap-add reverse cloud
 *   + REPEAT HOLD (>75) with interactive TONE / DEG runaway throttle & envelope governor.
 *
 * Hardware architecture:
 *   - ONE shared 8192 x int16_t (16,384 B H1_POOL) ring buffer at /6 rate (7,352.94 Hz):
 *     1,114 ms mono (1/2 note @ 120 BPM), 557 ms/ch RE-PP (true synced 1/4 @ 120 BPM), 0 B extra SRAM, ~33% less CPU.
 *   - Full-range input (no hollow 200 Hz input cut) + gentle ~96 Hz 1-pole loop HPF + calibrated soft-limited bus.
 *   - Click-free 2.2 ms wet crossfade on every mode switch; Core-2 async job bit 26 with strict auto-sleep. */
#include "internal.h"
#include "dsp.h"

#define ECHO_N      8192u
#define ECHO_MASK   8191u
#define ECHO_H      4096u
#define ECHO_HMASK  4095u
#define ECHO_DIV    6u
#define ECHO_INV_D  (1.0f / 6.0f)
/* Balanced bus calibration: full headroom for multi-track SEQ sums AND single HOME notes with zero mud/clip */
#define ECHO_FEED   1.65f
#ifndef ECHO_RET
#define ECHO_RET    0.74f      /* a send at 50 lifts a part by 2 dB at most, at 100 by 5 (tools/loud) */
#endif

/* Shared .c1_text curves (once each in SRAM, zero Flash calls from Core 2) */
static __attribute__((noinline)) H1_RAM_DSP f32 ec_sat(f32 x)  { return softclip(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 ec_tanh(f32 x) { return tanh_fast(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 ec_sin(f32 x)  { return tsin(x); }
#define softclip  ec_sat
#define tanh_fast ec_tanh
#define tsin      ec_sin

static int16_t echo_buf[ECHO_N] H1_POOL;
f32 echo_in_l[CTRL], echo_in_r[CTRL];
uint8_t echo_fed;
static f32 echo_out_l[CTRL], echo_out_r[CTRL];

/* the way in: elliptic, 4th order, 3.0 kHz, 0.3 dB, 40 dB (textbook design); what is above the /6 rate's half would come back as other notes */
static const f32 EC_AA[10] H1_HOT = {
    0.332711024f, -0.483748544f, 0.332711024f, -1.688654784f, 0.876712688f,
    0.044620913f, -0.009970694f, 0.044620913f, -1.559247462f, 0.638518593f,
};
static f32 ec_aa_s[4];
static Svf ec_rc_f;
static Bq2 ec_rc_l, ec_rc_r;
static f32 ec_sr = H1_SR_HZ;
static f32 ec_flut_dph = 5.4f / (H1_SR_HZ * ECHO_INV_D);
static f32 ec_prev_l, ec_prev_r, ec_last_l, ec_last_r;
static f32 ec_hp_l, ec_hp_pl, ec_hp_r, ec_hp_pr;
static f32 ec_lp_l, ec_lp_r;
static f32 ec_cur_d = 2750.0f, ec_tgt_d = 2750.0f;
static f32 ec_fb, ec_tone, ec_wow, ec_lp_a, ec_drv, ec_inv_drv;
static f32 ec_wow_s, ec_wow_t, ec_flut_ph;
static f32 ec_lofi_hold, ec_loop_env, ec_xfade = 1.0f;
static f32 ec_bpm_c = -1.0f;
static uint32_t ec_pk0 = 0xFFFFFFFFu, ec_pk1 = 0xFFFFFFFFu;
static uint32_t ec_lcg = 0x13579BDFu;
static uint16_t ec_wp, ec_wow_cnt, ec_zeros, ec_clr_pos;
static uint16_t ec_rev_a, ec_rev_b;
static int32_t ec_rev_ph;
static uint8_t ec_dec, ec_lofi_acc;
/* STOP: with the sequencer stopped and no key down the repeats ring on, HOLD and OSC let go, and after EC_RING blocks they
 * fade to nothing by EC_GONE; the next key or PLAY starts afresh */
#define EC_RING 2758u                            /* 2 s */
#define EC_GONE 5515u                            /* 4 s */
#define EC_FADE (1.0f / 528.0f)                  /* a mode's change: 12 ms out, 12 ms in, S-shaped */
static uint16_t ec_idle_n;
static f32 ec_sg = 1.0f, ec_fb_s, ec_old_d, ec_tx = 1.0f;
static uint8_t ec_dip;
static uint8_t ec_mode, ec_want, ec_free, ec_fading, ec_clearing, ec_dirty, ec_asleep, ec_has;

static __attribute__((noinline)) H1_RAM_DSP void echo_clear_state(void)
{
    int i;
    for (i = 0; i < CTRL; i++) echo_out_l[i] = echo_out_r[i] = 0.0f;
    ec_aa_s[0] = ec_aa_s[1] = ec_aa_s[2] = ec_aa_s[3] = 0.0f;
    ec_rc_l.s[0] = ec_rc_l.s[1] = ec_rc_r.s[0] = ec_rc_r.s[1] = 0.0f;
    ec_prev_l = ec_prev_r = ec_last_l = ec_last_r = 0.0f;
    ec_hp_l = ec_hp_pl = ec_hp_r = ec_hp_pr = 0.0f;
    ec_lp_l = ec_lp_r = 0.0f;
    ec_lofi_hold = ec_loop_env = 0.0f;
    ec_lofi_acc = 0u;
    ec_dec = 0u;
    ec_wp = 0u;
    ec_rev_a = ec_rev_b = 0u;
    ec_rev_ph = 0;
    ec_zeros = 0u;
    ec_has = 0u;
}

H1_INL int16_t ec_pack(f32 x)
{
    if (!(x > -1.0f)) return x <= -1.0f ? -32767 : 0;
    if (x >= 1.0f) return 32767;
    return (int16_t)(x * 32767.0f);
}

/* 4-point Hermite read at (wp - delay) within echo_buf[off .. off + mask] */
static __attribute__((noinline)) H1_RAM_DSP f32 echo_rd4(uint32_t off, uint32_t mask, uint32_t wp, f32 delay)
{
    int32_t di = (int32_t)delay;
    f32 df = delay - (f32)di;
    uint32_t p1 = (wp - (uint32_t)di) & mask;
    const int16_t *b = &echo_buf[off];
    return hermite_i16(b[(p1 + 1u) & mask], b[p1], b[(p1 - 1u) & mask], b[(p1 - 2u) & mask], df);
}

SMALL void fx_echo_init(f32 sr)
{
    uint32_t i;
    f32 r = sr > 1000.0f ? sr : H1_SR_HZ;
    ec_sr = r;
    ec_flut_dph = 5.4f / (r * ECHO_INV_D);
    /* Crisp warm RE-201 tape bandwidth for /6 rate (Nyquist = 3,676 Hz): zero aliasing, full Repeat #1 */
    bq2_butter_set(&ec_rc_f, 3450.0f, r);
    for (i = 0; i < ECHO_N; i++) echo_buf[i] = 0;
    for (i = 0; i < CTRL; i++) echo_in_l[i] = echo_in_r[i] = 0.0f;
    echo_fed = 0u;
    H1_FAR(echo_clear_state)();
    ec_lcg = 0x13579BDFu;
    ec_wow_s = ec_wow_t = ec_flut_ph = 0.0f;
    ec_wow_cnt = 0u;
    ec_cur_d = ec_tgt_d = 2750.0f;
    ec_idle_n = 0u; ec_sg = ec_tx = 1.0f; ec_fb_s = 0.0f; ec_dip = 0u; ec_old_d = ec_cur_d;
    ec_xfade = 1.0f;
    ec_mode = ec_want = ec_free = ec_fading = ec_clearing = ec_dirty = 0u;
    ec_clr_pos = 0u;
    ec_bpm_c = -1.0f;
    ec_pk0 = ec_pk1 = 0xFFFFFFFFu;
    ec_asleep = 1u;
}

SMALL void fx_echo_panic(void)
{
    uint32_t i;
    for (i = 0; i < ECHO_N; i++) echo_buf[i] = 0;
    for (i = 0; i < CTRL; i++) echo_in_l[i] = echo_in_r[i] = 0.0f;
    echo_fed = 0u;
    H1_FAR(echo_clear_state)();
    ec_xfade = 1.0f;
    ec_fading = 0u;
    ec_clearing = 0u;
    ec_clr_pos = 0u;
    ec_dirty = 0u;
    ec_asleep = 1u;
}

/* before a block, on core 0. idle: the sequencer stands and no key is down */
SMALL void fx_echo_idle(int idle)
{
    if (!idle) ec_idle_n = 0u;
    else if (ec_idle_n < EC_GONE) ec_idle_n++;
}

SMALL int fx_echo_rings(void)
{
    return ec_has != 0u;
}

H1_RAM_DSP void fx_echo_open(void)
{
    int i;
    for (i = 0; i < CTRL; i++) echo_in_l[i] = echo_in_r[i] = 0.0f;
    echo_fed = 0u;
}

SMALL int fx_echo_ready(uint8_t mode, uint8_t is_free, uint8_t k0, uint8_t k1, uint8_t k2, uint8_t k3, f32 bpm)
{
    /* 7 synced dub note divisions: 1/16, 1/16D, 1/8, 1/8D, 1/4, 1/4D, 1/2 */
    static const f32 DIV_MULT[7] = { 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
    static const uint8_t COST[ECHO_NMODE] = { 0u, 3u, 4u, 3u, 3u, 3u, 3u, 3u };
    uint8_t m = mode < ECHO_NMODE ? mode : ECHO_OFF;
    uint8_t fr = is_free != 0u ? 1u : 0u;
    f32 b = bpm > 30.0f ? bpm : 120.0f;
    f32 echo_sr = ec_sr * ECHO_INV_D;
    int is_pp = (m == ECHO_RE_PP);
    f32 max_d = is_pp ? 4070.0f : 8150.0f;
    f32 tgt;

    ec_want = m;
    ec_free = fr;

    /* Compute target delay & tone/fb ONLY when knobs, mode or BPM change */
    if (m != ECHO_OFF) {
        uint32_t pk0 = (uint32_t)m | ((uint32_t)fr << 8) | ((uint32_t)k0 << 16) | ((uint32_t)k1 << 24);
        uint32_t pk1 = (uint32_t)k2 | ((uint32_t)k3 << 8);
        if (pk0 != ec_pk0 || pk1 != ec_pk1 || b != ec_bpm_c) {
            ec_pk0 = pk0;
            ec_pk1 = pk1;
            ec_bpm_c = b;
            if (!fr) {
                uint32_t idx = k0 >= 100u ? 6u : ((uint32_t)k0 * 7u) / 101u;
                tgt = (60.0f / b) * DIV_MULT[idx] * echo_sr;
            } else {
                f32 ms = 40.0f + (f32)imin((int)k0, 100) * (is_pp ? 5.16f : 10.72f);
                tgt = ms * 0.001f * echo_sr;
            }
            ec_tgt_d = clampf(tgt, 290.0f, max_d);
            ec_tone = (f32)imin((int)k2, 100) * 0.01f;
            ec_wow  = (f32)imin((int)k3, 100) * 0.01f;
            if (m < ECHO_OBS_ANLG) {
                ec_fb = (f32)imin((int)k1, 115) * 0.01f;
                /* Smooth per-pass LP tone curve @ 7.35 kHz (TONE=66 bright crisp, TONE=20 warm dark dub) */
                ec_lp_a = 0.16f + ec_tone * 0.82f;
                ec_drv = 1.0f + ec_wow * 1.9f;
                ec_inv_drv = 1.0f / ec_drv;
            } else {
                int rep = imin((int)k1, 100);
                ec_fb = (rep <= 75)
                    ? (f32)rep * (0.85f / 75.0f)
                    : clampf(0.965f + (f32)(rep - 75) * (0.055f / 25.0f) + (ec_tone - 0.5f) * 0.065f - ec_wow * 0.075f,
                             0.86f, 1.06f);
                ec_lp_a = 0.16f + ec_tone * 0.82f;
                ec_drv = 1.0f;
                ec_inv_drv = 1.0f;
            }
        }
    }

    if (ec_clearing) return 1;
    if (m == ec_mode && !ec_dip) ec_fading = 0u; /* (the same mode again before the fade was done) */
    if (ec_idle_n >= EC_GONE && ec_mode != ECHO_OFF && !ec_asleep && m == ec_mode) {   /* faded out: empty it and sleep */
        ec_clearing = 1u;
        ec_clr_pos = 0u;
        ec_has = 0u;
        return 1;
    }
    if (ec_mode == ECHO_OBS_REV && m == ec_mode && !ec_asleep && ec_cur_d != ec_tgt_d) ec_dip = ec_fading = 1u;

    /* Click-free mode transition: fade wet tail smoothly to 0 over ~2.2 ms before switching/clearing! */
    if (m != ec_mode) {
        if (!ec_asleep && ec_has && ec_xfade > 0.001f) {
            ec_fading = 1u;
            return (int)COST[ec_mode < ECHO_NMODE ? ec_mode : 1u];
        }
        ec_fading = 0u;
        if (ec_dirty) {
            ec_clearing = 1u;
            ec_clr_pos = 0u;
            ec_has = 0u;
            return 1;
        }
        ec_mode = m;
        ec_cur_d = ec_tgt_d;
        ec_xfade = 0.0f;
        if (m == ECHO_OFF) {
            ec_has = 0u;
            ec_asleep = 1u;
            return 0;
        }
    }

    if (ec_mode == ECHO_OFF) {
        ec_has = 0u;
        ec_asleep = 1u;
        return 0;
    }

    if (echo_fed && ec_asleep && ec_idle_n < EC_GONE) {
        f32 pk = 0.0f;
        int i;
        for (i = 0; i < CTRL; i++) {
            f32 ax = maxf(absf(echo_in_l[i]), absf(echo_in_r[i]));
            if (ax > pk) pk = ax;
        }
        if (pk > 1.0e-6f) {
            ec_asleep = 0u;
            ec_zeros = 0u;
            ec_sg = 1.0f;
            ec_fb_s = ec_fb;
            ec_tx = 1.0f;
            ec_dip = ec_fading = 0u;
            ec_cur_d = ec_old_d = ec_tgt_d;
            ec_xfade = 0.0f;
        }
    }

    if (ec_asleep) {
        ec_cur_d = ec_tgt_d;
        ec_has = 0u;
        return 0;
    }

    ec_dirty = 1u;
    return (int)COST[ec_mode];
}

H1_RAM_DSP void fx_echo_job(void)
{
    int n;
    f32 pk = 0.0f;
    uint8_t m = ec_mode;
    const f32 fb_max = ec_idle_n ? 0.80f : 2.0f; /* (REP 70 to 80: it dies by itself) */
    const f32 fb_to = ec_fb < fb_max ? ec_fb : fb_max;

    if (ec_clearing) {
        uint32_t i = ec_clr_pos, e = i + 2048u;
        if (e > ECHO_N) e = ECHO_N;
        for (; i < e; i++) echo_buf[i] = 0;
        ec_clr_pos = (uint16_t)i;
        if (i >= ECHO_N) {
            ec_clearing = 0u;
            ec_clr_pos = 0u;
            ec_dirty = 0u;
            echo_clear_state();
            ec_mode = ec_want;
            ec_cur_d = ec_old_d = ec_tgt_d;
            ec_tx = ec_sg = 1.0f;
            ec_fb_s = ec_fb;
            ec_dip = ec_fading = 0u;
            ec_xfade = 0.0f;
            ec_asleep = (ec_mode == ECHO_OFF || !echo_fed || ec_idle_n >= EC_GONE) ? 1u : 0u;
        }
        ec_has = 0u;
        return;
    }

    for (n = 0; n < CTRL; n++) {
        f32 in_m, fL, uL, uR, oL, oR;
        /* Full-range input with gentle multi-track soft-guard -> 3.0 kHz elliptic low pass (SEQ == HOME!) */
        in_m = 0.5f * (echo_in_l[n] + echo_in_r[n]) * ECHO_FEED;
        in_m = softclip(in_m * 0.85f) * (1.0f / 0.85f);
        {
            const f32 *q = EC_AA;
            const f32 y = q[0] * in_m + ec_aa_s[0];
            ec_aa_s[0] = q[1] * in_m - q[3] * y + ec_aa_s[1];
            ec_aa_s[1] = q[2] * in_m - q[4] * y;
            fL = q[5] * y + ec_aa_s[2];
            ec_aa_s[2] = q[6] * y - q[8] * fL + ec_aa_s[3];
            ec_aa_s[3] = q[7] * y - q[9] * fL;
            if (absf(ec_aa_s[0]) + absf(ec_aa_s[2]) < 1.0e-12f) ec_aa_s[0] = ec_aa_s[1] = ec_aa_s[2] = ec_aa_s[3] = 0.0f;
        }

        if (ec_dec == 0u) {
            f32 flut;
            ec_prev_l = ec_last_l;
            ec_prev_r = ec_last_r;
            if (ec_fb_s != fb_to) {              /* REP and STOP glide, 45 ms */
                ec_fb_s += (fb_to - ec_fb_s) * 0.003f;
                if (absf(fb_to - ec_fb_s) < 1.0e-4f) ec_fb_s = fb_to;
            }

            /* Smooth analog wow & flutter @ /6 (7,352.94 Hz) */
            if (++ec_wow_cnt >= 1397u) {
                ec_wow_cnt = 0u;
                ec_lcg = ec_lcg * 1664525u + 1013904223u;
                ec_wow_t = (f32)(ec_lcg >> 8) * (1.0f / 8388608.0f) - 1.0f;
            }
            ec_wow_s += (ec_wow_t - ec_wow_s) * 0.0026f;
            ec_flut_ph += ec_flut_dph;
            if (ec_flut_ph >= 1.0f) ec_flut_ph -= 1.0f;
            flut = tsin(ec_flut_ph);

            if (m < ECHO_OBS_ANLG) {
                /* ---- Engine A: RE-201 Space Echo ---- */
                f32 mod = (ec_wow_s * 12.0f + flut * 2.4f) * ec_wow;
                ec_cur_d += (ec_tgt_d - ec_cur_d) * 0.0018f;

                if (m == ECHO_RE_PP) {
                    /* Clean full-bodied hard-wide L <-> R ping-pong: Repeat #1 clean, loop HPF/LP/sat on feedback! */
                    uint32_t wpH = ec_wp & ECHO_HMASK;
                    f32 rL = echo_rd4(0u,     ECHO_HMASK, wpH, clampf(ec_cur_d + mod,        24.0f, 4088.0f));
                    f32 rR = echo_rd4(ECHO_H, ECHO_HMASK, wpH, clampf(ec_cur_d - mod * 0.7f, 24.0f, 4088.0f));
                    f32 hL = 0.918f * (ec_hp_l + rL - ec_hp_pl);
                    f32 hR = 0.918f * (ec_hp_r + rR - ec_hp_pr);
                    int16_t pL, pR;
                    ec_hp_pl = rL; ec_hp_l = absf(hL) < 1.0e-12f ? 0.0f : hL;
                    ec_hp_pr = rR; ec_hp_r = absf(hR) < 1.0e-12f ? 0.0f : hR;
                    ec_lp_l += (ec_hp_l - ec_lp_l) * ec_lp_a;
                    ec_lp_r += (ec_hp_r - ec_lp_r) * ec_lp_a;
                    if (absf(ec_lp_l) < 1.0e-12f) ec_lp_l = 0.0f;
                    if (absf(ec_lp_r) < 1.0e-12f) ec_lp_r = 0.0f;
                    pL = ec_pack(tanh_fast((fL + ec_lp_r * ec_fb_s) * ec_drv) * ec_inv_drv);
                    pR = ec_pack(tanh_fast((ec_lp_l * ec_fb_s) * ec_drv) * ec_inv_drv);
                    echo_buf[wpH] = pL;
                    echo_buf[ECHO_H + wpH] = pR;
                    if ((pL | pR) != 0) ec_zeros = 0u;
                    else if (ec_zeros < ECHO_H) ec_zeros++;
                    ec_wp = (uint16_t)((ec_wp + 1u) & ECHO_MASK);
                    /* Output clean Repeat #1 + gentle tone (no sub-gutting on first bounce!) */
                    ec_last_l = rL * 1.38f;
                    ec_last_r = rR * 1.38f;
                } else {
                    f32 d1 = clampf(ec_cur_d + mod, 24.0f, 8184.0f);
                    f32 t1 = echo_rd4(0u, ECHO_MASK, ec_wp, d1);
                    f32 t2 = (m == ECHO_RE_MULTI) ? echo_rd4(0u, ECHO_MASK, ec_wp, clampf(d1 * 0.667f, 24.0f, 8184.0f)) : 0.0f;
                    f32 fbSrc = (m == ECHO_RE_MULTI) ? (t1 * 0.72f + t2 * 0.34f) : t1;
                    f32 hL = 0.918f * (ec_hp_l + fbSrc - ec_hp_pl);
                    int16_t pL;
                    ec_hp_pl = fbSrc; ec_hp_l = absf(hL) < 1.0e-12f ? 0.0f : hL;
                    ec_lp_l += (ec_hp_l - ec_lp_l) * ec_lp_a;
                    if (absf(ec_lp_l) < 1.0e-12f) ec_lp_l = 0.0f;
                    pL = ec_pack(tanh_fast((fL + ec_lp_l * ec_fb_s) * ec_drv) * ec_inv_drv);
                    echo_buf[ec_wp] = pL;
                    if (pL != 0) ec_zeros = 0u;
                    else if (ec_zeros < ECHO_N) ec_zeros++;
                    ec_wp = (uint16_t)((ec_wp + 1u) & ECHO_MASK);
                    if (m == ECHO_RE_MULTI) {
                        ec_last_l = t1 * 1.18f + t2 * 0.20f;
                        ec_last_r = t1 * 0.20f + t2 * 1.18f;
                    } else {
                        ec_last_l = t1;
                        ec_last_r = t1;
                    }
                }
            } else {
                /* ---- Engine B: DigiTech Obscura (Clean Repeat #1 + Gradual Feedback-Only DEG!) ---- */
                f32 deg = ec_wow;
                f32 tap, hL, fbSig, absL, autoC;
                int16_t pB;

                if (m == ECHO_OBS_REV) {}        /* (its windows change while it is faded out) */
                else if (!ec_free) {             /* a new division: from the old tap to the new in 15 ms */
                    if (ec_tx >= 1.0f && ec_cur_d != ec_tgt_d) { ec_old_d = ec_cur_d; ec_cur_d = ec_tgt_d; ec_tx = 0.0f; }
                } else        ec_cur_d += (ec_tgt_d - ec_cur_d) * 0.0024f;

                if (m == ECHO_OBS_REV) {
                    int32_t wLen = iclamp((int32_t)ec_cur_d, 290, 8128);
                    int32_t half = wLen >> 1;
                    int32_t prev = ec_rev_ph;
                    int32_t pA, pB_idx;
                    f32 invW, wA, wB, sA, sB;
                    if (++ec_rev_ph >= wLen) { ec_rev_ph = 0; ec_rev_a = ec_wp; }
                    if (prev < half && ec_rev_ph >= half) ec_rev_b = ec_wp;
                    pA = ec_rev_ph;
                    pB_idx = pA + half;
                    if (pB_idx >= wLen) pB_idx -= wLen;
                    invW = 1.0f / (f32)wLen;
                    wA = 0.5f - 0.5f * tsin((f32)pA * invW + 0.25f);
                    wB = 0.5f - 0.5f * tsin((f32)pB_idx * invW + 0.25f);
                    sA = (f32)echo_buf[(ec_rev_a - (uint32_t)pA) & ECHO_MASK]     * (1.0f / 32768.0f);
                    sB = (f32)echo_buf[(ec_rev_b - (uint32_t)pB_idx) & ECHO_MASK] * (1.0f / 32768.0f);
                    tap = sA * wA + sB * wB;
                } else {
                    f32 mod = 0.0f;
                    if (m == ECHO_OBS_TAPE)      mod = (ec_wow_s * 18.0f + flut * 4.5f) * (0.14f + deg * 0.95f);
                    else if (m == ECHO_OBS_ANLG) mod = (ec_wow_s * 2.5f  + flut * 0.8f) * (0.06f + deg * 0.35f);
                    else                         mod = ec_wow_s * 2.0f * deg;
                    tap = echo_rd4(0u, ECHO_MASK, ec_wp, clampf(ec_cur_d + mod, 24.0f, 8184.0f));
                    if (ec_tx < 1.0f) {
                        const f32 o = echo_rd4(0u, ECHO_MASK, ec_wp, clampf(ec_old_d + mod, 24.0f, 8184.0f));
                        tap = o + (tap - o) * (ec_tx * ec_tx * (3.0f - 2.0f * ec_tx));
                        ec_tx += 1.0f / 110.0f;
                    }
                }

                /* Output Repeat #1 CLEAN from tap (zero destructive degradation on first repeat!) */
                ec_last_l = clampf(tap, -0.95f, 0.95f);
                ec_last_r = clampf(tap * 0.94f + ec_lp_l * 0.06f, -0.95f, 0.95f);

                /* Progressive feedback-only aging: repeats #2, #3, #4... slowly degrade per pass! */
                {
                    f32 hp_c = (m == ECHO_OBS_LOFI) ? (0.86f - deg * 0.08f) : 0.918f;
                    f32 lp_c = ec_lp_a;
                    hL = hp_c * (ec_hp_l + tap - ec_hp_pl);
                    ec_hp_pl = tap; ec_hp_l = absf(hL) < 1.0e-12f ? 0.0f : hL;

                    if (m == ECHO_OBS_ANLG) {
                        /* Warm dark BBD analog: progressively darker & silkier per repeat, ZERO bitcrush! */
                        f32 ad = 1.0f + deg * 1.15f;
                        lp_c = clampf(ec_lp_a * (1.0f - deg * 0.55f), 0.08f, 0.94f);
                        ec_lp_l += (ec_hp_l - ec_lp_l) * lp_c;
                        fbSig = softclip(ec_lp_l * ad) / ad;
                    } else if (m == ECHO_OBS_TAPE) {
                        /* Warped vintage oxide tape: warm tape saturation + organic pitch warble + faint hiss */
                        f32 td = 1.0f + deg * 1.65f;
                        f32 hiss;
                        ec_lcg = ec_lcg * 1664525u + 1013904223u;
                        hiss = ((f32)(ec_lcg >> 8) * (1.0f / 8388608.0f) - 1.0f) * 0.0035f * deg * minf(ec_loop_env * 40.0f, 1.0f);   /* (it goes with the sound) */
                        lp_c = clampf(ec_lp_a * (1.0f - deg * 0.36f), 0.12f, 0.96f);
                        ec_lp_l += (ec_hp_l - ec_lp_l) * lp_c;
                        fbSig = tanh_fast((ec_lp_l + hiss) * td) / td;
                    } else if (m == ECHO_OBS_LOFI) {
                        /* Crunchy disintegrating radio / 8-bit S&H: unmistakable vs smooth OTAP! */
                        int step = 1 + (int)(deg * 6.5f);
                        ec_lp_l += (ec_hp_l - ec_lp_l) * clampf(ec_lp_a * (1.0f - deg * 0.25f), 0.18f, 0.96f);
                        if (++ec_lofi_acc >= step) {
                            f32 lvls = exp2fx(maxf(2.8f, 6.8f - deg * 3.8f));
                            f32 ld = 1.15f + deg * 2.4f;
                            ec_lofi_acc = 0u;
                            ec_lofi_hold = (f32)ifloor((softclip(ec_lp_l * ld) / ld) * lvls + 0.5f) / lvls;
                        }
                        fbSig = lerpf(ec_lp_l, ec_lofi_hold, 0.20f + deg * 0.78f);
                    } else {
                        /* OBS-REV: clean warm reverse cloud */
                        f32 rd = 1.0f + deg * 1.35f;
                        ec_lp_l += (ec_hp_l - ec_lp_l) * lp_c;
                        fbSig = softclip(ec_lp_l * rd) / rd;
                    }
                    if (absf(ec_lp_l) < 1.0e-12f) ec_lp_l = 0.0f;
                }

                /* Envelope governor (keeps REPEAT HOLD smooth & musical without blowing up) */
                absL = absf(fbSig);
                ec_loop_env += (absL - ec_loop_env) * (absL > ec_loop_env ? 0.022f : 0.0012f);
                if (ec_loop_env < 1.0e-12f) ec_loop_env = 0.0f;
                autoC = ec_loop_env > 0.36f ? (0.36f / ec_loop_env) : 1.0f;
                pB = ec_pack(softclip((fL + fbSig * ec_fb_s * (0.45f + 0.55f * autoC)) * 1.20f) * (1.0f / 1.20f));
                echo_buf[ec_wp] = pB;
                if (pB != 0) ec_zeros = 0u;
                else if (ec_zeros < ECHO_N) ec_zeros++;
                ec_wp = (uint16_t)((ec_wp + 1u) & ECHO_MASK);
            }
        }

        /* Linear upsample from /6 -> 44.1 kHz + 3,450 Hz Butterworth reconstruction + smooth 2.2 ms mode xfade */
        {
            f32 frac = (f32)ec_dec * ECHO_INV_D, xg;
            ec_dec = (ec_dec + 1u >= ECHO_DIV) ? 0u : (uint8_t)(ec_dec + 1u);
            xg = 1.0f;
            if (ec_fading) {
                ec_xfade = maxf(ec_xfade - EC_FADE, 0.0f);
                if (ec_dip && ec_xfade <= 0.0f) { ec_cur_d = ec_tgt_d; ec_dip = ec_fading = 0u; }
                xg = ec_xfade * ec_xfade * (3.0f - 2.0f * ec_xfade);
            } else if (ec_xfade < 1.0f) {
                ec_xfade = minf(ec_xfade + EC_FADE, 1.0f);
                xg = ec_xfade * ec_xfade * (3.0f - 2.0f * ec_xfade);
            }
            uL = ec_prev_l + (ec_last_l - ec_prev_l) * frac;
            oL = bq2_lp(&ec_rc_f, &ec_rc_l, uL) * ECHO_RET * xg;
            if (m == ECHO_RE_TAPE) {
                oR = oL;
            } else {
                uR = ec_prev_r + (ec_last_r - ec_prev_r) * frac;
                oR = bq2_lp(&ec_rc_f, &ec_rc_r, uR) * ECHO_RET * xg;
            }
            echo_out_l[n] = oL;
            echo_out_r[n] = oR;
        }
    }

    if (ec_idle_n > EC_RING || ec_sg < 1.0f) {   /* STOP's fade, and back if a key comes before it is done */
        const f32 t = ec_idle_n > EC_RING ? (f32)(EC_GONE - ec_idle_n) * (1.0f / (f32)(EC_GONE - EC_RING)) : 1.0f;
        const f32 to = ec_idle_n > EC_RING ? minf(t * t * (3.0f - 2.0f * t), ec_sg + 0.05f) : minf(ec_sg + 0.05f, 1.0f);
        const f32 dg = (to - ec_sg) * (1.0f / (f32)CTRL);
        for (n = 0; n < CTRL; n++) { ec_sg += dg; echo_out_l[n] *= ec_sg; echo_out_r[n] *= ec_sg; }
        ec_sg = to;
    }
    ec_has = 1u;
    if (!ec_fading) {
        uint16_t zlim = (m == ECHO_RE_PP) ? ECHO_H : ECHO_N;
        if (!echo_fed && ec_zeros >= zlim)       /* (only then does it matter how loud the block was) */
            for (n = 0; n < CTRL; n++) pk = maxf(pk, maxf(absf(echo_out_l[n]), absf(echo_out_r[n])));
        if (!echo_fed && ec_zeros >= zlim && pk < 1.0e-6f) {
            echo_clear_state();
            ec_asleep = 1u;
        }
    }
}

H1_RAM_DSP void fx_echo_mix(f32 *L, f32 *R)
{
    int n;
    if (!ec_has) return;
    for (n = 0; n < CTRL; n++) {
        L[n] += echo_out_l[n];
        R[n] += echo_out_r[n];
    }
}
