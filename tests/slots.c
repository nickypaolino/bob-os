/* tests/slots.c - Welcome A1 (Bobbi & Ripley) -> Auto-Load 4-Slot CARTRIDGE BAY C + Flash Trash Undo */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "h1.h"
#include "internal.h"

/* In-memory mock of the 4-slot + Trash flash ops for UI verification */
static struct {
    int active;
    H1SlotMeta meta[4];
    int trash_orig;
    H1SlotMeta trash_meta;
    int load_cnt, save_cnt, del_cnt, undo_cnt;
    int last_loaded, last_saved, last_deleted;
} mock_fs;

static int m_active(void) { return mock_fs.active; }
static int m_meta(int s, H1SlotMeta *out)
{
    if (s < 0 || s >= 4 || !out) return -1;
    *out = mock_fs.meta[s];
    return 0;
}
static int m_trash_origin(void) { return mock_fs.trash_orig; }
static int m_busy(void) { return 0; }
static int m_load(int s)
{
    mock_fs.active = s;
    mock_fs.load_cnt++;
    mock_fs.last_loaded = s;
    return 0;
}
static int m_save(int s)
{
    if (s != mock_fs.active && mock_fs.meta[s].used) {
        mock_fs.trash_orig = s;
        mock_fs.trash_meta = mock_fs.meta[s];
    }
    mock_fs.meta[s].used = 1;
    mock_fs.meta[s].bpm = 132;
    mock_fs.meta[s].pat_mask = 0x0F;
    mock_fs.meta[s].trk_cnt = 6;
    mock_fs.active = s;
    mock_fs.save_cnt++;
    mock_fs.last_saved = s;
    return 0;
}
static int m_del(int s)
{
    if (!mock_fs.meta[s].used) return -1;
    mock_fs.trash_orig = s;
    mock_fs.trash_meta = mock_fs.meta[s];
    memset(&mock_fs.meta[s], 0, sizeof mock_fs.meta[s]);
    mock_fs.del_cnt++;
    mock_fs.last_deleted = s;
    return 0;
}
static int m_undo(void)
{
    if (mock_fs.trash_orig < 0) return -1;
    mock_fs.meta[mock_fs.trash_orig] = mock_fs.trash_meta;
    mock_fs.active = mock_fs.trash_orig;
    mock_fs.trash_orig = -1;
    mock_fs.undo_cnt++;
    return 0;
}

static const H1SlotOps MOCK_OPS = {
    m_active, m_meta, m_trash_origin, m_busy, m_load, m_save, m_del, m_undo
};

static uint32_t g_ms = 100u;
static void step_ms(uint32_t dt) { g_ms += dt; h1_frame(g_ms); }
static int count_lit_pixels(void)
{
    const uint8_t *fb = h1_framebuffer();
    int i, nz = 0;
    for (i = 0; i < 240 * 240; i++)
        if (fb[i]) nz++;
    return nz;
}

