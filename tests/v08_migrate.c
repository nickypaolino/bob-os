/* BOB-OS V08 Gate 2: State v12 / Song v12 Round-Trip, Odd-Address Safety & v4..v11 Migration. */
#include <stdio.h>
#include <string.h>
#include "../core/reverb.h"
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"

static int pass_n, fail_n;
#define CHECK(cond, msg) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } \
} while (0)

/* Simulated flash store for Song v12 tests */
static uint8_t flash_objs[SQ_STORE_OBJS][SQ_PART_MAX];
static int     flash_lens[SQ_STORE_OBJS];
static uint8_t io_buf[SQ_PART_MAX];

static int mem_rd(uint32_t obj, void *dst, uint32_t max)
{
    if (obj >= SQ_STORE_OBJS || flash_lens[obj] <= 0) return -1;
    if ((uint32_t)flash_lens[obj] > max) return -1;
    memcpy(dst, flash_objs[obj], (size_t)flash_lens[obj]);
    return flash_lens[obj];
}
static int mem_wr(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(flash_objs[obj], src, len);
    flash_lens[obj] = (int)len;
    return 0;
}

static uint32_t crc32_local(uint32_t c, const uint8_t *p, uint32_t n)
{
    while (n--) {
        int b;
        c ^= *p++;
        for (b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return c;
}
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void)
{
    h1_init(44100);

    /* 1. State v12 round-trip from an ODD byte address (AC7911B alignment safety!) */
    {
        static uint8_t raw[sizeof(H1State) + 4];
        uint32_t sz = 0;
        const void *blob;
        st.glo[0] = 134;
        st.active_trk = 3;
        st.chromatic = 1;
        st.trk[3].flt[0] = 42;
        st.trk[3].amp[3] = 77;
        blob = h1_state(&sz);
        CHECK(sz == sizeof(H1State) && sz <= 3840u, "State v12 size fits store object");
        memcpy(raw + 1, blob, sz); /* intentionally ODD address! */
        h1_init(44100);
        CHECK(h1_state_load(raw + 1, sz) == 0, "State v12 loads cleanly from odd address");
        CHECK(st.glo[0] == 134 && st.active_trk == 3 && st.chromatic == 1, "State v12 fields restored");
        CHECK(st.trk[3].flt[0] == 42 && st.trk[3].amp[3] == 77, "State v12 TrackStrip restored");
    }

    /* 2. Strict v13 gate: refuse pre-v13 states (v4, v8, v10, v11, v12) cleanly, and clamp MAX VOL OFF */
    {
        static H1V11 v11;
        static H1V10 v10;
        static H1Old v8;
        static H1State v12;
        static H1State v13_off;
        memset(&v11, 0, sizeof v11);
        v11.magic = H1_MAGIC; v11.version = 11u;
        CHECK(h1_state_load(&v11, sizeof v11) != 0, "State v11 rejected cleanly under v14");

        memset(&v10, 0, sizeof v10);
        v10.magic = H1_MAGIC; v10.version = 10u;
        CHECK(h1_state_load(&v10, sizeof v10) != 0, "State v10 rejected cleanly under v14");

        memset(&v8, 0, sizeof v8);
        v8.magic = H1_MAGIC; v8.version = 8u;
        CHECK(h1_state_load(&v8, sizeof v8) != 0, "State v8 rejected cleanly under v14");
        v8.version = 4u;
        CHECK(h1_state_load(&v8, H1_VERSION_4_SIZE) != 0, "State v4 rejected cleanly under v14");

        h1_init(44100);
        memcpy(&v12, h1_state(0), sizeof v12);
        v12.version = 12u;
        CHECK(h1_state_load(&v12, sizeof v12) != 0, "State v12 rejected cleanly under v14");
        CHECK(h1_state_load(&v12, H1_VERSION_12_PREV_SIZE) != 0, "Truncated State v12 rejected cleanly under v14");

        v12.version = 13u;
        CHECK(h1_state_load(&v12, sizeof v12) != 0, "State v13 (old SIDECHAIN and drums) rejected cleanly under v14");

        /* State v16 with MAX VOL = OFF (10) -> must clamp to 9 (10%) on cold boot */
        h1_init(44100);
        opt[OPT_MAXVOL] = 10u;
        opt_pack();
        st.glo[0] = 128;
        memcpy(&v13_off, h1_state(0), sizeof v13_off);
        h1_init(44100);
        CHECK(h1_state_load(&v13_off, sizeof v13_off) == 0, "State v16 loads cleanly");
        CHECK(st.version == H1_VERSION && opt[OPT_MAXVOL] == 9u && st.glo[0] == 128,
              "State v16 MAX VOL OFF clamped to 10% and BPM kept");
    }

    /* 3. Song v12 save/load round-trip with SeqLockEntry[128] sparse locks + TrackStrip */
    {
        SeqPat *ep;
        const SeqPat *lp;
        const SeqStep *stp;
        uint8_t lv = 0;
        memset(flash_lens, 0, sizeof flash_lens);
        h1_init(44100);
        h1_song_io(mem_rd, mem_wr, io_buf);

        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 0, MACH_DT_SMP, 14);
        ep->trk[0].level = 83;
        ep->trk[0].strip.flt[0] = 38;
        ep->trk[0].strip.flt[3] = FLT_LP4;
        ep->trk[0].strip.amp[3] = 64;
        ep->trk[0].strip.lfo_mode = LFO_TRIG;
        {
            SeqStep *s = seq_step_get_mut(ep, 0, 4);
            s->flags = SQF_NOTE | SQF_SLIDE;
            s->notes[0] = 61;
            s->vel = 111;
            s->len = 6;
            s->micro = -5;
            CHECK(seq_lock_set(ep, 0, 4, SQLP_SOUND, 42) == 0, "lock sound_slot");
            CHECK(seq_lock_set(ep, 0, 4, SQLP_SRC0, 62) == 0, "lock src0");
            CHECK(seq_lock_set(ep, 0, 4, SQLP_CUTOFF, 25) == 0, "lock cutoff");
            CHECK(seq_lock_set(ep, 0, 4, SQLP_DRIVE, 88) == 0, "lock drive");
            CHECK(seq_lock_set(ep, 0, 4, SQLP_SEND_EC, 70) == 0, "lock send_ec");
            CHECK(seq_lock_set(ep, 0, 4, SQLP_RETRIG, 0x1A) == 0, "lock retrig");
        }
        seq_commit_pat(0);
        rvb_type = RVB_ELEK; rvb_knob[RVB_ELEK][RVB_DECAY] = 77u; rvb_knob[RVB_SPRING][2] = 9u;
        {
            SeqChain *cw = seq_chain_work();
            cw->chorus_mode = 2u; cw->chorus_amt = 85u; cw->chorus_mask = 0x55u;
            seq_chain_commit();
        }
        CHECK(seq_song_save(0) == 0, "Song v26 saves cleanly into 4x SQ_PART_MAX flash parts");
        rvb_type = RVB_HALL; rvb_knob[RVB_ELEK][RVB_DECAY] = 1u; rvb_knob[RVB_SPRING][2] = 1u;

        /* Wipe RAM & reload from flash */
        seq_init();
        CHECK(seq_song_load(0) == 0, "Song v26 loads cleanly from flash");
        CHECK(rvb_type == RVB_ELEK && rvb_knob[RVB_ELEK][RVB_DECAY] == 77 && rvb_knob[RVB_SPRING][2] == 9, "the song brings its VERB");
        CHECK(seq_chain_live()->chorus_mode == 2u && seq_chain_live()->chorus_amt == 85u && seq_chain_live()->chorus_mask == 0x55u,
              "Song v26 restores Global Chorus mode/amt/mask");
        lp = seq_live_pat(0);
        CHECK(lp->trk[0].algo == 14 && lp->trk[0].level == 83, "Song v26 track algo/level restored");
        CHECK(lp->trk[0].strip.flt[0] == 38 && lp->trk[0].strip.flt[3] == FLT_LP4 &&
              lp->trk[0].strip.amp[3] == 64 && lp->trk[0].strip.lfo_mode == LFO_TRIG,
              "Song v26 TrackStrip restored");
        stp = seq_step_get(lp, 0, 4);
        CHECK(stp && stp->notes[0] == 61 && stp->vel == 111 && stp->micro == -5, "Song v26 step restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_SOUND, &lv) && lv == 42, "Song v26 sound_slot lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_CUTOFF, &lv) && lv == 25, "Song v26 cutoff lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_DRIVE, &lv) && lv == 88, "Song v26 drive lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_SEND_EC, &lv) && lv == 70, "Song v26 send_ec lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_RETRIG, &lv) && lv == 0x1A, "Song v26 retrig lock restored");

        /* Synthesize authentic legacy Song v25 binary blob (fixed SONG_STEP_V12 + 16-bit lock mask)
         * and verify backward-compat decode across v25, v24 (no 8 B FX trailer), and v23 (no VERB/MIDI). */
        {
            uint8_t pb[SQ_PART_MAX];
            int part, t, k;
            memset(flash_lens, 0, sizeof flash_lens);
            for (part = 0; part < (int)SQ_PARTS; part++) {
                uint8_t *d = pb + 16;
                uint32_t nb;
                if (part == 0) {
                    memset(d, 0, 28 + 34);
                    d[0] = 128; /* BPM */
                    d += 28 + 34;
                }
                *d++ = 16; *d++ = 50; *d++ = 0; /* mlen, swing, choke */
                for (t = 0; t < 8; t++) {
                    const SeqTrack *tr = &lp->trk[t];
                    *d++ = tr->inst; *d++ = tr->algo; *d++ = tr->drum_bus; *d++ = tr->len;
                    *d++ = tr->speed; *d++ = tr->level; *d++ = (uint8_t)tr->pan;
                    *d++ = tr->mute; *d++ = tr->solo; *d++ = tr->rev_send; *d++ = tr->del_send;
                    *d++ = tr->vmode;
                    for (k = 0; k < 4; k++) *d++ = tr->strip.src[k];
                    for (k = 0; k < 4; k++) *d++ = tr->strip.flt[k];
                    for (k = 0; k < 4; k++) *d++ = tr->strip.amp[k];
                    for (k = 0; k < 4; k++) *d++ = tr->strip.lfo[k];
                    *d++ = tr->strip.lfo_mode;
                }
                *d++ = 0; /* 0 tb3po configs */
                for (t = 0; t < 8; t++) {
                    if (part == 0 && t == 0) {
                        uint16_t lm = (1u << SQLP_SOUND) | (1u << SQLP_SRC0) | (1u << SQLP_CUTOFF) |
                                      (1u << SQLP_DRIVE) | (1u << SQLP_SEND_EC) | (1u << SQLP_RETRIG);
                        *d++ = 1; /* 1 step */
                        *d++ = 4; /* step 4 */
                        *d++ = (uint8_t)(SQF_NOTE | SQF_SLIDE | 0x80u);
                        *d++ = 61; *d++ = 0; *d++ = 0; *d++ = 0;
                        *d++ = 111; *d++ = 6; *d++ = (uint8_t)(int8_t)-5; *d++ = 0;
                        *d++ = (uint8_t)(lm & 0xFFu); *d++ = (uint8_t)(lm >> 8);
                        *d++ = 62; *d++ = 25; *d++ = 88; *d++ = 70; *d++ = 42; *d++ = 0x1A;
                    } else {
                        *d++ = 0;
                    }
                }
                if (part == 0) {
                    *d++ = 0; *d++ = 0; *d++ = 2; *d++ = 45; /* glue/rumble */
                    rvb_type = RVB_ELEK; rvb_knob[RVB_ELEK][RVB_DECAY] = 77u; rvb_knob[RVB_SPRING][2] = 9u;
                    rvb_put(d); d += RVB_SAVE_N;
                    for (t = 0; t < 8; t++) *d++ = MIDI_CFG_DEFAULT(t);
                    *d++ = 0; *d++ = MIDI_PORT_USB | MIDI_PORT_BLE;
                    *d++ = 58; *d++ = 68; *d++ = 66; *d++ = 34; /* echo */
                    *d++ = 2; *d++ = 85; *d++ = 0x55; *d++ = ECHO_RE_MULTI; /* chorus v25 */
                }
                nb = (uint32_t)(d - (pb + 16));
                put32(pb, SQ_SONG_MAGIC);
                pb[4] = SQ_SONG_VER_V25; pb[5] = (uint8_t)part;
                pb[6] = (uint8_t)nb; pb[7] = (uint8_t)(nb >> 8);
                put32(pb + 8, 7u);
                put32(pb + 12, ~crc32_local(crc32_local(~0u, pb, 12), pb + 16, nb));
                mem_wr((uint32_t)part, pb, 16 + nb);
            }
            seq_init();
            CHECK(seq_song_load(0) == 0 &&
                  rvb_type == RVB_ELEK && rvb_knob[RVB_ELEK][RVB_DECAY] == 77 &&
                  seq_chain_live()->chorus_mode == 2u && seq_chain_live()->chorus_amt == 85u,
                  "Legacy Song v25 loads backward-compatibly with VERB, Chorus & locks");
            {                                    /* strip 8 B FX v25 trailer -> v24 */
                uint8_t *p0 = flash_objs[0]; uint32_t nb;
                int part_i;
                nb = ((uint32_t)p0[6] | (uint32_t)p0[7] << 8) - 8u;
                p0[6] = (uint8_t)nb; p0[7] = (uint8_t)(nb >> 8); flash_lens[0] -= 8;
                for (part_i = 0; part_i < (int)SQ_PARTS; part_i++) {
                    uint8_t *pi = flash_objs[part_i];
                    uint32_t nbi = (uint32_t)pi[6] | (uint32_t)pi[7] << 8;
                    pi[4] = SQ_SONG_VER_V24;
                    put32(pi + 12, ~crc32_local(crc32_local(~0u, pi, 12), pi + 16, nbi));
                }
                CHECK(seq_song_load(0) == 0 && seq_chain_live()->chorus_mode == 0u && seq_chain_live()->chorus_amt == 70u,
                      "Legacy Song v24 loads backward-compatibly with default Chorus");
            }
            {                                    /* strip VERB + MIDI v24 -> v23 */
                uint8_t *p0 = flash_objs[0]; uint32_t nb;
                nb = ((uint32_t)p0[6] | (uint32_t)p0[7] << 8) - (RVB_SAVE_N + 10u);
                p0[6] = (uint8_t)nb; p0[7] = (uint8_t)(nb >> 8); flash_lens[0] -= (int)(RVB_SAVE_N + 10u);
                put32(p0 + 12, ~crc32_local(crc32_local(~0u, p0, 12), p0 + 16, nb));
                CHECK(seq_song_load(0) == 0 && rvb_type == RVB_OFF && rvb_knob[RVB_ELEK][RVB_DECAY] == 48,
                      "Legacy Song v23 loads, with VERB as at switch-on");
            }
        }
        lp = seq_live_pat(0);
        CHECK(lp->trk[0].algo == 14 && lp->trk[0].level == 83, "Legacy Song track algo/level restored");
        CHECK(lp->trk[0].strip.flt[0] == 38 && lp->trk[0].strip.flt[3] == FLT_LP4 &&
              lp->trk[0].strip.amp[3] == 64 && lp->trk[0].strip.lfo_mode == LFO_TRIG,
              "Legacy Song TrackStrip restored");
        stp = seq_step_get(lp, 0, 4);
        CHECK(stp && stp->notes[0] == 61 && stp->vel == 111 && stp->micro == -5, "Legacy Song step restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_SOUND, &lv) && lv == 42, "Legacy Song sound_slot lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_CUTOFF, &lv) && lv == 25, "Legacy Song cutoff lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_DRIVE, &lv) && lv == 88, "Legacy Song drive lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_SEND_EC, &lv) && lv == 70, "Legacy Song send_ec lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_RETRIG, &lv) && lv == 0x1A, "Legacy Song retrig lock restored");
    }

    /* 4. Strict Song v13 gate: refuse pre-v13 songs (v11 & v12) cleanly! */
    {
        uint8_t part_buf[SQ_PART_MAX];
        int part;
        memset(flash_lens, 0, sizeof flash_lens);
        for (part = 0; part < 2; part++) {
            uint8_t *d = part_buf + 16;
            int p, t;
            uint32_t n;
            if (part == 0) {
                memset(d, 0, 28 + 34);
                d[0] = 132;
                d[24] = 16; d[25] = 6; d[26] = 11;
                d += 28 + 34;
            }
            for (p = 0; p < 2; p++) {
                *d++ = 16; *d++ = 50;
                for (t = 0; t < 8; t++) {
                    *d++ = 0; *d++ = 0; *d++ = 1; *d++ = 16;
                    *d++ = 4; *d++ = 95; *d++ = 0; *d++ = 0; *d++ = 0; *d++ = 0; *d++ = 0;
                    *d++ = 0; *d++ = 0;
                    memset(d, 0xFF, 6); d += 6;
                }
                *d++ = 0; *d++ = 0; *d++ = 0;
            }
            n = (uint32_t)(d - (part_buf + 16));
            put32(part_buf, SQ_SONG_MAGIC);
            part_buf[4] = 11; part_buf[5] = (uint8_t)part;
            part_buf[6] = (uint8_t)n; part_buf[7] = (uint8_t)(n >> 8);
            put32(part_buf + 8, 99u);
            put32(part_buf + 12, ~crc32_local(crc32_local(~0u, part_buf, 12), part_buf + 16, n));
            mem_wr((uint32_t)(4 + part), part_buf, 16 + n);
        }
        seq_init();
        CHECK(seq_song_load(1) != 0, "P1-3: Legacy Song v11 refused cleanly under Song v13");

        /* Save a real v13 song, downgrade version header byte to 12 + re-CRC -> MUST be refused! */
        h1_init(44100);
        h1_song_io(mem_rd, mem_wr, io_buf);
        CHECK(seq_song_save(0) == 0, "Song v13 saves cleanly");
        {
            int b;
            for (b = 0; b < 4; b++) {
                if (flash_lens[b] >= 16) {
                    uint8_t *pb = flash_objs[b];
                    uint32_t nb = (uint32_t)pb[6] | ((uint32_t)pb[7] << 8);
                    pb[4] = 12u;
                    put32(pb + 12, ~crc32_local(crc32_local(~0u, pb, 12), pb + 16, nb));
                }
            }
            seq_init();
            CHECK(seq_song_load(0) != 0, "P1-3: Pre-Wave-2 Song v12 refused cleanly under Song v13");
        }

        /* 5. HOME State v13 track edits survive h1_song_boot() over a saved Song v13 + P3-2 start_pat sync! */
        {
            uint8_t saved_st[sizeof(H1State)];
            const void *blob;
            uint32_t sz = 0;
            SeqPat *ep;
            SeqChain *ch;
            memset(flash_lens, 0, sizeof flash_lens);
            h1_init(44100);
            h1_song_io(mem_rd, mem_wr, io_buf);
            ep = seq_edit_pat(0);
            {
                SeqStep *s = seq_step_get_mut(ep, 0, 0);
                s->flags = SQF_NOTE; s->notes[0] = 61; s->vel = 127; s->len = 4;
            }
            seq_commit_pat(0);
            ch = seq_chain_work();
            ch->start_pat = 2u;                  /* Saved on Pattern C (P3-2!) */
            seq_chain_commit();
            CHECK(seq_song_save(0) == 0, "Song v13 saved on Pattern C");

            /* Verify P3-2: loading Song v13 saved on Pattern C immediately switches UI/cur_pat to Pattern C! */
            h1_init(44100);
            h1_song_io(mem_rd, mem_wr, io_buf);
            CHECK(seq_song_load(0) == 0 && ui_seq_pat() == 2u && seq_cur_pat() == 2u,
                  "P3-2: Song saved on Pattern C shows Pattern C immediately on load before PLAY");

            /* User switches T5 to SAMPLER SCW 303SW + TUNE +12 (75) on Pattern A via Hold EDIT + M3 */
            ui_seq_sync_pat_from_song(0u);
            ui_seq_set_trk(4);
            h1_button(H1_BTN_EDIT, 1);
            h1_control_set(H1_ENC_PRESET, MACH_DT_SMP);
            h1_button(H1_BTN_EDIT, 0);
            h1_control_set(H1_ENC_ALGO, 6);      /* SCW 303SW */
            h1_control_set(H1_ENC_K1, 75);
            blob = h1_state(&sz);
            memcpy(saved_st, blob, sz);
            /* Simulated cold reboot: h1_init -> h1_state_load -> h1_song_boot */
            h1_init(44100);
            h1_song_io(mem_rd, mem_wr, io_buf);
            CHECK(h1_state_load(saved_st, sz) == 0, "State v13 with HOME track overlay loads");
            h1_song_boot();
            CHECK(seq_live_pat(0)->trk[4].inst == MACH_DT_SMP && seq_live_pat(0)->trk[4].algo == 6 &&
                  seq_live_pat(0)->trk[4].strip.src[0] == 75,
                  "HOME T5 edit survives h1_song_boot() without being overwritten by saved Song v13");
            CHECK(seq_step_get(seq_live_pat(0), 0, 0) != 0,
                  "Saved Song steps remain intact alongside HOME track overlay");
            /* Simulated ALL RESET skips old songs on boot */
            st.trk_ov_flags = 1u;
            st.trk_ov_mask = 0u;
            blob = h1_state(&sz);
            memcpy(saved_st, blob, sz);
            h1_init(44100);
            h1_song_io(mem_rd, mem_wr, io_buf);
            CHECK(h1_state_load(saved_st, sz) == 0, "State v13 after ALL RESET loads");
            h1_song_boot();
            CHECK(seq_live_pat(0)->trk[4].inst == MACH_DT_SMP && seq_step_get(seq_live_pat(0), 0, 0) == 0,
                  "ALL RESET boots straight into clean V08 kit (skips saved songs)");

            /* 6. Per-build firmware stamp check (fresh flash vs same-build reboot) from odd address */
            {
                static uint8_t odd_st[sizeof(H1State) + 4];
                h1_init(44100);
                h1_set_fw_stamp(0x11223344u);
                blob = h1_state(&sz);
                memcpy(odd_st + 1, blob, sz);
                CHECK(h1_state_matches_stamp(odd_st + 1, sz, 0x11223344u) == 1,
                      "Same-build fw_stamp matches from odd byte address");
                CHECK(h1_state_matches_stamp(odd_st + 1, sz, 0x55667788u) == 0,
                      "New-commit fw_stamp mismatch triggers clean first-open factory reset");
                CHECK(h1_state_matches_stamp(odd_st + 1, H1_VERSION_12_PREV_SIZE, 0x11223344u) == 0,
                      "Older State v12 blob size triggers clean first-open factory reset");
                h1_set_fw_stamp(0u);
            }
            /* 7. Carbon Audit P0-2: SEQ M4 (ALGO) & M2 (SELECT) edits after Hold EDIT+M3 persist across reboot! */
            {
                h1_init(44100);
                h1_song_io(mem_rd, mem_wr, io_buf);
                st.trk_ov_flags = 1u;
                ui_seq_enter_grid();
                { SeqPat *ep = seq_edit_pat(0); seq_track_set_inst(ep, 3, MACH_DT_SMP, 0); seq_commit_pat(0); }
                ui_seq_set_trk(3);               /* T4: the sampler */
                h1_button(H1_BTN_EDIT, 1);
                h1_encoder(H1_ENC_PRESET, 1);    /* swap T4 -> BD-ANLG */
                h1_encoder(H1_ENC_PRESET, -1);   /* swap T4 back -> DT-SMP (algo=0) */
                h1_button(H1_BTN_EDIT, 0);
                {
                    uint8_t lvl0 = seq_live_pat(0)->trk[3].level;
                    h1_encoder(H1_ENC_ALGO, 2);      /* set T4 -> SCW SAW while still in SEQ! */
                    h1_encoder(H1_ENC_SELECT, -12);  /* drop T4 vol by 12 while still in SEQ! */
                    blob = h1_state(&sz);
                    memcpy(saved_st, blob, sz);
                    h1_init(44100);
                    h1_song_io(mem_rd, mem_wr, io_buf);
                    CHECK(h1_state_load(saved_st, sz) == 0, "P0-2: SEQ-edited State v12 loads");
                    h1_song_boot();
                    CHECK(seq_live_pat(0)->trk[3].inst == MACH_DT_SMP &&
                          seq_live_pat(0)->trk[3].algo == 2 &&
                          seq_live_pat(0)->trk[3].level == lvl0 - 12u,
                          "P0-2: SEQ M4/M2 edits after Hold EDIT+M3 survive reboot without reverting to algo 0");
                }
            }
            /* 8. Song v14: PUMP and the master bus come back exactly; a v13 song is refused */
            {
                SeqChain *ch;
                int b;
                h1_init(44100);
                h1_song_io(mem_rd, mem_wr, io_buf);
                CHECK(seq_chain_live()->sc[0] == 0u && seq_chain_live()->sc[1] == PUMP_KICK &&
                      seq_chain_live()->sc[2] == 60u && seq_chain_live()->sc[3] == 1u,
                      "PUMP defaults: 0%, KICK, LENGTH 60, PUNCH");
                ch = seq_chain_work();
                ch->master_glue = 42u; ch->rumble = 73u; ch->glue_hpf = 4u; ch->rumble_tail = 68u;
                ch->sc[0] = 77u; ch->sc[1] = PUMP_HALF; ch->sc[2] = 35u; ch->sc[3] = 3u;
                seq_chain_commit();
                CHECK(seq_song_save(0) == 0, "Song v14 saves");
                seq_init();
                CHECK(seq_song_load(0) == 0 &&
                      seq_chain_live()->master_glue == 42u && seq_chain_live()->rumble == 73u &&
                      seq_chain_live()->glue_hpf == 4u && seq_chain_live()->rumble_tail == 68u &&
                      seq_chain_live()->sc[0] == 77u && seq_chain_live()->sc[1] == PUMP_HALF &&
                      seq_chain_live()->sc[2] == 35u && seq_chain_live()->sc[3] == 3u,
                      "Song v14 round-trips PUMP and the master bus");
                for (b = 0; b < (int)SQ_STORE_OBJS; b++)
                    if (flash_lens[b] >= 16) {
                        uint8_t *p0 = flash_objs[b];
                        uint32_t n0 = (uint32_t)p0[6] | ((uint32_t)p0[7] << 8);
                        p0[4] = 13u;
                        put32(p0 + 12, ~crc32_local(crc32_local(~0u, p0, 12), p0 + 16, n0));
                    }
                seq_init();
                CHECK(seq_song_load(0) != 0, "A v13 song (old SIDECHAIN bytes) is refused");
            }
        }
    }

    printf("v08_migrate: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
