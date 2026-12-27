/* SPDX-License-Identifier: GPL-3.0-only
 * Internal shared state between cold Flash control (core/mach_synth.c, -Os)
 * and hot SRAM DSP renderers (core/mach_synth_dsp.c, -O2 .c1_text). */
#pragma once
#include "mach_synth.h"
#include "bass_voice.h"
#include "drums.h"

#ifndef SYN_EXACT
#define SYN_EXACT 0
#endif

#if defined(H1_DEVICE) && !defined(PLAT_HOST) && !defined(__PI32V2__)
#define __PI32V2__ 1
#endif

#if !SYN_EXACT
#define GB_BLOCK 32
#define GB_SR 44117.6471f
#define GB_WAVE_A_ONLY 1
#define gb_sine bv_sine
#endif

#include "../third_party/sloop3/engine/engine.h"

/* Synth engine families */
enum {
    SYNK_TRIO = 0,
    SYNK_FM,
    SYNK_WHEEL,
    SYNK_DUB,
    SYNK_MACRO,
    SYNK_CHIP
};

typedef struct {
    gb_patch p;             /* SLOOP 3 patch (SYNK_TRIO / FM / WHEEL) */
    int16_t e[8];           /* integer engine params (SYNK_DUB / SYNK_MACRO / SYNK_CHIP) */
    uint8_t env[4];         /* ADSR 0..127 (SYNK_DUB / SYNK_MACRO / SYNK_CHIP) */
    int8_t fenv;            /* filter env mod (SYNK_CHIP RESO ARP) */
    uint8_t fcut, fres, fkey, fty; /* SY CHIP voice filter */
    f32 att_inc, dec_k, sus, rel_k;
    f32 k[8], bend, lfo, cal;
    f32 lamp_f;             /* cached SP_LAMP / 127.0f (zero Flash gb_sp[] reads in hot DSP) */
    f32 fm_r[4];            /* cached FM operator ratios {1, R2, R3, R4} */
    f32 fm_idx_base;        /* cached FM E4 IDX */
    f32 fm_menv_k;          /* cached FM modulator decay k (zero exp2f in fm_render_fast) */
    int32_t fm_fb_q;        /* cached FM Q15 feedback scale */
    uint32_t lfo_ph, age, mac_t, beat_smp;
    uint8_t pre, kind, ok, blk_ok, dist_v;
#if SYN_EXACT
    uint8_t tick;
#endif
} SynTrack;

typedef struct {
    uint32_t ph[3];
    int32_t s[8];
    int32_t env, env_out;
    uint8_t stage, vel;
} SynFelV;

typedef struct {
    f32 ph[4], semi[4], st[2];
    f32 stab_e, inv0, g_prev, hpf_s, env, vel, att;
    uint8_t stage;
} SynDubV;

typedef struct {
    union {
        gb_voice v;
        SynFelV fv;
        SynDubV dv;
    } u;
#if SYN_EXACT
    f32 rem[CTRL];
    uint8_t half;
#endif
    f32 att, dist_st, last_out, last_pitch, last_dt;
    uint8_t trk, pre, kind, active;
} SynVoice;

extern SynTrack syn_trk[NTRK];
extern SynVoice syn_v[NVOICE];

static inline __attribute__((always_inline)) void syn_voice_end(Voice *v)
{
    v->gate = 0;
    v->stage = 4;
    v->env = 0.0f;
}

void syn_dsp_init(void);
void syn_dsp_wheel_reset(int t, const gb_patch *p);
void syn_dsp_wheel_block(int t, const gb_patch *p);
void syn_dsp_wheel_params(int t, const gb_patch *p);
void syn_dsp_wheel_rotor(int t);
void syn_dsp_cache_fm(SynTrack *T);
void syn_dsp_poly_start(SynVoice *sv, const SynTrack *T, int fresh);
void syn_env_run(gb_voice *v, const SynTrack *T, f32 att, float *eb);
void syn_dist(float *l, int v, float *st);
void syn_render_cold(Voice *v, int slot, f32 *out, int n);
void syn_render(Voice *v, const Blk *b, f32 *out, int n);
