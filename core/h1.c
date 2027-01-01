/* h1 - start-up and saved state (State v12 for BOB-OS V08).
 * Migrates legacy State v4, v5, v6, v8, v9, v10, and v11 cleanly into V08's 9-machine
 * universal architecture with zero unaligned word reads. */
#include "internal.h"
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute push (__attribute__((minsize)), apply_to = function)
#endif
#include "seq.h"
#include "drums.h"
#include "juno.h"
#include "bass_voice.h"
#include "mach_synth.h"
#include "mach_stab.h"
#include "mach_fm.h"

/* Legacy 14-instrument (v10/v11, post-BARD removal) -> V08 9-machine mapping (Section 4.2):
 *  0 COZY   -> JUNO      | 1 ORBIT  -> JUNO      | 2 KOI    -> JUNO | 3 HAUNT -> JUNO
 *  4 TIDE   -> JUNO | 5 PIP    -> JUNO  | 6 BONK   -> BD-ANLG  | 7 URCHIN-> JUNO
 *  8 TWANG  -> JUNO  | 9 LAVA   -> BASS-303  | 10 KNOT  -> JUNO   | 11 INK  -> BASS-303
 * 12 TURBO  -> JUNO    | 13 TILT  -> HH-METAL */
static const uint8_t LEGACY_TO_V08[H1_OLD_NINST] = {
    MACH_JUNO,      /* 0: COZY */
    MACH_JUNO,      /* 1: ORBIT */
    MACH_JUNO,      /* 2: KOI */
    MACH_JUNO, /* 3: HAUNT */
    MACH_JUNO, /* 4: TIDE */
    MACH_JUNO,      /* 5: PIP */
    MACH_KICK,     /* 6: BONK */
    MACH_JUNO,      /* 7: URCHIN */
    MACH_JUNO,      /* 8: TWANG */
    MACH_BASS,  /* 9: LAVA */
    MACH_JUNO,      /* 10: KNOT */
    MACH_BASS,  /* 11: INK */
    MACH_JUNO,      /* 12: TURBO */
    MACH_PERC   /* 13: TILT */
};

SMALL uint8_t v08_migrate_inst(uint8_t old_inst)
{
    return old_inst < H1_OLD_NINST ? LEGACY_TO_V08[old_inst] : MACH_DT_SMP;
}

/* a sound's own knobs, coming from sound FROM (-1: from another machine). The first six 303s keep the knobs among themselves */
SMALL void strip_algo(TrackStrip *ts, int inst, int algo, int from)
{
    int k;
    if (inst == MACH_BASS && (algo < 0 || algo >= NALGOS(inst))) algo = 0;
    if (DR_IS(inst)) dr_strip_default(ts, inst, algo);
    else if (inst == MACH_JUNO) juno_strip(ts, algo);
    else if (inst == MACH_SYNTH) syn_strip(ts, algo);
    else if (inst == MACH_STAB) stab_strip(ts, algo);
    else if (inst == MACH_FM) fm_strip(ts, algo);
    else if (inst == MACH_BASS && !BASS_SHARE(algo, from))
        for (k = 0; k < 4; k++) {
            ts->src[k] = (uint8_t)bass_def(algo, k);
            ts->amp[k] = (uint8_t)bass_def(algo, k + 4);
        }
}

SMALL void strip_default(TrackStrip *ts, int inst, int algo)
{
    int i;
    const InstDef *def;
    const MachineMeta *mm;
    if (inst < 0 || inst >= NINST) inst = MACH_DT_SMP;
    def = insts[inst];
    mm = &mach_meta[inst];
    for (i = 0; i < 4; i++) {
        ts->src[i] = def->def.knob0[i];
        ts->flt[i] = mm->def_flt[i];
        ts->amp[i] = mm->def_amp[i];
        ts->lfo[i] = def->def.lfo[i];
    }
    ts->lfo_mode = LFO_FREE;
    strip_algo(ts, inst, algo, -1);
}

SMALL void knobs_default(int inst, int algo)
{
    int a, k;
    if (inst < 0 || inst >= NINST) return;
    for (a = 0; a < NALGO; a++)
        if (algo < 0 || a == algo)
            for (k = 0; k < 4; k++)
                KNOBS(inst, a)[k] = DR_IS(inst) && a < NALGOS(inst) ? dr_algo(inst, a)->k[k].def : insts[inst]->def.knob0[k];
}

