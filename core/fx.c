/* h1 - the shared effects: TONE (one knob, low-pass below the middle and high-pass above),
 * ECHO (tempo-synced ping-pong, run at half rate so 1.5 s fits in 64 KB) and SPACE (a small
 * comb/all-pass reverb). The four knobs of the FX page are all there is. */
#include "internal.h"
#include "dsp.h"

#define ECHO_N 32768u
static int16_t echo_buf[ECHO_N] H1_POOL;
static uint32_t echo_w;
static f32 echo_t = 4000.0f, echo_lp, echo_ol, echo_or;
static f32 send_s, fb_s, wet_s, room_s;
static uint16_t rev_clr_pos;                     /* incremental zeroing of rev_buf once SPACE hits 0 */
static uint8_t  rev_dirty;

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

static f32 tone_s[2][2];
static f32 SRf = 44100.0f;
static f32 sc_env, sc_gs = 1.0f, sc_gr = 1.0f;

/* Punch-in master performance FX (step 1.11): hold-to-engage, off by default (bit-exact bypass).
 * Repeat runs at half rate (22.05 kHz) and borrows echo_buf ahead of echo_w (0 B extra SRAM;
 * echo_buf is completely untouched when PUNCH_REPEAT is off). */
#define PUNCH_BUF_N 4096u
static f32 punch_env[4], punch_lp_s[2][2], punch_hp_s[2][2], punch_sh[2], punch_rep_ol, punch_rep_or;
static uint32_t punch_rep_len, punch_rep_pos, punch_rep_cap, punch_rep_base, punch_sh_cnt;
static uint8_t punch_rep_was, punch_rep_tog;

static inline int16_t *punch_slot(uint32_t idx, uint32_t ch)
{
    return &echo_buf[(punch_rep_base + (idx << 1) + ch) & (ECHO_N - 1u)];
}

