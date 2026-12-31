/* What the outside audit of 19ab48f found: keys on a silenced track, mutes and PUMP after STOP, keys that stayed held,
 * ALL RESET, borrowed JUNO sounds, slides, the full pattern and the song's save. Everything by the buttons and keys. */
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/reverb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
f32 fx_sc_gr(void);
int fx_punch_active(void);
static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26}, BK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static int32_t pcm[2 * CTRL];
static uint32_t ms;
static int checks, fails, frac, writes;
#define CHECK(x, ...) do { checks++; if (!(x)) { fails++; printf("FAIL (line %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double go(int t)                                  /* t ms; the level in dB */
{
    double e = 0.0;
    long n = 0;
    int i;
    for (; t > 0; t--) {
        if (++ms % 16u == 0u) h1_frame(ms);
        for (frac += 44118; frac >= 32000; frac -= 32000) {
            h1_render(pcm, CTRL);
            for (i = 0; i < 2 * CTRL; i++) { double x = pcm[i] / 2147483648.0; e += x * x; n++; }
        }
    }
    return 10.0 * log10(e / (double)(n ? n : 1) + 1e-20);
}
static void btn(int b) { h1_button(b, 1); go(32); h1_button(b, 0); go(32); }
static void key(int k) { h1_key(k, 1); go(32); h1_key(k, 0); go(32); }
static void turn(int e, int d) { int i; for (i = 0; i < (d < 0 ? -d : d); i++) { h1_encoder(e, d < 0 ? -1 : 1); go(24); } }
static void boot(int pat)                                /* HOME, SEQ three times, the pattern's key, SEQ: its steps */
{
    h1_init(44118); go(300);
    btn(H1_BTN_HOME); btn(H1_BTN_SEQ); btn(H1_BTN_SEQ); key(WK[pat]); btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID && ui_seq_pat() == pat, "the steps of pattern %c are on the screen", 'A' + pat);
}
static int sounding(int trk, int gated)
{
    int i, n = 0;
    for (i = 0; i < NVOICE; i++) n += voices[i].stage && (voices[i].trk & 7u) == (unsigned)trk && (!gated || voices[i].gate);
    return n;
}
static void pump(int amt, int trig) { SeqChain *c = seq_chain_work(); c->sc[0] = (uint8_t)amt; c->sc[1] = (uint8_t)trig; seq_chain_commit(); }
static int borrowed(int pat, int *juno)                  /* steps with a sound of the pool; those of them with a JUNO */
{
    int t, s, n = 0;
    uint8_t v;
    for (*juno = 0, t = 0; t < SQ_NTRK; t++)
        for (s = 0; s < 64; s++)
            if (seq_lock_get(seq_live_pat(pat), t, s, SQLP_SOUND, &v) && (v & 0x80u)) { n++; *juno += sound_pool[v & 0x7Fu].inst == MACH_JUNO; }
    return n;
}
static int locks(int pat)
{
    int t, s, p, n = 0;
    uint8_t v;
    for (t = 0; t < SQ_NTRK; t++) for (s = 0; s < 16; s++) for (p = 0; p < SQLP_COUNT; p++) n += seq_lock_get(seq_live_pat(pat), t, s, p, &v) != 0;
    return n;
}
static int wr(uint32_t obj, const void *src, uint32_t len) { (void)obj; (void)src; (void)len; writes++; return 0; }
static int rd(uint32_t obj, void *dst, uint32_t max) { (void)obj; (void)dst; (void)max; return -1; }

