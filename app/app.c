/* h1 on the FM-1 (fm1-base). The whole firmware is the portable core in ../core; this file only
 * passes the panel in, and the sound, the lights and the changed parts of the picture out. */
#include "app.h"
#include "../core/h1.h"

/* ---- the screen: 8-bit ink through the palette into RGB565, band by band -------------------- */
#define BAND_ROWS 20                     /* the core never asks for a taller rectangle */
/* Two, so one can go out while the next is filled. RAM is short, so they lie in the platform's canvas (cv_px,
 * APP_CANVAS_PX in app.h), which only its update, restore, crash and safe-mode screens draw on, never while a
 * frame of h1's is being made: every band is sent before app_frame ends (send_rest), and the platform's drawing
 * waits for the panel first (cv_begin, lcd_fill). */
typedef char bands_fit_the_canvas[2u * 240u * BAND_ROWS <= APP_CANVAS_PX ? 1 : -1];
#define BAND(i) (cv_px + (i) * 240u * BAND_ROWS)
static uint16_t pal_be[256];             /* the palette as the panel wants it: big-endian */
static uint16_t pal_seen[2];
static uint32_t band_i;

static void palette_sync(void)
{
    const uint16_t *pal = h1_palette();
    uint32_t i;
    if (pal[255] == pal_seen[0] && pal[128] == pal_seen[1])
        return;
    pal_seen[0] = pal[255];
    pal_seen[1] = pal[128];
    for (i = 0; i < 256u; i++)
        pal_be[i] = (uint16_t)((pal[i] >> 8) | (pal[i] << 8));
}

/* The panel takes a full screen in 21 ms, as long as a frame takes to draw. So a frame goes out while
 * the next one is drawn: the core queues what changed (h1_present_begin) and calls send_some from inside
 * its drawing, many times a frame. Each call does one small thing: fills the free band from the next
 * queued rectangle, or hands a filled band to the panel if the panel has finished with the last one. */
static int sq[4];                        /* the rectangle in the filled band: x, y, w, h */
static uint8_t sq_full;
static struct { uint32_t bytes, rects; } sent;

#ifndef PLAT_HOST
#include "hw/panel.h"
#endif

static int panel_idle(void)
{
#ifdef PLAT_HOST
    return 1;
#else
    return !lcd_busy || hw_panel_done();     /* (fm1-base's device/lcd.c: no transfer running, or it is done) */
#endif
}

static void band_fill(void)
{
    const uint8_t *src;
    uint16_t *dst = BAND(band_i);
    int i, j;
    if (!h1_present_next(&sq[0], &sq[1], &sq[2], &sq[3]))
        return;
    src = h1_panel() + sq[1] * H1_W + sq[0];
    for (j = 0; j < sq[3]; j++, src += H1_W)
        for (i = 0; i < sq[2]; i++)
            *dst++ = pal_be[src[i]];
    sq_full = 1;
}

static void band_send(void)              /* (waits for the panel if it is still busy) */
{
    lcd_blit((uint32_t)sq[0], (uint32_t)sq[1], (uint32_t)sq[2], (uint32_t)sq[3], BAND(band_i));
    band_i ^= 1u;                        /* the other band is free: the transfer before this one is over */
    sq_full = 0;
}

static void send_some(void)
{
    if (!sq_full)
        band_fill();
    else if (panel_idle())
        band_send();
}

static void send_rest(void)
{
    for (;;) {
        if (!sq_full)
            band_fill();
        if (!sq_full)
            return;
        band_send();
    }
}

/* ---- how long things take ---------------------------------------------------------------------
 * Measured all the time (three clock reads a frame, two a block of sound). MIDI CC 119 from the
 * computer makes a listening screen reader say the numbers since the last time it was asked:
 *   PERF. FPS n. DRAW avg MAX max. SEND avg MAX max. AUDIO avg MAX max. KB n RECTS n. STACK main interrupt
 * DRAW and SEND are milliseconds a frame (the picture drawn, with most of the frame before it sent meanwhile;
 * then the rest of that frame sent and this one's changes found); KB and RECTS are what a frame sends;
 * AUDIO is the share of each block's time the sound took, in percent; STACK is the bytes of the main
 * loop's and the interrupts' stacks that have never been used since the start. */
#define US(t) ((t) / PLAT_TICKS_PER_US)
static struct { uint32_t frames, draw, draw_max, send, send_max, since_ms; } pf;
static volatile uint32_t pf_blocks, pf_audio, pf_audio_max, pf_block_us = 5805u;
static uint8_t pf_ask;

/* ---- the panel ------------------------------------------------------------------------------ */
static uint32_t keys_was, btn_was;

/* MIDI in (USB and the TRS jack): read here, in the main loop, because the core's event queue has one
 * writer and the panel is it */
static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint8_t st_b = (uint8_t)(pkt >> 8);
        if (st_b >= 0xF8u)
            h1_midi_clock(st_b, plat_midi_in_t24());
        else if ((st_b & 0xF0u) == 0xB0u && ((pkt >> 16) & 0xFFu) == 119u)
            pf_ask = 1;                                     /* (see "how long things take") */
        else
            h1_midi(st_b, (uint8_t)(pkt >> 16), (uint8_t)(pkt >> 24));
    }
}

static void speak(void);

/* USB host (fm1.toml usb_host): the core asks with OCT- and OCT+ held (h1_usb_host_fn), the platform switches
 * the port, and what it finds is told as a toast. A device lost, or the mode changed: its notes let go. */
