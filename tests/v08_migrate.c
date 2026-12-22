/* BOB-OS V08 Gate 2: State v12 / Song v12 Round-Trip, Odd-Address Safety & v4..v11 Migration. */
#include <stdio.h>
#include <string.h>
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

    /* 2. Legacy State v4, v8, v10, v11 -> v12 migration + MAX VOL = OFF -> 10% guard */
    {
        static H1V11 v11;
        static H1V10 v10;
        static H1Old v8;
        memset(&v11, 0, sizeof v11);
        v11.magic = H1_MAGIC; v11.version = 11u; v11.inst = 9u; /* LAVA -> MACH_BASS_303 (4) */
        v11.glo[0] = 128; v11.glo[3] = 90;
        v11.rsv[2] = 10u; /* MAX VOL = OFF (10) -> must clamp to 9 (10%) on cold boot! */
        CHECK(h1_state_load(&v11, sizeof v11) == 0, "State v11 migrates cleanly to v12");
        CHECK(st.version == 12u && st.inst == MACH_BASS_303, "State v11 LAVA -> MACH_BASS_303");
        CHECK(opt[OPT_MAXVOL] == 9u && st.glo[0] == 128, "State v11 MAX VOL OFF clamped to 10% and BPM kept");

        memset(&v10, 0, sizeof v10);
        v10.magic = H1_MAGIC; v10.version = 10u; v10.inst = 6u; /* BONK -> MACH_BD_ANALOG (1) */
        v10.glo[0] = 118;
        CHECK(h1_state_load(&v10, sizeof v10) == 0, "State v10 migrates cleanly to v12");
        CHECK(st.inst == MACH_BD_ANALOG && st.glo[0] == 118, "State v10 BONK -> MACH_BD_ANALOG");

        memset(&v8, 0, sizeof v8);
        v8.magic = H1_MAGIC; v8.version = 8u; v8.inst = 12u; /* pre-v10 BARD(12) -> TWANG(8) -> WAVE-SCW(8) */
        v8.glo[0] = 105;
        CHECK(h1_state_load(&v8, sizeof v8) == 0, "State v8 migrates cleanly to v12");
        CHECK(st.inst == MACH_WAVE_SCW && st.glo[0] == 105, "State v8 BARD -> WAVE-SCW");

        /* State v4 (664 bytes) */
        v8.version = 4u; v8.inst = 0u; /* COZY -> VA-POLY (6) */
        CHECK(h1_state_load(&v8, H1_VERSION_4_SIZE) == 0, "State v4 (664 B) migrates cleanly to v12");
        CHECK(st.inst == MACH_VA_POLY, "State v4 COZY -> MACH_VA_POLY");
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
        CHECK(seq_song_save(0) == 0, "Song v12 saves cleanly into 2x SQ_PART_MAX flash parts");

        /* Wipe RAM & reload from flash */
        seq_init();
        CHECK(seq_song_load(0) == 0, "Song v12 loads cleanly from flash");
        lp = seq_live_pat(0);
        CHECK(lp->trk[0].algo == 14 && lp->trk[0].level == 83, "Song v12 track algo/level restored");
        CHECK(lp->trk[0].strip.flt[0] == 38 && lp->trk[0].strip.flt[3] == FLT_LP4 &&
              lp->trk[0].strip.amp[3] == 64 && lp->trk[0].strip.lfo_mode == LFO_TRIG,
              "Song v12 TrackStrip restored");
        stp = seq_step_get(lp, 0, 4);
        CHECK(stp && stp->notes[0] == 61 && stp->vel == 111 && stp->micro == -5, "Song v12 step restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_SOUND, &lv) && lv == 42, "Song v12 sound_slot lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_CUTOFF, &lv) && lv == 25, "Song v12 cutoff lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_DRIVE, &lv) && lv == 88, "Song v12 drive lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_SEND_EC, &lv) && lv == 70, "Song v12 send_ec lock restored");
        CHECK(seq_lock_get(lp, 0, 4, SQLP_RETRIG, &lv) && lv == 0x1A, "Song v12 retrig lock restored");
    }

    /* 4. Legacy Song v11 -> v12 migration (verifies old drum lane_mask & 14-inst migration) */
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
                d[0] = 132; /* BPM */
                d[24] = 16; d[25] = 6; d[26] = 11; /* sc */
                d += 28 + 34;
            }
            for (p = 0; p < 2; p++) {
                *d++ = 16; *d++ = 50; /* mlen, swing */
                for (t = 0; t < 8; t++) {
                    /* T0 = BONK(6, drum=1), T1 = LAVA(9, drum=0), rest COZY(0) */
                    uint8_t inst = (t == 0) ? 6 : (t == 1) ? 9 : 0;
                    *d++ = inst; *d++ = 0; *d++ = (t == 0 ? 1 : 0); *d++ = 16;
                    *d++ = 4; *d++ = 95; *d++ = 0; *d++ = 0; *d++ = 0; *d++ = 0; *d++ = 0;
                    *d++ = 0; *d++ = 0;
                    memset(d, 0xFF, 6); d += 6; /* lvol[6] */
                }
                *d++ = 0; /* 0 SeqSounds */
                *d++ = 0; /* 0 Euclid */
                if (part == 0 && p == 0) {
                    *d++ = 1; /* 1 drum step on T0 step 0 with lane 0 (BD) */
                    *d++ = 0; *d++ = 0; *d++ = SQF_NOTE;
                    *d++ = 0x01; *d++ = 0x00; *d++ = 0; *d++ = 0; /* lane_mask = 1 */
                    *d++ = 127; *d++ = 4; *d++ = 0; *d++ = 0; *d++ = 1; *d++ = 0; *d++ = 0;
                } else {
                    *d++ = 0;
                }
            }
            n = (uint32_t)(d - (part_buf + 16));
            put32(part_buf, SQ_SONG_MAGIC);
            part_buf[4] = 11; part_buf[5] = (uint8_t)part;
            part_buf[6] = (uint8_t)n; part_buf[7] = (uint8_t)(n >> 8);
            put32(part_buf + 8, 99u);
            put32(part_buf + 12, ~crc32_local(crc32_local(~0u, part_buf, 12), part_buf + 16, n));
            mem_wr((uint32_t)(4 + part), part_buf, 16 + n); /* slot 1, bank 0 */
        }
        seq_init();
        CHECK(seq_song_load(1) == 0, "Legacy Song v11 migrates cleanly into Song v12");
        {
            const SeqPat *lp = seq_live_pat(0);
            const SeqStep *stp = seq_step_get(lp, 0, 0);
            CHECK(st.glo[0] == 132, "Legacy Song v11 tempo preserved");
            CHECK(lp->trk[0].inst == MACH_BD_ANALOG && lp->trk[1].inst == MACH_BASS_303,
                  "Legacy Song v11 BONK->BD-ANLG & LAVA->BASS-303 migrated");
            CHECK(stp && (stp->flags & SQF_NOTE) && stp->notes[0] == 61,
                  "Legacy Song v11 drum lane_mask bit 0 converted to note 60 (+1=61)");
        }

        /* 5. HOME State v12 track edits survive h1_song_boot() over an older saved Song v11! */
        {
            uint8_t saved_st[sizeof(H1State)];
            const void *blob;
            uint32_t sz = 0;
            h1_song_boot();                      /* loads legacy Song v11: T5 (idx 4) is VA-POLY */
            CHECK(seq_live_pat(0)->trk[4].inst == MACH_VA_POLY, "Legacy Song v11 places VA-POLY on T5");
            /* User switches T5 to DT-SMP + TUNE +12 (75) via Hold EDIT + M3 (PRESETS) */
            ui_seq_set_trk(4);
            h1_button(H1_BTN_EDIT, 1);
            h1_control_set(H1_ENC_PRESET, MACH_DT_SMP);
            h1_button(H1_BTN_EDIT, 0);
            h1_control_set(H1_ENC_ALGO, 91);     /* SCW 303SW */
            h1_control_set(H1_ENC_K1, 75);
            blob = h1_state(&sz);
            memcpy(saved_st, blob, sz);
            /* Simulated cold reboot: h1_init -> h1_state_load -> h1_song_boot */
            h1_init(44100);
            h1_song_io(mem_rd, mem_wr, io_buf);
            CHECK(h1_state_load(saved_st, sz) == 0, "State v12 with HOME track overlay loads");
            h1_song_boot();
            CHECK(seq_live_pat(0)->trk[4].inst == MACH_DT_SMP && seq_live_pat(0)->trk[4].algo == 91 &&
                  seq_live_pat(0)->trk[4].strip.src[0] == 75,
                  "HOME T5 edit survives h1_song_boot() without being overwritten by older Song v11");
            CHECK(seq_step_get(seq_live_pat(0), 0, 0) != 0,
                  "Saved Song steps remain intact alongside HOME track overlay");
            /* Pass 1 State v12 (1116 B, pre-trk_ov_mask) loads cleanly with zeroed overlay fields */
            saved_st[offsetof(H1State, trk_ov_mask)] = 0xFFu;
            saved_st[offsetof(H1State, trk_ov_flags)] = 0xFFu;
            CHECK(h1_state_load(saved_st, H1_VERSION_12_PREV_SIZE) == 0 &&
                  st.trk_ov_mask == 0u && st.trk_ov_flags == 0u,
                  "Pass 1 State v12 (1116 B) migrates cleanly with zeroed overlay fields");
            /* Simulated ALL RESET skips old V07 songs on boot */
            st.trk_ov_flags = 1u;
            st.trk_ov_mask = 0u;
            blob = h1_state(&sz);
            memcpy(saved_st, blob, sz);
            h1_init(44100);
            h1_song_io(mem_rd, mem_wr, io_buf);
            CHECK(h1_state_load(saved_st, sz) == 0, "State v12 after ALL RESET loads");
            h1_song_boot();
            CHECK(seq_live_pat(0)->trk[4].inst == MACH_DT_SMP && seq_step_get(seq_live_pat(0), 0, 0) == 0,
                  "ALL RESET boots straight into clean V08 Digitakt kit (skips stale V07 songs)");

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
                ui_seq_set_trk(3);               /* T4: DT-SMP */
                h1_button(H1_BTN_EDIT, 1);
                h1_encoder(H1_ENC_PRESET, 1);    /* swap T4 -> BD-ANLG */
                h1_encoder(H1_ENC_PRESET, -1);   /* swap T4 back -> DT-SMP (algo=0) */
                h1_button(H1_BTN_EDIT, 0);
                {
                    uint8_t lvl0 = seq_live_pat(0)->trk[3].level;
                    h1_encoder(H1_ENC_ALGO, 87);     /* set T4 -> 088 SCW SAW while still in SEQ! */
                    h1_encoder(H1_ENC_SELECT, -12);  /* drop T4 vol by 12 while still in SEQ! */
                    blob = h1_state(&sz);
                    memcpy(saved_st, blob, sz);
                    h1_init(44100);
                    h1_song_io(mem_rd, mem_wr, io_buf);
                    CHECK(h1_state_load(saved_st, sz) == 0, "P0-2: SEQ-edited State v12 loads");
                    h1_song_boot();
                    CHECK(seq_live_pat(0)->trk[3].inst == MACH_DT_SMP &&
                          seq_live_pat(0)->trk[3].algo == 87 &&
                          seq_live_pat(0)->trk[3].level == lvl0 - 12u,
                          "P0-2: SEQ M4/M2 edits after Hold EDIT+M3 survive reboot without reverting to algo 0");
                }
            }
            /* 8. Wave 1.2 Song v12 7-byte trailer (glue, src, mode, rumble, sc_curve, glue_hpf, rumble_tail) + legacy 4-byte & 2-byte v12 load */
            {
                SeqChain *ch;
                h1_init(44100);
                h1_song_io(mem_rd, mem_wr, io_buf);
                ch = seq_chain_work();
                ch->master_glue = 42u;
                ch->sc_src = 2u;
                ch->sc_mode = 1u;
                ch->rumble = 73u;
                ch->sc_curve = 81u;
                ch->glue_hpf = 4u;
                ch->rumble_tail = 68u;
                seq_chain_commit();
                CHECK(seq_song_save(0) == 0, "Wave 1.2: Song v12 saves 7-byte sidechain/master trailer");
                /* Reset and load back */
                seq_init();
                CHECK(seq_song_load(0) == 0 &&
                      seq_chain_live()->master_glue == 42u &&
                      seq_chain_live()->sc_src == 2u &&
                      seq_chain_live()->sc_mode == 1u &&
                      seq_chain_live()->rumble == 73u &&
                      seq_chain_live()->sc_curve == 81u &&
                      seq_chain_live()->glue_hpf == 4u &&
                      seq_chain_live()->rumble_tail == 68u,
                      "Wave 1.2: Song v12 round-trips all 7 sidechain/master fields cleanly");
                /* Truncate part 0 trailer from 7 bytes -> 4 bytes (Wave 1.1) and re-CRC -> defaults for curve/hpf/tail */
                {
                    int b;
                    for (b = 0; b < 2; b++) {
                        uint32_t obj = (uint32_t)(b * 2);
                        if (flash_lens[obj] >= 23) {
                            uint8_t *p0 = flash_objs[obj];
                            uint32_t n0 = (uint32_t)p0[6] | ((uint32_t)p0[7] << 8);
                            if (n0 >= 7u) {
                                n0 -= 3u;
                                p0[6] = (uint8_t)n0;
                                p0[7] = (uint8_t)(n0 >> 8);
                                put32(p0 + 12, ~crc32_local(crc32_local(~0u, p0, 12), p0 + 16, n0));
                                flash_lens[obj] = (int)(16u + n0);
                            }
                        }
                    }
                    seq_init();
                    CHECK(seq_song_load(0) == 0 &&
                          seq_chain_live()->master_glue == 42u &&
                          seq_chain_live()->sc_src == 2u &&
                          seq_chain_live()->sc_mode == 1u &&
                          seq_chain_live()->rumble == 73u &&
                          seq_chain_live()->sc_curve == 50u &&
                          seq_chain_live()->glue_hpf == 2u &&
                          seq_chain_live()->rumble_tail == 45u,
                          "Wave 1.2: Legacy 4-byte Song v12 trailer loads cleanly with curve=50/hpf=2/tail=45");
                }
                /* Truncate part 0 trailer from 4 bytes -> 2 bytes (M4.1) and re-CRC -> defaults for mode/rumble/curve/hpf/tail */
                {
                    int b;
                    for (b = 0; b < 2; b++) {
                        uint32_t obj = (uint32_t)(b * 2);
                        if (flash_lens[obj] >= 18) {
                            uint8_t *p0 = flash_objs[obj];
                            uint32_t n0 = (uint32_t)p0[6] | ((uint32_t)p0[7] << 8);
                            if (n0 >= 4u) {
                                n0 -= 2u;
                                p0[6] = (uint8_t)n0;
                                p0[7] = (uint8_t)(n0 >> 8);
                                put32(p0 + 12, ~crc32_local(crc32_local(~0u, p0, 12), p0 + 16, n0));
                                flash_lens[obj] = (int)(16u + n0);
                            }
                        }
                    }
                    seq_init();
                    CHECK(seq_song_load(0) == 0 &&
                          seq_chain_live()->master_glue == 42u &&
                          seq_chain_live()->sc_src == 2u &&
                          seq_chain_live()->sc_mode == 0u &&
                          seq_chain_live()->rumble == 0u &&
                          seq_chain_live()->sc_curve == 50u &&
                          seq_chain_live()->glue_hpf == 2u &&
                          seq_chain_live()->rumble_tail == 45u,
                          "Wave 1.2: Legacy 2-byte Song v12 trailer loads cleanly with Wave 1.2 defaults");
                }
            }
        }
    }

    printf("v08_migrate: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
