/* Gate: saved songs (plan 4.1, 4.2). The packed format and the two banks, against a store that can lose power
 * part way, refuse, or hand back anything at all. Built with ASan + UBSan.
 * (This replaces the H1SQ v7 checks: that blob, 8.5 KB of raw patterns, never fitted the store and was never
 * written on a device.) */
#include "gate_common.h"
#include "../../core/seq.h"

#define OBJ_MAX 3840u
static uint8_t obj[SQ_STORE_OBJS][OBJ_MAX];
static int olen[SQ_STORE_OBJS];
static int writes, cut_at = -1, torn_at = -1, refuse;
static uint32_t buf[OBJ_MAX / 4];
static uint32_t biggest;

static uint32_t prng = 0xCAFEBABEu;
static uint32_t rnd(void) { prng ^= prng << 13; prng ^= prng >> 17; prng ^= prng << 5; return prng; }

static int rd(uint32_t o, void *dst, uint32_t max)
{
    int n = o < SQ_STORE_OBJS ? olen[o] : 0;
    if (n <= 0)
        return -1;
    if ((uint32_t)n > max)
        n = (int)max;
    memcpy(dst, obj[o], (size_t)n);
    return n;
}
static int wr(uint32_t o, const void *src, uint32_t n)
{
    int w = writes++;
    if (o >= SQ_STORE_OBJS || n > OBJ_MAX || refuse)
        return -1;
    if (n > biggest)
        biggest = n;
    if (cut_at >= 0 && w >= cut_at)               /* the power went: this write and all after never happen */
        return -1;
    if (torn_at == w) {                           /* or left half a thing */
        uint32_t k = rnd() % n;
        memcpy(obj[o], src, k);
        olen[o] = (int)k;
        cut_at = w;
        return -1;
    }
    memcpy(obj[o], src, n);
    olen[o] = (int)n;
    return 0;
}

