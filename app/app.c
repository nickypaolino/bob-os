/* h1 on the FM-1 (fm1-base). The whole firmware is the portable core in ../core; this file only
 * passes the panel in, and the sound, the lights and the changed parts of the picture out. */
#include "app.h"
#include "../core/ui_seq.h"
#include "../core/h1.h"
#include "../core/seq.h"
#include "turn.h"
#include "pot.h"

/* ---- the screen: 8-bit ink through the palette into RGB565, band by band -------------------- */
#define BAND_ROWS 20                     /* the core never asks for a taller rectangle */
static uint16_t band[2][240 * BAND_ROWS] PLAT_POOL;   /* two, so one can go out while the next is filled */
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
    uint16_t *dst = band[band_i];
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
    lcd_blit((uint32_t)sq[0], (uint32_t)sq[1], (uint32_t)sq[2], (uint32_t)sq[3], band[band_i]);
    band_i ^= 1u;                        /* the other band is free: the transfer before this one is over */
    sq_full = 0;
}

static void send_some(void)
{
    if (h1_heavy_audio()) return;        /* heavy audio: defer mid-draw 20-row SPI dribble; flush atomically in send_rest() */
    if (!sq_full)
        band_fill();
    else if (panel_idle())
        band_send();
}

static void input(void);

static void send_rest(void)
{
    for (;;) {
        if (!sq_full)
            band_fill();
        if (!sq_full)
            return;
        band_send();
        input();                                 /* post-draw key/knob poll between SPI bands (reentrancy-safe) */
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
static volatile uint32_t hud_blocks, hud_au, hud_am, hud_ovr, hud_wait;
static volatile uint32_t hud_sa[H1_NSTAGE], hud_sm[H1_NSTAGE];    /* the stages' ticks: all turns, and the longest one's */
static uint32_t hud_frames, hud_ms, hud_draw, hud_send, hud_bytes;
static uint8_t pf_ask;

/* ---- the panel ------------------------------------------------------------------------------ */
static uint32_t keys_was, btn_was;
static uint32_t last_edit_ms;

/* MIDI in (USB and the TRS jack): read here, in the main loop, because the core's event queue has one
 * writer and the panel is it */
static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint8_t st_b = (uint8_t)(pkt >> 8);
        if ((st_b & 0xF0u) == 0xB0u && ((pkt >> 16) & 0xFFu) == 119u)
            pf_ask = 1;                                     /* (see "how long things take") */
        else {
            if (st_b < 0xF8u) last_edit_ms = plat_ms();     /* ignore MIDI System Realtime (Clock/Active Sensing 0xF8..0xFF) */
            h1_midi(st_b, (uint8_t)(pkt >> 16), (uint8_t)(pkt >> 24));
        }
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

/* input() hands the platform's control numbers to h1 as they are: the orders must be the same (a swap makes
 * the knob labelled ALGO turn PRESETS). base/include/plat.h: B_* and EN_*; core/h1.h: H1_BTN_* and H1_ENC_*. */
_Static_assert(B_FX == H1_BTN_FX && B_SEL == H1_BTN_SEL && B_ENV == H1_BTN_ENV && B_LFO == H1_BTN_LFO &&
               B_EDIT == H1_BTN_EDIT && B_GLO == H1_BTN_GLO && B_HOME == H1_BTN_HOME && B_SAVE == H1_BTN_SAVE &&
               B_ARP == H1_BTN_ARP && B_SEQ == H1_BTN_SEQ && B_PLAY == H1_BTN_PLAY && B_REC == H1_BTN_REC &&
               B_OCTDN == H1_BTN_OCTDN && B_OCTUP == H1_BTN_OCTUP && NB == H1_NBTN, "B_* and H1_BTN_* differ");
_Static_assert(EN_SELECT == H1_ENC_SELECT && EN_ALGO == H1_ENC_ALGO && EN_PRESET == H1_ENC_PRESET &&
               EN_K1 == H1_ENC_K1 && EN_K2 == H1_ENC_K2 && EN_K3 == H1_ENC_K3 && EN_K4 == H1_ENC_K4 &&
               NE == H1_NENC, "EN_* and H1_ENC_* differ");

static void input(void)
{
    uint32_t keys = plat_keys(), btn = plat_buttons(), k;
    int act = 0;
    for (k = 0; k < NKEYS; k++)
        if ((keys ^ keys_was) >> k & 1u) {
            act = 1;
            h1_key((int)k, (int)(keys >> k & 1u));
        }
    for (k = 0; k < NB; k++)
        if ((btn ^ btn_was) >> k & 1u) {
            act = 1;
            h1_button((int)k, (int)(btn >> k & 1u));        /* B_* and H1_BTN_* are the same order */
        }
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc((int)k);                       /* EN_* and H1_ENC_* too */
        if (d) {
            act = 1;
            h1_encoder((int)k, (int)d);
        }
    }
    if (act)
        last_edit_ms = plat_ms();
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
#include "../core/seq.h"
static int host_bad_start;                                  /* the tests' "badstart": the next start is one */
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)c; (void)d;
    if (!strcmp(cmd, "expect") && !strcmp(a, "song_steps")) {   /* expect song_steps N: trigs in pattern A */
        int n = seq_live_pat(0)->step_used;
        if (n != (int)strtoul(b, 0, 0)) {
            printf("FAIL expect song_steps == %s, got %d\n", b, n);
            exit(1);
        }
        printf("  ok song_steps == %d\n", n);
        return 1;
    }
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
static int core2_wait(void)
{
    uint32_t t = plat_ticks24();
    int r = plat_cpu2_wait();
    hud_wait += US(plat_ticks24() - t);                     /* time waiting for the second core: part of AUDIO % on core 1 */
    return r;
}
#endif

/* MIDI out, to the computer over USB (the FM-1's TRS jack is an input only): the core's notes from the render,
 * its knobs from the main loop; plat_midi_send takes both. With nobody listening there is no room, and nothing
 * is queued. A note-on or a knob goes only while there is room to spare, so the queue never fills with them
 * and leaves a note-off out (a note the computer would then hold for ever). */
#define MIDI_SPARE 16u
static void midi_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint32_t cin = status >= 0xF8u ? 0x0Fu : (uint32_t)(status >> 4);
    uint32_t pkt = cin | ((uint32_t)status << 8) | ((uint32_t)d1 << 16) | ((uint32_t)d2 << 24);
    uint32_t ports = h1_midi_out_ports();
    uint32_t to = ((ports & 1u) ? TO_USB : 0u) | ((ports & 2u) ? TO_BLE : 0u);
    uint32_t room;
    int hi_prio;
    if (!to) return;
    room = plat_midi_out_room(to);
    hi_prio = ((status & 0xF0u) == 0x80u) ||
              (((status & 0xF0u) == 0xB0u) && d1 == 123u) ||
              (status == 0xFCu);
    if (hi_prio ? (room > 0u) : (status == 0xF8u ? (room > 8u) : (room > MIDI_SPARE)))
        plat_midi_send(pkt, to);
}

