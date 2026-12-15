/* h1 - the panel and the screen around the instruments: what every knob and button does, the
 * home overlays (the name flash, the knob strip, toasts) and the settings pages, which are one
 * layout for every page and every instrument: four columns, one per knob, left to right.
 *
 *   PRESETS    the instrument               ALGORITHM   its algorithm (8 each)
 *   KNOB 1-4   home: the instrument's four live modulations. A page: its four columns.
 *   SELECT     home: tempo (the step cursor while writing steps). A page: the next or previous page.
 *   FX SEL ENV LFO GLO ARP SEQ   open that page; again, or HOME, goes back
 *   GLO held   the metronome: while recording, always, or off
 *              (a hold never does the tap as well: GLO, SEQ, HOME, SAVE, REC and EDIT tap on release)
 *   EDIT       pins the knob strip on the home screen (step record: a rest)
 *   EDIT held  with SELECT or MASTER: the volume of the instrument in hand, beside MASTER alone, which
 *              is everything's. Either one shows as a ring in the middle of the screen, GLOBAL or
 *              INSTRUMENT. After MASTER has been the instrument's, everything's volume stays where it
 *              was until the knob is turned back through it.
 *   SAVE       saves now; held, resets the four knobs of the algorithm in hand; held on, this
 *              instrument (every algorithm's knobs and its pages); held four seconds, every
 *              instrument and the KEYS and GLOBAL pages (the sequencer and what it holds are left
 *              alone)
 *   PLAY REC   the pattern sequencer: ui_pattern.inc
 *   OCT- OCT+  octave; both, back to the middle
 */
#include "internal.h"
#include "seq.h"

/* ---- pages ------------------------------------------------------------------------------ */
static const char *const O_ARPMODE[] = {"OFF", "UP", "DOWN", "UPDN", "RAND", "ORDER", "CHORD"};
static const char *const O_RATE[] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
static const char *const O_SHAPE[] = {"SINE", "TRI", "RAMP", "SQR", "STEP", "DRIFT", "SAW", "EXP"};
static const char *const O_TARGET[] = {"PITCH", "K1", "K2", "K3", "K4", "LEVEL", "PAN"};
static const char *const O_MDEST[] = {"OFF", "K1", "K2", "K3", "K4", "PITCH"};
static const char *const O_LFO_MODE[] = {"FREE", "KEY", "1SHOT"};
static const char *const O_LFO_POL[] = {"BI", "+UNI", "-UNI", "INV"};
static const char *const O_TIME[] = {"1/32", "1/16", "1/8T", "1/8", "3/16", "1/4", "3/8", "1/2"};
static const char *const O_ROOT[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const O_SCALE[] = {"CHROM", "MAJOR", "MINOR", "PENTA", "MPENT", "BLUES", "DORIAN", "WHOLE"};
static const char *const O_ONOFF[] = {"OFF", "ON"};
static const char *const O_QUANT[] = {"FREE", "1/16", "1/8"};
static const char *const O_METER[] = {"4/4", "3/4", "5/4", "6/8", "7/8"};
static const char *const O_CLICK[] = {"REC", "ON", "OFF"};
static const char *const O_HOLD[] = {"OFF", "ON", "ARP"};
static const char *const O_CHAN[] = {"ALL", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};
static const char *const O_BEND[] = {"OFF", "2", "12"};
static const char *const O_ONOFF_R[] = {"ON", "OFF"};
static const char *const O_SCREEN[] = {"AUTO", "FAST", "SAFE"};
static const char *const O_LEDS[] = {"PLAYED", "SEQ", "SCALE", "FULL", "MEDIUM", "LOW", "1-5 MED", "1-5 LOW"};
static const char *const O_MAXVOL[] = {"100%", "90%", "80%", "70%", "60%", "50%", "40%", "30%", "20%"};
static const char *const O_KEYVEL[] = {"127", "112", "96", "80", "64", "48", "32"};

/* in the order of the buttons that open them, reading the panel's two rows left to right */
const PageDef pages[NPAGE] = {
    {"HOME", {{0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}}},
    {"FX", {{"ECHO", PK_PCT, 100, 0, 0, 0}, {"TIME", PK_ENUM, 7, 0, 0, O_TIME},
            {"SPACE", PK_PCT, 100, 0, 0, 0}, {"FILTER", PK_PCT, 100, 0, -50, 0}}},
    {"KEYS", {{"ROOT", PK_ENUM, 11, 0, 0, O_ROOT}, {"SCALE", PK_ENUM, 7, 0, 0, O_SCALE},
              {"GLIDE", PK_PCT, 100, 0, 0, 0}, {"HOLD", PK_ENUM, 2, 0, 0, O_HOLD}}},
    {"ENV", {{"ATTACK", PK_PCT, 100, 0, 0, 0}, {"DECAY", PK_PCT, 100, 0, 0, 0},
             {"SUSTAIN", PK_PCT, 100, 0, 0, 0}, {"RELEASE", PK_PCT, 100, 0, 0, 0}}},
    {"LFO", {{"SHAPE", PK_ENUM, 7, 0, 0, O_SHAPE}, {"RATE", PK_PCT, 100 + LFO_NSYNC, 0, 0, 0},
             {"DEPTH", PK_PCT, 100, 0, 0, 0}, {"TO", PK_ENUM, 6, 0, 0, O_TARGET}}},
    {"GLOBAL", {{"TEMPO", PK_INT, 240, 40, 0, 0}, {"SWING", PK_PCT, 100, 0, 0, 0},
                {"CLICK", PK_ENUM, 2, 0, 0, O_CLICK}, {"QUANT", PK_ENUM, 2, 0, 0, O_QUANT}}},
    {"ARP", {{"MODE", PK_ENUM, 6, 0, 0, O_ARPMODE}, {"RATE", PK_ENUM, 5, 0, 0, O_RATE},
             {"RANGE", PK_INT, 4, 1, 0, 0}, {"GATE", PK_PCT, 100, 5, 0, 0}}},
    /* TRK LEN: active track length; MASTER: pattern master length; METER: bar length; QUANT: live rec snap */
    {"SEQ", {{"TRK LEN", PK_INT, SQ_STEPS, 1, 0, 0}, {"MASTER", PK_INT, SQ_STEPS, 1, 0, 0},
             {"METER", PK_ENUM, 4, 0, 0, O_METER}, {"QUANT", PK_ENUM, 2, 0, 0, O_QUANT}}},
    /* no buttons: SELECT turns on to them from SEQ (0.3.1). Every one is off, or as before, until set. */
    {"MIDI", {{"CHAN", PK_ENUM, 16, 0, 0, O_CHAN}, {"BEND", PK_ENUM, 2, 0, 0, O_BEND},
              {"WHEEL", PK_ENUM, 1, 0, 0, O_ONOFF}, {"PEDAL", PK_ENUM, 1, 0, 0, O_ONOFF}}},
    {"SETUP", {{"ANIM", PK_ENUM, 1, 0, 0, O_ONOFF_R}, {"EGGS", PK_ENUM, 1, 0, 0, O_ONOFF_R},
               {"SCREEN", PK_ENUM, 2, 0, 0, O_SCREEN}, {"LEDS", PK_ENUM, 7, 0, 0, O_LEDS}}},
    /* FOLLOW: grid follows playhead, a cap on the volume, the panel keys' velocity, a transpose */
    {"PREFS", {{"FOLLOW", PK_ENUM, 1, 0, 0, O_ONOFF_R}, {"MAX VOL", PK_ENUM, 8, 0, 0, O_MAXVOL},
               {"KEY VEL", PK_ENUM, 6, 0, 0, O_KEYVEL}, {"TRANSP", PK_INT, 24, 0, -TRANS_MID, 0}}},
};

/* where each page's button sits on the panel: column 0..5, row 0..1 */
static const uint8_t PAGE_AT[PG_BUTTONS][2] = {{0, 1}, {0, 0}, {1, 0}, {2, 0}, {3, 0}, {5, 0}, {2, 1}, {3, 1}};

SMALL const ParamDef *page_param(int pg, int i) { return &pages[pg].p[i]; }

SMALL uint8_t *page_value(int pg, int i)
{
    InstParams *ip = &st.ip[st.inst];
    if (pg == PG_FX)                             /* the pattern has FX of its own */
        return (uint8_t *)&sq_pattern()->fx[i];
    if (pg == PG_SEQ && i == 0) {                /* (read here; set_param sets it through the sequencer) */
        SqInfo q;
        sq_info(&q);
        return (uint8_t *)&sq_pattern()->trk[q.sel].len;
    }
    if (pg == PG_SEQ && i == 1)                  /* (read here; set_param sets it through the sequencer) */
        return (uint8_t *)&sq_pattern()->mlen;
    switch (pg) {
    case PG_ARP: return &ip->arp[i];
    case PG_LFO: return &ip->lfo[i];
    case PG_ENV: return &ip->env[i];
    case PG_KEYS: return &st.keys[i];
    case PG_GLO: return i == 2 ? &st.seq[5] : (i == 3 ? &st.seq[3] : &st.glo[i]);
    case PG_SEQ: return &st.seq[i];
    case PG_MIDI: return &opt[i];
    case PG_SETUP: return &opt[4 + i];
    case PG_PLAY: return &opt[8 + i];
    default: return &KNOBS_NOW(st.inst)[i];
    }
}

static const ParamDef P_MENV[4] = {
    {"ATK", PK_PCT, 100, 0, 0, 0},
    {"DEC", PK_PCT, 100, 0, 0, 0},
    {"DEST", PK_ENUM, 5, 0, 0, O_MDEST},
    {"AMT", PK_PCT, 100, 0, -50, 0},
};
static const ParamDef P_LFO_CFG[4] = {
    {"MODE", PK_ENUM, 2, 0, 0, O_LFO_MODE},
    {"POL", PK_ENUM, 3, 0, 0, O_LFO_POL},
    {"PHASE", PK_INT, 23, 0, 0, 0},
    {"SLEW", PK_PCT, 100, 0, 0, 0},
};
static const uint8_t LFO_SYNC_ORDER[LFO_NSYNC] = {101, 102, 103, 104, 108, 105, 109, 110, 106, 111, 107, 112, 113};
static uint8_t env_sub, lfo_sub, lfo_cfg_pin, urch_fm_page;
static uint8_t bush_edit_tab, bush_edit_dot[4], bush_env_tab, bush_env_dot[2];
static uint8_t bush_lfo_tab, bush_lfo_dot[2], bush_mat_dot, bush_mat_slot, bush_mat_top, bush_fx_tab;
static int set_open;
static f32 set_rx_t = 9.0f;
static uint32_t bush_algo_ms;
static int8_t bush_algo_pend = -1;

static const char *const BUSH_WARP_NAMES[18] = {
    "OFF", "SYNC", "SYNC WIN", "SYNC 1/2", "BEND+", "BEND-", "BEND+/-", "PWM",
    "ASYM+", "ASYM-", "ASYM+/-", "FLIP", "MIRROR", "QUANTIZE", "FM B/A", "FM SUB", "FM NOISE", "AM / RM"
};
static const char *const BUSH_SUB_NAMES[6]   = {"SINE", "TRIANGLE", "SQUARE", "SAW", "RND RECT", "PULSE"};
static const char *const BUSH_SUB_BUS[3]     = {"FILT", "FX", "DRY"};
static const char *const BUSH_NOISE_NAMES[7] = {"WHITE", "PINK", "BROWN", "BLUE", "CRUSH", "RADIO", "SID"};
static const char *const BUSH_FLT_NAMES[14]  = {
    "POLY LP 12", "POLY LP 24", "POLY BP 12", "POLY HP 12",
    "MG LOW 12",  "MG LOW 24",  "MG DIRTY",   "ACID LADDER",
    "NOTCH 12",   "PEAK 12",    "L+H DUAL",   "COMB -/+",
    "FORMANT I",  "FORMANT II"
};
static const char *const BUSH_SYNC_NAMES[19] = {
    "8 BAR", "4 BAR", "2 BAR", "1 BAR", "1/2D", "1/2", "1/4D", "1/4", "1/8D",
    "1/4T",  "1/8",   "1/16D", "1/8T",  "1/16", "1/32D","1/16T","1/32","1/64", "1/64T"
};
static const char *const BUSH_LFO_MODES[3] = {"FREE", "RETRIG", "ENVELOPE"};
static const char *const BUSH_LFO_RAND[3]  = {"OFF", "S&H", "SMOOTH"};
static const char *const BUSH_SRC_NAMES[BM_NSRC] = {
    "-", "LFO 1", "LFO 2", "ENV 1", "ENV 2",
    "CHAOS 1X", "CHAOS 1Y", "CHAOS 2X", "CHAOS 2Y",
    "NOTE", "VEL", "RAND", "MOD WHL"
};
static const char *const BUSH_DST_NAMES[BM_NDST] = {
    "-", "A POS", "A WARP", "A LEVEL", "A PITCH", "A PAN",
    "B POS", "B WARP", "B LEVEL", "B PITCH", "B PAN",
    "SUB LVL", "NOISE", "CUTOFF", "RES", "DRIVE", "FLT MIX",
    "LFO1 RT", "LFO2 RT"
};

/* ---- state ------------------------------------------------------------------------------ */
static int page = PG_HOME;
static uint32_t now, last_ms, frame_n;
static f32 tsec;
static Vis vis;
static f32 vk[4], vkv[4];
static uint32_t vrng = 0x9E3779B9u;

static f32 name_t = 0.0f;                        /* seconds since the instrument came up */
static f32 page_t = 9.0f;                        /* seconds since the page opened */
static f32 knob_touch[4] = {9.0f, 9.0f, 9.0f, 9.0f};
static int hud_active_k = -1;                     /* last turned K1-K4 for auto-HUD highlight */
static int active_col = 0;
static f32 col_v[4], col_vv[4];                  /* the gauges, eased */
static char toast_s[32];
static f32 toast_t = 9.0f;
static f32 vol_t = 9.0f;                         /* seconds since MASTER last moved */
static int vol_seen = -1;
/* MASTER is a knob with end stops: it says where it stands and nothing else. Turned with EDIT held it
 * sets the volume of the instrument in hand, and then it no longer stands where the volume of
 * everything was left. So that volume is held (0..1000 here, -1 while it follows the knob) until the
 * knob, turned without EDIT, comes back through it and picks it up again. */
static int glob_held = -1;
static int master_raw = -1;                      /* the knob at the last reading */
static int edit_at = -1;                         /* the knob when EDIT went down: everything stays there while EDIT is
                                                  * held, so a turn too small to count yet does not move it (#38) */
/* The volume ring: MASTER's (GLOBAL) or that of the instrument in hand (INSTRUMENT), whichever moved last. */
enum { RING_GLOBAL = 1, RING_INST };
static int ring_kind;
static f32 ring_t = 9.0f, ring_x, ring_v;        /* seconds since it was last touched, and where it shows */
static f32 ring_up = 9.0f;                       /* seconds since it came up */
#define RING_STAYS 0.9f                          /* seconds it stays after the last touch, then 0.4 s to go */
static int toast_pips = -1;

static SeqInfo seq;                              /* the sequencer, as of this frame */
static uint32_t enc_ms[H1_NENC];
static uint8_t key_note[H1_NKEYS];
static uint8_t key_down[H1_NKEYS];
static uint32_t btn_held;
static uint32_t btn_ms[H1_NBTN];
static uint8_t btn_fired[H1_NBTN];

static uint16_t pal[256];
static uint8_t pal_key[5];
static uint32_t prev_w[FB_W * FB_H / 4] H1_POOL;   /* what the panel shows now; words, as the framebuffer is */
#define prev_fb ((uint8_t *)prev_w)
static int force_full = 1;
#define RQ_MAX 512
static uint8_t rq[RQ_MAX][4];                    /* what is queued for the panel: x, y, w, h (h1_present_begin) */
static int rq_n, rq_i;
static uint32_t rq_bytes;
static int dirty, save_asked;                    /* save_asked: SAVE pressed, saved even while a tail rings */
static uint32_t dirty_ms;

SMALL int ui_page(void) { return page; }

static SMALL void mark_dirty(void)
{
    dirty = 1;
    dirty_ms = now;
}

/* ---- little text helpers ---------------------------------------------------------------- */
static SMALL char *put_s(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}
static SMALL char *put_i(char *d, int v)
{
    char b[8];
    int n = 0;
    if (v < 0) {
        *d++ = '-';
        v = -v;
    }
    do {
        b[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && n < 7);
    while (n)
        *d++ = b[--n];
    *d = 0;
    return d;
}

static SMALL void toast(const char *a, int num, int has_num, const char *b, int pips)
{
    char *d = toast_s;
    if (a) d = put_s(d, a);
    if (has_num) d = put_i(d, num);
    if (b) put_s(d, b);
    toast_t = 0.0f;
    toast_pips = pips;
}

/* text no wider than max_w, no taller than size */
static SMALL void fit_text(f32 cx, f32 y, const char *s, f32 size, f32 max_w, f32 a)
{
    f32 w = g_text_w(s, size);
    if (w > max_w) {
        f32 ns = size * max_w / w;
        y += (size - ns) * 0.5f;
        g_text(cx, y, s, ns, maxf(0.95f, ns * 0.125f), a, 1);
        return;
    }
    g_text(cx - w * 0.5f, y, s, size, maxf(0.95f, size * 0.125f), a, 0);
}

static SMALL void fmt_time_ms(char *out, f32 sec)
{
    int tms;
    if (sec <= 0.0f) {
        put_s(out, "0MS");
        return;
    }
    tms = (int)(sec * 10000.0f + 0.5f);
    if (tms < 30 && (tms % 10) != 0) {
        char *d = put_i(out, tms / 10);
        *d++ = '.';
        d = put_i(d, tms % 10);
        put_s(d, "MS");
        return;
    }
    if (sec < 0.995f) {
        put_s(put_i(out, (tms + 5) / 10), "MS");
        return;
    }
    {
        int tenths = (int)(sec * 10.0f + 0.5f);
        char *d = put_i(out, tenths / 10);
        *d++ = '.';
        d = put_i(d, tenths % 10);
        put_s(d, "S");
    }
}

static SMALL f32 env_time_sec(int menv, int i, int v)
{
    if (i == 0)
        return v <= 0 ? 0.0f : (menv ? 0.001f : 0.002f) * exp2fx((f32)v * 0.110f);
    if (i == 1)
        return 0.004f * exp2fx((f32)v * 0.103f);
    return 0.0025f * exp2fx((f32)v * 0.109f);
}

static APART void value_text_of(int pg, int i, int val, char *out)
{
    const ParamDef *p = page_param(pg, i);
    int v = val;
    if (pg == PG_ENV) {
        if (i == 2)
            put_s(put_i(out, v), "%");
        else
            fmt_time_ms(out, env_time_sec(0, i, v));
        return;
    }
    if (pg == PG_LFO && i == 1 && v > 100) {
        static const char *const SYNC[LFO_NSYNC] = {
            "4 BAR", "2 BAR", "1 BAR", "1/2", "1/4", "1/8", "1/16",
            "1/4D", "1/4T", "1/8D", "1/8T", "1/16T", "1/32"
        };
        put_s(out, SYNC[imin(v, 100 + LFO_NSYNC) - 101]);
        return;
    }
    if (p->kind == PK_ENUM) {
        if (pg == PG_LFO && i == 3 && v >= 1 && v <= 4)
            put_s(out, insts[st.inst]->knob[v - 1]);
        else
            put_s(out, p->opts[v <= p->max ? v : 0]);
    } else {
        int shown = v + p->show_off;
        char *d = out;
        if (p->show_off < 0 && shown > 0)
            *d++ = '+';
        put_i(d, shown);
    }
}

/* the pattern sequencer's panel (ui_pattern.inc, further down) */
static int mix_open;
static uint32_t seq_tap_ms;
static int mix_key(int key, int down);
static int mix_button(int btn, int down);
static int pat_key(int key, int down);
static int pat_button(int btn, int down);
static int mix_encoder(int enc, int d);
static int pat_encoder(int enc, int d);
static int pat_control(int enc, int *v, int *a, int *b, const char **nm, char *d, const char **tx);
static int pat_control_set(int enc, int v);
static void pt_do_undo(int redo);
static void fx_let_go(void);
static int pat_midi_cc(int i, int v);
static int boot_key(int key, int down);
static int boot_button(int btn, int down);
static int boot_encoder(int enc, int d);
static int set_button(int btn, int down);
static int set_encoder(int enc, int d);
static void (*usb_fn)(int on);
static int usb_host;
static uint8_t midi_sub, play_sub;
static void pat_exit_notes(void);
static void pat_mark_held_page(int pg);
static void pat_cancel_erase(void);
static uint16_t pfx_ui_mask;
static int fx_punch_key(int key, int down);
static uint32_t btn_held;

/* ---- input ------------------------------------------------------------------------------ */
static SMALL int accel(int enc, int d)
{
    uint32_t gap = now - enc_ms[enc];
    int m = 1, ad = d < 0 ? -d : d;
    /* a slow click is one unit, for fine work; a spin covers the whole range in about a turn */
    if (gap < 22u) m = 6;
    else if (ad >= 3 || gap < 45u) m = 4;
    else if (ad == 2 || gap < 90u) m = 2;
    enc_ms[enc] = now;
    return d * m;
}

static APART void set_instrument(int i)
{
    st.inst = (uint8_t)i;
    eng_post(EV_INST, i);
    name_t = 0.0f;
    page = PG_HOME;
    vis.fresh = 1;
    vis.enter = 0.0f;
    vis.algo = vis.algo_prev = st.ip[i].algo;
    vis.algo_t = 1.0f;
    env_sub = 0;
    lfo_sub = 0;
    lfo_cfg_pin = 0;
    urch_fm_page = 0;
    bush_edit_tab = 0;
    bush_algo_pend = -1;
    midi_sub = 0;
    play_sub = 0;
    toast_t = 9.0f;
    if (ring_kind == RING_INST)
        ring_t = 9.0f;                           /* (that was the last instrument's volume: the name first) */
    mark_dirty();
}

static APART void open_page(int pg)
{
    int i;
    seq_tap_ms = 0;
    if (page == pg)
        pg = PG_HOME;
    if (pg != PG_HOME)
        pat_exit_notes();
    pat_mark_held_page(pg);
    page = pg;
    page_t = 0.0f;
    env_sub = 0;
    lfo_sub = 0;
    lfo_cfg_pin = 0;
    urch_fm_page = 0;
    if (pg != PG_HOME)
        bush_edit_tab = 0;
    midi_sub = 0;
    play_sub = 0;
    if (pg != PG_HOME)
        for (i = 0; i < 4; i++) {
            const ParamDef *p = page_param(pg, i);
            col_v[i] = p->max > p->min ? (f32)(*page_value(pg, i) - p->min) / (f32)(p->max - p->min) : 0.0f;
            col_vv[i] = 0.0f;
        }
}

/* the white keys, left to right */
static const uint8_t WHITE_KEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};

static void pt_entry(int key, int note);      /* (ui_pattern.inc) */

static SMALL int key_note_of(int key)          /* the note a key plays now */
{
    return iclamp(scale_snap(53 + key + 12 * st.octave) + opt[OPT_TRANS] - TRANS_MID, 0, 127);
}

static SMALL void ui_key(int key, int down)
{
    if (key < 0 || key >= H1_NKEYS)
        return;
    if (boot_key(key, down))
        return;
    if (!key_down[key] && (fx_punch_key(key, down) || mix_key(key, down) || pat_key(key, down)))
        return;
    if (down) {
        int note = key_note_of(key);
        if (key_down[key])
            return;
        key_down[key] = 1;
        key_note[key] = (uint8_t)note;
        eng_post_note(1, note, KEYVEL[opt[OPT_KEYVEL]], 0);   /* (PLAY's KEY VEL: 127 unless set) */
        pt_entry(key, note);
    } else if (key_down[key]) {
        key_down[key] = 0;
        eng_post_note(0, key_note[key], 0, 0);
    }
}
SMALL void h1_key(int key, int down)
{
    sq_panel_sync();                             /* (the panel first shows the track in hand) */
    ui_key(key, down);
}

static uint32_t midi_clk_last_t24;
static int midi_clk_have_t24;

SMALL void h1_midi_clock(uint8_t status, uint32_t t24)
{
    uint16_t dt_q = 0;
    if (status == 0xF8u) {
        if (midi_clk_have_t24 && t24 != 0u) {
            uint32_t diff = (t24 - midi_clk_last_t24) & 0xFFFFFFu;
            uint32_t q = diff >> 5;
            dt_q = (uint16_t)(q > 65535u ? 65535u : q);
        }
        midi_clk_last_t24 = t24;
        midi_clk_have_t24 = (t24 != 0u);
    } else if (status == 0xFAu || status == 0xFBu || status == 0xFCu) {
        midi_clk_have_t24 = 0;
    } else {
        return;
    }
    eng_post_midi_clk(status, dt_q);
}

static SMALL void ui_midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t type = status & 0xF0u;
    int ch = (int)(status & 15u);
    int trk = 15;                                            /* 15 = active track (sq_sel) */
    if (status >= 0xF8u) {
        h1_midi_clock(status, 0u);
        return;
    }
    set_rx_t = 0.0f;
    if (opt[OPT_MIDI_MODE]) {
        /* MULTI mode: Ch 1..sq_tracks_active() -> Tracks 0..N-1; AUTO_CH -> active track (15) */
        if (opt[OPT_AUTO_CH] && ch == (int)opt[OPT_AUTO_CH] - 1)
            trk = 15;
        else if (ch < sq_tracks_active())
            trk = ch;
        else
            return;
    } else if (opt[OPT_CHAN] && type >= 0x80u && type < 0xF0u && ch != opt[OPT_CHAN] - 1) {
        return;                                              /* LEGACY CHAN: one channel only */
    }
    if (type == 0xE0u) {                                     /* pitch bend, by BEND's range */
        if (opt[OPT_BEND])
            eng_bend = (f32)((int)((d2 & 127u) << 7 | (d1 & 127u)) - 8192) * (opt[OPT_BEND] == 1 ? 2.0f : 12.0f) * (1.0f / 8192.0f);
        return;
    }
    if (type == 0xD0u) {                                     /* channel aftertouch */
        eng_post_midi_at(d1 & 127, trk);
        return;
    }
    if (type == 0xC0u) {                                     /* program change: 0..15 -> instrument */
        eng_post_midi_pc(d1 & 127, 1, trk);
        return;
    }
    if (type == 0xB0u && d1 == 1) {                          /* the mod wheel */
        if (opt[OPT_WHEEL])
            eng_wheel = (f32)(d2 & 127u) * (1.0f / 127.0f);
        return;
    }
    if (type == 0xB0u && d1 == 64) {                         /* the sustain pedal */
        if (opt[OPT_PEDAL])
            eng_post(EV_SUSTAIN, (d2 >= 64u) | 2);
        return;
    }
    if (type == 0x90u && d2) {
        eng_post_note_ch(1, d1 & 127, d2 & 127, 1, trk);     /* with its velocity & track */
        if (trk == 15 || trk == sq_sel())
            pt_entry(-1, d1 & 127);
    } else if (type == 0x80u || type == 0x90u) {
        eng_post_note_ch(0, d1 & 127, 0, 1, trk);
    } else if (type == 0xB0u && (d1 == 120 || d1 == 123)) {
        eng_post(EV_PANIC, 1);                               /* (1: it came in over MIDI, and is not sent back) */
    } else if (type == 0xB0u && d1 >= 20 && d1 <= 23) {      /* CC 20-23: K1-K4 */
        if (trk < SQ_TRACKS && trk != sq_sel()) {
            eng_post_midi_cc(d1, d2 & 127, trk);
        } else {
            int ki = d1 - 20, kv = ((d2 & 127) * 100 + 63) / 127;
            if (!pat_midi_cc(ki, kv)) {
                int j;
                KNOBS_NOW(st.inst)[ki] = (uint8_t)kv;
                if (st.inst == 15) {
                    BushPatch *bp = bush_patch();
                    if (ki == 0) bp->osc[0].pos = (uint8_t)kv;
                    else if (ki == 1) bp->osc[0].warp_amt = (uint8_t)kv;
                    else if (ki == 2) bp->flt_cut = (uint8_t)kv;
                    else if (ki == 3) bp->sub_lvl = (uint8_t)kv;
                }
                hud_active_k = ki;
                for (j = 0; j < 4; j++)
                    knob_touch[j] = 0.0f;
                mark_dirty();
            }
        }
    } else if (type == 0xB0u) {
        /* Extended studio CCs: 16-19 macros, 7/10/14/15/71/74/91/94 */
        if ((d1 >= 16 && d1 <= 19) || d1 == 7 || d1 == 10 || d1 == 14 || d1 == 15 ||
            d1 == 71 || d1 == 74 || d1 == 91 || d1 == 94)
            eng_post_midi_cc(d1, d2 & 127, trk);
    }
}
SMALL void h1_midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    sq_panel_sync();                             /* (the panel first shows the track in hand) */
    ui_midi(status, d1, d2);
}

