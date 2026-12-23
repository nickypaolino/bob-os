/* SPDX-License-Identifier: MPL-2.0 */
/* IMA ADPCM (4 bits a sample): how the break bank keeps breaks in flash (PRD 8.2, 8.3). Low nibble first.
 * tools/prep_breaks.py has the matching encoder. */
#pragma once
#include <stdint.h>

typedef struct {
    int16_t pred;
    uint8_t index;                       /* 0..88 */
    uint8_t rsv;
} adpcm_state_t;

/* decodes n samples from src (n / 2 bytes, rounded up) into dst, carrying the state */
void adpcm_decode(adpcm_state_t *st, const uint8_t *src, int16_t *dst, uint32_t n);
/* LOAF BREAKER (0.9.45): sample i of src decoded, the state carried (i rising one at a time from 0, the state {0, 0}):
 * the imported drum samples, read from flash as they play */
int16_t adpcm_at(adpcm_state_t *st, const uint8_t *src, uint32_t i);
/* LOAF BREAKER (17 Dec 2026): a break's samples read in order, n at a time, into dst (0: decoded and let go), from *p,
 * the byte holding the next one, both *p and st carried. st->rsv says where in *p: plain IMA ADPCM, 0 its low nibble,
 * 1 its high one; ADPCM_HUF | b the bank built into the image's nibbles Huffman-coded (tools/prep_breaks.py), b the
 * next bit (from the lowest), huf the code's table: for each value of the next ADPCM_HUF_W bits (the first lowest) the
 * nibble they begin with | its length << 4 (no code longer). The same samples either way, bit for bit */
#define ADPCM_HUF 0x80u
#define ADPCM_HUF_W 6u
void adpcm_read(adpcm_state_t *st, const uint8_t **p, const uint8_t *huf, int16_t *dst, uint32_t n);