static void usb_host(int on) { plat_usb_host(on); }
static void usb_tell(const char *s)             /* on the screen, and to the reader */
{
    h1_toast(s);
    if (ann_on())
        ann_say(s, 0, ANN_NOW);
}
static void usb_news(void)
{
    static int host_was;
    if (h1_usb_host() != host_was) {             /* (the core's own toast says it on the screen) */
        host_was = h1_usb_host();
        if (ann_on())
            ann_say(host_was ? "USB HOST" : "USB COMPUTER", 0, ANN_NOW);
    }
    switch (plat_usb_host_msg()) {
    case USBH_MSG_MIDI: {
        const char *nm = plat_usb_host_name();
        usb_tell(nm && nm[0] ? nm : "KEYBOARD");
        break;
    }
    case USBH_MSG_NOMIDI: usb_tell("NOT MIDI"); break;
    case USBH_MSG_LOW: usb_tell("NOT SUPPORTED"); break;
    case USBH_MSG_LOST: usb_tell("UNPLUGGED"); break;
    default: break;
    }
    if (plat_usb_lost())
        h1_midi(0xB0, 123, 0);
}

static void input(void)
{
    uint32_t keys = plat_keys(), btn = plat_buttons(), k;
    for (k = 0; k < NKEYS; k++)
        if ((keys ^ keys_was) >> k & 1u)
            h1_key((int)k, (int)(keys >> k & 1u));
    for (k = 0; k < NB; k++)
        if ((btn ^ btn_was) >> k & 1u)
            h1_button((int)k, (int)(btn >> k & 1u));       /* B_* and H1_BTN_* are the same order */
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc((int)k);                       /* EN_* and H1_ENC_* too */
        if (d)
            h1_encoder((int)k, (int)d);
    }
    keys_was = keys;
    btn_was = btn;
    midi_in();
}

/* ---- fm1-base's calls ----------------------------------------------------------------------- */
/* A start that crashes or hangs in its first 30 seconds is counted by the platform, and two in a row are
 * safe mode. After one, the next start leaves the saved state alone and comes up as new, so nothing h1
 * has saved can keep it from starting. (The save itself stays until the next change is saved over it.) */
#ifdef PLAT_HOST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int host_bad_start;                                  /* the tests' "badstart": the next start is one */
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)a; (void)b; (void)c; (void)d;
    if (strcmp(cmd, "badstart"))
        return 0;
    host_bad_start = 1;
    return 1;
}
static int last_start_failed(void)
{
    int f = host_bad_start;
    host_bad_start = 0;
    return f;
}
#else
static int last_start_failed(void) { return bootguard.failed != 0; }
#endif

/* The second core, in a build that has it (fm1.toml cpu2 = true; FM1B_CPU2=0 in the build's environment makes
 * one without): the core's render hands it every other voice. Where it does not start, or once it has been given up, the
 * first core does all of them, as in a build without it. The sound is the same either way. */
#ifndef FM1B_CPU2
#define FM1B_CPU2 0
#endif
#define TWO_CORES FM1B_CPU2
#if TWO_CORES
static int core2_run(void (*fn)(uint32_t), uint32_t arg) { return plat_cpu2_on() && plat_cpu2_run(fn, arg); }
static int core2_wait(void) { return plat_cpu2_wait(); }
#endif

/* MIDI out, to the computer over USB (the FM-1's TRS jack is an input only): the core's notes from the render,
 * its knobs from the main loop; plat_midi_send takes both. With nobody listening there is no room, and nothing
 * is queued. A note-on or a knob goes only while there is room to spare, so the queue never fills with them
 * and leaves a note-off out (a note the computer would then hold for ever). */
#define MIDI_SPARE 16u
static void midi_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint32_t pkt = (uint32_t)(status >> 4) | (uint32_t)status << 8 | (uint32_t)d1 << 16 | (uint32_t)d2 << 24;
    uint32_t room = plat_midi_out_room(TO_USB);
    int off = (status & 0xF0u) == 0x80u || ((status & 0xF0u) == 0xB0u && d1 == 123u) || status == 0xFCu;
    if (off ? room > 0u : room > MIDI_SPARE)
        plat_midi_send(pkt, TO_USB);
}

/* ---- flash records (the pattern bank below) ----------------------------------------------------
 * A record is a header page (magic, a sequence number, the blob's length and its CRC-32) and the blob after it,
 * page-aligned, written into erased space a 256-byte page a frame (a page program is short, no erase). The loop
 * recorder's ring (0xC8000..0xDC000) is gone; what it left in flash is left alone. */
#define REC_BODY 256u
#define REC_PAGE 256u
static uint32_t rec_pages(uint32_t n) { return (n + REC_PAGE - 1u) & ~(REC_PAGE - 1u); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint32_t crc32_run(uint32_t c, const uint8_t *p, uint32_t n)   /* c: ~0 to start, ~ of it at the end */
{
    uint32_t k;
    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8u; k++)
            c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}
static uint32_t crc32_of(const uint8_t *p, uint32_t n) { return ~crc32_run(0xFFFFFFFFu, p, n); }

static int flash_blank(const uint8_t *p, uint32_t n)
{
    while (n--)
        if (*p++ != 0xFFu)
            return 0;
    return 1;
}

/* ---- the pattern bank (core/seq.c) ---------------------------------------------------------------
 * Six 32 KiB physical slots (0x98000..0xC7FFF = 192 KiB) holding 4 Song Slots (0..3) + 1 Dedicated
 * Flash Trash/Undo Slot (4) + at least 1 unpinned atomic staging slot (pigeonhole: 5 live <= 6 - 1).
 * Physical slots 4 (0xB8000) and 5 (0xC0000) sit at the exact legacy bank addresses so existing
 * user songs (head[16] == 0xFF) auto-migrate cleanly into Song Slot 1 on upgrade. */
#define BANK_SECT 8u
#define BANK_PHYS 6u
#define BANK_NSLOTS 4u
#define BANK_TRASH 4u
#define BANK_LOG 5u
#define BANK_SLOT_BYTES (BANK_SECT * 4096u)
#define BANK_BASE 0x98000u
#define BANK_MAGIC 0x52533148u                                  /* "H1SR" */
#define BANK_FLAG_TOMB 0x01u
#define BANK_WAIT 60u                                           /* frames: about a second and a half */
typedef char bank_in_the_data_area[BANK_BASE >= PLAT_DATA_LO ? 1 : -1];
typedef char bank_below_panel_cal[BANK_BASE + BANK_PHYS * BANK_SLOT_BYTES <= 0xDC000u ? 1 : -1];

