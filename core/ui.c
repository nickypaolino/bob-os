/* BOB-OS V08 — Panel UI & Elektron Page Controller (core/ui.c).
 * Compiled at -Os via app/fm1.toml `os = ["../core/ui*.c", "../core/gfx.c"]`.
 *
 * Preserves ALL V07 hardware-verified wins (Veto Wall):
 *  - SELECT = universal active track volume + crisp Zone-2 toast everywhere (modal on TRIG/COND; no-op on SONGS)
 *  - Instant 0 ms HOME nav + 700 ms hold panic (HUSH)
 *  - Spacious 2-pill headers: FLTR | AMP (ENV), FX | PUMP | MASTER (FX), ARP | KEYS (ARP)
 *  - Spacious 5-pill GLO header: SYS | PLAY | MIDI | SET | RST (3.0 s SAVE hold on ALL RESET)
 *  - Pure SEL = TRACKS toggle; strict silkscreen legends only; zero unsupported glyphs. */
#include "internal.h"
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute push (__attribute__((minsize)), apply_to = function)
#endif
#include "seq.h"
#include "ui_seq.h"
#include "drums.h"
#include "juno.h"
#include "bass_voice.h"
#include "mach_synth.h"
#include "mach_stab.h"
#include "reverb.h"

void ui_draw_fltr_amp_canvas(const TrackStrip *ts, int tab, int sus, f32 intro, f32 dt);
void ui_draw_lfo_canvas(const TrackStrip *ts, f32 lfo_ph, f32 lfo_val, f32 intro);

/* ---- page & parameter definitions ----------------------------------------------------- */
static const char *const O_ARPMODE[] = {"OFF", "UP", "DOWN", "UPDN", "RAND", "ORDER", "CHORD"};
static const char *const O_RATE[]    = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
static const char *const O_SHAPE[]   = {"SINE", "TRI", "RAMP", "SQR", "RND", "DRIFT"};
static const char *const O_TARGET[]  = {"CUT", "PITCH", "K1", "K2", "K3", "K4", "AMP", "PAN"};
static const char *const O_FTYPE[]   = {"LP2", "LP4", "BP", "HP2", "DJ"};
static const char *const O_TIME[]    = {"1/32", "1/16", "1/8T", "1/8", "3/16", "1/4", "3/8", "1/2"};
static const char *const O_ROOT[]    = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const O_SCALE[]   = {"CHROM", "MAJOR", "MINOR", "PENTA", "MPENT", "BLUES", "DORIAN", "WHOLE"};
static const char *const O_ONOFF[]   = {"OFF", "ON"};
static const char *const O_CLICK[]   = {"REC", "ON", "OFF"};
static const char *const O_RESET[]   = {"OFF", "TRK", "PAT", "ALL"};
static const char *const O_HOLD[]    = {"OFF", "ON", "ARP"};
static const char *const O_CHAN[]    = {"ALL", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};
static const char *const O_MCH[]     = {"OFF", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16"};
static const char *const O_MROUTE[]  = {"INT", "EXT", "BOTH"};
static const char *const O_MCLK[]    = {"OFF", "SEND", "CONT"};
static const char *const O_MCC[]     = {"OFF", "KNOB", "PLK"};
static const char *const O_MPORTS[]  = {"USB+BT", "USB", "BT"};
static const char *const O_BEND[]    = {"OFF", "2", "12"};
static const char *const O_ONOFF_R[] = {"ON", "OFF"};
static const char *const O_SCREEN[]  = {"AUTO", "FAST", "SAFE"};
static const char *const O_LEDS[]    = {"PLAYED", "SCALE", "NO BEAT", "ALL LO", "ALL MED", "ALL HI"};
static const char *const O_NONE[]    = {""};        /* (a knob with nothing on it; OPT_FX waits for the new effects) */
static const char *const O_MAXVOL[]  = {"100%", "90%", "80%", "70%", "60%", "50%", "40%", "30%", "20%", "10%", "OFF"};
static uint8_t no_knob;
static const char *const O_KEYVEL[]  = {"127", "112", "96", "80", "64", "48", "32", "16"};
static const char *const O_VOICE[]   = {"POLY", "MONO", "LEGATO"};
static const char *const O_RECSTART[]= {"KEY", "PLAY"};
static const char *const O_RVB[RVB_NTYPE] = {"OFF", "HALL", "SPRING", "ELEK"};
static const char *const O_CHORUS[4] = {"OFF", "I", "II", "I+II"};

const PageDef pages[NPAGE] = {
    {"HOME",   {{0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}}},
    {"FX",     {{"TONE", PK_PCT, 100, 0, -50, 0}, {"ECHO", PK_PCT, 100, 0, 0, 0},
                {"VERB", PK_PCT, 100, 0, 0, 0}, {"TIME", PK_ENUM, 7, 0, 0, O_TIME}}},
    {"KEYS",   {{"ROOT", PK_ENUM, 11, 0, 0, O_ROOT}, {"SCALE", PK_ENUM, 7, 0, 0, O_SCALE},
                {"TRANSP", PK_INT, 24, 0, -TRANS_MID, 0}, {"KEY VEL", PK_ENUM, 7, 0, 0, O_KEYVEL}}},
    {"AMP",    {{"ATK", PK_PCT, 100, 0, 0, 0}, {"DEC", PK_PCT, 100, 0, 0, 0},
                {"REL", PK_PCT, 100, 0, 0, 0}, {"DRIVE", PK_PCT, 100, 0, 0, 0}}},
    {"LFO",    {{"WAVE", PK_ENUM, 5, 0, 0, O_SHAPE}, {"SPEED", PK_PCT, 100, 0, 0, 0},
                {"DEPTH", PK_PCT, 100, 0, -50, 0}, {"DEST", PK_ENUM, 7, 0, 0, O_TARGET}}},
    {"SYS",    {{"TEMPO", PK_INT, 240, 40, 0, 0}, {"ARP SWG", PK_PCT, 100, 0, 0, 0},
                {"TUNE", PK_PCT, 100, 0, -50, 0}, {"CLICK", PK_ENUM, 2, 0, 0, O_CLICK}}},
    {"ARP",    {{"MODE", PK_ENUM, 6, 0, 0, O_ARPMODE}, {"RATE", PK_ENUM, 5, 0, 0, O_RATE},
                {"RANGE", PK_INT, 4, 1, 0, 0}, {"GATE", PK_PCT, 100, 5, 0, 0}}},
    {"MIDI",   {{"CHAN", PK_ENUM, 16, 0, 0, O_CHAN}, {"BEND", PK_ENUM, 2, 0, 0, O_BEND},
                {"WHEEL", PK_ENUM, 1, 0, 0, O_ONOFF}, {"PEDAL", PK_ENUM, 1, 0, 0, O_ONOFF}}},
    {"SET",    {{"ANIM", PK_ENUM, 1, 0, 0, O_ONOFF_R}, {"SCREEN", PK_ENUM, 2, 0, 0, O_SCREEN},
                {"LEDS", PK_ENUM, 5, 0, 0, O_LEDS}, {"BRIGHT", PK_PCT, 100, 20, 0, 0}}},
    {"PLAY",   {{"GLIDE", PK_PCT, 100, 0, 0, 0}, {"HOLD", PK_ENUM, 2, 0, 0, O_HOLD},
                {"", PK_ENUM, 0, 0, 0, O_NONE}, {"VOICE", PK_ENUM, 2, 0, 0, O_VOICE}}},
    {"RST",    {{"RESET", PK_ENUM, 3, 0, 0, O_RESET}, {"MAX VOL", PK_ENUM, 10, 0, 0, O_MAXVOL},
                {"REC ST", PK_ENUM, 1, 0, 0, O_RECSTART}, {"PERF", PK_ENUM, 1, 0, 0, O_ONOFF}}},
    {"FILTER", {{"CUTOFF", PK_PCT, 100, 0, 0, 0}, {"RESO", PK_PCT, 100, 0, 0, 0},
                {"F.ENV", PK_PCT, 100, 0, -50, 0}, {"TYPE", PK_ENUM, 4, 0, 0, O_FTYPE}}},
    {"VERB",   {{"TYPE", PK_ENUM, RVB_NTYPE - 1, 0, 0, O_RVB}, {"DECAY", PK_PCT, 100, 0, 0, 0},
                {"DAMP", PK_PCT, 100, 0, 0, 0}, {"LOW CUT", PK_ENUM, 9, 0, 0, rvb_cut_name}}},
    {"BUS",    {{"FILTER", PK_PCT, 100, 0, -50, 0}, {"RESO", PK_PCT, 100, 0, 0, 0},
                {"CHORUS", PK_ENUM, 3, 0, 0, O_CHORUS}, {"CH.AMT", PK_PCT, 100, 0, 0, 0}}},
    {"ECHO",   {{"TIME", PK_PCT, 100, 0, 0, 0}, {"FB", PK_PCT, 115, 0, 0, 0},
                {"TONE", PK_PCT, 100, 0, 0, 0}, {"WOW", PK_PCT, 100, 0, 0, 0}}},
};
/* build.sh writes the commit here, so RST shows which build is really on the unit */
#if defined(__has_include)
#if __has_include("build_id.gen.h")
#include "build_id.gen.h"
#endif
#endif
#ifndef H1_BUILD_ID
#define H1_BUILD_ID "DEV"
#endif

static uint8_t reset_pick, perf_on;
int ui_perf_on(void) { return perf_on; }          /* (the tests) */
static const uint8_t FX_SLOT[4] = {3, 0, 2, 1};

static int active_inst(void) { return seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u].inst; }

/* AMP on a drum: K3 is what DRIVE sounds like. On the 303: his ACCENT, ACCENT DECAY, SLIDE and DRIVE. */
static const ParamDef AMP_DRUM_TYPE = {"TYPE", PK_ENUM, 6, 0, 0, dr_dist_name};
static const ParamDef AMP_303[3] = {{"ACCENT", PK_PCT, 100, 0, 0, 0}, {"A.DEC", PK_PCT, 100, 0, 0, 0}, {"SLIDE", PK_PCT, 100, 0, 0, 0}};
static const ParamDef AMP_BASS[2] = {{"SUS", PK_PCT, 100, 0, 0, 0}, {"REL", PK_PCT, 100, 0, 0, 0}};     /* FMini-1's, then SLIDE and DRIVE as the 303's */

/* The JUNO's own panel: its high-pass switch, its envelope */
static const ParamDef FLTR_HPF = {"HPF", PK_ENUM, 3, 0, 0, juno_hpf_name};
static const ParamDef AMP_JUNO[4] = {{"ATK", PK_PCT, 100, 0, 0, 0}, {"DEC", PK_PCT, 100, 0, 0, 0},
                                     {"SUS", PK_PCT, 100, 0, 0, 0}, {"REL", PK_PCT, 100, 0, 0, 0}};
static const ParamDef AMP_STAB[4] = {{"ATK", PK_PCT, 100, 0, 0, 0}, {"SUB", PK_PCT, 100, 0, 0, 0},
                                     {"STEREO", PK_PCT, 100, 0, 0, 0}, {"DRIVE", PK_PCT, 100, 0, 0, 0}};

static const ParamDef SPRING_RATE = {"RATE", PK_PCT, 100, 0, 0, 0};
static const ParamDef MIDI_OUT_P[4] = {
    {"CH",    PK_ENUM, 16, 0, 0, O_MCH},
    {"ROUTE", PK_ENUM,  2, 0, 0, O_MROUTE},
    {"CLK",   PK_ENUM,  2, 0, 0, O_MCLK},
    {"CC",    PK_ENUM,  2, 0, 0, O_MCC}
};
static const ParamDef MIDI_BT_P[4] = {
    {"BLE",   PK_ENUM,  1, 0, 0, O_ONOFF},
    {"PORTS", PK_ENUM,  2, 0, 0, O_MPORTS},
    {"",      PK_ENUM,  0, 0, 0, O_NONE},
    {"",      PK_ENUM,  0, 0, 0, O_NONE}
};
static uint8_t midi_sub;                         /* 0 = OUT (default), 1 = IN, 2 = BT */
static uint8_t midi_val_tmp[4];
static uint8_t bus_val_tmp[2];
static uint8_t echo_val_tmp[4];
static const char *const ECHO_DIV_S[7] = {"1/16", "1/16D", "1/8", "1/8D", "1/4", "1/4D", "1/2"};
static const char *const ECHO_MODE_S[ECHO_NMODE] = {"OFF", "TAPE", "PP", "MLT"};
static uint8_t midi_act_seen[NTRK];
static f32     midi_act_t[NTRK];
static int8_t  trk_oct[NTRK];                    /* per-track keyboard octave (-2..+2), synced into st.octave */

SMALL void ui_trk_oct_set(int8_t o)
{
    int8_t c = (int8_t)iclamp((int)o, -2, 2);
    st.octave = c;
    trk_oct[st.active_trk & 7u] = c;
}

SMALL void ui_trk_oct_sync(uint8_t t)
{
    st.octave = trk_oct[t & 7u];
}

/* Showcase pattern bass octaves apply ONLY to T5, and only while it holds a BASS */
static const int8_t PAT_BASS_OCT[4] = { -2, -2, -2, -1 };
SMALL static int8_t bass_oct(uint8_t pat)
{
    return pat < 4u && seq_live_pat(pat)->trk[4].inst == MACH_BASS ? PAT_BASS_OCT[pat] : 0;
}
SMALL void ui_trk_oct_pat(uint8_t pat)
{
    int i;
    for (i = 0; i < NTRK; i++) trk_oct[i] = 0;
    trk_oct[4] = bass_oct(pat);
    ui_seq_brush_clear(-1);
    st.octave = trk_oct[st.active_trk & 7u];
}

/* a chain or the queue went on to another pattern: T5 takes that one's bass octave, unless the player chose their own. No other track moves */
SMALL void ui_trk_oct_next(uint8_t from, uint8_t to)
{
    if (trk_oct[4] != bass_oct(from)) return;
    trk_oct[4] = bass_oct(to);
    if ((st.active_trk & 7u) == 4u) st.octave = trk_oct[4];
}

SMALL void ui_trk_oct_inst(uint8_t t, uint8_t inst)
{
    t &= 7u;
    ui_seq_brush_clear(t);                       /* (a new machine does not take the old one's note) */
    if (t == 4u && inst == MACH_BASS && !trk_oct[4]) {
        trk_oct[4] = PAT_BASS_OCT[ui_seq_pat() & 3u] * (ui_seq_pat() < 4u);
        if ((st.active_trk & 7u) == 4u) st.octave = trk_oct[4];
    }
    if ((t == 4u ? inst != MACH_BASS : inst == MACH_STAB || inst == MACH_JUNO || inst == MACH_SYNTH || inst == MACH_FM) && trk_oct[t] < 0) {
        trk_oct[t] = 0;
        if ((st.active_trk & 7u) == t) st.octave = 0;
    }
}

SMALL const ParamDef *page_param(int pg, int i)
{
    if (pg == PG_MIDI && midi_sub == 0u) return &MIDI_OUT_P[i & 3];
    if (pg == PG_MIDI && midi_sub == 2u) return &MIDI_BT_P[i & 3];
    if (active_inst() == MACH_JUNO || active_inst() == MACH_SYNTH) {
        if (pg == PG_ENV) return &AMP_JUNO[i & 3];
        if (active_inst() == MACH_JUNO && pg == PG_FLTR && (i & 3) == 3) return &FLTR_HPF;
    }
    if (active_inst() == MACH_STAB && pg == PG_ENV) return &AMP_STAB[i & 3];
    if (pg == PG_ENV && (i & 3) < 3) {
        int in = active_inst();
        if (in == MACH_BASS) {
            int a = seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u].algo;
            if (BASS_IS_303(a) || (i & 3) == 2) return &AMP_303[i & 3];
            return &AMP_BASS[i & 1];
        }
        if (DR_IS(in) && (i & 3) == DR_AMP_TYPE) return &AMP_DRUM_TYPE;
    }
    if (pg == PG_SPACE && (i & 3) == 3 && rvb_type == RVB_SPRING) return &SPRING_RATE;
    return &pages[pg < NPAGE ? pg : 0].p[i & 3];
}

/* Always edit active track's TrackStrip in st.trk[t] AND push to active pattern on write */
static TrackStrip *active_strip(void)
{
    uint8_t t = st.active_trk & 7u;
    const SeqPat *lp = seq_live_pat(ui_seq_pat());
    st.trk[t] = lp->trk[t].strip;
    return &st.trk[t];
}

