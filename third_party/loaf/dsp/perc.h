/* SPDX-License-Identifier: MPL-2.0 */
/* CHOPPAH's snare and hi-hat (PRD K-10): two synthesised voices beside the kick (kick.h), each with six settings
 * (0..1), presets, and a lane of the pattern's 16 steps (the app's). LOAF BREAKER: a third, the CLAP: four bursts of
 * band-passed noise (TUNE its band, SNAP how far apart), then a tail (DECAY); TONE brighter. (The RAVE STAB, the
 * HOOVER and the MELODY that followed it: gone in 0.209, kicks and drums only.)
 *   SNARE  a body of two detuned sines dropping onto TUNE, and noise band-passed by TONE; SNAP is how much noise and
 *          crack against the body; DECAY both their tails; DRIVE a soft clip
 *   HAT    six square oscillators at an 808's ratios (TUNE) against noise (TONE), high-passed at CUT; DECAY from a
 *          tight closed hat to an open one; DRIVE
 * Platform-free, like the break engine: settings from the main loop (perc_set, read once a block), hits at sample
 * offsets in the render. */
#pragma once
#include <stdint.h>

enum { PV_SNARE, PV_HAT, PV_CLAP, PV_STAB, PERC_VOICES };   /* (LOAF BREAKER, 0.209: PV_STAB, the MELODY's place,
                                          * empty: kicks and drums only; kept, perc_t's layout in the saves) */
extern const char *const PERC_VOICE_NAME[PERC_VOICES];
typedef struct {
    float level, tune, decay, tone, snap, drive;   /* 0..1; snap is the hat's CUT */
} perc_voice_t;                          /* 24 bytes */
typedef struct {
    perc_voice_t v[PERC_VOICES];
    float volume;                        /* 0..1: the MIXER's PERC fader */
} perc_t;                                /* 100 bytes (the app saves the clap and the stab apart: perc2_t) */

#define PERC_PRESETS 4u
extern const char *const PERC_PRESET_NAME[PERC_VOICES][PERC_PRESETS];
void perc_preset(perc_voice_t *v, uint32_t voice, uint32_t i);
extern const uint8_t PERC_DEF[PERC_VOICES];   /* (0.9.97: each voice's starting preset, the 909s) */
void perc_defaults(perc_t *p);           /* each voice's first preset, volume 0.8 */
float perc_tune_hz(uint32_t voice, float tune);   /* SNARE 120..400 Hz; HAT the lowest of its six, 100..800 Hz;
                                          * CLAP its band, 700..2440 Hz */
float perc_decay_ms(uint32_t voice, float decay); /* to -40 dB: SNARE 60..700 ms, HAT 15..900 ms, CLAP's tail
                                          * 60..900 ms */

void perc_init(void);
void perc_set(const perc_t *p);          /* main loop: read at the next render */
/* LOAF BREAKER (11 Nov 2026, FLEXOR's industrial snares): each drum's extras, 0..100 each (0: as it always was):
 * PX_DROP the body's pitch drop (the snare: x1.7 .. x6), PX_DTIME its time (3 .. 140 ms), PX_DIRT the saturation
 * (DIRT_*), PX_LIFT the tail lifted (an upward compressor), PX_ROOM a short gated room (its level and its length,
 * 40 .. 540 ms); PX_FX, PX_PRE the app's (BEGINNER's FX, the preset), PX_RSV spare */
enum { PX_DROP, PX_DTIME, PX_DIRT, PX_LIFT, PX_ROOM, PX_FX, PX_PRE, PX_RSV, PX_N };
enum { DIRT_SOFT, DIRT_HARD, DIRT_FOLD, DIRT_BITS, DIRT_N };
extern const char *const DIRT_NAME[DIRT_N];
void perc_set_x(uint32_t voice, const uint8_t *x);   /* main loop: read at the next render */
/* LOAF BREAKER (0.9.45, FLEXOR: the site's IMPORT page): a drum's own sample, IMA ADPCM (adpcm.h) of len samples at
 * rate Hz, read where it lies (flash) as it plays; 0: none. It sounds instead of the synthesis while the voice's
 * PX_RSV is PX_SAMPLE: TUNE its pitch (+-12 semitones, 0.5 as recorded), DECAY a fade (all the way up: none), TONE a
 * low-pass (left) or a high-pass (right), then DRIVE, DIRT, LIFT, ROOM and LEVEL as the synthesised */
