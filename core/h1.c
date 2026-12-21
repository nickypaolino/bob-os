/* h1 - start-up and saved state (State v12 for BOB-OS V08).
 * Migrates legacy State v4, v5, v6, v8, v9, v10, and v11 cleanly into V08's 9-machine
 * universal architecture with zero unaligned word reads. */
#include "internal.h"
#include "seq.h"

/* Legacy 14-instrument (v10/v11, post-BARD removal) -> V08 9-machine mapping (Section 4.2):
 *  0 COZY   -> VA-POLY   | 1 ORBIT  -> VA-POLY   | 2 KOI    -> WAVE-SCW | 3 HAUNT -> DUB-CHORD
 *  4 TIDE   -> DUB-CHORD | 5 PIP    -> WAVE-SCW  | 6 BONK   -> BD-ANLG  | 7 URCHIN-> WAVE-SCW
 *  8 TWANG  -> WAVE-SCW  | 9 LAVA   -> BASS-303  | 10 KNOT  -> FM-4OP   | 11 INK  -> BASS-303
 * 12 TURBO  -> FM-4OP    | 13 TILT  -> HH-METAL */
static const uint8_t LEGACY_TO_V08[H1_OLD_NINST] = {
    MACH_VA_POLY,   /* 0: COZY */
    MACH_VA_POLY,   /* 1: ORBIT */
    MACH_WAVE_SCW,  /* 2: KOI */
    MACH_DUB_CHORD, /* 3: HAUNT */
    MACH_DUB_CHORD, /* 4: TIDE */
    MACH_WAVE_SCW,  /* 5: PIP */
    MACH_BD_ANALOG, /* 6: BONK */
    MACH_WAVE_SCW,  /* 7: URCHIN */
    MACH_WAVE_SCW,  /* 8: TWANG */
    MACH_BASS_303,  /* 9: LAVA */
    MACH_FM_4OP,    /* 10: KNOT */
    MACH_BASS_303,  /* 11: INK */
    MACH_FM_4OP,    /* 12: TURBO */
    MACH_HH_METAL   /* 13: TILT */
};

SMALL uint8_t v08_migrate_inst(uint8_t old_inst)
{
    return old_inst < H1_OLD_NINST ? LEGACY_TO_V08[old_inst] : MACH_DT_SMP;
}

SMALL void strip_default(TrackStrip *ts, int inst)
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
}

SMALL void knobs_default(int inst, int algo)
{
    int a, k;
    if (inst < 0 || inst >= NINST) return;
    for (a = 0; a < NALGO; a++)
        if (algo < 0 || a == algo)
            for (k = 0; k < 4; k++)
                KNOBS(inst, a)[k] = insts[inst]->def.knob0[k];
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
    st.active_trk = 0;
    st.chromatic = 0;
    for (i = 0; i < NINST; i++)
        inst_default(i);
    for (i = 0; i < NTRK; i++)
        strip_default(&st.trk[i], MACH_DT_SMP);
}

uint8_t opt[NOPT];
static const uint8_t OPT_MAX[NOPT] = {16, 2, 1, 1, 1, 1, 2, 6, 1, 10, 7, 24, 3, 1};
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
    opt[OPT_EGGS] = 0;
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
    st.rsv[1] = (uint8_t)(opt[OPT_BEND] | opt[OPT_ANIM] << 2 | opt[OPT_SCREEN] << 4
                          | opt[OPT_FX] << 6 | (((opt[OPT_LEDS] >> 1) & 1u) << 7));
    st.rsv[2] = (uint8_t)(opt[OPT_MAXVOL] | ((opt[OPT_KEYVEL] & 7u) << 4) | ((opt[OPT_RECSTART] & 1u) << 7));
    st.rsv[3] = (uint8_t)((opt[OPT_TRANS] + 4u) | ((opt[OPT_VOICE] & 3u) << 5) | (((opt[OPT_LEDS] >> 2) & 1u) << 7));
}

SMALL void h1_init(uint32_t sample_rate)
{
    int t;
    defaults();
    opt_unpack();
    eng_init(sample_rate);
    for (t = 0; t < NTRK; t++)
        st.trk[t] = seq_live_pat(0)->trk[t].strip;
    ui_init();
}