static void record_trk_ov(const SeqPat *p, uint8_t t)
{
    const SeqTrack *tr;
    t &= 7u;
    tr = &p->trk[t];
    st.trk_ov_mask |= (uint8_t)(1u << t);
    st.trk_ov_inst[t] = tr->inst;
    st.trk_ov_algo[t] = tr->algo;
    st.trk_ov_lvl[t] = tr->level;
    st.trk[t] = tr->strip;
}

static void commit_active_strip(void)
{
    uint8_t p = ui_seq_pat();
    uint8_t t = st.active_trk & 7u;
    SeqPat *ep = seq_edit_pat(p);
    ep->trk[t].strip = st.trk[t];
    if (p == 0u) record_trk_ov(ep, t);
    seq_commit_pat(p);
}

SMALL uint8_t *page_value(int pg, int i)
{
    InstParams *ip = &st.ip[st.inst < NINST ? st.inst : 0];
    TrackStrip *ts = active_strip();
    switch (pg) {
    case PG_ARP:   return &ip->arp[i & 3];
    case PG_FLTR:  return &ts->flt[i & 3];
    case PG_ENV:   return &ts->amp[i & 3];
    case PG_LFO:   return &ts->lfo[i & 3];
    case PG_FX: {
        uint8_t *m = eng_master_fx();
        uint8_t s = FX_SLOT[i & 3];
        return m ? &m[s] : &ip->fx[s];
    }
    case PG_KEYS:  return i == 0 ? &st.keys[0] : i == 1 ? &st.keys[1] : i == 2 ? &opt[OPT_TRANS] : &opt[OPT_KEYVEL];
    case PG_GLO:   return i == 3 ? &st.seq[5] : &st.glo[i & 3];
    case PG_MIDI:
        if (midi_sub == 0u) {
            const SeqChain *ch = seq_chain_live();
            uint8_t cfg = ch->midi_cfg[st.active_trk & 7u];
            int k = i & 3;
            midi_val_tmp[0] = MIDI_CFG_CH(cfg);
            midi_val_tmp[1] = MIDI_CFG_MODE(cfg);
            midi_val_tmp[2] = ch->midi_g[0] & 3u;
            midi_val_tmp[3] = (ch->midi_g[0] >> 2) & 3u;
            return &midi_val_tmp[k];
        }
        if (midi_sub == 2u) {
            const SeqChain *ch = seq_chain_live();
            uint8_t pm = ch->midi_g[1] & (MIDI_PORT_USB | MIDI_PORT_BLE);
            midi_val_tmp[0] = (ch->midi_g[1] & MIDI_BLE_BOOT) ? 1u : 0u;
            midi_val_tmp[1] = pm == MIDI_PORT_USB ? 1u : pm == MIDI_PORT_BLE ? 2u : 0u;
            midi_val_tmp[2] = 0u;
            midi_val_tmp[3] = 0u;
            return &midi_val_tmp[i & 3];
        }
        return &opt[i & 3];
    case PG_SETUP: return i == 0 ? &opt[OPT_ANIM] : i == 1 ? &opt[OPT_SCREEN] : i == 2 ? &opt[OPT_LEDS] : &st.glo[3];
    case PG_PLAY:  return i == 0 ? &st.keys[2] : i == 1 ? &st.keys[3] : i == 2 ? &no_knob : &opt[OPT_VOICE];
    case PG_RESET: return i == 0 ? &reset_pick : i == 1 ? &opt[OPT_MAXVOL] : i == 2 ? &opt[OPT_RECSTART] : &perf_on;
    case PG_SPACE: return i == 0 ? &rvb_type : &rvb_knob[rvb_type < RVB_NTYPE ? rvb_type : 0][i - 1];
    case PG_MFLT:
        if (i < 2) return &mflt_knob[i];
        {
            const SeqChain *ch = seq_chain_live();
            bus_val_tmp[0] = ch->chorus_mode;
            bus_val_tmp[1] = ch->chorus_amt;
            return &bus_val_tmp[i - 2];
        }
    case PG_ECHO: {
        const SeqChain *ch = seq_chain_live();
        echo_val_tmp[0] = ch->echo_time;
        echo_val_tmp[1] = ch->echo_fb;
        echo_val_tmp[2] = ch->echo_tone;
        echo_val_tmp[3] = ch->echo_wow_pp & 0x7Fu;
        return &echo_val_tmp[i & 3];
    }
    default:       return &ts->src[i & 3];
    }
}

/* ---- UI state ------------------------------------------------------------------------- */
static int page = PG_HOME;
static uint32_t now, last_ms, frame_n;
static f32 tsec;
static Vis vis;
static f32 vk[4], vkv[4];
static uint32_t vrng = 0x9E3779B9u;
static f32 page_t = 9.0f;
static int active_col = 0;
static f32 active_col_t = 0.0f;
static f32 col_v[4], col_vv[4];
static char toast_s[28];
static f32 toast_t = 9.0f;
static f32 toast_dur = 1.25f;
static uint32_t ui_last_input_ms, last_draw_ms;
static uint8_t ui_throttled, ui_input_dirty, ui_frame_done_seen;
static f32 vol_t = 9.0f;
static int vol_seen = -1, glob_held = -1, master_raw = -1, edit_at = -1;
enum { RING_GLOBAL = 1, RING_INST, RING_CUSTOM };
static int ring_kind, ring_pct;
static H1Perf perf;
static f32 ring_t = 9.0f, ring_up = 9.0f;
#define RING_STAYS 0.9f

static uint32_t enc_ms[H1_NENC];
static uint8_t key_note[H1_NKEYS];
static uint8_t key_down[H1_NKEYS];
static uint32_t btn_held;
static uint32_t btn_ms[H1_NBTN];
static uint8_t btn_fired[H1_NBTN];
static uint8_t seq_used, fx_from, fx_opened;

static uint16_t pal[256];
static uint8_t pal_key[5];
static uint32_t prev_w[FB_W * FB_H / 4] H1_POOL;
#define prev_fb ((uint8_t *)prev_w)
static int force_full = 1;
#define RQ_MAX 512
static uint8_t rq[RQ_MAX][4];
static int rq_n, rq_i;
static uint32_t rq_bytes;
static int dirty, save_asked;
static uint32_t dirty_ms;

SMALL void h1_perf_set(const H1Perf *p) { perf = *p; }
SMALL int h1_frame_throttled(void) { return (int)ui_throttled; }
SMALL void h1_frame_done(uint32_t end_ms)
{
    ui_frame_done_seen = 1u;
    if (!ui_throttled) last_draw_ms = end_ms;
}
SMALL int h1_heavy_audio(void) { return perf.aud_avg >= 75u || perf.aud_max >= 98u; }
SMALL int ui_page(void) { return page; }
SMALL int ui_reset_armed(void) { return page == PG_RESET && reset_pick != 0; }
SMALL static void mark_dirty(void) { dirty = 1; dirty_ms = now; }
SMALL void h1_state_touch(void) { mark_dirty(); }

/* ---- text helpers --------------------------------------------------------------------- */
APART static char *put_s(char *d, const char *s)
{
    while (*s) *d++ = *s++;
    *d = 0;
    return d;
}
APART static char *put_i(char *d, int v)
{
    char b[8];
    int n = 0;
    if (v < 0) { *d++ = '-'; v = -v; }
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 7);
    while (n) *d++ = b[--n];
    *d = 0;
    return d;
}

SMALL static void toast(const char *a, int num, int has_num, const char *b)
{
    char *d = toast_s;
    if (a) d = put_s(d, a);
    if (has_num) d = put_i(d, num);
    if (b) put_s(d, b);
    toast_t = 0.0f;
    toast_dur = ((toast_s[0] == 'M' && toast_s[1] == 'O' && toast_s[2] == 'T') ||
                 (toast_s[0] == 'S' && toast_s[1] == 'O' && toast_s[2] == 'N' && toast_s[3] == 'G'))
                ? 2.05f : 1.25f;
    ui_input_dirty = 1u;
}

static SMALL void fit_text(f32 cx, f32 y, const char *s, f32 size, f32 max_w, f32 a)
{
    f32 w = g_text_w(s, size);
    if (w > max_w && w > 0.1f) {
        f32 ns = size * max_w / w;
        y += (size - ns) * 0.5f;
        size = ns;
    }
    g_text(cx, y, s, size, maxf(1.3f, size * 0.13f), a, 1);
}

static SMALL int page_lock_slot(int pg, int i)
{
    if (pg == PG_FLTR)
        return i == 0 ? SQLP_CUTOFF : i == 1 ? SQLP_RESO : i == 2 ? SQLP_FENV : SQLP_FTYPE;
    if (pg == PG_ENV)
        return i == 0 ? SQLP_ATTACK : i == 1 ? SQLP_DECAY : i == 2 ? SQLP_DTYPE : SQLP_DRIVE;
    if (pg == PG_LFO)
        return i == 0 ? SQLP_LFO_WAVE : i == 1 ? SQLP_LFO_SPD : i == 2 ? SQLP_LFO_DEP : SQLP_LFO_DEST;
    return -1;
}

static SMALL int page_disp_raw(int pg, int i)
{
    int sl = page_lock_slot(pg, i);
    if (sl >= 0) {
        int hv = ui_seq_hold_lock_val(st.active_trk & 7u, (uint8_t)sl);
        if (hv >= 0) return hv;
        int lv = ui_seq_live_lock_val(st.active_trk & 7u, (uint8_t)sl);
        if (lv >= 0) return lv;
    }
    return (int)*page_value(pg, i);
}

static SMALL f32 col_target(int pg, int i)
{
    const ParamDef *p = page_param(pg, i);
    f32 tgt = p->max > p->min ? (f32)(page_disp_raw(pg, i) - p->min) / (f32)(p->max - p->min) : 0.0f;
    if ((pg == PG_RESET && i == 1) || (pg == PG_KEYS && i == 3))
        tgt = 1.0f - tgt;
    return tgt;
}

static APART void value_text(int pg, int i, char *out)
{
    const ParamDef *p = page_param(pg, i);
    int v = page_disp_raw(pg, i);
    if (pg == PG_SPACE && i && !rvb_type) {        /* OFF: nothing to turn */
        put_s(out, "-");
        return;
    }
    if (pg == PG_ECHO) {
        const SeqChain *ch = seq_chain_live();
        uint8_t em = ch->fx_flags & ECHO_FLAG_MODE_MASK;
        if (em == ECHO_OFF) {
            put_s(out, "-");
            return;
        }
        if (i == 0) {
            if (!(ch->fx_flags & ECHO_FLAG_FREE)) {
                int idx = v >= 100 ? 6 : (v * 7) / 101;
                put_s(out, ECHO_DIV_S[idx]);
            } else {
                int ms = 40 + (v * (em == ECHO_RE_PP ? 516 : 1072) + 50) / 100;
                char *d = put_i(out, ms);
                put_s(d, "MS");
            }
            return;
        }
    }
    if (pg == PG_MFLT && !i && v == 50) {
        put_s(out, "OFF");
        return;
    }
    if (pg == PG_ENV && i == 1 && v >= 95 && active_inst() != MACH_BASS && active_inst() != MACH_JUNO && active_inst() != MACH_SYNTH && active_inst() != MACH_STAB && active_inst() != MACH_FM) {
        put_s(out, "INF");
        return;
    }
    if (p->kind == PK_ENUM) {
        if (pg == PG_LFO && i == 3 && v >= 2 && v <= 5)
            put_s(out, h1_src_name(active_inst(), seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u].algo, v - 2));
        else
            put_s(out, p->opts[v <= p->max ? v : 0]);
    } else {
        int shown = v + p->show_off;
        char *d = out;
        if (p->show_off < 0 && shown > 0) *d++ = '+';
        put_i(d, shown);
    }
}

int h1_ui_edit_held(void) { return (btn_held & (1u << H1_BTN_EDIT)) != 0u; }

static int8_t enc_dir[H1_NENC];
int h1_ui_accel(int enc, int d)
{
    uint32_t gap = now >= enc_ms[enc] ? (now - enc_ms[enc]) : 999u;
    int8_t dir = (int8_t)(d > 0 ? 1 : (d < 0 ? -1 : 0));
    int m = 1, ad = d < 0 ? -d : d;
    /* Accelerate ONLY on fast continuous spin in the same direction; single detent ticks & reversals
     * always step exact +/-1 cleanly with zero overshoot or stuck jumps. */
    if (dir != 0 && dir == enc_dir[enc]) {
        if (ad >= 3 || (gap > 0u && gap < 22u)) m = 4;
        else if (ad == 2 || (gap > 0u && gap < 55u)) m = 2;
    }
    enc_ms[enc] = now;
    enc_dir[enc] = dir;
    return d * m;
}
#define accel h1_ui_accel

/* Zero-Stutter Continuous Knob Acceleration + Elektron-style Hold EDIT Coarse Snap:
 *  - coarse != 0 (Hold EDIT + K1..K4): jumps straight to next/prev musical stop in marks[].
 *  - coarse == 0 (normal spin): 100% buttery continuous 1:1 tracking with zero 140 ms catch stutter! */
int h1_ui_step_snap(int enc, int cur, int d, int lo, int hi, int coarse, const int *marks, int nmarks)
{
    int i;
    if (d == 0) return iclamp(cur, lo, hi);
    if (coarse && marks && nmarks > 0) {
        if (d > 0) {
            for (i = 0; i < nmarks; i++)
                if (marks[i] > cur) return iclamp(marks[i], lo, hi);
            return hi;
        } else {
            for (i = nmarks - 1; i >= 0; i--)
                if (marks[i] < cur) return iclamp(marks[i], lo, hi);
            return lo;
        }
    }
    {
        int step = (enc >= 0 && enc < H1_NENC) ? h1_ui_accel(enc, d) : d;
        return iclamp(cur + step, lo, hi);
    }
}

static void sync_hand_from_track(void)
{
    uint8_t t = ui_seq_trk() & 7u;
    const SeqPat *lp = seq_live_pat(ui_seq_pat());
    const SeqTrack *tr = &lp->trk[t];
    st.active_trk = t;
    st.octave = trk_oct[t];
    st.trk[t] = tr->strip;
    if (tr->inst != st.inst && tr->inst < NINST) {
        st.inst = tr->inst;
        eng_post(EV_INST, st.inst);
    }
    st.ip[st.inst].algo = tr->algo;
    st.ip[st.inst].mix[IP_CUT] = (uint8_t)(100u - (tr->level <= 100u ? tr->level : 100u));
}

static APART void open_page(int pg)
{
    int i;
    if (page == pg) pg = PG_HOME;
    if (page == PG_RESET || pg == PG_RESET) reset_pick = 0;
    page = pg;
    page_t = 0.0f;
    active_col_t = 0.0f;
    toast_t = 9.0f;
    if (pg != PG_HOME)
        for (i = 0; i < 4; i++) {
            col_v[i] = col_target(pg, i);
            col_vv[i] = 0.0f;
        }
}

static int is_glo_tab(int pg)
{
    return pg == PG_GLO || pg == PG_PLAY || pg == PG_MIDI || pg == PG_SETUP || pg == PG_RESET;
}
static int glo_tab_next(int pg)
{
    switch (pg) {
    case PG_GLO:   return PG_PLAY;
    case PG_PLAY:  return PG_MIDI;
    case PG_MIDI:  return PG_SETUP;
    case PG_SETUP: return PG_RESET;
    default:       return PG_GLO;
    }
}