static SMALL f32 ring_value(int kind)
{
    int g = glob_held >= 0 ? glob_held : vol_seen;
    return kind == RING_INST ? (f32)INST_VOL(st.inst) * 0.01f : (f32)(g < 0 ? 0 : g) * 0.001f;
}

static SMALL void ring_show(int kind)
{
    if (kind != ring_kind || ring_t >= RING_STAYS + 0.4f) {   /* coming up, or the other volume: at its value, not swept there */
        if (ring_t >= RING_STAYS + 0.4f)
            ring_up = 0.0f;
        ring_x = ring_value(kind);
        ring_v = 0.0f;
    }
    ring_kind = kind;
    ring_t = 0.0f;
    name_t = maxf(name_t, 1.05f);                /* (the instrument's name, if it is still up, makes way) */
}

SMALL int h1_volume_ring(void) { return ring_t < RING_STAYS + 0.4f ? ring_kind : 0; }

static void set_inst_vol(int v);

SMALL int h1_global_volume(void)
{
    int g = glob_held, e = edit_at;
    if (g < 0 && e >= 0 && (btn_held & (1u << H1_BTN_EDIT)))
        g = e;
    return g;
}

/* MASTER, as the port reads it. The knob is an analog reading and never quite still: the ring comes up
 * for a real move (over 1.2 % of the travel) and then follows the small ones for a moment after.
 * With EDIT held a real move is the instrument's volume: the knob's travel, less a little at each end
 * so that both ends are reached, is its 0 to 100. */
SMALL void h1_master(int level)
{
    int d, was = master_raw, from;
    level = iclamp(level, 0, 1000);
    master_raw = level;
    if (vol_seen < 0) {                          /* the first reading: where it stands, nothing to show */
        vol_seen = level;
        return;
    }
    d = level > vol_seen ? level - vol_seen : vol_seen - level;
    if (d < (vol_t < 1.2f ? 3 : 12))
        return;
    from = vol_seen;
    vol_seen = level;
    vol_t = 0.0f;
    if ((btn_held & (1u << H1_BTN_EDIT)) && !mix_open) {
        if (d < 24)
            return;                               /* ignore analog pot jitter during a quick EDIT tap */
        if (glob_held < 0)
            glob_held = edit_at >= 0 ? edit_at : was;   /* everything stays as loud as it was when EDIT went down */
        btn_fired[H1_BTN_EDIT] = 2;
        set_inst_vol(((level - 15) * 100 + 485) / 970);
        return;
    }
    if (glob_held >= 0) {
        int near = level > glob_held ? level - glob_held : glob_held - level;
        if (near <= 12 || (from <= glob_held && level >= glob_held) || (from >= glob_held && level <= glob_held)) {
            glob_held = -1;
            edit_at = -1;                      /* the knob has come back through it: it follows again */
        }
    }
    ring_show(RING_GLOBAL);
}

/* the volume of the instrument in hand: saved with it, and back at full when the instrument is reset */
static SMALL void set_inst_vol(int v)
{
    v = iclamp(v, 0, 100);
    if (v != INST_VOL(st.inst)) {
        st.ip[st.inst].mix[IP_CUT] = (uint8_t)(100 - v);
        mark_dirty();
    }
    ring_show(RING_INST);
}

static APART void octave(int d)
{
    if (d == 0) st.octave = 0;
    else st.octave = (int8_t)iclamp(st.octave + d, -2, 2);
    toast("OCT ", st.octave, 1, 0, -1);
    if (st.octave > 0) {
        toast_s[4] = '+';
        put_i(toast_s + 5, st.octave);
    }
    mark_dirty();
}

/* LFO RATE: the divisions above 100 step in musical order, and a fast turn of free rates stops at 100 */
static SMALL int lfo_rate_step(int v, int step, int d)
{
    int idx;
    if (v <= 100) {
        if (v == 100 && d > 0)
            return 1;
        return d > 0 ? imin(step, 100 - v) : imax(step, -v);
    }
    for (idx = 0; idx < LFO_NSYNC; idx++)
        if (LFO_SYNC_ORDER[idx] == v)
            break;
    if (idx >= LFO_NSYNC)
        return d > 0 ? 0 : 100 - v;
    if (idx == 0 && d < 0)
        return 100 - v;
    {
        int ni = iclamp(idx + (d > 0 ? 1 : -1), 0, LFO_NSYNC - 1);
        return (int)LFO_SYNC_ORDER[ni] - v;
    }
}

static void set_tempo(int bpm);
static void rsquare(f32 x, f32 y, f32 sz, f32 a);
static SMALL void set_algo(int a);
#include "ui_pattern.inc"
#include "ui_welcome.inc"

static const char *const O_MMODE[] = {"LEG", "MULTI"};
static const char *const O_MCLK[] = {"INT", "EXT", "INT+T", "EXT+T"};
static const char *const O_MMAP[] = {"CHROM", "GM"};
static const char *const O_MACRO[] = {"OFF", "MIX", "K1-4"};
static const char *const O_LAYOUT[] = {"8T/12", "6T/16"};
static const char *const O_DASH[] = {"---"};

static const ParamDef P_MIDI2[4] = {
    {"MODE", PK_ENUM, 1, 0, 0, O_MMODE},
    {"AUTO", PK_INT, 16, 0, 0, 0},
    {"CLK", PK_ENUM, 3, 0, 0, O_MCLK},
    {"MAP", PK_ENUM, 1, 0, 0, O_MMAP},
};
static const ParamDef P_PREFS2[4] = {
    {"TRK/V", PK_ENUM, 1, 0, 0, O_LAYOUT},
    {"CC16", PK_ENUM, 2, 0, 0, O_MACRO},
    {"---", PK_ENUM, 0, 0, 0, O_DASH},
    {"---", PK_ENUM, 0, 0, 0, O_DASH},
};

#include "ui_settings.inc"

static SMALL int ui_lfo_cfg_active(void)
{
    return page == PG_LFO && !pt_held && !mix_open &&
           (lfo_cfg_pin || ((btn_held & (1u << H1_BTN_EDIT)) != 0 && (now - btn_ms[H1_BTN_EDIT] >= 220u)));
}
static SMALL int ui_midi2_active(void)
{
    return page == PG_MIDI && !pt_held && !mix_open && (midi_sub || ((btn_held & (1u << H1_BTN_EDIT)) != 0 && (now - btn_ms[H1_BTN_EDIT] >= 220u)));
}
static SMALL int ui_prefs2_active(void)
{
    return page == PG_PLAY && !pt_held && !mix_open && (play_sub || ((btn_held & (1u << H1_BTN_EDIT)) != 0 && (now - btn_ms[H1_BTN_EDIT] >= 220u)));
}
static SMALL int ui_shift_sub_active(void)
{
    return ui_lfo_cfg_active() || ui_midi2_active() || ui_prefs2_active();
}

static SMALL const ParamDef *ui_param_cur(int pg, int i)
{
    if (pg == PG_LFO && ui_lfo_cfg_active())
        return &P_LFO_CFG[i];
    if (pg == PG_MIDI && ui_midi2_active())
        return &P_MIDI2[i];
    if (pg == PG_PLAY && ui_prefs2_active())
        return &P_PREFS2[i];
    if (pg == PG_ENV && env_sub && !pt_held)
        return &P_MENV[i];
    return page_param(pg, i);
}

static SMALL int ui_val_get(int pg, int i)
{
    if (pg == PG_LFO && ui_lfo_cfg_active()) {
        uint8_t c0 = st.lfo_cfg[st.inst][lfo_sub * 2], c1 = st.lfo_cfg[st.inst][lfo_sub * 2 + 1];
        if (i == 0) return lfo_cfg_mode(c0);
        if (i == 1) return lfo_cfg_pol(c0);
        if (i == 2) return lfo_cfg_phase(c0, c1);
        return lfo_cfg_slew(c1);
    }
    if (pg == PG_MIDI && ui_midi2_active())
        return opt[OPT_MIDI_MODE + i];
    if (pg == PG_PLAY && ui_prefs2_active())
        return i == 0 ? opt[OPT_LAYOUT] : (i == 1 ? opt[OPT_MACRO] : 0);
    if (pg == PG_LFO && lfo_sub && !pt_held)
        return st.lfo2[st.inst][i];
    if (pg == PG_ENV && env_sub && !pt_held)
        return st.env_mod[st.inst][i];
    return *page_value(pg, i);
}

static SMALL const char *ui_page_title(int pg)
{
    if (pg == PG_ENV)
        return (env_sub && !pt_held) ? "M ENV" : "ENV";
    if (pg == PG_LFO) {
        if (ui_lfo_cfg_active())
            return lfo_sub ? "L2 CFG" : "L1 CFG";
        return (lfo_sub && !pt_held) ? "LFO 2" : "LFO 1";
    }
    if (pg == PG_MIDI && ui_midi2_active())
        return "MIDI 2";
    if (pg == PG_PLAY && ui_prefs2_active())
        return "PREFS 2";
    return pages[pg].title;
}

static SMALL void ui_val_text(int pg, int i, int v, char *out)
{
    if (pg == PG_LFO && ui_lfo_cfg_active()) {
        if (i == 2)
            put_i(out, v * 15);
        else if (P_LFO_CFG[i].kind == PK_ENUM)
            put_s(out, P_LFO_CFG[i].opts[v <= P_LFO_CFG[i].max ? v : 0]);
        else
            put_i(out, v);
        return;
    }
    if (pg == PG_MIDI && ui_midi2_active()) {
        if (i == 1) {
            if (!v) put_s(out, "OFF");
            else put_i(out, v);
        } else {
            put_s(out, P_MIDI2[i].opts[v <= P_MIDI2[i].max ? v : 0]);
        }
        return;
    }
    if (pg == PG_PLAY && ui_prefs2_active()) {
        put_s(out, P_PREFS2[i].opts[v <= P_PREFS2[i].max ? v : 0]);
        return;
    }
    if (pg == PG_ENV && env_sub && !pt_held) {
        if (i < 2)
            fmt_time_ms(out, env_time_sec(1, i, v));
        else if (i == 2) {
            if (v >= 1 && v <= 4)
                put_s(out, insts[st.inst]->knob[v - 1]);
            else
                put_s(out, O_MDEST[v <= 5 ? v : 0]);
        } else {
            int pct = (v - 50) * 2;
            char *d = out;
            if (pct > 0) *d++ = '+';
            put_s(put_i(d, pct), "%");
        }
        return;
    }
    value_text_of(pg, i, v, out);
}

static SMALL f32 ui_col_frac(int pg, int i, int v)
{
    const ParamDef *p = ui_param_cur(pg, i);
    if (pg == PG_LFO && !ui_lfo_cfg_active() && i == 1 && v > 100) {
        int idx;
        for (idx = 0; idx < LFO_NSYNC; idx++)
            if (LFO_SYNC_ORDER[idx] == v)
                return (f32)(101 + idx) / (f32)(100 + LFO_NSYNC);
    }
    return p->max > p->min ? (f32)(v - p->min) / (f32)(p->max - p->min) : 0.0f;
}

static SMALL void sync_col_springs(int pg)
{
    int i;
    for (i = 0; i < 4; i++) {
        col_v[i] = ui_col_frac(pg, i, ui_val_get(pg, i));
        col_vv[i] = 0.0f;
    }
}

/* ---- FX held and a knob turned: the FX moved for as long as FX is held ------------------------ */
static struct { uint8_t on, was; } fx_held[4];
static int fx_pat = -1;

static SMALL int fx_turn(int enc, int d)
{
    int i = enc - H1_ENC_K1, v;
    const ParamDef *p;
    uint8_t *q, mask = 0;
    char t[24], val[12];
    if (i < 0 || !(btn_held >> H1_BTN_FX & 1u) || pt_held || mix_open)
        return 0;
    sq_info(&sqi);
    p = page_param(PG_FX, i);
    q = page_value(PG_FX, i);
    if (!fx_held[i].on || fx_pat != sqi.pat) {
        fx_pat = sqi.pat;
        fx_held[i].on = 1;
        fx_held[i].was = *q;
    }
    v = iclamp((int)*q + (p->kind == PK_ENUM ? d : accel(enc, d)), p->min, p->max);
    *q = (uint8_t)v;
    for (int j = 0; j < 4; j++)
        if (fx_held[j].on)
            mask |= (uint8_t)(1u << j);
    sq_fx_hold_mask(mask);
    btn_fired[H1_BTN_FX] = 1;                    /* (it was held for this: letting go opens no page) */
    value_text_of(PG_FX, i, v, val);
    put_s(put_s(put_s(t, p->name), " "), val);
    toast(t, 0, 0, 0, -1);
    return 1;
}

static SMALL void fx_let_go(void)                      /* back as it was, if still on the same pattern */
{
    int i;
    sq_info(&sqi);
    for (i = 0; i < 4; i++)
        if (fx_held[i].on) {
            if (fx_pat == sqi.pat)
                *page_value(PG_FX, i) = fx_held[i].was;
            fx_held[i].on = 0;
        }
    fx_pat = -1;
    sq_fx_hold_mask(0);
    if (pfx_ui_mask) {
        pfx_ui_mask = 0;
        fx_punch_set(0);
    }
}

static SMALL int fx_punch_key(int key, int down)
{
    int w;
    if (mix_open)
        return 0;
    for (w = 0; w < 16 && WHITE_KEY[w] != key; w++)
        ;
    if (w >= 16)
        return (btn_held >> H1_BTN_FX & 1u) ? 1 : 0;
    if (!down) {
        if (!(pfx_ui_mask >> w & 1u))
            return 0;
        pfx_ui_mask &= (uint16_t)~(1u << w);
        fx_punch_set(pfx_ui_mask);
        if (pfx_ui_mask) {
            int j;
            char t[24];
            for (j = 15; j >= 0; j--)
                if (pfx_ui_mask >> j & 1u) {
                    put_s(put_s(t, "FX: "), fx_punch_name(j));
                    toast(t, 0, 0, 0, -1);
                    break;
                }
        }
        return 1;
    }
    if (!(btn_held >> H1_BTN_FX & 1u))
        return 0;
    btn_fired[H1_BTN_FX] = 1;                    /* punch-in used: releasing FX won't open PG_FX */
    pfx_ui_mask |= (uint16_t)(1u << w);
    fx_punch_set(pfx_ui_mask);
    {
        char t[24];
        put_s(put_s(t, "FX: "), fx_punch_name(w));
        toast(t, 0, 0, 0, -1);
    }
    return 1;
}

static SMALL void arm_drum_clear(void)          /* drum keys held as EDIT goes down */
{
    int k;
    pt_wipe = 0;
    sq_info(&sqi);
    if (mix_open || !sq_is_drum(sqi.sel) || pt_held || sqi.live || pt_mode != PM_PLAY)
        return;
    for (k = 0; k < H1_NKEYS; k++)
        if (key_down[k])
            pt_wipe |= (uint16_t)(1u << (key_note[k] % SQ_DRUMS));
}

