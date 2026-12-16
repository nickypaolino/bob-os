/* Gate: Phase 3 Step 3.5 — H1SQ v7 atomic persistence (2 song slots, CRC32 over frozen
 * live snapshots, save-during-playback consistency, truncation/corruption/adversarial-CRC fuzz).
 * Built with ASan + UBSan. */
#include "gate_common.h"
#include "../../core/seq.h"

static uint8_t slot_buf[SQ_NSLOTS][SQ_BLOB_MAX + 32];
static uint8_t mut_buf[SQ_BLOB_MAX + 32];

static uint32_t prng = 0xCAFEBABEu;
static uint32_t rnd(void) { prng ^= prng << 13; prng ^= prng >> 17; prng ^= prng << 5; return prng; }

static uint32_t crc32_ref(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        int b;
        c ^= *p++;
        for (b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void)
{
    uint32_t sz0, sz1, i;
    SeqPat ref0, ref1;
    SeqPat *ep;

    /* 1. Two song slots round-trip cleanly */
    seq_init();
    ep = seq_edit_pat(0);
    seq_euclid_apply(ep, 0, 0, 0, 4, 16, 0, 100, 0);
    seq_euclid_apply(ep, 0, 3, 0, 5, 16, 1, 100, 48);
    seq_lock_set(ep, 3, 0, 1, 77);
    seq_commit_pat(0);
    ref0 = *seq_live_pat(0);
    sz0 = seq_save_blob(slot_buf[0], sizeof slot_buf[0]);

    seq_init();
    ep = seq_edit_pat(1);
    seq_euclid_apply(ep, 1, 4, 0, 7, 16, 2, 100, 60);
    seq_commit_pat(1);
    seq_chain_push(seq_chain_work(), 0);
    seq_chain_push(seq_chain_work(), 1);
    seq_chain_commit();
    ref1 = *seq_live_pat(1);
    sz1 = seq_save_blob(slot_buf[1], sizeof slot_buf[1]);

    gate_result(sz0 == SQ_BLOB_MAX && sz1 == SQ_BLOB_MAX, "seq_persist", "two_slots_save_size", "bytes", sz0);
    gate_result(seq_load_blob(slot_buf[0], sz0) == 0 && memcmp(seq_live_pat(0), &ref0, sizeof ref0) == 0 &&
                seq_load_blob(slot_buf[1], sz1) == 0 && memcmp(seq_live_pat(1), &ref1, sizeof ref1) == 0,
                "seq_persist", "two_slots_roundtrip", "ok", 1);

    /* 2. Save during playback: uncommitted edits to edit_pat never tear the saved blob */
    seq_load_blob(slot_buf[0], sz0);
    sz0 = seq_save_blob(slot_buf[0], sizeof slot_buf[0]); /* canonical post-load baseline */
    seq_play(1);
    seq_step_ticks(48, NULL, NULL);
    ep = seq_edit_pat(0);
    ep->mlen = 0;
    ep->bpm = 240;
    {
        uint32_t sz_play = seq_save_blob(mut_buf, sizeof mut_buf);
        int ok = (sz_play == sz0 && memcmp(mut_buf, slot_buf[0], sz0) == 0);
        gate_result(ok, "seq_persist", "save_during_playback_consistent", "diff", ok ? 0 : 1);
    }

    /* 3. Truncations + random garbage + bit-flip corruption never load and never corrupt RAM */
    {
        int bad = 0;
        SeqPat before = *seq_live_pat(0);
        for (i = 0; i < 32; i++) if (seq_load_blob(slot_buf[0], i) == 0) bad++;
        if (seq_load_blob(slot_buf[0], sz0 / 2) == 0) bad++;
        if (seq_load_blob(slot_buf[0], sz0 - 1) == 0) bad++;
        if (seq_load_blob(slot_buf[0], sz0 + 1) == 0) bad++;
        for (i = 0; i < 200; i++) {
            uint32_t n = rnd() % (sz0 + 16), k;
            for (k = 0; k < n; k++) mut_buf[k] = (uint8_t)rnd();
            if (seq_load_blob(mut_buf, n) == 0) bad++;
        }
        for (i = 0; i < 1000; i++) {
            uint32_t pos = rnd() % sz0;
            memcpy(mut_buf, slot_buf[0], sz0);
            mut_buf[pos] ^= (uint8_t)(1u << (rnd() & 7u));
            if (seq_load_blob(mut_buf, sz0) == 0) bad++;
        }
        gate_result(bad == 0 && memcmp(seq_live_pat(0), &before, sizeof before) == 0,
                    "seq_persist", "corrupt_blobs_rejected_ram_intact", "accepted", bad);
    }

    /* 4. Adversarial valid-CRC blob (mlen=0, cyclic lock chain, OOB inst/speed) sanitized safely */
    {
        SeqPat *evil;
        uint32_t crc;
        memcpy(mut_buf, slot_buf[0], sz0);
        evil = (SeqPat *)(mut_buf + SQ_BLOB_HDR_SIZE);
        evil->mlen = 0;
        evil->trk[0].len = 0;
        evil->trk[0].inst = 250;
        evil->trk[0].speed = 99;
        evil->trk[0].step_idx[0] = 0;
        evil->steps[0].lock_head = 5;
        evil->locks[5].next = 6;
        evil->locks[6].next = 5;                 /* cycle! */
        crc = crc32_ref(mut_buf + SQ_BLOB_HDR_SIZE, (uint32_t)SQ_BLOB_PAYLOAD);
        put32(mut_buf + 12, crc);
        gate_result(seq_load_blob(mut_buf, sz0) == 0 &&
                    seq_live_pat(0)->mlen >= 1 &&
                    seq_live_pat(0)->trk[0].len >= 1 &&
                    seq_live_pat(0)->trk[0].inst < NINST &&
                    seq_live_pat(0)->trk[0].speed < SQ_NSPEED,
                    "seq_persist", "adversarial_valid_crc_sanitized", "mlen", seq_live_pat(0)->mlen);
        seq_play(1);
        seq_step_ticks(1000, NULL, NULL);
        gate_result(1, "seq_persist", "adversarial_no_hang", "hangs", 0);
    }

    return 0;
}
