/* h1 - the shared effects: TONE (one knob, low-pass below the middle and high-pass above),
 * ECHO (tempo-synced ping-pong, run at half rate so 1.5 s fits in 64 KB) and SPACE (a small
 * comb/all-pass reverb). The four knobs of the FX page are all there is. */
#include "internal.h"
#include "dsp.h"

#define ECHO_N 32768u
static int16_t echo_buf[ECHO_N] H1_POOL;
static uint32_t echo_w, echo_idle;
static int echo_lofi_was;
static f32 echo_t = 4000.0f, echo_lp, echo_hp, echo_ol, echo_or;
static f32 send_s, fb_s, wet_s, room_s, rev_hp;

#define NCOMB 4
#define NAP 2
static const uint16_t COMB_LEN[NCOMB] = {1116, 1188, 1277, 1356};
static const uint16_t AP_LEN[NAP] = {556, 441};
#define STEREO_SPREAD 23
#define REV_TOTAL ((1116 + 1188 + 1277 + 1356) * 2 + NCOMB * STEREO_SPREAD + (556 + 441) * 2 + NAP * STEREO_SPREAD)
static f32 rev_buf[REV_TOTAL] H1_POOL;
static f32 *comb_b[2][NCOMB], *ap_b[2][NAP];
static uint16_t comb_n[2][NCOMB], ap_n[2][NAP], comb_i[2][NCOMB], ap_i[2][NAP];
static f32 comb_f[2][NCOMB];

static f32 tone_s[2][2], tone_k = 1.0f, tone_wet;
static int tone_mode, tone_last = 1;
static f32 SRf = 44100.0f;

/* ---- 16 Live Punch-In Master FX (FX held + white keys 1-16) ------------------------------- */
#define PFX_N 8192u                              /* 2x-decimated mono (371 ms at 22.05 kHz, 16 KB in .pool) */
static int16_t pfx_buf[PFX_N] H1_POOL;
static uint32_t pfx_w;
static volatile uint16_t pfx_mask;
static uint16_t pfx_prev;
static f32 pfx_wet, pfx_pos, pfx_spd, pfx_ph, pfx_swp, pfx_gg = 1.0f;
static f32 pfx_lp[2][2], pfx_hp[2][2], pfx_hl, pfx_hr;
static int pfx_hc;
static uint32_t pfx_loop_start, pfx_loop_len;

static const char *const PFX_NAMES[16] = {
    "RPT 1/4",  "RPT 1/8",  "RPT 1/16", "RPT 1/32",
    "TAPE STOP","HALF SPD", "REVERSE",  "GATE 1/16",
    "LPF SWP",  "HPF SWP",  "RADIO",    "TREMOLO",
    "CRUSH",    "OVERDRV",  "DUB ECHO", "WASH"
};

void fx_punch_set(uint16_t mask) { pfx_mask = mask; }
const char *fx_punch_name(int idx) { return (idx >= 0 && idx < 16) ? PFX_NAMES[idx] : ""; }

static inline void pfx_read(f32 pos, f32 *ol, f32 *or_)
{
    int32_t d = ifloor(pos);
    f32 fr = pos - (f32)d;
    uint32_t i0 = (uint32_t)d & (PFX_N - 1u), i1 = (i0 + 1u) & (PFX_N - 1u);
    f32 a = (f32)pfx_buf[i0], b = (f32)pfx_buf[i1];
    f32 s = (a + (b - a) * fr) * (1.0f / 32768.0f);
    *ol = *or_ = s;
}