static struct {
    int active;                          /* active song slot 0..3 */
    int phys[BANK_LOG];                  /* newest physical slot 0..5 for logical 0..4, -1 none */
    uint32_t at[BANK_LOG];               /* byte offset of newest record inside phys[l] */
    uint32_t len[BANK_LOG];              /* blob length; 0 for tombstone */
    uint32_t lseq[BANK_LOG];             /* seq of newest record for logical l */
    uint8_t tomb[BANK_LOG];              /* 1 = deleted tombstone */
    uint8_t origin[BANK_LOG];            /* for TRASH: origin song slot 0..3 */
    uint8_t bpm[BANK_LOG];
    uint8_t pat_mask[BANK_LOG];
    uint8_t trk_cnt[BANK_LOG];
    uint32_t seq;                        /* highest sequence number across all 6 physical slots */
    uint32_t fill[BANK_PHYS];            /* next free byte offset per physical slot */
    int to;                              /* physical slot being written, -1 none */
    int to_log;                          /* logical slot being written */
    uint32_t to_at, wlen, wat, crc;
    uint32_t wait, seen, saved, begun;   /* h1_bank_gen: last looked at, in flash, being written */
    int er;                              /* physical slot being erased, -1 none */
    uint32_t er_k;
} bk = {0, {-1, -1, -1, -1, -1}, {0}, {0}, {0}, {0}, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, {0}, {0}, {0},
        0, {BANK_SLOT_BYTES, BANK_SLOT_BYTES, BANK_SLOT_BYTES, BANK_SLOT_BYTES, BANK_SLOT_BYTES, BANK_SLOT_BYTES},
        -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0};

static uint32_t bank_off(int p) { return BANK_BASE + (uint32_t)p * BANK_SLOT_BYTES; }

static int bank_phys_pinned(int p)
{
    int l;
    for (l = 0; l < (int)BANK_LOG; l++)
        if (bk.phys[l] == p)
            return 1;
    return 0;
}

static uint32_t bank_scan_phys(int p)
{
    const uint8_t *s = plat_data(bank_off(p));
    uint32_t o = 0, n;
    if (!s)
        return BANK_SLOT_BYTES;
    while (o + REC_BODY <= BANK_SLOT_BYTES) {
        const uint8_t *h = s + o;
        if (rd32(h) == 0xFFFFFFFFu)
            return flash_blank(h, BANK_SLOT_BYTES - o) ? o : BANK_SLOT_BYTES;
        n = rd32(h + 8);
        if (rd32(h) != BANK_MAGIC || n > BANK_SLOT_BYTES - REC_BODY || o + REC_BODY + rec_pages(n) > BANK_SLOT_BYTES)
            return BANK_SLOT_BYTES;
        if (n == 0 ? rd32(h + 12) == 0u : crc32_of(h + REC_BODY, n) == rd32(h + 12)) {
            uint32_t rseq = rd32(h + 4);
            uint8_t sl = h[16] == 0xFFu ? 0u : h[16];
            uint8_t fl = h[17] == 0xFFu ? 0u : h[17];
            if (bk.seq == 0 || (int32_t)(rseq - bk.seq) > 0)
                bk.seq = rseq;
            if (sl < BANK_LOG && (bk.phys[sl] < 0 || (int32_t)(rseq - bk.lseq[sl]) > 0)) {
                bk.phys[sl] = p;
                bk.at[sl] = o;
                bk.len[sl] = n;
                bk.lseq[sl] = rseq;
                bk.tomb[sl] = (uint8_t)((fl & BANK_FLAG_TOMB) != 0 || n == 0);
                bk.origin[sl] = h[18];
                bk.bpm[sl] = h[19] == 0xFFu ? 0u : h[19];
                bk.pat_mask[sl] = h[20] == 0xFFu ? 0x0Fu : h[20];
                bk.trk_cnt[sl] = h[21] == 0xFFu ? 0u : h[21];
            }
        }
        o += REC_BODY + rec_pages(n);
    }
    return o;
}

static void bank_start(int load)         /* before the sound: scan all 6 slots, load newest active song */
{
    int i, best = -1;
    uint32_t best_seq = 0;
    bk.to = bk.er = -1;
    bk.seq = bk.wait = 0;
    for (i = 0; i < (int)BANK_LOG; i++) {
        bk.phys[i] = -1;
        bk.at[i] = bk.len[i] = bk.lseq[i] = 0;
        bk.tomb[i] = 0;
        bk.origin[i] = 0xFFu;
        bk.bpm[i] = bk.pat_mask[i] = bk.trk_cnt[i] = 0;
    }
    for (i = 0; i < (int)BANK_PHYS; i++)
        bk.fill[i] = bank_scan_phys(i);
    for (i = 0; i < (int)BANK_NSLOTS; i++) {
        if (bk.phys[i] >= 0 && !bk.tomb[i] && bk.len[i] > 0 &&
            (best < 0 || (int32_t)(bk.lseq[i] - best_seq) > 0)) {
            best = i;
            best_seq = bk.lseq[i];
        }
    }
    bk.active = best >= 0 ? best : 0;
    if (best >= 0 && load)
        h1_bank_load(plat_data(bank_off(bk.phys[best]) + bk.at[best]) + REC_BODY, bk.len[best]);
    bk.saved = bk.seen = h1_bank_gen();
}

static void bank_abort_bg(void)
{
    if (bk.to >= 0) {
        bk.fill[bk.to] = BANK_SLOT_BYTES;
        bk.to = -1;
    }
    if (bk.er >= 0) {
        bk.fill[bk.er] = BANK_SLOT_BYTES;
        bk.er = -1;
    }
}