static SMALL void ui_button(int btn, int down)
{
    if (btn < 0 || btn >= H1_NBTN)
        return;
    if (boot_button(btn, down) || set_button(btn, down))
        return;
    if (down && btn == H1_BTN_EDIT)
        edit_at = master_raw;
    if (down && btn != H1_BTN_SEQ)
        seq_tap_ms = 0;
    if (down && (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && (btn_held & (1u << H1_BTN_EDIT))) {
        btn_held |= 1u << btn;
        btn_ms[btn] = now;
        btn_fired[btn] = 3;
        btn_fired[H1_BTN_EDIT] = 2;              /* swallow EDIT release so it never advances FM 1/2/MIX */
        pat_cancel_erase();
        pt_do_undo(btn == H1_BTN_OCTUP);
        return;
    }
    if (down && btn == H1_BTN_OCTDN && (btn_held & (1u << H1_BTN_SEQ))) {
        btn_held |= 1u << btn;
        btn_ms[btn] = now;
        btn_fired[btn] = 3;
        btn_fired[H1_BTN_SEQ] = 3;
        seq_tap_ms = 0;
        pat_cancel_erase();
        sq_post(SQ_CLEAR, SQC_TRACK, 0, 0);
        toast("CLR EDIT+OCT- UNDO", 0, 0, 0, -1);
        return;
    }
    if (btn == H1_BTN_EDIT) {
        if (down)
            arm_drum_clear();
        else if (pt_wipe && !btn_fired[btn]) {
            int d, k, still = 0;
            for (k = 0; k < H1_NKEYS; k++)
                if (key_down[k])
                    still |= 1 << (key_note[k] % SQ_DRUMS);
            pt_wipe &= (uint16_t)still;
            if (pt_wipe) {
                for (d = 0; d < SQ_DRUMS; d++)
                    if (pt_wipe >> d & 1u)
                        sq_post(SQ_CLEAR_NOTE, d, 0, 0);
                pt_wipe = 0;
                btn_held &= ~(1u << btn);
                toast("DRUM CLEARED", 0, 0, 0, -1);
                return;
            }
        }
    }
    if (mix_button(btn, down) || pat_button(btn, down))
        return;
    if (!down) {
        btn_held &= ~(1u << btn);
        if (btn == H1_BTN_FX) {
            fx_let_go();
            if (!btn_fired[btn]) {
                if (st.inst == 15 && !pt_held && !mix_open) {
                    bush_edit_tab = 0;
                    if (page != PG_FX) {
                        open_page(PG_FX);
                        bush_fx_tab = 0;
                    } else if (bush_fx_tab == 0) {
                        bush_fx_tab = 1;
                    } else {
                        open_page(PG_FX);        /* toggles back to PG_HOME */
                    }
                } else {
                    open_page(PG_FX);
                }
            }
        }
        /* a button with a hold does its tap on the way up, and only if the hold never fired */
        if (btn_fired[btn])
            return;
        if (btn == H1_BTN_ENV && st.inst == 15 && !pt_held && !mix_open && !(btn_held & (1u << H1_BTN_EDIT))) {
            /* V2.19 short-release section advance on BUSH ENV: [ENV 1] -> [ENV 2] -> [MATRIX] -> HOME */
            bush_edit_tab = 0;
            if (page != PG_ENV) {
                open_page(PG_ENV);
                bush_env_tab = 0;
            } else if (bush_env_tab < 2) {
                bush_env_tab++;
            } else {
                open_page(PG_ENV);
            }
            return;
        }
        if (btn == H1_BTN_LFO && st.inst == 15 && !pt_held && !mix_open && !(btn_held & (1u << H1_BTN_EDIT))) {
            /* V2.19 short-release section advance on BUSH LFO: [LFO 1] -> [LFO 2] -> [CHAOS] -> [MATRIX] -> HOME */
            bush_edit_tab = 0;
            if (page != PG_LFO) {
                open_page(PG_LFO);
                bush_lfo_tab = 0;
            } else if (bush_lfo_tab < 3) {
                bush_lfo_tab++;
            } else {
                open_page(PG_LFO);
            }
            return;
        }
        if (btn == H1_BTN_GLO) {
            if (page == PG_GLO) {
                page = PG_HOME;
                mix_tab = 0;
                mix_enter(2, 1);                  /* 2nd GLO tap enters Master Mixer (multi-click cycle!) */
            } else {
                open_page(PG_GLO);
            }
        }
        if (btn == H1_BTN_SEQ && now - btn_ms[H1_BTN_SEQ] < 450u) {
            sq_info(&sqi);
            seq_tap_ms = 0;
            page = PG_HOME;
            urch_fm_page = 0;                    /* P0-2: never mask sequencer views under URCHIN FM 1/2 */
            bush_edit_tab = 0;                   /* never mask sequencer views under BUSH EDIT pills */
            if (pt_mode == PM_PLAY) {
                pt_set_mode(PM_GRID, 1);
            } else if (pt_mode == PM_GRID || pt_mode == PM_NOTES) {
                euc_enter();
            } else if (pt_mode == PM_EUCLID) {
                pt_drop_holds();
                pt_mode = PM_SONG;
                pt_strip = 0;
                song_mute_edit = 0;
                toast("SONG MODE", 0, 0, 0, -1);
            } else {
                pt_set_mode(PM_PLAY, 1);
            }
        }
        if (btn == H1_BTN_HOME) {
            if (page == PG_HOME && !urch_fm_page && !bush_edit_tab)
                name_t = 0.0f;
            urch_fm_page = 0;
            bush_edit_tab = 0;
            page = PG_HOME;
        }
        if (btn == H1_BTN_SAVE) {
            urch_fm_page = 0;
            bush_edit_tab = 0;
            slots_open();
        }
        if (btn == H1_BTN_EDIT && now - btn_ms[H1_BTN_EDIT] < 400u) {
            if (st.inst == 7) {
                /* ELEKTRIK URCHIN unique EDIT tap flow: FM 1 -> FM 2 -> Track Mix P1 -> P2 -> P3 -> HOME */
                page = PG_HOME;
                env_sub = lfo_sub = lfo_cfg_pin = 0;
                if (urch_fm_page == 0) {
                    urch_fm_page = 1;
                } else if (urch_fm_page == 1) {
                    urch_fm_page = 2;
                } else {
                    urch_fm_page = 0;
                    mix_trk_page = 0;
                    mix_enter(1, 0);
                }
            } else if (st.inst == 15) {
                /* BUSH SHRUB-exact EDIT pill cycle: OSC A -> OSC B -> SUB/NOISE -> FILTER -> MIX P1..P3 -> HOME */
                page = PG_HOME;
                env_sub = lfo_sub = lfo_cfg_pin = 0;
                if (bush_edit_tab < 4) {
                    bush_edit_tab++;
                } else {
                    bush_edit_tab = 0;
                    mix_trk_page = 0;
                    mix_enter(1, 0);
                }
            } else {
                page = PG_HOME;
                env_sub = lfo_sub = lfo_cfg_pin = 0;
                mix_trk_page = 0;
                mix_enter(1, 0);
            }
        }
        return;
    }
    btn_held |= 1u << btn;
    btn_ms[btn] = now;
    btn_fired[btn] = 0;
    switch (btn) {
    case H1_BTN_SEL: open_page(PG_KEYS); break;
    case H1_BTN_ENV:
        bush_edit_tab = 0;
        if (st.inst == 15 && !pt_held && !mix_open && !(btn_held & (1u << H1_BTN_EDIT)))
            break;                               /* handled on V2.19 short release above */
        if ((btn_held & (1u << H1_BTN_EDIT)) && !pt_held && !mix_open) {
            btn_fired[H1_BTN_EDIT] = 1;
            if (page != PG_ENV) {
                open_page(PG_ENV);
                env_sub = 1;
            } else
                env_sub ^= 1;
            sync_col_springs(PG_ENV);
        } else if (!pt_held && page == PG_ENV) {
            if (env_sub == 0) {
                env_sub = 1;
                sync_col_springs(PG_ENV);
            } else
                open_page(PG_ENV);
        } else
            open_page(PG_ENV);
        break;
    case H1_BTN_LFO:
        bush_edit_tab = 0;
        if (st.inst == 15 && !pt_held && !mix_open && !(btn_held & (1u << H1_BTN_EDIT)))
            break;                               /* handled on V2.19 short release above */
        if ((btn_held & (1u << H1_BTN_EDIT)) && !pt_held && !mix_open) {
            btn_fired[H1_BTN_EDIT] = 1;
            if (page != PG_LFO) {
                open_page(PG_LFO);
                lfo_sub = 1;
            } else
                lfo_sub ^= 1;
            sync_col_springs(PG_LFO);
        } else if (!pt_held && page == PG_LFO) {
            if (lfo_cfg_pin) {
                lfo_cfg_pin = 0;
                open_page(PG_LFO);
            } else if (lfo_sub == 0) {
                lfo_sub = 1;
                sync_col_springs(PG_LFO);
            } else
                open_page(PG_LFO);
        } else
            open_page(PG_LFO);
        break;
    case H1_BTN_ARP: open_page(PG_ARP); break;
    case H1_BTN_PLAY:
        eng_post(EV_PLAY, 0);
        break;
    case H1_BTN_OCTDN:
        if ((page == PG_MIDI || page == PG_PLAY) && !boot_stage && !set_open && !mix_open && !pt_held && !(btn_held & (1u << H1_BTN_OCTUP))) {
            if (page == PG_MIDI) midi_sub ^= 1;
            else play_sub ^= 1;
            sync_col_springs(page);
        } else
            octave((btn_held & (1u << H1_BTN_OCTUP)) ? 0 : -1);
        break;
    case H1_BTN_OCTUP:
        if ((page == PG_MIDI || page == PG_PLAY) && !boot_stage && !set_open && !mix_open && !pt_held && !(btn_held & (1u << H1_BTN_OCTDN))) {
            if (page == PG_MIDI) midi_sub ^= 1;
            else play_sub ^= 1;
            sync_col_springs(page);
        } else
            octave((btn_held & (1u << H1_BTN_OCTDN)) ? 0 : 1);
        break;
    default: break;
    }
}
SMALL void h1_button(int btn, int down)
{
    sq_panel_sync();                             /* (the panel first shows the track in hand) */
    ui_button(btn, down);
    if (!down && (unsigned)btn < H1_NBTN)        /* guarantee no sub-handler can leak a stuck held bit */
        btn_held &= ~(1u << btn);
}

/* how long SAVE is held for each reset, in milliseconds */
#define HOLD_RESET_ALGO 900u
#define HOLD_RESET_INST 2200u
#define HOLD_RESET_ALL 4000u
#define HOLD_EDIT 350u                           /* EDIT held this long shows the instrument's volume, and is not a tap */
#define HOLD_USB 1000u                           /* OCT- and OCT+ held this long: USB host, or back to the computer */

SMALL void h1_usb_host_fn(void (*fn)(int on)) { usb_fn = fn; }
SMALL int h1_usb_host(void) { return usb_host; }

/* a word from the port, shown as a toast: upper case, what the font has, at most 16 characters */
SMALL const char *h1_toast_now(void) { return toast_t < 1.25f ? toast_s : ""; }

SMALL void h1_toast(const char *text)
{
    int i = 0;
    for (; text && *text && i < 16; text++) {
        char c = *text;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.'))
            c = ' ';
        if (c == ' ' && (i == 0 || toast_s[i - 1] == ' '))
            continue;
        toast_s[i++] = c;
    }
    while (i > 0 && toast_s[i - 1] == ' ')
        i--;
    toast_s[i] = 0;
    toast_t = 0.0f;
    toast_pips = -1;
}

static APART void holds(void)
{
    if ((btn_held & (1u << H1_BTN_SEL)) && !btn_fired[H1_BTN_SEL] && now - btn_ms[H1_BTN_SEL] > 550u && st.keys[3]) {
        btn_fired[H1_BTN_SEL] = 1;               /* (its light means HOLD: hold it to let everything go) */
        st.keys[3] = 0;
        eng_post(EV_UNLATCH, 0);
        toast("HOLD OFF", 0, 0, 0, -1);
        mark_dirty();
    }
    if (!boot_stage && !set_open && (btn_held & (1u << H1_BTN_GLO)) && !btn_fired[H1_BTN_GLO] && now - btn_ms[H1_BTN_GLO] > 400u) {
        btn_fired[H1_BTN_GLO] = 1;
        mix_enter(mix_open == 2 ? 0 : 2, 1);
    }
    /* hold SAVE (>450ms): quick-save active state/slot (Factory Reset moved safely to SETTINGS -> SYS ALT) */
    if (!boot_stage && !set_open && (btn_held & (1u << H1_BTN_SAVE)) && !btn_fired[H1_BTN_SAVE] && now - btn_ms[H1_BTN_SAVE] > 450u) {
        btn_fired[H1_BTN_SAVE] = 1;
        dirty = save_asked = 1;
        dirty_ms = now - 5000u;
        toast("SAVED", 0, 0, 0, -1);
    }
    if ((btn_held & (1u << H1_BTN_HOME)) && !btn_fired[H1_BTN_HOME] && now - btn_ms[H1_BTN_HOME] > 700u) {
        btn_fired[H1_BTN_HOME] = 1;
        eng_post(EV_PANIC, 0);
        toast("HUSH", 0, 0, 0, -1);
    }
    /* OCT- and OCT+ held together for a second: the USB port plays host to a keyboard, or goes back to the
     * computer. (A tap of both is the middle octave, as it was.) Never saved: every start is a USB device. */
    if ((btn_held & (1u << H1_BTN_OCTDN)) && (btn_held & (1u << H1_BTN_OCTUP)) &&
        !btn_fired[H1_BTN_OCTDN] && !btn_fired[H1_BTN_OCTUP] &&
        now - btn_ms[H1_BTN_OCTDN] > HOLD_USB && now - btn_ms[H1_BTN_OCTUP] > HOLD_USB) {
        btn_fired[H1_BTN_OCTDN] = btn_fired[H1_BTN_OCTUP] = 1;
        if (usb_fn) {
            usb_host = !usb_host;
            usb_fn(usb_host);
            toast(usb_host ? "USB HOST" : "USB COMPUTER", 0, 0, 0, -1);
        } else
            toast("NO USB HOST", 0, 0, 0, -1);
    }
}

static SMALL void set_algo(int a)
{
    InstParams *ip = &st.ip[st.inst];
    a = (a % NALGOS(st.inst) + NALGOS(st.inst)) % NALGOS(st.inst);
    if (a == ip->algo && !(st.inst == 7 && urchin_is_init()))
        return;
    vis.algo_prev = ip->algo;
    ip->algo = (uint8_t)a;
    vis.algo = a;
    vis.algo_t = 0.0f;
    if (st.inst == 7) {
        urchin_load_preset(a);
        sq_touch();
    } else if (st.inst == 15) {
        if (frame_n > 0 && bush_algo_ms != 0 && now > bush_algo_ms && (now - bush_algo_ms) < 150u) {
            bush_algo_pend = (int8_t)a;
            bush_algo_ms = now;
        } else {
            bush_on_algo_change(a);
            bush_algo_pend = -1;
            bush_algo_ms = now;
        }
        sq_touch();
    }
    if (!(st.inst == 7 && urch_fm_page > 0))
        toast(insts[st.inst]->algo[a], 0, 0, 0, a);
    mark_dirty();
}

static SMALL void set_tempo(int bpm)
{
    st.glo[0] = (uint8_t)iclamp(bpm, 40, 240);
    toast(0, st.glo[0], 1, " BPM", -1);
    mark_dirty();
}

static SMALL void goto_page(int pg)
{
    pg = ((pg - 1) % (NPAGE - 1) + (NPAGE - 1)) % (NPAGE - 1) + 1;
    if (pg == page)
        return;
    page = PG_HOME;                              /* (so open_page does not read it as a toggle) */
    open_page(pg);
}

static SMALL void set_knob(int i, int v)
{
    uint8_t *k = &KNOBS_NOW(st.inst)[i], was = *k;
    int j;
    *k = (uint8_t)iclamp(v, 0, 100);
    if (st.inst == 15) {
        BushPatch *bp = bush_patch();
        if (i == 0) bp->osc[0].pos = *k;
        else if (i == 1) bp->osc[0].warp_amt = *k;
        else if (i == 2) bp->flt_cut = *k;
        else if (i == 3) bp->sub_lvl = *k;
        sq_touch();
    }
    hud_active_k = i;
    for (j = 0; j < 4; j++)
        knob_touch[j] = 0.0f;
    mark_dirty();
    if (*k != was && eng_midi_fn)                /* out as CC 20-23, as they come in */
        eng_mout3(0xB0u, (uint8_t)(20 + i), (uint8_t)((*k * 127 + 50) / 100));
}

static APART void set_param(int i, int v)
{
    const ParamDef *p = page_param(page, i);
    uint8_t *q = page_value(page, i);
    v = iclamp(v, p->min, p->max);
    active_col = i;
    if (v == *q)
        return;
    if (page == PG_SEQ && i == 0) {              /* TRK LEN: active track's length, written by the sequencer */
        SqInfo qi;
        sq_info(&qi);
        sq_post(SQ_TRACK_SET, qi.sel, SQT_LEN, v);
        return;
    }
    if (page == PG_SEQ && i == 1) {              /* MASTER: the pattern's, written by the sequencer */
        sq_post(SQ_MLEN, v, 0, 0);
        return;
    }
    if (page == PG_MIDI && i == OPT_CHAN)
        eng_mout3(0xB0u, 123u, 0u);              /* (what was sent on the old channel is let go there) */
    *q = (uint8_t)v;
    if (st.inst == 15 && page == PG_ENV && !env_sub) {
        BushPatch *bp = bush_patch();
        if (i == 0) bp->env[0].atk = (uint8_t)v;
        else if (i == 1) bp->env[0].dec = (uint8_t)v;
        else if (i == 2) bp->env[0].sus = (uint8_t)v;
        else if (i == 3) bp->env[0].rel = (uint8_t)v;
    }
    if (page == PG_FX)
        sq_post(SQ_TOUCH, 0, 0, 0);
    if (page == PG_KEYS && i == 3 && v != 1)
        eng_post(EV_UNLATCH, 0);
    if (page == PG_MIDI || page == PG_SETUP || page == PG_PLAY) {
        opt_pack();
        if (page == PG_MIDI && i == OPT_PEDAL && !v)
            eng_post(EV_SUSTAIN, 0);             /* (a pedal down when it was switched off lets go) */
        if (page == PG_MIDI && i == OPT_BEND && !v)
            eng_bend = 0.0f;
        if (page == PG_MIDI && i == OPT_WHEEL && !v)
            eng_wheel = 0.0f;
    }
    mark_dirty();
}

static APART void ui_val_set(int pg, int i, int v)
{
    const ParamDef *p = ui_param_cur(pg, i);
    v = iclamp(v, p->min, p->max);
    active_col = i;
    if (pg == PG_LFO && ui_lfo_cfg_active()) {
        uint8_t *c0 = &st.lfo_cfg[st.inst][lfo_sub * 2], *c1 = &st.lfo_cfg[st.inst][lfo_sub * 2 + 1];
        int m = lfo_cfg_mode(*c0), po = lfo_cfg_pol(*c0), ph = lfo_cfg_phase(*c0, *c1), sl = lfo_cfg_slew(*c1);
        if (i == 0) m = v;
        else if (i == 1) po = v;
        else if (i == 2) ph = v;
        else sl = v;
        lfo_cfg_set(c0, c1, m, po, ph, sl);
        mark_dirty();
        return;
    }
    if (pg == PG_MIDI && ui_midi2_active()) {
        int oi = OPT_MIDI_MODE + i;
        if (v != opt[oi]) {
            opt[oi] = (uint8_t)v;
            opt_pack();
            mark_dirty();
        }
        return;
    }
    if (pg == PG_PLAY && ui_prefs2_active()) {
        int oi = i == 0 ? OPT_LAYOUT : (i == 1 ? OPT_MACRO : -1);
        if (oi >= 0 && v != opt[oi]) {
            opt[oi] = (uint8_t)v;
            opt_pack();
            if (oi == OPT_LAYOUT)
                eng_layout_changed();
            mark_dirty();
        }
        return;
    }
    if (pg == PG_LFO && lfo_sub && !pt_held) {
        if (v != st.lfo2[st.inst][i]) {
            st.lfo2[st.inst][i] = (uint8_t)v;
            mark_dirty();
        }
        return;
    }
    if (pg == PG_ENV && env_sub && !pt_held) {
        if (v != st.env_mod[st.inst][i]) {
            st.env_mod[st.inst][i] = (uint8_t)v;
            mark_dirty();
        }
        return;
    }
    set_param(i, v);
}

static SMALL int bush_lfo_primary_slot(BushPatch *bp, int li, int create)
{
    uint8_t want = (uint8_t)(BM_SRC_LFO1 + li);
    int s;
    for (s = 0; s < BUSH_MAT_N; s++)
        if (bp->mat[s].src == want)
            return s;
    if (!create)
        return -1;
    for (s = 0; s < BUSH_MAT_N; s++)
        if (bp->mat[s].src == BM_SRC_NONE || bp->mat[s].dst == BM_DST_NONE) {
            bp->mat[s].src = want;
            return s;
        }
    bp->mat[BUSH_MAT_N - 1].src = want;
    return BUSH_MAT_N - 1;
}

static SMALL void bush_mat_scroll_sync(void)
{
    if (bush_mat_slot >= BUSH_MAT_N)
        bush_mat_slot = BUSH_MAT_N - 1;
    if (bush_mat_slot < bush_mat_top)
        bush_mat_top = bush_mat_slot;
    if (bush_mat_slot > bush_mat_top + 3)
        bush_mat_top = (uint8_t)(bush_mat_slot - 3);
}

static SMALL void ui_encoder(int enc, int d)
{
    int step1 = d > 0 ? 1 : -1;
    int bush_dom_raw = st.inst == 15 && !mix_open && !set_open && !pt_held && pt_latch < 0 &&
                       !pat_grid_shown() &&
                       ((page == PG_HOME && bush_edit_tab > 0) || page == PG_ENV || page == PG_LFO || page == PG_FX);
    int bush_dom = bush_dom_raw && !pt_erase;
    int urch_fm_k = page == PG_HOME && st.inst == 7 && urch_fm_page > 0 &&
                    !mix_open && !set_open && !pt_held && pt_latch < 0 && !pat_grid_shown() &&
                    enc >= H1_ENC_K1;
    int sub_edit = !mix_open && !set_open && !pt_held && pt_latch < 0 &&
                   ((bush_dom_raw && enc != H1_ENC_PRESET) ||
                    urch_fm_k ||
                    (!pt_erase && enc >= H1_ENC_K1 &&
                     ((page == PG_LFO && (lfo_sub || lfo_cfg_pin || (btn_held & (1u << H1_BTN_EDIT)))) ||
                      (page == PG_MIDI && ui_midi2_active()) ||
                      (page == PG_PLAY && ui_prefs2_active()) ||
                      (page == PG_ENV && env_sub))));
    if (!d || enc < 0 || enc >= H1_NENC)
        return;
    if (boot_encoder(enc, d) || set_encoder(enc, d))
        return;
    if (fx_turn(enc, d))
        return;
    if (mix_encoder(enc, d) || (!sub_edit && pat_encoder(enc, d)))
        return;
    switch (enc) {
    case H1_ENC_PRESET:
        if ((btn_held & (1u << H1_BTN_EDIT)) && !mix_open) {
            btn_fired[H1_BTN_EDIT] = 2;
            set_instrument(((st.inst + d) % NINST + NINST) % NINST);
        } else {
            int nt = sq_tracks_active(), t;
            sq_info(&sqi);
            t = ((sqi.sel + (d < 0 ? -1 : 1)) % nt + nt) % nt;
            sq_post(SQ_SELECT, t, 0, 0);
        }
        break;
    case H1_ENC_ALGO:
        if (bush_dom) {
            BushPatch *bp = bush_patch();
            if (page == PG_HOME && bush_edit_tab == 2) {
                int nb = ((int)bp->osc[1].bank + step1 + NALGO) % NALGO;
                bp->osc[1].bank = (uint8_t)nb;
                toast(insts[15]->algo[nb], 0, 0, 0, nb);
                sq_touch();
                mark_dirty();
                break;
            }
            if (page == PG_HOME && bush_edit_tab == 3) {
                if ((bush_edit_dot[2] & 1u) == 0) {
                    int ns = ((int)bp->sub_shape + step1 + 6) % 6;
                    bp->sub_shape = (uint8_t)ns;
                    toast(BUSH_SUB_NAMES[ns], 0, 0, 0, -1);
                } else {
                    int nn = ((int)bp->noise_col + step1 + 7) % 7;
                    bp->noise_col = (uint8_t)nn;
                    toast(BUSH_NOISE_NAMES[nn], 0, 0, 0, -1);
                }
                sq_touch();
                mark_dirty();
                break;
            }
            if (page == PG_HOME && bush_edit_tab == 4) {
                int nf = ((int)bp->flt_type + step1 + 14) % 14;
                bp->flt_type = (uint8_t)nf;
                toast(BUSH_FLT_NAMES[nf], 0, 0, 0, -1);
                sq_touch();
                mark_dirty();
                break;
            }
            if (page == PG_LFO && bush_lfo_tab < 2) {
                int nm = ((int)bp->lfo[bush_lfo_tab].mode + step1 + 3) % 3;
                bp->lfo[bush_lfo_tab].mode = (uint8_t)nm;
                toast(BUSH_LFO_MODES[nm], 0, 0, 0, -1);
                sq_touch();
                mark_dirty();
                break;
            }
        }
        set_algo(st.ip[st.inst].algo + d);
        break;
    case H1_ENC_SELECT:
        if (bush_dom) {
            if ((btn_held & (1u << H1_BTN_ENV)) && page == PG_ENV) {
                btn_fired[H1_BTN_ENV] = 2;
                bush_env_tab = (uint8_t)((((int)bush_env_tab + step1) % 3 + 3) % 3);
                env_sub = (bush_env_tab == 1);
                mark_dirty();
                break;
            }
            if ((btn_held & (1u << H1_BTN_LFO)) && page == PG_LFO) {
                btn_fired[H1_BTN_LFO] = 2;
                bush_lfo_tab = (uint8_t)((((int)bush_lfo_tab + step1) % 4 + 4) % 4);
                lfo_sub = (bush_lfo_tab == 1);
                mark_dirty();
                break;
            }
            if ((btn_held & (1u << H1_BTN_FX)) && page == PG_FX) {
                btn_fired[H1_BTN_FX] = 2;
                bush_fx_tab ^= 1u;
                mark_dirty();
                break;
            }
            if (!(btn_held & (1u << H1_BTN_EDIT))) {
                if (page == PG_HOME && bush_edit_tab > 0) {
                    int ti = (int)bush_edit_tab - 1;
                    int nd = (ti == 2) ? 2 : 4;
                    bush_edit_dot[ti] = (uint8_t)((((int)bush_edit_dot[ti] + step1) % nd + nd) % nd);
                } else if (page == PG_ENV) {
                    if (bush_env_tab < 2)
                        bush_env_dot[bush_env_tab] = (uint8_t)((bush_env_dot[bush_env_tab] + 1u) & 1u);
                    else
                        bush_mat_dot = (uint8_t)((((int)bush_mat_dot + step1) % 3 + 3) % 3);
                } else if (page == PG_LFO) {
                    if (bush_lfo_tab < 2)
                        bush_lfo_dot[bush_lfo_tab] = (uint8_t)((((int)bush_lfo_dot[bush_lfo_tab] + step1) % 4 + 4) % 4);
                    else if (bush_lfo_tab == 3)
                        bush_mat_dot = (uint8_t)((((int)bush_mat_dot + step1) % 3 + 3) % 3);
                } else if (page == PG_FX) {
                    bush_fx_tab ^= 1u;
                }
                mark_dirty();
                break;
            }
        }
        if ((btn_held & (1u << H1_BTN_EDIT)) && !mix_open) {    /* EDIT held: the instrument's volume, on any page */
            btn_fired[H1_BTN_EDIT] = 2;
            set_inst_vol(INST_VOL(st.inst) + accel(enc, d));
        } else if (page == PG_HOME && st.inst == 7 && urch_fm_page == 1) {
            set_algo(st.ip[7].algo + (d > 0 ? 1 : -1));         /* FM 1 SELECT: scroll Presets 01..09 */
        } else if (page == PG_HOME && st.inst == 7 && urch_fm_page == 2) {
            int na = ((urchin_algo_get() - 1 + (d > 0 ? 1 : -1)) % 8 + 8) % 8 + 1;
            urchin_algo_set(na);                                 /* FM 2 SELECT: live ALGO 1..8 override */
            sq_post(SQ_AUTO, SQP_URCH_ALGO, na, 0);
            mark_dirty();
        } else if (page == PG_HOME)
            set_tempo(st.glo[0] + accel(enc, d));
        else
            goto_page(page + (d > 0 ? 1 : -1));
        break;
    default: {
        int i = enc - H1_ENC_K1;
        if (bush_dom) {
            BushPatch *bp = bush_patch();
            int step = accel(enc, d);
            active_col = i;
            if (page == PG_HOME && (bush_edit_tab == 1 || bush_edit_tab == 2)) {
                int oi = (int)bush_edit_tab - 1;
                BushOsc *o = &bp->osc[oi];
                int dot = bush_edit_dot[oi] & 3;
                if (dot == 0) {
                    if (i == 0) {
                        int nv = iclamp((int)o->pos + step, 0, 100);
                        o->pos = (uint8_t)nv;
                        if (oi == 0) {
                            set_knob(0, nv);
                            sq_post(SQ_AUTO, SQP_K1, nv, 0);
                        }
                    } else if (i == 1) {
                        o->warp_mode = (uint8_t)(((int)o->warp_mode + step1 + 18) % 18);
                    } else if (i == 2) {
                        int nv = iclamp((int)o->warp_amt + step, 0, 100);
                        o->warp_amt = (uint8_t)nv;
                        if (oi == 0) {
                            set_knob(1, nv);
                            sq_post(SQ_AUTO, SQP_K2, nv, 0);
                        }
                    } else {
                        o->level = (uint8_t)iclamp((int)o->level + step, 0, 100);
                    }
                } else if (dot == 1) {
                    if (i == 0) o->voices = (uint8_t)iclamp((int)o->voices + step1, 1, 8);
                    else if (i == 1) o->detune = (uint8_t)iclamp((int)o->detune + step, 0, 100);
                    else if (i == 2) o->blend = (uint8_t)iclamp((int)o->blend + step, 0, 100);
                    else o->width = (int8_t)iclamp((int)o->width + step, -100, 100);
                } else if (dot == 2) {
                    if (i == 0) o->oct = (int8_t)iclamp((int)o->oct + step1, -4, 4);
                    else if (i == 1) o->semi = (int8_t)iclamp((int)o->semi + step1, -12, 12);
                    else if (i == 2) o->fine = (int8_t)iclamp((int)o->fine + step, -100, 100);
                    else o->range = (uint8_t)iclamp((int)o->range + step1, 0, 48);
                } else {
                    if (i == 0) o->pan = (int8_t)iclamp((int)o->pan + step, -50, 50);
                    else if (i == 1) o->phase = (uint8_t)iclamp((int)o->phase + step, 0, 101);
                    else if (i == 2) o->rand_ph = (uint8_t)iclamp((int)o->rand_ph + step, 0, 100);
                }
                mark_dirty();
            } else if (page == PG_HOME && bush_edit_tab == 3) {
                int dot = bush_edit_dot[2] & 1;
                if (dot == 0) {
                    if (i == 0) bp->sub_shape = (uint8_t)(((int)bp->sub_shape + step1 + 6) % 6);
                    else if (i == 1) bp->sub_oct = (int8_t)iclamp((int)bp->sub_oct + step1, -4, 4);
                    else if (i == 2) bp->sub_bus = (uint8_t)(((int)bp->sub_bus + step1 + 3) % 3);
                    else {
                        int nv = iclamp((int)bp->sub_lvl + step, 0, 100);
                        bp->sub_lvl = (uint8_t)nv;
                        set_knob(3, nv);
                        sq_post(SQ_AUTO, SQP_K4, nv, 0);
                    }
                } else {
                    if (i == 0) bp->noise_col = (uint8_t)(((int)bp->noise_col + step1 + 7) % 7);
                    else if (i == 1) bp->noise_pitch = (uint8_t)iclamp((int)bp->noise_pitch + step, 0, 100);
                    else if (i == 2) bp->noise_lvl = (uint8_t)iclamp((int)bp->noise_lvl + step, 0, 100);
                }
                mark_dirty();
            } else if (page == PG_HOME && bush_edit_tab == 4) {
                int dot = bush_edit_dot[3] & 3;
                if (dot == 0) {
                    if (i == 0) {
                        int nv = iclamp((int)bp->flt_cut + step, 0, 100);
                        bp->flt_cut = (uint8_t)nv;
                        set_knob(2, nv);
                        sq_post(SQ_AUTO, SQP_K3, nv, 0);
                    } else if (i == 1) bp->flt_res = (uint8_t)iclamp((int)bp->flt_res + step, 0, 100);
                    else if (i == 2) bp->flt_drv = (uint8_t)iclamp((int)bp->flt_drv + step, 0, 100);
                    else bp->flt_mix = (uint8_t)iclamp((int)bp->flt_mix + step, 0, 100);
                } else if (dot == 1) {
                    if (i == 0) bp->flt_morph = (uint8_t)iclamp((int)bp->flt_morph + step, 0, 100);
                    else if (i == 1) bp->flt_keytrk = (uint8_t)(step1 > 0 ? 1 : 0);
                    else if (i == 2) bp->flt_env2 = (int8_t)iclamp((int)bp->flt_env2 + step, -100, 100);
                    else bp->flt_stereo = (uint8_t)iclamp((int)bp->flt_stereo + step, 0, 100);
                } else if (dot == 2) {
                    /* Guardrail #6: 1:1 sync between FILTER 3/4 routing switches and SUB BUS! */
                    if (i == 0) bp->flt_route = (uint8_t)((bp->flt_route & ~1u) | (step1 > 0 ? 1u : 0u));
                    else if (i == 1) bp->flt_route = (uint8_t)((bp->flt_route & ~2u) | (step1 > 0 ? 2u : 0u));
                    else if (i == 2) bp->sub_bus = (uint8_t)(step1 > 0 ? 0 : 2);
                    else bp->flt_route = (uint8_t)((bp->flt_route & ~4u) | (step1 > 0 ? 4u : 0u));
                } else if (i == 0) {
                    bp->flt_mix_mode = (uint8_t)(step1 > 0 ? 1 : 0);
                }
                mark_dirty();
            } else if (page == PG_ENV && bush_env_tab < 2) {
                int ei = bush_env_tab & 1;
                BushEnv *ev = &bp->env[ei];
                int dot = bush_env_dot[ei] & 1;
                if (dot == 0) {
                    if (i == 0) ev->atk = (uint8_t)iclamp((int)ev->atk + step, 0, 100);
                    else if (i == 1) ev->dec = (uint8_t)iclamp((int)ev->dec + step, 0, 100);
                    else if (i == 2) ev->sus = (uint8_t)iclamp((int)ev->sus + step, 0, 100);
                    else ev->rel = (uint8_t)iclamp((int)ev->rel + step, 0, 100);
                    if (ei == 0) {
                        st.ip[15].env[0] = ev->atk;
                        st.ip[15].env[1] = ev->dec;
                        st.ip[15].env[2] = ev->sus;
                        st.ip[15].env[3] = ev->rel;
                        sq_post(SQ_AUTO, SQP_ATK + i, st.ip[15].env[i], 0);
                    }
                } else {
                    if (i == 0) ev->hold = (uint8_t)iclamp((int)ev->hold + step, 0, 100);
                    else if (i == 1) ev->a_crv = (int8_t)iclamp((int)ev->a_crv + step, -100, 100);
                    else if (i == 2) ev->d_crv = (int8_t)iclamp((int)ev->d_crv + step, -100, 100);
                    else ev->r_crv = (int8_t)iclamp((int)ev->r_crv + step, -100, 100);
                }
                mark_dirty();
            } else if (page == PG_LFO && bush_lfo_tab < 2) {
                int li = bush_lfo_tab & 1;
                BushLfo *lf = &bp->lfo[li];
                int dot = bush_lfo_dot[li] & 3;
                if (dot == 0) {
                    if (i == 0) {
                        if (lf->bpm_sync)
                            lf->rate = (uint8_t)iclamp((int)(lf->rate < 19 ? lf->rate : 7) + step1, 0, 18);
                        else
                            lf->rate = (uint8_t)iclamp((int)lf->rate + step, 0, 100);
                    } else if (i == 1) {
                        lf->skew = (uint8_t)iclamp((int)lf->skew + step, 0, 100);
                    } else if (i == 2) {
                        int ms = bush_lfo_primary_slot(bp, li, 1);
                        bp->mat[ms].dst = (uint8_t)(((int)bp->mat[ms].dst + step1 + BM_NDST) % BM_NDST);
                    } else {
                        int ms = bush_lfo_primary_slot(bp, li, 1);
                        if (bp->mat[ms].dst == BM_DST_NONE)
                            bp->mat[ms].dst = BM_DST_A_POS;
                        bp->mat[ms].amt = (int8_t)iclamp((int)bp->mat[ms].amt + step, -100, 100);
                    }
                } else if (dot == 1) {
                    if (i == 0) {
                        uint8_t nb = (uint8_t)(step1 > 0 ? 1 : 0);
                        if (nb != lf->bpm_sync) {
                            lf->bpm_sync = nb;
                            lf->rate = nb ? 7 : 38;
                        }
                    } else if (i == 1) lf->mode = (uint8_t)(((int)lf->mode + step1 + 3) % 3);
                    else if (i == 2) lf->phase = (uint8_t)iclamp((int)lf->phase + step, 0, 100);
                    else lf->bipolar = (uint8_t)(step1 > 0 ? 1 : 0);
                } else if (dot == 2) {
                    if (i == 0) lf->start = (uint8_t)iclamp((int)lf->start + step, 0, 100);
                    else if (i == 1) lf->peak = (uint8_t)iclamp((int)lf->peak + step, 0, 100);
                    else if (i == 2) lf->end_lv = (uint8_t)iclamp((int)lf->end_lv + step, 0, 100);
                    else lf->random = (uint8_t)(((int)lf->random + step1 + 3) % 3);
                } else {
                    if (i == 0) lf->pt_x = (uint8_t)iclamp((int)lf->pt_x + step, 0, 100);
                    else if (i == 1) lf->pt_y = (uint8_t)iclamp((int)lf->pt_y + step, 0, 100);
                    else if (i == 2) lf->smooth = (uint8_t)iclamp((int)lf->smooth + step, 0, 100);
                    else lf->depth = (uint8_t)iclamp((int)lf->depth + step, 0, 100);
                }
                mark_dirty();
            } else if (page == PG_LFO && bush_lfo_tab == 2) {
                if (i == 0) {
                    if (bp->chaos_bpm[0])
                        bp->chaos_rate[0] = (uint8_t)iclamp((int)(bp->chaos_rate[0] < 19 ? bp->chaos_rate[0] : 7) + step1, 0, 18);
                    else
                        bp->chaos_rate[0] = (uint8_t)iclamp((int)bp->chaos_rate[0] + step, 0, 100);
                } else if (i == 1) {
                    uint8_t nb = (uint8_t)(step1 > 0 ? 1 : 0);
                    if (nb != bp->chaos_bpm[0]) { bp->chaos_bpm[0] = nb; bp->chaos_rate[0] = nb ? 7 : 32; }
                } else if (i == 2) {
                    if (bp->chaos_bpm[1])
                        bp->chaos_rate[1] = (uint8_t)iclamp((int)(bp->chaos_rate[1] < 19 ? bp->chaos_rate[1] : 7) + step1, 0, 18);
                    else
                        bp->chaos_rate[1] = (uint8_t)iclamp((int)bp->chaos_rate[1] + step, 0, 100);
                } else {
                    uint8_t nb = (uint8_t)(step1 > 0 ? 1 : 0);
                    if (nb != bp->chaos_bpm[1]) { bp->chaos_bpm[1] = nb; bp->chaos_rate[1] = nb ? 7 : 38; }
                }
                mark_dirty();
            } else if ((page == PG_ENV && bush_env_tab == 2) || (page == PG_LFO && bush_lfo_tab == 3)) {
                int dot = bush_mat_dot % 3;
                BushModSlot *ms;
                if (i == 0) {
                    bush_mat_slot = (uint8_t)((((int)bush_mat_slot + step1) % BUSH_MAT_N + BUSH_MAT_N) % BUSH_MAT_N);
                    bush_mat_scroll_sync();
                } else {
                    bush_mat_scroll_sync();
                    ms = &bp->mat[bush_mat_slot];
                    if (dot == 0) {
                        if (i == 1) ms->src = (uint8_t)(((int)ms->src + step1 + BM_NSRC) % BM_NSRC);
                        else if (i == 2) ms->dst = (uint8_t)(((int)ms->dst + step1 + BM_NDST) % BM_NDST);
                        else ms->amt = (int8_t)iclamp((int)ms->amt + step, -100, 100);
                    } else if (dot == 1) {
                        if (i == 1) ms->flags_aux = (uint8_t)((ms->flags_aux & ~1u) | (step1 > 0 ? 1u : 0u));
                        else if (i == 2) ms->curve = (int8_t)iclamp((int)ms->curve + step, -100, 100);
                    } else {
                        if (i == 1) {
                            int cur = (ms->flags_aux >> 2) & 0x3F;
                            cur = (cur + step1 + BM_NSRC) % BM_NSRC;
                            ms->flags_aux = (uint8_t)((ms->flags_aux & 3u) | ((uint8_t)cur << 2));
                        } else if (i == 2) {
                            ms->flags_aux = (uint8_t)((ms->flags_aux & ~2u) | (step1 > 0 ? 2u : 0u));
                        } else {
                            ms->aux_curve = (int8_t)iclamp((int)ms->aux_curve + step, -100, 100);
                        }
                    }
                }
                mark_dirty();
            } else if (page == PG_FX) {
                uint8_t *fx = (uint8_t *)sq_pattern()->fx;
                sq_info(&sqi);
                if ((bush_fx_tab & 1u) == 0) {
                    if (i == 0) { fx[0] = (uint8_t)iclamp((int)fx[0] + step, 0, 100); sq_post(SQ_AUTO, SQP_ECHO, fx[0], 0); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 1) { fx[1] = (uint8_t)iclamp((int)fx[1] + step1, 0, 7); sq_post(SQ_AUTO, SQP_TIME, fx[1], 0); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 2) { fx[3] = (uint8_t)iclamp((int)fx[3] + step, 0, 100); sq_post(SQ_AUTO, SQP_TONE, fx[3], 0); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else fx_echo_lofi_set(step1 > 0 ? 1 : 0);
                } else {
                    const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
                    if (i == 0) { fx[2] = (uint8_t)iclamp((int)fx[2] + step, 0, 100); sq_post(SQ_AUTO, SQP_SPACE, fx[2], 0); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 1) { fx[3] = (uint8_t)iclamp((int)fx[3] + step, 0, 100); sq_post(SQ_AUTO, SQP_TONE, fx[3], 0); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp((int)tk->send_space + step, 0, 100));
                    else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp((int)tk->send_echo + step, 0, 100));
                }
                mark_dirty();
            }
            sq_touch();
        } else if (bush_dom_raw && pt_erase) {
            /* Exact per-tab Live Erase on BUSH EDIT/ENV/LFO/FX (never mis-erase wrong SQP_*) */
            int ep = -1;
            if (page == PG_HOME && bush_edit_tab == 1 && (bush_edit_dot[0] & 3) == 0) {
                if (i == 0) ep = SQP_K1;
                else if (i == 2) ep = SQP_K2;
            } else if (page == PG_HOME && bush_edit_tab == 3 && (bush_edit_dot[2] & 1) == 0 && i == 3) {
                ep = SQP_K4;
            } else if (page == PG_HOME && bush_edit_tab == 4 && (bush_edit_dot[3] & 3) == 0 && i == 0) {
                ep = SQP_K3;
            } else if (page == PG_ENV && bush_env_tab == 0 && (bush_env_dot[0] & 1) == 0) {
                ep = SQP_ATK + i;
            } else if (page == PG_FX) {
                if (bush_fx_tab == 0)
                    ep = (i == 0) ? SQP_ECHO : (i == 1) ? SQP_TIME : (i == 2) ? SQP_TONE : -1;
                else
                    ep = (i == 0) ? SQP_SPACE : (i == 1) ? SQP_TONE : -1;
            }
            if (ep >= 0) {
                btn_fired[H1_BTN_EDIT] = 1;
                sq_post(SQ_ERASE, SQE_PARAM, ep, 0);
            }
        } else if (page == PG_HOME && st.inst == 7 && urch_fm_page > 0) {
            uint8_t fp[5];
            urchin_fm_get(fp);
            active_col = i;
            if (pt_erase) {
                static const int FM1_P[4] = {SQP_URCH_HARM, SQP_K2, SQP_URCH_SNAP, SQP_K3};
                static const int FM2_P[4] = {SQP_URCH_MIX, SQP_URCH_DETN, SQP_K1, SQP_URCH_RES};
                btn_fired[H1_BTN_EDIT] = 1;
                sq_post(SQ_ERASE, SQE_PARAM, urch_fm_page == 1 ? FM1_P[i] : FM2_P[i], 0);
            } else if (urch_fm_page == 1) {
                /* FM 1: HARM, MOD, SNAP, TONE */
                if (i == 0) { int nv = iclamp((int)fp[0] + accel(enc, d), 0, 100); urchin_fm_set(0, nv); sq_post(SQ_AUTO, SQP_URCH_HARM, nv, 0); mark_dirty(); }
                else if (i == 1) { int nv = iclamp((int)KNOBS_NOW(7)[1] + accel(enc, d), 0, 100); set_knob(1, nv); sq_post(SQ_AUTO, SQP_K2, nv, 0); }
                else if (i == 2) { int nv = iclamp((int)fp[1] + accel(enc, d), 0, 100); urchin_fm_set(1, nv); sq_post(SQ_AUTO, SQP_URCH_SNAP, nv, 0); mark_dirty(); }
                else { int nv = iclamp((int)KNOBS_NOW(7)[2] + accel(enc, d), 0, 100); set_knob(2, nv); sq_post(SQ_AUTO, SQP_K3, nv, 0); }
            } else {
                /* FM 2: MIX, DETN, RATIO, RES */
                if (i == 0) { int nv = iclamp((int)fp[2] + accel(enc, d), 0, 100); urchin_fm_set(2, nv); sq_post(SQ_AUTO, SQP_URCH_MIX, nv, 0); mark_dirty(); }
                else if (i == 1) { int nv = iclamp((int)fp[3] + accel(enc, d), 0, 100); urchin_fm_set(3, nv); sq_post(SQ_AUTO, SQP_URCH_DETN, nv, 0); mark_dirty(); }
                else if (i == 2) { int nv = iclamp((int)KNOBS_NOW(7)[0] + accel(enc, d), 0, 100); set_knob(0, nv); sq_post(SQ_AUTO, SQP_K1, nv, 0); }
                else { int nv = iclamp((int)fp[4] + accel(enc, d), 0, 100); urchin_fm_set(4, nv); sq_post(SQ_AUTO, SQP_URCH_RES, nv, 0); mark_dirty(); }
            }
        } else if (page == PG_HOME)
            set_knob(i, KNOBS_NOW(st.inst)[i] + accel(enc, d));
        else {
            const ParamDef *p = ui_param_cur(page, i);
            int cur_v = ui_val_get(page, i);
            int step = p->kind == PK_ENUM || (p->kind == PK_INT && p->max - p->min < 25) ? d : accel(enc, d);
            if (page == PG_LFO && !ui_lfo_cfg_active() && i == 1)
                step = lfo_rate_step(cur_v, step, d);
            if (ui_shift_sub_active())
                btn_fired[H1_BTN_EDIT] = 1;
            ui_val_set(page, i, cur_v + step);
        }
        break;
    }
    }
}
SMALL void h1_encoder(int enc, int d)
{
    sq_panel_sync();                             /* (the panel first shows the track in hand) */
    ui_encoder(enc, d);
}

/* ---- every knob as a number: what it is tied to right now, and setting it outright. The
 * simulator's sliders use this; the device only ever turns encoders. -------------------------- */
SMALL int h1_control(int enc, int *lo, int *hi, const char **name, const char **text)
{
    static char buf[H1_NENC][20];
    int v = 0, a = 0, b = 0;
    const char *nm = "", *tx = "";
    char *d;
    if (enc < 0 || enc >= H1_NENC)
        return 0;
    d = buf[enc];
    d[0] = 0;
    tx = d;
#ifndef H1_DEVICE
    if (boot_stage == BOOT_SLOTS && enc == H1_ENC_SELECT) {
        v = slot_cur; b = 3; nm = "SLOT";
        d[0] = 'S'; d[1] = (char)('1' + (slot_cur & 3)); d[2] = 0;
        if (lo) *lo = a;
        if (hi) *hi = b;
        if (name) *name = nm;
        if (text) *text = tx;
        return v;
    }
    if (set_open && enc == H1_ENC_SELECT) {
        static const char *const STAB[4] = {"MIDI", "STUDIO", "DSP", "SYS"};
        v = set_tab; b = 3; nm = "SETTINGS"; tx = STAB[set_tab & 3];
        if (lo) *lo = a;
        if (hi) *hi = b;
        if (name) *name = nm;
        if (text) *text = tx;
        return v;
    }
#endif
    if (mix_open) {
        const SqPattern *p = sq_pattern();
        static const char *const TKN[8] = {"T1 LVL", "T2 LVL", "T3 LVL", "T4 LVL", "T5 LVL", "T6 LVL", "T7 LVL", "T8 LVL"};
        sq_info(&sqi);
        switch (enc) {
        case H1_ENC_PRESET:
            if (mix_open == 1 || mix_tab == 1 || mix_tab == 2) {
                v = sqi.sel; b = SQ_TRACKS - 1; nm = "TRACK";
                tx = insts[PART_INST(p->trk[v].part)]->name;
            } else {
                nm = "MIXER"; tx = MIX_TABS[mix_tab & 3];
            }
            break;
        case H1_ENC_ALGO:
            if (mix_open == 1) {
                v = st.ip[st.inst].algo; b = NALGOS(st.inst) - 1; nm = "ALGORITHM";
                tx = insts[st.inst]->algo[v];
            } else {
                nm = "-"; tx = "";
            }
            break;
        case H1_ENC_SELECT:
            if (mix_open == 1) {
                v = sqi.sel; b = SQ_TRACKS - 1; nm = "TRACK MIX";
                tx = insts[PART_INST(p->trk[v].part)]->name;
            } else {
                v = mix_tab; b = 3; nm = "MIX TAB"; tx = MIX_TABS[mix_tab & 3];
            }
            break;
        default: {
            int i = enc - H1_ENC_K1;
            if (mix_open == 1) {
                const SqTrack *tk = &p->trk[sqi.sel];
                if (mix_trk_page == 2) {
                    if (i == 0) { v = tk->len; a = 1; b = SQ_STEPS; nm = "TRK LEN"; put_i(d, v); }
                    else if (i == 1) { v = tk->speed; b = SQ_NSPEED - 1; nm = "SPEED"; tx = sq_speed_name(v); }
                    else if (i == 2) { v = st.seq[2] < 5 ? st.seq[2] : 0; b = 4; nm = "METER"; tx = O_METER[v]; }
                    else { v = p->mlen; a = 1; b = SQ_STEPS; nm = "MASTER"; put_i(d, v); }
                } else if (mix_trk_page == 1) {
                    uint8_t td, tf;
                    eng_trk_fx_get(sqi.sel, &td, &tf);
                    if (i == 0) { v = td; b = 100; nm = "DRIVE"; put_i(d, v); }
                    else if (i == 1) { v = tf; b = 100; nm = "FILT"; put_i(d, v - 50); }
                    else if (i == 2) { v = tk->send_echo; b = 100; nm = "ECHO"; put_i(d, v); }
                    else { v = tk->send_space; b = 100; nm = "SPACE"; put_i(d, v); }
                } else {
                    if (i == 0) { v = tk->level; b = 100; nm = "LEVEL"; put_i(d, v); }
                    else if (i == 1) { v = tk->pan; b = 100; nm = "PAN"; mix_pan_text(v, d); }
                    else if (i == 2) { v = tk->send_echo; b = 100; nm = "ECHO"; put_i(d, v); }
                    else { v = tk->send_space; b = 100; nm = "SPACE"; put_i(d, v); }
                }
            } else if (mix_tab == 0) {
                int edit = (btn_held >> H1_BTN_EDIT) & 1u;
                if (edit) {
                    uint8_t mg, mw;
                    eng_master_fx_get(&mg, &mw);
                    if (i == 0) { v = mg; b = 100; nm = "GLUE"; put_i(d, v); }
                    else if (i == 1) { v = mw; b = 100; nm = "WIDTH"; put_i(d, v); }
                    else if (i == 2) { v = st.glo[3]; a = 20; b = 100; nm = "BRIGHT"; put_i(d, v); }
                    else { v = st.glo[2]; b = 100; nm = "TUNE"; put_i(d, v - 50); }
                } else {
                    if (i == 0) { v = p->fx[0]; b = 100; nm = "ECHO"; put_i(d, v); }
                    else if (i == 1) { v = p->fx[1] < 8 ? p->fx[1] : 0; b = 7; nm = "TIME"; tx = O_TIME[v]; }
                    else if (i == 2) { v = p->fx[2]; b = 100; nm = "SPACE"; put_i(d, v); }
                    else { v = p->fx[3]; b = 100; nm = "FILTER"; put_i(d, v - 50); }
                }
            } else if (mix_tab == 1 || mix_tab == 2) {
                int t = (mix_tab == 2 ? 4 : 0) + i;
                v = p->trk[t].level; b = 100; nm = TKN[t]; put_i(d, v);
            } else {
                const uint8_t *cp = sq_comp();
                int edit = (btn_held >> H1_BTN_EDIT) & 1u;
                if (i == 0) {
                    if (edit) { v = cp[2]; b = 100; nm = "REL"; put_i(d, v); }
                    else { v = cp[0]; b = 100; nm = "THRESH"; put_i(d, (int)(-36.0f + (f32)v * 0.36f + (v >= 100 ? 0.0f : -0.5f))); }
                } else if (i == 1) { v = cp[1]; b = 5; nm = "RATIO"; tx = COMP_RAT[v < 6 ? v : 0]; }
                else if (i == 2) {
                    v = cp[5]; b = SQ_TRACKS; nm = "SC SRC";
                    if (v == 0) tx = "MAIN"; else { d[0] = 'T'; d[1] = (char)('0' + v); d[2] = 0; }
                } else if (edit) { v = cp[3]; b = 100; nm = "MAKEUP"; put_i(d, v); }
                else { v = cp[4]; b = 100; nm = "MIX"; put_i(d, v); }
            }
            break;
        }
        }
        if (lo) *lo = a;
        if (hi) *hi = b;
        if (name) *name = nm;
        if (text) *text = tx;
        return v;
    }
#ifndef H1_DEVICE
    if (page == PG_HOME && st.inst == 7 && urch_fm_page > 0) {
        uint8_t fp[5];
        urchin_fm_get(fp);
        if (enc == H1_ENC_SELECT) {
            if (urch_fm_page == 1) {
                v = st.ip[7].algo; b = NALGOS(7) - 1; nm = "PRESET"; tx = insts[7]->algo[v];
            } else {
                v = urchin_algo_get(); a = 1; b = 8; nm = "ALGO"; put_i(d, v);
            }
        } else if (enc >= H1_ENC_K1) {
            int i = enc - H1_ENC_K1;
            b = 100;
            if (urch_fm_page == 1) {
                static const char *const N1[4] = {"HARM", "MOD", "SNAP", "TONE"};
                nm = N1[i];
                v = i == 0 ? fp[0] : i == 1 ? KNOBS_NOW(7)[1] : i == 2 ? fp[1] : KNOBS_NOW(7)[2];
                put_i(d, (i == 0 || i == 3) ? v - 50 : v);
            } else {
                static const char *const N2[4] = {"MIX", "DETN", "RATIO", "RES"};
                nm = N2[i];
                v = i == 0 ? fp[2] : i == 1 ? fp[3] : i == 2 ? KNOBS_NOW(7)[0] : fp[4];
                put_i(d, i == 1 ? v - 50 : v);
            }
        } else if (enc == H1_ENC_PRESET) {
            v = st.inst; b = NINST - 1; nm = "PRESETS"; tx = insts[st.inst]->name;
        } else {
            v = st.ip[7].algo; b = NALGOS(7) - 1; nm = "ALGORITHM"; tx = insts[7]->algo[v];
        }
        if (lo) *lo = a;
        if (hi) *hi = b;
        if (name) *name = nm;
        if (text) *text = tx;
        return v;
    }
    if (st.inst == 15 && !pat_grid_shown() &&
        ((page == PG_HOME && bush_edit_tab > 0) || page == PG_ENV || page == PG_LFO || page == PG_FX)) {
        const BushPatch *bp = bush_patch();
        if (enc == H1_ENC_SELECT) {
            if (page == PG_HOME) {
                int ti = (int)bush_edit_tab - 1;
                v = bush_edit_dot[ti]; b = ti == 2 ? 1 : 3; nm = "PAGE"; put_i(d, v + 1);
            } else if (page == PG_ENV) {
                v = bush_env_tab < 2 ? bush_env_dot[bush_env_tab] : bush_mat_dot;
                b = bush_env_tab < 2 ? 1 : 2; nm = "PAGE"; put_i(d, v + 1);
            } else if (page == PG_LFO) {
                v = bush_lfo_tab < 2 ? bush_lfo_dot[bush_lfo_tab] : bush_mat_dot;
                b = bush_lfo_tab < 2 ? 3 : 2; nm = "PAGE"; put_i(d, v + 1);
            } else {
                v = bush_fx_tab; b = 1; nm = "FX TAB"; tx = v ? "REVERB" : "DELAY";
            }
        } else if (enc >= H1_ENC_K1) {
            int i = enc - H1_ENC_K1;
            b = 100;
            if (page == PG_HOME && bush_edit_tab == 1) {
                static const char *const NA[4] = {"WT POS", "WARP", "AMT", "LEVEL"};
                nm = NA[i];
                v = i == 0 ? bp->osc[0].pos : i == 1 ? bp->osc[0].warp_mode : i == 2 ? bp->osc[0].warp_amt : bp->osc[0].level;
                if (i == 1) { b = 7; tx = BUSH_WARP_NAMES[v < 8 ? v : 0]; } else put_i(d, v);
            } else if (page == PG_HOME && bush_edit_tab == 2) {
                static const char *const NB_[4] = {"B POS", "B WARP", "B AMT", "B LVL"};
                nm = NB_[i];
                v = i == 0 ? bp->osc[1].pos : i == 1 ? bp->osc[1].warp_mode : i == 2 ? bp->osc[1].warp_amt : bp->osc[1].level;
                if (i == 1) { b = 7; tx = BUSH_WARP_NAMES[v < 8 ? v : 0]; } else put_i(d, v);
            } else if (page == PG_HOME && bush_edit_tab == 3) {
                static const char *const NS[4] = {"SHAPE", "OCT", "SUB LVL", "BUS"};
                nm = NS[i];
                if (i == 0) { v = bp->sub_shape; b = 5; tx = BUSH_SUB_NAMES[v < 6 ? v : 0]; }
                else if (i == 1) { v = bp->sub_oct; a = -2; b = 2; put_i(d, v); }
                else if (i == 2) { v = bp->sub_lvl; put_i(d, v); }
                else { static const char *const BUSN[3] = {"FILT", "FX", "DRY"}; v = bp->sub_bus; b = 2; tx = BUSN[v < 3 ? v : 0]; }
            } else if (page == PG_HOME && bush_edit_tab == 4) {
                static const char *const NF[4] = {"CUTOFF", "RES", "DRIVE", "MIX"};
                nm = NF[i];
                v = i == 0 ? bp->flt_cut : i == 1 ? bp->flt_res : i == 2 ? bp->flt_drv : bp->flt_mix;
                put_i(d, v);
            } else if (page == PG_ENV && bush_env_tab < 2) {
                const BushEnv *e = &bp->env[bush_env_tab];
                static const char *const NE[4] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
                nm = NE[i];
                v = i == 0 ? e->atk : i == 1 ? e->dec : i == 2 ? e->sus : e->rel;
                put_i(d, v);
            } else if (page == PG_LFO && bush_lfo_tab < 2) {
                const BushLfo *l = &bp->lfo[bush_lfo_tab];
                static const char *const NL[4] = {"RATE", "SKEW", "MODE", "DEPTH"};
                nm = NL[i];
                if (i == 0) { v = l->rate; put_i(d, v); }
                else if (i == 1) { v = l->skew; put_i(d, v); }
                else if (i == 2) { v = l->mode; b = 2; tx = BUSH_LFO_MODES[v < 3 ? v : 0]; }
                else { v = l->depth; put_i(d, v); }
            } else if (page == PG_FX) {
                const uint8_t *fx = sq_pattern()->fx;
                if (bush_fx_tab == 0) {
                    static const char *const NX[4] = {"ECHO", "TIME", "TONE", "LOFI"};
                    nm = NX[i];
                    if (i == 0) { v = fx[0]; put_i(d, v); }
                    else if (i == 1) { v = fx[1] < 8 ? fx[1] : 0; b = 7; tx = O_TIME[v]; }
                    else if (i == 2) { v = fx[3]; put_i(d, v - 50); }
                    else { v = fx_echo_lofi_get(); b = 1; tx = v ? "1/2 SR" : "HI-FI"; }
                } else {
                    static const char *const NR[4] = {"SPACE", "TONE", "RVB SND", "DLY SND"};
                    nm = NR[i];
                    v = i == 0 ? fx[2] : i == 1 ? fx[3] : i == 2 ? sq_pattern()->trk[sqi.sel].send_space : sq_pattern()->trk[sqi.sel].send_echo;
                    put_i(d, i == 1 ? v - 50 : v);
                }
            } else {
                nm = "MATRIX"; tx = "";
            }
        } else if (enc == H1_ENC_PRESET) {
            v = st.inst; b = NINST - 1; nm = "PRESETS"; tx = insts[st.inst]->name;
        } else {
            v = st.ip[15].algo; b = NALGOS(15) - 1; nm = "ALGORITHM"; tx = insts[15]->algo[v];
        }
        if (lo) *lo = a;
        if (hi) *hi = b;
        if (name) *name = nm;
        if (text) *text = tx;
        return v;
    }
#endif
    switch (enc) {
    case H1_ENC_PRESET:
        v = st.inst; b = NINST - 1; nm = "PRESETS"; tx = insts[st.inst]->name;
        break;
    case H1_ENC_ALGO:
        v = st.ip[st.inst].algo; b = NALGOS(st.inst) - 1; nm = "ALGORITHM"; tx = insts[st.inst]->algo[v];
        break;
    case H1_ENC_SELECT:
        sq_info(&sqi);
        if ((btn_held & (1u << H1_BTN_EDIT)) && btn_fired[H1_BTN_EDIT] == 2) {     /* (held, not on its way to a tap) */
            v = INST_VOL(st.inst); b = 100; nm = "VOLUME";
            put_i(d, v);
        } else if (pat_control(enc, &v, &a, &b, &nm, d, &tx)) {
        } else if (page == PG_HOME) {
            v = st.glo[0]; a = 40; b = 240; nm = "TEMPO";
            put_s(put_i(d, v), " BPM");
        } else {
            v = page; a = 1; b = NPAGE - 1; nm = "PAGE"; tx = ui_page_title(page);
        }
        break;
    default: {
        int i = enc - H1_ENC_K1;
        sq_info(&sqi);
        if (pat_control(enc, &v, &a, &b, &nm, d, &tx)) {
        } else if (page == PG_HOME) {
            v = KNOBS_NOW(st.inst)[i]; b = 100; nm = insts[st.inst]->knob[i];
            put_i(d, v);
        } else {
            const ParamDef *p = ui_param_cur(page, i);
            v = ui_val_get(page, i); a = p->min; b = p->max; nm = p->name;
            ui_val_text(page, i, v, d);
        }
        break;
    }
    }
    if (lo) *lo = a;
    if (hi) *hi = b;
    if (name) *name = nm;
    if (text) *text = tx;
    return v;
}

SMALL void h1_control_set(int enc, int v)
{
    if (enc < 0 || enc >= H1_NENC)
        return;
    sq_panel_sync();                             /* (the panel first shows the track in hand) */
    if (boot_stage == BOOT_SLOTS) {
        if (enc == H1_ENC_SELECT)
            slot_cur = iclamp(v, 0, 3);
        return;
    }
    if (set_open) {
        if (enc == H1_ENC_SELECT)
            set_tab = iclamp(v, 0, 3);
        return;
    }
    if (mix_open) {
        int i = enc - H1_ENC_K1;
        sq_info(&sqi);
        if (enc == H1_ENC_SELECT) {
            if (mix_open == 2)
                mix_tab = iclamp(v, 0, 3);
        } else if (enc == H1_ENC_PRESET && (mix_open == 1 || mix_tab == 1 || mix_tab == 2)) {
            v = iclamp(v, 0, SQ_TRACKS - 1);
            if (v != sqi.sel)
                sq_post(SQ_SELECT, v, 0, 0);
        } else if (i >= 0) {
            mix_col = i;
            if (mix_open == 1) {
                if (mix_trk_page == 2) {
                    if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEN, iclamp(v, 1, SQ_STEPS));
                    else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SPEED, iclamp(v, 0, SQ_NSPEED - 1));
                    else if (i == 2) { st.seq[2] = (uint8_t)iclamp(v, 0, 4); mark_dirty(); }
                    else sq_post(SQ_MLEN, iclamp(v, 1, SQ_STEPS), 0, 0);
                } else if (mix_trk_page == 1) {
                    if (i == 0) eng_trk_fx_set(sqi.sel, iclamp(v, 0, 100), -1);
                    else if (i == 1) eng_trk_fx_set(sqi.sel, -1, iclamp(v, 0, 100));
                    else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp(v, 0, 100));
                    else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp(v, 0, 100));
                } else {
                    if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEVEL, iclamp(v, 0, 100));
                    else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_PAN, iclamp(v, 0, 100));
                    else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp(v, 0, 100));
                    else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp(v, 0, 100));
                }
            } else if (mix_tab == 0) {
                uint8_t *fx = (uint8_t *)sq_pattern()->fx;
                int edit = (btn_held >> H1_BTN_EDIT) & 1u;
                if (edit) {
                    if (i == 0) eng_master_fx_set(v, -1);
                    else if (i == 1) eng_master_fx_set(-1, v);
                    else if (i == 2) { st.glo[3] = (uint8_t)iclamp(v, 20, 100); mark_dirty(); }
                    else { st.glo[2] = (uint8_t)iclamp(v, 0, 100); mark_dirty(); }
                } else {
                    if (i == 0) { fx[0] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 1) { fx[1] = (uint8_t)iclamp(v, 0, 7); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 2) { fx[2] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else { fx[3] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                }
            } else if (mix_tab == 1 || mix_tab == 2)
                sq_post(SQ_TRACK_SET, (mix_tab == 2 ? 4 : 0) + i, SQT_LEVEL, iclamp(v, 0, 100));
            else {
                int edit = (btn_held >> H1_BTN_EDIT) & 1u;
                if (i == 0) sq_post(SQ_COMP, edit ? 2 : 0, iclamp(v, 0, 100), 0);
                else if (i == 1) sq_post(SQ_COMP, 1, iclamp(v, 0, 5), 0);
                else if (i == 2) sq_post(SQ_COMP, 5, iclamp(v, 0, SQ_TRACKS), 0);
                else sq_post(SQ_COMP, edit ? 3 : 4, iclamp(v, 0, 100), 0);
            }
        }
        return;
    }
    if (pat_control_set(enc, v))
        return;
    if (page == PG_HOME && st.inst == 7 && urch_fm_page > 0 &&
        (enc == H1_ENC_SELECT || enc >= H1_ENC_K1)) {
        if (enc == H1_ENC_SELECT) {
            if (urch_fm_page == 1) set_algo(iclamp(v, 0, NALGOS(7) - 1));
            else { urchin_algo_set(iclamp(v, 1, 8)); mark_dirty(); }
        } else {
            int i = enc - H1_ENC_K1, nv = iclamp(v, 0, 100);
            if (urch_fm_page == 1) {
                if (i == 0) { urchin_fm_set(0, nv); mark_dirty(); }
                else if (i == 1) set_knob(1, nv);
                else if (i == 2) { urchin_fm_set(1, nv); mark_dirty(); }
                else set_knob(2, nv);
            } else {
                if (i == 0) { urchin_fm_set(2, nv); mark_dirty(); }
                else if (i == 1) { urchin_fm_set(3, nv); mark_dirty(); }
                else if (i == 2) set_knob(0, nv);
                else { urchin_fm_set(4, nv); mark_dirty(); }
            }
        }
        return;
    }
    if (st.inst == 15 && !pat_grid_shown() &&
        ((page == PG_HOME && bush_edit_tab > 0) || page == PG_ENV || page == PG_LFO || page == PG_FX) &&
        (enc == H1_ENC_SELECT || enc >= H1_ENC_K1)) {
        BushPatch *bp = bush_patch();
        if (enc == H1_ENC_SELECT) {
            if (page == PG_HOME) {
                int ti = (int)bush_edit_tab - 1;
                bush_edit_dot[ti] = (uint8_t)iclamp(v, 0, ti == 2 ? 1 : 3);
            } else if (page == PG_ENV) {
                if (bush_env_tab < 2) bush_env_dot[bush_env_tab] = (uint8_t)iclamp(v, 0, 1);
                else bush_mat_dot = (uint8_t)iclamp(v, 0, 2);
            } else if (page == PG_LFO) {
                if (bush_lfo_tab < 2) bush_lfo_dot[bush_lfo_tab] = (uint8_t)iclamp(v, 0, 3);
                else bush_mat_dot = (uint8_t)iclamp(v, 0, 2);
            } else {
                bush_fx_tab = (uint8_t)iclamp(v, 0, 1);
            }
        } else {
            int i = enc - H1_ENC_K1;
            if (page == PG_HOME && bush_edit_tab == 1) {
                if (i == 0) { bp->osc[0].pos = (uint8_t)iclamp(v, 0, 100); set_knob(0, bp->osc[0].pos); }
                else if (i == 1) bp->osc[0].warp_mode = (uint8_t)iclamp(v, 0, 7);
                else if (i == 2) { bp->osc[0].warp_amt = (uint8_t)iclamp(v, 0, 100); set_knob(1, bp->osc[0].warp_amt); }
                else bp->osc[0].level = (uint8_t)iclamp(v, 0, 100);
            } else if (page == PG_HOME && bush_edit_tab == 2) {
                if (i == 0) bp->osc[1].pos = (uint8_t)iclamp(v, 0, 100);
                else if (i == 1) bp->osc[1].warp_mode = (uint8_t)iclamp(v, 0, 7);
                else if (i == 2) bp->osc[1].warp_amt = (uint8_t)iclamp(v, 0, 100);
                else bp->osc[1].level = (uint8_t)iclamp(v, 0, 100);
            } else if (page == PG_HOME && bush_edit_tab == 3) {
                if (i == 0) bp->sub_shape = (uint8_t)iclamp(v, 0, 5);
                else if (i == 1) bp->sub_oct = (int8_t)iclamp(v, -2, 2);
                else if (i == 2) { bp->sub_lvl = (uint8_t)iclamp(v, 0, 100); set_knob(3, bp->sub_lvl); }
                else bp->sub_bus = (uint8_t)iclamp(v, 0, 2);
            } else if (page == PG_HOME && bush_edit_tab == 4) {
                if (i == 0) { bp->flt_cut = (uint8_t)iclamp(v, 0, 100); set_knob(2, bp->flt_cut); }
                else if (i == 1) bp->flt_res = (uint8_t)iclamp(v, 0, 100);
                else if (i == 2) bp->flt_drv = (uint8_t)iclamp(v, 0, 100);
                else bp->flt_mix = (uint8_t)iclamp(v, 0, 100);
            } else if (page == PG_ENV && bush_env_tab < 2) {
                BushEnv *e = &bp->env[bush_env_tab];
                uint8_t nv = (uint8_t)iclamp(v, 0, 100);
                if (i == 0) e->atk = nv; else if (i == 1) e->dec = nv; else if (i == 2) e->sus = nv; else e->rel = nv;
                if (bush_env_tab == 0) st.ip[15].env[i] = nv;
            } else if (page == PG_LFO && bush_lfo_tab < 2) {
                BushLfo *l = &bp->lfo[bush_lfo_tab];
                if (i == 0) l->rate = (uint8_t)iclamp(v, 0, 100);
                else if (i == 1) l->skew = (uint8_t)iclamp(v, 0, 100);
                else if (i == 2) l->mode = (uint8_t)iclamp(v, 0, 2);
                else l->depth = (uint8_t)iclamp(v, 0, 100);
            } else if (page == PG_FX) {
                uint8_t *fx = (uint8_t *)sq_pattern()->fx;
                sq_info(&sqi);
                if ((bush_fx_tab & 1u) == 0) {
                    if (i == 0) { fx[0] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 1) { fx[1] = (uint8_t)iclamp(v, 0, 7); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 2) { fx[3] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else fx_echo_lofi_set(v ? 1 : 0);
                } else {
                    if (i == 0) { fx[2] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 1) { fx[3] = (uint8_t)iclamp(v, 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
                    else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp(v, 0, 100));
                    else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp(v, 0, 100));
                }
            }
            sq_touch();
        }
        mark_dirty();
        return;
    }
    switch (enc) {
    case H1_ENC_PRESET:
        v = iclamp(v, 0, NINST - 1);
        if (v != st.inst)
            set_instrument(v);
        break;
    case H1_ENC_ALGO: set_algo(iclamp(v, 0, NALGOS(st.inst) - 1)); break;
    case H1_ENC_SELECT:
        if ((btn_held & (1u << H1_BTN_EDIT)) && !mix_open) {
            btn_fired[H1_BTN_EDIT] = 2;
            if (iclamp(v, 0, 100) != INST_VOL(st.inst))
                set_inst_vol(v);
        } else if (page == PG_HOME) {
            if (iclamp(v, 40, 240) != st.glo[0])
                set_tempo(v);
        } else
            goto_page(iclamp(v, 1, NPAGE - 1));
        break;
    default:
        if (page == PG_HOME) {
            if (iclamp(v, 0, 100) != KNOBS_NOW(st.inst)[enc - H1_ENC_K1])
                set_knob(enc - H1_ENC_K1, v);
        } else {
            if (ui_shift_sub_active())
                btn_fired[H1_BTN_EDIT] = 1;
            ui_val_set(page, enc - H1_ENC_K1, v);
        }
        break;
    }
}