static void pfx_process(f32 *l, f32 *r, f32 bpm, uint16_t pm)
{
    static const f32 RPT_BEATS[4] = {1.0f, 0.5f, 0.25f, 0.125f};
    uint16_t m = pm & 0x3FFFu;                   /* bits 0..13 here; 14=DUB ECHO & 15=WASH drive ECHO/SPACE */
    uint16_t trig = (uint16_t)(m & ~pfx_prev);
    int n, c, act = -1;
    f32 tgt_wet = m ? 1.0f : 0.0f;

    /* Keep ring buffer fresh with 2x-decimated mono audio (freeze on Repeat/TapeStop/Reverse; keep recording on HalfSpd so read lags cleanly behind write) */
    if (!(m & 0x005Fu)) {
        for (n = 0; n < CTRL; n += 2) {
            f32 s = (l[n] + r[n] + l[n + 1] + r[n + 1]) * 0.25f;
            pfx_buf[pfx_w & (PFX_N - 1u)] = (int16_t)(clampf(s, -1.0f, 1.0f) * 32767.0f);
            pfx_w++;
        }
    }
    if (!m && pfx_wet < 0.001f) {
        pfx_wet = 0.0f;
        pfx_prev = 0;
        return;
    }
    for (n = 13; n >= 0; n--)
        if (m >> n & 1u) { act = n; break; }
    if (trig) {
        f32 beat_s = 60.0f / maxf(bpm, 40.0f) * (SRf * 0.5f);
        if (act >= 0 && act <= 3) {
            uint32_t ll = (uint32_t)(beat_s * RPT_BEATS[act]);
            if (ll < 128u) ll = 128u;
            while (ll > PFX_N - 32u) ll >>= 1;   /* keep RPT 1/4 tempo-locked at slow BPMs without extra RAM */
            pfx_loop_len = ll;
            pfx_loop_start = (pfx_w - ll) & (PFX_N - 1u);
            pfx_pos = 0.0f;
        } else if (act == 4) {                   /* TAPE STOP: 0.45s spin-down travels ~4961 half-rate samples; start 5120 back so it never crosses pfx_w */
            pfx_pos = (f32)((pfx_w - 5120u) & (PFX_N - 1u));
            pfx_spd = 1.0f;
        } else if (act == 5) {                   /* HALF SPD: pfx_w keeps advancing +0.5 while pfx_pos advances +0.25, avoiding seam click */
            pfx_pos = (f32)((pfx_w - 32u) & (PFX_N - 1u));
            pfx_spd = 0.5f;
        } else if (act == 6) {                   /* REVERSE */
            uint32_t ll = (uint32_t)(beat_s * 0.5f);
            if (ll < 256u) ll = 256u;
            if (ll > PFX_N - 32u) ll = PFX_N - 32u;
            pfx_loop_len = ll;
            pfx_loop_start = (pfx_w - ll) & (PFX_N - 1u);
            pfx_pos = (f32)(ll - 2u);
        } else if (act == 8 || act == 9) {       /* LPF / HPF SWP */
            pfx_swp = 0.0f;
            for (c = 0; c < 2; c++)
                pfx_lp[c][0] = pfx_lp[c][1] = pfx_hp[c][0] = pfx_hp[c][1] = 0.0f;
        } else if (act == 7 || act == 11) {      /* GATE / TREMOLO */
            pfx_ph = 0.0f;
        }
    }
    pfx_prev = m;
    {
        f32 w0 = pfx_wet, w1 = w0 + (tgt_wet - w0) * 0.35f, dw, w;
        f32 step_hz = (bpm / 60.0f) * 4.0f;      /* 1/16th note frequency */
        f32 swp_k = 0.0f, rad_kl = 0.0f, rad_kh = 0.0f;
        if (act == 8) {
            f32 fc = 5000.0f * exp2fx(-pfx_swp * 4.0f);
            swp_k = onepole_k(1.0f / (H1_TAU * fc), SRf);
            pfx_swp = minf(1.0f, pfx_swp + (f32)CTRL / (SRf * 0.65f));
        } else if (act == 9) {
            f32 fc = 80.0f * exp2fx(pfx_swp * 4.6f);
            swp_k = onepole_k(1.0f / (H1_TAU * fc), SRf);
            pfx_swp = minf(1.0f, pfx_swp + (f32)CTRL / (SRf * 0.65f));
        } else if (act == 10) {
            rad_kl = onepole_k(1.0f / (H1_TAU * 2200.0f), SRf);
            rad_kh = onepole_k(1.0f / (H1_TAU * 520.0f), SRf);
        }
        if (absf(tgt_wet - w1) < 0.002f) w1 = tgt_wet;
        dw = (w1 - w0) * (1.0f / (f32)CTRL);
        for (n = 0, w = w0; n < CTRL; n++, w += dw) {
            f32 dl = l[n], dr = r[n], wl = dl, wr = dr;
            if (act >= 0 && act <= 3) {          /* Beat Repeat 1/4 .. 1/32 (4ms edge window prevents wrap clicks) */
                f32 edge = minf(pfx_pos, (f32)pfx_loop_len - pfx_pos);
                f32 env = edge < 88.0f ? edge * (1.0f / 88.0f) : 1.0f;
                pfx_read((f32)pfx_loop_start + pfx_pos, &wl, &wr);
                wl *= env; wr *= env;
                pfx_pos += 0.5f;
                if (pfx_pos >= (f32)pfx_loop_len) pfx_pos -= (f32)pfx_loop_len;
            } else if (act == 4) {               /* TAPE STOP */
                pfx_read(pfx_pos, &wl, &wr);
                pfx_pos += pfx_spd * 0.5f;
                if (pfx_pos >= (f32)PFX_N) pfx_pos -= (f32)PFX_N;
                pfx_spd = maxf(0.0f, pfx_spd - 1.0f / (SRf * 0.45f));
                wl *= pfx_spd;
                wr *= pfx_spd;
            } else if (act == 5) {               /* HALF SPD */
                pfx_read(pfx_pos, &wl, &wr);
                pfx_pos += 0.25f;
                if (pfx_pos >= (f32)PFX_N) pfx_pos -= (f32)PFX_N;
            } else if (act == 6) {               /* REVERSE (4ms edge window prevents wrap clicks) */
                f32 edge = minf(pfx_pos, (f32)pfx_loop_len - pfx_pos);
                f32 env = edge < 88.0f ? edge * (1.0f / 88.0f) : 1.0f;
                pfx_read((f32)pfx_loop_start + pfx_pos, &wl, &wr);
                wl *= env; wr *= env;
                pfx_pos -= 0.5f;
                if (pfx_pos < 0.0f) pfx_pos += (f32)pfx_loop_len;
            } else if (act == 7) {               /* GATE 1/16 (~2ms slew prevents hard-edge clicks) */
                f32 tgt_g = pfx_ph < 0.45f ? 1.0f : 0.05f;
                pfx_gg += (tgt_g - pfx_gg) * 0.012f;
                wl = dl * pfx_gg; wr = dr * pfx_gg;
                pfx_ph = fractf(pfx_ph + step_hz / SRf);
            } else if (act == 8) {               /* LPF SWP */
                pfx_lp[0][0] += (dl - pfx_lp[0][0]) * swp_k;
                pfx_lp[0][1] += (pfx_lp[0][0] - pfx_lp[0][1]) * swp_k;
                pfx_lp[1][0] += (dr - pfx_lp[1][0]) * swp_k;
                pfx_lp[1][1] += (pfx_lp[1][0] - pfx_lp[1][1]) * swp_k;
                wl = pfx_lp[0][1] * 1.15f; wr = pfx_lp[1][1] * 1.15f;
            } else if (act == 9) {               /* HPF SWP */
                pfx_hp[0][0] += (dl - pfx_hp[0][0]) * swp_k;
                pfx_hp[0][1] += (pfx_hp[0][0] - pfx_hp[0][1]) * swp_k;
                pfx_hp[1][0] += (dr - pfx_hp[1][0]) * swp_k;
                pfx_hp[1][1] += (pfx_hp[1][0] - pfx_hp[1][1]) * swp_k;
                wl = dl - pfx_hp[0][1]; wr = dr - pfx_hp[1][1];
            } else if (act == 10) {              /* RADIO (BP + grit) */
                pfx_lp[0][0] += (dl - pfx_lp[0][0]) * rad_kl;
                pfx_hp[0][0] += (pfx_lp[0][0] - pfx_hp[0][0]) * rad_kh;
                pfx_lp[1][0] += (dr - pfx_lp[1][0]) * rad_kl;
                pfx_hp[1][0] += (pfx_lp[1][0] - pfx_hp[1][0]) * rad_kh;
                wl = softclip((pfx_lp[0][0] - pfx_hp[0][0]) * 1.9f);
                wr = softclip((pfx_lp[1][0] - pfx_hp[1][0]) * 1.9f);
            } else if (act == 11) {              /* TREMOLO (stereo auto-pan) */
                f32 s = 0.5f + 0.5f * tsin(pfx_ph);
                wl = dl * (0.15f + 0.85f * s);
                wr = dr * (0.15f + 0.85f * (1.0f - s));
                pfx_ph = fractf(pfx_ph + step_hz / SRf);
            } else if (act == 12) {              /* CRUSH (4-bit + 6x downsample) */
                if (++pfx_hc >= 6) {
                    pfx_hc = 0;
                    pfx_hl = (f32)ifloor(dl * 8.0f + 0.5f) * 0.125f;
                    pfx_hr = (f32)ifloor(dr * 8.0f + 0.5f) * 0.125f;
                }
                wl = pfx_hl; wr = pfx_hr;
            } else if (act == 13) {              /* OVERDRV */
                wl = softclip(dl * 3.0f) * 0.72f;
                wr = softclip(dr * 3.0f) * 0.72f;
            }
            l[n] = dl + (wl - dl) * w;
            r[n] = dr + (wr - dr) * w;
        }
        pfx_wet = w1;
    }
}