static int bank_ensure_room(uint32_t need)
{
    int i, p = -1;
    for (i = 0; i < (int)BANK_PHYS; i++)
        if (bk.fill[i] + need <= BANK_SLOT_BYTES)
            return i;
    for (i = 0; i < (int)BANK_PHYS; i++)
        if (!bank_phys_pinned(i)) {
            p = i;
            break;
        }
    if (p < 0)
        return -1;
    bk.fill[p] = BANK_SLOT_BYTES;
    for (i = 0; i < (int)BANK_SECT; i++)
        if (plat_data_erase(bank_off(p) + (uint32_t)i * 4096u) != 0)
            return -1;
    bk.fill[p] = 0;
    return p;
}

static void bank_commit_meta(int dst_log, int p, uint32_t off_in_p, uint32_t len, uint32_t rseq,
                             uint8_t tomb, uint8_t orig, uint8_t bpm, uint8_t pm, uint8_t tc)
{
    bk.phys[dst_log] = p;
    bk.at[dst_log] = off_in_p;
    bk.len[dst_log] = len;
    bk.lseq[dst_log] = rseq;
    bk.tomb[dst_log] = tomb;
    bk.origin[dst_log] = orig;
    bk.bpm[dst_log] = bpm;
    bk.pat_mask[dst_log] = pm;
    bk.trk_cnt[dst_log] = tc;
    bk.seq = rseq;
}

static int bank_write_head(int dst_log, int p, uint32_t off_in_p, uint32_t len, uint32_t crc,
                           uint8_t flags, uint8_t orig, uint8_t bpm, uint8_t pm, uint8_t tc)
{
    uint8_t head[24];
    uint32_t off = bank_off(p) + off_in_p, rseq = bk.seq + 1u;
    const uint8_t *h;
    wr32(head, BANK_MAGIC);
    wr32(head + 4, rseq);
    wr32(head + 8, len);
    wr32(head + 12, crc);
    head[16] = (uint8_t)dst_log;
    head[17] = flags;
    head[18] = orig;
    head[19] = bpm;
    head[20] = pm;
    head[21] = tc;
    head[22] = 0;
    head[23] = 0;
    bk.fill[p] = off_in_p + REC_BODY + rec_pages(len);
    h = plat_data_write(off, head, sizeof head) == 0 ? plat_data(off) : 0;
    if (h && rd32(h) == BANK_MAGIC && rd32(h + 8) == len &&
        (len == 0 ? rd32(h + 12) == 0u : crc32_of(h + REC_BODY, len) == rd32(h + 12))) {
        bank_commit_meta(dst_log, p, off_in_p, len, rseq,
                         (uint8_t)((flags & BANK_FLAG_TOMB) != 0 || len == 0), orig, bpm, pm, tc);
        return 0;
    }
    bk.fill[p] = BANK_SLOT_BYTES;
    return -1;
}

static int bank_write_tomb(int dst_log)
{
    int p;
    uint32_t at;
    bank_abort_bg();
    p = bank_ensure_room(REC_BODY);
    if (p < 0)
        return -1;
    at = bk.fill[p];
    return bank_write_head(dst_log, p, at, 0, 0, BANK_FLAG_TOMB, 0xFFu, 0, 0, 0);
}

static int bank_write_from_flash(int dst_log, int src_log, uint8_t orig)
{
    static uint8_t page[REC_PAGE];
    uint32_t len, pos = 0, crc = 0xFFFFFFFFu, at, off;
    const uint8_t *src;
    uint8_t bpm, pm, tc;
    int p;
    if (src_log < 0 || src_log >= (int)BANK_LOG || bk.phys[src_log] < 0 || bk.tomb[src_log] || bk.len[src_log] == 0)
        return -1;
    len = bk.len[src_log];
    bpm = bk.bpm[src_log];
    pm = bk.pat_mask[src_log];
    tc = bk.trk_cnt[src_log];
    bank_abort_bg();
    p = bank_ensure_room(REC_BODY + rec_pages(len));
    if (p < 0)
        return -1;
    src = plat_data(bank_off(bk.phys[src_log]) + bk.at[src_log]) + REC_BODY;
    if (!src)
        return -1;
    at = bk.fill[p];
    off = bank_off(p) + at;
    while (pos < len) {
        uint32_t n = len - pos;
        uint32_t i;
        if (n > REC_PAGE)
            n = REC_PAGE;
        for (i = 0; i < n; i++)
            page[i] = src[pos + i];
        crc = crc32_run(crc, page, n);
        if (plat_data_write(off + REC_BODY + pos, page, n) != 0) {
            bk.fill[p] = BANK_SLOT_BYTES;
            return -1;
        }
        pos += n;
    }
    return bank_write_head(dst_log, p, at, len, ~crc, 0, orig, bpm, pm, tc);
}

static int bank_write_live(int dst_log)
{
    static uint8_t page[REC_PAGE];
    uint32_t size = h1_bank_size(), pos = 0, crc = 0xFFFFFFFFu, at, off;
    uint8_t bpm = 0, pm = 0, tc = 0;
    int p;
    if (size == 0 || size > BANK_SLOT_BYTES - REC_BODY)
        return -1;
    h1_bank_meta(&bpm, &pm, &tc);
    bank_abort_bg();
    p = bank_ensure_room(REC_BODY + rec_pages(size));
    if (p < 0)
        return -1;
    at = bk.fill[p];
    off = bank_off(p) + at;
    while (pos < size) {
        uint32_t n = size - pos;
        if (n > REC_PAGE)
            n = REC_PAGE;
        h1_bank_read(pos, page, n);
        crc = crc32_run(crc, page, n);
        if (plat_data_write(off + REC_BODY + pos, page, n) != 0) {
            bk.fill[p] = BANK_SLOT_BYTES;
            return -1;
        }
        pos += n;
    }
    return bank_write_head(dst_log, p, at, size, ~crc, 0, 0xFFu, bpm, pm, tc);
}