SMALL static void inst_default(int i)
{
    st.ip[i] = insts[i]->def;
    knobs_default(i, -1);
    st.ink[i][0] = insts[i]->ink[0];
    st.ink[i][1] = insts[i]->ink[1];
    st.ink[i][2] = insts[i]->ink[2];
}

static uint32_t cur_fw_stamp;

SMALL void h1_set_fw_stamp(uint32_t stamp)
{
    cur_fw_stamp = stamp;
    st.fw_stamp = stamp;
}

SMALL int h1_state_matches_stamp(const void *blob, uint32_t size, uint32_t stamp)
{
    const uint8_t *b = (const uint8_t *)blob;
    uint32_t magic = 0u, got = 0u, n;
    if (!blob || !stamp || size != (uint32_t)sizeof(H1State))
        return 0;
    for (n = 0; n < 4u; n++) {
        ((uint8_t *)&magic)[n] = b[n];
        ((uint8_t *)&got)[n] = b[offsetof(H1State, fw_stamp) + n];
    }
    return magic == H1_MAGIC && b[offsetof(H1State, version)] == H1_VERSION && got == stamp;
}

SMALL static void defaults(void)
{
    int i;
    uint8_t *p = (uint8_t *)&st;
    for (i = 0; i < (int)sizeof st; i++)
        p[i] = 0;
    st.magic = H1_MAGIC;
    st.version = H1_VERSION;
    st.fw_stamp = cur_fw_stamp;
    st.glo[0] = 120;                             /* Digitakt default 120 BPM */
    st.glo[2] = 50;                              /* tune: centre */
    st.glo[3] = 100;                             /* bright */
    st.seq[5] = CLICK_REC;                       /* click */
    st.ninst = NINST;
    st.rsv[2] = 3u;                              /* MAX VOL 70%: headphones first */
    st.rsv[1] = 1u << 6;                         /* PLAY | FX = ALL: ECHO set on one track is there on the next */
    st.active_trk = 0;
    st.chromatic = 0;
    for (i = 0; i < NINST; i++)
        inst_default(i);
    for (i = 0; i < NTRK; i++) {
        strip_default(&st.trk[i], MACH_DT_SMP, 0);
        st.midi_cfg[i] = MIDI_CFG_DEFAULT(i);
    }
    st.midi_g[0] = 0u;                           /* CLK OFF, CC OFF */
    st.midi_g[1] = MIDI_PORT_USB | MIDI_PORT_BLE;
}

uint8_t opt[NOPT];
static const uint8_t OPT_MAX[NOPT] = {16, 2, 1, 1, 1, 1, 2, 5, 1, 10, 7, 24, 2, 1};
const uint8_t KEYVEL[8] = {127, 112, 96, 80, 64, 48, 32, 16};

SMALL void opt_unpack(void)
{
    int i;
    opt[OPT_CHAN] = st.rsv[0] & 31u;
    opt[OPT_PEDAL] = st.rsv[0] >> 5 & 1u;
    opt[OPT_WHEEL] = st.rsv[0] >> 6 & 1u;
    opt[OPT_LEDS] = (uint8_t)((st.rsv[0] >> 7 & 1u) | ((st.rsv[1] >> 7 & 1u) << 1) | ((st.rsv[3] >> 7 & 1u) << 2));
    opt[OPT_BEND] = st.rsv[1] & 3u;
    opt[OPT_ANIM] = st.rsv[1] >> 2 & 1u;
    opt[OPT_JOSC] = st.rsv[1] >> 3 & 1u;
    opt[OPT_RECSTART] = st.rsv[2] >> 7 & 1u;
    opt[OPT_SCREEN] = st.rsv[1] >> 4 & 3u;
    opt[OPT_FX] = st.rsv[1] >> 6 & 1u;
    opt[OPT_MAXVOL] = st.rsv[2] & 15u;
    opt[OPT_KEYVEL] = st.rsv[2] >> 4 & 7u;
    opt[OPT_TRANS] = (st.rsv[3] & 31u) ? (uint8_t)((st.rsv[3] & 31u) - 4u) : TRANS_MID;
    opt[OPT_VOICE] = st.rsv[3] >> 5 & 3u;
    for (i = 0; i < NOPT; i++)
        if (opt[i] > OPT_MAX[i])
            opt[i] = i == OPT_TRANS ? TRANS_MID : 0;
    opt_pack();
}