void fx_init(f32 sr)
{
    f32 *p = rev_buf;
    int c, i;
    SRf = sr;
    echo_idle = 0;
    echo_lofi_was = 0;
    echo_lp = echo_hp = echo_ol = echo_or = rev_hp = 0.0f;
    pfx_mask = pfx_prev = 0;
    pfx_w = 0;
    pfx_wet = pfx_pos = pfx_spd = pfx_ph = pfx_swp = pfx_hl = pfx_hr = 0.0f;
    pfx_hc = 0;
    for (c = 0; c < 2; c++)
        pfx_lp[c][0] = pfx_lp[c][1] = pfx_hp[c][0] = pfx_hp[c][1] = 0.0f;
    for (c = 0; c < 2; c++) {
        for (i = 0; i < NCOMB; i++) {
            comb_b[c][i] = p;
            comb_n[c][i] = (uint16_t)(COMB_LEN[i] + c * STEREO_SPREAD);
            p += comb_n[c][i];
        }
        for (i = 0; i < NAP; i++) {
            ap_b[c][i] = p;
            ap_n[c][i] = (uint16_t)(AP_LEN[i] + c * STEREO_SPREAD);
            p += ap_n[c][i];
        }
    }
}

/* The read position is worked out in whole samples first and only the fraction is a float:
 * echo_w counts up for as long as the unit is on, and (f32)echo_w - delay lost the fraction
 * after about 13 minutes, then whole samples, so the echo went grainy until a restart. */
