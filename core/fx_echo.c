/* bobOS V08 — Dual-Engine Global Send Echo (core/fx_echo.c).
 *
 * Engine A (Modes 1..3): RE-201 Space Echo (Elixir tape spirit, native pure-f32 — zero third_party static drag)
 *   1: RE-TAPE   — 743 ms mono tape delay, cubic tape saturation, wow/flutter, self-osc up to 115%
 *   2: RE-PP     — 371 ms/ch cross-fed stereo ping-pong tape delay
 *   3: RE-MULTI  — 743 ms dual-head (1.0x + 0.667x) stereo dub tape echo
 *
 * Engine B (Modes 4..7): DigiTech Obscura Altered Delay
 *   4: OBS-ANLG  — BBD clock grit & warm companded analog repeats
 *   5: OBS-TAPE  — Warped oxide tape with heavy flutter & soft saturation
 *   6: OBS-LOFI  — 8-bit sample-and-hold disintegrating dub delay
 *   7: OBS-REV   — Dual-window Hann overlap-add reverse cloud
 *   + REPEAT HOLD (>75) with interactive TONE / DEGRADE runaway throttle & envelope governor.
 *
 * Hardware architecture:
 *   - ONE shared 8192 x int16_t (16,384 B H1_POOL) ring buffer at /4 rate (11,029.412 Hz).
 *   - Zero-copy echo_in_l/r[CTRL] parallel track send bus (cleared by fx_echo_open() before voice_out()).
 *   - +12 dB bus calibration (ECHO_FEED = 4.0f, ECHO_RET = 0.80f / ECHO_FEED) matches audition HTML 1:1.
 *   - Core-2 async job bit 26, strict auto-sleep (0% CPU when OFF or silent), compiled at -Os. */
#include "internal.h"
#include "dsp.h"

#define ECHO_N      8192u
#define ECHO_MASK   8191u
#define ECHO_H      4096u
#define ECHO_HMASK  4095u
/* Calibrated 1:1 to BOBOS_ECHO_AB_AUDITION_V08.html AFTER the 200 Hz input Low Cut:
 * Post-HPF single BOB STAB @ send=65% -> ~0.29 (matches HTML ~0.30); post-HPF MOOG BASS -> ~0.25 (zero clip/mud!);
 * ECHO_RET = 2.00 / ECHO_FEED restores lush HTML dub wet presence after stripping <200 Hz sub energy. */
#define ECHO_FEED   3.2f
#define ECHO_RET    (2.00f / ECHO_FEED)