SMALL void opt_pack(void)
{
    st.rsv[0] = (uint8_t)(opt[OPT_CHAN] | opt[OPT_PEDAL] << 5 | opt[OPT_WHEEL] << 6 | ((opt[OPT_LEDS] & 1u) << 7));
    st.rsv[1] = (uint8_t)(opt[OPT_BEND] | opt[OPT_ANIM] << 2 | opt[OPT_JOSC] << 3 | opt[OPT_SCREEN] << 4
                          | opt[OPT_FX] << 6 | (((opt[OPT_LEDS] >> 1) & 1u) << 7));
    st.rsv[2] = (uint8_t)(opt[OPT_MAXVOL] | ((opt[OPT_KEYVEL] & 7u) << 4) | ((opt[OPT_RECSTART] & 1u) << 7));
    st.rsv[3] = (uint8_t)((opt[OPT_TRANS] + 4u) | ((opt[OPT_VOICE] & 3u) << 5) | (((opt[OPT_LEDS] >> 2) & 1u) << 7));
}

SMALL void h1_init(uint32_t sample_rate)
{
    int t;
    defaults();
    h1_upresets_init();
    opt_unpack();
    eng_init(sample_rate);
    for (t = 0; t < NTRK; t++)
        st.trk[t] = seq_live_pat(0)->trk[t].strip;
    ui_init();
}

void h1_frame(uint32_t now_ms) { ui_frame(now_ms); }
void h1_render(int32_t *lr, uint32_t n) { H1_FAR(eng_render)(lr, n); }
void h1_stems(int16_t *(*get)(uint32_t off, uint32_t *run), uint32_t stride) { eng_stems(get, stride); }

SMALL const void *h1_state(uint32_t *size)
{
    if (size)
        *size = (uint32_t)sizeof st;
    return &st;
}

typedef char v4_is_664_bytes[H1_VERSION_4_SIZE == 664u ? 1 : -1];
typedef char v5_is_920_bytes[H1_VERSION_5_SIZE == 920u ? 1 : -1];
typedef char v6_is_1880_bytes[H1_VERSION_6_SIZE == 1880u ? 1 : -1];
typedef char v8_is_3160_bytes[H1_VERSION_8_SIZE == 3160u ? 1 : -1];
typedef char v10_is_3344_bytes[H1_VERSION_10_SIZE == 3344u ? 1 : -1];
typedef char old_head_is_the_same[offsetof(H1Old, ip) == offsetof(H1State, ip) ? 1 : -1];
typedef char v11_head_is_the_same[offsetof(H1V11, knob) == offsetof(H1State, knob) ? 1 : -1];
typedef char the_slots_hold_the_instruments[NINST <= NSLOT && NINST * NALGO < 255 ? 1 : -1];
typedef char v12_fits_a_store_object[sizeof(H1State) <= 3840u ? 1 : -1];

SMALL static void bytes(void *to, const uint8_t *from, uint32_t n)
{
    uint8_t *d = (uint8_t *)to;
    while (n--)
        *d++ = *from++;
}