static int bank_slot_load(int slot)
{
    if (slot < 0 || slot >= (int)BANK_NSLOTS)
        return -1;
    if (slot != bk.active && (h1_bank_gen() != bk.saved || bk.to >= 0)) {
        bank_abort_bg();
        (void)bank_write_live(bk.active);
    }
    bank_abort_bg();
    bk.active = slot;
    if (bk.phys[slot] >= 0 && !bk.tomb[slot] && bk.len[slot] > 0) {
        const uint8_t *p = plat_data(bank_off(bk.phys[slot]) + bk.at[slot]);
        if (p)
            h1_bank_load(p + REC_BODY, bk.len[slot]);
    } else {
        h1_bank_clear_slot(slot);
    }
    bk.saved = bk.seen = h1_bank_gen();
    bk.wait = 0;
    return 0;
}

static int bank_slot_save(int slot)
{
    if (slot < 0 || slot >= (int)BANK_NSLOTS)
        return -1;
    if (slot != bk.active && bk.phys[slot] >= 0 && !bk.tomb[slot] && bk.len[slot] > 0)
        (void)bank_write_from_flash(BANK_TRASH, slot, (uint8_t)slot);
    if (bank_write_live(slot) != 0)
        return -1;
    bk.active = slot;
    bk.saved = bk.seen = h1_bank_gen();
    bk.wait = 0;
    return 0;
}

static int bank_slot_del(int slot)
{
    if (slot < 0 || slot >= (int)BANK_NSLOTS)
        return -1;
    if (bk.phys[slot] < 0 || bk.tomb[slot] || bk.len[slot] == 0)
        return -1;
    if (bank_write_from_flash(BANK_TRASH, slot, (uint8_t)slot) != 0)
        return -1;
    if (bank_write_tomb(slot) != 0)
        return -1;
    if (slot == bk.active) {
        h1_bank_clear();
        bk.saved = bk.seen = h1_bank_gen();
        bk.wait = 0;
    }
    return 0;
}

static int bank_slot_undo(void)
{
    int dst;
    if (bk.phys[BANK_TRASH] < 0 || bk.tomb[BANK_TRASH] || bk.len[BANK_TRASH] == 0)
        return -1;
    dst = bk.origin[BANK_TRASH] < BANK_NSLOTS ? (int)bk.origin[BANK_TRASH] : bk.active;
    if (bank_write_from_flash(dst, BANK_TRASH, 0xFFu) != 0)
        return -1;
    (void)bank_write_tomb(BANK_TRASH);
    bk.active = dst;
    if (bk.phys[dst] >= 0 && !bk.tomb[dst] && bk.len[dst] > 0) {
        const uint8_t *p = plat_data(bank_off(bk.phys[dst]) + bk.at[dst]);
        if (p)
            h1_bank_load(p + REC_BODY, bk.len[dst]);
    }
    bk.saved = bk.seen = h1_bank_gen();
    bk.wait = 0;
    return 0;
}

static int bank_active(void) { return bk.active; }
static int bank_trash_origin(void)
{
    if (bk.phys[BANK_TRASH] < 0 || bk.tomb[BANK_TRASH] || bk.len[BANK_TRASH] == 0)
        return -1;
    return bk.origin[BANK_TRASH] < BANK_NSLOTS ? (int)bk.origin[BANK_TRASH] : 0;
}
static int bank_busy(void) { return bk.to >= 0 || bk.er >= 0; }

static void bank_step(void)              /* every frame: non-blocking auto-save of active slot + silent erase */
{
    static uint8_t page[REC_PAGE];
    uint32_t gen = h1_bank_gen();
    int i;
    if (bk.to >= 0) {
        uint32_t off = bank_off(bk.to) + bk.to_at, n = bk.wlen - bk.wat;
        if (n) {
            if (n > REC_PAGE)
                n = REC_PAGE;
            h1_bank_read(bk.wat, page, n);
            bk.crc = crc32_run(bk.crc, page, n);
            if (plat_data_write(off + REC_BODY + bk.wat, page, n) != 0) {
                bk.fill[bk.to] = BANK_SLOT_BYTES;
                bk.to = -1;
                return;
            }
            bk.wat += n;
        } else {
            uint8_t bpm = 0, pm = 0, tc = 0;
            h1_bank_meta(&bpm, &pm, &tc);
            if (bank_write_head(bk.to_log, bk.to, bk.to_at, bk.wlen, ~bk.crc, 0, 0xFFu, bpm, pm, tc) == 0)
                bk.saved = bk.begun;
            bk.to = -1;
        }
        return;
    }
    if (gen != bk.seen) {
        bk.seen = gen;
        bk.wait = 0;
    }
    if (gen != bk.saved && ++bk.wait > BANK_WAIT && bk.er < 0) {
        uint32_t size = h1_bank_size();
        int cur_p = bk.phys[bk.active];
        for (i = 0; i < (int)BANK_PHYS; i++) {
            int p = cur_p >= 0 ? (cur_p + i) % (int)BANK_PHYS : i;
            if (bk.fill[p] + REC_BODY + rec_pages(size) <= BANK_SLOT_BYTES) {
                bk.to = p;
                bk.to_log = bk.active;
                bk.to_at = bk.fill[p];
                bk.wlen = size;
                bk.wat = 0;
                bk.crc = 0xFFFFFFFFu;
                bk.begun = gen;
                return;
            }
        }
    }
    if (h1_silent()) {                   /* a sector a frame, of an unpinned physical slot */
        if (bk.er < 0)
            for (i = 0; i < (int)BANK_PHYS; i++)
                if (bk.fill[i] != 0 && !bank_phys_pinned(i)) {
                    bk.er = i;
                    bk.er_k = 0;
                    bk.fill[i] = BANK_SLOT_BYTES;
                    break;
                }
        if (bk.er >= 0) {
            if (plat_data_erase(bank_off(bk.er) + bk.er_k * 4096u) != 0) {
                bk.er = -1;
                return;
            }
            if (++bk.er_k == BANK_SECT) {
                bk.fill[bk.er] = 0;
                bk.er = -1;
            }
        }
    }
}