/* the two curves and the sine it uses in many places, once each (they run at a quarter of the rate) */
static __attribute__((noinline)) H1_RAM_DSP f32 ec_sat(f32 x) { return softclip(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 ec_tanh(f32 x) { return tanh_fast(x); }
static __attribute__((noinline)) H1_RAM_DSP f32 ec_sin(f32 x) { return tsin(x); }
#define softclip ec_sat
#define tanh_fast ec_tanh
#define tsin ec_sin

static int16_t echo_buf[ECHO_N] H1_POOL;
f32 echo_in_l[CTRL], echo_in_r[CTRL];
uint8_t echo_fed;
static f32 echo_out_l[CTRL], echo_out_r[CTRL];

static Svf ec_hp_f, ec_aa_f, ec_rc_f;
static Bq2 ec_hpi, ec_aa_l, ec_rc_l, ec_rc_r;
static f32 ec_sr = H1_SR_HZ;
static f32 ec_flut_dph = 6.0f / (H1_SR_HZ * 0.25f);
static f32 ec_prev_l, ec_prev_r, ec_last_l, ec_last_r;
static f32 ec_hp_l, ec_hp_pl, ec_hp_r, ec_hp_pr;
static f32 ec_lp_l, ec_lp_r;
static f32 ec_cur_d = 2400.0f, ec_tgt_d = 2400.0f;
static f32 ec_fb, ec_tone, ec_wow, ec_lp_a, ec_drv, ec_inv_drv;
static f32 ec_wow_s, ec_wow_t, ec_flut_ph, ec_anlg_ph;
static f32 ec_lofi_hold, ec_loop_env;
static f32 ec_bpm_c = -1.0f;
static uint32_t ec_pk0 = 0xFFFFFFFFu, ec_pk1 = 0xFFFFFFFFu;
static uint32_t ec_lcg = 0x13579BDFu;
static uint16_t ec_wp, ec_wow_cnt, ec_zeros, ec_clr_pos;
static uint16_t ec_rev_a, ec_rev_b;
static int32_t ec_rev_ph;
static uint8_t ec_dec, ec_lofi_acc;
static uint8_t ec_mode, ec_want, ec_free, ec_clearing, ec_dirty, ec_asleep, ec_has;

static __attribute__((noinline)) H1_RAM_DSP void echo_clear_state(void)
{
    int i;
    for (i = 0; i < CTRL; i++) echo_out_l[i] = echo_out_r[i] = 0.0f;
    ec_hpi.s[0] = ec_hpi.s[1] = 0.0f;
    ec_aa_l.s[0] = ec_aa_l.s[1] = 0.0f;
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
    f32 y0 = (f32)b[(p1 + 1u) & mask] * (1.0f / 32768.0f);
    f32 y1 = (f32)b[p1]               * (1.0f / 32768.0f);
    f32 y2 = (f32)b[(p1 - 1u) & mask] * (1.0f / 32768.0f);
    f32 y3 = (f32)b[(p1 - 2u) & mask] * (1.0f / 32768.0f);
    return hermite4(y0, y1, y2, y3, df);
}

SMALL void fx_echo_init(f32 sr)
{
    uint32_t i;
    f32 r = sr > 1000.0f ? sr : H1_SR_HZ;
    ec_sr = r;
    ec_flut_dph = 6.0f / (r * 0.25f);
    bq2_butter_set(&ec_hp_f, 200.0f, r);         /* 200 Hz 2-pole input Low Cut: keeps basses tight & zero-mud! */
    bq2_butter_set(&ec_aa_f, 5000.0f, r);        /* crisp 5.0/5.2 kHz anti-alias & reconstruct (<5.515 kHz Nyquist) */
    bq2_butter_set(&ec_rc_f, 5200.0f, r);
    for (i = 0; i < ECHO_N; i++) echo_buf[i] = 0;
    for (i = 0; i < CTRL; i++) echo_in_l[i] = echo_in_r[i] = 0.0f;
    echo_fed = 0u;
    H1_FAR(echo_clear_state)();
    ec_lcg = 0x13579BDFu;
    ec_wow_s = ec_wow_t = ec_flut_ph = ec_anlg_ph = 0.0f;
    ec_wow_cnt = 0u;
    ec_cur_d = ec_tgt_d = 2400.0f;
    ec_mode = ec_want = ec_free = ec_clearing = ec_dirty = 0u;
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
    ec_clearing = 0u;
    ec_clr_pos = 0u;
    ec_dirty = 0u;
    ec_asleep = 1u;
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
    static const f32 DIV_MULT[6] = { 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f };
    static const uint8_t COST[ECHO_NMODE] = { 0u, 4u, 5u, 4u, 4u, 4u, 4u, 4u };
    uint8_t m = mode < ECHO_NMODE ? mode : ECHO_OFF;
    uint8_t fr = is_free != 0u ? 1u : 0u;
    f32 b = bpm > 30.0f ? bpm : 120.0f;
    f32 echo_sr = ec_sr * 0.25f;
    int is_pp = (m == ECHO_RE_PP);
    f32 max_d = is_pp ? 4040.0f : 8100.0f;
    f32 tgt;

    ec_want = m;
    ec_free = fr;

    /* Compute target delay & tone/fb ONLY when knobs, mode or BPM change (saves Flash fdiv.s every block!) */
    if (m != ECHO_OFF) {
        uint32_t pk0 = (uint32_t)m | ((uint32_t)fr << 8) | ((uint32_t)k0 << 16) | ((uint32_t)k1 << 24);
        uint32_t pk1 = (uint32_t)k2 | ((uint32_t)k3 << 8);
        if (pk0 != ec_pk0 || pk1 != ec_pk1 || b != ec_bpm_c) {
            ec_pk0 = pk0;
            ec_pk1 = pk1;
            ec_bpm_c = b;
            if (!fr) {
                uint32_t idx = k0 >= 100u ? 5u : ((uint32_t)k0 * 6u) / 100u;
                tgt = (60.0f / b) * DIV_MULT[idx] * echo_sr;
            } else {
                f32 ms = 40.0f + (f32)imin((int)k0, 100) * (is_pp ? 3.31f : 7.03f);
                tgt = ms * 0.001f * echo_sr;
            }
            ec_tgt_d = clampf(tgt, 440.0f, max_d);
            ec_tone = (f32)imin((int)k2, 100) * 0.01f;
            ec_wow  = (f32)imin((int)k3, 100) * 0.01f;
            if (m < ECHO_OBS_ANLG) {
                ec_fb = (f32)imin((int)k1, 115) * 0.01f;
                /* Open crisp tone curve: TONE=66 -> ~3.4 kHz bright like HTML, TONE=20 -> classic warm dark dub */
                ec_lp_a = 0.14f + ec_tone * 0.84f;
                ec_drv = 1.0f + ec_wow * 2.3f;
                ec_inv_drv = 1.0f / ec_drv;
            } else {
                int rep = imin((int)k1, 100);
                ec_fb = (rep <= 75)
                    ? (f32)rep * (0.85f / 75.0f)
                    : clampf(0.965f + (f32)(rep - 75) * (0.055f / 25.0f) + (ec_tone - 0.5f) * 0.065f - ec_wow * 0.075f,
                             0.86f, 1.06f);
                ec_lp_a = 0.12f + ec_tone * 0.86f;
                ec_drv = 1.0f;
                ec_inv_drv = 1.0f;
            }
        }
    }

    /* Incremental clear in progress */
    if (ec_clearing) return 1;

    /* Detect topology/engine switches or OFF requiring clean ring flush */
    if (m != ec_mode) {
        int need_clr = ec_dirty && (m == ECHO_OFF ||
                                    (ec_mode == ECHO_RE_PP) != (m == ECHO_RE_PP) ||
                                    (ec_mode >= ECHO_OBS_ANLG) != (m >= ECHO_OBS_ANLG) ||
                                    m == ECHO_OBS_REV || ec_mode == ECHO_OBS_REV);
        if (need_clr) {
            ec_clearing = 1u;
            ec_clr_pos = 0u;
            ec_has = 0u;
            return 1;
        }
        ec_mode = m;
        if (ec_asleep && m != ECHO_OFF) ec_cur_d = ec_tgt_d;
    }

    if (ec_mode == ECHO_OFF) {
        ec_has = 0u;
        ec_asleep = 1u;
        return 0;
    }

    if (echo_fed && ec_asleep) {
        f32 pk = 0.0f;
        int i;
        for (i = 0; i < CTRL; i++) {
            f32 ax = maxf(absf(echo_in_l[i]), absf(echo_in_r[i]));
            if (ax > pk) pk = ax;
        }
        if (pk > 1.0e-6f) {
            ec_asleep = 0u;
            ec_zeros = 0u;
            ec_cur_d = ec_tgt_d;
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
            ec_cur_d = ec_tgt_d;
            ec_asleep = (ec_mode == ECHO_OFF) ? 1u : 0u;
            if (!echo_fed) ec_asleep = 1u;
        }
        ec_has = 0u;
        return;
    }

    for (n = 0; n < CTRL; n++) {
        f32 in_m, fL, uL, uR, oL, oR;
        /* 200 Hz 2-pole Butterworth input Low Cut -> 5.0 kHz anti-alias LPF (clean zero-mud echo bus!) */
        in_m = bq2_hp(&ec_hp_f, &ec_hpi, 0.5f * (echo_in_l[n] + echo_in_r[n]) * ECHO_FEED);
        fL = bq2_lp(&ec_aa_f, &ec_aa_l, in_m);

        if ((ec_dec & 3u) == 0u) {
            f32 flut;
            ec_prev_l = ec_last_l;
            ec_prev_r = ec_last_r;

            /* Shared analog wow/flutter @ /4 (11,029.412 Hz) */
            if (++ec_wow_cnt >= 2095u) {
                ec_wow_cnt = 0u;
                ec_lcg = ec_lcg * 1664525u + 1013904223u;
                ec_wow_t = (f32)(ec_lcg >> 8) * (1.0f / 8388608.0f) - 1.0f;
            }
            ec_wow_s += (ec_wow_t - ec_wow_s) * 0.0018f;
            ec_flut_ph += ec_flut_dph;
            if (ec_flut_ph >= 1.0f) ec_flut_ph -= 1.0f;
            flut = tsin(ec_flut_ph);

            if (m < ECHO_OBS_ANLG) {
                /* ---- Engine A: RE-201 Space Echo ---- */
                f32 mod = (ec_wow_s * 18.0f + flut * 3.5f) * ec_wow;
                ec_cur_d += (ec_tgt_d - ec_cur_d) * 0.0011f;

                if (m == ECHO_RE_PP) {
                    /* True hard-wide stereo ping-pong: input enters L ONLY -> bounces 100% L <-> 100% R! */
                    uint32_t wpH = ec_wp & ECHO_HMASK;
                    f32 rL = echo_rd4(0u,      ECHO_HMASK, wpH, clampf(ec_cur_d + mod,        40.0f, 4088.0f));
                    f32 rR = echo_rd4(ECHO_H,  ECHO_HMASK, wpH, clampf(ec_cur_d - mod * 0.7f, 40.0f, 4088.0f));
                    f32 hL = 0.985f * (ec_hp_l + rL - ec_hp_pl);
                    f32 hR = 0.985f * (ec_hp_r + rR - ec_hp_pr);
                    int16_t pL, pR;
                    ec_hp_pl = rL; ec_hp_l = absf(hL) < 1.0e-12f ? 0.0f : hL;
                    ec_hp_pr = rR; ec_hp_r = absf(hR) < 1.0e-12f ? 0.0f : hR;
                    ec_lp_l += (ec_hp_l - ec_lp_l) * ec_lp_a;
                    ec_lp_r += (ec_hp_r - ec_lp_r) * ec_lp_a;
                    if (absf(ec_lp_l) < 1.0e-12f) ec_lp_l = 0.0f;
                    if (absf(ec_lp_r) < 1.0e-12f) ec_lp_r = 0.0f;
                    pL = ec_pack(tanh_fast((fL + ec_lp_r * ec_fb) * ec_drv) * ec_inv_drv);
                    pR = ec_pack(tanh_fast((ec_lp_l * ec_fb) * ec_drv) * ec_inv_drv);
                    echo_buf[wpH] = pL;
                    echo_buf[ECHO_H + wpH] = pR;
                    if ((pL | pR) != 0) ec_zeros = 0u;
                    else if (ec_zeros < ECHO_H) ec_zeros++;
                    ec_wp = (uint16_t)((ec_wp + 1u) & ECHO_MASK);
                    /* Exact constant-power (+3 dB = sqrt(2)) makeup so hard L<->R bounces match center mono loudness */
                    ec_last_l = ec_lp_l * 1.41f;
                    ec_last_r = ec_lp_r * 1.41f;
                } else {
                    f32 d1 = clampf(ec_cur_d + mod, 40.0f, 8184.0f);
                    f32 t1 = echo_rd4(0u, ECHO_MASK, ec_wp, d1);
                    f32 t2 = (m == ECHO_RE_MULTI) ? echo_rd4(0u, ECHO_MASK, ec_wp, clampf(d1 * 0.667f, 40.0f, 8184.0f)) : 0.0f;
                    f32 fbSrc = (m == ECHO_RE_MULTI) ? (t1 * 0.72f + t2 * 0.34f) : t1;
                    f32 hL = 0.985f * (ec_hp_l + fbSrc - ec_hp_pl);
                    int16_t pL;
                    ec_hp_pl = fbSrc; ec_hp_l = absf(hL) < 1.0e-12f ? 0.0f : hL;
                    ec_lp_l += (ec_hp_l - ec_lp_l) * ec_lp_a;
                    if (absf(ec_lp_l) < 1.0e-12f) ec_lp_l = 0.0f;
                    pL = ec_pack(tanh_fast((fL + ec_lp_l * ec_fb) * ec_drv) * ec_inv_drv);
                    echo_buf[ec_wp] = pL;
                    if (pL != 0) ec_zeros = 0u;
                    else if (ec_zeros < ECHO_N) ec_zeros++;
                    ec_wp = (uint16_t)((ec_wp + 1u) & ECHO_MASK);
                    if (m == ECHO_RE_MULTI) {
                        /* Wide King Tubby stereo dual-head spread (constant-power matched to RE-TAPE!) */
                        ec_last_l = t1 * 1.22f + t2 * 0.18f;
                        ec_last_r = t1 * 0.18f + t2 * 1.22f;
                    } else {
                        ec_last_l = ec_lp_l;
                        ec_last_r = ec_lp_l;
                    }
                }
            } else {
                /* ---- Engine B: DigiTech Obscura Altered Delay ---- */
                f32 deg = ec_wow;
                f32 tap, hL, loopSig, absL, autoC, shapedIn, outG;
                int16_t pB;

                if (!ec_free) ec_cur_d = ec_tgt_d;
                else          ec_cur_d += (ec_tgt_d - ec_cur_d) * 0.0016f;

                if (m == ECHO_OBS_REV) {
                    int32_t wLen = iclamp((int32_t)ec_cur_d, 440, 8128);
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
                    if (m == ECHO_OBS_TAPE)      mod = (ec_wow_s * 28.0f + flut * 5.5f) * (0.10f + deg * 1.1f);
                    else if (m == ECHO_OBS_ANLG) mod = (ec_wow_s * 6.0f  + flut * 1.5f) * (0.08f + deg * 0.45f);
                    else                         mod = ec_wow_s * 3.5f * deg;
                    tap = echo_rd4(0u, ECHO_MASK, ec_wp, clampf(ec_cur_d + mod, 40.0f, 8184.0f));
                }

                hL = 0.985f * (ec_hp_l + tap - ec_hp_pl);
                ec_hp_pl = tap; ec_hp_l = absf(hL) < 1.0e-12f ? 0.0f : hL;
                ec_lp_l += (ec_hp_l - ec_lp_l) * ec_lp_a;
                if (absf(ec_lp_l) < 1.0e-12f) ec_lp_l = 0.0f;
                loopSig = ec_lp_l;

                if (m == ECHO_OBS_ANLG) {
                    f32 g = deg * deg;
                    if (g > 0.01f) {
                        f32 alias, steps, cr, ad;
                        ec_anlg_ph += (1.85f - deg * 0.65f) * (1.0f / H1_TAU);
                        if (ec_anlg_ph >= 1.0f) ec_anlg_ph -= 1.0f;
                        alias = tsin(ec_anlg_ph) * 0.035f * g * absf(loopSig);
                        steps = maxf(10.0f, 48.0f - deg * 36.0f);
                        cr = (f32)ifloor(loopSig * steps + 0.5f) / steps;
                        ad = 1.0f + g * 2.0f;
                        loopSig = softclip((lerpf(loopSig, cr, g * 0.45f) + alias) * ad) / ad;
                    }
                } else if (m == ECHO_OBS_TAPE) {
                    f32 td = 1.0f + deg * 2.4f;
                    loopSig = softclip(loopSig * td) / td;
                } else if (m == ECHO_OBS_LOFI) {
                    int step = 1 + (int)(deg * 4.5f);
                    if (++ec_lofi_acc >= step) {
                        f32 lvls = exp2fx(maxf(3.5f, 7.5f - deg * 4.0f));
                        f32 ld = 1.1f + deg * 2.8f;
                        ec_lofi_acc = 0u;
                        ec_lofi_hold = (f32)ifloor((softclip(loopSig * ld) / ld) * lvls + 0.5f) / lvls;
                    }
                    loopSig = lerpf(loopSig, ec_lofi_hold, 0.25f + deg * 0.70f);
                } else {
                    f32 rd = 1.0f + deg * 2.0f;
                    loopSig = softclip(loopSig * rd) / rd;
                }

                /* Envelope governor (always active; tames REPEAT HOLD runaway cleanly) */
                absL = absf(loopSig);
                ec_loop_env += (absL - ec_loop_env) * (absL > ec_loop_env ? 0.015f : 0.0008f);
                if (ec_loop_env < 1.0e-12f) ec_loop_env = 0.0f;
                autoC = ec_loop_env > 0.36f ? (0.36f / ec_loop_env) : 1.0f;
                shapedIn = (m == ECHO_OBS_LOFI)
                    ? (softclip(fL * (1.0f + deg * 1.2f) * 1.6f) * (1.0f / 1.6f))
                    : fL;
                pB = ec_pack(softclip((shapedIn + loopSig * ec_fb * (0.45f + 0.55f * autoC)) * 1.35f) * (1.0f / 1.35f));
                echo_buf[ec_wp] = pB;
                if (pB != 0) ec_zeros = 0u;
                else if (ec_zeros < ECHO_N) ec_zeros++;
                ec_wp = (uint16_t)((ec_wp + 1u) & ECHO_MASK);

                outG = 1.0f + deg * 0.35f;
                ec_last_l = clampf(loopSig * outG, -0.95f, 0.95f);
                ec_last_r = clampf((loopSig * 0.92f + tap * 0.08f) * outG, -0.95f, 0.95f);
            }
        }

        /* Linear upsample from /4 -> 44.1 kHz + 4,800 Hz Butterworth reconstruction */
        {
            f32 frac = (f32)(ec_dec & 3u) * 0.25f;
            ec_dec = (uint8_t)((ec_dec + 1u) & 3u);
            uL = ec_prev_l + (ec_last_l - ec_prev_l) * frac;
            oL = bq2_lp(&ec_rc_f, &ec_rc_l, uL) * ECHO_RET;
            if (m == ECHO_RE_TAPE) {
                oR = oL;
            } else {
                uR = ec_prev_r + (ec_last_r - ec_prev_r) * frac;
                oR = bq2_lp(&ec_rc_f, &ec_rc_r, uR) * ECHO_RET;
            }
            echo_out_l[n] = oL;
            echo_out_r[n] = oR;
            pk = maxf(pk, maxf(absf(oL), absf(oR)));
        }
    }

    ec_has = 1u;
    {
        uint16_t zlim = (m == ECHO_RE_PP) ? ECHO_H : ECHO_N;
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
