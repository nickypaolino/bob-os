/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP 3's synthesised drum voice and its 606 kit (isod89, https://github.com/isod89/sloop3-fm1, 3.4.4, commit c49c4b9):
 * an excerpt, word for word, of core/gb.h, engine/engine.h, engine/drum.h, engine/drumkits.c and engine/drum.c. bobOS changed
 * what is marked "bobOS": the voice and the patch hold only what the drum voice reads, and there is one kit, no samples.
 * tests/drums/slp_ref.c compares it with the whole of SLOOP 3, sample for sample. */
#pragma once
#include <stdint.h>
#define GB_BLOCK 32                              /* bobOS: its block (gb.h: "a power of two, 16..256") */
#define GB_SR 44100.0f
#define GB_ISR (1.0f / GB_SR)
#define GB_INLINE static inline __attribute__((always_inline))
#define GB_HOT
#define GB_SMALL
GB_INLINE float gb_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
GB_INLINE float gb_minf(float a, float b) { return a < b ? a : b; }
GB_INLINE float gb_exp2f(float x)
{
    if (x < -31.0f) return 0.0f;
    if (x > 31.0f) x = 31.0f;
    int i = (int)x; if ((float)i > x) i--;          /* floor */
    float f = x - (float)i;                         /* 0..1 */
    float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * (0.00133336f +
              f * (0.00015404f + f * (0.00001525f + f * 0.00000132f)))))));
    union { float f; uint32_t u; } v; v.f = p;
    v.u += (uint32_t)i << 23;                       /* scale by 2^i through the exponent */
    return v.f;
}
GB_INLINE float gb_note_hz(float note) { return 440.0f * gb_exp2f((note - 69.0f) * (1.0f / 12.0f)); }
GB_INLINE float gb_db(float db) { return gb_exp2f(db * 0.16609640f); }   /* 10^(db/20) = 2^(db * log2(10)/20) */
GB_INLINE float gb_sin_turn(float t)
{
    t -= (float)(int)t; if (t < 0.0f) t += 1.0f;
    float x = t < 0.5f ? t : t - 0.5f, s = t < 0.5f ? 1.0f : -1.0f;  /* half wave */
    x = x < 0.25f ? x : 0.5f - x;                                    /* quarter wave, 0..0.25 */
    float z = x * 4.0f, z2 = z * z;                                  /* 0..1 */
    return s * z * (1.5707963f + z2 * (-0.6459641f + z2 * (0.0796926f + z2 * (-0.0046817f + z2 * 0.0001604f))));
}
#define GB_TINY 1e-9f
__attribute__((noinline)) static float gb_flush(float x) { return (x < GB_TINY && x > -GB_TINY) ? 0.0f : x; }
#define GB_DDEC(b) ((int)(int8_t)((uint8_t)((uint8_t)(b) << 5)) >> 5)
static inline int gb_dlev(int8_t b) { int x = ((uint8_t)b >> 3) ^ (GB_DDEC(b) < 0 ? 31 : 0); return x & 16 ? x - 32 : x; }
GB_INLINE float gb_tan_pi(float x) { float c = gb_sin_turn(0.5f * x + 0.25f); return gb_sin_turn(0.5f * x) / (c > 1e-4f ? c : 1e-4f); }
GB_INLINE float gb_softclip(float x) { x = x > 1.5f ? 1.5f : x < -1.5f ? -1.5f : x; return x - x * x * x * (4.0f / 27.0f); }   /* (flat at +-1 past 1.5) */
GB_INLINE float gb_cut_hz(float v) { return 30.0f * gb_exp2f(v * (9.0588936f / 127.0f)); } /* 30 x 533^(v/127) */
typedef struct {
    uint8_t wave, src;
    uint16_t note16;            /* the tone's pitch (METAL, CYM: their base), MIDI note x 16 */
    uint8_t bend, bt, hold, decay, tlev, t2, t2lev, click, nlev, nhold, ndec, flt, fcut;
    int8_t fenv;
    uint8_t hpf, chip, drive;   /* hpf: 0 off; chip: the CHIP clock's MIDI note */
    int8_t qdb;                 /* its level, quarter dB */
} gb_dsnd;
enum { DW_NONE, DW_SINE, DW_TRI, DW_SQUARE, DW_FM, DW_BELL };
enum { DN_NONE, DN_WHITE, DN_METAL, DN_CYM, DN_CHIP, DN_CLAP = 0x10 };
/* bobOS: gb_voice and gb_patch as far as the drum voice reads them */
typedef struct { uint8_t note; float vel; uint32_t seed; struct {
        struct {                        /* DRUM, a synthesised kit's sound (drum.h) */
            uint8_t smp, crush, bursts, fmode;
            gb_dsnd d;
            int16_t holdn;
            uint32_t ph, ph2, ph3, inc, mph[6], minc[6], t, hold, nhold, rnd, lfsr, cacc, cinc;
            float pe, kpe, amp, ka, nz, kn, ck, base, cut, f1, f2, fk, a1, a2, a3, hp1, hp2, ahp, cprev, held, gain;
        } drum;
    } s; } gb_voice;