void h1_frame(uint32_t now_ms) { ui_frame(now_ms); }
void h1_render(int32_t *lr, uint32_t n) { eng_render(lr, n); }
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
typedef char the_slots_hold_the_instruments[NINST <= NSLOT && NSLOT * NALGO < 255 ? 1 : -1];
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
    uint32_t magic = 0, was = 0, n;
    int i, j, a;
    if (!blob)
        return -1;
    if (size == sizeof st || size == H1_VERSION_12_PREV_SIZE) {
        uint8_t bv = b[offsetof(H1State, version)];
        was = bv == H1_VERSION ? bv : 0u;
    } else if (size == H1_VERSION_11_SIZE) {
        uint8_t bv = b[offsetof(H1V11, version)];
        was = bv == 11u ? bv : 0u;
    } else if (size == H1_VERSION_10_SIZE) {
        uint8_t bv = b[offsetof(H1V10, version)];
        was = (bv == 10u || bv == 9u) ? bv : 0u;
    } else {
        was = size == H1_VERSION_8_SIZE ? 8u : size == H1_VERSION_6_SIZE ? 6u
            : size == H1_VERSION_5_SIZE ? 5u : size == H1_VERSION_4_SIZE ? 4u : 0u;
    }
    if (!was)
        return -1;
    for (n = 0; n < 4u; n++)
        ((uint8_t *)&magic)[n] = b[n];
    if (magic != H1_MAGIC || b[offsetof(H1State, version)] != was)
        return -1;

    if (was >= 12u) {
        uint32_t copy_n = size == H1_VERSION_12_PREV_SIZE
            ? (uint32_t)offsetof(H1State, trk_ov_mask)
            : (uint32_t)sizeof st;
        defaults();
        bytes(d, b, copy_n);
    } else {
        /* Migrate pre-V08 saved states (v4..v11) cleanly into State v12:
         * preserve global prefs (octave, keys, glo, seq click, rsv/options, master FX)
         * and map legacy selected instrument into its V08 MachineId. */
        uint8_t old_inst = b[offsetof(H1State, inst)];
        uint8_t old_rsv[4];
        uint8_t old_fx[4] = {0, 3, 0, 50};
        defaults();
        /* Copy head up to ip[]: magic, version, inst, octave, hud, keys[4], glo[4], seq[8] */
        bytes(d, b, (uint32_t)offsetof(H1State, ip));
        if (was >= 9u) {
            bytes(old_rsv, b + offsetof(H1V11, rsv), 4u);
        } else {
            bytes(old_rsv, b + offsetof(H1Old, rsv), 4u);
        }
        for (i = 0; i < 4; i++)
            st.rsv[i] = old_rsv[i];
        /* Adjust pre-v10 BARD shift (slot 12 was BARD, 13 TURBO, 14 TILT) */
        if (was < 10u) {
            if (old_inst == 12u) old_inst = 8u;
            else if (old_inst > 12u) old_inst--;
        }
        /* Preserve old selected instrument's FX settings */
        if (old_inst < H1_OLD_NINST) {
            InstParams oip;
            bytes(&oip, b + offsetof(H1State, ip) + (uint32_t)old_inst * (uint32_t)sizeof(InstParams),
                  (uint32_t)sizeof(InstParams));
            for (i = 0; i < 4; i++)
                old_fx[i] = oip.fx[i];
        }
        st.inst = v08_migrate_inst(old_inst);
        for (i = 0; i < NINST; i++)
            for (j = 0; j < 4; j++)
                st.ip[i].fx[j] = old_fx[j];
    }

    opt_unpack();
    if (opt[OPT_MAXVOL] >= 10u) {
        opt[OPT_MAXVOL] = 9u;                    /* V07 D9/P2-12: cold boot never silent at MAX VOL = OFF */
        opt_pack();
    }
    st.ninst = NINST;
    st.version = H1_VERSION;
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
    }
    eng_init(0);
    /* Sync loaded State v12 machine/algo/TrackStrips (and migrated pre-v12 instrument) into Pattern A */
    {
        SeqPat *ep = seq_edit_pat(0);
        int t;
        uint8_t at = st.active_trk & 7u;
        uint8_t mi = st.inst;
        uint8_t al = was >= 12u ? st.ip[mi].algo : 0u;
        seq_track_set_inst(ep, at, mi, al);
        if (was >= 12u) {
            for (t = 0; t < NTRK; t++) {
                if (st.trk_ov_mask >> t & 1u) {
                    seq_track_set_inst(ep, (uint8_t)t, st.trk_ov_inst[t], st.trk_ov_algo[t]);
                    ep->trk[t].level = st.trk_ov_lvl[t];
                }
                ep->trk[t].strip = st.trk[t];
            }
        } else {
            for (t = 0; t < NTRK; t++)
                st.trk[t] = ep->trk[t].strip;
        }
        seq_commit_pat(0);
    }
    ui_init();
    return 0;
}

SMALL void h1_state_apply_ov(void)
{
    if (!st.trk_ov_mask) return;
    {
        SeqPat *ep = seq_edit_pat(0);
        int t;
        for (t = 0; t < NTRK; t++) {
            if (!(st.trk_ov_mask >> t & 1u)) continue;
            seq_track_set_inst(ep, (uint8_t)t, st.trk_ov_inst[t], st.trk_ov_algo[t]);
            ep->trk[t].level = st.trk_ov_lvl[t];
            ep->trk[t].strip = st.trk[t];
        }
        seq_commit_pat(0);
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
SMALL const char *h1_algo_name(int inst, int a)
{
    if (inst < 0 || inst >= NINST || a < 0 || a >= NALGOS(inst))
        return "";
    if (inst == MACH_DT_SMP)
        return dtsmp_sample_name(a);
    return insts[inst]->algo[a];
}
SMALL uint32_t h1_voices_active(void) { return eng_voices(); }
SMALL int h1_silent(void) { return eng_silent(); }
SMALL void h1_load(int pct) { eng_load(pct); }
SMALL int h1_screen(void) { return opt[OPT_SCREEN]; }
SMALL int h1_midi_channel(void) { return opt[OPT_CHAN]; }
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