/* ---- palette ---------------------------------------------------------------------------- */
static APART void build_palette(void)
{
    static const uint8_t WLC_INK[3] = {255, 110, 68};
    static const uint8_t BAY_INK[3] = {195, 255, 215};
    static const uint8_t SET_INK[3] = {150, 255, 200};
    const uint8_t *ink = boot_stage == BOOT_WELCOME ? WLC_INK
                       : boot_stage == BOOT_SLOTS ? BAY_INK
                       : set_open ? SET_INK
                       : st.ink[st.inst];
    f32 bright = (f32)st.glo[3] * 0.01f;
    int i;
    if (pal_key[0] == ink[0] && pal_key[1] == ink[1] && pal_key[2] == ink[2] && pal_key[3] == st.glo[3] && pal_key[4])
        return;
    pal_key[0] = ink[0]; pal_key[1] = ink[1]; pal_key[2] = ink[2]; pal_key[3] = st.glo[3]; pal_key[4] = 1;
    for (i = 0; i < 256; i++) {
        f32 x = (f32)i * (1.0f / 255.0f);
        f32 v = lerpf(x, sqrtfx(x), 0.3f) * bright;          /* a little lift so thin strokes hold up */
        uint32_t r = (uint32_t)((f32)ink[0] * v * (31.0f / 255.0f) + 0.5f);
        uint32_t g = (uint32_t)((f32)ink[1] * v * (63.0f / 255.0f) + 0.5f);
        uint32_t b = (uint32_t)((f32)ink[2] * v * (31.0f / 255.0f) + 0.5f);
        pal[i] = (uint16_t)((r << 11) | (g << 5) | b);
    }
    force_full = 1;
}