typedef struct { int e[4]; int8_t dtune[16], ddec[16]; } gb_patch;   /* e: KIT, TUNE, DECAY, DRIVE */
#define gb_ev(p, k) ((p)->e[k])
static const int8_t DK_IDX[8] = { -26, -17, -10, -4, 0, 6, 13, 21 };
static const float DK_HOLD[8] = { 0.25f, 0.398f, 0.602f, 0.801f, 1.0f, 1.398f, 2.0f, 3.0f };
static const int16_t METAL[6] = { 0, 109, 163, 259, 268, 377 };
/* bobOS: the 606 kit alone (gb_dkits "606": gb_dsnds 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 12, 13, 14, 15) */
static const gb_dsnd KC[1][16] = {{
    { 1, 0, 552, 18, 36, 3, 70, 124, 0, 0, 20, 0, 0, 44, 0, 127, 0, 0, 0, 36, 16 },
    { 1, 0, 512, 18, 36, 5, 79, 124, 0, 0, 14, 0, 0, 44, 0, 127, 0, 0, 0, 36, 12 },
    { 2, 1, 912, 3, 13, 0, 50, 80, 54, 50, 24, 104, 0, 60, 43, 89, 0, 0, 0, 0, 31 },
    { 0, 17, 694, 0, 26, 0, 57, 0, 0, 0, 0, 122, 0, 73, 98, 74, 0, 61, 0, 0, 52 },
    { 0, 2, 958, 0, 26, 0, 57, 0, 0, 0, 8, 116, 0, 34, 114, 117, 0, 114, 0, 0, 82 },
    { 0, 2, 958, 0, 26, 0, 57, 0, 0, 0, 0, 110, 5, 71, 114, 117, 0, 113, 0, 0, 68 },
    { 0, 2, 942, 0, 26, 0, 57, 0, 0, 0, 8, 116, 0, 34, 114, 117, 0, 114, 0, 0, 82 },
    { 2, 1, 1478, 0, 0, 0, 28, 92, 47, 70, 40, 40, 0, 3, 102, 90, 0, 0, 0, 0, 24 },
    { 2, 1, 947, 4, 13, 0, 50, 84, 48, 60, 30, 96, 0, 60, 74, 104, 0, 0, 0, 0, 19 },
    { 1, 0, 806, 4, 34, 3, 69, 114, 0, 0, 12, 0, 0, 44, 0, 127, 0, 0, 0, 0, 9 },
    { 1, 0, 912, 4, 34, 3, 67, 112, 0, 0, 12, 0, 0, 44, 0, 127, 0, 0, 0, 0, 8 },
    { 0, 2, 998, 0, 26, 0, 57, 0, 0, 0, 0, 104, 0, 99, 75, 107, 0, 0, 0, 0, 29 },
    { 0, 2, 960, 0, 26, 0, 57, 0, 0, 0, 12, 104, 0, 106, 154, 104, 0, 93, 0, 0, 18 },
    { 0, 1, 694, 0, 26, 0, 57, 0, 0, 0, 0, 96, 6, 46, 74, 111, 0, 0, 0, 0, 7 },
    { 1, 0, 1007, 3, 31, 2, 73, 116, 48, 30, 24, 0, 0, 44, 0, 127, 0, 0, 0, 0, -1 },
    { 5, 0, 1161, 0, 0, 3, 77, 108, 0, 0, 0, 0, 0, 44, 134, 90, 0, 0, 0, 0, 21 },
}};
static const uint8_t kc_crush[1] = {0};
GB_INLINE float tk(int idx) { idx = idx < 0 ? 0 : idx > 127 ? 127 : idx; return 5.0f * gb_exp2f((float)idx * (9.6438562f / 127.0f)); }  /* ms */
GB_INLINE float kdec(int idx) { return gb_exp2f(-9.9657843f / (tk(idx) * 0.001f * GB_SR)); }   /* -60 dB in that time */
GB_INLINE uint32_t pinc(float note) { return (uint32_t)(gb_note_hz(gb_clampf(note, 0.0f, 127.9375f)) * GB_ISR * 4294967296.0f); }
static float onepole(int idx) { float g = gb_tan_pi(gb_minf(gb_cut_hz((float)idx) * GB_ISR, 0.49f)); return g / (1.0f + g); }
static void svf_coef(gb_voice *v)
{
    float c = gb_clampf(v->s.drum.cut + v->s.drum.pe * (float)v->s.drum.d.fenv, 0.0f, 127.0f);
    float g = gb_tan_pi(gb_minf(gb_cut_hz(c) * GB_ISR, 0.49f)), k = v->s.drum.fk;
    v->s.drum.a1 = 1.0f / (1.0f + g * (g + k)); v->s.drum.a2 = g * v->s.drum.a1; v->s.drum.a3 = g * v->s.drum.a2;
}
#define GB_DRUM_GAIN 1.5f
#define GB_KICK_GAIN 1.41f
GB_SMALL static void drum_start(gb_voice *v, const gb_patch *p, int fresh)
{
    int lane = v->note & 15, kit = gb_ev(p, 0), tune = gb_ev(p, 1) + p->dtune[lane];
    int ds = gb_ev(p, 2) + GB_DDEC(p->ddec[lane]); ds = ds < -4 ? -4 : ds > 3 ? 3 : ds;
    float vel = v->vel, lg = vel * (lane < 2 ? GB_DRUM_GAIN * GB_KICK_GAIN : GB_DRUM_GAIN);   /* (3.4.0) the hit's gain */
    { int dl = gb_dlev(p->ddec[lane]); if (dl) lg *= gb_db((float)dl); }   /* (3.4.2, #25) the sound's own level */
    int slot = 0; (void)kit;                                     /* bobOS: one kit, no samples */
    int cont = !fresh && (lane == 4 || lane == 5) && (v->s.drum.nz > 0.0f || v->s.drum.t > 0u);
    if (!cont) memset(&v->s.drum, 0, sizeof v->s.drum);
    else { v->s.drum.t = 0u; v->s.drum.ph = v->s.drum.ph2 = v->s.drum.ph3 = 0u; v->s.drum.cacc = 0u; }
    if (slot < 0) { v->s.drum.smp = 2; return; }                  /* (a kit not at hand during a save: silent) */
    const gb_dsnd *d = &KC[slot][lane];
    v->s.drum.d = *d; v->s.drum.crush = kc_crush[slot];
    int dk = DK_IDX[ds + 4];
    float hs = DK_HOLD[ds + 4];
    v->s.drum.base = (float)d->note16 * (1.0f / 16.0f) + (float)tune;
    v->s.drum.pe = d->bend || d->fenv ? 1.0f : 0.0f;
    v->s.drum.kpe = kdec(d->bt);
    v->s.drum.amp = d->wave ? (float)d->tlev * (1.0f / 127.0f) : 0.0f;
    v->s.drum.ka = kdec(d->decay + dk);
    v->s.drum.hold = (uint32_t)((float)d->hold * 0.002f * GB_SR * hs);
    int clap = (d->src & DN_CLAP) != 0;
    v->s.drum.nz = (d->src & 15) ? (float)d->nlev * (1.0f / 127.0f) : 0.0f;
    v->s.drum.kn = clap ? kdec(12) : kdec(d->ndec + dk);         /* the clap: short bursts first */
    v->s.drum.nhold = clap ? 0u : (uint32_t)((float)d->nhold * 0.002f * GB_SR * hs);
    v->s.drum.bursts = (uint8_t)(clap ? 1 : 4);
    v->s.drum.ck = (float)d->click * (1.0f / 127.0f);
    v->s.drum.fmode = d->flt & 7u;
    v->s.drum.fk = 2.0f - (float)(d->flt >> 3) * (245.0f / 4096.0f);
    v->s.drum.cut = (float)d->fcut + (vel * 127.0f - 110.0f) * (40.0f / 256.0f);   /* softer is darker */
    int hpf = d->hpf;
    if (!d->wave && tune) {                                       /* no tone: TUNE moves its brightness */
        float co = (float)tune * 1.1689453f;
        v->s.drum.cut += co;
        if (hpf) { hpf += (int)co; hpf = hpf < 1 ? 1 : hpf > 127 ? 127 : hpf; }
    }
    v->s.drum.ahp = d->hpf ? onepole(hpf) : 0.0f;
    if (v->s.drum.fmode & 3u) svf_coef(v);
    if (!cont) {
        v->s.drum.rnd = 0x9E3779B9u ^ ((uint32_t)v->note * 2654435761u) ^ v->seed;
        v->s.drum.lfsr = 0x4001u;
    }
    if (d->chip) {
        float c = gb_note_hz((float)d->chip) * 8.0f * GB_ISR * 4294967296.0f;
        v->s.drum.cinc = c >= 4294967040.0f ? 0xFFFFFFFFu : (uint32_t)c;
    }
    for (int i = 0; i < 6; i++) v->s.drum.minc[i] = pinc(v->s.drum.base + (float)METAL[i] * (1.0f / 16.0f));
    v->s.drum.inc = pinc(v->s.drum.base + v->s.drum.pe * (float)d->bend);
    v->s.drum.gain = lg * gb_db((float)d->qdb * 0.25f);
    v->s.drum.holdn = 0; v->s.drum.held = 0.0f;
    (void)dk;
}
GB_INLINE float wsin(uint32_t ph) { return gb_sin_turn((float)ph * (1.0f / 4294967296.0f)); }
GB_INLINE float white(uint32_t *r) { uint32_t x = *r; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *r = x; return (float)(int32_t)x * (0.5f / 2147483648.0f); }
#define SUB 16                                   /* the pitch and the filter's sweep: every 16 samples */
GB_HOT static int synth_render(gb_voice *v, const gb_patch *p, float *out)
{
    const gb_dsnd *d = &v->s.drum.d;
    int wave = d->wave, src = d->src & 15, clap = (d->src & DN_CLAP) != 0, fmode = v->s.drum.fmode & 3, fall = v->s.drum.fmode & 4;
    float drive = d->drive || gb_ev(p, 3) ? (16.0f + (float)(d->drive + gb_ev(p, 3))) * (1.0f / 16.0f) : 0.0f;
    int crush = v->s.drum.crush, bits = crush & 15, hold = (crush >> 4) + 1;
    float q = (float)(1 << bits) * (1.0f / 32768.0f), iq = 1.0f / q;
    float t2r = (float)d->t2 * (1.0f / 32.0f), t2l = (float)d->t2lev * (1.0f / 127.0f), nlev = (float)d->nlev * (1.0f / 127.0f);
    float pe = v->s.drum.pe, kpe = v->s.drum.kpe, amp = v->s.drum.amp, ka = v->s.drum.ka, nz = v->s.drum.nz, kn = v->s.drum.kn;
    float ck = v->s.drum.ck, f1 = v->s.drum.f1, f2 = v->s.drum.f2, hp1 = v->s.drum.hp1, hp2 = v->s.drum.hp2, ahp = v->s.drum.ahp;
    float cprev = v->s.drum.cprev, held = v->s.drum.held, gain = v->s.drum.gain, fk = v->s.drum.fk;
    uint32_t ph = v->s.drum.ph, ph2 = v->s.drum.ph2, ph3 = v->s.drum.ph3, t = v->s.drum.t, hl = v->s.drum.hold, nh = v->s.drum.nhold;
    uint32_t rnd = v->s.drum.rnd, lfsr = v->s.drum.lfsr, cacc = v->s.drum.cacc, cinc = v->s.drum.cinc;
    int holdn = v->s.drum.holdn, bursts = v->s.drum.bursts;
    float kp16 = kpe; for (int i = 0; i < 4; i++) kp16 *= kp16;                 /* (kpe^16: a sub-block's fall) */
    for (int i0 = 0; i0 < GB_BLOCK; i0 += SUB) {
        uint32_t inc = v->s.drum.inc, inc1 = pinc(v->s.drum.base + pe * kp16 * (float)d->bend);
        int32_t di = ((int32_t)(inc1 - inc)) / SUB;
        if (fmode && d->fenv) { v->s.drum.pe = pe; svf_coef(v); }
        float a1 = v->s.drum.a1, a2 = v->s.drum.a2, a3 = v->s.drum.a3;
        for (int i = i0; i < i0 + SUB; i++) {
            float tone = 0.0f, n = 0.0f, x;
            if (wave) {
                switch (wave) {
                case DW_SINE: tone = wsin(ph); break;
                case DW_TRI: { float u = (float)ph * (1.0f / 4294967296.0f); tone = u < 0.5f ? 4.0f * u - 1.0f : 3.0f - 4.0f * u; } break;
                case DW_SQUARE: tone = (int32_t)ph < 0 ? -0.732f : 0.732f; break;
                case DW_FM:                                     /* ratio 1.40625: metallic, the index follows the tone */
                    tone = gb_sin_turn((float)ph * (1.0f / 4294967296.0f) + 0.5f * wsin(ph2) * amp);
                    ph2 += inc + (inc >> 2) + (inc >> 3) + (inc >> 5);
                    break;
                default:                                        /* BELL: two squares, 1 : 1.484 */
                    tone = ((int32_t)ph < 0 ? -0.366f : 0.366f) + ((int32_t)ph2 < 0 ? -0.366f : 0.366f);
                    ph2 += inc + (inc >> 1) - (inc >> 6);
                    break;
                }
                ph += inc;
                tone *= amp;
                if (d->t2) { ph3 += (uint32_t)((float)inc * t2r); tone += wsin(ph3) * amp * amp * t2l; }
            }
            if (src) {
                if (src == DN_WHITE) n = white(&rnd);
                else if (src == DN_CHIP) {
                    uint32_t c0 = cacc; cacc += cinc;
                    if (cacc < c0 || cinc == 0xFFFFFFFFu) { uint32_t b = (lfsr ^ (lfsr >> 1)) & 1u; lfsr = (lfsr >> 1) | (b << 14); }
                    n = (lfsr & 1u) ? 0.61f : -0.61f;
                } else {                                        /* METAL / CYM */
                    uint32_t c = 0;
                    for (int j = 0; j < 6; j++) { v->s.drum.mph[j] += v->s.drum.minc[j]; c += v->s.drum.mph[j] >> 31; }
                    n = (float)c * (9600.0f / 32768.0f) - (28800.0f / 32768.0f);
                    if (src == DN_CYM) n += 0.5f * white(&rnd);
                }
                if (wave == DW_BELL) { n += tone; tone = 0.0f; }
                if (ahp > 0.0f) { hp1 += (n - hp1) * ahp; n -= hp1; hp2 += (n - hp2) * ahp; n -= hp2; }
                n *= nz;
                if (clap) n *= 2.0f;
            }
            if (ck > 1e-5f) { float w = white(&rnd); n += (w - cprev) * ck; cprev = w; ck *= 0.96982f; }
            x = fall ? tone + n : n;
            if (fmode) {
                float v3 = x - f2, v1 = a1 * f1 + a2 * v3, v2 = f2 + a2 * f1 + a3 * v3;
                f1 = gb_clampf(2.0f * v1 - f1, -4.5f, 4.5f); f2 = gb_clampf(2.0f * v2 - f2, -4.5f, 4.5f);
                x = fmode == 1 ? v2 : fmode == 2 ? v1 : x - fk * v1 - v2;
            }
            if (!fall) x += tone;
            if (drive > 0.0f) x = gb_softclip(x * drive);
            if (crush) { if (--holdn <= 0) { holdn = hold; held = (float)(int32_t)(x * iq + (x < 0.0f ? -0.999f : 0.0f)) * q; } x = held; }
            out[i] = x * gain;
            if (hl) hl--; else amp *= ka;
            if (bursts < 4 && t >= 420u * (uint32_t)bursts) {   /* the clap: bursts at 0, 9.5, 19 ms, the 4th is the tail */
                nz = nlev;
                if (++bursts == 4) {
                    int ds = gb_ev(p, 2) + GB_DDEC(p->ddec[v->note & 15]); ds = ds < -4 ? -4 : ds > 3 ? 3 : ds;
                    kn = kdec(d->ndec + DK_IDX[ds + 4]); nh = (uint32_t)((float)d->nhold * 0.002f * GB_SR);
                }
            }
            if (nh) nh--; else nz *= kn;
            t++;
            inc += (uint32_t)di;
        }
        pe *= kp16;
        v->s.drum.inc = inc1;
    }
    v->s.drum.pe = gb_flush(pe); v->s.drum.amp = gb_flush(amp); v->s.drum.nz = gb_flush(nz); v->s.drum.ck = gb_flush(ck);
    v->s.drum.f1 = gb_flush(f1); v->s.drum.f2 = gb_flush(f2); v->s.drum.hp1 = gb_flush(hp1); v->s.drum.hp2 = gb_flush(hp2);
    v->s.drum.cprev = cprev; v->s.drum.held = held; v->s.drum.kn = kn;
    v->s.drum.ph = ph; v->s.drum.ph2 = ph2; v->s.drum.ph3 = ph3; v->s.drum.t = t; v->s.drum.hold = hl; v->s.drum.nhold = nh;
    v->s.drum.rnd = rnd; v->s.drum.lfsr = lfsr; v->s.drum.cacc = cacc; v->s.drum.holdn = (int16_t)holdn; v->s.drum.bursts = (uint8_t)bursts;
    if (bursts < 4) return 1;
    return hl || amp > 2.5e-4f || nz > 2.5e-4f || ck > 2.5e-4f;
}