static APART void seq_page(int btn)
{
    int pg = btn == H1_BTN_FX ? PG_FX : btn == H1_BTN_ENV ? PG_FLTR : btn == H1_BTN_LFO ? PG_LFO :
             btn == H1_BTN_GLO ? PG_GLO : PG_ARP;
    if (btn == H1_BTN_FX && page == PG_SPACE) { page = PG_HOME; open_page(PG_MFLT); return; }
    if (btn == H1_BTN_FX && page == PG_MFLT)  { page = PG_HOME; open_page(PG_ECHO); return; }
    if (btn == H1_BTN_FX) {
        ui_seq_open_side(0);
        toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        return;
    }
    if (ui_seq_away() && btn == H1_BTN_GLO && is_glo_tab(page)) {
        int next = glo_tab_next(page);
        toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        open_page(next);
        return;
    }
    if (ui_seq_away() && btn == H1_BTN_ENV) {
        if (page == PG_FLTR) { page = PG_HOME; open_page(PG_ENV); return; }
        if (page == PG_ENV)  { page = PG_HOME; open_page(PG_FLTR); return; }
    }
    if (ui_seq_away() && btn == H1_BTN_ARP && page == PG_ARP) {
        ui_seq_return();
        toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        return;
    }
    if (ui_seq_away() && btn == H1_BTN_LFO && page == PG_LFO) {
        TrackStrip *ts = active_strip();
        static const char *const LM[LFO_NMODES] = {"LFO FREE", "LFO TRIG", "LFO ONE"};
        int hv = ui_seq_hold_lock_val(st.active_trk & 7u, SQLP_LFO_MODE);
        uint8_t cur_m = hv >= 0 ? (uint8_t)hv : ts->lfo_mode;
        uint8_t nm = (uint8_t)((cur_m + 1u) % LFO_NMODES);
        if (ui_seq_hold_lock_set(SQLP_LFO_MODE, nm) || ui_seq_live_lock_set(SQLP_LFO_MODE, nm)) {
            toast(LM[nm], 0, 0, 0);
            mark_dirty();
            return;
        }
        ts->lfo_mode = nm;
        commit_active_strip();
        toast(LM[ts->lfo_mode], 0, 0, 0);
        mark_dirty();
        return;
    }
    if (ui_seq_away() && page == pg) {
        ui_seq_return();
        toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        return;
    }
    ui_seq_leave();
    sync_hand_from_track();
    toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
    open_page(pg);
}

/* ---- Tap Tempo (Hold GLO + 4x key tap) ------------------------------------------------ */
#define TAP_GAP_MS 1500u
static uint32_t tap_ts[8], tap_last;
static uint8_t tap_n;
SMALL static void set_tempo(int bpm)
{
    uint8_t was = st.glo[0];
    st.glo[0] = (uint8_t)iclamp(bpm, 40, 240);
    if (st.glo[0] != was) seq_song_mark_dirty();
    toast(0, st.glo[0], 1, " BPM");
    mark_dirty();
}
SMALL static int glo_tap(void)
{
    uint32_t d = now - tap_last;
    if (tap_n && d < 180u) return 0;
    if (!tap_n || d > TAP_GAP_MS) tap_n = 0;
    else if (tap_n >= 2u) {
        uint32_t span = tap_ts[(tap_n - 1u) & 7u] - tap_ts[tap_n > 4u ? (tap_n - 4u) & 7u : 0u];
        uint32_t cnt = tap_n > 4u ? 3u : (uint32_t)(tap_n - 1u);
        uint32_t g = cnt ? span / cnt : d;
        if (d * 2u > g * 3u || d * 2u < g) tap_n = 0;
    }
    tap_ts[tap_n & 7u] = now;
    tap_last = now;
    if (++tap_n < 4u) return 0;
    {
        uint32_t win = tap_n > 4u ? 4u : (uint32_t)tap_n;
        uint32_t span = now - tap_ts[(tap_n - win) & 7u];
        if (!span) return 0;
        set_tempo((int)((60000u * (win - 1u) + span / 2u) / span));
    }
    return 1;
}

static const uint8_t UI_WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint16_t UI_SCALE_MASK[8] = {0xFFF, 0xAB5, 0x5AD, 0x295, 0x4A9, 0x4E9, 0x6AD, 0x555};

static int white_strip_note(int key)
{
    int raw_note = 53 + key + 12 * st.octave;
    if (st.chromatic || st.keys[1] == 0u)
        return iclamp(scale_snap(raw_note) + opt[OPT_TRANS] - TRANS_MID, 0, 127);
    /* In Global Elektron Mode with a scale active, map W1..W16 to 16 consecutive scale degrees! */
    {
        int wi = -1, i;
        for (i = 0; i < 16; i++) if (UI_WKEY[i] == key) { wi = i; break; }
        if (wi < 0)
            return iclamp(scale_snap(raw_note) + opt[OPT_TRANS] - TRANS_MID, 0, 127);
        {
            uint16_t mask = UI_SCALE_MASK[st.keys[1] < 8u ? st.keys[1] : 0u];
            int root = (int)(st.keys[0] % 12u);
            int n = 48 + root + 12 * st.octave;
            int cnt = 0;
            while (cnt < wi && n < 120) {
                n++;
                if (mask & (1u << (((n - root) % 12 + 12) % 12)))
                    cnt++;
            }
            return iclamp(n + opt[OPT_TRANS] - TRANS_MID, 0, 127);
        }
    }
}

/* ---- Keybed Input --------------------------------------------------------------------- */
SMALL static void chrm_to(int on);
SMALL void h1_key(int key, int down)
{
    int chrm;
    if (key < 0 || key >= H1_NKEYS) return;
    ui_last_input_ms = now;
    ui_input_dirty = 1u;
    eng_view_pat(ui_seq_pat());                  /* the keys play the pattern on the screen, stopped too */
    if (btn_held & (1u << H1_BTN_GLO)) {
        if (down) { btn_fired[H1_BTN_GLO] = 1; glo_tap(); return; }
        /* P0-5: always release sq_held[] if a SEQ/CHRM key is lifted while holding GLO! */
        (void)ui_seq_live(key, 0, 0, 0, btn_held);
        ui_seq_key_lost(key);
        if (!key_down[key]) return;
    }
    if (down && (btn_held & (1u << H1_BTN_SEQ))) seq_used = 1;
    if (ui_seq_mute_key(key, down, btn_held, now)) {
        btn_fired[H1_BTN_EDIT] = 1;
        if (down || !key_down[key]) return;
    }
    if (down && ui_seq_chrm_key(key, btn_held, &chrm)) {         /* BK11: a tap turns CHRM on, a tap turns it off */
        if (chrm >= 0) chrm_to(chrm);
        return;
    }
    {
        const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
        int snd_is_drum = (tr->inst == MACH_DT_SMP)
            ? dtsmp_sample_is_drum(tr->algo)
            : (tr->inst < NINST && mach_meta[tr->inst].def_drum_bus != 0u);
        /* Hardening #1 (ENG_IS_DRUM): drum sounds bypass scale_snap and OPT_TRANS, keep velocity/accent;
         * CHROMATIC (BK11, or ARP | KEYS) pitches drums cleanly with full OCT-/+ range. */
        int play_note = snd_is_drum ? (st.chromatic ? iclamp(53 + key + 12 * st.octave, 0, 127) : 60) : white_strip_note(key);
        int key_vel = KEYVEL[opt[OPT_KEYVEL]];
        /* Live Acid/303 Accent: normal keys play clean vel=100; Hold EDIT + key fires screaming vel=127 Accent! */
        if (!tr->drum_bus && tr->inst < NINST && mach_meta[tr->inst].has_accent) {
            if (btn_held & (1u << H1_BTN_EDIT)) {
                key_vel = 127;
                btn_fired[H1_BTN_EDIT] = 1;
            } else if (opt[OPT_KEYVEL] == 0) {
                key_vel = 100;
            }
        }
        if (ui_seq_live(key, down, down ? play_note : 0, key_vel, btn_held)) {
            if (!down) ui_seq_key_lost(key);     /* (nor does a page's own light stay on) */
            return;
        }
        if (ui_seq_key(key, down, btn_held, now)) {
            if (fx_opened && ui_seq_punching()) {
                ui_seq_cancel_side_home();
                page = fx_from;
                fx_opened = 0;
            }
            if (down || !key_down[key]) return;
        }
        /* Global Juno BBD Chorus per-track toggle: W1..W8 on BUS (PG_MFLT) toggle T1..T8! */
        if (!ui_seq_active() && page == PG_MFLT &&
            !(btn_held & ((1u << H1_BTN_EDIT) | (1u << H1_BTN_REC) | (1u << H1_BTN_FX)))) {
            static const uint8_t BUS_WKEY[8] = {0, 2, 4, 6, 7, 9, 11, 12};
            int wi;
            for (wi = 0; wi < 8; wi++) {
                if (BUS_WKEY[wi] == (uint8_t)key) {
                    if (down) {
                        uint8_t t_a = st.active_trk & 7u;
                        const SeqChain *cl = seq_chain_live();
                        uint8_t base_c = (uint8_t)((cl->chorus_mask >> wi) & 1u);
                        if (wi == (int)t_a) {
                            int hv = ui_seq_hold_lock_val(t_a, SQLP_CHORUS);
                            int lv = hv >= 0 ? hv : ui_seq_live_lock_val(t_a, SQLP_CHORUS);
                            uint8_t next_c = (uint8_t)((lv >= 0 ? lv : (int)base_c) ^ 1);
                            if (ui_seq_hold_lock_set(SQLP_CHORUS, next_c) || ui_seq_live_lock_set(SQLP_CHORUS, next_c)) {
                                toast(next_c ? "CHORUS LOCK ON" : "CHORUS LOCK OFF", 0, 0, 0);
                                mark_dirty();
                                return;
                            }
                        }
                        {
                            SeqChain *cw = seq_chain_work();
                            cw->chorus_mask ^= (uint8_t)(1u << wi);
                            seq_chain_commit();
                            seq_song_mark_dirty();
                            mark_dirty();
                        }
                    }
                    if (down || !key_down[key]) return;
                    break;
                }
            }
        }
        /* The echo: W1..W4 pick OFF, TAPE, PP, MLT; W9 switches SYNC/FREE */
        if (!ui_seq_active() && page == PG_ECHO &&
            !(btn_held & ((1u << H1_BTN_EDIT) | (1u << H1_BTN_REC) | (1u << H1_BTN_FX)))) {
            static const uint8_t ECHO_WKEY[ECHO_NMODE + 1] = {0, 2, 4, 6, 14};
            int wi;
            for (wi = 0; wi <= (int)ECHO_NMODE; wi++) {
                if (ECHO_WKEY[wi] == (uint8_t)key) {
                    if (down) {
                        SeqChain *cw = seq_chain_work();
                        if (wi < (int)ECHO_NMODE) {
                            cw->fx_flags = (uint8_t)((cw->fx_flags & ~ECHO_FLAG_MODE_MASK) | (uint8_t)wi);
                        } else {
                            cw->fx_flags ^= ECHO_FLAG_FREE;
                        }
                        seq_chain_commit();
                        seq_song_mark_dirty();
                        mark_dirty();
                        for (wi = 0; wi < 4; wi++) { col_v[wi] = col_target(PG_ECHO, wi); col_vv[wi] = 0.0f; }
                    }
                    if (down || !key_down[key]) return;
                    break;
                }
            }
        }
        /* Proposal B Option 1: Global Elektron Mode on HOME/FLTR/AMP/LFO/FX! */
        if (!ui_seq_active() && ui_seq_global_key(key, down, btn_held, now)) {
            if (btn_held & (1u << H1_BTN_EDIT)) btn_fired[H1_BTN_EDIT] = 1;
            if (btn_held & (1u << H1_BTN_REC)) btn_fired[H1_BTN_REC] = 1;
            sync_hand_from_track();
            mark_dirty();
            if (down || !key_down[key]) return;  /* P0-4: never swallow key-up of held CHRM keys! */
        }
        if (down) {
            if (key_down[key]) return;
            key_down[key] = 1;
            key_note[key] = (uint8_t)play_note;
            eng_post_note(1, play_note, key_vel, 0);
        } else if (key_down[key]) {
            key_down[key] = 0;
            eng_post(EV_NOTE_OFF, key_note[key]);
        }
    }
}

SMALL void h1_midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t type = status & 0xF0u;
    if (opt[OPT_CHAN] && type >= 0x80u && type < 0xF0u && (status & 15u) != opt[OPT_CHAN] - 1u)
        return;
    if (type == 0xE0u) {
        if (opt[OPT_BEND])
            eng_bend = (f32)((int)((d2 & 127u) << 7 | (d1 & 127u)) - 8192) * (opt[OPT_BEND] == 1 ? 2.0f : 12.0f) * (1.0f / 8192.0f);
        return;
    }
    if (type == 0xB0u && d1 == 1) { if (opt[OPT_WHEEL]) eng_wheel = (f32)(d2 & 127u) * (1.0f / 127.0f); return; }
    if (type == 0xB0u && d1 == 64) { if (opt[OPT_PEDAL]) eng_post(EV_SUSTAIN, d2 >= 64u); return; }
    if (type == 0x90u && d2) {
        ui_last_input_ms = now;
        ui_input_dirty = 1u;
        if (ui_seq_live_midi(d1 & 127, 1, d2 & 127)) return;
        eng_post_note(1, d1 & 127, d2 & 127, 1);
    } else if (type == 0x80u || type == 0x90u) {
        if (ui_seq_live_midi(d1 & 127, 0, 0)) return;
        eng_post_note(0, d1 & 127, 0, 1);
    }
    else if (type == 0xB0u && d1 == 123) eng_post(EV_PANIC, 1);
    else if (type == 0xB0u && d1 >= 20 && d1 <= 23) {
        TrackStrip *ts = active_strip();
        const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
        ui_last_input_ms = now;
        ui_input_dirty = 1u;
        *h1_src_at(ts, tr->inst, tr->algo, d1 - 20) = (uint8_t)(((d2 & 127) *
            (h1_src_amp(tr->inst, tr->algo, d1 - 20) == DR_AMP_TYPE ? 6 : 100) + 63) / 127);
        commit_active_strip();
    }
}

/* ---- Master Volume Ring (GLOBAL only; Track/SELECT volume uses Zone-2 Toast!) --------- */
static SMALL f32 ring_value(int kind)
{
    int g = glob_held >= 0 ? glob_held : vol_seen;
    if (kind == RING_CUSTOM) return (f32)iclamp(ring_pct, 0, 100) * 0.01f;
    return (f32)(g < 0 ? 0 : g) * 0.001f;
}
SMALL static void ring_show(int kind)
{
    if (kind != ring_kind || ring_t >= RING_STAYS + 0.4f) {
        if (ring_t >= RING_STAYS + 0.4f) ring_up = 0.0f;
    }
    ring_kind = kind;
    ring_t = 0.0f;
}
SMALL void h1_vol_ring(const char *label, int pct)
{
    /* Zone-2 crisp volume toast (retired giant center RING_INST overlay per V07/V08 Veto Wall!) */
    char tb[28], *p;
    p = put_s(tb, label ? label : "VOL");
    p = put_s(p, " ");
    p = put_i(p, iclamp(pct, 0, 100));
    put_s(p, "%");
    h1_toast(tb);
}
SMALL int h1_volume_ring(void) { return ring_t < RING_STAYS + 0.4f ? ring_kind : 0; }
SMALL int h1_global_volume(void)
{
    int g = glob_held, e = edit_at;
    if (g < 0 && e >= 0 && (btn_held & (1u << H1_BTN_EDIT))) g = e;
    return g;
}

SMALL static void set_active_trk_vol(int v)
{
    uint8_t p = ui_seq_pat();
    uint8_t t = st.active_trk & 7u;
    SeqPat *ep = seq_edit_pat(p);
    char tb[28], *d;
    v = iclamp(v, 0, 100);
    ep->trk[t].level = (uint8_t)v;
    if (p == 0u) record_trk_ov(ep, t);
    seq_commit_pat(p);
    st.ip[ep->trk[t].inst].mix[IP_CUT] = (uint8_t)(100 - v);
    mark_dirty();
    d = put_s(tb, "T");
    d = put_i(d, (int)t + 1);
    d = put_s(d, " ");
    d = put_s(d, insts[ep->trk[t].inst]->name);
    d = put_s(d, " VOL ");
    d = put_i(d, v);
    put_s(d, "%");
    toast(tb, 0, 0, 0);
}

SMALL void h1_master(int level)
{
    int d, was = master_raw, from;
    level = iclamp(level, 0, 1000);
    master_raw = level;
    if (vol_seen < 0) { vol_seen = level; return; }
    d = level > vol_seen ? level - vol_seen : vol_seen - level;
    if (d < (vol_t < 1.2f ? 3 : 12)) return;
    from = vol_seen;
    vol_seen = level;
    vol_t = 0.0f;
    ui_last_input_ms = now;
    ui_input_dirty = 1u;
    if (btn_held & (1u << H1_BTN_EDIT)) {
        if (glob_held < 0) glob_held = edit_at >= 0 ? edit_at : was;
        btn_fired[H1_BTN_EDIT] = 1;
        ui_seq_edit_used();
        set_active_trk_vol(((level - 15) * 100 + 485) / 970);
        return;
    }
    if (glob_held >= 0) {
        int near = level > glob_held ? level - glob_held : glob_held - level;
        if (near <= 12 || (from <= glob_held && level >= glob_held) || (from >= glob_held && level <= glob_held)) {
            glob_held = -1; edit_at = -1;
        }
    }
    ring_show(RING_GLOBAL);
}