#define PX_SAMPLE 0xA1u
void perc_set_sample(uint32_t voice, const uint8_t *adpcm, uint32_t len, uint32_t rate);
float perc_sample_ms(float decay);       /* (the sample's fade, to -40 dB: 30 .. 1530 ms; 0: none) */
/* LOAF BREAKER (28 Nov 2026, FLEXOR: "crée un SNARE LAB ... layer le snare avec un clap ... un système de fabrication
 * de snares"): the snare's building blocks, each snare memory's, SNL_N bytes; all 0: the snare as it always sounded,
 * bit for bit. The int8 ones signed around as it always was (0 the same).
 *   CRACK   SNL_CRACK a burst of band-passed noise on the hit, SNL_CTONE its band (1 .. 12 kHz), SNL_CTIME its time
 *           (1 .. 30 ms), SNL_RIM a rim's knock (a clipped sine at 6.3 times the body's note, ~12 ms)
 *   BODY    SNL_WAVE SINE (as always), TRI, SQUARE, FM; SNL_RATIO the second's pitch over the first's, int8 semitones
 *           from x1.62; SNL_BDEC its decay, int8 (x 2^(n / 25)); SNL_BMIX the second's share, int8 (0.4 + n x 0.008)
 *   NOISE   SNL_WIDTH its band wider or narrower, int8 (each edge 2^(n / 40)); SNL_RING a ringing resonance on it,
 *           SNL_RHZ its pitch (150 .. 1500 Hz); SNL_NDEC its decay, int8 (x 2^(n / 25))
 *   CLAP    a clap layered in the snare's voice: SNL_CLAP its level (0 none), SNL_CTUNE its band, SNL_CSPRD its
 *           bursts' spread, SNL_CDEC its tail (as the CLAP's TUNE, SNAP, DECAY, 0..100); SNL_CDEL its delay, 0..40 ms
 *           (a flam), SNL_CTONE2 its tone, SNL_CBURST its bursts (0: 4, as the clap; 1..8), SNL_GLUE 0 through the
 *           snare's DRIVE and DIRT with it, 1 clean beside it
 *   GATE    SNL_GATE the snare cut at 15 .. 480 ms (0 never), SNL_GFADE its fade (1 .. 81 ms), SNL_HOLD the noise held
 *           0 .. 120 ms before it falls, SNL_CURVE the noise's fall EXP (as always), LINEAR, SWELL (rising over HOLD,
 *           then falling fast) */
enum { SNL_CRACK, SNL_CTONE, SNL_CTIME, SNL_RIM, SNL_WAVE, SNL_RATIO, SNL_BDEC, SNL_BMIX, SNL_WIDTH, SNL_RING,
       SNL_RHZ, SNL_NDEC, SNL_CLAP, SNL_CTUNE, SNL_CSPRD, SNL_CDEC, SNL_CDEL, SNL_CTONE2, SNL_CBURST, SNL_GLUE,
       SNL_GATE, SNL_GFADE, SNL_HOLD, SNL_CURVE, SNL_N };
enum { SNW_SINE, SNW_TRI, SNW_SQUARE, SNW_FM, SNW_N };
enum { SNC_EXP, SNC_LINEAR, SNC_SWELL, SNC_N };
/* LOAF BREAKER (29 Nov 2026, FLEXOR: "on va faire un hi-hat et un clap lab ... avec plein de façons de les modifier, de
 * les transformer"): the HAT LAB and the CLAP LAB, as the snare's: each memory's PL_N bytes, all 0 as it always was.
 *   HAT   METAL: HHL_WAVE SQUARE (as always), PULSE, TRI, RING (the squares multiplied in pairs); HHL_SPREAD the six
 *         ratios stretched or squeezed, int8 (each r^(1 + n / 100)); HHL_DETUNE them pulled apart; HHL_VOICES 2..6 (0: 6)
 *         FILTER: HHL_BAND a resonant band (1.5 .. 7 kHz, 0 none), HHL_RESO its peak, HHL_LPF a low-pass (18 .. 2.7 kHz,
 *         0 none), HHL_GRIT the noise held 1 .. 11 samples (grainy)
 *         CRACK: HHL_CRACK, HHL_CTONE, HHL_CTIME as the snare's, HHL_PING a high knock (9 times the hat's note)
 *         MOVE: HHL_SHIM a tremolo's depth, HHL_RATE its speed (4 .. 64 Hz), HHL_SWEEP the cut swept up from lower (a zip),
 *         HHL_SWTIME its time (5 .. 200 ms)
 *         GATE: as the snare's on the hat's whole tail
 *   CLAP  BURSTS: CPL_BURST 1..8 (0: 4), CPL_SHAPE EVEN (as always), TIGHT (each gap shorter), LOOSE (longer), HUMAN
 *         (uneven), CPL_BDEC each burst's length, int8, CPL_FIRST the first burst's level, int8
 *         BAND: CPL_WIDTH its band narrower / wider, int8, CPL_RESO a peak at its note, CPL_BAND2 a second band (500 Hz ..
 *         7 kHz, 0 none), CPL_B2MIX its level
 *         CRACK: CPL_CRACK, CPL_CTONE, CPL_CTIME as the snare's, CPL_SLAP a knock at the band's note
 *         BODY: CPL_THUMP a low sine under it, CPL_THTUNE its note (60 .. 300 Hz), CPL_THDEC its length (10 .. 300 ms),
 *         CPL_TTONE the tail darker
 *         GATE: as the snare's */