int main(void)
{
    int i;
    memset(&mock_fs, 0, sizeof mock_fs);
    mock_fs.active = 1;
    mock_fs.trash_orig = -1;
    mock_fs.meta[0].used = 1; mock_fs.meta[0].bpm = 128; mock_fs.meta[0].pat_mask = 0x0F;
    mock_fs.meta[1].used = 1; mock_fs.meta[1].bpm = 132; mock_fs.meta[1].pat_mask = 0x0F;
    mock_fs.meta[2].used = 1; mock_fs.meta[2].bpm = 140; mock_fs.meta[2].pat_mask = 0x03;

    h1_init(44100u);
    h1_slot_ops(&MOCK_OPS);

    /* 1. Welcome A1 boot -> auto-advances to Cartridge Bay C at 2.6s */
    h1_boot_welcome();
    assert(h1_boot_stage() == 1);
    for (i = 0; i < 40; i++)
        step_ms(25u); /* 1.0s: strobe + WELCOME TO HELL + Bobbi & Ripley visible */
    assert(h1_boot_stage() == 1);
    assert(count_lit_pixels() > 3000);
    for (i = 0; i < 70; i++)
        step_ms(25u); /* +1.75s = 2.75s -> auto-transition to Cartridge Bay C */
    assert(h1_boot_stage() == 2);
    assert(count_lit_pixels() > 3000);

    /* 2. Skip-on-key during Welcome A1 jumps straight to Cartridge Bay C */
    h1_boot_welcome();
    assert(h1_boot_stage() == 1);
    step_ms(50u);
    h1_key(0, 1); h1_key(0, 0);
    assert(h1_boot_stage() == 2);

    /* 3. Navigation: W1..W4 selects slot; PLAY loads and dismisses to normal mode */
    h1_key(4, 1); h1_key(4, 0); /* W3 (white key index 2 -> key 4) */
    step_ms(32u);
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
    assert(h1_boot_stage() == 0);
    assert(mock_fs.last_loaded == 2 && mock_fs.load_cnt == 1);

    /* 4. Runtime open via SEQ + GLO */
    h1_button(H1_BTN_SEQ, 1); step_ms(20u);
    h1_button(H1_BTN_GLO, 1); step_ms(20u);
    h1_button(H1_BTN_GLO, 0); h1_button(H1_BTN_SEQ, 0);
    assert(h1_boot_stage() == 2);

    /* 5. Tap SAVE on active slot writes immediately; tap SAVE on foreign occupied slot requires hold */
    h1_key(0, 1); h1_key(0, 0); /* W1 = slot 0 (occupied foreign slot; active is slot 2) */
    h1_button(H1_BTN_SAVE, 1); step_ms(120u);
    h1_button(H1_BTN_SAVE, 0); step_ms(20u);
    assert(mock_fs.save_cnt == 0);

    /* 6. Hold SAVE >= 0.8s overwrites foreign occupied slot safely WITHOUT synth factory reset */
    h1_button(H1_BTN_SAVE, 1);
    for (i = 0; i < 20; i++)
        step_ms(45u); /* 900ms */
    h1_button(H1_BTN_SAVE, 0);
    assert(mock_fs.save_cnt == 1 && mock_fs.last_saved == 0);
    assert(h1_boot_stage() == 2); /* stays in Cartridge Bay */

    /* 7. Tap SAVE on empty slot (W4 = slot 3) or EDIT + SAVE writes immediately */
    h1_key(6, 1); h1_key(6, 0); /* W4 = slot 3 (empty) */
    h1_button(H1_BTN_SAVE, 1); step_ms(20u);
    h1_button(H1_BTN_SAVE, 0); step_ms(20u);
    assert(mock_fs.save_cnt == 2 && mock_fs.last_saved == 3);

    /* 8. 2-step safe delete (BK8 = key 17) + Flash Trash Undo (BK10 = key 22) */
    h1_key(17, 1); h1_key(17, 0); /* 1st press arms delete */
    step_ms(40u);
    assert(mock_fs.del_cnt == 0);
    assert(count_lit_pixels() > 2500); /* delete-confirm UI rendered cleanly */
    h1_key(17, 1); h1_key(17, 0); /* 2nd press moves to Flash Trash */
    assert(mock_fs.del_cnt == 1 && mock_fs.last_deleted == 3 && mock_fs.trash_orig == 3);

    /* Undo via BK10 (key 22) restores slot 3 */
    h1_key(22, 1); h1_key(22, 0);
    assert(mock_fs.undo_cnt == 1 && mock_fs.meta[3].used == 1 && mock_fs.trash_orig == -1);

    /* Delete again and Undo via EDIT + OCT- */
    h1_key(17, 1); h1_key(17, 0);
    h1_key(17, 1); h1_key(17, 0);
    assert(mock_fs.del_cnt == 2 && mock_fs.trash_orig == 3);
    h1_button(H1_BTN_EDIT, 1); step_ms(20u);
    h1_button(H1_BTN_OCTDN, 1); step_ms(20u);
    h1_button(H1_BTN_OCTDN, 0); h1_button(H1_BTN_EDIT, 0);
    assert(mock_fs.undo_cnt == 2 && mock_fs.meta[3].used == 1);

    /* 9. HOME exits cleanly back to normal mode */
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
    assert(h1_boot_stage() == 0);

    printf("slots: ALL PASS\n");
    return 0;
}