/* ---- drawing ---------------------------------------------------------------------------- */
static SMALL void draw_name(void)
{
    const char *name = insts[st.inst]->name;
    f32 t = name_t, size, w, a, y, scale;
    if (t > 1.05f)
        return;
    size = 78.0f;
    w = g_text_w(name, size);
    if (w > 204.0f)
        size *= 204.0f / w;
    scale = 1.0f + 0.14f * (1.0f - ease_out(t / 0.14f));
    a = t < 0.6f ? 1.0f : 1.0f - smooth01((t - 0.6f) / 0.45f);
    size *= scale;
    y = 120.0f - size * 0.5f;
    if (t < 0.075f) {                            /* the flash: a white band, the name cut out of it */
        g_mode(G_PAINT);
        g_rect(0.0f, y - 16.0f, 240.0f, size + 32.0f, 1.0f);
        g_text(120.0f, y, name, size, maxf(3.0f, size * 0.13f), 0.0f, 1);
        g_mode(G_MAX);
        return;
    }
    g_mode(G_PAINT);                             /* a soft black halo keeps the letters clear of the art */
    g_text(120.0f, y, name, size, maxf(3.0f, size * 0.13f) + 7.0f, 0.0f, 1);
    g_mode(G_MAX);
    g_dim(a);
    g_text(120.0f, y, name, size, maxf(3.0f, size * 0.13f), 1.0f, 1);
    g_dim(1.0f);
}

static APART void draw_still(void)
{
    fit_text(120.0f, 92.0f, insts[st.inst]->name, 40.0f, 200.0f, 0.9f);
    fit_text(120.0f, 146.0f, insts[st.inst]->algo[st.ip[st.inst].algo], 14.0f, 200.0f, 0.5f);
}

static SMALL void draw_hud(void)
{
    const InstDef *in = insts[st.inst];
    int i;
    for (i = 0; i < 4; i++) {
        f32 a = 1.0f - smooth01((knob_touch[i] - 1.8f) / 0.5f);
        f32 x0 = 8.0f + (f32)i * 58.0f, w = 50.0f, v = vk[i];
        f32 ka = (hud_active_k < 0 || i == hud_active_k) ? a : a * 0.62f;
        if (a <= 0.01f)
            continue;
        g_mode(G_PAINT);
        g_rect(x0 - 4.0f, 0.0f, w + 8.0f, 30.0f, 0.0f);
        g_mode(G_MAX);
        g_dim(ka);
        g_line(x0, 7.0f, x0 + w, 7.0f, 2.0f, 0.3f);
        g_line(x0, 7.0f, x0 + w * v, 7.0f, 4.0f, 1.0f);
        fit_text(x0 + w * 0.5f, 15.0f, in->knob[i], 10.0f, w, 1.0f);
        g_dim(1.0f);
    }
}

static SMALL void draw_toast(void)
{
    int hi_bar = (toast_pips < 0) && (mix_open || set_open || boot_stage == BOOT_SLOTS ||
                                      pt_mode == PM_EUCLID || pt_mode == PM_SONG ||
                                      (st.inst == 7 && urch_fm_page > 0) ||
                                      (st.inst == 15 && bush_edit_tab > 0) || page != PG_HOME);
    f32 a = 1.0f - smooth01((toast_t - 0.9f) / 0.35f), y = hi_bar ? 148.0f : 205.0f, w;
    int i;
    if (a <= 0.01f || !toast_s[0])
        return;
    w = minf(g_text_w(toast_s, 15.0f), 220.0f);
    g_mode(G_PAINT);
    g_rect(120.0f - w * 0.5f - 10.0f, y - 6.0f, w + 20.0f, toast_pips >= 0 ? 38.0f : 26.0f, 0.0f);
    g_mode(G_MAX);
    g_dim(a);
    if (hi_bar)
        wlc_box(120.0f - w * 0.5f - 10.0f, y - 6.0f, w + 20.0f, 26.0f, 1.4f, 0.72f);
    fit_text(120.0f, y, toast_s, 15.0f, 220.0f, 1.0f);
    if (toast_pips >= 0)
        for (i = 0; i < NALGOS(st.inst); i++) {
            f32 x = 120.0f + ((f32)i - 0.5f * (f32)(NALGOS(st.inst) - 1)) * 11.0f;
            if (i == toast_pips) g_disc(x, y + 26.0f, 3.2f, 1.0f);
            else g_disc(x, y + 26.0f, 1.4f, 0.55f);
        }
    g_dim(1.0f);
}

/* Everything drawn so far inside a disc, taken down to k (0..1): what is in front of it stands clear. */
static SMALL void shade_disc(f32 cx, f32 cy, f32 r, f32 k)
{
    int k256 = (int)(sat(k) * 256.0f), y, x, y0 = imax(0, ifloor(cy - r)), y1 = imin(FB_H - 1, ifloor(cy + r) + 1);
    if (k256 >= 256)
        return;
    for (y = y0; y <= y1; y++) {
        f32 dy = (f32)y - cy, hw2 = r * r - dy * dy, hw;
        int xa, xb;
        uint8_t *row = &g_fb[y * FB_W];
        if (hw2 <= 0.0f)
            continue;
        hw = sqrtfx(hw2);
        xa = imax(0, ifloor(cx - hw + 0.5f));
        xb = imin(FB_W - 1, ifloor(cx + hw + 0.5f));
        for (x = xa; x <= xb; x++)
            row[x] = (uint8_t)((row[x] * k256) >> 8);
        if ((y & 15) == 0)
            G_POLL();
    }
}

/* The volume, while it is turned: a ring in the middle of the screen that fills the way a knob turns,
 * from seven o'clock round to five, with the number inside it and whose volume it is under that:
 * GLOBAL (MASTER) or INSTRUMENT (the one in hand: EDIT held, and SELECT or MASTER). It stays up while EDIT is
 * held. The picture behind it sits back while it is up. */
static SMALL void draw_volume(f32 dt)
{
    const char *label = ring_kind == RING_INST ? "INSTRUMENT" : "GLOBAL";
    const f32 cx = 120.0f, cy = 120.0f, t0 = 0.375f, sweep = 0.75f, nsz = 30.0f, nw = 3.9f;
    f32 a, r, x, te, lsz = 9.0f, lw;
    char num[8];
    if (!ring_kind || ring_t >= RING_STAYS + 0.4f)
        return;
    spring(&ring_x, &ring_v, ring_value(ring_kind), 40.0f, dt);
    a = 1.0f - smooth01((ring_t - RING_STAYS) / 0.4f);
    if (a <= 0.01f)
        return;
    x = sat(ring_x);
    te = t0 + sweep * x;
    r = 60.0f - 5.0f * (1.0f - ease_out(ring_up / 0.14f));    /* it opens a little as it comes up */
    put_i(num, (int)(ring_value(ring_kind) * 100.0f + 0.5f));
    lw = g_text_w(label, lsz);
    if (lw > 86.0f)
        lsz *= 86.0f / lw;

    shade_disc(cx, cy, r + 17.0f, 1.0f - 0.86f * a * sat(ring_up / 0.09f));
    g_mode(G_MAX);
    g_dim(a);
    g_arc(cx, cy, r, t0, t0 + sweep, 2.0f, 0.3f);
    if (x > 0.002f)
        g_arc(cx, cy, r, t0, te, 8.0f, 1.0f);
    g_disc(cx + r * cos_turns(te), cy + r * sin_turns(te), 6.5f, 1.0f);        /* where the volume stands */
    if (ring_kind == RING_GLOBAL && glob_held >= 0) {                          /* and the knob, until it picks it up */
        f32 tk = t0 + sweep * (f32)vol_seen * 0.001f, rk = r + 11.0f;      /* (outside the ring: seen on either side) */
        g_disc(cx + rk * cos_turns(tk), cy + rk * sin_turns(tk), 3.0f, 0.9f);
    }
    g_text(cx, cy - 20.0f, num, nsz, nw, 1.0f, 1);
    g_text(cx, cy + 19.0f, label, lsz, 1.3f, 0.8f, 1);
    g_dim(1.0f);
}

/* a tiny rounded square: the settings pages' map of the panel's buttons */
static SMALL void rsquare(f32 x, f32 y, f32 sz, f32 a)
{
    g_rect(x + 1.0f, y, sz - 2.0f, sz, a);
    g_rect(x, y + 1.0f, sz, sz - 2.0f, a);
}

/* The sequencer's mark, along the very bottom: one notch a step of the track in hand, in groups of sixteen
 * (its pages), a little taller on the beats; a step that holds a trig stands up, the one sounding is
 * brightest, and step record's cursor blinks under a dot. */
static SMALL void draw_seq_mark(void)
{
    SqInfo q;
    int i, n, pb = 16, groups, show;
    f32 gap, pitch, w, x;
    sq_info(&q);
    n = q.len;
    show = q.playing || q.steprec || page == PG_SEQ || pt_mode == PM_GRID;
    for (i = 0; i < n && !show; i++)
        show = sq_step_used(q.sel, i);
    if (!show || n < 1)
        return;
    groups = (n + pb - 1) / pb;
    gap = groups > 1 ? 5.0f : 0.0f;
    pitch = (232.0f - gap * (f32)(groups - 1)) / (f32)n;
    w = clampf((f32)ifloor(pitch - 1.0f), 1.0f, 3.0f);
    g_mode(G_PAINT);                             /* one clear band keeps every notch clear of the art */
    g_rect(3.0f, 227.0f, 234.0f, 13.0f, 0.0f);
    g_mode(G_MAX);
    for (i = 0; i < n; i++) {
        int acc = seq_accent((i * SQ_STEP_TICKS) % seq_bar_ticks()), full = sq_step_used(q.sel, i);
        int at = q.playing && i == q.at, cur = q.steprec && !q.playing && i == q.cursor;
        f32 h = full ? 7.0f : (acc == 2 ? 4.0f : (acc ? 3.0f : 2.0f)), a = full ? 0.85f : (acc ? 0.5f : 0.3f);
        x = 4.0f + (f32)i * pitch + gap * (f32)(i / pb) + (pitch - w) * 0.5f;
        x = (f32)ifloor(x + 0.5f);
        if (at) {
            h = full ? 10.0f : 5.0f;
            a = 1.0f;
        }
        if (cur) {
            f32 bl = 0.45f + 0.55f * (fractf(tsec * 2.2f) < 0.6f ? 1.0f : 0.0f);
            h = maxf(h, 4.0f);
            a = maxf(a, bl);
            g_mode(G_PAINT);
            g_disc(x + w * 0.5f - 0.5f, 224.0f, 3.0f, 0.0f);
            g_mode(G_MAX);
            g_disc(x + w * 0.5f - 0.5f, 224.0f, 1.6f, 1.0f);
        }
        g_rect(x, 239.0f - h, w, h, a);
    }
}

static SMALL void draw_hold_bar(void)
{
    /* Factory reset moved safely to SETTINGS -> SYS ALT */
}

static SMALL f32 lfo_wave_val(int shape, int pol, f32 ph)
{
    f32 v;
    ph = fractf(ph);
    switch (shape) {
    case 1: v = 4.0f * absf(ph - 0.5f) - 1.0f; break;
    case 2: v = 1.0f - 2.0f * ph; break;
    case 3: v = ph < 0.5f ? 1.0f : -1.0f; break;
    case 4: v = ((int)(ph * 6.0f) & 1) ? 0.65f : -0.55f; break;
    case 5: v = 0.6f * sin_turns(ph) + 0.35f * sin_turns(ph * 2.3f + 0.17f); break;
    case 6: v = 2.0f * ph - 1.0f; break;
    case 7: {
        f32 e = exp2fx(-ph * 6.0f);
        v = clampf(2.0f * (e - 0.015625f) * (1.0f / 0.984375f) - 1.0f, -1.0f, 1.0f);
        break;
    }
    default: v = sin_turns(ph); break;
    }
    switch (pol) {
    case 1: return 0.5f + 0.5f * v;
    case 2: return -(0.5f + 0.5f * v);
    case 3: return -v;
    default: return v;
    }
}

static SMALL void draw_page_graphic(int pg, f32 intro)
{
    const f32 x0 = 104.0f, x1 = 148.0f, w = 44.0f, y0 = 14.0f, y1 = 33.0f, ym = 23.5f;
    g_dim(intro);
    if (pg == PG_ENV) {
        if (env_sub && !pt_held) {
            f32 wa = 4.0f + 16.0f * ((f32)st.env_mod[st.inst][0] * 0.01f);
            f32 amp = ((f32)st.env_mod[st.inst][3] - 50.0f) * 0.02f;
            f32 yp = ym - amp * 9.0f;
            f32 xd = x0 + wa + (w - wa) * (0.2f + 0.8f * ((f32)st.env_mod[st.inst][1] * 0.01f));
            f32 xy[8] = {x0, ym, x0 + wa, yp, xd, ym, x1, ym};
            g_line(x0, ym, x1, ym, 1.0f, 0.22f);
            g_poly(xy, 4, 0, 1.5f, st.env_mod[st.inst][2] ? 0.92f : 0.35f);
        } else {
            int lock_d = 0;
            int av = pat_shown(PG_ENV, 0, *page_value(PG_ENV, 0), &lock_d);
            int dv = pat_shown(PG_ENV, 1, *page_value(PG_ENV, 1), &lock_d);
            int sv = pat_shown(PG_ENV, 2, *page_value(PG_ENV, 2), &lock_d);
            int rv = pat_shown(PG_ENV, 3, *page_value(PG_ENV, 3), &lock_d);
            f32 fa = av == 0 ? 0.04f : 0.12f + 0.88f * ((f32)av * 0.01f);
            f32 fd = 0.16f + 0.84f * ((f32)dv * 0.01f);
            f32 fr = 0.16f + 0.84f * ((f32)rv * 0.01f);
            f32 fs = 0.45f;
            f32 norm = w / (fa + fd + fs + fr);
            f32 wa = fa * norm, wd = fd * norm, ws = fs * norm;
            f32 sus = (f32)sv * 0.01f;
            f32 ys = lerpf(y1, y0, sus * sus);
            f32 xy[12] = {
                x0, y1,
                x0 + wa * 0.45f, av > 0 ? lerpf(y1, y0, 0.72f) : y0,
                x0 + wa, y0,
                x0 + wa + wd, ys,
                x0 + wa + wd + ws, ys,
                x1, y1
            };
            g_line(x0, y1, x1, y1, 1.0f, 0.22f);
            g_poly(xy, 6, 0, 1.5f, 0.92f);
        }
    } else if (pg == PG_LFO) {
        const uint8_t *lp = (lfo_sub && !pt_held) ? st.lfo2[st.inst] : st.ip[st.inst].lfo;
        uint8_t c0 = st.lfo_cfg[st.inst][lfo_sub * 2], c1 = st.lfo_cfg[st.inst][lfo_sub * 2 + 1];
        int lock_d = 0;
        int sh = (lfo_sub && !pt_held) ? lp[0] : pat_shown(PG_LFO, 0, lp[0], &lock_d);
        int pol = lfo_cfg_pol(c0), slew = lfo_cfg_slew(c1);
        f32 ph_off = (f32)lfo_cfg_phase(c0, c1) * (1.0f / 24.0f);
        f32 sk = slew ? 1.0f - (f32)slew * 0.0072f : 1.0f;
        f32 xy[48], prev = 0.0f;
        int n = 23, k;
        g_line(x0, ym, x1, ym, 1.0f, 0.22f);
        for (k = 0; k < n; k++) {
            f32 t = (f32)k / (f32)(n - 1);
            f32 raw = lfo_wave_val(sh, pol, t + ph_off);
            prev = k == 0 ? raw : prev + (raw - prev) * sk;
            xy[k * 2] = x0 + t * w;
            xy[k * 2 + 1] = ym - prev * 8.5f;
        }
        g_poly(xy, n, 0, 1.4f, 0.85f);
        {
            f32 p = vis.lfo_ph[lfo_sub];
            f32 dot_y = ym - lfo_wave_val(sh, pol, p) * 8.5f;
            g_disc(x0 + fractf(p - ph_off) * w, dot_y, 2.1f, 1.0f);
        }
    }
    g_dim(1.0f);
}

/* ELEKTRIK URCHIN Option 1 Split Matrix FM Edit Page (FM 1: HARM/MIX/MOD/DETN, FM 2: SNAP/RATIO/TONE/RES) */
static SMALL void draw_urch_op(f32 x, f32 y, f32 bw, f32 bh, const char *num, int is_car)
{
    if (is_car) {
        g_rect(x, y, bw, bh, 0.95f);
        g_mode(G_PAINT);
        fit_text(x + bw * 0.5f, y + 4.0f, num, 9.0f, bw - 4.0f, 0.0f);
        g_mode(G_MAX);
    } else {
        wlc_box(x, y, bw, bh, 1.4f, 0.85f);
        fit_text(x + bw * 0.5f, y + 4.0f, num, 9.0f, bw - 4.0f, 0.95f);
    }
}

static SMALL void draw_bush_knob(int col, const char *lbl, const char *val, f32 fr,
                                 int bipolar, int nticks, f32 mod_d);

