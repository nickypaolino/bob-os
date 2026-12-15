/* Host side of the emu/host PCM parity gate: the same core/*.c built natively, fed port/rfm1/rfm1.c's audio path
 * (h1_init(44100); MASTER at its default 820/1023 through the square law and PLAY's volume cap; 512-frame chunks;
 * 24-bit -> int16) and tests/gates/emu_song.h. Prints what emu_parity.mjs prints. */
#include "gate_common.h"

static uint64_t fnv64(const int16_t *p, size_t n)
{
    return fnv(p, n * sizeof(int16_t), 14695981039346656037ull);
}

static uint32_t gain_q12;
static int16_t pcm[4096 * 2 + 4096];

static void render(int16_t *out, uint32_t frames)
{
    static int32_t abuf[512 * 2];
    while (frames) {
        uint32_t n = frames < 512 ? frames : 512, i;
        h1_render(abuf, n);
        for (i = 0; i < n * 2u; i++) {
            int64_t s = ((int64_t)abuf[i] * gain_q12) >> 20;
            out[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        out += n * 2u;
        frames -= n;
    }
}

int main(void)
{
    int32_t m = 820;
    int n = 0;
    h1_init(SRATE);
    h1_master((int)(m * 1000 / 1023));
    if (h1_global_volume() >= 0) m = h1_global_volume() * 1023 / 1000;
    m = m * h1_volume_cap() / 1000;
    gain_q12 = (uint32_t)(m * m) >> 8;
#define UNP(...) __VA_ARGS__
#define SONG(inst, algo, notes, vel, hold, tail)                                                       \
    {                                                                                                  \
        static const int nt[] = {UNP notes};                                                              \
        int k;                                                                                         \
        uint64_t a, b;                                                                                 \
        h1_control_set(H1_ENC_PRESET, inst);                                                           \
        h1_control_set(H1_ENC_ALGO, algo);                                                             \
        for (k = 0; k < (int)(sizeof nt / sizeof nt[0]); k++) h1_midi(0x90, (uint8_t)nt[k], vel);      \
        render(pcm, hold);                                                                             \
        if (getenv("EMU_DUMP") && n == 0) { int q, pk = 0; for (q = 0; q < (hold) * 2; q++) if (abs(pcm[q]) > pk) pk = abs(pcm[q]); { long long sm = 0; int z; for (z = 0; z < (hold) * 2; z++) sm += pcm[z] * (long long)(z % 7 + 1); printf("dump sum=%lld\n", sm); } printf("dump peak=%d s[1000..1003]=%d %d %d %d\n", pk, pcm[2000], pcm[2001], pcm[2002], pcm[2003]); }\
        a = fnv64(pcm, (size_t)(hold) * 2);                                                            \
        for (k = 0; k < (int)(sizeof nt / sizeof nt[0]); k++) h1_midi(0x80, (uint8_t)nt[k], 0);        \
        render(pcm, tail);                                                                             \
        b = fnv64(pcm, (size_t)(tail) * 2);                                                            \
        printf("seg%03d inst=%d algo=%d %016llx %016llx\n", n++, inst, algo, (unsigned long long)a,    \
               (unsigned long long)b);                                                                 \
    }
#include "emu_song.h"
    return 0;
}