static uint32_t crc32_ref(uint32_t c, const uint8_t *p, uint32_t n)
{
    while (n--) {
        int b;
        c ^= *p++;
        for (b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return c;
}
static void reseal(uint32_t o)                    /* make the object's CRC and length right again */
{
    uint8_t *b = obj[o];
    uint32_t n = (uint32_t)olen[o] - 16u, c;
    b[6] = (uint8_t)n;
    b[7] = (uint8_t)(n >> 8);
    c = ~crc32_ref(crc32_ref(~0u, b, 12), b + 16, n);
    b[12] = (uint8_t)c; b[13] = (uint8_t)(c >> 8); b[14] = (uint8_t)(c >> 16); b[15] = (uint8_t)(c >> 24);
}

/* a song of its own for each n */
static void compose(int n)
{
    int p;
    seq_init();
    for (p = 0; p < SQ_NPAT; p++) {
        SeqPat *w = seq_edit_pat((uint8_t)p);
        uint8_t k[4];
        SeqStep *s;
        k[0] = (uint8_t)(n * 7 % 100); k[1] = (uint8_t)(p * 20); k[2] = 3; k[3] = 100;
        seq_tb3po_new(w, (uint8_t)p, 0, (uint32_t)(3 + n + p));
        seq_tb3po_new(w, (uint8_t)p, 3, (uint32_t)(17 + n + p));
        seq_lock_set(w, 3, 0, 1, (uint8_t)(10 + n));
        seq_lock_set(w, 3, 0, 2, 100);
        seq_lock_set(w, 5, 63, 0, (uint8_t)p);    /* (a lock-only trig) */
        seq_step_get_mut(w, 5, 63)->flags = SQF_LOCK;
        s = seq_step_get_mut(w, 7, 9);
        s->flags = SQF_NOTE | SQF_SLIDE;
        s->d.notes[0] = 61; s->d.notes[3] = 72;
        s->micro = -11; s->cond = SQC_RATIO(2, 4); s->ratchet = 3; s->rat_rate = 2; s->vel = 90; s->len = 7;
        seq_sound_mut(w, 0, (uint8_t)(n % 12), k);
        seq_sound_mut(w, 6, SQ_SOUND_TRACK, k);
        w->trk[2].pan = -37; w->trk[2].level = 44; w->trk[2].mute = 1; w->trk[0].lmute[1] = 5;
        w->trk[4].len = (uint8_t)(17 + p); w->swing = (uint8_t)(55 + n);
        seq_commit_pat((uint8_t)p);
    }
    seq_chain_push(seq_chain_work(), 2);
    seq_chain_push(seq_chain_work(), (uint8_t)(n % 4));
    seq_chain_work()->sc[3] = (uint8_t)(40 + n);
    seq_chain_commit();
    st.glo[0] = (uint8_t)(90 + n);
    { uint8_t m[5] = {1, 30, 2, 0, 50}; m[1] = (uint8_t)(20 + n); eng_master_put(m); }
}

/* a fingerprint of everything a song holds */
static uint64_t mix(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}
static uint64_t song(void)
{
    uint64_t h = 14695981039346656037ull;
    uint8_t m[5];
    int p, t, s, l;
    for (p = 0; p < SQ_NPAT; p++) {
        const SeqPat *q = seq_live_pat((uint8_t)p);
        h = mix(h, &q->mlen, 2);
        for (t = 0; t < SQ_NTRK; t++) {
            h = mix(h, &q->trk[t], offsetof(SeqTrack, step_idx));
            for (s = 0; s < SQ_NSTEP; s++) {
                const SeqStep *stp = seq_step_get(q, (uint8_t)t, (uint8_t)s);
                uint8_t v;
                if (!stp)
                    continue;
                h = mix(h, &s, sizeof s);
                h = mix(h, stp, offsetof(SeqStep, lock_head));
                for (l = 0; l < 4; l++)
                    if (seq_lock_get(q, (uint8_t)t, (uint8_t)s, (uint8_t)l, &v))
                        h = mix(mix(h, &l, sizeof l), &v, 1);
            }
            for (l = 0; l < 13; l++) {
                const uint8_t *k = seq_sound_get(q, (uint8_t)t, (uint8_t)l);
                if (k)
                    h = mix(mix(h, &l, sizeof l), k, 4);
            }
            {
                const SeqTb3po *tb = seq_tb3po_get((uint8_t)p, (uint8_t)t);
                if (tb)
                    h = mix(h, tb, sizeof *tb);
            }
        }
    }
    h = mix(h, seq_chain_live(), sizeof(SeqChain));
    h = mix(h, &st.glo[0], 1);
    eng_master_get(m);
    return mix(h, m, 5);
}

static void wipe(void) { memset(olen, 0, sizeof olen); writes = 0; cut_at = torn_at = -1; refuse = 0; }
static void fresh_ram(void) { static const uint8_t none[5]; seq_init(); st.glo[0] = 120; eng_master_put(none); }
static int loads(int slot) { fresh_ram(); return seq_song_load(slot); }

int main(void)
{
    static uint8_t keep[SQ_STORE_OBJS][OBJ_MAX];
    static int keep_len[SQ_STORE_OBJS];
    uint64_t a, b, empty;
    int i, k, bad, n;

    h1_init(SRATE);
    seq_store_io(rd, wr, (uint8_t *)buf);
    seq_init();
    st.glo[0] = 120;
    empty = song();

    gate_result(loads(0) == -1 && seq_song_boot() == -1 && seq_song_gen(0) == 0, "seq_persist", "an_empty_store_loads_nothing", "ok", 1);

    compose(1); a = song();
    k = seq_song_save(0);
    compose(2); b = song();
    n = seq_song_save(1);
    gate_result(k == 0 && n == 0 && a != b && loads(0) == 0 && song() == a && loads(1) == 0 && song() == b,
                "seq_persist", "two_slots_keep_their_own_songs", "ok", song() == b);
    fresh_ram();
    gate_result(seq_song_boot() == 1 && song() == b, "seq_persist", "boot_takes_the_newest", "ok", song() == b);

    /* the power goes at either write, or leaves half of it: the song before, or the new one, never anything else */
    for (bad = 0, i = 0; i < 40; i++) {
        uint64_t got;
        wipe();
        compose(1); seq_song_save(0);
        if (i & 4) { compose(3); seq_song_save(0); }
        { uint64_t before = i & 4 ? (compose(3), song()) : (compose(1), song());
          compose(2); b = song();
          if (i & 2) torn_at = writes + (i % (int)SQ_PARTS);
          else cut_at = writes + (i % (int)SQ_PARTS);
          if (seq_song_save(0) == 0) bad++;
          cut_at = torn_at = -1;
          if (loads(0) != 0) bad++;
          got = song();
          if (got != before) bad++;
          compose(4); b = song();                 /* and the next save goes through */
          if (seq_song_save(0) != 0 || loads(0) != 0 || song() != b) bad++;
        }
    }
    gate_result(bad == 0, "seq_persist", "a_power_cut_keeps_the_song_before", "bad", bad);

    wipe();
    compose(1); a = song(); seq_song_save(0);
    refuse = 1;
    compose(2);
    k = seq_song_save(0);
    refuse = 0;
    gate_result(k != 0 && loads(0) == 0 && song() == a, "seq_persist", "a_refused_write_keeps_the_song_before", "rc", k);
    seq_play(1);
    gate_result(seq_song_save(0) != 0 && seq_song_load(0) != 0, "seq_persist", "not_while_playing", "ok", 1);
    seq_play(0);

    /* two saves in a slot, then the newer bank damaged in every way: the older one, or nothing, and never a crash */
    wipe();
    compose(1); a = song(); seq_song_save(0);
    compose(2); b = song(); seq_song_save(0);
    memcpy(keep, obj, sizeof obj); memcpy(keep_len, olen, sizeof olen);
    for (bad = 0, i = (int)SQ_PARTS; i < (int)(2 * SQ_PARTS); i++) { /* bank 1's SQ_PARTS parts hold the newer one */
        for (n = 0; n < keep_len[i]; n += 7) {
            memcpy(obj, keep, sizeof obj); memcpy(olen, keep_len, sizeof olen);
            olen[i] = n;
            if (loads(0) != 0 || song() != a) bad++;
        }
        for (n = 0; n < 1500; n++) {
            memcpy(obj, keep, sizeof obj); memcpy(olen, keep_len, sizeof olen);
            obj[i][rnd() % (uint32_t)olen[i]] ^= (uint8_t)(1u << (rnd() & 7u));
            if (loads(0) != 0 || song() != a) bad++;
        }
    }
    gate_result(bad == 0, "seq_persist", "a_damaged_bank_falls_back", "bad", bad);

    for (bad = 0, n = 0; n < 300; n++) {          /* noise in every object: nothing, and the RAM untouched */
        for (i = 0; i < (int)SQ_STORE_OBJS; i++) {
            olen[i] = (int)(rnd() % (OBJ_MAX + 1u));
            for (k = 0; k < olen[i]; k++) obj[i][k] = (uint8_t)rnd();
            if (n & 1) { memcpy(obj[i], "H1S8\10", 5); obj[i][5] = (uint8_t)(i % (int)SQ_PARTS); if (olen[i] > 16) reseal((uint32_t)i); }
        }
        fresh_ram();
        k = seq_song_load(0);
        if (!(n & 1) && (k != -1 || song() != empty)) bad++;
        seq_play(1); seq_step_ticks(500, NULL, NULL); seq_play(0);
    }
    gate_result(bad == 0, "seq_persist", "noise_loads_nothing", "bad", bad);

    /* right CRC, wrong inside: refused or put right, and playable */
    for (bad = 0, n = 0; n < 4000; n++) {
        memcpy(obj, keep, sizeof obj); memcpy(olen, keep_len, sizeof olen);
        i = (int)SQ_PARTS + (int)(rnd() % SQ_PARTS);
        for (k = 1 + (int)(rnd() % 6u); k > 0; k--)
            obj[i][16 + rnd() % (uint32_t)(olen[i] - 16)] = (uint8_t)rnd();
        if (rnd() % 5u == 0)
            olen[i] = 16 + (int)(rnd() % (uint32_t)(olen[i] - 16));
        reseal((uint32_t)i);
        fresh_ram();
        if (seq_song_load(0) == 0) {
            int p, t;
            for (p = 0; p < SQ_NPAT; p++) {
                const SeqPat *q = seq_live_pat((uint8_t)p);
                if (q->mlen < 1 || q->mlen > SQ_NSTEP || q->step_used > SQ_NACTIVE || q->lock_used > SQ_NLOCKS) bad++;
                for (t = 0; t < SQ_NTRK; t++)
                    if (q->trk[t].inst >= NINST || q->trk[t].len < 1 || q->trk[t].len > 64 || q->trk[t].speed >= SQ_NSPEED) bad++;
            }
        }
        seq_play(1); seq_step_ticks(2000, NULL, NULL); seq_play(0);
    }
    gate_result(bad == 0, "seq_persist", "a_sealed_bad_song_is_refused_or_put_right", "bad", bad);

    wipe();                                       /* the old raw blob's magic, and a header of another version */
    memcpy(obj[0], "H1S7", 4); olen[0] = 3000;
    memcpy(obj[1], "H1S7", 4); olen[1] = 3000;
    fresh_ram();
    k = seq_song_load(0);
    compose(1); seq_song_save(0);
    obj[0][4] = 12; reseal(0);                   /* unknown future format version (v8..v11 are valid) */
    gate_result(k == -1 && loads(0) == -1 && song() == empty, "seq_persist", "another_format_is_left_alone", "rc", k);

    wipe();                                       /* as full as the patterns get */
    seq_init();
    for (i = 0; i < SQ_NPAT; i++) {
        SeqPat *w = seq_edit_pat((uint8_t)i);
        uint8_t kn[4] = {1, 2, 3, 4};
        for (n = 0; n < SQ_NACTIVE; n++) {
            SeqStep *s = seq_step_get_mut(w, (uint8_t)(n % SQ_NTRK), (uint8_t)(n / SQ_NTRK));
            s->flags = SQF_NOTE; s->d.notes[0] = 60; s->d.notes[1] = 64; s->d.notes[2] = 67; s->d.notes[3] = 71;
        }
        for (n = 0; n < SQ_NLOCKS; n++)
            seq_lock_set(w, (uint8_t)(n % SQ_NTRK), (uint8_t)(n / SQ_NTRK), (uint8_t)(n % 4), 50);
        for (n = 0; n < SQ_NSOUND; n++)
            seq_sound_mut(w, (uint8_t)(n / 12), (uint8_t)(n % 12), kn);
        for (n = 0; n < SQ_NTRK; n++)
            seq_tb3po_new(w, (uint8_t)i, (uint8_t)n, (uint32_t)(100 + i * 8 + n));
        seq_commit_pat((uint8_t)i);
    }
    k = seq_song_save(0);
    n = seq_live_pat(3)->lock_used;
    i = seq_live_pat(3)->step_used;
    seq_init();
    gate_result(k == 0 && biggest <= SQ_PART_MAX && seq_song_load(0) == 0 && seq_live_pat(3)->step_used == i && i > 50 &&
                seq_live_pat(3)->lock_used == n, "seq_persist", "a_full_song_fits", "bytes", biggest);

    wipe(); fresh_ram();                          /* echo and reverb out of range in a damaged song */
    compose(1);
    seq_song_save(0);
    for (i = 0; i < (int)SQ_STORE_OBJS; i += (int)SQ_PARTS) /* (part 0: flag, ECHO TIME SPACE TONE from byte 17) */
        if (olen[i] > 22) {
            memset(obj[i] + 18, 255, 4);
            reseal((uint32_t)i);
        }
    { uint8_t m[5] = {0}; k = seq_song_load(0); eng_master_get(m);
      gate_result(k == 0 && m[1] == 100 && m[2] == 7 && m[3] == 100 && m[4] == 100, "seq_persist", "loaded_fx_levels_are_in_range", "echo", m[1]); }

    wipe(); fresh_ram();                          /* junk with the magic and the highest generation there is */
    memcpy(obj[SQ_STORE_OBJS - 1], "\0\0\0\0\0\0\0\0\xff\xff\xff\xff\0\0\0\0", 16);
    { uint32_t magic = SQ_SONG_MAGIC; memcpy(obj[SQ_STORE_OBJS - 1], &magic, 4); }
    olen[SQ_STORE_OBJS - 1] = 16;
    compose(2);
    k = seq_song_save(0);
    gate_result(k == 0 && seq_song_load(0) == 0, "seq_persist", "junk_does_not_stop_a_later_save_loading", "gen", (int)seq_song_gen(0));

    /* A track that changes between a drum machine and a synth keeps its rhythm: lanes become the notes the drum
     * track played them as (60 + lane), notes the lanes of their pitch class. And a song saved when its slot held
     * another kind of instrument (TILT, a drum machine, became FilM) is read the same way, not as raw bytes. */
    {
        SeqPat *w;
        SeqStep *x;
        const SeqStep *y;
        int ok;
        fresh_ram();
        w = seq_edit_pat(0);
        seq_track_set_inst(w, 0, 6, 0);                       /* T1 BONK */
        x = seq_step_get_mut(w, 0, 4);
        x->flags |= SQF_NOTE; x->d.lane_mask = (1u << 0) | (1u << 4);
        seq_track_set_inst(w, 0, 9, 0);                       /* to LAVA */
        y = seq_step_get(w, 0, 4);
        ok = !w->trk[0].is_drum && y && (y->flags & SQF_NOTE) && y->d.notes[0] == 61 && y->d.notes[1] == 65 && !y->d.notes[2];
        seq_track_set_inst(w, 0, 13, 0);                      /* and to TILT */
        y = seq_step_get(w, 0, 4);
        ok &= w->trk[0].is_drum && y && y->d.lane_mask == ((1u << 0) | (1u << 4)) && !y->d.notes[2] && !y->d.notes[3];
        gate_result(ok, "seq_persist", "drum_synth_reassign_keeps_the_rhythm", "ok", ok);

        w = seq_edit_pat(0);
        w->trk[3].is_drum = 1;                                /* T4 (LAVA) as a song from another build has it */
        x = seq_step_get_mut(w, 3, 2);
        memset(&x->d, 0, sizeof x->d);
        x->flags |= SQF_NOTE; x->d.lane_mask = 1u << 2;
        seq_commit_pat(0);
        k = seq_song_save(0);
        seq_init();
        y = seq_song_load(0) == 0 ? seq_step_get(seq_live_pat(0), 3, 2) : 0;
        ok = k == 0 && !seq_live_pat(0)->trk[3].is_drum && y && (y->flags & SQF_NOTE) && y->d.notes[0] == 63 && !y->d.notes[1];
        gate_result(ok, "seq_persist", "a_saved_drum_flag_follows_the_instrument", "ok", ok);

        /* An old saved song that had PLUNK (inst 15, drum) on T3 migrates cleanly to T3 KNOT (synth, inst 10) */
        w = seq_edit_pat(0);
        w->trk[2].inst = 15; w->trk[2].is_drum = 1;
        x = seq_step_get_mut(w, 2, 1);
        memset(&x->d, 0, sizeof x->d);
        x->flags |= SQF_NOTE; x->d.lane_mask = 1u << 0;
        seq_commit_pat(0);
        k = seq_song_save(0);
        seq_init();
        y = seq_song_load(0) == 0 ? seq_step_get(seq_live_pat(0), 2, 1) : 0;
        ok = k == 0 && seq_live_pat(0)->trk[2].inst == 9 && !seq_live_pat(0)->trk[2].is_drum &&
             y && (y->flags & SQF_NOTE) && y->d.notes[0] == 61 && !y->d.notes[1];
        gate_result(ok, "seq_persist", "saved_song_with_removed_plunk_migrates_t3_to_synth", "ok", ok);
    }
    return 0;
}