static SMALL void draw_urchin_fm_page(void)
{
    static const char *const N1[4] = {"HARM", "MOD", "SNAP", "TONE"};
    static const char *const N2[4] = {"MIX", "DETN", "RATIO", "RES"};
    static const char *const RAT_LBL[9] = {"1:2:4", "0.5:2", "MIN7", "1:2:3", "1:2:2", "3:7:1", "1.4:3.5", "COMB", "4X UN"};
    uint8_t fp[5];
    int preset = st.ip[7].algo < NALGO ? st.ip[7].algo : 0;
    int algo_id = urchin_algo_get();             /* 1..8 live 4-Op topology */
    int is_init = urchin_is_init();
    const uint8_t *kn = KNOBS_NOW(7);
    const char *badge = urch_fm_page == 1 ? "FM 1" : "FM 2";
    char hdr[28], albl[12];
    f32 bw_pill = g_text_w(badge, 8.5f) + 10.0f;
    f32 xy_pos;
    int i;

    urchin_fm_get(fp);
    if (is_init) {
        put_s(hdr, "INIT SINE");
    } else {
        hdr[0] = '0';
        hdr[1] = (char)('1' + preset);
        hdr[2] = ' ';
        put_s(hdr + 3, inst_urchin.algo[preset]);
    }
    put_i(put_s(albl, "ALGO "), algo_id);

    g_mode(G_MAX);
    g_dim(1.0f);

    /* Header: Solid inverted pill = SELECT encoder target (Preset on FM 1; plain context on FM 2).
     * Both [FM 1] and [FM 2] page badges stay outlined so only ONE solid pill exists per screen. */
    if (urch_fm_page == 1) {
        f32 pw = minf(g_text_w(hdr, 14.5f) + 14.0f, 166.0f);
        g_rect(10.0f, 7.0f, pw, 22.0f, 0.94f);
        g_mode(G_PAINT);
        fit_text(10.0f + pw * 0.5f, 11.0f, hdr, 14.5f, pw - 8.0f, 0.0f);
        g_mode(G_MAX);
    } else {
        if (g_text_w(hdr, 15.5f) > 162.0f)
            fit_text(91.0f, 10.0f, hdr, 15.5f, 162.0f, 0.78f);
        else
            g_text(10.0f, 10.0f, hdr, 15.5f, 2.1f, 0.78f, 0);
    }
    wlc_box(228.0f - bw_pill, 9.0f, bw_pill, 14.0f, 1.2f, 0.80f);
    g_text(228.0f - bw_pill * 0.5f, 12.0f, badge, 8.5f, 1.2f, 0.92f, 1);
    for (i = 0; i < 5; i++)
        g_disc(224.0f - (f32)(4 - i) * 9.0f, 30.0f, i == (int)urch_fm_page - 1 ? 2.5f : 1.4f,
               i == (int)urch_fm_page - 1 ? 1.0f : 0.35f);
    g_line(12.0f, 36.0f, 228.0f, 36.0f, 1.0f, 0.18f);

    /* Left half (x=10..104): Dynamic 4-Op FM Topology Diagram for ALL 8 Algorithms (1..8) */
    {
        f32 bw = 24.0f, bh = 18.0f;
        f32 x4 = 24.0f, y4 = 56.0f, x3 = 66.0f, y3 = 82.0f;
        f32 x2 = 24.0f, y2 = 114.0f, x1 = 66.0f, y1 = 114.0f;
        int c1 = 1, c2 = 0, c3 = 0, c4 = 0;

        if (algo_id == 1) { c2 = 1; }
        else if (algo_id == 3) { y3 = 56.0f; }
        else if (algo_id == 4) { c2 = 1; y3 = 56.0f; }
        else if (algo_id == 5) {
            c2 = 1; c3 = 1; bw = 20.0f;
            x4 = 45.0f; y4 = 54.0f; x3 = 12.0f; y3 = 114.0f; x2 = 45.0f; y2 = 114.0f; x1 = 78.0f; y1 = 114.0f;
        } else if (algo_id == 6) { y3 = 56.0f; }
        else if (algo_id == 7) { y3 = 82.0f; }
        else if (algo_id == 8) {
            c2 = 1; c3 = 1; c4 = 1; bw = 18.0f;
            x4 = 12.0f; y4 = 96.0f; x3 = 34.0f; y3 = 96.0f; x2 = 56.0f; y2 = 96.0f; x1 = 78.0f; y1 = 96.0f;
        }

        /* Op4 FIR feedback loop */
        g_line(x4 + bw * 0.5f, y4, x4 + bw * 0.5f, y4 - 8.0f, 1.2f, 0.72f);
        g_line(x4 + bw * 0.5f, y4 - 8.0f, x4 - 7.0f, y4 - 8.0f, 1.2f, 0.72f);
        g_line(x4 - 7.0f, y4 - 8.0f, x4 - 7.0f, y4 + bh * 0.5f, 1.2f, 0.72f);
        g_line(x4 - 7.0f, y4 + bh * 0.5f, x4, y4 + bh * 0.5f, 1.2f, 0.72f);

        draw_urch_op(x4, y4, bw, bh, "4", c4);
        draw_urch_op(x3, y3, bw, bh, "3", c3);
        draw_urch_op(x2, y2, bw, bh, "2", c2);
        draw_urch_op(x1, y1, bw, bh, "1", c1);

        if (algo_id == 1) {
            g_line(x4 + 12.0f, y4 + bh, x2 + 12.0f, y2, 1.4f, 0.88f);
            g_line(x4 + bw, y4 + 9.0f, x3 + 12.0f, y4 + 9.0f, 1.3f, 0.78f);
            g_line(x3 + 12.0f, y4 + 9.0f, x3 + 12.0f, y3, 1.3f, 0.78f);
            g_line(x3 + 12.0f, y3 + bh, x1 + 12.0f, y1, 1.4f, 0.88f);
            g_line(x2 + 12.0f, y2 + bh, x2 + 12.0f, y2 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x1 + 12.0f, y1 + bh, x1 + 12.0f, y1 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x2 + 12.0f, y2 + bh + 10.0f, x1 + 12.0f, y2 + bh + 10.0f, 1.3f, 0.65f);
        } else if (algo_id == 2) {
            g_line(x4 + bw, y4 + 9.0f, x3 + 12.0f, y4 + 9.0f, 1.4f, 0.88f);
            g_line(x3 + 12.0f, y4 + 9.0f, x3 + 12.0f, y3, 1.4f, 0.88f);
            g_line(x3, y3 + 9.0f, x2 + 12.0f, y3 + 9.0f, 1.4f, 0.88f);
            g_line(x2 + 12.0f, y3 + 9.0f, x2 + 12.0f, y2, 1.4f, 0.88f);
            g_line(x2 + bw, y2 + 9.0f, x1, y1 + 9.0f, 1.4f, 0.88f);
            g_line(x1 + 12.0f, y1 + bh, x1 + 12.0f, y1 + bh + 10.0f, 1.3f, 0.65f);
        } else if (algo_id == 3) {
            g_line(x4 + 12.0f, y4 + bh, x4 + 12.0f, 92.0f, 1.4f, 0.88f);
            g_line(x3 + 12.0f, y3 + bh, x3 + 12.0f, 92.0f, 1.4f, 0.88f);
            g_line(x4 + 12.0f, 92.0f, x3 + 12.0f, 92.0f, 1.4f, 0.88f);
            g_line(x2 + 12.0f, 92.0f, x2 + 12.0f, y2, 1.4f, 0.88f);
            g_line(x2 + bw, y2 + 9.0f, x1, y1 + 9.0f, 1.4f, 0.88f);
            g_line(x1 + 12.0f, y1 + bh, x1 + 12.0f, y1 + bh + 10.0f, 1.3f, 0.65f);
        } else if (algo_id == 4) {
            g_line(x4 + 12.0f, y4 + bh, x2 + 12.0f, y2, 1.4f, 0.88f);
            g_line(x3 + 12.0f, y3 + bh, x1 + 12.0f, y1, 1.4f, 0.88f);
            g_line(x2 + 12.0f, y2 + bh, x2 + 12.0f, y2 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x1 + 12.0f, y1 + bh, x1 + 12.0f, y1 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x2 + 12.0f, y2 + bh + 10.0f, x1 + 12.0f, y2 + bh + 10.0f, 1.3f, 0.65f);
        } else if (algo_id == 5) {
            f32 bus_y = 92.0f;
            g_line(x4 + bw * 0.5f, y4 + bh, x4 + bw * 0.5f, bus_y, 1.4f, 0.88f);
            g_line(x3 + bw * 0.5f, bus_y, x1 + bw * 0.5f, bus_y, 1.4f, 0.88f);
            g_line(x3 + bw * 0.5f, bus_y, x3 + bw * 0.5f, y3, 1.4f, 0.88f);
            g_line(x2 + bw * 0.5f, bus_y, x2 + bw * 0.5f, y2, 1.4f, 0.88f);
            g_line(x1 + bw * 0.5f, bus_y, x1 + bw * 0.5f, y1, 1.4f, 0.88f);
            g_line(x3 + bw * 0.5f, y3 + bh, x3 + bw * 0.5f, y3 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x2 + bw * 0.5f, y2 + bh, x2 + bw * 0.5f, y2 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x1 + bw * 0.5f, y1 + bh, x1 + bw * 0.5f, y1 + bh + 10.0f, 1.3f, 0.65f);
            g_line(x3 + bw * 0.5f, y3 + bh + 10.0f, x1 + bw * 0.5f, y3 + bh + 10.0f, 1.3f, 0.65f);
        } else if (algo_id == 6) {
            /* Cross-FB ring matrix: 4->3, 3<->2, 2->1, 4->2 */
            g_line(x4 + bw, y4 + 9.0f, x3, y3 + 9.0f, 1.4f, 0.88f);
            g_line(x4 + 12.0f, y4 + bh, x2 + 12.0f, y2, 1.3f, 0.78f);
            g_line(x3 + 12.0f, y3 + bh, x2 + bw, y2 + 4.0f, 1.4f, 0.88f);
            g_line(x2 + bw, y2 + 12.0f, x1, y1 + 12.0f, 1.4f, 0.88f);
            g_line(x1 + 12.0f, y1 + bh, x1 + 12.0f, y1 + bh + 10.0f, 1.3f, 0.65f);
        } else if (algo_id == 7) {
            /* Comb Exciter: 4->3->1 + 2->1 + COMB tag */
            g_line(x4 + bw, y4 + 9.0f, x3 + 12.0f, y4 + 9.0f, 1.4f, 0.88f);
            g_line(x3 + 12.0f, y4 + 9.0f, x3 + 12.0f, y3, 1.4f, 0.88f);
            g_line(x3 + 12.0f, y3 + bh, x1 + 12.0f, y1, 1.4f, 0.88f);
            g_line(x2 + bw, y2 + 9.0f, x1, y1 + 9.0f, 1.4f, 0.88f);
            g_line(x1 + 12.0f, y1 + bh, x1 + 12.0f, y1 + bh + 10.0f, 1.3f, 0.65f);
            g_text(22.0f, 144.0f, "COMB", 7.5f, 1.0f, 0.65f, 0);
        } else {
            /* ALGO 8: 4-Carrier Unison Swarm */
            g_line(x4 + 9.0f, y4 + bh, x4 + 9.0f, y4 + bh + 14.0f, 1.3f, 0.68f);
            g_line(x3 + 9.0f, y3 + bh, x3 + 9.0f, y3 + bh + 14.0f, 1.3f, 0.68f);
            g_line(x2 + 9.0f, y2 + bh, x2 + 9.0f, y2 + bh + 14.0f, 1.3f, 0.68f);
            g_line(x1 + 9.0f, y1 + bh, x1 + 9.0f, y1 + bh + 14.0f, 1.3f, 0.68f);
            g_line(x4 + 9.0f, y4 + bh + 14.0f, x1 + 9.0f, y4 + bh + 14.0f, 1.3f, 0.68f);
            g_text(54.0f, 64.0f, "4X UNI", 8.0f, 1.0f, 0.70f, 1);
        }
    }

    /* Right half (x=114..228): Live FM Oscilloscope + X/Y MIX Bar */
    g_line(106.0f, 44.0f, 106.0f, 156.0f, 1.0f, 0.16f);
    if (urch_fm_page == 2) {
        /* Highlighted ALGO pill = SELECT encoder target on FM 2 */
        f32 aw = g_text_w(albl, 9.0f) + 12.0f;
        g_rect(114.0f, 40.0f, aw, 14.0f, 0.95f);
        g_mode(G_PAINT);
        g_text(114.0f + aw * 0.5f, 43.0f, albl, 9.0f, 1.3f, 0.0f, 1);
        g_mode(G_MAX);
    } else {
        g_text(114.0f, 43.0f, albl, 8.5f, 1.15f, 0.55f, 0);
    }
    g_text(228.0f, 43.0f, is_init ? "1:1:1" : RAT_LBL[preset], 8.5f, 1.15f, 0.65f, 2);
    {
        f32 x0 = 114.0f, y0 = 58.0f, w = 114.0f, h = 82.0f, cy = y0 + h * 0.5f;
        f32 pts[2 * 49];
        f32 mod_d = 0.12f + 0.58f * ((f32)kn[1] * 0.01f);
        f32 hm = ((f32)fp[0] - 50.0f) * 0.02f;
        g_line(x0, cy, x0 + w, cy, 1.0f, 0.16f);
        for (i = 0; i <= 48; i++) {
            f32 u = (f32)i / 48.0f;
            f32 sc_v = vis.scope[(i * (SCOPE_N - 1)) / 48];
            f32 synth_v = 0.72f * sin_turns(u + mod_d * sin_turns(u * (1.0f + (f32)kn[0] * 0.04f)))
                        + 0.24f * hm * sin_turns(u * 3.0f);
            f32 val = vis.level > 0.02f ? clampf(sc_v * 1.45f, -1.0f, 1.0f) : clampf(synth_v, -1.0f, 1.0f);
            pts[2 * i] = x0 + u * w;
            pts[2 * i + 1] = cy - val * (h * 0.44f);
        }
        g_mode(G_ADD); g_poly(pts, 49, 0, 3.2f, 0.25f); g_mode(G_MAX);
        g_poly(pts, 49, 0, 1.6f, 0.98f);
        /* Exact symmetric X — Y bar bound 1:1 to MIX (fp[2]: 0=left, 50=center, 100=right) */
        xy_pos = sat((f32)fp[2] * 0.01f);
        g_text(x0, y0 + h + 4.0f, "X", 8.5f, 1.1f, urch_fm_page == 2 ? 1.0f : 0.58f, 0);
        g_text(x0 + w, y0 + h + 4.0f, "Y", 8.5f, 1.1f, urch_fm_page == 2 ? 1.0f : 0.58f, 2);
        g_line(x0 + 12.0f, y0 + h + 8.0f, x0 + w - 12.0f, y0 + h + 8.0f, 1.4f, urch_fm_page == 2 ? 0.36f : 0.22f);
        {
            f32 px = lerpf(x0 + 12.0f, x0 + w - 12.0f, xy_pos);
            g_line(px - 6.0f, y0 + h + 8.0f, px + 6.0f, y0 + h + 8.0f,
                   urch_fm_page == 2 ? 3.8f : 2.8f, urch_fm_page == 2 ? 1.0f : 0.78f);
        }
    }

    /* Unified BOB OS horizontal knob row with true bipolar center-origin fill for HARM/TONE/DETN */
    g_line(12.0f, 166.0f, 228.0f, 166.0f, 1.0f, 0.20f);
    for (i = 0; i < 4; i++) {
        char vb[12];
        int v, bip = 0;
        if (urch_fm_page == 1) {
            if (i == 0) { v = (int)fp[0] - 50; bip = 1; }      /* HARM */
            else if (i == 1) v = kn[1];                        /* MOD */
            else if (i == 2) v = fp[1];                        /* SNAP */
            else { v = (int)kn[2] - 50; bip = 1; }             /* TONE */
        } else {
            if (i == 0) v = fp[2];                             /* MIX */
            else if (i == 1) { v = (int)fp[3] - 50; bip = 1; } /* DETN */
            else if (i == 2) v = kn[0];                        /* RATIO */
            else v = fp[4];                                    /* RES */
        }
        if (bip && v > 0) { vb[0] = '+'; put_i(vb + 1, v); }
        else put_i(vb, v);
        draw_bush_knob(i, urch_fm_page == 1 ? N1[i] : N2[i], vb,
                       bip ? (f32)(v + 50) * 0.01f : (f32)v * 0.01f, bip, 0, 0.0f);
    }
}

/* ---- BUSH × SHRUB V2.33 23-screen golden-amber UI grammar -------------------------------- */
static SMALL char *put_bush_signed(char *d, int v, const char *suf)
{
    if (v > 0) {
        *d++ = '+';
        d = put_i(d, v);
    } else {
        d = put_i(d, v);
    }
    return suf ? put_s(d, suf) : d;
}

static SMALL void fmt_bush_pan(char *d, int pan)
{
    if (pan == 0) put_s(d, "C");
    else if (pan < 0) put_s(put_i(d, -pan), "L");
    else put_s(put_i(d, pan), "R");
}

static SMALL void fmt_bush_hz(char *d, int cut_pct)
{
    f32 hz = 20.0f * exp2fx(sat((f32)cut_pct * 0.01f) * 9.9658f);
    if (hz >= 1000.0f) {
        int t10 = (int)(hz * 0.01f + 0.5f);
        char *p = put_i(d, t10 / 10);
        *p++ = '.';
        *p++ = (char)('0' + (t10 % 10));
        put_s(p, "K");
    } else {
        put_s(put_i(d, (int)(hz + 0.5f)), "HZ");
    }
}

static SMALL void fmt_bush_env_ms(char *d, int pct, int is_hold)
{
    f32 s;
    if (is_hold && pct == 0) { put_s(d, "0 MS"); return; }
    s = is_hold ? (0.002f * exp2fx((f32)pct * 0.11f))
                : (0.0005f * exp2fx((f32)pct * 0.142f));
    if (s < 0.010f) {
        int m10 = (int)(s * 10000.0f + 0.5f);
        char *p = put_i(d, m10 / 10);
        *p++ = '.';
        *p++ = (char)('0' + (m10 % 10));
        put_s(p, "MS");
    } else if (s < 1.0f) {
        put_s(put_i(d, (int)(s * 1000.0f + 0.5f)), "MS");
    } else {
        int s10 = (int)(s * 10.0f + 0.5f);
        char *p = put_i(d, s10 / 10);
        *p++ = '.';
        *p++ = (char)('0' + (s10 % 10));
        put_s(p, "S");
    }
}

static SMALL void fmt_bush_lfo_hz(char *d, int pct)
{
    f32 hz = 0.05f * exp2fx(sat((f32)pct * 0.01f) * 8.9658f);
    if (hz < 10.0f) {
        int h100 = (int)(hz * 100.0f + 0.5f);
        char *p = put_i(d, h100 / 100);
        *p++ = '.';
        *p++ = (char)('0' + ((h100 / 10) % 10));
        *p++ = (char)('0' + (h100 % 10));
        put_s(p, "HZ");
    } else {
        int h10 = (int)(hz * 10.0f + 0.5f);
        char *p = put_i(d, h10 / 10);
        *p++ = '.';
        *p++ = (char)('0' + (h10 % 10));
        put_s(p, "HZ");
    }
}

/* Equal-gap boxless BOB OS pill-tab header + sub-page counter/dots */
static SMALL void draw_bush_pill_header(const char *title, const char *const *pills, int npills, int active, int dot, int ndots)
{
    int i;
    f32 tw[6], sum_w = 0.0f, gap, x;
    g_mode(G_MAX);
    g_dim(1.0f);
    g_text(10.0f, 5.0f, title, 19.5f, 2.7f, 1.0f, 0);
    if (ndots > 1) {
        char db[12];
        char *p = put_i(db, dot + 1);
        *p++ = '/';
        put_i(p, ndots);
        g_text(228.0f - (f32)ndots * 8.0f - 4.0f, 10.0f, db, 8.5f, 1.15f, 0.58f, 2);
        for (i = 0; i < ndots; i++) {
            f32 dx = 228.0f - (f32)(ndots - 1 - i) * 8.0f - 2.0f;
            g_disc(dx, 14.5f, i == dot ? 2.4f : 1.5f, i == dot ? 1.0f : 0.30f);
        }
    }
    g_line(12.0f, 48.0f, 228.0f, 48.0f, 1.0f, 0.18f);
    for (i = 0; i < npills; i++) {
        tw[i] = g_text_w(pills[i], 8.8f);
        sum_w += tw[i];
    }
    if (npills == 1) {
        g_text(12.0f, 34.5f, pills[0], 8.8f, 1.25f, 1.0f, 0);
        g_line(12.0f, 47.5f, 12.0f + tw[0] + 6.0f, 47.5f, 2.4f, 1.0f);
    } else if (npills == 2) {
        for (i = 0; i < 2; i++) {
            int act = (i == active);
            f32 lx = i == 0 ? 14.0f : 86.0f;
            g_text(lx, 34.5f, pills[i], 8.8f, 1.25f, act ? 1.0f : 0.42f, 0);
            if (act)
                g_line(lx - 2.0f, 47.5f, lx + tw[i] + 2.0f, 47.5f, 2.4f, 1.0f);
        }
    } else {
        gap = maxf(6.0f, (216.0f - sum_w) / (f32)(npills - 1));
        x = 12.0f;
        for (i = 0; i < npills; i++) {
            int act = (i == active);
            g_text(x, 34.5f, pills[i], 8.8f, 1.25f, act ? 1.0f : 0.42f, 0);
            if (act)
                g_line(x - 2.0f, 47.5f, x + tw[i] + 2.0f, 47.5f, 2.4f, 1.0f);
            x += tw[i] + gap;
        }
    }
    g_line(12.0f, 166.0f, 228.0f, 166.0f, 1.0f, 0.20f);
}

static SMALL void draw_bush_grid_bg(void)
{
    int i;
    for (i = 1; i < 6; i++)
        g_line(14.0f + (f32)i * 35.3f, 55.0f, 14.0f + (f32)i * 35.3f, 155.0f, 1.0f, 0.09f);
    for (i = 1; i < 4; i++)
        g_line(14.0f, 55.0f + (f32)i * 25.0f, 226.0f, 55.0f + (f32)i * 25.0f, 1.0f, 0.09f);
}

/* Horizontal BOB OS knob column with bipolar support, blank slots, and live mod excursion tick! */
static SMALL void draw_bush_knob(int col, const char *lbl, const char *val, f32 fr,
                                 int bipolar, int nticks, f32 mod_d)
{
    f32 cx = 30.0f + (f32)col * 60.0f;
    f32 x0 = cx - 22.0f, x1 = cx + 22.0f, w = 44.0f;
    f32 tx;
    int act = (col == active_col);
    if (!lbl) {
        g_line(cx - 8.0f, 197.0f, cx + 8.0f, 197.0f, 1.0f, 0.14f);
        return;
    }
    fr = clampf(fr, 0.0f, 1.0f);
    tx = x0 + fr * w;
    fit_text(cx, 175.0f, val, 12.8f, 54.0f, act ? 1.0f : 0.78f);
    g_line(x0, 197.0f, x1, 197.0f, 1.4f, 0.24f);
    if (nticks > 1 && nticks <= 10) {
        int t;
        for (t = 0; t < nticks; t++) {
            f32 kx = x0 + ((f32)t / (f32)(nticks - 1)) * w;
            g_line(kx, 194.0f, kx, 200.0f, 1.0f, 0.30f);
        }
    } else if (bipolar) {
        g_line(cx, 193.0f, cx, 201.0f, 1.1f, 0.42f);
    }
    if (bipolar)
        g_line(cx, 197.0f, tx, 197.0f, 3.0f, act ? 0.95f : 0.65f);
    else if (nticks <= 1)
        g_line(x0, 197.0f, tx, 197.0f, 3.0f, act ? 0.95f : 0.65f);
    g_line(tx, 191.5f, tx, 202.5f, 2.6f, act ? 1.0f : 0.80f);
    if (absf(mod_d) > 0.004f) {
        f32 mx = x0 + clampf(fr + mod_d, 0.0f, 1.0f) * w;
        g_line(tx, 190.0f, mx, 190.0f, 1.4f, 0.88f);
        g_disc(mx, 190.0f, 1.9f, 1.0f);
    }
    fit_text(cx, 211.0f, lbl, 8.5f, 54.0f, act ? 0.95f : 0.56f);
    g_line(cx - 7.0f, 229.0f, cx + 7.0f, 229.0f, 2.0f, act ? 1.0f : 0.24f);
}

/* True SHRUB edge-to-edge 3D isometric wavetable stack + occluded active WT POS crest */
static SMALL void draw_bush_3d_wt(const BushOsc *o, f32 mod_pos, f32 mod_warp, int dim_off)
{
    const int NS = 15;
    const int NP = 64;
    f32 y_occ[FB_W];
    f32 pos_eff = clampf((f32)o->pos * 0.01f + mod_pos, 0.0f, 1.0f);
    f32 wa_eff = clampf((f32)o->warp_amt * 0.01f + mod_warp, 0.0f, 1.0f);
    f32 amp_sc = dim_off ? 0.55f : (0.50f + 0.50f * sat((f32)o->level * 0.01f));
    int wm = o->warp_mode < 18 ? o->warp_mode : 0;
    int bank = o->bank < NALGO ? o->bank : 0;
    int act_between = iclamp((int)(pos_eff * (f32)(NS - 1)), 0, NS - 1);
    int x, s, i;
    char cnt[16];
    int p55 = 1 + (int)(pos_eff * 54.0f + 0.5f);

    for (x = 0; x < FB_W; x++)
        y_occ[x] = 165.0f;
    g_mode(G_MAX);
    g_dim(dim_off ? 0.35f : 1.0f);

    for (s = 0; s < NS; s++) {
        f32 d = (f32)s / (f32)(NS - 1);          /* 0 = front, 1 = back */
        f32 x0 = lerpf(14.0f, 54.0f, d);
        f32 ws = lerpf(188.0f, 152.0f, d);
        f32 yb = lerpf(142.0f, 76.0f, d);
        f32 amp = lerpf(17.5f, 12.0f, d) * amp_sc;
        f32 a_bg = lerpf(0.50f, 0.18f, d);
        f32 px0 = x0, py0 = yb;

        for (i = 0; i <= NP; i++) {
            f32 u = (f32)i * (1.0f / (f32)NP);
            f32 wv = bush_wt_ui_sample(bank, u, d, wm, wa_eff);
            f32 px = x0 + u * ws;
            f32 py = clampf(yb - wv * amp, 53.0f, 158.0f);
            int ix = iclamp((int)(px + 0.5f), 0, FB_W - 1);
            if (i > 0) {
                int ix0 = iclamp((int)(px0 + 0.5f), 0, FB_W - 1);
                if (py <= y_occ[ix] + 0.5f || py0 <= y_occ[ix0] + 0.5f)
                    g_line(px0, minf(py0, y_occ[ix0]), px, minf(py, y_occ[ix]), 0.95f, a_bg);
            }
            px0 = px;
            py0 = py;
        }
        /* Draw active WT POS slice right behind foreground slice act_between, then update occlusion */
        if (s == act_between) {
            f32 da = pos_eff;
            f32 ax0 = lerpf(14.0f, 54.0f, da);
            f32 aws = lerpf(188.0f, 152.0f, da);
            f32 ayb = lerpf(142.0f, 76.0f, da);
            f32 aamp = lerpf(18.5f, 13.0f, da) * amp_sc;
            f32 apx0 = ax0, apy0 = ayb;
            for (i = 0; i <= NP; i++) {
                f32 u = (f32)i * (1.0f / (f32)NP);
                f32 wv = bush_wt_ui_sample(bank, u, pos_eff, wm, wa_eff);
                f32 px = ax0 + u * aws;
                f32 py = clampf(ayb - wv * aamp, 52.0f, 158.0f);
                int ix = iclamp((int)(px + 0.5f), 0, FB_W - 1);
                if (i > 0) {
                    int ix0 = iclamp((int)(apx0 + 0.5f), 0, FB_W - 1);
                    /* Continuous dim spine keeps occluded high-freq peaks visually connected */
                    g_line(apx0, apy0, px, py, 1.1f, 0.30f);
                    if (py <= y_occ[ix] + 0.6f || apy0 <= y_occ[ix0] + 0.6f) {
                        f32 cy0 = minf(apy0, y_occ[ix0]), cy1 = minf(py, y_occ[ix]);
                        g_mode(G_ADD);
                        g_line(apx0, cy0, px, cy1, 3.8f, 0.32f);
                        g_mode(G_MAX);
                        g_line(apx0, cy0, px, cy1, 2.15f, 1.0f);
                    }
                }
                apx0 = px;
                apy0 = py;
            }
            /* Active slice occludes slices behind it */
            apx0 = ax0;
            apy0 = ayb;
            for (i = 0; i <= NP; i++) {
                f32 u = (f32)i * (1.0f / (f32)NP);
                f32 wv = bush_wt_ui_sample(bank, u, pos_eff, wm, wa_eff);
                f32 px = ax0 + u * aws;
                f32 py = clampf(ayb - wv * aamp, 52.0f, 158.0f);
                if (i > 0) {
                    int x_lo = iclamp((int)apx0, 0, FB_W - 1), x_hi = iclamp((int)px, 0, FB_W - 1), k;
                    for (k = x_lo; k <= x_hi; k++) {
                        f32 t = x_hi > x_lo ? (f32)(k - x_lo) / (f32)(x_hi - x_lo) : 0.0f;
                        f32 yk = lerpf(apy0, py, t);
                        if (yk < y_occ[k]) y_occ[k] = yk;
                    }
                }
                apx0 = px;
                apy0 = py;
            }
        }
        /* Update painter's horizon from slice s */
        px0 = x0;
        py0 = yb;
        for (i = 0; i <= NP; i++) {
            f32 u = (f32)i * (1.0f / (f32)NP);
            f32 wv = bush_wt_ui_sample(bank, u, d, wm, wa_eff);
            f32 px = x0 + u * ws;
            f32 py = clampf(yb - wv * amp, 53.0f, 158.0f);
            if (i > 0) {
                int x_lo = iclamp((int)px0, 0, FB_W - 1), x_hi = iclamp((int)px, 0, FB_W - 1), k;
                for (k = x_lo; k <= x_hi; k++) {
                    f32 t = x_hi > x_lo ? (f32)(k - x_lo) / (f32)(x_hi - x_lo) : 0.0f;
                    f32 yk = lerpf(py0, py, t);
                    if (yk < y_occ[k]) y_occ[k] = yk;
                }
            }
            px0 = px;
            py0 = py;
        }
    }
    g_dim(1.0f);
    g_text(14.0f, 54.0f, insts[15]->algo[bank], 8.2f, 1.1f, dim_off ? 0.42f : 0.72f, 0);
    if (dim_off)
        g_text(226.0f, 54.0f, "GATED OFF", 8.0f, 1.1f, 0.55f, 2);
    else if (o->voices > 1) {
        char ub[12];
        put_s(put_i(ub, o->voices), "V UNI");
        g_text(226.0f, 54.0f, ub, 8.0f, 1.1f, 0.68f, 2);
    }
    g_mode(G_PAINT);
    g_rect(168.0f, 137.0f, 60.0f, 25.0f, 0.0f);
    g_mode(G_MAX);
    g_text(226.0f, 139.0f, BUSH_WARP_NAMES[wm], 8.2f, 1.1f, 0.82f, 2);
    put_s(put_i(cnt, p55), " / 55");
    g_text(226.0f, 151.0f, cnt, 8.2f, 1.1f, 0.70f, 2);
}

static SMALL void draw_bush_matrix_canvas(void)
{
    static const char *const KN0[4] = {"SLOT", "SOURCE", "DEST", "AMOUNT"};
    static const char *const KN1[4] = {"SLOT", "BIPOLAR", "CURVE", 0};
    static const char *const KN2[4] = {"SLOT", "AUX", "MODE", "AUX CRV"};
    const BushPatch *bp = bush_patch();
    int dot = bush_mat_dot % 3;
    int r, i;

    bush_mat_scroll_sync();
    for (r = 0; r < 4; r++) {
        int si = (int)bush_mat_top + r;
        const BushModSlot *ms = &bp->mat[si];
        f32 y = 57.0f + (f32)r * 25.5f;
        int act = (si == (int)bush_mat_slot);
        char row[32];
        f32 amt = clampf((f32)ms->amt * 0.01f, -1.0f, 1.0f);
        if (act)
            g_rect(10.0f, y - 2.5f, 212.0f, 20.0f, 0.16f);
        row[0] = (char)('1' + si);
        row[1] = ' ';
        put_s(put_s(put_s(row + 2, BUSH_SRC_NAMES[ms->src < BM_NSRC ? ms->src : 0]), " > "),
              BUSH_DST_NAMES[ms->dst < BM_NDST ? ms->dst : 0]);
        g_text(14.0f, y + 2.5f, row, 8.8f, 1.2f, act ? 1.0f : 0.66f, 0);
        g_line(162.0f, y + 7.5f, 218.0f, y + 7.5f, 1.4f, 0.25f);
        g_line(190.0f, y + 4.0f, 190.0f, y + 11.0f, 1.0f, 0.45f);
        g_line(190.0f, y + 7.5f, 190.0f + amt * 28.0f, y + 7.5f, 2.8f, act ? 1.0f : 0.72f);
    }
    /* 8-slot scrollbar indicator along x=226 */
    g_line(226.0f, 57.0f, 226.0f, 153.0f, 1.4f, 0.20f);
    {
        f32 sy = 57.0f + ((f32)bush_mat_top * (1.0f / 4.0f)) * 48.0f;
        g_line(226.0f, sy, 226.0f, sy + 48.0f, 2.6f, 0.78f);
    }
    {
        const BushModSlot *cur = &bp->mat[bush_mat_slot];
        for (i = 0; i < 4; i++) {
            char vb[16];
            const char *lbl = dot == 0 ? KN0[i] : dot == 1 ? KN1[i] : KN2[i];
            f32 fr = 0.0f;
            int bip = 0, nt = 0;
            if (!lbl) {
                draw_bush_knob(i, 0, "", 0.0f, 0, 0, 0.0f);
                continue;
            }
            if (i == 0) {
                put_i(vb, (int)bush_mat_slot + 1);
                fr = (f32)bush_mat_slot * (1.0f / 7.0f);
                nt = 8;
            } else if (dot == 0) {
                if (i == 1) { put_s(vb, BUSH_SRC_NAMES[cur->src % BM_NSRC]); fr = (f32)cur->src / (f32)(BM_NSRC - 1); }
                else if (i == 2) { put_s(vb, BUSH_DST_NAMES[cur->dst % BM_NDST]); fr = (f32)cur->dst / (f32)(BM_NDST - 1); }
                else { put_bush_signed(vb, cur->amt, "%"); fr = ((f32)cur->amt + 100.0f) * 0.005f; bip = 1; }
            } else if (dot == 1) {
                if (i == 1) { int bi = cur->flags_aux & 1; put_s(vb, bi ? "BI" : "UNI"); fr = (f32)bi; nt = 2; }
                else { put_bush_signed(vb, cur->curve, "%"); fr = ((f32)cur->curve + 100.0f) * 0.005f; bip = 1; }
            } else {
                if (i == 1) { int ax = (cur->flags_aux >> 2) & 0x3F; put_s(vb, BUSH_SRC_NAMES[ax % BM_NSRC]); fr = (f32)(ax % BM_NSRC) / (f32)(BM_NSRC - 1); }
                else if (i == 2) { int md = (cur->flags_aux >> 1) & 1; put_s(vb, md ? "X 1-AUX" : "X AUX"); fr = (f32)md; nt = 2; }
                else { put_bush_signed(vb, cur->aux_curve, "%"); fr = ((f32)cur->aux_curve + 100.0f) * 0.005f; bip = 1; }
            }
            draw_bush_knob(i, lbl, vb, fr, bip, nt, 0.0f);
        }
    }
}

