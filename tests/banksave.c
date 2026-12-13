/* The pattern bank's flash saver (app/app.c, copied out by tests/banksave.py) on a pretend NOR flash: saved,
 * loaded after a restart, appended, moved to the other slot and erased; and the power cut at every write and
 * erase in turn, after which the last whole save, or the one being made, must come back. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLAT_DATA_LO 0x97000u
#define AREA (0xE0000u - PLAT_DATA_LO)
static uint8_t flash[AREA];
static long budget = -1;                 /* bytes of writing or erasing left before the power goes; -1 none */
static int dead, checks, fails;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

static int spend(void) { if (budget == 0) dead = 1; if (budget > 0) budget--; return dead; }
static const uint8_t *plat_data(uint32_t off) { return off >= PLAT_DATA_LO && off < 0xE0000u ? flash + (off - PLAT_DATA_LO) : 0; }
static int plat_data_erase(uint32_t off)
{
    uint32_t i;
    for (i = 0; i < 4096; i++) {
        if (spend()) return -1;
        flash[off - PLAT_DATA_LO + i] = 0xFF;
    }
    return 0;
}
static int plat_data_write(uint32_t off, const void *src, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (spend()) return -1;
        flash[off - PLAT_DATA_LO + i] &= ((const uint8_t *)src)[i];
    }
    return 0;
}

/* a pretend core: the bank is one byte repeated, so which save came back is plain */
static uint8_t bank_val, loaded;
static uint32_t core_gen, bank_len = 27000;
static int silent;
static uint32_t h1_bank_gen(void) { return core_gen; }
static uint32_t h1_bank_size(void) { return bank_len; }
static void h1_bank_read(uint32_t off, uint8_t *dst, uint32_t n) { (void)off; memset(dst, bank_val, n); }
static int h1_bank_load(const void *blob, uint32_t size)
{
    const uint8_t *b = blob;
    uint32_t i;
    for (i = 1; i < size; i++)
        if (b[i] != b[0]) return -1;
    loaded = b[0];
    return 0;
}
static int h1_silent(void) { return silent; }

#include "banksave.inc"

static void frames(int n) { while (n-- && !dead) bank_step(); }
static void restart(void) { dead = 0; budget = -1; loaded = 0; memset(&bk, 0, sizeof bk); bk.fill[0] = bk.fill[1] = BANK_SLOT_BYTES; bank_start(1); core_gen = bk.saved; }
static void edit(uint8_t v) { bank_val = v; core_gen++; }

int main(void)
{
    static uint8_t keep[AREA];
    int i;
    long cut;
    memset(flash, 0xFF, sizeof flash);
    restart();
    CHECK(loaded == 0, "nothing saved, nothing loaded");
    edit(1); frames(400); restart();
    CHECK(loaded == 1, "a save comes back after a restart");
    for (i = 2; i < 30; i++) {                   /* round and round the two slots, erasing when silent */
        silent = 1;
        edit((uint8_t)i); frames(400); restart();
        CHECK(loaded == i, "the newest comes back");
    }
    silent = 0;
    bank_len = 6840;                             /* several to a slot */
    for (i = 30; i < 33; i++) { edit((uint8_t)i); frames(200); }
    restart();
    CHECK(loaded == 32, "appended records: the newest comes back");
    bank_len = 27000;
    silent = 1; frames(400);
    memcpy(keep, flash, sizeof flash);
    for (cut = 0; cut < 70000; cut += cut < 300 || (cut > 26900 && cut < 27600) ? 1 : 97) {
        memcpy(flash, keep, sizeof flash);
        restart();
        silent = 1;
        budget = cut;
        edit(77); frames(400);
        restart();
        if (!(loaded == 32 || loaded == 77)) { CHECK(0, "power cut: the old save or the new, whole"); printf("  cut %ld loaded %d\n", cut, loaded); break; }
        edit(99); silent = 1; frames(600); restart();
        if (loaded != 99) { CHECK(0, "and it can save again afterwards"); printf("  cut %ld loaded %d\n", cut, loaded); break; }
    }
    CHECK(1, "power cuts done");
    printf("bank saver: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