#define PL_N 24u                         /* (every lab's bytes, the snare's SNL_N too) */
enum { HHL_WAVE, HHL_SPREAD, HHL_DETUNE, HHL_VOICES, HHL_BAND, HHL_RESO, HHL_LPF, HHL_GRIT, HHL_CRACK, HHL_CTONE,
       HHL_CTIME, HHL_PING, HHL_SHIM, HHL_RATE, HHL_SWEEP, HHL_SWTIME, HHL_GATE, HHL_GFADE, HHL_HOLD, HHL_CURVE, HHL_N };
enum { HHW_SQUARE, HHW_PULSE, HHW_TRI, HHW_RING, HHW_N };
enum { CPL_BURST, CPL_SHAPE, CPL_BDEC, CPL_FIRST, CPL_WIDTH, CPL_RESO, CPL_BAND2, CPL_B2MIX, CPL_CRACK, CPL_CTONE,
       CPL_CTIME, CPL_SLAP, CPL_THUMP, CPL_THTUNE, CPL_THDEC, CPL_TTONE, CPL_GATE, CPL_GFADE, CPL_HOLD, CPL_CURVE, CPL_N };
enum { CPS_EVEN, CPS_TIGHT, CPS_LOOSE, CPS_HUMAN, CPS_N };
void perc_set_lab(uint32_t voice, const uint8_t *l);   /* main loop: a drum's lab (PL_N bytes), read at the next render */
float perc_lab_ms(uint32_t voice, const uint8_t *l, float ms);   /* the drum's DECAY (ms) as its lab makes it */
void perc_hit(uint32_t voice);           /* main loop (a MIDI note): at the next render */
/* render: n samples into out (overwritten); hits at the sample offsets at[0..nat-1] (rising), who[k] the voices
 * (bit PV_*) hit there */
void perc_render(float *out, uint32_t n, const uint16_t *at, const uint8_t *who, uint32_t nat);
void perc_speed(const float *sp);        /* LOAF BREAKER: the VINYL BREAK's, as kick_speed */
/* main loop: one hit of the voice as the screen draws it, offline: px[i] the peak (0..height) of the ith of n columns
 * over its first ms milliseconds, at its level (not the volume) */
void perc_shape(uint32_t voice, const perc_voice_t *v, uint8_t *px, uint32_t n, uint32_t ms, uint32_t height);
/* LOAF BREAKER: one hit drawn as its wave (the drums' big view): px[i] the ith column's sample furthest from 0, signed
 * (-height .. +height), over its first ms milliseconds */
void perc_wave(uint32_t voice, const perc_voice_t *v, int8_t *px, uint32_t n, uint32_t ms, uint32_t height);
/* LOAF BREAKER (0.9.83): the same pictures a slice at a time, as kick_pic_*: 1 when done */
void perc_pic_start(uint32_t voice, const perc_voice_t *v, uint32_t rgb, uint8_t (*col)[4], uint8_t *px, int8_t *wv,
                    uint32_t n, uint32_t ms, uint32_t height);
int perc_pic_step(uint32_t ticks);
void perc_rgb(uint32_t voice, const perc_voice_t *v, uint8_t (*col)[4], uint32_t n, uint32_t ms);   /* (LOAF
                                          * BREAKER: lows, mids, highs, peak a column, as kick_rgb) */