static inline f32 echo_read(f32 delay)
{
    int32_t d = ifloor(delay);
    f32 fr = 1.0f - (delay - (f32)d), a, b;
    uint32_t i = echo_w - (uint32_t)d - 1u;      /* pos = echo_w - delay = i + fr */
    a = (f32)echo_buf[i & (ECHO_N - 1u)];
    b = (f32)echo_buf[(i + 1u) & (ECHO_N - 1u)];
    return (a + (b - a) * fr) * (1.0f / 32768.0f);
}

void fx_block_sends(f32 *l, f32 *r, const f32 *dl, const f32 *dr, const f32 *rl, const f32 *rr, const InstParams *ip, f32 bpm)
{
    static const f32 DIV[8] = {0.125f, 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};   /* in beats */
    f32 x, send, fb, tgt, wet, room, t;
    const uint16_t pm = pfx_mask;
    const f32 *el = dl ? dl : l, *er = dr ? dr : r;
    const f32 *sl = rl ? rl : l, *sr = rr ? rr : r;
    int n, c, i;

    /* TONE (cached coeff on fx[3] + SRf to skip per-block exp2fx) */
    {
        static int tone_p_was = -1;
        static f32 tone_sr_was = 0.0f;
        int tp = ip->fx[3];
        if (tp != tone_p_was || SRf != tone_sr_was) {
            tone_p_was = tp;
            tone_sr_was = SRf;
            t = (f32)tp * 0.01f;
            if (t < 0.47f) {
                tone_mode = 1;
                tone_k = onepole_k(1.0f / (H1_TAU * 180.0f * exp2fx(t / 0.47f * 6.7f)), SRf);
            } else if (t > 0.53f) {
                tone_mode = 2;
                tone_k = onepole_k(1.0f / (H1_TAU * 20.0f * exp2fx((t - 0.53f) / 0.47f * 7.2f)), SRf);
            } else {
                tone_mode = 0;
            }
        }
    }
    {
        f32 tgt_wet = tone_mode ? 1.0f : 0.0f;
        int eff = tone_mode ? tone_mode : tone_last;
        if (tone_mode && tone_mode != tone_last && tone_wet > 0.01f)
            tgt_wet = 0.0f;
        else if (tone_mode)
            tone_last = tone_mode;
        if (tgt_wet == 0.0f && tone_wet < 0.001f) {
            tone_wet = 0.0f;
            for (c = 0; c < 2; c++)
                tone_s[c][0] = tone_s[c][1] = (c ? r[CTRL - 1] : l[CTRL - 1]);
        } else {
            f32 w0 = tone_wet, w1 = w0 + (tgt_wet - w0) * 0.25f, dw, w;
            if (absf(tgt_wet - w1) < 0.001f)
                w1 = tgt_wet;
            dw = (w1 - w0) * (1.0f / (f32)CTRL);
            for (n = 0, w = w0; n < CTRL; n++, w += dw) {
                f32 a = l[n], b = r[n], fl, fr;
                tone_s[0][0] += (a - tone_s[0][0]) * tone_k;
                tone_s[0][1] += (tone_s[0][0] - tone_s[0][1]) * tone_k;
                tone_s[1][0] += (b - tone_s[1][0]) * tone_k;
                tone_s[1][1] += (tone_s[1][0] - tone_s[1][1]) * tone_k;
                if (eff == 1) {
                    fl = tone_s[0][1];
                    fr = tone_s[1][1];
                } else {
                    fl = a - tone_s[0][1];
                    fr = b - tone_s[1][1];
                }
                l[n] = a + (fl - a) * w;
                r[n] = b + (fr - b) * w;
            }
            tone_wet = w1;
            if (tone_mode && tone_mode != tone_last && w1 == 0.0f)
                tone_last = tone_mode;
        }
    }

    /* ECHO (standard 1/2 SR = 22.05 kHz; V2.26 LOFI = 1/4 SR 11.025 kHz 4-sample avg + linear interp = 2x max time, +0 B RAM) */
    {
        int lofi = (int)(ip->mix[1] & 1u);
        if (lofi != echo_lofi_was) {
            echo_t = clampf(echo_t * (lofi ? 0.5f : 2.0f), 12.0f, 15800.0f);
            echo_lofi_was = lofi;
        }
        x = (pm >> 14 & 1u) ? 0.92f : (f32)ip->fx[0] * 0.01f;
        send = x * 0.85f;
        fb = (pm >> 14 & 1u) ? 0.82f : (x > 0.0f ? 0.22f + 0.56f * x : 0.0f);
        tgt = DIV[ip->fx[1] & 7] * 60.0f / bpm * SRf * (lofi ? 0.25f : 0.5f);
        while (tgt > 15800.0f)
            tgt *= 0.5f;
        if (tgt < (lofi ? 12.0f : 24.0f))
            tgt = lofi ? 12.0f : 24.0f;
        if (send > 0.0f || send_s >= 1e-4f || fb_s >= 1e-4f)
            echo_idle = 2500u;
        if (echo_idle > 0u) {
            if (send == 0.0f && send_s < 1e-4f && fb_s < 1e-4f)
                echo_idle--;
            if (lofi && (CTRL & 3) == 0) {
                for (n = 0; n < CTRL; n += 4) {
                    f32 in, tl, tr, fb_sig, w, dl_out, dr_out, d_l, d_r;
                    send_s += (send - send_s) * 0.04f;
                    fb_s += (fb - fb_s) * 0.04f;
                    echo_t += (tgt - echo_t) * 0.0024f;
                    in = (el[n] + er[n] + el[n + 1] + er[n + 1] +
                          el[n + 2] + er[n + 2] + el[n + 3] + er[n + 3]) * 0.125f * send_s;
                    tl = echo_read(echo_t);
                    tr = echo_read(echo_t * 2.0f);
                    echo_lp += (tr * fb_s - echo_lp) * 0.30f;
                    echo_hp += (echo_lp - echo_hp) * 0.055f;
                    fb_sig = echo_lp - echo_hp;
                    w = softclip((in + fb_sig) * 1.12f) * (32767.0f / 1.12f);
                    echo_buf[echo_w & (ECHO_N - 1u)] = (int16_t)w;
                    echo_w++;
                    dl_out = tl - tr * 0.14f;
                    dr_out = tr - tl * 0.14f;
                    d_l = (dl_out - echo_ol) * 0.25f;
                    d_r = (dr_out - echo_or) * 0.25f;
                    l[n]     += echo_ol + d_l;
                    r[n]     += echo_or + d_r;
                    l[n + 1] += echo_ol + d_l * 2.0f;
                    r[n + 1] += echo_or + d_r * 2.0f;
                    l[n + 2] += echo_ol + d_l * 3.0f;
                    r[n + 2] += echo_or + d_r * 3.0f;
                    l[n + 3] += dl_out;
                    r[n + 3] += dr_out;
                    echo_ol = dl_out;
                    echo_or = dr_out;
                }
            } else {
                for (n = 0; n < CTRL; n += 2) {
                    f32 in, tl, tr, fb_sig, w, dl_out, dr_out;
                    send_s += (send - send_s) * 0.02f;
                    fb_s += (fb - fb_s) * 0.02f;
                    echo_t += (tgt - echo_t) * 0.0012f;
                    in = (el[n] + er[n] + el[n + 1] + er[n + 1]) * 0.25f * send_s;
                    tl = echo_read(echo_t);
                    tr = echo_read(echo_t * 2.0f);
                    /* Dub tape feedback: warm LP roll-off + ~160 Hz HPF so sub-bass never muddies repeats */
                    echo_lp += (tr * fb_s - echo_lp) * 0.36f;
                    echo_hp += (echo_lp - echo_hp) * 0.045f;
                    fb_sig = echo_lp - echo_hp;
                    w = softclip((in + fb_sig) * 1.12f) * (32767.0f / 1.12f);
                    echo_buf[echo_w & (ECHO_N - 1u)] = (int16_t)w;
                    echo_w++;
                    dl_out = tl - tr * 0.14f;
                    dr_out = tr - tl * 0.14f;
                    l[n] += (echo_ol + dl_out) * 0.5f;
                    r[n] += (echo_or + dr_out) * 0.5f;
                    l[n + 1] += dl_out;
                    r[n + 1] += dr_out;
                    echo_ol = dl_out;
                    echo_or = dr_out;
                }
            }
        } else {
            echo_t += (tgt - echo_t) * 0.02f;
        }
    }

    /* SPACE */
    x = (pm >> 15 & 1u) ? 1.0f : (f32)ip->fx[2] * 0.01f;
    wet = (pm >> 15 & 1u) ? 0.85f : x * (0.25f + 0.55f * x);
    room = (pm >> 15 & 1u) ? 0.975f : 0.74f + 0.235f * x;
    if (x > 0.0f || wet_s >= 0.0005f) {
        f32 da = 0.62f - 0.16f * x, db = 1.0f - da;   /* darker high-frequency damping on huge dark-techno halls */
        for (n = 0; n < CTRL; n++) {
            f32 raw, in, o[2], wl, wr;
            wet_s += (wet - wet_s) * 0.002f;
            room_s += (room - room_s) * 0.002f;
            raw = (sl[n] + sr[n]) * 0.03f;
            rev_hp += (raw - rev_hp) * 0.017f;        /* ~120 Hz HPF on reverb send keeps kick/sub clean */
            in = (raw - rev_hp) + 1e-18f;
            for (c = 0; c < 2; c++) {
                f32 acc = 0.0f;
                for (i = 0; i < NCOMB; i++) {
                    f32 *b = comb_b[c][i];
                    uint16_t k = comb_i[c][i];
                    f32 y = b[k];
                    comb_f[c][i] = y * da + comb_f[c][i] * db;
                    b[k] = in + comb_f[c][i] * room_s;
                    if (++k >= comb_n[c][i]) k = 0;
                    comb_i[c][i] = k;
                    acc += y;
                }
                for (i = 0; i < NAP; i++) {
                    f32 *b = ap_b[c][i];
                    uint16_t k = ap_i[c][i];
                    f32 y = b[k];
                    b[k] = acc + y * 0.5f;
                    acc = y - acc;
                    if (++k >= ap_n[c][i]) k = 0;
                    ap_i[c][i] = k;
                }
                o[c] = acc;
            }
            wl = (o[0] + o[1] * 0.14f) * wet_s * 2.15f;
            wr = (o[1] + o[0] * 0.14f) * wet_s * 2.15f;
            l[n] += wl;
            r[n] += wr;
        }
    }
    pfx_process(l, r, bpm, pm);
}

void fx_block(f32 *l, f32 *r, const InstParams *ip, f32 bpm)
{
    fx_block_sends(l, r, 0, 0, 0, 0, ip, bpm);
}