#ifndef BANKSAVE_TEST
static int bank_meta_cb(int slot, H1SlotMeta *out)
{
    if (!out || slot < 0 || slot >= (int)BANK_LOG)
        return -1;
    out->used = (uint8_t)(bk.phys[slot] >= 0 && !bk.tomb[slot] && bk.len[slot] > 0);
    out->bpm = bk.bpm[slot];
    out->pat_mask = bk.pat_mask[slot];
    out->trk_cnt = bk.trk_cnt[slot];
    out->name[0] = 0;
    return 0;
}

static const H1SlotOps bank_slot_ops = {
    bank_active,
    bank_meta_cb,
    bank_trash_origin,
    bank_busy,
    bank_slot_load,
    bank_slot_save,
    bank_slot_del,
    bank_slot_undo,
};
#endif

void app_init(void)
{
    uint32_t blob[PLAT_STORE_MAX / 4];                      /* stack-local at boot: saves 3,840 B permanent .bss */
    uint32_t size;
    int n;
    h1_init(44100);
    h1_while_drawing(send_some);
    h1_midi_out(midi_send);
    h1_usb_host_fn(usb_host);
#if TWO_CORES
    if (plat_cpu2_set(1) == 0)                              /* (app_init is the one moment it can start) */
        h1_two_cores(core2_run, core2_wait);
#endif
#if PLAT_USB_CH >= 8
    h1_stems(plat_usb_ch, PLAT_USB_CH_STRIDE);              /* USB audio's channels 3..10: four stereo stems */
#endif
    if (last_start_failed()) {
        /* Started clean, nothing loaded. The bank is still looked through: not knowing where its newest
         * record is, bank_step took every slot for an old one and erased it the moment it was quiet, saved
         * patterns with it. */
        bank_start(0);
        h1_slot_ops(&bank_slot_ops);
        return;
    }
    h1_state(&size);
    n = size <= sizeof blob ? plat_store_load(OBJ_STATE, blob, sizeof blob) : -1;
    if (n > 0)
        h1_state_load(blob, (uint32_t)n);                   /* refused unless it is this version's, or one it knows */
    bank_start(1);                                          /* then the patterns (the state's load empties them) */
    h1_slot_ops(&bank_slot_ops);
    h1_boot_welcome();                                      /* Welcome A1 (Bobbi & Ripley) -> auto-load Cartridge Bay C */
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float gain_now;
    int held = h1_global_volume();                          /* (the knob may be the instrument's just now) */
    float p = (float)held * 0.001f;                         /* (held: a position, 0..1000, as h1_master was given it) */
    /* master_q12 is already fm1-base's square of the knob's position (APP_GAIN), so a held position is squared
     * here first: the held volume is then the one the knob gave a moment ago. (It was not, and holding made
     * everything louder: #38.) */
    float c = (float)h1_volume_cap() * 0.001f;              /* PLAY's MAX VOL (0.4.0): MASTER all the way up gives
                                                             * what it gives at that place, and less below */
    float m = (held < 0 ? (float)master_q12 * (1.0f / 4096.0f) : p * p) * c * c;
    float gain = m * m;                                     /* and the square of that: MASTER's curve on the FM-1 */
    uint32_t i, t0 = plat_ticks24(), us;
#if PLAT_USB_CH >= 8
    uint32_t run = 0;
    int16_t *u = plat_usb_ch(0, &run);                      /* the stems, at MASTER too (NULL: nobody records) */
#endif
    h1_render(lr, n);                                       /* 24-bit, already limited */
    for (i = 0; i < n; i++) {
        gain_now += (gain - gain_now) * 0.004f;             /* ~5 ms: turning MASTER does not click */
        lr[2 * i] = (int32_t)((float)lr[2 * i] * gain_now);
        lr[2 * i + 1] = (int32_t)((float)lr[2 * i + 1] * gain_now);
#if PLAT_USB_CH >= 8
        if (u) {
            int32_t g = (int32_t)(gain_now * 32768.0f), k;
            if (!run && !(u = plat_usb_ch(i, &run)))
                continue;
            for (k = 0; k < 8; k++)
                u[k] = (int16_t)(u[k] * g >> 15);
            u += PLAT_USB_CH_STRIDE;
            run--;
        }
#endif
    }
    us = US(plat_ticks24() - t0);
    pf_audio += us;
    pf_blocks++;
    if (us > pf_audio_max)
        pf_audio_max = us;
    pf_block_us = n * 1000000u / 44100u;
#ifndef PLAT_HOST
    if (pf_block_us)
        h1_load((int)(us * 100u / pf_block_us));
#endif
}

void app_panic(void) { h1_midi(0xB0, 123, 0); }

/* ---- the panel's setup (0.3.1) ----------------------------------------------------------------
 * fm1-base's lcd_init resets the ST7789V and sets it up (fm1.toml lcd_panel: M-VAVE's register values
 * too). Newer FM-1s, the ones with the FM-1/M-VAVE logo under the screen, came back washed out, without
 * reds, or blank. So the same register values go once more here in the order M-VAVE's own firmware sends
 * them (display off, sleep out, porch, gate, VCOM, power, gammas, then pixel format, scan, inversion and
 * display on), with its two extra settings: the second data line off (E7) and full brightness (51).
 *
 * The panel's clock: M-VAVE's firmware runs it at 12 MHz, fm1-base at 60 (about 44 measured). SETUP's SCREEN:
 * AUTO and FAST are 60, SAFE is 12 for a screen that shows noise. (0.3.1's AUTO was 12 on the FM-1s with the
 * newer flash chip, the UC25HQ80: a busy picture then took three times as long to send, 0.3.2.) */
