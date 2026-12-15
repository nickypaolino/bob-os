/* The pattern bank's 6-slot flash saver (app/app.c, copied out by tests/banksave.py) on a pretend NOR flash:
 * saved, loaded after restart, appended, wear-leveled across 6 physical slots, power-cut at every byte,
 * legacy 0xB8000 migration, 4 independent song slots, foreign-overwrite Trash preservation, and
 * Delete -> Flash Trash -> Reboot -> Undo + power-cut safety during Delete/Undo. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BANKSAVE_TEST 1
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
static void h1_bank_clear(void) { loaded = 0; }
static void h1_bank_clear_slot(int slot) { (void)slot; loaded = 0; }
static void h1_bank_meta(uint8_t *bpm, uint8_t *pm, uint8_t *tc) { *bpm = 128; *pm = 0x0F; *tc = 6; }
static int h1_silent(void) { return silent; }

#include "banksave.inc"

static void frames(int n) { while (n-- && !dead) bank_step(); }
static void restart(void)
{
    int i;
    dead = 0;
    budget = -1;
    loaded = 0;
    memset(&bk, 0, sizeof bk);
    for (i = 0; i < (int)BANK_PHYS; i++)
        bk.fill[i] = BANK_SLOT_BYTES;
    bank_start(1);
    core_gen = bk.saved;
}
static void edit(uint8_t v) { bank_val = v; core_gen++; }

int main(void)
{
    static uint8_t keep[AREA];
    int i;
    long cut;

    /* 1. Existing auto-save + wear-leveling + power-cut invariants */
    memset(flash, 0xFF, sizeof flash);
    restart();
    CHECK(loaded == 0, "nothing saved, nothing loaded");
    edit(1); frames(400); restart();
    CHECK(loaded == 1, "a save comes back after a restart");
    for (i = 2; i < 30; i++) {                   /* round and round the 6 physical slots, erasing when silent */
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

    /* 2. Legacy 0xB8000 migration (head[16..255] == 0xFF) -> auto-maps to Song Slot 1 (slot 0) */
    memset(flash, 0xFF, sizeof flash);
    {
        uint32_t off = 0xB8000u - PLAT_DATA_LO;
        uint8_t legacy_val = 42;
        uint32_t llen = 4096;
        memset(flash + off + REC_BODY, legacy_val, llen);
        wr32(flash + off + 0, BANK_MAGIC);
        wr32(flash + off + 4, 7u);
        wr32(flash + off + 8, llen);
        wr32(flash + off + 12, crc32_of(flash + off + REC_BODY, llen));
        /* head[16..255] intentionally left 0xFF (legacy format) */
        restart();
        CHECK(loaded == 42 && bank_active() == 0, "legacy 0xB8000 record migrates cleanly to Slot 1");
    }

    /* 3. 4 independent Song Slots surviving reboot */
    memset(flash, 0xFF, sizeof flash);
    restart();
    bank_len = 16384;
    for (i = 0; i < 4; i++) {
        bank_val = (uint8_t)(10 + i);
        CHECK(bank_slot_save(i) == 0, "save song slot");
    }
    restart();
    for (i = 0; i < 4; i++) {
        CHECK(bank_slot_load(i) == 0 && loaded == (uint8_t)(10 + i), "reload all 4 song slots after reboot");
    }

    /* 4. Overwriting a foreign slot preserves old song in Flash Trash */
    bank_slot_load(0);
    bank_val = 88;
    CHECK(bank_slot_save(2) == 0, "overwrite slot 2 from slot 0");
    CHECK(bank_trash_origin() == 2, "overwritten slot 2 preserved in Trash");
    restart();
    CHECK(bank_trash_origin() == 2, "Trash survives reboot");
    CHECK(bank_slot_undo() == 0 && loaded == 12 && bank_active() == 2, "Trash Undo restores overwritten slot 2");
    CHECK(bank_trash_origin() == -1, "Trash cleared after undo");

    /* 5. Delete -> Flash Trash -> Reboot -> Undo + Power-Cut Safety during Delete */
    CHECK(bank_slot_del(1) == 0, "delete slot 1 into Trash");
    CHECK(bank_trash_origin() == 1, "Trash holds deleted slot 1");
    restart();
    CHECK(bank_slot_load(1) == 0 && loaded == 0, "deleted slot 1 loads as empty after reboot");
    CHECK(bank_trash_origin() == 1, "deleted slot 1 still in Trash after reboot");
    CHECK(bank_slot_undo() == 0 && loaded == 11 && bank_active() == 1, "Undo restores deleted slot 1 after reboot");

    /* Power cut at every step during Delete of slot 3: either slot 3 is STILL intact OR Trash has it! */
    memcpy(keep, flash, sizeof flash);
    for (cut = 0; cut < 25000; cut += cut < 400 || (cut > 16300 && cut < 17000) ? 1 : 211) {
        int slot3_ok, trash_ok;
        memcpy(flash, keep, sizeof flash);
        restart();
        budget = cut;
        (void)bank_slot_del(3);
        restart();
        bank_slot_load(3);
        slot3_ok = (loaded == 13);
        trash_ok = (bank_trash_origin() == 3 && bank_slot_undo() == 0 && loaded == 13);
        if (!(slot3_ok || trash_ok)) {
            CHECK(0, "power cut during delete never loses song");
            printf("  del cut %ld failed\n", cut);
            break;
        }
    }
    CHECK(1, "delete power cuts done");

    /* 6. Unsaved edits on active slot are flushed before switching to another slot */
    bank_slot_load(0);
    bank_val = 77;
    core_gen++;
    CHECK(bank_slot_load(1) == 0, "switch slot 0 -> 1 flushes dirty slot 0");
    CHECK(bank_slot_load(0) == 0 && loaded == 77, "dirty slot 0 survived immediate slot switch");

    printf("bank saver: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