SMALL int h1_state_load(const void *blob, uint32_t size)
{
    const uint8_t *b = (const uint8_t *)blob;
    uint8_t *d = (uint8_t *)&st;
    uint32_t magic = 0, n;
    uint8_t ver;
    int i, j, a;
    if (!blob || size != (uint32_t)sizeof st)
        return -1;
    for (n = 0; n < 4u; n++)
        ((uint8_t *)&magic)[n] = b[n];
    /* Accept current H1_VERSION (29) and migrate v25..v28 preserving user prefs & MIDI settings
     * (v25/v26 flush stale C3 bass/octave; v27 refreshes HATS/TOM; v28 refreshes DIGI OPEN 50/68/60/30). */
    ver = b[offsetof(H1State, version)];
    if (magic != H1_MAGIC || (ver != H1_VERSION && ver != 25u && ver != 26u && ver != 27u && ver != 28u))
        return -1;

    defaults();
    bytes(d, b, (uint32_t)sizeof st);

    opt_unpack();
    if (opt[OPT_MAXVOL] >= 10u) {
        opt[OPT_MAXVOL] = 9u;                    /* V07 D9/P2-12: cold boot never silent at MAX VOL = OFF */
        opt_pack();
    }
    st.ninst = NINST;
    st.version = H1_VERSION;
    if (ver == 25u || ver == 26u) {
        /* Migrate v25/v26 -> v29: keep opt/rsv, midi_cfg, midi_g, glo; flush stale cached bass & octave */
        st.active_trk = 0u;
        st.octave = 0;
        st.trk_ov_mask = 0u;
        inst_default(MACH_BASS);
        inst_default(MACH_HATS);
        inst_default(MACH_TOM);
    } else if (ver == 27u) {
        /* Migrate v27 -> v29: keep opt/rsv, midi_cfg, midi_g, glo, and locked basses untouched;
         * refresh cached default drum params on HATS / TOM tracks so updated C5/C6 defaults take effect cleanly. */
        inst_default(MACH_HATS);
        inst_default(MACH_TOM);
        for (i = 0; i < NTRK; i++) {
            uint8_t mi = (st.trk_ov_mask >> i & 1u) ? st.trk_ov_inst[i] : (i == 2 || i == 3 ? MACH_HATS : 0xFFu);
            uint8_t al = (st.trk_ov_mask >> i & 1u) ? st.trk_ov_algo[i] : (uint8_t)(i == 3 ? 1u : 0u);
            if (mi == MACH_HATS || mi == MACH_TOM)
                strip_default(&st.trk[i], mi, al);
        }
    } else if (ver == 28u) {
        /* Migrate v28 -> v29: refresh cached DIGI OPEN (HATS algo 9 -> 50/68/60/30) without touching basses/octave/opt/MIDI */
        knobs_default(MACH_HATS, 9);
        for (i = 0; i < NTRK; i++) {
            uint8_t mi = (st.trk_ov_mask >> i & 1u) ? st.trk_ov_inst[i] : (i == 2 || i == 3 ? MACH_HATS : 0xFFu);
            uint8_t al = (st.trk_ov_mask >> i & 1u) ? st.trk_ov_algo[i] : (uint8_t)(i == 3 ? 1u : 0u);
            if (mi == MACH_HATS && al == 9u)
                strip_default(&st.trk[i], MACH_HATS, 9);
        }
    }
    if (st.inst >= NINST) st.inst = 0;
    if (st.active_trk >= NTRK) st.active_trk = 0;
    st.chromatic = st.chromatic ? 1u : 0u;
    st.octave = (int8_t)iclamp(st.octave, -2, 2);
    st.hud = 0;
    if (st.seq[5] > 2) st.seq[5] = CLICK_REC;
    st.glo[0] = (uint8_t)iclamp(st.glo[0], 40, 240);
    st.glo[1] = (uint8_t)iclamp(st.glo[1], 0, 100);
    st.glo[2] = (uint8_t)iclamp(st.glo[2], 0, 100);
    st.glo[3] = (uint8_t)iclamp(st.glo[3], 20, 100);
    st.keys[0] %= 12u;
    if (st.keys[1] > 7u) st.keys[1] = 0u;
    if (st.keys[2] > 100u) st.keys[2] = 100u;
    if (st.keys[3] > 2u) st.keys[3] = 0u;

    for (i = 0; i < NINST; i++) {
        for (j = 0; j < 4; j++) {
            if (st.ip[i].knob0[j] > 100u) st.ip[i].knob0[j] = 100u;
            for (a = 0; a < NALGO; a++)
                if (KNOBS(i, a)[j] > 100u) KNOBS(i, a)[j] = 100u;
            if (st.ip[i].env[j] > 100u) st.ip[i].env[j] = 100u;
            if (st.ip[i].fx[j] > (j == 1 ? 7u : 100u)) st.ip[i].fx[j] = (j == 1 ? 7u : 100u);
        }
        if (st.ip[i].algo >= NALGOS(i)) st.ip[i].algo = 0u;
        if (st.ip[i].mix[IP_CUT] > 100u) st.ip[i].mix[IP_CUT] = 0u;
        if (st.ip[i].lfo[0] > 5u) st.ip[i].lfo[0] = 0u;
        if (st.ip[i].lfo[1] > 100u) st.ip[i].lfo[1] = 100u;
        if (st.ip[i].lfo[2] > 100u) st.ip[i].lfo[2] = 50u;
        if (st.ip[i].lfo[3] >= LFOD_COUNT) st.ip[i].lfo[3] = 0u;
        if (st.ip[i].arp[0] > 6u) st.ip[i].arp[0] = 0u;
        if (st.ip[i].arp[1] > 5u) st.ip[i].arp[1] = 3u;
        if (st.ip[i].arp[2] < 1u || st.ip[i].arp[2] > 4u) st.ip[i].arp[2] = 1u;
        if (st.ip[i].arp[3] < 5u || st.ip[i].arp[3] > 100u) st.ip[i].arp[3] = 75u;
    }
    for (i = 0; i < NTRK; i++) {
        TrackStrip *ts = &st.trk[i];
        for (j = 0; j < 4; j++) {
            if (ts->src[j] > 100u) ts->src[j] = 100u;
            if (ts->amp[j] > 100u) ts->amp[j] = 100u;
        }
        if (ts->flt[0] > 100u) ts->flt[0] = 100u;
        if (ts->flt[1] > 100u) ts->flt[1] = 100u;
        if (ts->flt[2] > 100u) ts->flt[2] = 50u;
        if (ts->flt[3] >= FLT_NTYPES) ts->flt[3] = FLT_LP2;
        if (ts->lfo[0] > 5u) ts->lfo[0] = 0u;
        if (ts->lfo[1] > 100u) ts->lfo[1] = 100u;
        if (ts->lfo[2] > 100u) ts->lfo[2] = 50u;
        if (ts->lfo[3] >= LFOD_COUNT) ts->lfo[3] = 0u;
        if (ts->lfo_mode >= LFO_NMODES) ts->lfo_mode = LFO_FREE;
        if (st.trk_ov_inst[i] >= NINST) st.trk_ov_inst[i] = MACH_DT_SMP;
        if (st.trk_ov_algo[i] >= NALGOS(st.trk_ov_inst[i])) st.trk_ov_algo[i] = 0u;
        if (st.trk_ov_lvl[i] > 100u) st.trk_ov_lvl[i] = 100u;
        {
            uint8_t mch = MIDI_CFG_CH(st.midi_cfg[i]);
            uint8_t mmd = MIDI_CFG_MODE(st.midi_cfg[i]);
            if (mch > 16u) mch = (uint8_t)(i + 1);
            if (mmd > MIDI_TRK_BOTH) mmd = MIDI_TRK_INT;
            st.midi_cfg[i] = MIDI_CFG_PACK(mch, mmd);
        }
    }
    {
        uint8_t clk = st.midi_g[0] & 3u;
        uint8_t cc = (st.midi_g[0] >> 2) & 3u;
        if (clk > MIDI_CLK_CONT) clk = MIDI_CLK_OFF;
        if (cc > MIDI_CC_PLK) cc = MIDI_CC_OFF;
        st.midi_g[0] = (uint8_t)(clk | (cc << 2));
        st.midi_g[1] &= (uint8_t)(MIDI_PORT_USB | MIDI_PORT_BLE | MIDI_BLE_BOOT);
        if (!(st.midi_g[1] & (MIDI_PORT_USB | MIDI_PORT_BLE)))
            st.midi_g[1] |= MIDI_PORT_USB;
    }
    eng_init(0);
    if (ver == 25u || ver == 26u) {
        /* Refresh INIT 1 strips & active track sound from freshly initialized Build C4/C2 Pattern 0 */
        int t;
        for (t = 0; t < NTRK; t++)
            st.trk[t] = seq_live_pat(0)->trk[t].strip;
        st.inst = seq_live_pat(0)->trk[st.active_trk & 7u].inst;
        st.ip[st.inst].algo = seq_live_pat(0)->trk[st.active_trk & 7u].algo;
    }
    /* Sync loaded State v23 MIDI Out settings into live SeqChain (for standalone reboots w/ no Song) */
    {
        SeqChain *ch = seq_chain_work();
        int t;
        for (t = 0; t < NTRK; t++) ch->midi_cfg[t] = st.midi_cfg[t];
        ch->midi_g[0] = st.midi_g[0];
        ch->midi_g[1] = st.midi_g[1];
        seq_chain_commit();
    }
    /* Sync loaded State v23 machine/algo/TrackStrips into Pattern A */
    {
        SeqPat *ep = seq_edit_pat(0);
        int t;
        uint8_t at = st.active_trk & 7u;
        uint8_t mi = st.inst;
        uint8_t al = st.ip[mi].algo;
        seq_track_set_inst(ep, at, mi, al);
        for (t = 0; t < NTRK; t++) {
            if (st.trk_ov_mask >> t & 1u) {
                seq_track_set_inst(ep, (uint8_t)t, st.trk_ov_inst[t], st.trk_ov_algo[t]);
                ep->trk[t].level = st.trk_ov_lvl[t];
            }
            ep->trk[t].strip = st.trk[t];
        }
        seq_one_juno(ep);
        seq_commit_pat(0);
    }
    ui_init();
    return 0;
}