static APART void octave(int d)
{
    ui_trk_oct_set(d == 0 ? 0 : (int8_t)(st.octave + d));
    toast("OCT ", st.octave, 1, 0);
    if (st.octave > 0) { toast_s[4] = '+'; put_i(toast_s + 5, st.octave); }
    mark_dirty();
}

static APART void do_reset(int mode)
{
    int i;
    if (mode == 1) {                             /* TRK: reset active track's strip */
        uint8_t p = ui_seq_pat(), t = st.active_trk & 7u;
        SeqPat *ep = seq_edit_pat(p);
        strip_default(&ep->trk[t].strip, ep->trk[t].inst, ep->trk[t].algo);
        seq_commit_pat(p);
        sync_hand_from_track();
        toast("TRK RESET", 0, 0, 0);
        mark_dirty();
    } else if (mode == 2) {                      /* PAT: reset active pattern */
        uint8_t p = ui_seq_pat();
        SeqPat *ep = seq_edit_pat(p);
        for (i = 0; i < SQ_NTRK; i++) {
            int s;
            for (s = 0; s < SQ_NSTEP; s++) seq_step_clear(ep, (uint8_t)i, (uint8_t)s);
        }
        seq_commit_pat(p);
        toast("PAT CLEARED", 0, 0, 0);
        mark_dirty();
    } else if (mode == 3) {                      /* ALL: full factory reset */
        seq_play(0);
        for (i = 0; i < NINST; i++) {
            st.ip[i] = insts[i]->def;
            knobs_default(i, -1);
        }
        st.keys[0] = st.keys[1] = st.keys[2] = st.keys[3] = 0;
        st.glo[0] = 120; st.glo[1] = 0; st.glo[2] = 50; st.glo[3] = 100;
        st.octave = 0; st.hud = 0; st.active_trk = 0; st.chromatic = 0;
        st.trk_ov_mask = 0u;
        st.trk_ov_flags = 1u;                    /* boot clean into V08 Digitakt kit until a song is saved/loaded */
        for (i = 0; i < NTRK; i++) st.midi_cfg[i] = MIDI_CFG_DEFAULT(i);
        st.midi_g[0] = 0u;
        st.midi_g[1] = MIDI_PORT_USB | MIDI_PORT_BLE;
        if (eng_ble_fn) eng_ble_fn(0);
        midi_sub = 0u;
        for (i = 0; i < H1_NKEYS; i++) key_down[i] = 0u;
        for (i = 0; i < NOPT; i++) opt[i] = i == OPT_TRANS ? TRANS_MID : i == OPT_FX ? 1 : 0;
        opt_pack();
        seq_init();
        h1_upresets_clear_all();
        ui_seq_init();
        ui_trk_oct_pat(0);                       /* (after seq_init: it looks at T5's machine) */
        rvb_defaults();
        sync_hand_from_track();
        {
            uint8_t z[5] = {1, 0, 3, 0, 50};
            eng_master_put(z);
        }
        eng_midi_reset_paused();
        eng_post(EV_PANIC, 0);
        toast("ALL RESET", 0, 0, 0);
        mark_dirty();
    }
}

/* ---- Buttons -------------------------------------------------------------------------- */
#define FILL_HOLD_MS 180u
#define HOLD_USB 1000u

SMALL void h1_button(int btn, int down)
{
    if (btn < 0 || btn >= H1_NBTN) return;
    ui_last_input_ms = now;
    ui_input_dirty = 1u;
    if (!down) {
        int was = ui_seq_active();
        btn_held &= ~(1u << btn);
        {
            int r = ui_seq_button(btn, 0, btn_held);
            if (!was && ui_seq_active()) page = PG_HOME;
            if (r == 3) {                        /* after MASTER, SPACE */
                toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
                open_page(PG_SPACE);
            } else if (r == 2 && btn_fired[btn] == 4 &&
                       !(btn == H1_BTN_ARP && now - btn_ms[btn] > FILL_HOLD_MS)) {
                seq_page(btn);
            }
        }
        if (btn == H1_BTN_FX) fx_opened = 0;
        if (btn == H1_BTN_SEQ) {
            if (!seq_used && now - btn_ms[btn] < 380u && (btn_fired[btn] == 0 || btn_fired[btn] == 4)) {
                if (ui_seq_mode() == UISQ_NONE) {
                    ui_seq_toggle();
                    toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
                } else if (was && ui_seq_active()) {
                    int m = ui_seq_mode();
                    if (m == UISQ_TB3PO) {
                        ui_seq_tb3po_flip();
                    } else if (m != UISQ_GRID && m != UISQ_CHAIN) {
                        ui_seq_enter_grid();
                    } else if (m == UISQ_GRID && ui_seq_chromatic()) {
                        ui_seq_show_steps();
                        h1_toast("STEP GRID");
                    } else {
                        ui_seq_open_chain();
                    }
                }
            }
            return;
        }
        if (btn_fired[btn]) return;
        if (btn == H1_BTN_GLO) {
            int next = is_glo_tab(page) ? glo_tab_next(page) : PG_GLO;
            toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
            open_page(next);
        }
        if (btn == H1_BTN_HOME) {
            if (page == PG_RESET) toast_t = 9.0f;
            if (page == PG_HOME && st.chromatic && st.keys[3] != 0) eng_post(EV_UNLATCH, 0);
            toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        }
        if (btn == H1_BTN_SAVE) {
            if (page == PG_RESET && reset_pick == 3) {
                toast("HOLD SAVE 3S", 0, 0, 0);
            } else if (page == PG_RESET && reset_pick) {
                do_reset(reset_pick);
                reset_pick = 0;
                col_v[0] = col_vv[0] = 0.0f;
            } else if (page == PG_FX && eng_master_fx()) {
                if (now >= btn_ms[H1_BTN_SAVE] && (now - btn_ms[H1_BTN_SAVE]) >= 300u)
                    toast("FX SAVE CANCELLED", 0, 0, 0);
                else { ui_seq_open_songs(0); page = PG_HOME; }
            } else {
                dirty = save_asked = 1;
                dirty_ms = now - 5000u;
                ui_seq_open_songs(1);
                toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
            }
        }
        if (btn == H1_BTN_EDIT) {
            if (page == PG_FX && eng_master_fx() && (btn_held & (1u << H1_BTN_REC))) {
                ui_seq_pat_fx_reload();
                return;
            }
            if (!btn_fired[H1_BTN_EDIT] && page != PG_HOME) {
                if (ui_seq_away()) ui_seq_return();
                toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
                st.hud = 0;
                mark_dirty();
            }
        }
        return;
    }

    if (btn == H1_BTN_SEQ) seq_used = btn_held != 0;
    else if (btn_held & (1u << H1_BTN_SEQ)) seq_used = 1;
    if (btn == H1_BTN_EDIT) edit_at = master_raw;
    if (btn == H1_BTN_GLO) tap_n = 0;
    btn_held |= 1u << btn;
    btn_ms[btn] = now;
    btn_fired[btn] = 0;

    /* Hold EDIT + ENV = reset active track Filter/Amp to Machine default (Section 2.3) */
    if (btn == H1_BTN_ENV && (btn_held & (1u << H1_BTN_EDIT))) {
        uint8_t p = ui_seq_pat(), t = st.active_trk & 7u;
        SeqPat *ep = seq_edit_pat(p);
        TrackStrip def_ts;
        int i;
        strip_default(&def_ts, ep->trk[t].inst, ep->trk[t].algo);
        for (i = 0; i < 4; i++) {
            ep->trk[t].strip.flt[i] = def_ts.flt[i];
            ep->trk[t].strip.amp[i] = def_ts.amp[i];
        }
        seq_commit_pat(p);
        sync_hand_from_track();
        btn_fired[H1_BTN_EDIT] = 1;
        btn_fired[H1_BTN_ENV] = 1;
        toast("FLTR AMP RESET", 0, 0, 0);
        mark_dirty();
        return;
    }

    /* Hold GLO + EDIT = toggle PERF HUD */
    if (btn == H1_BTN_EDIT && (btn_held & (1u << H1_BTN_GLO))) {
        perf_on ^= 1;
        btn_fired[H1_BTN_GLO] = 1;
        btn_fired[H1_BTN_EDIT] = 1;
        return;                                  /* (no toast: the numbers come and go) */
    }

    /* Instant 0 ms HOME navigation from SEQ (V07 D7); preserve held step for Hold-Step P-locks on HOME */
    if (btn == H1_BTN_HOME && ui_seq_mode() != UISQ_NONE) {
        if (ui_seq_step_held()) {
            ui_seq_leave();
        } else {
            ui_seq_toggle();
            if (ui_seq_mode() != UISQ_NONE) ui_seq_toggle();
        }
        toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        btn_fired[btn] = 4;                      /* allows continued 700 ms hold to fire HUSH panic! */
        return;
    }

    {
        int was = ui_seq_active(), was_away = ui_seq_away();
        int r = ui_seq_button(btn, down, btn_held);
        if (r) {
            btn_fired[btn] = (r == 4 || r == 5) ? 1 : 4;
            if ((btn_held & (1u << H1_BTN_SEQ)) && !(btn == H1_BTN_SEQ && r == 4))
                btn_fired[H1_BTN_SEQ] = 4;
            if (r == 5) {
                sync_hand_from_track();
                toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
                open_page(PG_KEYS);
                return;
            }
            if ((!was || was_away) && ui_seq_active()) page = PG_HOME;
            return;
        }
    }
    if (btn == H1_BTN_PLAY) {
        ui_seq_on_play();
        btn_fired[btn] = 4;
        return;
    }
    switch (btn) {
    case H1_BTN_FX:
        fx_from = (uint8_t)page; fx_opened = 1;  /* PUMP, MASTER, VERB, BUS, ECHO (PG_FX waits: nothing opens it) */
        if (page == PG_SPACE) { page = PG_HOME; open_page(PG_MFLT); break; }
        if (page == PG_MFLT)  { page = PG_HOME; open_page(PG_ECHO); break; }
        ui_seq_open_side(1);
        toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        break;
    case H1_BTN_SEL:                             /* 2-Pill TRACKS | KEYS toggle (SEL 1st = TRACKS, 2nd = KEYS, 3rd = exit) */
        if (page == PG_KEYS) {
            toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        } else {
            ui_seq_open_tracks(1);
            toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
        }
        break;
    case H1_BTN_ENV:                             /* 2-Pill FLTR <-> AMP rotation (HOME exits) */
        if (page == PG_FLTR) { page = PG_HOME; open_page(PG_ENV); }
        else if (page == PG_ENV) { page = PG_HOME; open_page(PG_FLTR); }
        else open_page(PG_FLTR);
        break;
    case H1_BTN_LFO:
        if (page == PG_LFO) {
            TrackStrip *ts = active_strip();
            static const char *const LM[LFO_NMODES] = {"LFO FREE", "LFO TRIG", "LFO ONE"};
            int hv = ui_seq_hold_lock_val(st.active_trk & 7u, SQLP_LFO_MODE);
            uint8_t cur_m = hv >= 0 ? (uint8_t)hv : ts->lfo_mode;
            uint8_t nm = (uint8_t)((cur_m + 1u) % LFO_NMODES);
            if (ui_seq_hold_lock_set(SQLP_LFO_MODE, nm) || ui_seq_live_lock_set(SQLP_LFO_MODE, nm)) {
                toast(LM[nm], 0, 0, 0);
                mark_dirty();
                break;
            }
            ts->lfo_mode = nm;
            commit_active_strip();
            toast(LM[ts->lfo_mode], 0, 0, 0);
            mark_dirty();
        } else {
            open_page(PG_LFO);
        }
        break;
    case H1_BTN_ARP:                             /* Pure ARP toggle (Hold ARP in SEQ = FILL) */
        if (page == PG_ARP) page = PG_HOME;
        else open_page(PG_ARP);
        break;
    case H1_BTN_OCTDN:
        if ((btn_held & (1u << H1_BTN_EDIT)) && ui_seq_rec() >= 2 && ui_seq_live_undo()) {
            btn_fired[H1_BTN_EDIT] = 1;
            break;
        }
        octave((btn_held & (1u << H1_BTN_OCTUP)) ? 0 : -1);
        break;
    case H1_BTN_OCTUP: octave((btn_held & (1u << H1_BTN_OCTDN)) ? 0 : 1); break;
    default: break;
    }
}

static void (*usb_fn)(int on);
static int usb_host;
SMALL void h1_usb_host_fn(void (*fn)(int on)) { usb_fn = fn; }
SMALL int h1_usb_host(void) { return usb_host; }
SMALL const char *h1_toast_now(void) { return toast_t < toast_dur ? toast_s : ""; }

SMALL void h1_toast(const char *text)
{
    int i = 0;
    for (; text && *text && i < 24; text++) {
        char c = *text;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == '/' || c == '%' || c == ':'))
            c = ' ';
        if (c == ' ' && (i == 0 || toast_s[i - 1] == ' ')) continue;
        toast_s[i++] = c;
    }
    while (i > 0 && toast_s[i - 1] == ' ') i--;
    toast_s[i] = 0;
    toast_t = 0.0f;
    toast_dur = ((toast_s[0] == 'M' && toast_s[1] == 'O' && toast_s[2] == 'T') ||
                 (toast_s[0] == 'S' && toast_s[1] == 'O' && toast_s[2] == 'N' && toast_s[3] == 'G') ||
                 (toast_s[0] == 'L' && toast_s[1] == 'O' && toast_s[2] == 'A' && toast_s[3] == 'D' && toast_s[4] == 'E' && toast_s[5] == 'D') ||
                 (toast_s[0] == 'S' && toast_s[1] == 'A' && toast_s[2] == 'V' && toast_s[3] == 'E' && toast_s[4] == 'D' && toast_s[5] == ' ' && toast_s[6] == 'U') ||
                 (toast_s[0] == 'C' && toast_s[1] == 'L' && toast_s[2] == 'E' && toast_s[3] == 'A' && toast_s[4] == 'R' && toast_s[5] == 'E' && toast_s[6] == 'D' && toast_s[7] == ' ' && toast_s[8] == 'U'))
                ? 2.05f : 1.25f;
    ui_input_dirty = 1u;
}

static APART void holds(void)
{
    eng_master_open(ui_seq_mode() != UISQ_NONE || ui_seq_punching());
    sync_hand_from_track();
    ui_seq_idle_tick(now);
    if (ui_seq_active()) {
        ui_seq_tick(now);
        if ((btn_held & (1u << H1_BTN_REC)) && now >= btn_ms[H1_BTN_REC])
            ui_seq_hold(now - btn_ms[H1_BTN_REC]);
    }
    if (page == PG_FX && eng_master_fx() && (btn_held & (1u << H1_BTN_SAVE)) &&
        !btn_fired[H1_BTN_SAVE] && now >= btn_ms[H1_BTN_SAVE] && now - btn_ms[H1_BTN_SAVE] >= 2000u) {
        btn_fired[H1_BTN_SAVE] = 1;
        ui_seq_pat_fx_save();
    }
    if (page == PG_RESET && reset_pick == 3 && (btn_held & (1u << H1_BTN_SAVE)) &&
        !btn_fired[H1_BTN_SAVE] && now >= btn_ms[H1_BTN_SAVE] && now - btn_ms[H1_BTN_SAVE] >= 3000u) {
        btn_fired[H1_BTN_SAVE] = 1;
        do_reset(3);
        reset_pick = 0;
        col_v[0] = col_vv[0] = 0.0f;
    }
    if ((btn_held & (1u << H1_BTN_SEQ)) && !seq_used && btn_fired[H1_BTN_SEQ] != 1 &&
        now >= btn_ms[H1_BTN_SEQ] && now - btn_ms[H1_BTN_SEQ] >= 380u) {
        btn_fired[H1_BTN_SEQ] = 1;
        seq_used = 1;
        if (ui_seq_open_tb3po())
            toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
    }
    if ((btn_held & (1u << H1_BTN_GLO)) && btn_fired[H1_BTN_GLO] != 1 && now - btn_ms[H1_BTN_GLO] > 550u)
        btn_fired[H1_BTN_GLO] = 1;
    if ((btn_held & (1u << H1_BTN_HOME)) && btn_fired[H1_BTN_HOME] != 1 && now - btn_ms[H1_BTN_HOME] > 700u) {
        int k;
        btn_fired[H1_BTN_HOME] = 1;
        for (k = 0; k < H1_NKEYS; k++) key_down[k] = 0u;
        eng_post(EV_PANIC, 0);
        toast("HUSH", 0, 0, 0);
    }
    if ((btn_held & (1u << H1_BTN_OCTDN)) && (btn_held & (1u << H1_BTN_OCTUP)) &&
        !btn_fired[H1_BTN_OCTDN] && !btn_fired[H1_BTN_OCTUP] &&
        now - btn_ms[H1_BTN_OCTDN] > HOLD_USB && now - btn_ms[H1_BTN_OCTUP] > HOLD_USB) {
        btn_fired[H1_BTN_OCTDN] = btn_fired[H1_BTN_OCTUP] = 1;
        if (usb_fn) {
            usb_host = !usb_host;
            usb_fn(usb_host);
            toast(usb_host ? "USB HOST" : "USB COMPUTER", 0, 0, 0);
        } else toast("NO USB HOST", 0, 0, 0);
    }
}