void fx_punch_init(void)
{
    int i;
    for (i = 0; i < 4; i++) punch_env[i] = 0.0f;
    punch_lp_s[0][0] = punch_lp_s[0][1] = punch_lp_s[1][0] = punch_lp_s[1][1] = 0.0f;
    punch_hp_s[0][0] = punch_hp_s[0][1] = punch_hp_s[1][0] = punch_hp_s[1][1] = 0.0f;
    punch_sh[0] = punch_sh[1] = 0.0f;
    punch_rep_ol = punch_rep_or = 0.0f;
    punch_rep_len = punch_rep_pos = punch_rep_cap = punch_rep_base = punch_sh_cnt = 0u;
    punch_rep_was = 0;
    punch_rep_tog = 0;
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
                if (punch_rep_pos < 16u) {       /* crossfade seam */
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
        } else if (punch_rep_cap > 0u) {         /* released: zero borrowed echo_buf slots */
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

static f32 sc_mx;                                /* MIX as it eases to the knob: a detent must not step the sound */
static f32 sc_ka_c, sc_kr_c, sc_kg_c, sc_att_c = -1.0f, sc_rel_c = -1.0f;
void fx_sc_init(void)
{
    sc_env = sc_mx = 0.0f;
    sc_gs = 1.0f;
    sc_gr = 1.0f;
    sc_att_c = sc_rel_c = -1.0f;
    sc_kg_c = 0.0f;
}

f32 fx_sc_gr(void) { return sc_gr; }
f32 fx_sc_mix(void) { return sc_mx; }

H1_RAM_DSP void fx_sc_block(f32 *l, f32 *r, const f32 *sl, const f32 *sr, const ScParams *p)
{
    f32 thresh = clampf(p->thresh, 0.01f, 1.0f);
    f32 ratio = clampf(p->ratio, 1.0f, 20.0f);
    f32 mix = sc_mx, mix_to = sat(p->mix);
    f32 att = clampf(p->attack_ms, 0.25f, 100.0f);
    f32 rel = clampf(p->release_ms, 10.0f, 1000.0f);
    f32 ka, kr, kg;
    if (att != sc_att_c) { sc_att_c = att; sc_ka_c = onepole_k(att * 0.001f, SRf); }
    if (rel != sc_rel_c) { sc_rel_c = rel; sc_kr_c = onepole_k(rel * 0.001f, SRf); }
    if (sc_kg_c <= 0.0f) sc_kg_c = onepole_k(0.0055f, SRf); /* 5.5 ms linear gain smoother: zero click/rip on pads & verb */
    ka = sc_ka_c; kr = sc_kr_c; kg = sc_kg_c;
    f32 slope = 1.0f - 1.0f / ratio;
    f32 env = sc_env, gs = sc_gs, g = 1.0f, last_wg = 1.0f;
    int n;
    /* Evaluate log2/exp2 gain curve every 8 samples (~0.18 ms) instead of every sample (8x less Core 0 DSP);
     * gs's 5.5 ms per-sample smoother makes the step completely inaudible. */
    for (n = 0; n < CTRL; n++) {
        f32 d = maxf(absf(sl[n]), absf(sr[n])), wg, me;
        env += (d - env) * (d > env ? ka : kr);
        if (env < 1.0e-12f)
            env = 0.0f;
        if ((n & 7) == 0)
            g = (env > thresh && slope > 0.0f) ? exp2fx(-slope * log2fx(env / thresh)) : 1.0f;
        gs += (g - gs) * kg;
        mix += (mix_to - mix) * kg;
        /* Musical depth curve: clear pumping by 30-60% MIX, exact 0 at 0% and 1.0 at 100% */
        me = mix * (1.6f - 0.6f * mix);
        wg = 1.0f - me + me * gs;
        l[n] *= wg;
        r[n] *= wg;
        last_wg = wg;
    }
    sc_env = env;
    sc_gs = gs;
    sc_mx = mix_to <= 0.0f && mix < 0.0005f ? 0.0f : mix;
    sc_gr = last_wg;
}

static f32 tone_k_s, tone_w_s;
static f32 sc_tk_s, sc_tw_s;
static uint8_t tone_m_s, sc_tm_s;
static uint8_t tone_fx3_c = 0xFFu, tone_mode_c;
static f32 tone_kt_c, tone_wt_c;

void fx_init(f32 sr)
{
    f32 *p = rev_buf;
    int c, i;
    SRf = sr;
    tone_k_s = tone_w_s = sc_tk_s = sc_tw_s = 0.0f;
    tone_m_s = sc_tm_s = 0u;
    tone_fx3_c = 0xFFu;
    rev_dirty = 0u;
    rev_clr_pos = 0u;
    fx_sc_init();
    fx_punch_init();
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
H1_INL f32 echo_read(f32 delay)
{
    int32_t d = ifloor(delay);
    f32 fr = 1.0f - (delay - (f32)d), a, b;
    uint32_t i = echo_w - (uint32_t)d - 1u;      /* pos = echo_w - delay = i + fr */
    a = (f32)echo_buf[i & (ECHO_N - 1u)];
    b = (f32)echo_buf[(i + 1u) & (ECHO_N - 1u)];
    return (a + (b - a) * fr) * (1.0f / 32768.0f);
}

/* Per-track sends (Digitakt style): the synth hands in, for one block, the tracks' sum scaled by each track's
 * send level, for the shared echo and the shared reverb. They add to the effects' INPUT only (the dry mix is already
 * in l/r), so with every send at 0 (NULL) nothing changes, bit for bit. */
static const f32 *sx_dl, *sx_dr, *sx_rl, *sx_rr;
void fx_set_sends(const f32 *dl, const f32 *dr, const f32 *rl, const f32 *rr)
{
    sx_dl = dl; sx_dr = dr; sx_rl = rl; sx_rr = rr;
}

/* Optional dry-drum tap into master ECHO/SPACE (Post-FX sidechain Option B). Feeds master FX at the
 * master knob send level without forcing track-send wet/room/fb floors when master knobs are low. */
static const f32 *tap_m;                         /* (left + right, already high-passed and faded by the caller) */
void fx_set_dry_tap(const f32 *m) { tap_m = m; }

/* Fold split drum bus TONE filter state back into the mix filter on merge so the sum does not pop */
void fx_tone_fold(f32 s[2][2])
{
    int c, i;
    for (c = 0; c < 2; c++)
        for (i = 0; i < 2; i++) {
            tone_s[c][i] += s[c][i];
            s[c][i] = 0.0f;
        }
}

/* Shared click-free 2-pole master TONE tilt:
 * Smooths cutoff across detents and crossfades smoothly into/out of the 47..53 center deadband
 * (never latching instantaneous waveform into HPF state, which caused a pop crossing 53->54). */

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
        if (cur != mode) {                       /* fade wet to 0 before changing LP/HP/bypass mode */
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

/* Shared 2-pole master TONE tilt (used by synth.c's un-ducked drum bus for MIX 0%->1% parity) */
H1_RAM_DSP void fx_tone_apply(f32 *l, f32 *r, f32 s[2][2], uint8_t fx3)
{
    tone_run(l, r, s, fx3, &sc_tk_s, &sc_tw_s, &sc_tm_s);
}

H1_RAM_DSP void fx_block(f32 *l, f32 *r, const InstParams *ip, f32 bpm)
{
    static const f32 DIV[8] = {0.125f, 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};   /* in beats */
    f32 x, send, fb, tgt, wet, room, dry;
    int n, c, i;

    /* TONE (click-free smoothed filter + center crossfade) */
    tone_run(l, r, tone_s, ip->fx[3], &tone_k_s, &tone_w_s, &tone_m_s);

    /* ECHO */
    {
        f32 max_t = H1_FAR(eng_master_fx)() ? 31600.0f : 15800.0f; /* Master FX allows true 3/8 & 1/2 up to 1.43 s; standalone stays bit-exact */
        x = (f32)ip->fx[0] * 0.01f;
        send = x * 0.85f;
        fb = x > 0.0f ? 0.22f + 0.56f * x : (sx_dl ? 0.45f : 0.0f);
        tgt = DIV[ip->fx[1] & 7] * 60.0f / bpm * SRf * 0.5f;
        while (tgt > max_t)
            tgt *= 0.5f;
        if (tgt < 24.0f)
            tgt = 24.0f;
    }
    for (n = 0; n < CTRL; n += 2) {
        f32 in, tl, tr, w;
        send_s += (send - send_s) * 0.02f;
        fb_s += (fb - fb_s) * 0.02f;
        if (send <= 0.0f && send_s < 0.0005f && fb <= 0.0f && fb_s < 0.0005f && !sx_dl) {
            send_s = fb_s = 0.0f;
            echo_t = tgt;                        /* silent ECHO: snap delay time so TIME/mode switch never BLOOPs */
        } else {
            echo_t += (tgt - echo_t) * 0.0012f;
        }
        in = (l[n] + r[n] + l[n + 1] + r[n + 1]) * 0.25f * send_s;
        if (tap_m)
            in += (tap_m[n] + tap_m[n + 1]) * 0.25f * send_s;
        if (sx_dl)
            in += (sx_dl[n] + sx_dr[n] + sx_dl[n + 1] + sx_dr[n + 1]) * 0.25f;
        tl = echo_read(echo_t);
        tr = echo_read(minf(echo_t * 2.0f, 31600.0f));
        echo_lp += (tr * fb_s - echo_lp) * 0.42f;
        w = tanh_fast(in + echo_lp) * 32767.0f;
        if (punch_env[2] == 0.0f) {
            echo_buf[echo_w & (ECHO_N - 1u)] = (int16_t)w;
            echo_w++;
        }
        /* Balanced wide stereo ping-pong cross-mix: equal L/R energy across beats (zero hard-left pull!) */
        {
            f32 wl = tl * 0.72f + tr * 0.42f;
            f32 wr = tr * 0.72f + tl * 0.42f;
            l[n] += (echo_ol + wl) * 0.5f;
            r[n] += (echo_or + wr) * 0.5f;
            l[n + 1] += wl;
            r[n + 1] += wr;
            echo_ol = wl;
            echo_or = wr;
        }
    }

    /* SPACE */
    x = (f32)ip->fx[2] * 0.01f;
    wet = x > 0.0f ? x * (0.25f + 0.55f * x) : 0.0f;
    room = x > 0.0f ? 0.74f + 0.235f * x : 0.74f;
    dry = 1.0f;
    if (sx_rl) {                                 /* a track send comes back at its own level whatever the knob says, */
        if (wet < 0.5f) {                        /* and the knob still sets how much of the whole mix goes in */
            dry = wet * 2.0f;
            wet = 0.5f;
        }
        if (room < 0.85f)
            room = 0.85f;
    }
    if (x <= 0.0f && wet_s < 0.0005f && !sx_rl) {
        wet_s = 0.0f;
        if (rev_dirty) {                         /* scrub stale reverb energy incrementally (~6 blocks) so bringing SPACE back up never bursts */
            uint16_t end = rev_clr_pos + 1024u;
            if (end > (uint16_t)REV_TOTAL) end = (uint16_t)REV_TOTAL;
            for (; rev_clr_pos < end; rev_clr_pos++)
                rev_buf[rev_clr_pos] = 0.0f;
            if (rev_clr_pos >= (uint16_t)REV_TOTAL) {
                for (c = 0; c < 2; c++)
                    for (i = 0; i < NCOMB; i++)
                        comb_f[c][i] = 0.0f;
                rev_clr_pos = 0u;
                rev_dirty = 0u;
            }
        }
        return;
    }
    if (rev_clr_pos > 0u) {                      /* SPACE turned back up mid-scrub: finish zeroing remaining tail cleanly */
        for (; rev_clr_pos < (uint16_t)REV_TOTAL; rev_clr_pos++)
            rev_buf[rev_clr_pos] = 0.0f;
        for (c = 0; c < 2; c++)
            for (i = 0; i < NCOMB; i++)
                comb_f[c][i] = 0.0f;
        rev_clr_pos = 0u;
    }
    rev_dirty = 1u;
    {
        /* Register-cached per-comb/per-allpass loops: bit-exact math with 4x fewer SRAM pointer reloads on Core 0 */
        f32 rev_in[CTRL], rev_rm[CTRL], rev_wt[CTRL], acc[CTRL];
        f32 ws = wet_s, rs = room_s;
        for (n = 0; n < CTRL; n++) {
            f32 in;
            ws += (wet - ws) * 0.002f;
            rs += (room - rs) * 0.002f;
            in = (l[n] + r[n]) * dry * 0.03f + 1e-18f;
            if (tap_m)
                in += tap_m[n] * dry * 0.03f;
            if (sx_rl)
                in += (sx_rl[n] + sx_rr[n]) * 0.03f;
            rev_in[n] = in;
            rev_rm[n] = rs;
            rev_wt[n] = ws;
        }
        wet_s = ws;
        room_s = rs;
        for (c = 0; c < 2; c++) {
            f32 *out = c == 0 ? l : r;
            for (n = 0; n < CTRL; n++)
                acc[n] = 0.0f;
            for (i = 0; i < NCOMB; i++) {
                f32 *b = comb_b[c][i];
                uint16_t k = comb_i[c][i], len = comb_n[c][i];
                f32 f = comb_f[c][i];
                for (n = 0; n < CTRL; n++) {
                    f32 y = b[k];
                    f = y * 0.68f + f * 0.32f;
                    b[k] = rev_in[n] + f * rev_rm[n];
                    if (++k >= len) k = 0;
                    acc[n] += y;
                }
                comb_i[c][i] = k;
                comb_f[c][i] = f;
            }
            for (i = 0; i < NAP; i++) {
                f32 *b = ap_b[c][i];
                uint16_t k = ap_i[c][i], len = ap_n[c][i];
                for (n = 0; n < CTRL; n++) {
                    f32 y = b[k], a = acc[n];
                    b[k] = a + y * 0.5f;
                    acc[n] = y - a;
                    if (++k >= len) k = 0;
                }
                ap_i[c][i] = k;
            }
            for (n = 0; n < CTRL; n++)
                out[n] += acc[n] * rev_wt[n] * 2.2f;
        }
    }
}