SMALL void h1_state_apply_ov(void)
{
    if (st.trk_ov_mask) {
        SeqPat *ep = seq_edit_pat(0);
        int t;
        for (t = 0; t < NTRK; t++) {
            if (!(st.trk_ov_mask >> t & 1u)) continue;
            seq_track_set_inst(ep, (uint8_t)t, st.trk_ov_inst[t], st.trk_ov_algo[t]);
            ep->trk[t].level = st.trk_ov_lvl[t];
            ep->trk[t].strip = st.trk[t];
        }
        seq_one_juno(ep);
        seq_commit_pat(0);
    }
    if (st.trk_ov_flags & OV_MIDI_NEW) {
        SeqChain *ch = seq_chain_work();
        int t;
        for (t = 0; t < NTRK; t++) ch->midi_cfg[t] = st.midi_cfg[t];
        ch->midi_g[0] = st.midi_g[0];
        ch->midi_g[1] = st.midi_g[1];
        seq_chain_commit();
    }
}

SMALL int h1_instrument(void) { return st.inst; }
SMALL const char *h1_instrument_name(int i) { return i >= 0 && i < NINST ? insts[i]->name : ""; }
SMALL int h1_algorithm(void) { return st.inst < NINST ? (int)st.ip[st.inst].algo : 0; }
SMALL int h1_page(void) { return ui_page(); }
SMALL int h1_instrument_volume(int inst) { return inst >= 0 && inst < NINST ? INST_VOL(inst) : 0; }
SMALL void h1_two_cores(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void)) { eng_two_cores(run, wait); }
SMALL int h1_instrument_count(void) { return NINST; }
SMALL const char *h1_knob_name(int inst, int k) { return inst >= 0 && inst < NINST && k >= 0 && k < 4 ? insts[inst]->knob[k] : ""; }
/* A sampler track on a single-cycle wave has DETUNE and SUB where a sample has START and LEN */
SMALL const char *h1_src_name(int inst, int algo, int k)
{
    static const char *const SCW[4] = {"TUNE", "DETUNE", "SUB", "BIT"};
    if (inst == MACH_DT_SMP && dtsmp_sample_is_scw(algo)) return SCW[k & 3];
    if (DR_IS(inst)) return dr_knob_name(inst, algo, k);
    if (inst == MACH_BASS && !BASS_IS_303(algo)) return bv_knob_name(BASS_VOX_IDX(algo), k & 3);
    if (inst == MACH_SYNTH) return syn_knob_name(algo, k & 3);
    return insts[inst < NINST ? inst : 0]->knob[k & 3];
}