#ifndef PLAT_HOST
static const uint8_t SCR_SEQ[] = {         /* command, count, the bytes; command 0: wait that many ms */
    0x28, 0, 0x00, 100,                      /* DISPOFF */
    0x11, 0, 0x00, 120,                      /* SLPOUT */
    0xB2, 5, 0x0C, 0x0C, 0x0C, 0x00, 0x33,   /* PORCTRL */
    0xB7, 1, 0x56,                           /* GCTRL */
    0xBB, 1, 0x18,                           /* VCOMS */
    0xC0, 1, 0x2C,                           /* LCMCTRL */
    0xC2, 1, 0x01,                           /* VDVVRHEN */
    0xC3, 1, 0x1F,                           /* VRHS */
    0xC4, 1, 0x20,                           /* VDVS */
    0xC6, 1, 0x0F,                           /* FRCTRL2: 60 Hz */
    0xD0, 2, 0xA6, 0xA1,                     /* PWCTRL1 */
    0xE0, 14, 0xD0, 0x0D, 0x14, 0x0B, 0x0B, 0x07, 0x3A, 0x44, 0x50, 0x08, 0x13, 0x13, 0x2D, 0x32,
    0xE1, 14, 0xD0, 0x0D, 0x14, 0x0B, 0x0B, 0x07, 0x3A, 0x44, 0x50, 0x08, 0x13, 0x13, 0x2D, 0x32,
    0x36, 1, 0x00,                           /* MADCTL */
    0x3A, 1, 0x55,                           /* COLMOD: RGB565 */
    0xE7, 1, 0x00,                           /* SPI2EN: one data line */
    0x51, 1, 0xFF,                           /* WRDISBV: full */
    0x21, 0,                                 /* INVON */
    0x13, 0,                                 /* NORON */
};
#define SCR_SLOW 4u                        /* 12 MHz, M-VAVE's own */
static int scr_speed = -1;

static void scr_setup(void)
{
    uint32_t r, i;
    fm1_lcd_baud(SCR_SLOW);                /* (the setup itself always at the slow clock) */
    for (r = 0; r < sizeof SCR_SEQ; r += 2u + (SCR_SEQ[r] ? SCR_SEQ[r + 1u] : 0u)) {
        if (!SCR_SEQ[r]) {
            lcd_spin(SCR_SEQ[r + 1u] * 25000u);    /* (~1 ms a unit, as fm1-base's init waits) */
            continue;
        }
        lcd_cmd(SCR_SEQ[r]);
        for (i = 0; i < SCR_SEQ[r + 1u]; i++)
            lcd_small[16u + i] = SCR_SEQ[r + 2u + i];
        if (SCR_SEQ[r + 1u])
            lcd_data(lcd_small + 16, SCR_SEQ[r + 1u]);
    }
    lcd_sync();
}

static void scr_clock(void)                /* SETUP's SCREEN, whenever it changes */
{
    int s = h1_screen(), slow = s == 2;
    if (s == scr_speed)
        return;
    scr_speed = s;
    lcd_sync();
    fm1_lcd_baud(slow ? SCR_SLOW : LCD_BAUD);
}
#else
static void scr_setup(void) {}
static void scr_clock(void) {}
#endif

void app_splash(void)
{
    scr_setup();
    lcd_fill(0, 0, 240, 240, 0);
#ifndef PLAT_HOST
    lcd_cmd(0x29);                           /* DISPON (again: the DISPOFF above) */
#endif
}

void app_ui_init(void) { lcd_fill(0, 0, 240, 240, 0); }

static uint32_t dirty_ms;                   /* when the state was first waiting to be saved, with no note sounding */
static int dirty_wait;

void app_frame(void)
{
    uint32_t t0, t1, t2;
    scr_clock();
    input();
    usb_news();
    if (plat_ms() > 700u)                                   /* (at power-on the converter is still settling) */
        h1_master((int)(plat_master() * 1000u / 4096u));    /* shown while it turns; the gain is app_render's */
    t0 = plat_ticks24();
    h1_frame(plat_ms());                                    /* (and most of the last frame goes out meanwhile) */
    t1 = plat_ticks24();
    send_rest();                                            /* what is left of the last frame */
    palette_sync();
    h1_present_begin();                                     /* this frame, queued: it goes out during the next */
    t2 = plat_ticks24();
    sent.bytes += h1_present_bytes();
    sent.rects += (uint32_t)h1_present_rects();
    pf.frames++;
    pf.draw += US(t1 - t0);
    pf.send += US(t2 - t1);
    if (US(t1 - t0) > pf.draw_max) pf.draw_max = US(t1 - t0);
    if (US(t2 - t1) > pf.send_max) pf.send_max = US(t2 - t1);
    plat_glow(1);
    {
        uint32_t bl = h1_button_leds(), kl = h1_key_leds(), mid, low, play = 1u << B_PLAY;
        h1_key_glow(&mid, &low);
        plat_leds(bl, kl);
        if (low) {                              /* (plat_leds has no dim keys: the same lights, with them) */
            uint32_t dim = ((1u << NB) - 1u) & ~bl;
            bl = (bl & ~play) | (bl & play ? LED_PLAY_GREEN : 0u);
            dim = (dim & ~play) | (dim & play ? LED_PLAY_GREEN : 0u);
            plat_lights(bl, kl, dim, low, 2);
        }
        plat_lights_mid(0, mid);
    }
    speak();
    /* the state's save erases flash, which stalls the sound for a moment: only when nothing is sounding. The
     * pattern bank goes into its slots a page a frame, playing or not (bank_step). */
    /* (and not while an echo or a reverb still rings, either: the stall cuts its tail, #58. With no note
     * sounding for half a minute, a tail that never ends does not keep a change from being saved.) */
    if (!h1_state_dirty() || h1_voices_active())
        dirty_wait = 0;
    else if (!dirty_wait) {
        dirty_wait = 1;
        dirty_ms = plat_ms();
    }
    if (dirty_wait && (h1_silent() || h1_state_asked() || plat_ms() - dirty_ms > 30000u)) {
        uint32_t size;
        const void *p = h1_state(&size);
        dirty_wait = 0;
        if (plat_store_save(OBJ_STATE, p, size) == 0)
            h1_state_saved();
    } else
        bank_step();
}

