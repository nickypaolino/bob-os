/* Gate: golden stock PCM. Every instrument x algorithm x {note 48, 60, 72} x {vel 64, 127}: 0.5 s held + 0.25 s
 * released, each in a FRESH process (h1_init does not reset every static), hashed over the raw 24-bit output.
 * tests/golden_stock.txt is recorded ON STOCK (144e131) with --record; afterwards any change to stock's sound with a
 * new feature "off" is a FAIL. Hashes are exact, so they are tied to this compiler/libm: re-record on stock when the
 * host toolchain changes (the gate says so when EVERY item differs).
 *   g_golden FILE [--record] */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"

static uint64_t one(int inst, int algo, int note, int vel)
{
    int fd[2];
    uint64_t h = 0;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return 0;
    pid = fork();
    if (pid == 0) {
        static int32_t b[256 * 2];
        uint64_t x = 14695981039346656037ull;
        int i;
        gate_select(inst, algo);
        h1_midi(0x90, (uint8_t)note, (uint8_t)vel);
        for (i = 0; i < 22050 / 256; i++) { h1_render(b, 256); x = fnv(b, sizeof b, x); }
        h1_midi(0x80, (uint8_t)note, 0);
        for (i = 0; i < 11025 / 256; i++) { h1_render(b, 256); x = fnv(b, sizeof b, x); }
        if (write(fd[1], &x, sizeof x) != (ssize_t)sizeof x) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != (ssize_t)sizeof h) h = 0;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return h;
}

int main(int argc, char **argv)
{
    static const int notes[3] = {48, 60, 72}, vels[2] = {64, 127};
    const char *file = argc > 1 ? argv[1] : NULL;
    int record = argc > 2 && !strcmp(argv[2], "--record");
    FILE *f = NULL;
    int inst, algo, n, v, total = 0, differ = 0;
    char key[64], line[160];
    static char known[4096][64];
    static unsigned long long kh[4096];
    int nk = 0;
    if (file && !record && (f = fopen(file, "r"))) {
        while (fgets(line, sizeof line, f) && nk < 4096)
            if (sscanf(line, "%63s %llx", known[nk], &kh[nk]) == 2 && line[0] != '#') nk++;
        fclose(f);
    } else if (file && record) f = fopen(file, "w");
    if (record && f) fprintf(f, "# golden stock PCM hashes (g_golden --record, on stock only): key hash\n");
    if (!record && !nk) { printf("SKIP golden:compare no tests/golden_stock.txt (run --record on stock)\n"); return 0; }
    for (inst = 0; inst < NINST; inst++)
        for (algo = 0; algo < algos_of(inst); algo++)
            for (n = 0; n < 3; n++)
                for (v = 0; v < 2; v++) {
                    uint64_t h;
                    int k, found = -1;
                    snprintf(key, sizeof key, "%s/%d/n%d/v%d", inst_name(inst), algo, notes[n], vels[v]);
                    h = one(inst, algo, notes[n], vels[v]);
                    if (record) { if (f) fprintf(f, "%s %016llx\n", key, (unsigned long long)h); continue; }
                    for (k = 0; k < nk; k++) if (!strcmp(known[k], key)) { found = k; break; }
                    total++;
                    if (found < 0) { printf("FAIL golden:%s not_in_baseline=1\n", key); differ++; continue; }
                    if (kh[found] != h) differ++;
                    gate_result(kh[found] == h && h != 0, "golden", key, "hash_mismatch", kh[found] == h && h != 0 ? 0 : 1);
                }
    if (record && f) { fclose(f); printf("INFO golden:recorded %s\n", file); }
    if (!record && differ == total) printf("INFO golden:every item differs: a different compiler/libm than the recording? re-record on stock\n");
    return 0;
}