/* SRC knob k at v as the screens show it, "" for the number; and one turn of it: the JUNO's CHORUS has three positions */
SMALL const char *h1_src_text(int inst, int algo, int k, int v)
{
    if (inst == MACH_JUNO && k == 3) return juno_chorus_name[juno_chorus_of(v)];
    if (inst == MACH_SYNTH) return syn_src_text(algo, k, v);
    if (inst == MACH_STAB) return stab_src_text(algo, k, v);
    if (inst == MACH_FM) return fm_src_text(algo, k, v);
    k = h1_src_amp(inst, algo, k);
    return k == DR_AMP_TYPE ? dr_dist_name[iclamp(v, 0, 6)] : k == 1 && v >= 95 ? "INF" : "";
}
/* A drum whose source has fewer than four knobs has some of its other pages on the free ones: the AMP page's DEC, TYPE or
 * DRIVE, or the FLTR page's CUTOFF, one value in two places. Which AMP knob SRC knob k is, SRC_CUT CUTOFF; 0: its own */
SMALL int h1_src_amp(int inst, int algo, int k)
{
    int id = DR_IS(inst) ? dr_algo(inst, algo)->k[k & 3].id : 0;
    return id == DR_ID_DRIVE ? 3 : id == DR_ID_TYPE ? DR_AMP_TYPE : id == DR_ID_CUT ? SRC_CUT : id == DR_ID_DEC ? 1 : 0;
}
SMALL uint8_t *h1_src_at(TrackStrip *ts, int inst, int algo, int k)
{
    int a = h1_src_amp(inst, algo, k);
    return a == SRC_CUT ? &ts->flt[0] : a ? &ts->amp[a] : &ts->src[k & 3];
}
SMALL int h1_src_turn(int inst, int algo, int k, int v, int d)
{
    if (h1_src_amp(inst, algo, k) == DR_AMP_TYPE) return iclamp(v + (d > 0) - (d < 0), 0, 6);
    if (inst == MACH_SYNTH) return syn_src_turn(algo, k, v, d);
    if (inst == MACH_STAB) return stab_src_turn(algo, k, v, d);
    if (inst == MACH_FM) return fm_src_turn(algo, k, v, d);
    if (inst != MACH_JUNO || k != 3) return -1;
    return juno_chorus_knob(iclamp(juno_chorus_of(v) + (d > 0) - (d < 0), 0, 2));
}

