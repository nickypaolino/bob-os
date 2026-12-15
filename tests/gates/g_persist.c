/* Gate: persistence blob fuzz (built with ASan + UBSan). The saved state (h1_state_load) and the loop record
 * (h1_loop_load) are fed: every truncation length, random garbage, single bit flips and byte stomps of a valid blob,
 * all-0xFF / all-0x00. None may crash, hang (alarm), trip a sanitizer or leave the engine producing non-finite
 * audio; a valid blob must round-trip. Seeded; PERSIST_N scales the flip count (default 6000). */
#include <unistd.h>
#include "gate_common.h"

extern uint32_t h1_fuzz_nan;
static uint32_t rs = 12345;
static uint32_t rnd(void) { rs = rs * 1664525u + 1013904223u; return rs >> 8; }

static long loads, taken, refused;

static void after(void)
{
    static int32_t b[256 * 2];
    int i;
    for (i = 0; i < 3; i++) h1_render(b, 256);
    h1_frame(1000u + (uint32_t)loads);
    h1_midi(0x90, 60, 100);
    h1_render(b, 256);
    h1_midi(0x80, 60, 0);
}

static void try_state(const uint8_t *blob, uint32_t n)
{
    h1_init(SRATE);
    if (h1_state_load(blob, n) == 0) taken++; else refused++;
    loads++;
    after();
}

static void try_loop(const uint8_t *blob, uint32_t n)
{
    h1_init(SRATE);
    if (h1_loop_load(blob, n) == 0) taken++; else refused++;
    loads++;
    after();
}

int main(void)
{
    static uint8_t good[8192], m[8192], lgood[H1_LOOP_MAX + 64], lm[H1_LOOP_MAX + 64];
    uint32_t size, lsize, i, flips = getenv("PERSIST_N") ? (uint32_t)atoi(getenv("PERSIST_N")) : 6000;
    const void *p;
    int ok;
    alarm(300);
    h1_init(SRATE);
    p = h1_state(&size);
    memcpy(good, p, size);
    /* round trip */
    h1_init(SRATE);
    ok = h1_state_load(good, size) == 0;
    p = h1_state(&i);
    ok = ok && i == size && memcmp(p, good, size) == 0;
    gate_result(ok, "persist", "state_roundtrip", "mismatch", ok ? 0 : 1);
    /* a recorded loop for the loop blob: a take played in step-free loop mode */
    h1_init(SRATE);
    h1_button(H1_BTN_REC, 1); h1_button(H1_BTN_REC, 0);
    for (i = 0; i < 40; i++) { h1_midi(0x90, (uint8_t)(48 + i % 12), 100); { int32_t b[512]; h1_render(b, 256); } h1_midi(0x80, (uint8_t)(48 + i % 12), 0); }
    p = h1_loop(&lsize);
    if (lsize > sizeof lgood) lsize = sizeof lgood;
    memcpy(lgood, p, lsize);
    printf("INFO persist:loop_blob size=%u state_size=%u\n", lsize, size);

    for (i = 0; i <= size + 8; i++) try_state(good, i);                       /* every truncation (and a few past the end) */
    for (i = 0; i < 400; i++) { uint32_t k, n = rnd() % (size + 64); for (k = 0; k < n; k++) m[k] = (uint8_t)rnd(); try_state(m, n); }
    for (i = 0; i < flips; i++) {
        uint32_t k, c = 1 + rnd() % 8;
        memcpy(m, good, size);
        for (k = 0; k < c; k++) { if (rnd() & 1) m[rnd() % size] ^= (uint8_t)(1u << (rnd() & 7)); else m[rnd() % size] = (uint8_t)rnd(); }
        try_state(m, size);
    }
    memset(m, 0xFF, sizeof m); try_state(m, size);
    memset(m, 0x00, sizeof m); try_state(m, size);
    memcpy(m, good, size); memset(m + 8, 0xFF, size - 8); try_state(m, size);       /* header kept, body maxed */
    gate_result(h1_fuzz_nan == 0, "persist", "state_fuzz_audio_finite", "nan", h1_fuzz_nan);
    printf("INFO persist:state_fuzz loads=%ld taken=%ld refused=%ld\n", loads, taken, refused);

    loads = taken = refused = 0;
    for (i = 0; i <= lsize + 8; i += 1 + (i > 64 ? 7 : 0)) try_loop(lgood, i);
    for (i = 0; i < 300; i++) { uint32_t k, n = rnd() % (lsize + 64); for (k = 0; k < n; k++) lm[k] = (uint8_t)rnd(); try_loop(lm, n); }
    for (i = 0; i < flips / 2; i++) {
        uint32_t k, c = 1 + rnd() % 6;
        memcpy(lm, lgood, lsize);
        for (k = 0; k < c; k++) lm[rnd() % lsize] = (uint8_t)rnd();
        try_loop(lm, lsize);
    }
    memset(lm, 0xFF, lsize); try_loop(lm, lsize);
    gate_result(h1_fuzz_nan == 0, "persist", "loop_fuzz_audio_finite", "nan", h1_fuzz_nan);
    printf("INFO persist:loop_fuzz loads=%ld taken=%ld refused=%ld\n", loads, taken, refused);
    gate_result(1, "persist", "no_crash_no_hang", "crashes", 0);              /* reaching here under ASan/UBSan is the pass */
    return 0;
}