/* ---- Encoders ------------------------------------------------------------------------- */
SMALL static void set_track_algo(int a)
{
    uint8_t p = ui_seq_pat(), t = st.active_trk & 7u;
    SeqPat *ep = seq_edit_pat(p);
    int inst = ep->trk[t].inst;
    int na = NALGOS(inst);
    uint8_t old_a = ep->trk[t].algo;
    int was_scw = (inst == MACH_DT_SMP && dtsmp_sample_is_scw(old_a));
    a = (a % na + na) % na;
    if (old_a != a) strip_algo(&ep->trk[t].strip, inst, a, old_a);
    ep->trk[t].algo = (uint8_t)a;
    if (inst == MACH_DT_SMP) {
        int is_scw = dtsmp_sample_is_scw(a);
        ep->trk[t].drum_bus = dtsmp_sample_is_drum(a) ? 1u : 0u;
        ep->trk[t].vmode = is_scw ? VMODE_POLY : VMODE_MONO;
        if (is_scw && !was_scw) {
            /* Entering SCW synth mode: set balanced DETUNE=24 & SUB=30 defaults! */
            ep->trk[t].strip.src[1] = 24u;
            ep->trk[t].strip.src[2] = 30u;
        } else if (!is_scw && was_scw) {
            /* Returning to one-shot sample mode: restore START=0 & LEN=99 (FULL)! */
            ep->trk[t].strip.src[1] = 0u;
            ep->trk[t].strip.src[2] = 99u;
        }
    } else if (inst == MACH_SYNTH) {
        ep->trk[t].drum_bus = 0u;
        ep->trk[t].vmode = syn_is_poly(a) ? VMODE_POLY : VMODE_CHORD1;
    }
    if (p == 0u) record_trk_ov(ep, t);
    seq_commit_pat(p);
    sync_hand_from_track();
    ui_oled_pulse_hdr();
    mark_dirty();
}

SMALL static void set_track_machine(int ni, int dir)
{
    uint8_t p = ui_seq_pat(), t = st.active_trk & 7u;
    SeqPat *ep = seq_edit_pat(p);
    ni = iclamp(ni, 0, NINST - 1);               /* (the list stops at its ends) */
    if (ni == MACH_JUNO && seq_juno_elsewhere(ep, t) >= 0)       /* JUNO occupied: skip cleanly in turn direction */
        ni = iclamp(dir >= 0 ? MACH_JUNO + 1 : MACH_JUNO - 1, 0, NINST - 1);
    if (ni == ep->trk[t].inst) return;
    if (ui_seq_mode() == UISQ_TB3PO && ni != MACH_BASS) ui_seq_enter_grid();
    seq_track_set_inst(ep, t, (uint8_t)ni, 0);
    eng_post_trk_lock((int)t, 31, 0);
    ui_trk_oct_inst(t, (uint8_t)ni);
    if (p == 0u) record_trk_ov(ep, t);
    seq_commit_pat(p);
    sync_hand_from_track();
    ui_oled_pulse_hdr();
    mark_dirty();
}

SMALL static void set_knob(int i, int v)
{
    TrackStrip *ts = active_strip();
    const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
    uint8_t *q = h1_src_at(ts, tr->inst, tr->algo, i), was = *q;
    *q = (uint8_t)iclamp(v, 0, h1_src_amp(tr->inst, tr->algo, i) == DR_AMP_TYPE ? 6 : 100);
    commit_active_strip();
    mark_dirty();
    if (*q != was)
        eng_post_midi_cc((int)(st.active_trk & 7u), i & 3, (uint8_t)((*q * 127 + 50) / 100));
}

static APART void set_param(int i, int v)
{
    const ParamDef *p = page_param(page, i);
    uint8_t *q = page_value(page, i);
    v = iclamp(v, p->min, p->max);
    active_col = i;
    active_col_t = 2.0f;
    if (v == *q) return;
    if (page == PG_MIDI && midi_sub == 0u) {
        SeqChain *cw = seq_chain_work();
        uint8_t t = st.active_trk & 7u;
        if (i == 0) {
            cw->midi_cfg[t] = MIDI_CFG_PACK((uint8_t)v, MIDI_CFG_MODE(cw->midi_cfg[t]));
            eng_post_midi_flush((int)t);
        } else if (i == 1) {
            cw->midi_cfg[t] = MIDI_CFG_PACK(MIDI_CFG_CH(cw->midi_cfg[t]), (uint8_t)v);
            eng_post_midi_flush((int)t);
        } else if (i == 2) {
            cw->midi_g[0] = (uint8_t)((cw->midi_g[0] & ~3u) | ((uint8_t)v & 3u));
        } else if (i == 3) {
            cw->midi_g[0] = (uint8_t)((cw->midi_g[0] & ~12u) | (((uint8_t)v & 3u) << 2));
            eng_post_midi_flush(0xFF);
        }
        st.midi_cfg[t] = cw->midi_cfg[t];
        st.midi_g[0] = cw->midi_g[0];
        st.midi_g[1] = cw->midi_g[1];
        st.trk_ov_flags |= OV_MIDI_NEW;
        seq_chain_commit();
        mark_dirty();
        return;
    }
    if (page == PG_MIDI && midi_sub == 2u) {
        SeqChain *cw = seq_chain_work();
        if (i == 0) {
            if (v) cw->midi_g[1] |= MIDI_BLE_BOOT;
            else cw->midi_g[1] &= (uint8_t)~MIDI_BLE_BOOT;
            if (eng_ble_fn) eng_ble_fn(v != 0);
            if (!v) eng_post_midi_flush(0xFF);
        } else if (i == 1) {
            uint8_t pm = v == 1 ? MIDI_PORT_USB : v == 2 ? MIDI_PORT_BLE : (MIDI_PORT_USB | MIDI_PORT_BLE);
            cw->midi_g[1] = (uint8_t)((cw->midi_g[1] & ~(MIDI_PORT_USB | MIDI_PORT_BLE)) | pm);
            eng_post_midi_flush(0xFF);
        } else {
            return;
        }
        st.midi_g[1] = cw->midi_g[1];
        st.trk_ov_flags |= OV_MIDI_NEW;
        seq_chain_commit();
        mark_dirty();
        return;
    }
    if (page == PG_MIDI && i == OPT_CHAN) eng_post_midi_flush(0xFF);
    *q = (uint8_t)v;
    if (page == PG_FLTR || page == PG_ENV || page == PG_LFO) {
        commit_active_strip();
        mark_dirty();
        return;
    }
    if (page == PG_ECHO) {
        SeqChain *cw = seq_chain_work();
        uint8_t em = cw->fx_flags & ECHO_FLAG_MODE_MASK;
        if (em == ECHO_OFF) return;
        if (i == 0)      cw->echo_time   = (uint8_t)v;
        else if (i == 1) cw->echo_fb     = (uint8_t)v;
        else if (i == 2) cw->echo_tone   = (uint8_t)v;
        else             cw->echo_wow_pp = (uint8_t)((cw->echo_wow_pp & 0x80u) | ((uint8_t)v & 0x7Fu));
        seq_chain_commit();
        seq_song_mark_dirty();
        mark_dirty();
        return;
    }
    if (page == PG_MFLT && i >= 2) {
        SeqChain *cw = seq_chain_work();
        if (i == 2) cw->chorus_mode = (uint8_t)v;
        else        cw->chorus_amt  = (uint8_t)v;
        seq_chain_commit();
        seq_song_mark_dirty();
        mark_dirty();
        return;
    }
    if (page == PG_RESET && i != 1 && i != 2) return;
    if (page == PG_SPACE) { seq_song_mark_dirty(); mark_dirty(); }
    if (page == PG_SPACE || page == PG_MFLT) {   /* (FILTER is not saved) */
        if (!i && page == PG_SPACE) for (i = 1; i < 4; i++) { col_v[i] = col_target(page, i); col_vv[i] = 0.0f; }   /* another number, its own knobs */
        return;
    }
    if (page == PG_RESET) { opt_pack(); mark_dirty(); return; }
    if (page == PG_PLAY && i == 1 && v != 1) eng_post(EV_UNLATCH, 0);
    if (page == PG_PLAY && i == 2 && v == 1) {
        int j, k;
        for (j = 0; j < NINST; j++)
            for (k = 0; k < 4; k++)
                st.ip[j].fx[k] = st.ip[st.inst].fx[k];
    }
    if (page == PG_FX) {
        uint8_t s = FX_SLOT[i & 3];
        if (eng_master_fx()) {
            st.ip[st.inst].fx[s] = (uint8_t)v;
            if (opt[OPT_FX]) {
                int j;
                for (j = 0; j < NINST; j++)
                    st.ip[j].fx[s] = (uint8_t)v;
            }
            seq_song_mark_dirty();
        } else {
            eng_master_fx_sync(s, (uint8_t)v);
            if (opt[OPT_FX]) {
                int j;
                for (j = 0; j < NINST; j++)
                    st.ip[j].fx[s] = (uint8_t)v;
            }
        }
    }
    if (page == PG_GLO && i == 0) seq_song_mark_dirty();
    if (page == PG_KEYS && (i == 0 || i == 1))
        seq_tb3po_sync_global_key(st.keys[0], st.keys[1]);
    if (page == PG_KEYS || page == PG_MIDI || page == PG_SETUP || page == PG_PLAY) {
        opt_pack();
        if (page == PG_PLAY && i == 3) eng_post(EV_UNLATCH, 0);
        if (page == PG_MIDI && i == OPT_PEDAL && !v) eng_post(EV_SUSTAIN, 0);
        if (page == PG_MIDI && i == OPT_BEND && !v) eng_bend = 0.0f;
        if (page == PG_MIDI && i == OPT_WHEEL && !v) eng_wheel = 0.0f;
    }
    mark_dirty();
}

SMALL static void chrm_to(int on)
{
    ui_seq_set_chromatic(on);
    if (!on) eng_post(EV_UNLATCH, 0);
    toast(on ? "CHRM ON" : "CHRM OFF", 0, 0, 0);
    mark_dirty();
}

SMALL void h1_encoder(int enc, int d)
{
    if (!d || enc < 0 || enc >= H1_NENC) return;
    ui_last_input_ms = now;
    ui_input_dirty = 1u;
    if (btn_held & (1u << H1_BTN_SEQ)) seq_used = 1;
    if (ui_seq_encoder(enc, d)) {
        if (btn_held & (1u << H1_BTN_EDIT)) btn_fired[H1_BTN_EDIT] = 1;
        sync_hand_from_track();
        return;
    }
    if (!ui_seq_active() && ui_seq_global_encoder(enc, d))
        return;
    switch (enc) {
    case H1_ENC_PRESET:
        if (btn_held & (1u << H1_BTN_EDIT)) {
            /* Hold EDIT + M3 (PRESETS) = Swap Active Track Machine everywhere */
            btn_fired[H1_BTN_EDIT] = 1;
            set_track_machine((int)st.inst + d, d);
        } else {
            /* M3 (PRESETS) = Switch Active Track T1..T8 everywhere (header pulse, zero duplicate toast!) */
            int cur = (int)(st.active_trk & 7u);
            int nt = iclamp(cur + d, 0, NTRK - 1);
            if (nt != cur) {
                ui_seq_set_trk((uint8_t)nt);
                sync_hand_from_track();
                ui_oled_pulse_hdr();
                mark_dirty();
            }
        }
        break;
    case H1_ENC_ALGO: {
        if (page == PG_MIDI) {
            uint8_t ns = (uint8_t)iclamp((int)midi_sub + (d > 0 ? 1 : -1), 0, 2);
            if (ns != midi_sub) {
                int j;
                midi_sub = ns;
                for (j = 0; j < 4; j++) { col_v[j] = col_target(page, j); col_vv[j] = 0.0f; }
                active_col_t = 0.0f;
            }
            break;
        }
        const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
        if (tr->inst == MACH_JUNO && (btn_held & (1u << H1_BTN_EDIT))) {
            int nv = juno_cat_jump((int)tr->algo, d > 0 ? 1 : -1);
            btn_fired[H1_BTN_EDIT] = 1;
            ui_seq_edit_used();
            set_track_algo(nv);
            juno_cat_toast(nv);
        } else {
            set_track_algo((int)tr->algo + d);
        }
        break;
    }
    case H1_ENC_SELECT: {
        const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
        int step = accel(H1_ENC_SELECT, d);
        int cap = (d < 0 ? -d : d);
        if (cap < 3) cap = 3;
        if (step > cap) step = cap;
        else if (step < -cap) step = -cap;
        if (btn_held & (1u << H1_BTN_EDIT)) btn_fired[H1_BTN_EDIT] = 1;
        if (ui_seq_hold_lock(H1_ENC_SELECT, SQLP_LEVEL, (int)tr->level, 0, 100, d, 0, -1, 0) ||
            ui_seq_live_lock_ex(H1_ENC_SELECT, SQLP_LEVEL, (int)tr->level, 0, 100, d, 0, -1, 0))
            break;
        set_active_trk_vol((int)tr->level + step);
        break;
    }
    default: {
        static const int PCT_M[5] = {0, 25, 50, 75, 100};
        static const int LEN_M[6] = {0, 25, 50, 75, 99, 100};
        int i = enc - H1_ENC_K1;
        int coarse = (btn_held & (1u << H1_BTN_EDIT)) != 0u;
        if (coarse) btn_fired[H1_BTN_EDIT] = 1;
        if (page == PG_HOME) {
            TrackStrip *ts = active_strip();
            const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
            const int *marks = (tr->inst == MACH_DT_SMP && i == 2) ? LEN_M : PCT_M;
            int nmarks = (tr->inst == MACH_DT_SMP && i == 2) ? 6 : 5;
            int now_v = (int)*h1_src_at(ts, tr->inst, tr->algo, i);
            int amp_k = h1_src_amp(tr->inst, tr->algo, i);
            int lk_slot = amp_k == 3 ? SQLP_DRIVE : amp_k == SRC_CUT ? SQLP_CUTOFF : amp_k == 1 ? SQLP_DECAY
                        : amp_k == DR_AMP_TYPE ? SQLP_DTYPE : amp_k ? SQLP_COUNT : i;
            int is_en = (amp_k == DR_AMP_TYPE);
            int hi_v = is_en ? 6 : 100;
            int pos = h1_src_turn(tr->inst, tr->algo, i, now_v, d);
#if JUNO_OSC_B
            if (pos >= 0 && coarse && tr->inst == MACH_JUNO) {   /* EDIT + CHORUS: the JUNO's other oscillator, to compare */
                opt[OPT_JOSC] = d > 0;
                opt_pack();
                toast(d > 0 ? "OSC B: KR-106" : "OSC A: FM-106", 0, 0, 0);
                mark_dirty();
                break;
            }
#endif
            if (lk_slot < SQLP_COUNT &&
                (ui_seq_hold_lock(enc, (uint8_t)lk_slot, now_v, 0, hi_v, d, coarse, i, is_en) ||
                 ui_seq_live_lock_ex(enc, (uint8_t)lk_slot, now_v, 0, hi_v, d, coarse, i, is_en)))
                break;
            if (pos >= 0) set_knob(i, pos);
            else set_knob(i, h1_ui_step_snap(enc, now_v, d, 0, hi_v, coarse, marks, nmarks));
        } else {
            const ParamDef *p = page_param(page, i);
            int cur = (int)*page_value(page, i);
            int lk_slot = page_lock_slot(page, i);
            int is_en = (p->kind == PK_ENUM || (p->kind == PK_INT && p->max - p->min < 16));
            int nv;
            if (lk_slot >= 0 &&
                (ui_seq_hold_lock(enc, (uint8_t)lk_slot, cur, p->min, p->max, d, coarse, -1, is_en) ||
                 ui_seq_live_lock_ex(enc, (uint8_t)lk_slot, cur, p->min, p->max, d, coarse, -1, is_en))) {
                active_col = i;
                active_col_t = 2.0f;
                break;
            }
            if (page == PG_ECHO && i == 0 && !(seq_chain_live()->fx_flags & ECHO_FLAG_FREE)) {
                /* 1 click = 1 musical SYNC division (1/16, 1/16D, 1/8, 1/8D, 1/4, 1/4D, 1/2) */
                int idx = cur >= 100 ? 6 : (cur * 7) / 101;
                idx = iclamp(idx + (d > 0 ? 1 : -1), 0, 6);
                nv = (idx * 100 + 3) / 6;
            } else if (p->kind == PK_ENUM || (p->kind == PK_INT && p->max - p->min < 16)) {
                int step = d;
                if ((page == PG_RESET && i == 1) || (page == PG_KEYS && i == 3)) step = -step;
                nv = cur + step;
            } else {
                int dir = ((page == PG_RESET && i == 1) || (page == PG_KEYS && i == 3)) ? -d : d;
                if (p->min == 0 && p->max == 100)
                    nv = h1_ui_step_snap(enc, cur, dir, 0, 100, coarse, PCT_M, 5);
                else
                    nv = cur + (coarse ? dir * 10 : accel(enc, dir));
            }
            set_param(i, nv);
        }
        break;
    }
    }
}