SMALL const char *h1_algo_name(int inst, int a)
{
    if (inst < 0 || inst >= NINST || a < 0 || a >= NALGOS(inst))
        return "";
    if (inst == MACH_DT_SMP)
        return dtsmp_sample_name(a);
    if (DR_IS(inst))
        return dr_algo(inst, a)->name;
    if (inst == MACH_JUNO)
        return juno_name(a);
    if (inst == MACH_BASS)
        return bass_name(a);
    if (inst == MACH_SYNTH)
        return syn_name(a);
    if (inst == MACH_STAB)
        return stab_name(a);
    if (inst == MACH_FM)
        return fm_name(a);
    return insts[inst]->algo[a];
}
SMALL uint32_t h1_voices_active(void) { return eng_voices(); }
SMALL int h1_silent(void) { return eng_silent(); }
SMALL void h1_load(int pct) { eng_load(pct); }
SMALL void h1_speaker(int on) { eng_speaker(on); }
SMALL void h1_late_fn(int (*late)(void)) { eng_late_fn(late); }
SMALL void h1_clock_fn(uint32_t (*ticks)(void)) { eng_clock_fn(ticks); }
void h1_stage_take(uint32_t t[H1_NSTAGE]) { eng_stage_take(t); }
SMALL int h1_screen(void) { return opt[OPT_SCREEN]; }
SMALL int h1_midi_channel(void) { return opt[OPT_CHAN]; }
void (*eng_ble_fn)(int on);
uint8_t ui_ble_state, ui_ble_conn;
int32_t ui_ble_passkey = -1;

SMALL uint32_t h1_midi_out_ports(void)
{
    return (uint32_t)(seq_chain_live()->midi_g[1] & (MIDI_PORT_USB | MIDI_PORT_BLE));
}
SMALL int h1_midi_ble_boot(void)
{
    return (seq_chain_live()->midi_g[1] & MIDI_BLE_BOOT) != 0u;
}
SMALL void h1_ble_ctrl(void (*fn)(int on)) { eng_ble_fn = fn; }
SMALL void h1_ble_status(uint8_t state, uint8_t conn, int32_t passkey)
{
    ui_ble_state = state;
    ui_ble_conn = conn;
    ui_ble_passkey = passkey;
}
SMALL float h1_taper(float pos)
{
    f32 p = clampf(pos, 0.0f, 1.0f);
    return p * (0.60f + 0.40f * p);              /* C1 smooth perceptual pot taper: 0->0, 25%->-15.1 dB, 50%->-8.0 dB, 100%->1.0 */
}
SMALL int h1_volume_cap(void) { return 1000 - 100 * opt[OPT_MAXVOL]; }

SMALL void h1_ink(int inst, uint8_t rgb[3])
{
    int i;
    for (i = 0; i < 3; i++)
        rgb[i] = inst >= 0 && inst < NINST ? st.ink[inst][i] : 240;
}

SMALL void h1_set_ink(int inst, uint8_t r, uint8_t g, uint8_t b)
{
    if (inst < 0 || inst >= NINST) return;
    st.ink[inst][0] = r;
    st.ink[inst][1] = g;
    st.ink[inst][2] = b;
}

SMALL void h1_midi_out(void (*fn)(uint8_t status, uint8_t d1, uint8_t d2)) { eng_midi_fn = fn; }

/* ---- persistent user sound presets (16 slots: USER 1 U01..U08, USER 2 U09..U16) ------- */
UserPresetStore upresets;
static uint8_t upresets_dirty;

typedef char upreset_slot_aligned[(sizeof(UserPreset) & 3u) == 0u ? 1 : -1];
typedef char upreset_store_fits[sizeof(UserPresetStore) <= 1024u && (sizeof(UserPresetStore) & 3u) == 0u ? 1 : -1];