static SMALL void draw_bush_edit_page(void)
{
    static const char *const EP[4] = {"OSC A", "OSC B", "SUB", "FILTER"};
    static const char *const ET[4] = {"OSC A", "OSC B", "SUB/NOISE", "FILTER"};
    const BushPatch *bp = bush_patch();
    f32 env_x[2], lfo_ph[2], mod_off[BM_NDST];
    int tab = iclamp((int)bush_edit_tab - 1, 0, 3), i;

    g_mode(G_MAX);
    g_dim(1.0f);
    g_origin(0.0f, 0.0f);
    bush_ui_telemetry(env_x, lfo_ph, mod_off);

    if (tab == 0 || tab == 1) {
        const BushOsc *o = &bp->osc[tab];
        int dot = bush_edit_dot[tab] & 3;
        f32 mp = tab == 0 ? mod_off[BM_DST_A_POS] : mod_off[BM_DST_B_POS];
        f32 mw = tab == 0 ? mod_off[BM_DST_A_WARP] : mod_off[BM_DST_B_WARP];
        draw_bush_3d_wt(o, mp, mw, tab == 1 && o->level == 0);
        draw_bush_pill_header(ET[tab], EP, 4, tab, dot, 4);
        for (i = 0; i < 4; i++) {
            char vb[16];
            const char *lbl = "";
            f32 fr = 0.0f, md = 0.0f;
            int bip = 0, nt = 0;
            if (dot == 0) {
                static const char *const KN[4] = {"WT POS", "WARP", "AMOUNT", "LEVEL"};
                lbl = KN[i];
                if (i == 0) { put_i(vb, 1 + (o->pos * 54) / 100); fr = (f32)o->pos * 0.01f; md = mp; }
                else if (i == 1) { put_s(vb, BUSH_WARP_NAMES[o->warp_mode % 18]); fr = (f32)o->warp_mode * (1.0f / 17.0f); }
                else if (i == 2) { put_s(put_i(vb, o->warp_amt), "%"); fr = (f32)o->warp_amt * 0.01f; md = mw; }
                else { put_s(put_i(vb, o->level), "%"); fr = (f32)o->level * 0.01f; md = tab == 0 ? mod_off[BM_DST_A_LVL] : mod_off[BM_DST_B_LVL]; }
            } else if (dot == 1) {
                static const char *const KN[4] = {"VOICES", "DETUNE", "BLEND", "WIDTH"};
                lbl = KN[i];
                if (i == 0) { put_i(vb, o->voices); fr = (f32)(o->voices - 1) * (1.0f / 7.0f); nt = 8; }
                else if (i == 1) { put_s(put_i(vb, o->detune), "%"); fr = (f32)o->detune * 0.01f; }
                else if (i == 2) { put_s(put_i(vb, o->blend), "%"); fr = (f32)o->blend * 0.01f; }
                else { put_bush_signed(vb, o->width, "%"); fr = ((f32)o->width + 100.0f) * 0.005f; bip = 1; }
            } else if (dot == 2) {
                static const char *const KN[4] = {"OCTAVE", "SEMI", "FINE", "RANGE"};
                lbl = KN[i];
                if (i == 0) { put_bush_signed(vb, o->oct, 0); fr = ((f32)o->oct + 4.0f) * (1.0f / 8.0f); bip = 1; nt = 9; }
                else if (i == 1) { put_bush_signed(vb, o->semi, "ST"); fr = ((f32)o->semi + 12.0f) * (1.0f / 24.0f); bip = 1; }
                else if (i == 2) { put_bush_signed(vb, o->fine, "C"); fr = ((f32)o->fine + 100.0f) * 0.005f; bip = 1; }
                else { put_s(put_i(vb, o->range), "ST"); fr = (f32)o->range * (1.0f / 48.0f); }
            } else {
                static const char *const KN[4] = {"PAN", "PHASE", "RANDOM", 0};
                lbl = KN[i];
                if (i == 0) { fmt_bush_pan(vb, o->pan); fr = ((f32)o->pan + 50.0f) * 0.01f; bip = 1; md = tab == 0 ? mod_off[BM_DST_A_PAN] : mod_off[BM_DST_B_PAN]; }
                else if (i == 1) {
                    if (o->phase > 100) put_s(vb, "MEM");
                    else put_s(put_i(vb, (o->phase * 360) / 100), "DG");
                    fr = minf(1.0f, (f32)o->phase * 0.01f);
                } else if (i == 2) { put_s(put_i(vb, o->rand_ph), "%"); fr = (f32)o->rand_ph * 0.01f; }
                else vb[0] = 0;
            }
            draw_bush_knob(i, lbl, vb, fr, bip, nt, md);
        }
    } else if (tab == 2) {
        int dot = bush_edit_dot[2] & 1;
        f32 pts[2 * 65];
        draw_bush_grid_bg();
        if (dot == 0) {
            int sh = bp->sub_shape % 6;
            f32 sc = 0.25f + 0.75f * sat((f32)bp->sub_lvl * 0.01f);
            g_text(14.0f, 54.0f, BUSH_SUB_NAMES[sh], 8.5f, 1.15f, 0.78f, 0);
            for (i = 0; i <= 64; i++) {
                f32 u = (f32)i * (1.0f / 64.0f);
                f32 ph = fractf(u * 2.0f);
                f32 w = 0.0f;
                if (sh == 0) w = sin_turns(ph);
                else if (sh == 1) w = 1.0f - 4.0f * absf(fractf(ph + 0.25f) - 0.5f);
                else if (sh == 2) w = ph < 0.5f ? 0.85f : -0.85f;
                else if (sh == 3) w = 1.0f - 2.0f * ph;
                else if (sh == 4) w = clampf(sin_turns(ph) * 2.4f, -0.88f, 0.88f);
                else w = ph < 0.25f ? 0.90f : -0.55f;
                pts[2 * i] = 14.0f + u * 212.0f;
                pts[2 * i + 1] = 107.0f - w * 38.0f * sc;
            }
        } else {
            int nt_id = bp->noise_col % 7;
            f32 sc = 0.25f + 0.75f * sat((f32)bp->noise_lvl * 0.01f);
            int step_div = 1 + (100 - (int)bp->noise_pitch) / 16;
            g_text(14.0f, 54.0f, BUSH_NOISE_NAMES[nt_id], 8.5f, 1.15f, 0.78f, 0);
            for (i = 0; i <= 64; i++) {
                int qi = (nt_id == 4 || nt_id == 6) ? (i / step_div) * step_div : i;
                uint32_t h = (uint32_t)(qi * 2654435761u + (uint32_t)(nt_id * 97));
                f32 w = ((f32)((int)((h >> 16) & 255) - 128)) * (1.0f / 128.0f);
                if (nt_id == 2 && i > 0)
                    w = clampf(((107.0f - pts[2 * (i - 1) + 1]) / maxf(38.0f * sc, 1.0f)) * 0.72f + w * 0.45f, -1.0f, 1.0f);
                pts[2 * i] = 14.0f + ((f32)i * (1.0f / 64.0f)) * 212.0f;
                pts[2 * i + 1] = 107.0f - w * 38.0f * sc;
            }
        }
        g_mode(G_ADD); g_poly(pts, 65, 0, 3.6f, 0.26f); g_mode(G_MAX);
        g_poly(pts, 65, 0, 1.8f, 0.98f);
        draw_bush_pill_header(ET[2], EP, 4, 2, dot, 2);
        for (i = 0; i < 4; i++) {
            char vb[16];
            if (dot == 0) {
                static const char *const KN[4] = {"SHAPE", "OCTAVE", "SUB BUS", "LEVEL"};
                if (i == 0) { put_s(vb, BUSH_SUB_NAMES[bp->sub_shape % 6]); draw_bush_knob(i, KN[i], vb, (f32)(bp->sub_shape % 6) * 0.2f, 0, 6, 0.0f); }
                else if (i == 1) { put_bush_signed(vb, bp->sub_oct, 0); draw_bush_knob(i, KN[i], vb, ((f32)bp->sub_oct + 4.0f) * 0.125f, 1, 9, 0.0f); }
                else if (i == 2) { put_s(vb, BUSH_SUB_BUS[bp->sub_bus % 3]); draw_bush_knob(i, KN[i], vb, (f32)(bp->sub_bus % 3) * 0.5f, 0, 3, 0.0f); }
                else { put_s(put_i(vb, bp->sub_lvl), "%"); draw_bush_knob(i, KN[i], vb, (f32)bp->sub_lvl * 0.01f, 0, 0, mod_off[BM_DST_SUB_LVL]); }
            } else {
                static const char *const KN[4] = {"COLOR", "PITCH", "LEVEL", 0};
                if (i == 0) { put_s(vb, BUSH_NOISE_NAMES[bp->noise_col % 7]); draw_bush_knob(i, KN[i], vb, (f32)(bp->noise_col % 7) * (1.0f / 6.0f), 0, 7, 0.0f); }
                else if (i == 1) { put_s(put_i(vb, bp->noise_pitch), "%"); draw_bush_knob(i, KN[i], vb, (f32)bp->noise_pitch * 0.01f, 0, 0, 0.0f); }
                else if (i == 2) { put_s(put_i(vb, bp->noise_lvl), "%"); draw_bush_knob(i, KN[i], vb, (f32)bp->noise_lvl * 0.01f, 0, 0, mod_off[BM_DST_NOISE_LVL]); }
                else draw_bush_knob(i, 0, "", 0.0f, 0, 0, 0.0f);
            }
        }
    } else {
        int dot = bush_edit_dot[3] & 3;
        int ft = bp->flt_type % 14;
        f32 cf = clampf((f32)bp->flt_cut * 0.01f + mod_off[BM_DST_CUTOFF], 0.0f, 1.0f);
        f32 rf = clampf((f32)bp->flt_res * 0.01f + mod_off[BM_DST_RES], 0.0f, 1.0f);
        f32 mf = sat((f32)bp->flt_morph * 0.01f);
        f32 mixf = sat((f32)bp->flt_mix * 0.01f);
        f32 pts[2 * 65];
        draw_bush_grid_bg();
        g_text(14.0f, 54.0f, BUSH_FLT_NAMES[ft], 8.5f, 1.15f, 0.78f, 0);
        for (i = 0; i <= 64; i++) {
            f32 u = (f32)i * (1.0f / 64.0f);
            f32 mag = bush_flt_ui_mag(ft, u, cf, rf, mf);
            f32 yv = lerpf(0.55f, mag, mixf);
            pts[2 * i] = 14.0f + u * 212.0f;
            pts[2 * i + 1] = 153.0f - yv * 88.0f;
        }
        g_mode(G_ADD);
        for (i = 0; i < 64; i++)
            g_rect(pts[2 * i], pts[2 * i + 1], 3.4f, 153.0f - pts[2 * i + 1], 0.12f + 0.08f * ((f32)bp->flt_drv * 0.01f));
        g_poly(pts, 65, 0, 3.6f, 0.28f);
        g_mode(G_MAX);
        g_poly(pts, 65, 0, 1.85f, 1.0f);
        {
            f32 cx = 14.0f + (0.12f + 0.76f * cf) * 212.0f;
            int ci = iclamp((int)((0.12f + 0.76f * cf) * 64.0f + 0.5f), 0, 64);
            g_disc(cx, pts[2 * ci + 1], 2.7f, 1.0f);
        }
        draw_bush_pill_header(ET[3], EP, 4, 3, dot, 4);
        for (i = 0; i < 4; i++) {
            char vb[16];
            if (dot == 0) {
                static const char *const KN[4] = {"CUTOFF", "RES", "DRIVE", "MIX"};
                const char *kl = (i == 3 && bp->flt_mix_mode) ? "LEVEL" : KN[i];
                if (i == 0) { fmt_bush_hz(vb, bp->flt_cut); draw_bush_knob(i, kl, vb, (f32)bp->flt_cut * 0.01f, 0, 0, mod_off[BM_DST_CUTOFF]); }
                else if (i == 1) { put_s(put_i(vb, bp->flt_res), "%"); draw_bush_knob(i, kl, vb, (f32)bp->flt_res * 0.01f, 0, 0, mod_off[BM_DST_RES]); }
                else if (i == 2) { put_s(put_i(vb, bp->flt_drv), "%"); draw_bush_knob(i, kl, vb, (f32)bp->flt_drv * 0.01f, 0, 0, mod_off[BM_DST_DRIVE]); }
                else { put_s(put_i(vb, bp->flt_mix), "%"); draw_bush_knob(i, kl, vb, (f32)bp->flt_mix * 0.01f, 0, 0, mod_off[BM_DST_FLT_MIX]); }
            } else if (dot == 1) {
                static const char *const KN[4] = {"MORPH", "KEYTRK", "ENV 2", "STEREO"};
                if (i == 0) { put_s(put_i(vb, bp->flt_morph), "%"); draw_bush_knob(i, KN[i], vb, (f32)bp->flt_morph * 0.01f, 0, 0, 0.0f); }
                else if (i == 1) { put_s(vb, bp->flt_keytrk ? "ON" : "OFF"); draw_bush_knob(i, KN[i], vb, (f32)(bp->flt_keytrk & 1), 0, 2, 0.0f); }
                else if (i == 2) { put_bush_signed(vb, bp->flt_env2, "%"); draw_bush_knob(i, KN[i], vb, ((f32)bp->flt_env2 + 100.0f) * 0.005f, 1, 0, 0.0f); }
                else { put_s(put_i(vb, bp->flt_stereo), "%"); draw_bush_knob(i, KN[i], vb, (f32)bp->flt_stereo * 0.01f, 0, 0, 0.0f); }
            } else if (dot == 2) {
                static const char *const KN[4] = {"OSC A", "OSC B", "SUB", "NOISE"};
                int on = i == 0 ? ((bp->flt_route & 1u) != 0) :
                         i == 1 ? ((bp->flt_route & 2u) != 0) :
                         i == 2 ? (bp->sub_bus == 0) :
                                  ((bp->flt_route & 4u) != 0);
                put_s(vb, on ? "ON" : "OFF");
                draw_bush_knob(i, KN[i], vb, on ? 1.0f : 0.0f, 0, 2, 0.0f);
            } else {
                if (i == 0) { put_s(vb, bp->flt_mix_mode ? "LEVEL" : "MIX"); draw_bush_knob(0, "MIX MODE", vb, (f32)(bp->flt_mix_mode & 1), 0, 2, 0.0f); }
                else draw_bush_knob(i, 0, "", 0.0f, 0, 0, 0.0f);
            }
        }
    }
}

