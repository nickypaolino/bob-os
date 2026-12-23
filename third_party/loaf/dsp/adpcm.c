/* SPDX-License-Identifier: MPL-2.0 */
/* IMA ADPCM decoder (adpcm.h), from the IMA/DVI ADPCM recommendation (1992). */
#include "adpcm.h"

static const int8_t INDEX_ADJ[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
static const int16_t STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767};

static inline int16_t nibble(adpcm_state_t *st, uint32_t code)
{
    int32_t step = STEP[st->index], diff = step >> 3, p = st->pred, idx = (int32_t)st->index + INDEX_ADJ[code];
    if (code & 4u)
        diff += step;
    if (code & 2u)
        diff += step >> 1;
    if (code & 1u)
        diff += step >> 2;
    p += (code & 8u) ? -diff : diff;
    st->pred = (int16_t)(p > 32767 ? 32767 : p < -32768 ? -32768 : p);
    st->index = (uint8_t)(idx < 0 ? 0 : idx > 88 ? 88 : idx);
    return st->pred;
}

void adpcm_decode(adpcm_state_t *st, const uint8_t *src, int16_t *dst, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        dst[i] = nibble(st, (i & 1u) ? (uint32_t)(src[i >> 1] >> 4) : (uint32_t)(src[i >> 1] & 15u));
}

int16_t adpcm_at(adpcm_state_t *st, const uint8_t *src, uint32_t i)
{
    return nibble(st, (i & 1u) ? (uint32_t)(src[i >> 1] >> 4) : (uint32_t)(src[i >> 1] & 15u));
}

/* (17 Dec 2026) adpcm_read's reader: the state in registers, the clamps as the FM-1's compiler likes them (smin / smax,
 * the index never under -1: its sign as a mask), the same arithmetic as nibble's; dst always written (adpcm_read lets
 * a skip go through a buffer of its own). On the FM-1 a sample costs less than in adpcm_decode, coded or not (pi32v2,
 * the loops' instructions a sample: coded 37, and 4 more for each byte taken in, one every 2.2 samples on the bank,
 * 38.8 in all; plain 34; adpcm_decode 41, adpcm_at's calls more) */
static inline void ima(int32_t *pr, int32_t *ix, uint32_t c)
{
    int32_t step = STEP[*ix], diff = step >> 3, p, i;
    if (c & 4u)
        diff += step;
    if (c & 2u)
        diff += step >> 1;
    if (c & 1u)
        diff += step >> 2;
    p = *pr + ((c & 8u) ? -diff : diff);
    p = p > 32767 ? 32767 : p;
    *pr = p < -32768 ? -32768 : p;
    i = *ix + INDEX_ADJ[c];
    i &= ~(i >> 31);                     /* (0 when -1, its only value under 0) */
    *ix = i > 88 ? 88 : i;
}
static void rd(adpcm_state_t *st, const uint8_t **pp, const uint8_t *t, int16_t *dst, uint32_t n)
{
    int32_t pr = st->pred, ix = st->index;
    const uint8_t *p = *pp;
    uint32_t m = st->rsv;
    if (m & ADPCM_HUF) {
        uint32_t nb = 8u - (m & 7u), bb = (uint32_t)*p++ >> (m & 7u);
        do {                             /* (bb: the bits taken in and not used yet, nb of them, the next lowest) */
            uint32_t e;
            if (nb < ADPCM_HUF_W) {
                bb |= (uint32_t)*p++ << nb;
                nb += 8u;
            }
            e = t[bb & ((1u << ADPCM_HUF_W) - 1u)];
            bb >>= e >> 4;
            nb -= e >> 4;
            ima(&pr, &ix, e & 15u);
            *dst++ = (int16_t)pr;
        } while (--n);
        p -= (nb + 7u) >> 3;             /* (back to the byte holding the first bit not used) */
        m = ADPCM_HUF | ((8u - (nb & 7u)) & 7u);
    } else
        do {
            uint32_t c = *p;
            if (m) {
                c >>= 4;
                p++;
            } else
                c &= 15u;
            m ^= 1u;
            ima(&pr, &ix, c);
            *dst++ = (int16_t)pr;
        } while (--n);
    st->pred = (int16_t)pr;
    st->index = (uint8_t)ix;
    st->rsv = (uint8_t)m;
    *pp = p;
}
void adpcm_read(adpcm_state_t *st, const uint8_t **pp, const uint8_t *huf, int16_t *dst, uint32_t n)
{
    int16_t tmp[32];
    if (dst) {
        if (n)
            rd(st, pp, huf, dst, n);
        return;
    }
    while (n) {                          /* (decoded and let go: 32 at a time) */
        uint32_t k = n < 32u ? n : 32u;
        rd(st, pp, huf, tmp, k);
        n -= k;
    }
}