SMALL void h1_upreset_set_name(char dst[12], int inst, int algo)
{
    const char *src = h1_algo_name(inst, algo);
    int i = 0;
    if (!src || !src[0])
        src = (inst >= 0 && inst < NINST) ? insts[inst]->name : "PRESET";
    while (src[i] && i < 11) {
        char c = src[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        dst[i++] = c;
    }
    while (i > 0 && dst[i - 1] == ' ') i--;
    dst[i] = '\0';
    while (++i < 12) dst[i] = '\0';
}

SMALL void h1_upresets_init(void)
{
    uint8_t *p = (uint8_t *)&upresets;
    uint32_t i;
    for (i = 0; i < (uint32_t)sizeof upresets; i++) p[i] = 0u;
    upresets.magic = H1_UPRESET_MAGIC;
    upresets.version = H1_UPRESET_VER;
    upresets.reserved = 0u;
    upresets_dirty = 0u;
}

SMALL void h1_upresets_clear_all(void)
{
    h1_upresets_init();
    upresets_dirty = 1u;
}

SMALL void h1_upresets_touch(void)
{
    upresets_dirty = 1u;
}

SMALL const void *h1_upresets(uint32_t *size)
{
    if (size) *size = (uint32_t)sizeof upresets;
    return &upresets;
}

SMALL int h1_upresets_dirty(void) { return upresets_dirty != 0u; }
SMALL void h1_upresets_saved(void) { upresets_dirty = 0u; }

SMALL int h1_upresets_load(const void *blob, uint32_t size)
{
    const uint8_t *b = (const uint8_t *)blob;
    uint32_t magic = 0u, n;
    uint16_t ver = 0u;
    int i, j;
    if (!blob || size != (uint32_t)sizeof upresets)
        return -1;
    for (n = 0; n < 4u; n++) ((uint8_t *)&magic)[n] = b[n];
    for (n = 0; n < 2u; n++) ((uint8_t *)&ver)[n] = b[4u + n];
    if (magic != H1_UPRESET_MAGIC || ver != H1_UPRESET_VER)
        return -1;
    bytes(&upresets, b, (uint32_t)sizeof upresets);
    upresets.magic = H1_UPRESET_MAGIC;
    upresets.version = H1_UPRESET_VER;
    upresets.reserved = 0u;
    for (i = 0; i < (int)H1_UPRESET_N; i++) {
        UserPreset *up = &upresets.slot[i];
        if (up->valid != 1u || up->inst >= NINST) {
            uint8_t *zp = (uint8_t *)up;
            for (n = 0; n < (uint32_t)sizeof(*up); n++) zp[n] = 0u;
            continue;
        }
        if (up->algo >= NALGOS(up->inst)) up->algo = 0u;
        for (j = 0; j < 4; j++) {
            if (up->strip.src[j] > 100u) up->strip.src[j] = 100u;
            if (up->strip.amp[j] > 100u) up->strip.amp[j] = 100u;
        }
        if (up->strip.flt[0] > 100u) up->strip.flt[0] = 100u;
        if (up->strip.flt[1] > 100u) up->strip.flt[1] = 100u;
        if (up->strip.flt[2] > 100u) up->strip.flt[2] = 50u;
        if (up->strip.flt[3] >= FLT_NTYPES) up->strip.flt[3] = FLT_LP2;
        if (up->strip.lfo[0] > 5u) up->strip.lfo[0] = 0u;
        if (up->strip.lfo[1] > 100u) up->strip.lfo[1] = 100u;
        if (up->strip.lfo[2] > 100u) up->strip.lfo[2] = 50u;
        if (up->strip.lfo[3] >= LFOD_COUNT) up->strip.lfo[3] = 0u;
        if (up->strip.lfo_mode >= LFO_NMODES) up->strip.lfo_mode = LFO_FREE;
        if (up->rev_send > 100u) up->rev_send = 100u;
        if (up->del_send > 100u) up->del_send = 100u;
        if (up->level > 100u) up->level = 100u;
        up->pan = (int8_t)iclamp(up->pan, -50, 50);
        up->name[11] = '\0';
        if (up->name[0] == '\0')
            h1_upreset_set_name(up->name, up->inst, up->algo);
        up->pad[0] = up->pad[1] = up->pad[2] = 0u;
    }
    upresets_dirty = 0u;
    return 0;
}
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute pop
#endif