int app_ble_at_boot(void) { return h1_midi_ble_boot(); }
static void ble_ctrl(int on) { plat_ble_enable(on); }

typedef char songs_in_the_data_area[SEQ_STORE_LO >= PLAT_DATA_LO && SEQ_STORE_HI <= 0xDC000u ? 1 : -1];
typedef char ble_store_clear_of_songs_and_panel[BLE_STORE_ADDR >= SEQ_STORE_HI && BLE_STORE_ADDR + 0x2000u <= 0xDC000u ? 1 : -1];
typedef char a_store_object_each[SEQ_STORE_N == SQ_STORE_OBJS ? 1 : -1];
typedef char a_song_part_fits_the_buffer[PLAT_STORE_MAX / 4 * 4 >= SQ_PART_MAX ? 1 : -1];

static uint32_t blob[PLAT_STORE_MAX / 4];   /* words: the store fills it, the core reads it. At the start the state;
                                             * after that the songs' (main loop only) */
static int song_read(uint32_t o, void *dst, uint32_t max)
{
    return o < SEQ_STORE_N ? plat_store_load(OBJ_SEQ + o, dst, max) : -1;
}
static int song_write(uint32_t o, const void *src, uint32_t len)
{
    return o < SEQ_STORE_N ? plat_store_save(OBJ_SEQ + o, src, len) : -1;
}

static uint32_t state_fnv1a(const void *p, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    uint32_t h = 2166136261u;
    while (n--) {
        h ^= *b++;
        h *= 16777619u;
    }
    return h;
}
static uint32_t last_saved_hash;
static uint8_t  last_saved_ok;
static uint32_t seen_dirty_hash;
static uint8_t  seen_dirty_ok;
static uint32_t last_upreset_hash;
static uint8_t  last_upreset_ok;
#define APP_AUTOSAVE_QUIET_MS 5000u