static void solo(int t) { int n = 0; h1_button(H1_BTN_EDIT, 1); go(32); h1_key(BK[t], 1); while (!strstr(h1_toast_now(), "SOLO") && n++ < 200) go(4); h1_key(BK[t], 0); h1_button(H1_BTN_EDIT, 0); }
int main(void)
{
    static uint8_t buf[3840];
    int i, n;
    /* the kick soloed: a key on a silenced track plays, goes on while it is held, and ends when it is let go */
    for (i = 0; i < 2; i++) {
        const int trk = i ? 7 : 4;
        double held, gone;
        boot(3); btn(H1_BTN_PLAY); go(500);
        btn(H1_BTN_SEL); solo(0); btn(H1_BTN_SEL);
        CHECK(seq_live_pat(3)->trk[0].solo && ui_seq_mode() == UISQ_GRID, "the kick is soloed, the steps are back");
        key(BK[trk]); key(BK[10]); go(300);
        CHECK(!sounding(trk, 0), "T%d is silent", trk + 1);
        h1_key(WK[4], 1); go(1500);
        n = sounding(trk, 1); held = go(500);
        CHECK(n, "a key held on T%d sounds with the kick soloed (%.1f dB)", trk + 1, held);
        h1_key(WK[4], 0); go(100); n = sounding(trk, 1); go(6000); gone = go(500);
        CHECK(!n && !sounding(trk, 0), "and ends when it is let go (%.1f dB)", gone);
    }
    /* a key held on a track goes on when that track is muted, and the pattern's own notes do not */
    boot(3); btn(H1_BTN_PLAY); key(BK[7]); key(BK[10]); h1_key(WK[4], 1); go(600);
    { SeqPat *p = seq_edit_pat(3); p->trk[7].mute = 1; seq_commit_pat(3); }
    go(300);
    CHECK(sounding(7, 1) == 1 && sounding(7, 0) == 1, "T8 muted: only the held note goes on (%d)", sounding(7, 0));
    h1_key(WK[4], 0);
    /* STOP, then a mute: what rings goes; without it, it rings on */
    for (i = 0; i < 2; i++) {
        boot(3); btn(H1_BTN_PLAY); go(3300); btn(H1_BTN_PLAY);
        CHECK(!seq_playing() && sounding(7, 0), "after STOP the JUNO rings");
        btn(H1_BTN_SEL);
        solo(i ? 6 : 0);
        go(30);
        CHECK(!sounding(7, 0), "a solo while stopped silences the JUNO (%d voices)", sounding(7, 0));
        btn(H1_BTN_SEL);
        key(BK[7]); key(BK[10]); h1_key(WK[4], 1); go(300);
        CHECK(sounding(7, 1), "but a key on it plays, stopped too");
        h1_key(WK[4], 0);
    }
    boot(3); btn(H1_BTN_PLAY); go(3300); btn(H1_BTN_PLAY); btn(H1_BTN_SEL); go(82);
    CHECK(sounding(7, 0), "without a solo it rings on");
    /* PUMP lets go at STOP, stays open while stopped, and is back with PLAY */
    for (i = 0; i < 2; i++) {
        f32 low = 1.0f;
        boot(3); pump(100, i ? PUMP_HALF : PUMP_KICK); btn(H1_BTN_PLAY);
        for (n = 0; n < 4000 && fx_sc_gr() > 0.5f; n++) go(1);
        CHECK(fx_sc_gr() <= 0.5f, "PUMP is down (%.2f)", (double)fx_sc_gr());
        h1_button(H1_BTN_PLAY, 1); go(60); h1_button(H1_BTN_PLAY, 0);
        CHECK(!seq_playing() && fx_sc_gr() > 0.95f, "60 ms after STOP it is open (%.2f)", (double)fx_sc_gr());
        if (!i) {                                        /* stopped: a kick by hand pumps, once; a bass on T1 does not duck itself */
            key(BK[0]); key(BK[10]); h1_key(WK[4], 1);
            for (n = 0; n < 60; n++) { go(1); if (fx_sc_gr() < low) low = fx_sc_gr(); }
            h1_key(WK[4], 0); go(1000);
            CHECK(low < 0.6f && fx_sc_gr() > 0.95f, "a kick by hand pumps while stopped (%.2f), and it opens again (%.2f)", (double)low, (double)fx_sc_gr());
            { SeqPat *p = seq_edit_pat(3); seq_track_set_inst(p, 0, MACH_BASS, 0); seq_commit_pat(3); }
            h1_key(WK[4], 1);
            for (low = 1.0f, n = 0; n < 200; n++) { go(1); if (fx_sc_gr() < low) low = fx_sc_gr(); }
            CHECK(sounding(0, 1) && low > 0.95f, "a 303 on T1, by hand while stopped, does not duck itself (%.2f)", (double)low);
            h1_key(WK[4], 0); go(32);
        }
        btn(H1_BTN_PLAY);
        for (n = 0; n < 4000 && fx_sc_gr() > 0.5f; n++) go(1);
        CHECK(fx_sc_gr() <= 0.5f, "with PLAY it pumps again");
    }
    /* a step's key let go under FX or GLO, a track's key let go on another screen: nothing stays held */
    for (i = 0; i < 2; i++) {
        boot(0); h1_key(WK[0], 1); go(400);
        if (i) { h1_button(H1_BTN_GLO, 1); go(20); btn(H1_BTN_EDIT); h1_key(WK[0], 0); go(20); h1_button(H1_BTN_GLO, 0); go(32); }
        else { h1_button(H1_BTN_FX, 1); go(20); h1_key(WK[1], 1); go(40); h1_key(WK[0], 0); go(20); h1_key(WK[1], 0); go(20); h1_button(H1_BTN_FX, 0); go(32); }
        turn(H1_ENC_K1, 5);
        CHECK(!locks(0), "%s: K1 with no key down locks no step (%d)", i ? "GLO" : "FX", locks(0));
        key(BK[10]);
        CHECK(ui_seq_chromatic(), "%s: BK11 turns CHRM on", i ? "GLO" : "FX");
    }
    boot(0); h1_key(WK[0], 1); go(400); turn(H1_ENC_K1, 5);
    CHECK(locks(0) == 1, "with the key down K1 locks it (%d)", locks(0));
    h1_key(WK[0], 0); go(32);
    h1_init(44118); go(300); btn(H1_BTN_SEL); key(BK[1]); n = seq_live_pat(0)->trk[1].inst; turn(H1_ENC_PRESET, 1);
    CHECK(seq_live_pat(0)->trk[1].inst == n && ui_seq_trk() == 2, "PRESETS on TRACKS picks the next track and leaves T2 as it is");
    key(BK[1]); h1_button(H1_BTN_EDIT, 1); go(60); turn(H1_ENC_PRESET, 1); h1_button(H1_BTN_EDIT, 0); go(60);
    CHECK(seq_live_pat(0)->trk[1].inst != n && ui_seq_mode() == UISQ_TRACKS, "with EDIT down it changes T2's machine");
    /* ALL RESET: SPACE, FILTER and a punch-in too */
    h1_init(44118); go(300);
    rvb_type = 3; rvb_knob[3][0] = 90; mflt_knob[0] = 0; mflt_knob[1] = 70;
    btn(H1_BTN_HOME); for (i = 0; i < 5; i++) btn(H1_BTN_GLO);
    turn(H1_ENC_K1, 3); h1_button(H1_BTN_SAVE, 1); go(3200); h1_button(H1_BTN_SAVE, 0); go(50);
    CHECK(!strcmp(h1_toast_now(), "ALL RESET"), "ALL RESET is done: '%s'", h1_toast_now());
    CHECK(!rvb_type && rvb_knob[3][0] == 48 && mflt_knob[0] == 50 && !mflt_knob[1],
          "ALL RESET: SPACE %d, its DECAY %d, FILTER %d, RESO %d", rvb_type, rvb_knob[3][0], mflt_knob[0], mflt_knob[1]);
    /* a step may borrow a JUNO only when no other track has it */
    for (i = 0; i < 2; i++) {
        int j, most = 0;
        boot(0);
        if (i) { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_BASS, 0); seq_commit_pat(0); }
        for (n = 0; n < 3; n++) {                        /* T1, T2, T3: hold the step, turn PRESETS all the way round */
            int k;
            key(BK[n]); h1_key(WK[n], 1); go(300);
            for (k = 0; k < SOUND_POOL_COUNT; k++) { h1_encoder(H1_ENC_PRESET, 1); borrowed(0, &j); if (j > most) most = j; }
            while (!i || n != 1) { h1_encoder(H1_ENC_PRESET, 1); borrowed(0, &j); if (i ? j : 1) break; }
            h1_key(WK[n], 0); go(32);
        }
        CHECK(borrowed(0, &j) == 3, "three steps have a borrowed sound");
        CHECK(i ? most == 1 && j == 1 : !most, "%s JUNO track: at most %d JUNO borrowed, %d at the end", i ? "no" : "a", most, j);
    }
    /* and from an old song it is not played beside the JUNO's track, nor on two tracks */
    for (i = 0; i < 2; i++) {
        int k, on = 0, t;
        SeqPat *p;
        boot(0);
        for (k = 0; k < SOUND_POOL_COUNT && sound_pool[k].inst != MACH_JUNO; k++) {}
        p = seq_edit_pat(0);
        if (i) seq_track_set_inst(p, 7, MACH_BASS, 0);
        for (t = 1; t < 5; t++) {
            SeqStep *st_ = seq_step_get_mut(p, (uint8_t)t, 0);
            st_->flags = SQF_NOTE; st_->notes[0] = 61;
            seq_lock_set(p, t, 0, SQLP_SOUND, (uint8_t)(0x80u | k));
        }
        seq_commit_pat(0); btn(H1_BTN_PLAY);
        for (n = 0; n < NVOICE; n++) if (voices[n].stage && PART_INST(voices[n].part) == MACH_JUNO) on |= 1 << (voices[n].trk & 7u);
        CHECK(on == (i ? 2 : 0), "borrowed JUNOs of an old song play on %s (tracks %02x)", i ? "the first track only" : "no track beside T8", on);
    }
    /* a SLIDE has nothing to come from after a mute, or after STOP */
    for (i = 0; i < 2; i++) {
        SeqPat *p;
        f32 at = 0.0f;
        boot(0); p = seq_edit_pat(0);
        for (n = 0; n < 2; n++) {
            SeqStep *st_ = seq_step_get_mut(p, 4, (uint8_t)(n * 8));
            st_->flags = n == (i ? 0 : 1) ? SQF_NOTE | SQF_SLIDE : SQF_NOTE; st_->notes[0] = n == (i ? 0 : 1) ? 73 : 25; st_->len = 1;
        }
        seq_commit_pat(0); btn(H1_BTN_PLAY);
        if (i) { go(1500); btn(H1_BTN_PLAY); go(1500); h1_button(H1_BTN_PLAY, 1); }
        else {
            go(300); p = seq_edit_pat(0); p->trk[4].mute = 1; seq_commit_pat(0); go(1900);
            p = seq_edit_pat(0); p->trk[4].mute = 0; seq_commit_pat(0);
        }
        for (n = 0; n < 4000 && at == 0.0f; n++) {
            int v;
            for (v = 0; v < NVOICE; v++) if (voices[v].stage && voices[v].gate && (voices[v].trk & 7u) == 4u && voices[v].note == 72) at = voices[v].pitch;
            if (at == 0.0f) go(1);
        }
        if (i) h1_button(H1_BTN_PLAY, 0);
        CHECK(at > 71.0f, "%s the SLIDE starts on its note (%.1f)", i ? "after STOP" : "after a mute", (double)at);
    }
    /* a full pattern says so (254-step pool: 255th step shows STEPS FULL) */
    boot(0);
    {
        SeqPat *p = seq_edit_pat(0);
        int t, s2, cnt = 0;
        for (t = 0; t < SQ_NTRK && cnt < SQ_NACTIVE; t++)
            for (s2 = (t == 4 ? 1 : 0); s2 < 32 && cnt < SQ_NACTIVE; s2++) {
                SeqStep *st_ = seq_step_get_mut(p, (uint8_t)t, (uint8_t)s2);
                if (st_) { st_->flags = SQF_NOTE; st_->notes[0] = 61; cnt++; }
            }
        seq_commit_pat(0);
    }
    key(BK[4]); go(2500); key(WK[0]);
    CHECK(!strcmp(h1_toast_now(), "STEPS FULL"), "the 255th step: '%s'", h1_toast_now());
    /* a song is written after STOP, not into what still rings, but not later than 5 s after it */
    boot(3); h1_song_io(rd, wr, buf); btn(H1_BTN_PLAY); go(300);
    btn(H1_BTN_SAVE); h1_button(H1_BTN_SAVE, 1);
    for (n = 0; n < 3400; n++) { go(1); h1_song_poll(0); }
    h1_button(H1_BTN_SAVE, 0); go(32);
    CHECK(!strcmp(h1_toast_now(), "SAVES AT STOP") && !writes, "SAVE while it plays: '%s', %d writes", h1_toast_now(), writes);
    btn(H1_BTN_PLAY); for (n = 0; n < 1000; n++) { go(1); h1_song_poll(0); }
    CHECK(!seq_playing() && !writes, "a second after STOP, with sounds ringing, nothing is written (%d)", writes);
    for (n = 0; n < 4500; n++) { go(1); h1_song_poll(0); }
    CHECK(writes, "by 5 s it is");
    /* round 2. A 303's or a SAMPLER's note that a hand holds: the pattern waits for it, on HOME and on the steps' page. In POLY
     * the pattern's other notes sound beside it, as the JUNO's do, but its own note is not taken over */
    for (i = 0; i < 6; i++) {
        const int trk = i % 3 ? 6 : 4, home = i < 3, poly = i % 3 == 2;
        int note = -1, bad = 0, back = 0, k;
        boot(3);
        {
            SeqPat *p = seq_edit_pat(3);
            if (trk == 6) { for (k = 0; k < NALGOS(MACH_DT_SMP) && dtsmp_sample_is_drum(k); k++) {} seq_track_set_inst(p, 6, MACH_DT_SMP, (uint8_t)k); p->trk[6].vmode = poly ? VMODE_POLY : VMODE_MONO; }
            for (k = 0; k < 16; k += 2) { SeqStep *st_ = seq_step_get_mut(p, (uint8_t)trk, (uint8_t)k); st_->flags = SQF_NOTE; st_->notes[0] = (uint8_t)(k & 2 ? 41 : poly ? 66 : 44); st_->len = 2; }
            seq_commit_pat(3);
        }
        btn(H1_BTN_PLAY); key(BK[trk]);
        if (home) btn(H1_BTN_HOME); else key(BK[10]);
        const int want_note = home ? 60 : 65; /* Pattern D per-track oct: T5 MOOG BASS=0 (-1 oct native), T7=0 */
        go(700); h1_key(WK[7], 1); go(40);
        for (n = 0; n < NVOICE; n++) if (voices[n].stage && voices[n].gate && (voices[n].trk & 7u) == (unsigned)trk && voices[n].note == (uint8_t)want_note) note = voices[n].note;
        for (k = 0; k < 2500; k++) {
            int mine = 0, other = 0;
            go(1);
            for (n = 0; n < NVOICE; n++) if (voices[n].stage && voices[n].gate && (voices[n].trk & 7u) == (unsigned)trk) { if (voices[n].note == note) mine++; else other++; }
            /* Sprint 13 (1C): live-jam BASS (LIVE REC OFF) uses DR_HAND 2nd voice so pattern rings beside hand! */
            bad += mine != 1 || (other && !poly && trk != 4);
        }
        CHECK(note == want_note && !bad, "T%d%s on %s: the held note %d is the hand's for 2.5 s (%d ms not)", trk + 1, poly ? " POLY" : "", home ? "HOME" : "SEQ", note, bad);
        h1_key(WK[7], 0);
        for (k = 0; k < 600; k++) { go(1); for (n = 0; n < NVOICE; n++) back |= voices[n].stage && voices[n].gate && (voices[n].trk & 7u) == (unsigned)trk && voices[n].note != note; }
        CHECK(back, "and the pattern's notes are back when it is let go");
    }
    /* a drum's pad held does not stop its pattern */
    boot(3); btn(H1_BTN_PLAY); btn(H1_BTN_HOME); key(BK[0]); h1_key(WK[0], 1); go(300);
    { uint8_t f = eng_trk_fires(0); int hits = 0, k; uint32_t sr = 0; for (k = 0; k < 2000; k++) { go(1); for (n = 0; n < NVOICE; n++) if (voices[n].stage && (voices[n].trk & 7u) == 0u && voices[n].stamp != sr) { sr = voices[n].stamp; hits++; } }
      CHECK(eng_trk_fires(0) != f && hits > 3, "the kick's pattern goes on under a held pad (%d hits)", hits); }
    h1_key(WK[0], 0);
    /* a drum struck by hand while its pattern plays: both sound on (Nick: "hitting the cymbals kills the played cymbals"); not the KICK, and
     * not when stopped; the hand has one place, whatever the track, and its next hit takes it */
    { int home, q;
      for (home = 0; home < 2; home++) for (q = 0; q < 3; q++) {
        static const uint8_t T[3] = {6, 3, 0};
        const int trk = T[q]; int k, both = 0, last = 0, two = 0; uint32_t mine = 0;
        boot(1); btn(H1_BTN_PLAY); if (home) btn(H1_BTN_HOME); else btn(H1_BTN_SEL);
        key(BK[trk]); go(1500);
        for (k = 0; k < 12; k++) {
            int pat = 0, h = 0, i2;
            uint32_t ser = 0; for (i2 = 0; i2 < NVOICE; i2++) if (voices[i2].stage && voices[i2].stage != 4 && (voices[i2].trk & 7u) == (unsigned)trk && !(voices[i2].flags2 & 2u)) { ser = voices[i2].stamp; pat = 1; }
            h1_key(WK[3], 1); go(3);
            for (i2 = 0; i2 < NVOICE; i2++) if (voices[i2].stage && (voices[i2].trk & 7u) == (unsigned)trk) { if (voices[i2].flags2 & 2u) { h++; mine = voices[i2].stamp; } else if (pat && voices[i2].stamp >= ser) both += h || 1; }
            two += h > 1; last += h; go(20); h1_key(WK[3], 0); go(170);
        }
        if (trk) CHECK(both && last == 12 && !two && mine, "T%d on %s: the pattern's hit rings on beside the hand's (%d times, %d of 12 by hand)", trk + 1, home ? "HOME" : "SEL", both, last);
        else CHECK(!last, "the KICK has one place");
        btn(H1_BTN_PLAY); go(4000); h1_key(WK[3], 1); go(3);
        for (last = k = 0; k < NVOICE; k++) last += voices[k].stage && (voices[k].flags2 & 2u);
        CHECK(!last, "stopped, a hit is the track's own"); h1_key(WK[3], 0); go(300);
      } }
    /* a punch-in, a roll, a track's and a song's key let go under GLO or FX */
    boot(3); btn(H1_BTN_PLAY); h1_button(H1_BTN_FX, 1); go(20); h1_key(WK[1], 1); go(40);
    CHECK(ui_seq_punching() == 2, "FX and W2: a punch-in");
    h1_button(H1_BTN_GLO, 1); go(20); h1_key(WK[1], 0); go(20); h1_button(H1_BTN_FX, 0); go(20); h1_button(H1_BTN_GLO, 0); go(60);
    CHECK(!ui_seq_punching(), "let go under GLO it ends (%d)", ui_seq_punching());
    h1_init(44118); go(300); h1_key(BK[9], 1); go(400); h1_button(H1_BTN_GLO, 1); go(20); h1_key(BK[9], 0); go(20); h1_button(H1_BTN_GLO, 0); go(400);
    { uint32_t sr = 0; int hits = 0, k; for (n = 0; n < NVOICE; n++) if (voices[n].stamp > sr) sr = voices[n].stamp;
      for (k = 0; k < 1000; k++) { go(1); for (n = 0; n < NVOICE; n++) if (voices[n].stamp > sr) { sr = voices[n].stamp; hits++; } }
      CHECK(sr && !hits, "BK10 let go under GLO: the roll ends (%d more hits)", hits); }
    h1_init(44118); go(300); btn(H1_BTN_SEL); key(BK[4]); h1_key(WK[1], 1); go(40); h1_button(H1_BTN_FX, 1); go(20); h1_key(WK[0], 1); go(20); h1_key(WK[1], 0); go(20);
    h1_key(WK[0], 0); go(20); h1_button(H1_BTN_FX, 0); go(600);
    for (n = 0, i = 0; i < NVOICE; i++) n += voices[i].stage && voices[i].gate;
    CHECK(!n, "W2 let go under FX on TRACKS: its note ends (%d held)", n);
    boot(3); btn(H1_BTN_SAVE); h1_key(WK[0], 1); go(250); h1_button(H1_BTN_FX, 1); go(20); h1_key(WK[1], 1); go(20); h1_key(WK[0], 0); go(20); h1_key(WK[1], 0); go(20); h1_button(H1_BTN_FX, 0);
    for (n = 0, i = 0; i < 2000; i++) { go(1); n |= !strcmp(h1_toast_now(), "UNSAVED - HOLD AGAIN") || !strcmp(h1_toast_now(), "SONG LOADED") || !strcmp(h1_toast_now(), "EMPTY SLOT"); }
    CHECK(!n, "W1 let go under FX on SONGS loads nothing (%s)", h1_toast_now());
    /* ALL RESET ends a punch-in that is held */
    h1_init(44118); go(300); h1_button(H1_BTN_FX, 1); go(20); h1_key(WK[1], 1); go(20); h1_button(H1_BTN_FX, 0); go(20);
    btn(H1_BTN_HOME); for (i = 0; i < 5; i++) btn(H1_BTN_GLO);
    CHECK(ui_seq_punching() == 2, "W2 still holds the punch-in");
    turn(H1_ENC_K1, 3); h1_button(H1_BTN_SAVE, 1); go(3300); h1_button(H1_BTN_SAVE, 0); go(50);
    CHECK(!strcmp(h1_toast_now(), "ALL RESET") && !fx_punch_active(), "ALL RESET with W2 held: '%s', punch-in %d", h1_toast_now(), fx_punch_active());
    h1_key(WK[1], 0); go(20);
    /* one JUNO: a pasted step, BK9 on a held step, and the pool's audition while it plays */
    {
        int j, k, on = 0;
        for (k = 0; sound_pool[k].inst != MACH_JUNO; k++) {}
        boot(0);
        { SeqPat *p = seq_edit_pat(0); seq_track_set_inst(p, 7, MACH_BASS, 0); seq_commit_pat(0); }
        key(BK[2]); h1_key(WK[0], 1); go(300); turn(H1_ENC_PRESET, k); borrowed(0, &j);
        CHECK(j == 1, "T3's step borrows a JUNO (%d)", j);
        btn(H1_BTN_OCTDN); h1_key(WK[0], 0); go(32); key(BK[1]); h1_key(WK[4], 1); go(300); btn(H1_BTN_OCTUP); h1_key(WK[4], 0); go(32);
        borrowed(0, &j);
        CHECK(j == 1 && seq_step_get(seq_live_pat(0), 1, 4), "pasted on T2 it comes without the JUNO (%d)", j);
        h1_key(WK[8], 1); go(300); for (n = 0, i = 0; i < SOUND_POOL_COUNT + 3; i++) { key(BK[8]); borrowed(0, &j); if (j > 1) n++; }
        h1_key(WK[8], 0); go(32);
        CHECK(!n, "BK9 on a held step passes over the JUNOs too (%d)", n);
        boot(3); btn(H1_BTN_PLAY); key(BK[5]); key(BK[8]); 
        for (i = 0; i < k; i++) h1_encoder(H1_ENC_K1, 1);
        go(200); key(BK[6]);                             /* T7, the cymbal: the first JUNO of the pool, tapped twice */
        for (i = 0; i < 2; i++) { key(WK[k & 7]); for (j = 0; j < 100; j++) { go(1); for (n = 0; n < NVOICE; n++) if (voices[n].stage && PART_INST(voices[n].part) == MACH_JUNO) on |= 1 << (voices[n].trk & 7u); } }
        CHECK(ui_seq_mode() == UISQ_POOL && on == 0x80 && strcmp(h1_toast_now(), "JUNO IS ON T8") != 0, "a JUNO of the pool on T7 while it plays: it sounds on T8 only (%02x), '%s'", on, h1_toast_now());
        CHECK(seq_live_pat(3)->trk[6].inst != MACH_JUNO, "and T7 keeps its sound");
    }
    /* stopped, the mutes are those of the pattern on the screen */
    boot(3); key(BK[7]); key(BK[10]); h1_key(WK[4], 1); go(500); h1_key(WK[4], 0); go(40);
    CHECK(!seq_playing() && seq_cur_pat() != 3 && sounding(7, 0), "never played, pattern D on the screen, the JUNO rings");
    btn(H1_BTN_SEL); solo(0); go(40);
    CHECK(seq_live_pat(3)->trk[0].solo && !sounding(7, 0), "a solo silences it (%d)", sounding(7, 0));
    /* a short mute with no step in it: no SLIDE from before it, and RUMBLE goes on */
    {
        SeqPat *p; f32 at = 0.0f; double was, now;
        boot(0); p = seq_edit_pat(0);
        for (n = 0; n < 2; n++) { SeqStep *st_ = seq_step_get_mut(p, 4, (uint8_t)(n * 8)); st_->flags = n ? SQF_NOTE | SQF_SLIDE : SQF_NOTE; st_->notes[0] = n ? 73 : 37; st_->len = 1; }
        seq_commit_pat(0); btn(H1_BTN_PLAY); go(250);
        p = seq_edit_pat(0); p->trk[4].mute = 1; seq_commit_pat(0); go(250); p = seq_edit_pat(0); p->trk[4].mute = 0; seq_commit_pat(0);
        for (n = 0; n < 1500 && at == 0.0f; n++) { int v; for (v = 0; v < NVOICE; v++) if (voices[v].stage && voices[v].gate && (voices[v].trk & 7u) == 4u && voices[v].note == 72) at = voices[v].pitch; if (at == 0.0f) go(1); }
        CHECK(at > 71.0f, "after a short mute the SLIDE starts on its note (%.1f)", (double)at);
        for (i = 0, was = now = 0.0; i < 2; i++) {
            SeqChain *c;
            boot(0); c = seq_chain_work(); c->rumble = 100; c->rumble_tail = 100; seq_chain_commit();
            p = seq_edit_pat(0); { SeqStep *st_ = seq_step_get_mut(p, 0, 0); st_->flags = SQF_NOTE; st_->notes[0] = 61; } seq_commit_pat(0);
            btn(H1_BTN_PLAY); go(700);
            if (i) { p = seq_edit_pat(0); p->trk[0].mute = 1; seq_commit_pat(0); }
            go(25);
            if (i) { p = seq_edit_pat(0); p->trk[0].mute = 0; seq_commit_pat(0); }
            go(100); if (i) now = go(400); else was = go(400);
        }
        CHECK(was > -110.0 && now > was - 6.0, "RUMBLE goes on after a mute of 25 ms (%.1f, without it %.1f)", now, was);
    }
    /* 1-tap LIVE REC stays active across HOME, and ends cleanly with STOP or 2nd REC tap */
    for (i = 0; i < 2; i++) {
        boot(3); btn(H1_BTN_REC); btn(H1_BTN_PLAY); go(300);
        CHECK(ui_seq_rec() == 2, "1-tap REC + PLAY: LIVE REC (%d)", ui_seq_rec());
        if (i) { btn(H1_BTN_HOME); CHECK(ui_seq_rec() == 2, "HOME keeps LIVE REC active"); btn(H1_BTN_REC); btn(H1_BTN_SEQ); }
        else   { btn(H1_BTN_PLAY); btn(H1_BTN_PLAY); }
        n = seq_live_pat(3)->step_used; key(BK[4]); go(100);
        CHECK(seq_playing() && !ui_seq_rec() && seq_live_pat(3)->step_used == n, "after %s BK5 picks T5 and writes nothing (%d, was %d)", i ? "REC OFF" : "STOP", seq_live_pat(3)->step_used, n);
    }
    /* with nothing sounding a song is written at once */
    boot(3); h1_song_io(rd, wr, buf); writes = 0; btn(H1_BTN_SAVE); h1_button(H1_BTN_SAVE, 1); go(3100); h1_button(H1_BTN_SAVE, 0); h1_song_poll(1);
    CHECK(writes, "in silence SAVE writes at once (%d)", writes);
    printf("v08_hands: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
