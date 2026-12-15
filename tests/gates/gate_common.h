/* Shared helpers for the permanent host gates (tests/run_gates.sh).
 *
 * Every gate prints machine-readable result lines that run_gates.sh understands:
 *   PASS <gate>:<item> <metric>=<value>
 *   FAIL <gate>:<item> <metric>=<value>   (higher value = worse, so a ceiling can be recorded)
 *   INFO <gate>:<item> ...                (reference numbers only)
 *   SKIP <gate>:<item> <reason>
 * A gate exits 0 even when items FAIL: run_gates.sh decides, against tests/known_stock.txt. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../core/h1.h"
#include "../../core/internal.h"

#define SRATE 44100
#define FS24 8388608.0           /* 24-bit digital full scale; h1_render's limiter ceiling is 0.9 of it */
#define CEIL (7549747.0 / FS24)

static int g_fail;

static void gate_result(int ok, const char *gate, const char *item, const char *metric, double v)
{
    printf("%s %s:%s %s=%.6g\n", ok ? "PASS" : "FAIL", gate, item, metric, v);
    if (!ok) g_fail++;
}

static double now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e9 + t.tv_nsec;
}

static const char *inst_name(int i) { return insts[i]->name; }

/* a fresh engine with instrument/algorithm in hand; 0 when the algorithm does not exist */
static int gate_select(int inst, int algo)
{
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, inst);
    h1_control_set(H1_ENC_ALGO, algo);
    return h1_instrument() == inst && h1_algorithm() == algo;
}

/* render n frames into L/R (floats, 1.0 = 24-bit full scale; either may be NULL) */
static void gate_render(float *L, float *R, uint32_t n)
{
    static int32_t b[2 * 256];
    uint32_t i = 0;
    while (i < n) {
        uint32_t k = n - i > 256 ? 256 : n - i, j;
        h1_render(b, k);
        for (j = 0; j < k; j++) {
            if (L) L[i + j] = (float)(b[2 * j] / FS24);
            if (R) R[i + j] = (float)(b[2 * j + 1] / FS24);
        }
        i += k;
    }
}

/* FNV-1a over raw bytes */
static uint64_t fnv(const void *p, size_t n, uint64_t h)
{
    const uint8_t *q = (const uint8_t *)p;
    while (n--) { h ^= *q++; h *= 1099511628211ull; }
    return h;
}

static int algos_of(int inst) { return NALGOS(inst); }

static const char *item_name(char *buf, size_t n, int inst, int algo)
{
    snprintf(buf, n, "%s/%d", inst_name(inst), algo);
    return buf;
}