#ifndef PLAT_HOST
static uint32_t fnv1a_str(uint32_t h, const char *s)
{
    while (s && *s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}
#endif

static uint32_t app_fw_stamp(void)
{
    uint32_t h = 2166136261u;
    h ^= (uint32_t)H1_FW_REV;
    h *= 16777619u;
#ifdef FM1B_BUILD
    h ^= (uint32_t)FM1B_BUILD;
    h *= 16777619u;
#endif
#ifndef PLAT_HOST
#ifdef APP_VERSION
    /* fm1b_config.h defines APP_VERSION "DEV" on dev builds and a version tag on --release builds.
     * Include __DATE__/__TIME__ ONLY on DEV builds so core/-only dev flashes reset cleanly while
     * --release builds preserve user songs & settings across identical-rev flashes! */
    {
        const char *av = APP_VERSION;
        if (av[0] == 'D' && av[1] == 'E' && av[2] == 'V' && av[3] == '\0') {
            h = fnv1a_str(h, __DATE__);
            h = fnv1a_str(h, __TIME__);
        }
    }
#else
    h = fnv1a_str(h, __DATE__);
    h = fnv1a_str(h, __TIME__);
#endif
#endif
    return h ? h : 1u;
}

static uint32_t ticks(void) { return plat_ticks24(); }
static Turn turn;
static int late(void)
{
    int was = turn.over, is = turn_late(&turn, plat_ticks24());
    if (is && !was) hud_ovr++;
    return is;
}

void app_init(void)
{
    uint32_t size, stamp = app_fw_stamp();
    int n;
    last_saved_hash = 0u;
    last_saved_ok = 0u;
    seen_dirty_hash = 0u;
    seen_dirty_ok = 0u;
    last_edit_ms = plat_ms();
    last_upreset_hash = 0u;
    last_upreset_ok = 0u;
    h1_init(44100);
    h1_set_fw_stamp(stamp);
    h1_while_drawing(send_some);
    h1_clock_fn(ticks);
#ifndef PLAT_HOST
    h1_late_fn(late);
#endif
    h1_midi_out(midi_send);
    h1_ble_ctrl(ble_ctrl);
    h1_usb_host_fn(usb_host);
#if TWO_CORES
    if (plat_cpu2_set(1) == 0)                              /* (app_init is the one moment it can start) */
        h1_two_cores(core2_run, core2_wait);
#endif
#if PLAT_USB_CH >= 8
    h1_stems(plat_usb_ch, PLAT_USB_CH_STRIDE);              /* USB audio's channels 3..10: four stereo stems */
#endif
    h1_song_io(song_read, song_write, (uint8_t *)blob);     /* (SONGS saves and loads even after a bad start) */
    if (last_start_failed())
        return;
    h1_state(&size);
    n = size <= sizeof blob ? plat_store_load(OBJ_STATE, blob, sizeof blob) : -1;
    if (n > 0 && h1_state_matches_stamp(blob, (uint32_t)n, stamp)) {
        const void *p;
        h1_state_load(blob, (uint32_t)n);                   /* same firmware build rebooting: restore state & song */
        h1_song_boot();
        p = h1_state(&size);
        last_saved_hash = state_fnv1a(p, size);
        last_saved_ok = 1u;
    } else {
        /* Fresh flash of a new firmware commit (or blank/older NVS):
         * wipe stale pre-flash songs and persist the clean FIRST-OPEN factory state stamped with this build. */
        uint32_t o, zero = 0u;
        const void *p;
        for (o = 0; o < SEQ_STORE_N; o++) {
            if (plat_store_load(OBJ_SEQ + o, blob, sizeof blob) > 0)
                plat_store_save(OBJ_SEQ + o, &zero, sizeof zero);
        }
        h1_song_boot();
        p = h1_state(&size);
        if (plat_store_save(OBJ_STATE, p, size) == 0) {
            last_saved_hash = state_fnv1a(p, size);
            last_saved_ok = 1u;
        }
    }
    /* Load persistent user sound presets (survive BOTH power cycles AND H1_VERSION firmware upgrades!) */
    h1_upresets(&size);
    n = size <= sizeof blob ? plat_store_load(OBJ_UPRESET, blob, sizeof blob) : -1;
    if (n > 0 && h1_upresets_load(blob, (uint32_t)n) == 0) {
        const void *up = h1_upresets(&size);
        last_upreset_hash = state_fnv1a(up, size);
        last_upreset_ok = 1u;
    }
}

/* where MASTER stands, 0..4096: read once a frame (pot.h), shown and heard alike */
static volatile int32_t master_at = -1;
static void master_read(void)
{
#ifdef PLAT_HOST
    master_at = (int32_t)plat_master();
#else
    static Pot pot;
    int32_t a = fm1_an.con || fm1_an.pend ? (int32_t)fm1_an.master : fm1_adc_read(FM1_ADC_MASTER);
    if (a >= 0)                                  /* (a remote's or the mirror's place comes first, as in plat_master) */
        master_at = (int32_t)mirror_in_master(remote.master >= 0 ? (uint32_t)remote.master : pot_step(&pot, a * 4));
#endif
}

static __attribute__((noinline)) PLAT_RAM_CODE void app_apply_gain(int32_t *lr, uint32_t n, float gain, float *gp, int speaker)
{
    float g = *gp, diff = gain - g;
    uint32_t i;
    if (diff < 0.0f) diff = -diff;
    if (diff < 1.0e-5f) {
        *gp = gain;
        if (gain >= 0.9999f) {
            if (speaker) {
                for (i = 0; i < n; i++) {
                    int32_t m = (lr[2 * i] >> 1) + (lr[2 * i + 1] >> 1);
                    lr[2 * i] = lr[2 * i + 1] = m;
                }
            }
            return;
        }
        if (gain <= 1.0e-6f) {
            for (i = 0; i < 2u * n; i++) lr[i] = 0;
            return;
        }
        if (speaker) {
            for (i = 0; i < n; i++) {
                int32_t sl = (int32_t)((float)lr[2 * i] * gain);
                int32_t sr = (int32_t)((float)lr[2 * i + 1] * gain);
                int32_t m = (sl >> 1) + (sr >> 1);
                lr[2 * i] = lr[2 * i + 1] = m;
            }
        } else {
            for (i = 0; i < 2u * n; i++)
                lr[i] = (int32_t)((float)lr[i] * gain);
        }
        return;
    }
    for (i = 0; i < n; i++) {
        int32_t sl, sr;
        g += (gain - g) * 0.0015f;
        sl = (int32_t)((float)lr[2 * i] * g);
        sr = (int32_t)((float)lr[2 * i + 1] * g);
        if (speaker) {
            int32_t m = (sl >> 1) + (sr >> 1);
            sl = sr = m;
        }
        lr[2 * i] = sl;
        lr[2 * i + 1] = sr;
    }
    *gp = g;
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float gain_now;
    int held = h1_global_volume();                          /* (the knob may be the instrument's just now) */
    /* where MASTER stands (not master_q12: the platform's average, squared), or stood when it was held */
    float p = held < 0 ? (float)(master_at < 0 ? (int32_t)plat_master() : master_at) * (1.0f / 4096.0f) : (float)held * 0.001f;
    float c = (float)h1_volume_cap() * 0.001f;              /* MAX VOL: all the way up gives c squared, and less below */
    float gain = h1_taper(p) * c * c;
    uint32_t i, t0 = plat_ticks24(), us;
#if !defined(PLAT_HOST) && PLAT_USB_CH >= 8
    uint32_t run = 0;
    int usb_rec = (plat_usb_ch(0, &run) != 0);
#elif !defined(PLAT_HOST)
    int usb_rec = 0;
#endif
    (void)master_q12;
    turn_begin(&turn, t0, n);
#ifndef PLAT_HOST
    const int speaker = plat_headphones() == 0 && !usb_rec;
#else
    const int speaker = 0;
#endif
    h1_render(lr, n);                                       /* 24-bit, already limited; USB stems stay pre-MASTER unity */
    {
        void (*volatile gain_fn)(int32_t *, uint32_t, float, float *, int) = app_apply_gain;
        gain_fn(lr, n, gain, &gain_now, speaker);
    }
    turn_end(&turn, plat_ticks24(), n);
    us = US(plat_ticks24() - t0);
    pf_audio += us;
    pf_blocks++;
    if (us > pf_audio_max)
        pf_audio_max = us;
    hud_au += us;
    hud_blocks++;
    {
        uint32_t st[H1_NSTAGE];
        h1_stage_take(st);
        for (i = 0; i < H1_NSTAGE; i++) {
            hud_sa[i] += st[i];
            if (us > hud_am) hud_sm[i] = st[i];
        }
    }
    if (us > hud_am)
        hud_am = us;
    pf_block_us = n * 1000000u / 44100u;
    h1_load(turn.over ? H1_LOAD_CUT : (int)(us * 100u / (pf_block_us ? pf_block_us : 1u)));   /* the CPU guard: this block's share of its time */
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
static uint32_t upreset_ms;                 /* when user presets were first waiting to be saved */
static int upreset_wait;

#ifndef PLAT_HOST
static volatile uint8_t  led_sd_rec, led_sd_pred, led_sd_pgrn, led_sd_mask;
static volatile uint16_t led_sd_bmid;
static volatile uint32_t led_sd_kulow, led_sd_kmed, led_sd_khi;

static void led_sd_paint(uint8_t msk)
{
    uint32_t i, ku = led_sd_kulow, km = led_sd_kmed, kh = led_sd_khi;
    uint16_t bm = led_sd_bmid;
    if (led_sd_rec) {
        uint8_t q = led_pos[panel.btn[B_REC]], m = (uint8_t)(1u << (q & 7u));
        if (msk & 1u) fm1_led[q >> 3] |= m;
        else          fm1_led[q >> 3] &= (uint8_t)~m;
    }
    if (led_sd_pred) {
        uint8_t q = led_pos[panel.btn[B_PLAY]], m = (uint8_t)(1u << (q & 7u));
        if (msk & 2u) fm1_led[q >> 3] |= m;
        else          fm1_led[q >> 3] &= (uint8_t)~m;
    }
    if (led_sd_pgrn) {
        if (msk & 4u) fm1_led[8] |= 1u << 1;
        else          fm1_led[8] &= (uint8_t)~(1u << 1);
    }
    if (bm) {
        int on = (msk & 8u) != 0u;
        for (i = 0; i < NB; i++)
            if (bm >> i & 1u) {
                uint8_t q = led_pos[panel.btn[i]];
                if (q != 0xFFu) {
                    uint8_t m = (uint8_t)(1u << (q & 7u));
                    if (on) fm1_led[q >> 3] |= m;
                    else    fm1_led[q >> 3] &= (uint8_t)~m;
                }
            }
    }
    if (ku) {
        int on = (msk & 16u) != 0u;
        for (i = 0; i < NKEYS; i++)
            if (ku >> i & 1u) {
                uint8_t q = led_pos[14u + i];
                if (q != 0xFFu) {
                    uint8_t m = (uint8_t)(1u << (q & 7u));
                    if (on) fm1_led_dim[q >> 3] |= m;
                    else    fm1_led_dim[q >> 3] &= (uint8_t)~m;
                }
            }
    }
    if (km) {                                    /* ALL MED: 11/64 (~172 Hz, flicker-free) over 3.2 us floor (+15% over dim) */
        int on = (msk & 32u) != 0u;
        for (i = 0; i < NKEYS; i++)
            if (km >> i & 1u) {
                uint8_t q = led_pos[14u + i];
                if (q != 0xFFu) {
                    uint8_t m = (uint8_t)(1u << (q & 7u));
                    if (on) fm1_led[q >> 3] |= m;
                    else    fm1_led[q >> 3] &= (uint8_t)~m;
                }
            }
    }
    if (kh) {                                    /* ALL HI: 26/64 (~40.6%, matches active button glow, 1 kHz steady) */
        int on = (msk & 64u) != 0u;
        for (i = 0; i < NKEYS; i++)
            if (kh >> i & 1u) {
                uint8_t q = led_pos[14u + i];
                if (q != 0xFFu) {
                    uint8_t m = (uint8_t)(1u << (q & 7u));
                    if (on) fm1_led[q >> 3] |= m;
                    else    fm1_led[q >> 3] &= (uint8_t)~m;
                }
            }
    }
}

/* 1 kHz TIMER5 sigma-delta LED dimmer:
 *   - REC & PLAY red: 32/64 (50%, pulled down ~15% from 59% to sit closer to SEQ & match 1:1)
 *   - PLAY green: 32/64 (50%)
 *   - Active mode/page buttons (SEQ, SEL, EDIT, SAVE, GLO...): 26/64 (~41%, unmistakable over 3% idle glow)
 *   - Ultra-dim unselected drum BK1..BK11 on GRID: 24/64 of fm1_led_dim (~37.5% of white 1/5/9/13 dim, 375 Hz steady)
 *   - ALL MED keys: 11/64 (~172 Hz) over 3.2 us floor; ALL HI keys: 26/64 (~41% comfortable) */
void app_tick(void)
{
    static uint8_t acc_rec, acc_pred, acc_pgrn, acc_bmid, acc_kulow, acc_kmed, acc_khi;
    uint8_t msk = 0;
    if (fm1_led_anim_on())
        return;
    acc_rec   += 32u; if (acc_rec   >= 64u) { acc_rec   -= 64u; msk |= 1u; }
    acc_pred  += 32u; if (acc_pred  >= 64u) { acc_pred  -= 64u; msk |= 2u; }
    acc_pgrn  += 32u; if (acc_pgrn  >= 64u) { acc_pgrn  -= 64u; msk |= 4u; }
    acc_bmid  += 26u; if (acc_bmid  >= 64u) { acc_bmid  -= 64u; msk |= 8u; }
    acc_kulow += 24u; if (acc_kulow >= 64u) { acc_kulow -= 64u; msk |= 16u; }
    acc_kmed  += 11u; if (acc_kmed  >= 64u) { acc_kmed  -= 64u; msk |= 32u; }
    acc_khi   += 26u; if (acc_khi   >= 64u) { acc_khi   -= 64u; msk |= 64u; }
    led_sd_mask = msk;
    led_sd_paint(msk);
}
#endif

void app_frame(void)
{
    uint32_t t0, t1, t2;
    scr_clock();
    input();
    usb_news();
    h1_ble_status((uint8_t)plat_ble_state(), (uint8_t)plat_ble_connected(), (int32_t)plat_ble_passkey());
    master_read();
    h1_master((int)((uint32_t)(master_at < 0 ? (int32_t)plat_master() : master_at) * 1000u / 4096u));   /* shown while it turns; the gain is app_render's */
    t0 = plat_ticks24();
    h1_frame(plat_ms());                                    /* (and most of the last frame goes out meanwhile) */
    t1 = plat_ticks24();
    if (!h1_frame_throttled()) {
        send_rest();                                        /* what is left of the last frame */
        palette_sync();
        h1_present_begin();                                 /* this frame, queued: it goes out during the next */
        if (h1_heavy_audio()) send_rest();                  /* heavy audio: atomic back-to-back flush (no 20-row tear) */
        h1_frame_done(plat_ms());                           /* true post-draw+flush timestamp for XIP-quiet breathing gap */
        t2 = plat_ticks24();
        sent.bytes += h1_present_bytes();
        sent.rects += (uint32_t)h1_present_rects();
        pf.frames++;
        hud_frames++;
        hud_draw += US(t1 - t0);
        hud_send += US(t2 - t1);
        hud_bytes += h1_present_bytes();
    } else {
        send_rest();
        t2 = t1;
    }
    if (plat_ms() - hud_ms >= 500u) {
        uint32_t fl = plat_lock(), hb = hud_blocks, ha = hud_au, hm = hud_am, ov = hud_ovr, hw = hud_wait, dms = plat_ms() - hud_ms;
        uint32_t fps, aavg, amax, nf = hud_frames ? hud_frames : 1u, sa[H1_NSTAGE], sm[H1_NSTAGE], k;
        H1Perf hp;
        for (k = 0; k < H1_NSTAGE; k++) { sa[k] = hud_sa[k]; sm[k] = hud_sm[k]; hud_sa[k] = hud_sm[k] = 0; }
        hud_blocks = hud_au = hud_am = hud_wait = 0;
        plat_unlock(fl);
        fps = dms ? (hud_frames * 1000u + dms / 2u) / dms : 0u;
        aavg = hb ? (ha / hb) * 100u / pf_block_us : 0u;
        amax = hm * 100u / pf_block_us;
        for (k = 0; k < H1_NSTAGE; k++) {
            uint32_t a = hb ? US(sa[k] / hb) * 100u / pf_block_us : 0u, m = US(sm[k]) * 100u / pf_block_us;
            hp.st_avg[k] = (uint8_t)(a > 255u ? 255u : a);
            hp.st_max[k] = (uint8_t)(m > 255u ? 255u : m);
        }
        hp.cpu2 = 0;
        hp.stk = 0;
#if TWO_CORES
        hp.cpu2 = plat_cpu2_on() ? 1u : 0u;
        if (hp.cpu2) {
            uint32_t room = plat_cpu2_stack();
            hp.stk = (uint16_t)(room > 65535u ? 65535u : room);
        }
#endif
        hp.fps = (uint8_t)(fps > 255u ? 255u : fps);
        hp.aud_avg = (uint8_t)(aavg > 255u ? 255u : aavg);
        hp.aud_max = (uint8_t)(amax > 255u ? 255u : amax);
        hp.vcap = (uint8_t)eng_vcap();
        hp.draw10 = (uint8_t)(hud_draw / (nf * 100u) > 255u ? 255u : hud_draw / (nf * 100u));
        hp.send10 = (uint8_t)(hud_send / (nf * 100u) > 255u ? 255u : hud_send / (nf * 100u));
        hp.pad = 0;
        hp.ovr = (uint16_t)(ov > 65535u ? 65535u : ov);
        hp.wait_us = (uint16_t)(hb ? (hw / hb > 65535u ? 65535u : hw / hb) : 0u);
        hp.kb = (uint16_t)(hud_bytes / nf / 1024u);
#ifdef FM1B_BUILD
        hp.build = (uint32_t)FM1B_BUILD;
#else
        hp.build = 0;
#endif
        h1_perf_set(&hp);
        hud_frames = hud_draw = hud_send = hud_bytes = 0;
        hud_ms = plat_ms();
    }
    pf.draw += US(t1 - t0);
    pf.send += US(t2 - t1);
    if (US(t1 - t0) > pf.draw_max) pf.draw_max = US(t1 - t0);
    if (US(t2 - t1) > pf.send_max) pf.send_max = US(t2 - t1);
    {                                            /* calibrated button & key LEDs: REC/PLAY -15% & matched, active mode buttons crisp 40% */
        uint32_t btn = h1_button_leds(), play = 1u << B_PLAY, rec_hi = btn & (1u << B_REC);
        int red = h1_play_red();
        uint32_t b_hi = (red ? play : ((btn & play) ? LED_PLAY_GREEN : 0u)) | rec_hi;
        uint32_t b_mid = btn & ~(play | rec_hi);
        uint32_t b_dim = ((1u << NB) - 1u) & ~(btn | (red ? play : 0u));
        uint32_t k_all = h1_key_leds(), k_hi = h1_key_leds_hi(), k_dim = h1_key_leds_mid();
        uint32_t k_ulow = h1_key_leds_ulow() & ~(k_hi | k_all | k_dim);
        int glow = 2;
        b_dim = (b_dim & ~play) | ((b_dim & play) ? LED_PLAY_GREEN : 0u);
#ifdef PLAT_HOST
        plat_lights(b_hi, k_hi, b_dim, k_dim | k_ulow, glow);
        plat_lights_mid(b_mid, k_all & ~k_hi);
#else
        {
            uint32_t all_k = (1u << NKEYS) - 1u;
            uint32_t km = 0u, kh = 0u;
            if (k_hi == all_k) {
                kh = all_k;                          /* ALL HI: 26/64 (~40.6%, comfortable, zero flicker) */
                k_dim |= all_k;
                k_hi = 0u;
            } else if (k_all == all_k) {
                km = all_k & ~k_hi;                  /* ALL MED: 3.2 us floor + 11/64 (~172 Hz); preserve away playhead k_hi */
                k_dim |= km;
                k_all = 0u;
            } else if ((k_all | k_dim | k_hi) == all_k) {
                glow = 1;                            /* ALL LO: hardware 1.6 us pulse even with played notes or away playhead */
            }
            {
                uint32_t fl = plat_lock();
                led_sd_rec   = (uint8_t)(rec_hi != 0u);
                led_sd_pred  = (uint8_t)(red != 0);
                led_sd_pgrn  = (uint8_t)(!red && (btn & play) != 0u);
                led_sd_bmid  = (uint16_t)b_mid;
                led_sd_kulow = k_ulow;
                led_sd_kmed  = km;
                led_sd_khi   = kh;
                plat_lights(b_hi, k_hi, b_dim, k_dim | k_ulow, glow);
                plat_lights_mid(0u, k_all & ~k_hi);
                if (!fm1_led_anim_on())
                    led_sd_paint(led_sd_mask);
                plat_unlock(fl);
            }
        }
#endif
    }
    speak();
    /* the state's save erases flash, which stalls the sound for a moment: only when nothing is sounding. The
     * loop goes into its ring a page a frame, playing or not (ring_step). */
    /* (and not while an echo or a reverb still rings, either: the stall cuts its tail, #58. With no note
     * sounding for half a minute, a tail that never ends does not keep a change from being saved.) */
    h1_song_poll(h1_silent() && !h1_voices_active() && !h1_seq_playing());
    if (!h1_state_dirty() || h1_voices_active() || h1_seq_playing()) {
        dirty_wait = 0;
    } else {
        uint32_t size;
        const void *p = h1_state(&size);
        uint32_t h = state_fnv1a(p, size);
        if (last_saved_ok && h == last_saved_hash) {
            dirty_wait = 0;
            seen_dirty_ok = 0u;
            h1_state_saved();
        } else {
            uint32_t now_ms = plat_ms();
            if (!seen_dirty_ok || h != seen_dirty_hash) {
                seen_dirty_hash = h;
                seen_dirty_ok = 1u;
                if ((uint32_t)(now_ms - last_edit_ms) > 1600u)
                    last_edit_ms = now_ms;
            }
            if (!dirty_wait) {
                dirty_wait = 1;
                dirty_ms = now_ms;
            }
            /* Debounce background OBJ_STATE Flash erase until 5 s of edit/panel quiet (explicit SAVE saves at once;
             * 30 s upper bound guarantees continuous MIDI CCs or endless audio tails still flush cleanly). */
            {
                int quiet_ok = (uint32_t)(now_ms - last_edit_ms) >= APP_AUTOSAVE_QUIET_MS;
                int over_30s = (uint32_t)(now_ms - dirty_ms) > 30000u;
                if (h1_state_asked() || (quiet_ok && (h1_silent() || over_30s)) || (over_30s && h1_silent())) {
                    dirty_wait = 0;
                    seen_dirty_ok = 0u;
                    if (plat_store_save(OBJ_STATE, p, size) == 0) {
                        last_saved_hash = h;
                        last_saved_ok = 1u;
                        h1_state_saved();
                    }
                }
            }
        }
    }
    if (!h1_upresets_dirty() || h1_voices_active() || h1_seq_playing())
        upreset_wait = 0;
    else if (!upreset_wait) {
        upreset_wait = 1;
        upreset_ms = plat_ms();
    }
    if (upreset_wait && (h1_silent() || h1_state_asked() || plat_ms() - upreset_ms > 30000u)) {
        uint32_t size;
        const void *p = h1_upresets(&size);
        uint32_t h = state_fnv1a(p, size);
        upreset_wait = 0;
        if (last_upreset_ok && h == last_upreset_hash) {
            h1_upresets_saved();
        } else if (plat_store_save(OBJ_UPRESET, p, size) == 0) {
            last_upreset_hash = h;
            last_upreset_ok = 1u;
            h1_upresets_saved();
        }
    }
}

void app_input_only(void) { input(); }

int app_sysex(const uint8_t *p, uint32_t n) { (void)p; (void)n; return 0; }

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
    if (ui_seq_active()) page = 100 + (int)ui_seq_mode();    /* the sequencer's pages are pages too: PUMP, TRACKS */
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

#ifdef APP_SYS_TEXT
/* Compact 3x5 uppercase/digit bitmap font for fm1-base system screens (boot/crash/safe/update).
 * Replaces 17.5 KB of BarlowSemiCondensed bitmaps in felucca_font.h (~320 B total in Flash). */
static const uint16_t SYS_G35[36] = {
    0x7B6Fu, 0x2627u, 0x73E7u, 0x73CFu, 0x5BE9u, 0x79CFu, 0x79EFu, 0x7249u, 0x7BEFu, 0x7BCFu, /* 0-9 */
    0x2BEAu, 0x6BE6u, 0x7927u, 0x6B6Eu, 0x79E7u, 0x79E4u, 0x79AFu, 0x5BEAu, 0x7497u, 0x726Cu, /* A-J */
    0x5B6Au, 0x4927u, 0x5FEAu, 0x5FEBu, 0x7B6Fu, 0x6BE4u, 0x7B6Du, 0x6BEAu, 0x79CFu, 0x7492u, /* K-T */
    0x5B6Fu, 0x5B6Au, 0x5BFAu, 0x5AAAu, 0x5AA2u, 0x7247u                                      /* U-Z */
};
static int32_t sys_sc(int face) { return face == SYS_BIG ? 4 : 2; }
static int32_t app_sys_h(int face) { return sys_sc(face) * 6 + 2; }
static int32_t app_sys_w(int face, const char *s)
{
    int32_t n = 0;
    while (s && *s++) n++;
    return n * sys_sc(face) * 4;
}
static void app_sys_text(int32_t x, int32_t y, int face, const char *s, uint16_t c)
{
    int32_t sc = sys_sc(face);
    if (!s) return;
    for (; *s; s++, x += sc * 4) {
        unsigned ch = (unsigned char)*s;
        uint16_t bits = 0;
        if (ch >= 'a' && ch <= 'z') ch -= 32u;
        if (ch >= '0' && ch <= '9') bits = SYS_G35[ch - '0'];
        else if (ch >= 'A' && ch <= 'Z') bits = SYS_G35[10u + (ch - 'A')];
        else if (ch == '.') bits = 0x0002u;
        else if (ch == ':') bits = 0x0402u;
        else if (ch == '-') bits = 0x01C0u;
        else if (ch == '/') bits = 0x1248u;
        if (bits) {
            int r, col;
            for (r = 0; r < 5; r++)
                for (col = 0; col < 3; col++)
                    if (bits & (1u << (14 - (r * 3 + col))))
                        cv_rect(x + col * sc, y + r * sc, sc, sc, c);
        }
    }
}
#endif