void app_input_only(void) { input(); }

/* SysEx in: nothing is asked of it now (the loop recorder's export to a .mid went with the loop) */
int app_sysex(const uint8_t *p, uint32_t n)
{
    (void)p;
    (void)n;
    return 0;
}

/* ---- a screen reader (fm1-reader) ------------------------------------------------------------
 * The picture is not text, so the reader hears what the controls are set to: the instrument and
 * its algorithm when either changes, the four knobs' names when a page opens, and a control's
 * name and value once it has stopped turning. */
static char *say_cat(char *d, char *end, const char *s)
{
    while (s && *s && d < end)
        *d++ = *s++;
    *d = 0;
    return d;
}

static char *say_num(char *d, char *end, uint32_t v)
{
    char b[10];
    int n = 0;
    do
        b[n++] = (char)('0' + v % 10u);
    while ((v /= 10u) != 0u && n < 10);
    while (n && d < end)
        *d++ = b[--n];
    *d = 0;
    return d;
}

static void say_perf(void)
{
    char t[150], *d, *end = t + sizeof t - 1;
    uint32_t f, ms = plat_ms() - pf.since_ms, n = pf.frames ? pf.frames : 1u, nb, au, am;
    f = plat_lock();
    nb = pf_blocks; au = pf_audio; am = pf_audio_max;
    pf_blocks = pf_audio = pf_audio_max = 0;
    plat_unlock(f);
    d = say_cat(t, end, "PERF. FPS ");
    d = say_num(d, end, ms ? (pf.frames * 1000u + ms / 2u) / ms : 0u);
    d = say_cat(d, end, ". DRAW ");
    d = say_num(d, end, (pf.draw / n + 500u) / 1000u);
    d = say_cat(d, end, " MAX ");
    d = say_num(d, end, (pf.draw_max + 500u) / 1000u);
    d = say_cat(d, end, ". SEND ");
    d = say_num(d, end, (pf.send / n + 500u) / 1000u);
    d = say_cat(d, end, " MAX ");
    d = say_num(d, end, (pf.send_max + 500u) / 1000u);
    d = say_cat(d, end, ". AUDIO ");
    d = say_num(d, end, nb ? (au / nb) * 100u / pf_block_us : 0u);
    d = say_cat(d, end, " MAX ");
    d = say_num(d, end, am * 100u / pf_block_us);
    d = say_cat(d, end, ". KB ");                           /* sent to the panel a frame, and in how many rectangles */
    d = say_num(d, end, (sent.bytes / n + 512u) / 1024u);
    d = say_cat(d, end, " RECTS ");
    d = say_num(d, end, (sent.rects + n / 2u) / n);
    sent.bytes = sent.rects = 0;
    if (plat_stack_left(PLAT_STK_MAIN) >= 0 && plat_stack_left(PLAT_STK_IRQ) >= 0) {
        d = say_cat(d, end, ". STACK ");                    /* bytes never used since the start */
        d = say_num(d, end, (uint32_t)plat_stack_left(PLAT_STK_MAIN));
        d = say_cat(d, end, " ");
        d = say_num(d, end, (uint32_t)plat_stack_left(PLAT_STK_IRQ));
    }
#if TWO_CORES
    /* the cores making the sound, then: with two, how deep the second's stack has gone; with one, why
     * (plat_cpu2_gave_up) */
    d = say_cat(d, end, plat_cpu2_on() ? ". CORES 2 " : ". CORES 1 ");
    say_num(d, end, plat_cpu2_on() ? plat_cpu2_stack() : (uint32_t)plat_cpu2_gave_up());
#endif
    ann_say(t, 0, ANN_NOW);
    pf.frames = pf.draw = pf.draw_max = pf.send = pf.send_max = 0;
    pf.since_ms = plat_ms();
}

static void speak(void)
{
    static int inst_was = -1, algo_was = -1, page_was = -1, val_was[H1_NENC];
    char t[96], *d, *end = t + sizeof t - 1;
    int inst = h1_instrument(), algo = h1_algorithm(), page = h1_page(), k, quiet = 0;
    if (ann_on()) {
        int where = ann_where();
        if (where || inst != inst_was || algo != algo_was) {
            d = say_cat(t, end, where ? APP_NAME ". " : "");
            d = say_cat(d, end, h1_instrument_name(inst));
            d = say_cat(d, end, ". ");
            say_cat(d, end, h1_algo_name(inst, algo));
            ann_say(t, 0, ANN_NOW);
            quiet = 1;                                      /* the knobs all changed with it: not said */
        }
        if (where || page != page_was) {
            d = say_cat(t, end, page ? "PAGE" : "HOME");
            for (k = H1_ENC_K1; k <= H1_ENC_K4; k++) {
                const char *name = 0;
                h1_control(k, 0, 0, &name, 0);
                d = say_cat(d, end, ". ");
                d = say_cat(d, end, name);
            }
            ann_say(t, 0, quiet ? 0 : ANN_NOW);
            quiet = 1;
        }
        for (k = 0; k < H1_NENC; k++) {
            const char *name = 0, *text = 0;
            int v = h1_control(k, 0, 0, &name, &text);
            if (v != val_was[k] && !quiet && k != H1_ENC_PRESET && k != H1_ENC_ALGO) {
                d = say_cat(t, end, name);
                d = say_cat(d, end, " ");
                say_cat(d, end, text);
                ann_later(t, ANN_NOW, 250u, plat_ms());
            }
            val_was[k] = v;
        }
    }
    inst_was = inst;
    algo_was = algo;
    page_was = page;
    if (pf_ask) {
        pf_ask = 0;
        if (ann_on())
            say_perf();
    }
    ann_tick(plat_ms());
}

/* the platform's own short messages (an update starting, a save that failed): to the reader */
void app_say(const char *a, const char *b)
{
    if (ann_on())
        ann_say(a, b, ANN_NOW | ANN_KEEP);
}