static SMALL void draw_page(void)
{
    const char *title = ui_page_title(page);
    char buf[28];
    int i, j;
    f32 intro = ease_out(page_t / 0.22f);
    int has_gfx = (page == PG_ENV || page == PG_LFO);
    if (st.inst == 15 && (page == PG_ENV || page == PG_LFO || page == PG_FX) && !pt_held) {
        BushPatch *bp = bush_patch();
        f32 env_x[2], lfo_ph[2], mod_off[BM_NDST];
        g_mode(G_MAX);
        g_dim(1.0f);
        g_origin(0.0f, 0.0f);
        bush_ui_telemetry(env_x, lfo_ph, mod_off);
        if (page == PG_ENV) {
            static const char *const EP[3] = {"ENV 1", "ENV 2", "MATRIX"};
            int et = bush_env_tab % 3;
            if (et == 2) {
                draw_bush_pill_header("MATRIX", EP, 3, 2, bush_mat_dot % 3, 3);
                draw_bush_matrix_canvas();
                return;
            }
            {
                const BushEnv *ev = &bp->env[et];
                int dot = bush_env_dot[et] & 1;
                f32 a = (f32)ev->atk * 0.01f, hd = (f32)ev->hold * 0.01f;
                f32 dc = (f32)ev->dec * 0.01f, su = (f32)ev->sus * 0.01f, rl = (f32)ev->rel * 0.01f;
                f32 xa = 16.0f + a * 44.0f;
                f32 xh = xa + hd * 28.0f;
                f32 xd = xh + 18.0f + dc * 58.0f;
                f32 xs = maxf(xd, 178.0f);
                f32 xr = minf(224.0f, xs + 8.0f + rl * 38.0f);
                f32 yt = 59.0f, yb = 152.0f, ys = yb - su * (yb - yt);
                f32 ac = (f32)ev->a_crv * 0.01f, dcv = (f32)ev->d_crv * 0.01f, rc = (f32)ev->r_crv * 0.01f;
                f32 pts[2 * 49];
                draw_bush_grid_bg();
                for (i = 0; i <= 48; i++) {
                    f32 x = lerpf(16.0f, 224.0f, (f32)i * (1.0f / 48.0f)), y;
                    if (x <= xa) {
                        f32 u = (xa > 16.0f) ? (x - 16.0f) / (xa - 16.0f) : 1.0f;
                        f32 cu = ac >= 0.0f ? lerpf(u, 1.0f - (1.0f - u) * (1.0f - u), ac) : lerpf(u, u * u, -ac);
                        y = lerpf(yb, yt, cu);
                    } else if (x <= xh) {
                        y = yt;
                    } else if (x <= xd) {
                        f32 u = (x - xh) / maxf(xd - xh, 1.0f);
                        f32 e = exp2fx(-u * (3.6f - 2.0f * dcv));
                        y = ys + (yt - ys) * sat((e - exp2fx(-(3.6f - 2.0f * dcv))) / (1.0f - exp2fx(-(3.6f - 2.0f * dcv))));
                    } else if (x <= xs) {
                        y = ys;
                    } else if (x <= xr) {
                        f32 u = (x - xs) / maxf(xr - xs, 1.0f);
                        f32 e = exp2fx(-u * (3.6f - 2.0f * rc));
                        y = yb + (ys - yb) * sat((e - exp2fx(-(3.6f - 2.0f * rc))) / (1.0f - exp2fx(-(3.6f - 2.0f * rc))));
                    } else {
                        y = yb;
                    }
                    pts[2 * i] = x;
                    pts[2 * i + 1] = y;
                }
                g_mode(G_ADD);
                for (i = 0; i < 48; i++)
                    g_rect(pts[2 * i], pts[2 * i + 1], 4.4f, yb - pts[2 * i + 1], 0.13f);
                g_poly(pts, 49, 0, 3.5f, 0.28f);
                g_mode(G_MAX);
                g_poly(pts, 49, 0, 1.85f, 1.0f);
                g_disc(xa, yt, 2.3f, 1.0f);
                if (ev->hold > 0) g_disc(xh, yt, 2.3f, 1.0f);
                g_disc(xs, ys, 2.3f, 1.0f);
                if (env_x[et] > 0.01f) {
                    f32 ex = lerpf(16.0f, 224.0f, sat(env_x[et]));
                    int ei_idx = iclamp((int)(sat(env_x[et]) * 48.0f + 0.5f), 0, 48);
                    g_line(ex, yt, ex, yb, 1.0f, 0.45f);
                    g_disc(ex, pts[2 * ei_idx + 1], 2.7f, 1.0f);
                }
                draw_bush_pill_header(EP[et], EP, 3, et, dot, 2);
                for (i = 0; i < 4; i++) {
                    char vb[16];
                    if (dot == 0) {
                        static const char *const KN[4] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
                        if (i == 0) { fmt_bush_env_ms(vb, ev->atk, 0); draw_bush_knob(i, KN[i], vb, a, 0, 0, 0.0f); }
                        else if (i == 1) { fmt_bush_env_ms(vb, ev->dec, 0); draw_bush_knob(i, KN[i], vb, dc, 0, 0, 0.0f); }
                        else if (i == 2) {
                            if (et == 0 && ev->sus == 0) put_s(vb, "-INF DB");
                            else if (et == 0) { int db = (int)(-36.0f * (1.0f - su) - 0.4f); put_s(put_i(vb, db), " DB"); }
                            else put_s(put_i(vb, ev->sus), "%");
                            draw_bush_knob(i, KN[i], vb, su, 0, 0, 0.0f);
                        } else { fmt_bush_env_ms(vb, ev->rel, 0); draw_bush_knob(i, KN[i], vb, rl, 0, 0, 0.0f); }
                    } else {
                        static const char *const KN[4] = {"HOLD", "A CURVE", "D CURVE", "R CURVE"};
                        if (i == 0) { fmt_bush_env_ms(vb, ev->hold, 1); draw_bush_knob(i, KN[i], vb, hd, 0, 0, 0.0f); }
                        else if (i == 1) { put_bush_signed(vb, ev->a_crv, "%"); draw_bush_knob(i, KN[i], vb, ((f32)ev->a_crv + 100.0f) * 0.005f, 1, 0, 0.0f); }
                        else if (i == 2) { put_bush_signed(vb, ev->d_crv, "%"); draw_bush_knob(i, KN[i], vb, ((f32)ev->d_crv + 100.0f) * 0.005f, 1, 0, 0.0f); }
                        else { put_bush_signed(vb, ev->r_crv, "%"); draw_bush_knob(i, KN[i], vb, ((f32)ev->r_crv + 100.0f) * 0.005f, 1, 0, 0.0f); }
                    }
                }
                return;
            }
        } else if (page == PG_LFO) {
            static const char *const LP[4] = {"LFO 1", "LFO 2", "CHAOS", "MATRIX"};
            int lt = bush_lfo_tab % 4;
            if (lt == 3) {
                draw_bush_pill_header("MATRIX", LP, 4, 3, bush_mat_dot % 3, 3);
                draw_bush_matrix_canvas();
                return;
            }
            if (lt == 2) {
                static const char *const KN[4] = {"CHAOS 1", "BPM", "CHAOS 2", "BPM"};
                f32 ch[4], pts[2 * 37];
                bush_chaos_state(ch);
                g_line(120.0f, 56.0f, 120.0f, 155.0f, 1.0f, 0.14f);
                g_text(14.0f, 55.0f, "LORENZ", 8.5f, 1.15f, 0.78f, 0);
                g_text(128.0f, 55.0f, "ROSSLER", 8.5f, 1.15f, 0.78f, 0);
                for (i = 0; i <= 36; i++) {
                    f32 u = (f32)i * (1.0f / 36.0f);
                    pts[2 * i] = 64.0f + 38.0f * sin_turns(u + vis.t * 0.22f);
                    pts[2 * i + 1] = 109.0f + 23.0f * sin_turns(u * 2.0f + ch[0] * 0.28f);
                }
                g_poly(pts, 37, 0, 1.25f, 0.64f);
                g_disc(64.0f + ch[0] * 36.0f, 109.0f + ch[1] * 22.0f, 2.9f, 1.0f);
                for (i = 0; i <= 36; i++) {
                    f32 u = (f32)i * (1.0f / 36.0f), rad = 10.0f + u * 27.0f;
                    pts[2 * i] = 176.0f + rad * cos_turns(u * 2.5f + vis.t * 0.18f);
                    pts[2 * i + 1] = 109.0f + rad * 0.65f * sin_turns(u * 2.5f + vis.t * 0.18f);
                }
                g_poly(pts, 37, 0, 1.25f, 0.64f);
                g_disc(176.0f + ch[2] * 32.0f, 109.0f + ch[3] * 20.0f, 2.9f, 1.0f);
                draw_bush_pill_header("CHAOS", LP, 4, 2, 0, 1);
                for (i = 0; i < 4; i++) {
                    char vb[16];
                    int ci = i >> 1;
                    if ((i & 1) == 0) {
                        if (bp->chaos_bpm[ci]) {
                            int si = bp->chaos_rate[ci] < 19 ? bp->chaos_rate[ci] : 7;
                            put_s(vb, BUSH_SYNC_NAMES[si]);
                            draw_bush_knob(i, KN[i], vb, (f32)si * (1.0f / 18.0f), 0, 0, 0.0f);
                        } else {
                            fmt_bush_lfo_hz(vb, bp->chaos_rate[ci]);
                            draw_bush_knob(i, KN[i], vb, (f32)bp->chaos_rate[ci] * 0.01f, 0, 0, 0.0f);
                        }
                    } else {
                        int on = bp->chaos_bpm[ci] & 1;
                        put_s(vb, on ? "ON" : "OFF");
                        draw_bush_knob(i, KN[i], vb, (f32)on, 0, 2, 0.0f);
                    }
                }
                return;
            }
            {
                const BushLfo *lf = &bp->lfo[lt];
                int dot = bush_lfo_dot[lt] & 3;
                f32 ph = fractf(lfo_ph[lt]);
                f32 pts[2 * 49], py_cur;
                int ms = bush_lfo_primary_slot(bp, lt, 0);
                draw_bush_grid_bg();
                g_text(224.0f, 54.0f, BUSH_LFO_MODES[lf->mode % 3], 8.2f, 1.1f, 0.75f, 2);
                for (i = 0; i <= 48; i++) {
                    f32 u = (f32)i * (1.0f / 48.0f);
                    f32 w;
                    if (lf->random == 1) {
                        int step_i = (i / 6) * 6;
                        uint32_t h = (uint32_t)(step_i * 2246822519u + (uint32_t)(lt * 131));
                        w = (f32)((h >> 16) & 255) * (1.0f / 255.0f);
                    } else if (lf->random == 2) {
                        w = 0.5f + 0.34f * sin_turns(u * 2.0f + 0.13f) + 0.14f * sin_turns(u * 5.0f);
                    } else {
                        w = bush_lfo_shape_eval(lf, u);
                    }
                    pts[2 * i] = 14.0f + u * 212.0f;
                    pts[2 * i + 1] = 152.0f - clampf(w, 0.0f, 1.0f) * 86.0f;
                }
                g_mode(G_ADD);
                for (i = 0; i < 48; i++)
                    g_rect(pts[2 * i], pts[2 * i + 1], 4.5f, 152.0f - pts[2 * i + 1], 0.13f);
                g_poly(pts, 49, 0, 3.5f, 0.28f);
                g_mode(G_MAX);
                g_poly(pts, 49, 0, 1.85f, 1.0f);
                g_disc(14.0f, pts[1], 2.4f, 1.0f);
                g_disc(226.0f, pts[97], 2.4f, 1.0f);
                if (lf->pt_x > 0) {
                    f32 ex = 14.0f + sat((f32)lf->pt_x * 0.01f) * 212.0f;
                    f32 ey = 152.0f - sat((f32)lf->pt_y * 0.01f) * 86.0f;
                    g_disc(ex, ey, 2.8f, 1.0f);
                }
                py_cur = pts[2 * iclamp((int)(ph * 48.0f + 0.5f), 0, 48) + 1];
                g_line(14.0f + ph * 212.0f, 59.0f, 14.0f + ph * 212.0f, 152.0f, 1.1f, 0.52f);
                g_disc(14.0f + ph * 212.0f, py_cur, 2.8f, 1.0f);
                draw_bush_pill_header(LP[lt], LP, 4, lt, dot, 4);
                for (i = 0; i < 4; i++) {
                    char vb[16];
                    if (dot == 0) {
                        static const char *const KN[4] = {"RATE", "SKEW", "DEST", "AMOUNT"};
                        f32 rt_md = lt == 0 ? mod_off[BM_DST_LFO1_RATE] : mod_off[BM_DST_LFO2_RATE];
                        if (i == 0) {
                            if (lf->bpm_sync) {
                                int si = lf->rate < 19 ? lf->rate : 7;
                                put_s(vb, BUSH_SYNC_NAMES[si]);
                                draw_bush_knob(i, KN[i], vb, (f32)si * (1.0f / 18.0f), 0, 0, rt_md);
                            } else {
                                fmt_bush_lfo_hz(vb, lf->rate);
                                draw_bush_knob(i, KN[i], vb, (f32)lf->rate * 0.01f, 0, 0, rt_md);
                            }
                        } else if (i == 1) {
                            if (lf->skew == 0) put_s(vb, "SAW DN");
                            else if (lf->skew == 50) put_s(vb, "TRI");
                            else if (lf->skew == 100) put_s(vb, "SAW UP");
                            else put_s(put_i(vb, lf->skew), "%");
                            draw_bush_knob(i, KN[i], vb, (f32)lf->skew * 0.01f, 0, 0, 0.0f);
                        } else if (i == 2) {
                            int dst = ms >= 0 ? (bp->mat[ms].dst % BM_NDST) : 0;
                            put_s(vb, BUSH_DST_NAMES[dst]);
                            draw_bush_knob(i, KN[i], vb, (f32)dst / (f32)(BM_NDST - 1), 0, 0, 0.0f);
                        } else {
                            int amt = ms >= 0 ? bp->mat[ms].amt : 0;
                            put_bush_signed(vb, amt, "%");
                            draw_bush_knob(i, KN[i], vb, ((f32)amt + 100.0f) * 0.005f, 1, 0, 0.0f);
                        }
                    } else if (dot == 1) {
                        static const char *const KN[4] = {"BPM", "MODE", "PHASE", "BIPOLAR"};
                        if (i == 0) { put_s(vb, lf->bpm_sync ? "ON" : "OFF"); draw_bush_knob(i, KN[i], vb, (f32)(lf->bpm_sync & 1), 0, 2, 0.0f); }
                        else if (i == 1) { put_s(vb, BUSH_LFO_MODES[lf->mode % 3]); draw_bush_knob(i, KN[i], vb, (f32)(lf->mode % 3) * 0.5f, 0, 3, 0.0f); }
                        else if (i == 2) { put_s(put_i(vb, (lf->phase * 360) / 100), "DG"); draw_bush_knob(i, KN[i], vb, (f32)lf->phase * 0.01f, 0, 0, 0.0f); }
                        else { put_s(vb, lf->bipolar ? "BI" : "UNI"); draw_bush_knob(i, KN[i], vb, (f32)(lf->bipolar & 1), 0, 2, 0.0f); }
                    } else if (dot == 2) {
                        static const char *const KN[4] = {"START", "PEAK", "END", "RANDOM"};
                        if (i == 0) { put_s(put_i(vb, lf->start), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->start * 0.01f, 0, 0, 0.0f); }
                        else if (i == 1) { put_s(put_i(vb, lf->peak), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->peak * 0.01f, 0, 0, 0.0f); }
                        else if (i == 2) { put_s(put_i(vb, lf->end_lv), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->end_lv * 0.01f, 0, 0, 0.0f); }
                        else { put_s(vb, BUSH_LFO_RAND[lf->random % 3]); draw_bush_knob(i, KN[i], vb, (f32)(lf->random % 3) * 0.5f, 0, 3, 0.0f); }
                    } else {
                        static const char *const KN[4] = {"POINT X", "POINT Y", "SMOOTH", "DEPTH"};
                        if (i == 0) { if (!lf->pt_x) put_s(vb, "OFF"); else put_s(put_i(vb, lf->pt_x), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->pt_x * 0.01f, 0, 0, 0.0f); }
                        else if (i == 1) { put_s(put_i(vb, lf->pt_y), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->pt_y * 0.01f, 0, 0, 0.0f); }
                        else if (i == 2) { put_s(put_i(vb, lf->smooth), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->smooth * 0.01f, 0, 0, 0.0f); }
                        else { put_s(put_i(vb, lf->depth), "%"); draw_bush_knob(i, KN[i], vb, (f32)lf->depth * 0.01f, 0, 0, 0.0f); }
                    }
                }
                return;
            }
        } else {
            /* PG_FX on BUSH: [DELAY] [REVERB] pill bar + live calculated delay MS readout + V2.26 LOFI toggle */
            static const char *const FP[2] = {"DELAY", "REVERB"};
            static const f32 ECHO_BEATS[8] = {0.125f, 0.25f, 0.3333f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
            const SqPattern *pat = sq_pattern();
            int ft = bush_fx_tab & 1;
            int lofi = fx_echo_lofi_get();
            int ti = pat->fx[1] < 8 ? pat->fx[1] : 4;
            sq_info(&sqi);
            draw_bush_grid_bg();
            if (ft == 0) {
                static const char *const KN[4] = {"ECHO", "TIME", "TONE", "LOFI"};
                f32 ech = (f32)pat->fx[0] * 0.01f;
                f32 beat_ms = 60000.0f / (f32)iclamp((int)st.glo[0], 40, 240);
                int max_ms = lofi ? 1433 : 716;
                int dly_ms = iclamp((int)(beat_ms * ECHO_BEATS[ti] + 0.5f), 10, max_ms);
                char ms_buf[20];
                g_text(14.0f, 54.0f, lofi ? "LOFI 1/4 SR" : "STEREO DUB", 8.5f, 1.15f, 0.78f, 0);
                for (i = 0; i < 6; i++) {
                    f32 bx = 22.0f + (f32)i * 23.0f;
                    f32 decay = exp2fx(-(f32)i * (1.25f - 0.75f * ech));
                    f32 bh = (12.0f + 68.0f * ech) * decay;
                    g_rect(bx, 152.0f - bh, 11.0f, bh, 0.22f + 0.65f * decay);
                    g_line(bx, 152.0f - bh, bx + 11.0f, 152.0f - bh, 2.0f, 0.95f);
                }
                g_text(226.0f, 139.0f, O_TIME[ti], 8.2f, 1.1f, 0.82f, 2);
                put_s(put_i(ms_buf, dly_ms), " MS");
                g_text(226.0f, 151.0f, ms_buf, 8.2f, 1.1f, 0.70f, 2);
                draw_bush_pill_header("FX", FP, 2, 0, 0, 2);
                for (i = 0; i < 4; i++) {
                    char vb[16];
                    if (i == 0) { put_s(put_i(vb, pat->fx[0]), "%"); draw_bush_knob(i, KN[i], vb, ech, 0, 0, 0.0f); }
                    else if (i == 1) { put_s(vb, O_TIME[ti]); draw_bush_knob(i, KN[i], vb, (f32)ti * (1.0f / 7.0f), 0, 8, 0.0f); }
                    else if (i == 2) { put_bush_signed(vb, (int)pat->fx[3] - 50, 0); draw_bush_knob(i, KN[i], vb, (f32)pat->fx[3] * 0.01f, 1, 0, 0.0f); }
                    else { put_s(vb, lofi ? "ON" : "OFF"); draw_bush_knob(i, KN[i], vb, (f32)lofi, 0, 2, 0.0f); }
                }
            } else {
                static const char *const KN[4] = {"SPACE", "TONE", "TRK SND", "DLY SND"};
                const SqTrack *tk = &pat->trk[sqi.sel];
                f32 sp = (f32)pat->fx[2] * 0.01f;
                f32 pts[2 * 49];
                g_text(14.0f, 54.0f, "LUSH HALL", 8.5f, 1.15f, 0.78f, 0);
                for (i = 0; i <= 48; i++) {
                    f32 u = (f32)i * (1.0f / 48.0f);
                    f32 env_r = exp2fx(-u * (4.2f - 2.6f * sp)) * (0.25f + 0.75f * sp);
                    f32 rip = 1.0f + 0.12f * sin_turns(u * 9.0f);
                    pts[2 * i] = 14.0f + u * 212.0f;
                    pts[2 * i + 1] = 152.0f - clampf(env_r * rip, 0.0f, 1.0f) * 84.0f;
                }
                g_mode(G_ADD);
                for (i = 0; i < 48; i++)
                    g_rect(pts[2 * i], pts[2 * i + 1], 4.5f, 152.0f - pts[2 * i + 1], 0.14f);
                g_poly(pts, 49, 0, 3.5f, 0.28f);
                g_mode(G_MAX);
                g_poly(pts, 49, 0, 1.85f, 1.0f);
                draw_bush_pill_header("FX", FP, 2, 1, 1, 2);
                for (i = 0; i < 4; i++) {
                    char vb[16];
                    if (i == 0) { put_s(put_i(vb, pat->fx[2]), "%"); draw_bush_knob(i, KN[i], vb, sp, 0, 0, 0.0f); }
                    else if (i == 1) { put_bush_signed(vb, (int)pat->fx[3] - 50, 0); draw_bush_knob(i, KN[i], vb, (f32)pat->fx[3] * 0.01f, 1, 0, 0.0f); }
                    else if (i == 2) { put_s(put_i(vb, tk->send_space), "%"); draw_bush_knob(i, KN[i], vb, (f32)tk->send_space * 0.01f, 0, 0, 0.0f); }
                    else { put_s(put_i(vb, tk->send_echo), "%"); draw_bush_knob(i, KN[i], vb, (f32)tk->send_echo * 0.01f, 0, 0, 0.0f); }
                }
            }
            return;
        }
    }
    if (g_text_w(title, 22.0f) > 130.0f)
        fit_text(75.0f, 8.0f, title, 22.0f, 130.0f, 1.0f);
    else
        g_text(10.0f, 8.0f, title, 22.0f, 3.0f, 1.0f, 0);
    if (has_gfx)
        draw_page_graphic(page, intro);
    else
        g_line(12.0f, 38.0f, 228.0f, 38.0f, 1.0f, 0.16f);
    pat_draw_page_lock(page);
    for (i = 1; i < PG_BUTTONS; i++)             /* the panel's two rows of six: a square where a button has a page */
        rsquare(154.0f + (f32)PAGE_AT[i][0] * 11.0f, 8.0f + (f32)PAGE_AT[i][1] * 11.0f, 8.0f, i == page ? 1.0f : 0.3f);
    for (i = PG_BUTTONS; i < NPAGE; i++)         /* overflow dots: MIDI, SETUP, PREFS (via SELECT) */
        g_disc(226.0f, 10.0f + (f32)(i - PG_BUTTONS) * 6.0f, i == page ? 2.2f : 1.3f, i == page ? 1.0f : 0.32f);
    for (i = 0; i < 4; i++) {
        const ParamDef *p = ui_param_cur(page, i);
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 lift = (1.0f - ease_out((page_t - (f32)i * 0.035f) / 0.24f)) * 22.0f;
        f32 a = (i == active_col ? 1.0f : 0.62f) * intro;
        f32 top = (has_gfx ? 64.0f : 52.0f) + lift, bot = 166.0f + lift, h = bot - top;
        int locked = 0, raw_v = ui_val_get(page, i);
        int v = (page == PG_LFO && (lfo_sub || ui_lfo_cfg_active())) || (page == PG_ENV && env_sub) ||
                ui_midi2_active() || ui_prefs2_active()
                ? raw_v : pat_shown(page, i, raw_v, &locked);
        f32 tgt = ui_col_frac(page, i, v);
        spring(&col_v[i], &col_vv[i], tgt, 26.0f, vis.dt);
        g_dim(a);
        if (p->kind == PK_ENUM) {                /* one dash per option, the chosen one wide */
            int n = p->max + 1;
            f32 gap = n > 1 ? h / (f32)(n - 1) : 0.0f, sel = bot - col_v[i] * h;
            for (j = 0; j < n; j++) {
                f32 y = bot - (f32)j * gap;
                g_line(cx - 5.0f, y, cx + 5.0f, y, 2.0f, 0.4f);
            }
            g_line(cx - 15.0f, sel, cx + 15.0f, sel, 5.0f, 1.0f);
        } else {                                 /* a column that fills */
            f32 y = bot - col_v[i] * h;
            g_line(cx, top, cx, bot, 2.0f, 0.3f);
            if (p->show_off < 0) {               /* bipolar: grows from the middle */
                f32 mid = (top + bot) * 0.5f;
                g_line(cx - 9.0f, mid, cx + 9.0f, mid, 2.0f, 0.5f);
                g_line(cx, mid, cx, y, 9.0f, 1.0f);
            } else
                g_line(cx, bot, cx, y, 9.0f, 1.0f);
            g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
        }
        ui_val_text(page, i, v, buf);
        if (locked)                              /* a trig is held and this is its own value */
            g_disc(cx, top - 6.0f, 2.5f, 1.0f);
        fit_text(cx, 176.0f + lift, buf, 16.0f, 46.0f, 1.0f);
        fit_text(cx, 199.0f + lift, p->name, 10.0f, 46.0f, 0.75f);
        g_line(cx - 7.0f, 229.0f, cx + 7.0f, 229.0f, 2.0f, i == active_col ? 1.0f : 0.32f);
        g_dim(1.0f);
    }
}

SMALL void ui_frame(uint32_t now_ms)
{
    f32 dt;
    int i;
    now = now_ms;
    dt = clampf((f32)(now - last_ms) * 0.001f, 0.001f, 0.05f);
    if (!frame_n)
        dt = 0.016f;
    last_ms = now;
    frame_n++;
    tsec += dt;
    sq_panel_sync();                             /* (once a frame, so the picture sees one instrument) */
    holds();
    if (bush_algo_pend >= 0 && now - bush_algo_ms >= 150u) {
        bush_on_algo_change(bush_algo_pend);
        bush_algo_pend = -1;
        mark_dirty();
    }
    boot_tick(dt);
    pat_frame();

    eng_snapshot(&vis);
    eng_seq_info(&seq);
    for (i = 0; i < 4; i++) {
        if (vis.fresh) {
            vk[i] = vis.k[i];
            vkv[i] = 0.0f;
        }
        spring(&vk[i], &vkv[i], vis.k[i], 32.0f, dt);
        vis.k[i] = sat(vk[i]);
        knob_touch[i] += dt;
    }
    vis.t = tsec;
    vis.dt = dt;
    vis.rng = &vrng;
    vis.algo = st.ip[st.inst].algo;
    vis.algo_t = sat(vis.algo_t + dt / 0.4f);
    name_t += dt;
    page_t += dt;
    toast_t += dt;
    set_rx_t += dt;
    if (pfx_ui_mask)
        toast_t = 0.0f;                          /* keep active punch-in FX preset name on screen while held */
    vol_t += dt;
    ring_t += dt;
    ring_up += dt;

    build_palette();
    g_clear();
    g_mode(G_MAX);
    g_dim(1.0f);
    g_origin(0.0f, 0.0f);
    if (boot_stage == BOOT_WELCOME) {
        draw_welcome_a1();
        draw_toast();
    } else if (boot_stage == BOOT_SLOTS) {
        draw_cartridge_bay();
        draw_toast();
    } else if (set_open) {
        draw_settings_hub();
        draw_toast();
    } else if (page == PG_HOME) {
        /* the art sits back while the name is up, then comes forward */
        g_dim(name_t < 0.55f ? 0.3f : 0.3f + 0.7f * smooth01((name_t - 0.55f) / 0.4f));
        if (mix_open) {
            draw_mixer();
            draw_toast();
        } else if (pat_grid_shown()) {           /* P0-2: sequencer views always take priority over FM 1/2 */
            draw_grid();
            if (pt_mode != PM_EUCLID && pt_mode != PM_SONG)
                draw_seq_mark();
            draw_toast();
        } else if (st.inst == 7 && urch_fm_page > 0) {
            draw_urchin_fm_page();               /* P0-3: skip draw_seq_mark() so y=229 focus dashes stay crisp */
            draw_toast();
        } else if (st.inst == 15 && bush_edit_tab > 0) {
            draw_bush_edit_page();               /* BUSH SHRUB-exact EDIT pills: OSC A / OSC B / SUB / FILTER */
            draw_toast();
        } else {
        if (opt[OPT_ANIM])                       /* SETUP ANIM OFF: no picture, the name and the algorithm still */
            draw_still();
        else {
            pic_take(st.inst);                   /* (the pictures share their big buffer) */
            insts[st.inst]->draw(&vis);
        }
        g_dim(1.0f);
        g_mode(G_MAX);
        g_origin(0.0f, 0.0f);
        draw_hud();
        draw_seq_mark();
        pat_draw_play_status();
        draw_toast();
        draw_name();
        }
    } else {
        draw_page();                             /* P0-3: full-bleed draw_page() skips draw_seq_mark() */
        draw_toast();
    }
    draw_hold_bar();
    draw_volume(dt);
    vis.fresh = 0;
    vis.enter += dt;
}

SMALL void ui_init(void)
{
    vis.fresh = 1;
    vis.algo = vis.algo_prev = st.ip[st.inst].algo;
    vis.algo_t = 1.0f;
    name_t = 0.0f;
    force_full = 1;
    rq_n = rq_i = 0;                             /* (nothing queued for the panel) */
    pal_key[4] = 0;
    dirty = 0;                                   /* what is in RAM is what was loaded: nothing to save */
    btn_held = 0;                                /* (and no button is down) */
    ring_kind = 0;
    seq_tap_ms = 0;
    bush_edit_tab = 0;
    bush_algo_ms = 0;
    bush_algo_pend = -1;
    fx_let_go();
    pat_init();
    glob_held = -1;
    master_raw = -1;
    ring_t = 9.0f;
}

/* ---- presenting: only what changed goes to the panel -----------------------------------------
 * A row is 30 tiles of 8 pixels. A tile is dirty when a pixel in it would show another colour than
 * the panel has now (two ink levels that come out as the same colour are the same). Dirty rows are
 * taken up to 20 at a time, and inside such a band every run of dirty tiles goes out as its own
 * rectangle, cut down to the rows that touch it: a ring, or two things far apart, do not drag the
 * unchanged pixels between them along. */
#define TILES (FB_W / 8)
#define PRESENT_RECT 200                 /* what a rectangle costs besides its pixels, in bytes' worth of time */
#define PRESENT_GAP 256                  /* clean pixels' bytes it is cheaper to send than to start another rectangle */
static SMALL uint32_t row_tiles(int y)
{
    const uint32_t *wa = &g_fb_w[y * (FB_W / 4)], *wb = &prev_w[y * (FB_W / 4)];
    uint32_t m = 0;
    int t, i;
    if (force_full)
        return (1u << TILES) - 1u;
    for (t = 0; t < TILES; t++, wa += 2, wb += 2) {
        const uint8_t *a, *b;
        if (wa[0] == wb[0] && wa[1] == wb[1])
            continue;
        a = (const uint8_t *)wa;
        b = (const uint8_t *)wb;
        for (i = 0; i < 8; i++)
            if (a[i] != b[i] && pal[a[i]] != pal[b[i]]) {
                m |= 1u << t;
                break;
            }
    }
    return m;
}

/* What changed is found in one pass and queued as rectangles, and the changed pixels are copied to
 * the panel's copy as they are found. From then on a rectangle is read from that copy, not from the
 * framebuffer: the queue can go out to the panel while the next frame is being drawn. */

SMALL void h1_present_begin(void)
{
    int y = 0;
    rq_n = rq_i = 0;
    rq_bytes = 0;
    while (y < FB_H) {
        uint32_t rm[20], all = row_tiles(y);
        int n = 0, y0 = y, t = 0;
        if (!all) {
            y++;
            continue;
        }
        rm[n++] = all;
        for (y++; y < FB_H && n < 20; y++) {
            uint32_t m = row_tiles(y);
            if (!m)
                break;
            rm[n++] = m;
            all |= m;
        }
        while (t < TILES) {
            uint32_t run;
            int t0, t1, r0 = 0, r1 = n - 1, yy, x0, x1;
            if (!(all >> t & 1u)) {
                t++;
                continue;
            }
            t0 = t1 = t;
            for (;;) {                           /* on through the dirty tiles, and over a gap too small to be worth a rectangle of its own */
                int u = t1 + 1;
                while (u < TILES && !(all >> u & 1u))
                    u++;
                if (u >= TILES)
                    break;
                if ((u - t1 - 1) * 8 * n * 2 > PRESENT_GAP && rq_n < RQ_MAX - FB_H)
                    break;                       /* (a queue that is nearly full takes whole bands: it cannot overflow) */
                t1 = u;
            }
            run = ((t1 - t0 + 1 >= 32 ? 0u : 1u << (t1 - t0 + 1)) - 1u) << t0;
            while (!(rm[r0] & run)) r0++;
            while (!(rm[r1] & run)) r1--;
            x0 = t0 * 8;
            x1 = t1 * 8 + 7;
            for (yy = y0 + r0; yy <= y0 + r1; yy++) {
                const uint32_t *src = &g_fb_w[(yy * FB_W + x0) / 4];
                uint32_t *dst = &prev_w[(yy * FB_W + x0) / 4];
                int k, nw = (x1 - x0 + 1) / 4;
                for (k = 0; k < nw; k++)
                    dst[k] = src[k];
            }
            rq[rq_n][0] = (uint8_t)x0;
            rq[rq_n][1] = (uint8_t)(y0 + r0);
            rq[rq_n][2] = (uint8_t)(x1 - x0 + 1);
            rq[rq_n][3] = (uint8_t)(r1 - r0 + 1);
            rq_n++;
            rq_bytes += (uint32_t)((x1 - x0 + 1) * (r1 - r0 + 1) * 2 + PRESENT_RECT);
            t = t1 + 1;
        }
    }
    force_full = 0;
}

SMALL int h1_present_next(int *x, int *y, int *w, int *h)
{
    if (rq_i >= rq_n)
        return 0;
    *x = rq[rq_i][0];
    *y = rq[rq_i][1];
    *w = rq[rq_i][2];
    *h = rq[rq_i][3];
    rq_i++;
    return 1;
}

SMALL int h1_present_left(void) { return rq_n - rq_i; }
SMALL uint32_t h1_present_bytes(void) { return rq_bytes; }
SMALL int h1_present_rects(void) { return rq_n; }
SMALL const uint8_t *h1_panel(void) { return prev_fb; }
SMALL void h1_while_drawing(void (*fn)(void)) { g_poll_fn = fn; }

/* all of it at once, for a port that has nothing better to do while it waits */
SMALL uint32_t h1_present(h1_blit_fn blit)
{
    int x, y, w, h;
    h1_present_begin();
    while (h1_present_next(&x, &y, &w, &h))
        if (blit)
            blit(x, y, w, h);
    return rq_bytes;
}

SMALL const uint8_t *h1_framebuffer(void) { return g_fb; }
SMALL const uint16_t *h1_palette(void) { return pal; }

/* ---- lights ----------------------------------------------------------------------------- */
SMALL uint32_t h1_key_leds(void)
{
    uint32_t m;
    /* The sequencer has the keys on the SEQ page and while steps are written; elsewhere they show what
     * sounds, as they do while playing alone (#49). SETUP's LEDS SEQ: the sequencer has them while it runs. */
    if (boot_key_leds(&m))
        return m;
    if (!mix_open && (btn_held >> H1_BTN_FX & 1u)) {
        int i;
        m = 0;
        for (i = 0; i < 16; i++)
            if (pfx_ui_mask >> i & 1u)
                m |= 1u << WHITE_KEY[i];
        return m;
    }
    if (mix_key_leds(&m))
        return m;
    if (pat_key_leds(&m))
        return m;
    if ((page == PG_SEQ || opt[OPT_LEDS] == 1) && eng_seq_leds(&m, page == PG_SEQ, fractf(tsec * 2.2f) < 0.6f))
        return m;
    if (opt[OPT_LEDS] == 2) {                    /* LEDS SCALE (0.4.0): the keys in the scale lit, a played one dark */
        int k, n;
        for (m = 0, k = 0; k < H1_NKEYS; k++) {
            n = 53 + k + 12 * st.octave;
            if (st.keys[1] ? scale_snap(n) == n : n % 12 == st.keys[0] % 12)
                m |= 1u << k;                    /* (CHROM: every key is in it, so the roots alone) */
        }
        return m ^ eng_sounding_lo();
    }
    if (opt[OPT_LEDS] == 3)                      /* FULL: every key lit, a played one dark */
        return ((1u << H1_NKEYS) - 1u) ^ eng_sounding_lo();
    return eng_sounding_lo();
}

/* the keys' two dimmer levels (SETUP's LEDS): all of them, or the whites of steps 1, 5, 9 and 13 */
SMALL void h1_key_glow(uint32_t *mid, uint32_t *low)
{
    uint32_t beats = 1u << WHITE_KEY[0] | 1u << WHITE_KEY[4] | 1u << WHITE_KEY[8] | 1u << WHITE_KEY[12];
    uint32_t all, lit;
    int m;
    if (mix_open == 2 || set_open || boot_stage) {
        *mid = *low = 0u;
        return;
    }
    if (btn_held >> H1_BTN_FX & 1u) {
        int i;
        uint32_t wm = 0;
        lit = h1_key_leds();
        for (i = 0; i < 16; i++)
            wm |= 1u << WHITE_KEY[i];
        *mid = wm & ~lit;
        *low = 0u;
        return;
    }
    all = (1u << H1_NKEYS) - 1u;
    lit = h1_key_leds();
    if (pt_mode == PM_GRID && !(btn_held >> H1_BTN_SEQ & 1u) && !sqi.live) {
        uint32_t gm = 0, gl = 0;
        int i;
        for (i = 0; i < 16; i += 4)
            if (pt_page * 16 + i < sqi.len)
                gl |= 1u << WHITE_KEY[i];
        if (pt_drums()) {
            for (i = 0; i < 16; i++) {
                int s = pt_page * 16 + i;
                if (s < sqi.len && (sq_step(sqi.sel, s)->flags & SQF_TRIG))
                    gm |= 1u << WHITE_KEY[i];
            }
        }
        *mid = gm & ~lit;
        *low = gl & ~(lit | *mid);
        return;
    }
    m = opt[OPT_LEDS];
    *mid = (m == 4 ? all : m == 6 ? beats : 0u) & ~lit;
    *low = (m == 5 ? all : m == 7 ? beats : 0u) & ~lit;
}

SMALL uint32_t h1_button_leds(void)
{
    static const int8_t PAGE_BTN[PG_BUTTONS] = {H1_BTN_HOME, H1_BTN_FX, H1_BTN_SEL, H1_BTN_ENV, H1_BTN_LFO, H1_BTN_GLO, H1_BTN_ARP, H1_BTN_SEQ};
    uint32_t m = 0;
    int blink = fractf(tsec * 2.5f) < 0.5f;
    if (boot_button_leds(&m) || set_button_leds(&m))
        return m;
    if (page != PG_HOME && page < PG_BUTTONS)
        m |= 1u << PAGE_BTN[page];
    else if (page >= PG_BUTTONS && blink)
        m |= 1u << H1_BTN_GLO;
    if (st.ip[st.inst].arp[0] && (page == PG_ARP || vis.beat < 0.25f))
        m |= 1u << H1_BTN_ARP;
    sq_info(&sqi);
    if (mix_open == 2) {
        m |= blink ? (1u << H1_BTN_GLO) : 0u;
        if (mix_tab > 0) m |= 1u << H1_BTN_OCTDN;
        if (mix_tab < 3) m |= 1u << H1_BTN_OCTUP;
        if (st.keys[3]) m |= 1u << H1_BTN_SEL;
        if (seq.playing) m |= 1u << H1_BTN_PLAY;
        if (sqi.live == 1) m |= 1u << H1_BTN_REC;
        else if (sqi.live == 2 && blink) m |= 1u << H1_BTN_REC;
        return m;
    }
    if (mix_open == 1) {
        if (!mix_trk_page || blink) m |= 1u << H1_BTN_EDIT;
        if (st.keys[3]) m |= 1u << H1_BTN_SEL;
        if (seq.playing) m |= 1u << H1_BTN_PLAY;
        if (sqi.live == 1) m |= 1u << H1_BTN_REC;
        else if (sqi.live == 2 && blink) m |= 1u << H1_BTN_REC;
        if (st.octave < 0) m |= 1u << H1_BTN_OCTDN;
        if (st.octave > 0) m |= 1u << H1_BTN_OCTUP;
        return m;
    }
    if (st.inst == 7 && urch_fm_page > 0 && page == PG_HOME)
        m |= 1u << H1_BTN_EDIT;
    if (st.inst == 15 && bush_edit_tab > 0 && page == PG_HOME)
        m |= 1u << H1_BTN_EDIT;
    if (pt_mode == PM_NOTES) m |= 1u << H1_BTN_EDIT;
    if (pt_mode == PM_EUCLID) {
        m |= (1u << H1_BTN_SEQ) | (1u << H1_BTN_ARP);
        if (euc_page || blink)
            m |= 1u << H1_BTN_EDIT;
    }
    if (pt_mode == PM_SONG) {
        m |= (1u << H1_BTN_SEQ) | (1u << H1_BTN_REC);
        if (song_mute_edit && blink)
            m |= 1u << H1_BTN_EDIT;
    }
    if (pt_erase || (pt_mode == PM_GRID && pt_latch >= 0))
        m = (m & ~(1u << H1_BTN_EDIT)) | (blink ? (1u << H1_BTN_EDIT) : 0u);
    if (st.keys[3]) m |= 1u << H1_BTN_SEL;
    if (pt_mode == PM_NOTES) m = (m & ~(1u << H1_BTN_SEL)) | (blink ? (1u << H1_BTN_SEL) : 0u);
    if (seq.playing) m |= 1u << H1_BTN_PLAY;
    if (pt_mode == PM_GRID || pt_mode == PM_NOTES) m |= 1u << H1_BTN_SEQ;
    if (sqi.live == 1) m |= 1u << H1_BTN_REC;
    else if (sqi.live == 2 && blink) m |= 1u << H1_BTN_REC;
    if (pt_mode == PM_GRID) {
        if (pt_page > 0) m |= 1u << H1_BTN_OCTDN;
        if ((pt_page + 1) * 16 < sqi.len) m |= 1u << H1_BTN_OCTUP;
    } else {
        if (st.octave < 0) m |= 1u << H1_BTN_OCTDN;
        if (st.octave > 0) m |= 1u << H1_BTN_OCTUP;
    }
    return m;
}

/* ---- saved state ------------------------------------------------------------------------ */
SMALL int h1_state_dirty(void) { return dirty && now - dirty_ms > 1500u; }
SMALL int h1_state_asked(void) { return save_asked; }
SMALL void h1_state_saved(void) { dirty = save_asked = 0; }