SMALL int h1_control(int enc, int *lo, int *hi, const char **name, const char **text)
{
    static char buf[H1_NENC][20];
    int v = 0, a = 0, b = 0;
    const char *nm = "", *tx = "";
    char *d;
    const SeqTrack *tr;
    if (enc < 0 || enc >= H1_NENC) return 0;
    if (ui_seq_control(enc, &v, &a, &b, &nm, &tx)) {
        if (lo) *lo = a;
        if (hi) *hi = b;
        if (name) *name = nm;
        if (text) *text = tx;
        return v;
    }
    tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
    d = buf[enc]; d[0] = 0; tx = d;
    switch (enc) {
    case H1_ENC_PRESET:
        if (btn_held & (1u << H1_BTN_EDIT)) {
            v = tr->inst; b = NINST - 1; nm = "MACHINE"; tx = insts[tr->inst]->name;
        } else {
            v = (int)(st.active_trk & 7u) + 1; a = 1; b = NTRK; nm = "TRACK";
            put_i(put_s(d, "T"), v);
        }
        break;
    case H1_ENC_ALGO:
        if (page == PG_MIDI) {
            v = (int)midi_sub; b = 2; nm = "MIDI VIEW";
            tx = midi_sub == 0u ? "OUT" : midi_sub == 1u ? "IN" : "BT";
        } else {
            v = tr->algo; b = NALGOS(tr->inst) - 1; nm = "ALGORITHM"; tx = h1_algo_name(tr->inst, tr->algo);
        }
        break;
    case H1_ENC_SELECT: {
        int hlk = ui_seq_hold_lock_val((uint8_t)(st.active_trk & 7u), SQLP_LEVEL);
        int llk = hlk >= 0 ? hlk : ui_seq_live_lock_val((uint8_t)(st.active_trk & 7u), SQLP_LEVEL);
        v = llk >= 0 ? llk : tr->level; b = 100; nm = "VOLUME"; put_i(d, v);
        break;
    }
    default: {
        int i = enc - H1_ENC_K1;
        if (page == PG_HOME) {
            TrackStrip s1 = tr->strip;
            int amp_m = h1_src_amp(tr->inst, tr->algo, i);
            int lk_slot = amp_m == 3 ? SQLP_DRIVE : amp_m == SRC_CUT ? SQLP_CUTOFF : amp_m == 1 ? SQLP_DECAY
                        : amp_m == DR_AMP_TYPE ? SQLP_DTYPE : amp_m ? SQLP_COUNT : i;
            int llk = -1;
            if (lk_slot < SQLP_COUNT) {
                int hlk = ui_seq_hold_lock_val((uint8_t)(st.active_trk & 7u), (uint8_t)lk_slot);
                llk = hlk >= 0 ? hlk : ui_seq_live_lock_val((uint8_t)(st.active_trk & 7u), (uint8_t)lk_slot);
            }
            v = llk >= 0 ? llk : *h1_src_at(&s1, tr->inst, tr->algo, i);
            b = amp_m == DR_AMP_TYPE ? 6 : 100;
            nm = h1_src_name(tr->inst, tr->algo, i);
            if (*h1_src_text(tr->inst, tr->algo, i, v)) tx = h1_src_text(tr->inst, tr->algo, i, v);
            else put_i(d, v);
        } else {
            const ParamDef *p = page_param(page, i);
            v = *page_value(page, i); a = p->min; b = p->max; nm = p->name;
            value_text(page, i, d);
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
    if (enc < 0 || enc >= H1_NENC) return;
    ui_last_input_ms = now;
    ui_input_dirty = 1u;
    if (ui_seq_control(enc, 0, 0, 0, 0, 0)) {
        ui_seq_control_set(enc, v);
        sync_hand_from_track();
        return;
    }
    switch (enc) {
    case H1_ENC_PRESET:
        if (btn_held & (1u << H1_BTN_EDIT)) {
            btn_fired[H1_BTN_EDIT] = 1;
            set_track_machine(v, v >= (int)st.inst ? 1 : -1);
        } else {
            ui_seq_set_trk((uint8_t)iclamp(v - 1, 0, NTRK - 1));
            sync_hand_from_track();
            mark_dirty();
        }
        break;
    case H1_ENC_ALGO: {
        if (page == PG_MIDI) {
            midi_sub = (uint8_t)iclamp(v, 0, 2);
            break;
        }
        const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
        set_track_algo(iclamp(v, 0, NALGOS(tr->inst) - 1));
        break;
    }
    case H1_ENC_SELECT:
        if (btn_held & (1u << H1_BTN_EDIT)) btn_fired[H1_BTN_EDIT] = 1;
        set_active_trk_vol(v);
        break;
    default:
        if (page == PG_HOME) set_knob(enc - H1_ENC_K1, v);
        else set_param(enc - H1_ENC_K1, v);
        break;
    }
}

/* ---- Single-Ink Monochrome Palette (pal[0] == 0x0000 pure black) ---------------------- */
static APART void build_palette(void)
{
    const uint8_t *ink = st.ink[st.inst < NINST ? st.inst : 0];
    f32 bright = maxf(0.28f, (f32)st.glo[3] * 0.01f);
    int i;
    if (pal_key[0] == ink[0] && pal_key[1] == ink[1] && pal_key[2] == ink[2] && pal_key[3] == st.glo[3] && pal_key[4])
        return;
    pal_key[0] = ink[0]; pal_key[1] = ink[1]; pal_key[2] = ink[2]; pal_key[3] = st.glo[3]; pal_key[4] = 1;
    pal[0] = 0x0000u;                            /* pure OLED black guaranteed */
    for (i = 1; i < 256; i++) {
        f32 x = (f32)i * (1.0f / 255.0f);
        f32 v = lerpf(x, sqrtfx(x), 0.3f) * bright;
        uint32_t r = (uint32_t)((f32)ink[0] * v * (31.0f / 255.0f) + 0.5f);
        uint32_t g = (uint32_t)((f32)ink[1] * v * (63.0f / 255.0f) + 0.5f);
        uint32_t b = (uint32_t)((f32)ink[2] * v * (31.0f / 255.0f) + 0.5f);
        pal[i] = (uint16_t)((r << 11) | (g << 5) | b);
    }
    force_full = 1;
}

/* ---- Drawing -------------------------------------------------------------------------- */
SMALL void ui_draw_pills(f32 y, const char *const *tabs, int n, int cur)
{
    f32 tw[6], sum = 0.0f, size = 12.5f, gap, x;
    int i;
    if (n > 6) n = 6;
    for (i = 0; i < n; i++) {
        tw[i] = g_text_w(tabs[i], 12.5f);
        sum += tw[i];
    }
    /* Proportional slots with equal optical gap between every tab label */
    if (sum + (f32)n * 8.0f > 232.0f && sum > 1.0f) {
        size = 12.5f * (232.0f - (f32)n * 8.0f) / sum;
        sum = 0.0f;
        for (i = 0; i < n; i++) {
            tw[i] = g_text_w(tabs[i], size);
            sum += tw[i];
        }
    }
    gap = (232.0f - sum) / (f32)n;
    /* Unified Zone-2 divider line strictly at y = 44 (y=27 + 17) — zero jump when toasts appear! */
    g_rect(4.0f, y + 17.0f, 232.0f, 1.0f, 0.28f);
    x = 4.0f;
    for (i = 0; i < n; i++) {
        f32 slot = tw[i] + gap, cx = x + slot * 0.5f;
        fit_text(cx, y - 1.5f + (12.5f - size) * 0.5f, tabs[i], size, slot, i == cur ? 1.0f : 0.48f);
        if (i == cur) {
            f32 uw = minf(slot - 4.0f, tw[i] + 8.0f);
            g_rect(cx - uw * 0.5f, y + 14.0f, uw, 3.0f, 1.0f);
        }
        x += slot;
    }
}

static SMALL void draw_toast(void)
{
    f32 hold_s = maxf(0.9f, toast_dur - 0.35f);
    f32 a = 1.0f - smooth01((toast_t - hold_s) / 0.35f);
    char gbuf[24];
    const char *txt = toast_s;
    if (a <= 0.01f || !txt[0]) {
        if ((btn_held & (1u << H1_BTN_GLO)) && now - btn_ms[H1_BTN_GLO] >= 450u) {
            if (tap_n > 0u && tap_n < 4u && now - tap_last <= TAP_GAP_MS) {
                char *p = put_s(gbuf, "TAP TEMPO ");
                p = put_i(p, (int)tap_n);
                put_s(p, "/4");
                txt = gbuf;
            } else {
                txt = "TAP TEMPO: KEY 4X";
            }
            a = 1.0f;
        } else {
            return;
        }
    }
    /* Crisp Zone-2 full-width value toast (y = 25..44, bold 50+ readable text) */
    g_mode(G_PAINT);
    g_rect(0.0f, 24.0f, 240.0f, 20.0f, 0.0f);
    g_mode(G_MAX);
    g_rect(4.0f, 44.0f, 232.0f, 1.0f, 0.30f);
    g_dim(a);
    fit_text(120.0f, 27.0f, txt, 13.0f, 224.0f, 1.0f);
    g_dim(1.0f);
}

static void shade_disc(f32 cx, f32 cy, f32 r, f32 k)
{
    int k256 = (int)(sat(k) * 256.0f), y, x;
    int y0 = imax(0, ifloor(cy - r)), y1 = imin(FB_H - 1, ifloor(cy + r) + 1);
    if (k256 >= 256) return;
    for (y = y0; y <= y1; y++) {
        f32 dy = (f32)y - cy, hw2 = r * r - dy * dy, hw;
        int xa, xb;
        uint8_t *row = &g_fb[y * FB_W];
        if (hw2 <= 0.0f) continue;
        hw = sqrtfx(hw2);
        xa = imax(0, ifloor(cx - hw + 0.5f));
        xb = imin(FB_W - 1, ifloor(cx + hw + 0.5f));
        for (x = xa; x <= xb; x++) row[x] = (uint8_t)((row[x] * k256) >> 8);
        if ((y & 15) == 0) G_POLL();
    }
}

static SMALL void draw_volume(void)
{
    const f32 cx = 120.0f, cy = 120.0f, t0 = 0.375f, sweep = 0.75f;
    f32 a, r, x, te;
    char num[8];
    if (ring_kind != RING_GLOBAL || ring_t >= RING_STAYS + 0.4f) return;
    a = 1.0f - smooth01((ring_t - RING_STAYS) / 0.4f);
    if (a <= 0.01f) return;
    x = sat(ring_value(ring_kind));              /* (as the number says, no spring: it stops where the knob does) */
    te = t0 + sweep * x;
    r = 60.0f - 5.0f * (1.0f - ease_out(ring_up / 0.14f));
    put_i(num, (int)(ring_value(ring_kind) * 100.0f + 0.5f));
    shade_disc(cx, cy, r + 17.0f, 1.0f - 0.86f * a * sat(ring_up / 0.09f));
    g_mode(G_MAX);
    g_dim(a);
    g_arc(cx, cy, r, t0, t0 + sweep, 2.0f, 0.3f);
    if (x > 0.002f) g_arc(cx, cy, r, t0, te, 8.0f, 1.0f);
    g_disc(cx + r * cos_turns(te), cy + r * sin_turns(te), 6.5f, 1.0f);
    if (glob_held >= 0) {
        f32 tk = t0 + sweep * (f32)vol_seen * 0.001f, rk = r + 11.0f;
        g_disc(cx + rk * cos_turns(tk), cy + rk * sin_turns(tk), 3.0f, 0.9f);
    }
    g_text(cx, cy - 20.0f, num, 30.0f, 3.9f, 1.0f, 1);
    g_text(cx, cy + 19.0f, "MASTER", 9.0f, 1.3f, 0.8f, 1);
    g_dim(1.0f);
}

static SMALL void draw_page(void)
{
    static const char *const FX_TABS[3]   = {"FX", "PUMP", "MASTER"};
    static const char *const SPACE_TABS[5] = {"PUMP", "MASTER", "VERB", "BUS", "ECHO"};
    static const char *const ENV_TABS[2]  = {"FLTR", "AMP"};
    static const char *const SEL_TABS[2]  = {"TRACKS", "KEYS"};
    static const char *const GLO_TABS[5]  = {"SYS", "PLAY", "MIDI", "SET", "RST"};
    const PageDef *pd = &pages[page];
    const SeqTrack *tr = &seq_live_pat(ui_seq_pat())->trk[st.active_trk & 7u];
    char buf[28], *p;
    int i;
    int is_scope = (page == PG_FLTR || page == PG_ENV || page == PG_LFO);
    int hi_col = active_col_t > 0.0f ? active_col : -1;
    f32 intro = ease_out(page_t / 0.22f);
    f32 ctx_maxw = 108.0f;

    /* Zone 1 Header (y = 4..23 — Layout A Big Bold Elektron 50+ Readable!) */
    g_text(6.0f, 4.0f, pd->title, 16.0f, 2.25f, 1.0f, 0);
    if (page == PG_MIDI) {
        f32 px = 6.0f + g_text_w(pd->title, 16.0f) + 8.0f;
        const char *sub_nm = midi_sub == 0u ? "OUT" : midi_sub == 1u ? "IN" : "BT";
        g_rect(px, 5.0f, 36.0f, 16.0f, intro);
        g_mode(G_PAINT);
        g_text(px + 18.0f, 8.0f, sub_nm, 10.5f, 1.5f, 0.0f, 1);
        g_mode(G_MAX);
    }
    if (ui_seq_rec() >= 2 && ui_seq_motion_rec()) {
        g_disc(116.0f, 12.0f, 3.4f, 1.0f);
        ctx_maxw = 106.0f;
    }
    if (page == PG_MIDI && (ui_ble_passkey >= 0 || midi_sub == 2u)) {
        f32 bw, sz;
        if (ui_ble_passkey >= 0) {
            int32_t pk = ui_ble_passkey % 1000000;
            int d;
            p = put_s(buf, "PIN ");
            for (d = 100000; d >= 1; d /= 10)
                *p++ = (char)('0' + (pk / d) % 10);
            *p = 0;
        } else if (ui_ble_conn) {
            put_s(buf, "BT LINK");
        } else if (ui_ble_state == 2u) {
            put_s(buf, "BT WAIT");
        } else if (ui_ble_state == 1u) {
            put_s(buf, "BT INIT");
        } else if (ui_ble_state == 3u) {
            put_s(buf, "BT ERR");
        } else {
            put_s(buf, "BT OFF");
        }
        bw = g_text_w(buf, 10.5f);
        sz = (bw > ctx_maxw && bw > 0.1f) ? (10.5f * ctx_maxw / bw) : 10.5f;
        g_text(234.0f, 8.0f + (10.5f - sz) * 0.5f, buf, sz, maxf(1.2f, sz * 0.14f),
               (ui_ble_conn || ui_ble_passkey >= 0 ? 1.0f : 0.78f) * intro, 2);
    } else if (page != PG_RESET && !(page == PG_KEYS && st.chromatic) && page != PG_SPACE && page != PG_MFLT && page != PG_ECHO && !(page == PG_FX && eng_master_fx())) {
        f32 bw, sz;
        p = put_s(buf, "T");
        p = put_i(p, (int)(st.active_trk & 7u) + 1);
        p = put_s(p, " ");
        put_s(p, page == PG_KEYS ? h1_algo_name(tr->inst, tr->algo) : insts[tr->inst]->name);
        bw = g_text_w(buf, 11.5f);
        sz = (bw > ctx_maxw && bw > 0.1f) ? (11.5f * ctx_maxw / bw) : 11.5f;
        g_text(234.0f, 6.5f + (11.5f - sz) * 0.5f, buf, sz, maxf(1.3f, sz * 0.13f), 0.85f * intro, 2);
    }

    /* Zone 2 Pill Tabs (y = 27..42) */
    if (page == PG_FX) {
        if (eng_master_fx()) {
            char fx_hdr[16];
            int dirty_fx = ui_seq_pat_fx_dirty();
            f32 bw, sz;
            put_s(fx_hdr, dirty_fx ? "MOD PAT A" : "PAT A FX");
            fx_hdr[dirty_fx ? 8 : 4] = (char)('A' + (ui_seq_pat() & 3u));
            bw = g_text_w(fx_hdr, 10.5f);
            sz = (bw > ctx_maxw && bw > 0.1f) ? (10.5f * ctx_maxw / bw) : 10.5f;
            g_text(234.0f, 8.0f + (10.5f - sz) * 0.5f, fx_hdr, sz, maxf(1.2f, sz * 0.14f), (dirty_fx ? 1.0f : 0.72f) * intro, 2);
        }
        ui_draw_pills(27.0f, FX_TABS, 3, 0);
    } else if (page == PG_ECHO || page == PG_SPACE || page == PG_MFLT) {
        if (page == PG_ECHO) {
            const SeqChain *ec = seq_chain_live();
            uint8_t em = ec->fx_flags & ECHO_FLAG_MODE_MASK;
            uint8_t fr = (ec->fx_flags & ECHO_FLAG_FREE) != 0u;
            const char *eh = "W1-4 MODE";
            int hi_hdr = 0;
            f32 bw, sz;
            if (em != ECHO_OFF) {
                if (ec->echo_fb > 100u) { eh = "RE201 OSC"; hi_hdr = 1; }
                else                    { eh = fr ? "RE201 FREE" : "RE201 SYNC"; }
            }
            bw = g_text_w(eh, 10.5f);
            sz = (bw > ctx_maxw && bw > 0.1f) ? (10.5f * ctx_maxw / bw) : 10.5f;
            g_text(234.0f, 8.0f + (10.5f - sz) * 0.5f, eh, sz, maxf(1.2f, sz * 0.14f),
                   (hi_hdr ? 1.0f : (em ? 0.85f : 0.72f)) * intro, 2);
        } else if (page == PG_MFLT) {
            const SeqChain *bc = seq_chain_live();
            const char *bh = bc->chorus_mode == 1u ? "CHORUS I" : bc->chorus_mode == 2u ? "CHORUS II"
                           : bc->chorus_mode == 3u ? "CH I+II" : "W1-8 TRK";
            f32 bw = g_text_w(bh, 10.5f);
            f32 sz = (bw > ctx_maxw && bw > 0.1f) ? (10.5f * ctx_maxw / bw) : 10.5f;
            g_text(234.0f, 8.0f + (10.5f - sz) * 0.5f, bh, sz, maxf(1.2f, sz * 0.14f),
                   (bc->chorus_mode ? 1.0f : 0.72f) * intro, 2);
        }
        ui_draw_pills(27.0f, SPACE_TABS, 5, page == PG_SPACE ? 2 : page == PG_MFLT ? 3 : 4);
    } else if (page == PG_FLTR || page == PG_ENV) {
        ui_draw_pills(27.0f, ENV_TABS, 2, page == PG_FLTR ? 0 : 1);
    } else if (page == PG_KEYS) {
        if (st.chromatic) {
            g_rect(158.0f, 5.0f, 78.0f, 16.0f, intro);
            g_mode(G_PAINT);
            g_text(197.0f, 8.0f, "CHRM ON", 10.5f, 1.5f, 0.0f, 1);
            g_mode(G_MAX);
        }
        ui_draw_pills(27.0f, SEL_TABS, 2, 1);
    } else if (is_glo_tab(page)) {
        int gt = page == PG_GLO ? 0 : page == PG_PLAY ? 1 : page == PG_MIDI ? 2 : page == PG_SETUP ? 3 : 4;
        if (page == PG_RESET && reset_pick == 3)
            g_text(234.0f, 8.0f, "HOLD SAVE 3S", 10.5f, 1.5f, 1.0f * intro, 2);
        else if (page == PG_RESET && reset_pick)
            g_text(234.0f, 8.0f, "SAVE: OK", 10.5f, 1.5f, 1.0f * intro, 2);
        else if (page == PG_RESET)
            g_text(234.0f, 8.0f, "V08 " H1_BUILD_ID, 10.5f, 1.5f, 0.72f * intro, 2);
        ui_draw_pills(27.0f, GLO_TABS, 5, gt);
    } else {
        g_rect(4.0f, 44.0f, 232.0f, 1.0f, 0.28f);
    }

    /* Zone 3 Canvas: Studio Scope for FLTR | AMP and LFO; Reusable Elektron 4-Bay Console for FX / ARP / KEYS / GLO */
    if (page == PG_FLTR || page == PG_ENV) {
        g_rect(4.0f, 178.0f, 232.0f, 1.0f, 0.36f);
        TrackStrip ts = tr->strip;               /* the envelope drawn is the one that sounds */
        int sus = AMP_IS_STRIP;
        if (tr->inst == MACH_BASS && BASS_IS_303(tr->algo)) sus = AMP_IS_303;
        else if (tr->inst == MACH_BASS) {
            uint8_t rel = ts.amp[1];
            sus = ts.amp[0];
            ts.amp[1] = bv_knob_of(BASS_VOX_IDX(tr->algo), 0) == 3 ? ts.src[3] : 50;
            ts.amp[0] = 0; ts.amp[2] = rel;
        }
        else if (DR_IS(tr->inst)) ts.amp[2] = 20;
        else if (tr->inst == MACH_JUNO) { sus = ts.amp[2]; ts.amp[2] = ts.amp[3]; ts.flt[3] = FLT_LP4; }
        else if (tr->inst == MACH_SYNTH) { sus = ts.amp[2]; ts.amp[2] = ts.amp[3]; }
        else if (tr->inst == MACH_STAB) { ts.amp[1] = ts.src[3]; ts.amp[2] = 32; }
        ui_draw_fltr_amp_canvas(&ts, page == PG_FLTR ? 0 : 1, sus, intro, vis.dt);
    } else if (page == PG_LFO) {
        g_rect(4.0f, 178.0f, 232.0f, 1.0f, 0.36f);
        ui_draw_lfo_canvas(&tr->strip, vis.lfo_ph, vis.lfo, intro);
    } else {
        UiParamBay bays[4];
        for (i = 0; i < 4; i++) {
            const ParamDef *pm = page_param(page, i);
            int raw = (int)*page_value(page, i);
            int inv = (page == PG_RESET && i == 1) || (page == PG_KEYS && i == 3);
            f32 tgt = col_target(page, i);
            spring(&col_v[i], &col_vv[i], tgt, 26.0f, vis.dt);
            bays[i].base_val = -1.0f;
            bays[i].n_steps = 0;
            if (!pm->name[0] || (page == PG_SPACE && i && !rvb_type) ||
                (page == PG_ECHO && (seq_chain_live()->fx_flags & ECHO_FLAG_MODE_MASK) == ECHO_OFF)) {
                bays[i].kind = BAY_EMPTY;
                bays[i].val = 0.0f;
            } else if (pm->show_off < 0) {
                bays[i].kind = BAY_BIPOLAR;
                bays[i].val = clampf((tgt - 0.5f) * 2.0f, -1.0f, 1.0f);
            } else if (pm->kind == PK_ENUM || (pm->kind == PK_INT && (pm->max - pm->min) <= 8)) {
                int ns = (pm->max - pm->min) + 1;
                int st_i = iclamp(raw - pm->min, 0, ns - 1);
                if (inv) st_i = (ns - 1) - st_i;
                bays[i].kind = BAY_STEPPED;
                bays[i].n_steps = ns;
                bays[i].val = (f32)st_i;
            } else {
                bays[i].kind = BAY_UNIPOLAR;
                bays[i].val = clampf(tgt, 0.0f, 1.0f);
            }
            if (page == PG_FX && eng_master_fx()) {
                int bv = ui_seq_pat_fx_base(FX_SLOT[i]);
                if (bv >= 0 && pm->max > pm->min)
                    bays[i].base_val = clampf((f32)(bv - pm->min) / (f32)(pm->max - pm->min), 0.0f, 1.0f);
            }
        }
        if (page == PG_MIDI) {
            const SeqChain *mc = seq_chain_live();
            int t;
            for (t = 0; t < NTRK; t++) {
                uint8_t cur_a = eng_midi_trk_act(t);
                uint8_t cfg = mc->midi_cfg[t];
                uint8_t mch = MIDI_CFG_CH(cfg);
                uint8_t mmd = MIDI_CFG_MODE(cfg);
                int sel = (t == (int)(st.active_trk & 7u));
                f32 cx0 = 8.0f + (f32)t * 28.0f;
                char cell[6], *cp = cell;
                if (cur_a != midi_act_seen[t]) {
                    midi_act_seen[t] = cur_a;
                    midi_act_t[t] = 0.14f;
                } else if (midi_act_t[t] > 0.0f) {
                    midi_act_t[t] = maxf(0.0f, midi_act_t[t] - vis.dt);
                }
                if (mch == 0u) {
                    put_s(cell, "--");
                } else {
                    cp = put_i(cp, (int)mch);
                    *cp++ = mmd == MIDI_TRK_EXT ? 'E' : mmd == MIDI_TRK_BOTH ? 'B' : 'I';
                    *cp = 0;
                }
                if (sel) {
                    g_rect(cx0, 48.0f, 26.0f, 22.0f, intro);
                    g_mode(G_PAINT);
                    fit_text(cx0 + 13.0f, 54.0f, cell, 10.0f, 22.0f, 0.0f);
                    if (midi_act_t[t] > 0.0f)
                        g_rect(cx0 + 21.0f, 51.0f, 2.5f, 2.5f, 0.0f);
                    g_mode(G_MAX);
                } else {
                    f32 ba = (mmd != MIDI_TRK_INT && mch > 0u) ? 0.72f : 0.34f;
                    f32 ta = (mmd != MIDI_TRK_INT && mch > 0u) ? 0.94f : 0.48f;
                    g_rect(cx0, 48.0f, 26.0f, 1.0f, ba * intro);
                    g_rect(cx0, 69.0f, 26.0f, 1.0f, ba * intro);
                    g_rect(cx0, 48.0f, 1.0f, 22.0f, ba * intro);
                    g_rect(cx0 + 25.0f, 48.0f, 1.0f, 22.0f, ba * intro);
                    fit_text(cx0 + 13.0f, 54.0f, cell, 10.0f, 22.0f, ta * intro);
                    if (midi_act_t[t] > 0.0f)
                        g_rect(cx0 + 21.0f, 51.0f, 2.5f, 2.5f, 1.0f * intro);
                }
            }
            ui_draw_param_bays4_rect(bays, hi_col, intro, clampf(vis.level, 0.0f, 1.0f), 75.0f, 103.0f);
        } else if (page == PG_ECHO) {
            const SeqChain *ec = seq_chain_live();
            uint8_t em = ec->fx_flags & ECHO_FLAG_MODE_MASK;
            int t;
            for (t = 0; t < ECHO_NMODE; t++) {
                int on = (t == (int)em);
                f32 cx0 = 8.0f + (f32)t * 56.0f;
                if (on) {
                    g_rect(cx0, 48.0f, 54.0f, 22.0f, intro);
                    g_mode(G_PAINT);
                    fit_text(cx0 + 27.0f, 54.0f, ECHO_MODE_S[t], 9.0f, 50.0f, 0.0f);
                    g_mode(G_MAX);
                } else {
                    g_rect(cx0, 48.0f, 54.0f, 1.0f, 0.34f * intro);
                    g_rect(cx0, 69.0f, 54.0f, 1.0f, 0.34f * intro);
                    g_rect(cx0, 48.0f, 1.0f, 22.0f, 0.34f * intro);
                    g_rect(cx0 + 53.0f, 48.0f, 1.0f, 22.0f, 0.34f * intro);
                    fit_text(cx0 + 27.0f, 54.0f, ECHO_MODE_S[t], 9.0f, 50.0f, 0.50f * intro);
                }
            }
            ui_draw_param_bays4_rect(bays, hi_col, intro, clampf(vis.level, 0.0f, 1.0f), 75.0f, 103.0f);
        } else if (page == PG_MFLT) {
            const SeqChain *bc = seq_chain_live();
            int t;
            for (t = 0; t < NTRK; t++) {
                int on = (bc->chorus_mask >> t & 1u) != 0u;
                f32 cx0 = 8.0f + (f32)t * 28.0f;
                char cell[4];
                cell[0] = 'T';
                cell[1] = (char)('1' + t);
                cell[2] = 0;
                if (on) {
                    g_rect(cx0, 48.0f, 26.0f, 22.0f, (bc->chorus_mode ? 1.0f : 0.72f) * intro);
                    g_mode(G_PAINT);
                    fit_text(cx0 + 13.0f, 54.0f, cell, 10.5f, 22.0f, 0.0f);
                    g_mode(G_MAX);
                } else {
                    g_rect(cx0, 48.0f, 26.0f, 1.0f, 0.34f * intro);
                    g_rect(cx0, 69.0f, 26.0f, 1.0f, 0.34f * intro);
                    g_rect(cx0, 48.0f, 1.0f, 22.0f, 0.34f * intro);
                    g_rect(cx0 + 25.0f, 48.0f, 1.0f, 22.0f, 0.34f * intro);
                    fit_text(cx0 + 13.0f, 54.0f, cell, 10.5f, 22.0f, 0.45f * intro);
                }
            }
            ui_draw_param_bays4_rect(bays, hi_col, intro, clampf(vis.level, 0.0f, 1.0f), 75.0f, 103.0f);
        } else {
            ui_draw_param_bays4(bays, hi_col, intro, clampf(vis.level, 0.0f, 1.0f));
        }
    }

    /* Zone 4 Bottom 4-Encoder Strip (K1..K4): locked drawStrip4 (y=188..240) on 4-Bay pages, Layout A on Scopes */
    if (is_scope) {
        for (i = 0; i < 4; i++) {
            const ParamDef *pm = page_param(page, i);
            f32 cx = 30.0f + (f32)i * 60.0f;
            f32 bx0 = cx - 26.0f;
            f32 frac = col_target(page, i);
            g_dim(intro);
            g_rect(bx0, 183.0f, 52.0f, 3.0f, 0.26f);
            if (frac > 0.01f) g_rect(bx0, 182.0f, maxf(2.0f, 52.0f * frac), 5.0f, i == active_col ? 1.0f : 0.82f);
            value_text(page, i, buf);
            fit_text(cx, 192.0f, pm->name, 11.0f, 52.0f, 0.80f);
            fit_text(cx, 211.0f, buf, 18.5f, 54.0f, 1.0f);
            g_dim(1.0f);
        }
    } else {
        g_dim(intro);
        g_rect(4.0f, 188.0f, 232.0f, 1.0f, 0.32f);
        for (i = 0; i < 4; i++) {
            const ParamDef *pm = page_param(page, i);
            f32 cx = 30.0f + (f32)i * 60.0f;
            value_text(page, i, buf);
            fit_text(cx, 193.5f, pm->name, 10.5f, 54.0f, i == hi_col ? 1.0f : 0.68f);
            fit_text(cx, 214.0f, buf, 14.0f, 54.0f, 1.0f);
        }
        g_dim(1.0f);
    }
}

static SMALL char *put_tenths(char *d, int v10)
{
    d = put_i(d, v10 / 10); *d++ = '.'; return put_i(d, v10 % 10);
}

static void draw_perf_hud(void)
{
    char b[48], *p;
    int i;
    p = put_s(b, "F"); p = put_i(p, perf.fps);
    p = put_s(p, " A"); p = put_i(p, perf.aud_avg); p = put_s(p, "/"); p = put_i(p, perf.aud_max);
    p = put_s(p, "% O"); p = put_i(p, perf.ovr);
    p = put_s(p, " V"); p = put_i(p, eng_active_voices()); p = put_s(p, "/"); p = put_i(p, perf.vcap);
    p = put_s(p, perf.cpu2 ? " C2" : " C1");
    g_mode(G_PAINT);
    g_rect(0.0f, 0.0f, 240.0f, 38.0f, 0.0f);
    g_mode(G_MAX);
    g_text(6.0f, 2.0f, b, 8.0f, 1.1f, 1.0f, 0);
    p = put_s(b, "D"); p = put_tenths(p, perf.draw10);
    p = put_s(p, " S"); p = put_tenths(p, perf.send10);
    p = put_s(p, " W"); p = put_i(p, perf.wait_us);
    p = put_s(p, " K"); p = put_i(p, perf.stk);
    p = put_s(p, " B"); p = put_i(p, perf.kb);
    g_text(6.0f, 14.0f, b, 8.0f, 1.1f, 0.85f, 0);
    for (p = b, i = 0; i < H1_NSTAGE; i++) {     /* A's parts: Notes, Tracks, Voices, Mix, fX */
        if (i) *p++ = ' ';
        *p++ = "NTVMX"[i];
        p = put_i(p, iclamp(perf.st_avg[i], 0, 99)); *p++ = '/'; p = put_i(p, iclamp(perf.st_max[i], 0, 99));
    }
    *p = 0;
    g_text(6.0f, 26.5f, b, 7.4f, 1.1f, 1.0f, 0);
}

SMALL void ui_frame(uint32_t now_ms)
{
    f32 dt;
    int i;
    if (now_ms < now) {
        for (i = 0; i < H1_NBTN; i++)
            if (btn_ms[i] > now_ms) btn_ms[i] = now_ms;
        if (ui_last_input_ms > now_ms) ui_last_input_ms = now_ms;
        if (last_draw_ms > now_ms) last_draw_ms = now_ms;
    }
    now = now_ms;
    holds();
    eng_view_pat(ui_seq_pat());                  /* (for MIDI's notes, and what still sounds) */

    /* C9 Post-Draw Quiet-Window Frame Throttle:
     * When idle >= 250 ms under audio load, enforce a true post-draw XIP-quiet gap (stamped by h1_frame_done()
     * after draw+flush, or fallback start-to-start for host callers):
     *   aud_avg >= 78% || aud_max >= 98% -> >= 65 ms post-draw quiet (~10-14 fps, guarantees Core 0 XIP I-cache relief)
     *   aud_avg >= 65%                   -> >= 28 ms post-draw quiet (44 ms start-to-start fallback, ~22 fps)
     * Any knob/button/key/MIDI edit immediately wakes back to full rate with 0 ms latency. */
    {
        uint32_t gap_ms = (perf.aud_avg >= 78u || perf.aud_max >= 98u) ? 65u
                        : (perf.aud_avg >= 65u) ? (ui_frame_done_seen ? 28u : 44u) : 0u;
        if (gap_ms && frame_n > 1u && !ui_input_dirty &&
            btn_held == 0u && !ui_seq_saving() &&
            (uint32_t)(now_ms - ui_last_input_ms) >= 250u &&
            (uint32_t)(now_ms - last_draw_ms) < gap_ms) {
            ui_throttled = 1u;
            return;
        }
    }
    ui_throttled = 0u;
    ui_input_dirty = 0u;
    last_draw_ms = now_ms;

    dt = clampf((f32)(now - last_ms) * 0.001f, 0.001f, 0.05f);
    if (!frame_n) dt = 0.016f;
    last_ms = now;
    frame_n++;
    tsec += dt;

    eng_snapshot(&vis);
    /* Direct zero-lag 1:1 knob visual response (kills fast-sweep visual stutter completely!) */
    for (i = 0; i < 4; i++) {
        vk[i] = sat(vis.k[i]);
        vkv[i] = 0.0f;
        vis.k[i] = vk[i];
    }
    vis.t = tsec;
    vis.dt = dt;
    vis.rng = &vrng;
    vis.algo = h1_algorithm();
    vis.algo_t = sat(vis.algo_t + dt / 0.4f);
    page_t += dt;
    if (active_col_t > 0.0f) {
        active_col_t -= dt;
        if (active_col_t < 0.0f) active_col_t = 0.0f;
    }
    toast_t += dt;
    ui_oled_tick_pulse(dt);
    vol_t += dt;
    ring_t += dt;
    ring_up += dt;

    build_palette();
    g_clear();
    g_mode(G_MAX);
    g_dim(1.0f);
    g_origin(0.0f, 0.0f);
    if (ui_seq_active()) {
        ui_seq_draw_active();
        if (!ui_seq_saving()) draw_toast();
    } else if (page == PG_HOME) {
        ui_draw_oled_dashboard(&vis, st.active_trk, st.chromatic);
        if (ui_seq_rec() >= 2 && ui_seq_motion_rec()) {
            g_disc(126.0f, 12.0f, 3.4f, 1.0f);
        }
        draw_toast();
    } else {
        draw_page();
        draw_toast();
    }
    draw_volume();
    if (perf_on) draw_perf_hud();
    vis.fresh = 0;
    vis.enter += dt;
}

SMALL void ui_init(void)
{
    vis.fresh = 1;
    vis.algo = vis.algo_prev = h1_algorithm();
    vis.algo_t = 1.0f;
    force_full = 1;
    rq_n = rq_i = 0;
    pal_key[4] = 0;
    dirty = save_asked = 0;
    btn_held = 0;
    ring_kind = 0;
    glob_held = -1;
    master_raw = -1;
    ring_t = 9.0f;
    active_col_t = 0.0f;
    toast_dur = 1.25f;
    ui_last_input_ms = last_draw_ms = 0u;
    ui_throttled = ui_input_dirty = 0u;
    page = PG_HOME;
    { int8_t o = st.octave; ui_trk_oct_pat(0); if (o) ui_trk_oct_set(o); }      /* (the saved octave is the selected track's) */
    ui_seq_init();
    ui_frame_done_seen = 0u;
    sync_hand_from_track();
    seq_used = 0;
    reset_pick = 0;
    midi_sub = 0u;
    {
        int i;
        for (i = 0; i < NTRK; i++) {
            midi_act_seen[i] = eng_midi_trk_act(i);
            midi_act_t[i] = 0.0f;
        }
    }
}

/* ---- Dirty-tile presenting (unchanged from proven V07) -------------------------------- */
#define TILES (FB_W / 8)
#define PRESENT_RECT 200
#define PRESENT_GAP 256
static uint32_t row_tiles(int y)
{
    const uint32_t *wa = &g_fb_w[y * (FB_W / 4)], *wb = &prev_w[y * (FB_W / 4)];
    uint32_t m = 0;
    int t, i;
    if (force_full) return (1u << TILES) - 1u;
    for (t = 0; t < TILES; t++, wa += 2, wb += 2) {
        const uint8_t *a, *b;
        if (wa[0] == wb[0] && wa[1] == wb[1]) continue;
        a = (const uint8_t *)wa;
        b = (const uint8_t *)wb;
        for (i = 0; i < 8; i++)
            if (a[i] != b[i] && pal[a[i]] != pal[b[i]]) { m |= 1u << t; break; }
    }
    return m;
}

void h1_present_begin(void)
{
    int y = 0;
    rq_n = rq_i = 0;
    rq_bytes = 0;
    if (ui_throttled && !force_full) return;
    while (y < FB_H) {
        uint32_t rm[20], all = row_tiles(y);
        int n = 0, y0 = y, t = 0;
        if (!all) { y++; continue; }
        rm[n++] = all;
        for (y++; y < FB_H && n < 20; y++) {
            uint32_t m = row_tiles(y);
            if (!m) break;
            rm[n++] = m;
            all |= m;
        }
        while (t < TILES) {
            uint32_t run;
            int t0, t1, r0 = 0, r1 = n - 1, yy, x0, x1;
            if (!(all >> t & 1u)) { t++; continue; }
            t0 = t1 = t;
            for (;;) {
                int u = t1 + 1;
                while (u < TILES && !(all >> u & 1u)) u++;
                if (u >= TILES) break;
                if ((u - t1 - 1) * 8 * n * 2 > PRESENT_GAP && rq_n < RQ_MAX - FB_H) break;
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
                for (k = 0; k < nw; k++) dst[k] = src[k];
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

int h1_present_next(int *x, int *y, int *w, int *h)
{
    if (rq_i >= rq_n) return 0;
    *x = rq[rq_i][0]; *y = rq[rq_i][1]; *w = rq[rq_i][2]; *h = rq[rq_i][3];
    rq_i++;
    return 1;
}
SMALL int h1_present_left(void) { return rq_n - rq_i; }
SMALL uint32_t h1_present_bytes(void) { return rq_bytes; }
SMALL int h1_present_rects(void) { return rq_n; }
SMALL const uint8_t *h1_panel(void) { return prev_fb; }
SMALL void h1_while_drawing(void (*fn)(void)) { g_poll_fn = fn; }

uint32_t h1_present(h1_blit_fn blit)
{
    int x, y, w, h;
    h1_present_begin();
    while (h1_present_next(&x, &y, &w, &h))
        if (blit) blit(x, y, w, h);
    return rq_bytes;
}

SMALL const uint8_t *h1_framebuffer(void) { return g_fb; }
SMALL const uint16_t *h1_palette(void) { return pal; }

/* ---- 4-Tier Additive Hardware LED Ladder ---------------------------------------------- */
#define ALL_KEYS_MASK ((1u << H1_NKEYS) - 1u)

static SMALL uint32_t scale_key_mask(void)
{
    uint32_t m = 0;
    int k, n;
    for (k = 0; k < H1_NKEYS; k++) {
        n = 53 + k + 12 * st.octave;
        if (st.keys[1] ? scale_snap(n) == n : n % 12 == st.keys[0] % 12)
            m |= 1u << k;
    }
    return m;
}

SMALL uint32_t h1_key_leds_hi(void)
{
    uint32_t m = 0u;
    if (ui_seq_active()) {
        m = ui_seq_key_leds_hi();
        if (seq_playing()) m |= ui_seq_playhead_led();
        return m;
    }
    if (opt[OPT_LEDS] == LEDS_ALLHI) return ALL_KEYS_MASK;
    /* Show live sequencer playhead LED on EVERY page whenever playing (including ALL LO / ALL MED)! */
    if (seq_playing())
        m |= ui_seq_playhead_led();
    if (opt[OPT_LEDS] != LEDS_SCALE && opt[OPT_LEDS] != LEDS_ALLLO && opt[OPT_LEDS] != LEDS_ALLMED)
        m |= ui_seq_global_leds_hi();
    return m;
}

/* Hand-played keys: the key under the finger lights, whatever note the track makes of it (a drum plays
 * note 60, a scale moves the note). Notes with no finger on them (MIDI, HOLD) light where they sound. */
static SMALL uint32_t played_leds(void)
{
    uint32_t m = eng_sounding_lo();
    int k, base = 53 + 12 * st.octave + opt[OPT_TRANS] - TRANS_MID;
    for (k = 0; k < H1_NKEYS; k++)
        if (key_down[k]) {
            int s = (int)key_note[k] - base;
            if (s >= 0 && s < H1_NKEYS && !key_down[s]) m &= ~(1u << s);
        }
    for (k = 0; k < H1_NKEYS; k++) if (key_down[k]) m |= 1u << k;
    return m;
}

SMALL uint32_t h1_key_leds(void)
{
    uint32_t m;
    if (ui_seq_active()) return ui_seq_key_leds() | (ui_seq_mode() == UISQ_TRACKS ? played_leds() : 0u);
    if (opt[OPT_LEDS] == LEDS_ALLMED) return ALL_KEYS_MASK;
    if (opt[OPT_LEDS] == LEDS_ALLLO) {
        uint32_t hk = 0u;
        int k;
        for (k = 0; k < H1_NKEYS; k++) if (key_down[k]) hk |= 1u << k;
        return hk;
    }
    if (opt[OPT_LEDS] == LEDS_SCALE) return scale_key_mask() ^ played_leds();
    m = played_leds();
    if (page == PG_ECHO) {
        static const uint8_t ECHO_WKEY[ECHO_NMODE + 1] = {0, 2, 4, 6, 14};
        uint8_t fl = seq_chain_live()->fx_flags;
        uint8_t em = fl & ECHO_FLAG_MODE_MASK;
        m |= 1u << ECHO_WKEY[em];
        if (fl & ECHO_FLAG_FREE) m |= 1u << ECHO_WKEY[ECHO_NMODE];
    }
    if (page == PG_MFLT) {
        static const uint8_t BUS_WKEY[8] = {0, 2, 4, 6, 7, 9, 11, 12};
        uint8_t cm = seq_chain_live()->chorus_mask;
        int wi;
        for (wi = 0; wi < 8; wi++)
            if (cm >> wi & 1u) m |= 1u << BUS_WKEY[wi];
    }
    return m | ui_seq_global_leds();
}

SMALL uint32_t h1_key_leds_mid(void)
{
    if (ui_seq_active()) return ui_seq_key_leds_mid();
    if (opt[OPT_LEDS] == LEDS_ALLLO) return ALL_KEYS_MASK & ~(h1_key_leds() | h1_key_leds_hi());
    if (opt[OPT_LEDS] == LEDS_SCALE || opt[OPT_LEDS] == LEDS_ALLMED || opt[OPT_LEDS] == LEDS_ALLHI) return 0u;
    return ui_seq_global_leds_mid() & ~(h1_key_leds() | h1_key_leds_hi());
}

SMALL uint32_t h1_key_leds_ulow(void)
{
    if (ui_seq_active()) return ui_seq_key_leds_ulow();
    if (opt[OPT_LEDS] == LEDS_SCALE || opt[OPT_LEDS] >= LEDS_ALLLO) return 0u;
    return ui_seq_global_leds_ulow();
}

int h1_play_red(void)
{
    int r = ui_seq_rec();
    return r == 2 || (r == 3 && fractf(tsec * 0.8f) < 0.5f);
}
int h1_seq_playing(void) { return seq_playing(); }

SMALL uint32_t h1_button_leds(void)
{
    uint32_t m = 0;
    int blink = fractf(tsec * 2.5f) < 0.5f;
    if (ui_seq_active()) {
        switch (ui_seq_mode()) {
        case UISQ_GRID: case UISQ_TB3PO: case UISQ_CHAIN: m |= 1u << H1_BTN_SEQ; break;
        case UISQ_TRACKS: m |= 1u << H1_BTN_SEL; break;
        case UISQ_TRIG: m |= 1u << H1_BTN_EDIT; break;
        case UISQ_SIDE: case UISQ_MASTER: m |= 1u << H1_BTN_FX; break;
        case UISQ_SONG: m |= 1u << H1_BTN_SAVE; break;
        case UISQ_POOL: m |= 1u << H1_BTN_SEQ; break;
        default: break;
        }
    } else if (page != PG_HOME) {
        if (page == PG_FX || page == PG_ECHO || page == PG_SPACE || page == PG_MFLT) m |= 1u << H1_BTN_FX;
        else if (page == PG_FLTR || page == PG_ENV) m |= 1u << H1_BTN_ENV;
        else if (page == PG_LFO) m |= 1u << H1_BTN_LFO;
        else if (page == PG_KEYS) m |= 1u << H1_BTN_SEL;
        else if (page == PG_ARP) m |= 1u << H1_BTN_ARP;
        else if (is_glo_tab(page)) m |= 1u << H1_BTN_GLO;
    }
    if (st.ip[st.inst].arp[0] && (page == PG_ARP || vis.beat < 0.25f)) m |= 1u << H1_BTN_ARP;
    if (seq_playing()) m |= 1u << H1_BTN_PLAY;
    {
        int r = ui_seq_rec();
        if (r == 1 || (r == 2 && blink) || (r == 3 && fractf(tsec * 0.8f) < 0.5f))
            m |= 1u << H1_BTN_REC;
    }
    if (st.octave < 0) m |= 1u << H1_BTN_OCTDN;
    if (st.octave > 0) m |= 1u << H1_BTN_OCTUP;
    return m;
}

SMALL int h1_state_dirty(void) { return dirty && now - dirty_ms > 1500u; }
SMALL int h1_state_asked(void) { return save_asked; }
SMALL void h1_state_saved(void) { dirty = save_asked = 0; }
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute pop
#endif
