/* BOB-OS V08 Stage 2A: 8-Channel USB/USB-Host MIDI Out Comprehensive Gate (12 tests) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"

#define MAX_LOG 8192
typedef struct {
    uint8_t  st, d1, d2;
    uint32_t frame;
} MidiEv;

static MidiEv   mlog[MAX_LOG];
static uint32_t mlog_n;
static uint32_t cur_frame;
static int      open_notes[16][128];
static int      fails, checks;

#define CHK(cond, msg) do { \
    checks++; \
    if (!(cond)) { fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); fails++; } \
} while (0)

static void log_reset(void)
{
    mlog_n = 0u;
    cur_frame = 0u;
    memset(open_notes, 0, sizeof open_notes);
}

static void midi_cb(uint8_t status, uint8_t d1, uint8_t d2)
{
    if (mlog_n < MAX_LOG) {
        mlog[mlog_n].st = status;
        mlog[mlog_n].d1 = d1;
        mlog[mlog_n].d2 = d2;
        mlog[mlog_n].frame = cur_frame;
        mlog_n++;
    }
    if ((status & 0xF0u) == 0x90u && d2 > 0u && d1 < 128u)
        open_notes[status & 15u][d1]++;
    else if (((status & 0xF0u) == 0x80u || ((status & 0xF0u) == 0x90u && d2 == 0u)) && d1 < 128u)
        open_notes[status & 15u][d1]--;
}

static int stuck_count(void)
{
    int c, n, bad = 0;
    for (c = 0; c < 16; c++)
        for (n = 0; n < 128; n++)
            if (open_notes[c][n] != 0) bad++;
    return bad;
}

static int32_t abuf[128 * 2];
static void render_ms(uint32_t ms)
{
    uint32_t frames = (ms * 44100u) / 1000u;
    while (frames > 0u) {
        uint32_t n = frames < 32u ? frames : 32u;
        h1_render(abuf, n);
        cur_frame += n;
        frames -= n;
    }
}

static uint32_t ui_ms;
static void tap_btn(int btn)
{
    h1_button(btn, 1); ui_ms += 40; h1_frame(ui_ms);
    h1_button(btn, 0); ui_ms += 40; h1_frame(ui_ms);
}

static void reset_boot(void)
{
    ui_ms = 0;
    h1_init(44100);
    h1_midi_out(midi_cb);
    h1_frame(ui_ms);
    log_reset();
}

static int count_ev(uint8_t status, int d1_filter)
{
    uint32_t i;
    int c = 0;
    for (i = 0; i < mlog_n; i++)
        if (mlog[i].st == status && (d1_filter < 0 || mlog[i].d1 == (uint8_t)d1_filter)) c++;
    return c;
}

/* Mock flash store for Song v24 persistence test */
static uint8_t mock_objs[SQ_STORE_OBJS][SQ_PART_MAX];
static int     mock_lens[SQ_STORE_OBJS];
static uint8_t song_io_buf[3840];
static int mock_rd(uint32_t o, void *dst, uint32_t max)
{
    if (o >= SQ_STORE_OBJS || mock_lens[o] <= 0 || (uint32_t)mock_lens[o] > max) return -1;
    memcpy(dst, mock_objs[o], (size_t)mock_lens[o]);
    return mock_lens[o];
}
static int mock_wr(uint32_t o, const void *src, uint32_t len)
{
    if (o >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(mock_objs[o], src, len);
    mock_lens[o] = (int)len;
    return 0;
}

static int ble_cb_last = -1, ble_cb_cnt = 0;
static void mock_ble_ctrl(int on) { ble_cb_last = on; ble_cb_cnt++; }

int main(void)
{
    /* 1. Defaults: T1..T8 -> Ch 1..8, INT; playing Pattern B emits 0 MIDI out messages */
    reset_boot();
    {
        const SeqChain *ch = seq_chain_live();
        int t;
        for (t = 0; t < SQ_NTRK; t++) {
            CHK(MIDI_CFG_CH(ch->midi_cfg[t]) == (uint8_t)(t + 1), "default ch = t+1");
            CHK(MIDI_CFG_MODE(ch->midi_cfg[t]) == MIDI_TRK_INT, "default route = INT");
        }
        CHK(ch->midi_g[0] == 0u, "default clk=OFF cc=OFF");
        seq_chain_work()->start_pat = 1u;
        seq_chain_commit();
        seq_play(1);
        render_ms(600);
        seq_play(0);
        render_ms(20);
        CHK(mlog_n == 0u, "INT tracks emit 0 MIDI out");
    }

    /* 2. EXT skips internal voice allocation while emitting exact channel Note-On/Off */
    reset_boot();
    {
        SeqChain *cw = seq_chain_work();
        int t5_internal = 0, step_i;
        cw->start_pat = 1u;
        cw->midi_cfg[4] = MIDI_CFG_PACK(5u, MIDI_TRK_EXT);  /* T5 -> Ch 5 EXT */
        cw->midi_cfg[7] = MIDI_CFG_PACK(11u, MIDI_TRK_EXT); /* T8 -> Ch 11 EXT */
        seq_chain_commit();
        seq_play(1);
        for (step_i = 0; step_i < 40; step_i++) {
            int vi;
            render_ms(25);
            for (vi = 0; vi < NVOICE; vi++)
                if (voices[vi].stage && ((voices[vi].trk & 7u) == 4u || (voices[vi].trk & 7u) == 7u))
                    t5_internal++;
        }
        seq_play(0);
        render_ms(30);
        CHK(t5_internal == 0, "EXT tracks allocate 0 internal voices");
        CHK(count_ev(0x94u, -1) >= 4, "T5 EXT emits Note-On on Ch 5");
        CHK(count_ev(0x84u, -1) == count_ev(0x94u, -1), "T5 EXT balanced Note-Offs");
        CHK(count_ev(0x9Au, -1) >= 2, "T8 EXT emits Note-On on Ch 11");
        CHK(stuck_count() == 0, "zero stuck notes after EXT stop");
    }

    /* 3. BOTH plays internal voices AND emits external MIDI out */
    reset_boot();
    {
        SeqChain *cw = seq_chain_work();
        int t8_internal = 0, s;
        cw->start_pat = 1u;
        cw->midi_cfg[7] = MIDI_CFG_PACK(12u, MIDI_TRK_BOTH);
        seq_chain_commit();
        seq_play(1);
        for (s = 0; s < 30; s++) {
            int vi;
            render_ms(25);
            for (vi = 0; vi < NVOICE; vi++)
                if (voices[vi].stage && (voices[vi].trk & 7u) == 7u) t8_internal++;
        }
        seq_play(0);
        render_ms(30);
        CHK(t8_internal > 0, "BOTH allocates internal voices");
        CHK(count_ev(0x9Bu, -1) >= 2, "BOTH emits MIDI Note-On on Ch 12");
        CHK(stuck_count() == 0, "zero stuck notes after BOTH stop");
    }

    /* 4. Polyphonic 3-note chord on TRK_OWN track (T1 KICK) in EXT mode */
    reset_boot();
    {
        SeqPat *ep = seq_edit_pat(0);
        SeqStep *stp = seq_step_get_mut(ep, 0, 0);
        stp->flags = SQF_NOTE;
        stp->notes[0] = 61; stp->notes[1] = 65; stp->notes[2] = 68; stp->notes[3] = 0;
        stp->vel = 110; stp->len = 4;
        seq_commit_pat(0);
        seq_chain_work()->midi_cfg[0] = MIDI_CFG_PACK(10u, MIDI_TRK_EXT);
        seq_chain_commit();
        seq_play(1);
        render_ms(250);
        seq_play(0);
        render_ms(20);
        CHK(count_ev(0x99u, 60) >= 1 && count_ev(0x99u, 64) >= 1 && count_ev(0x99u, 67) >= 1,
            "TRK_OWN EXT emits all 3 chord notes on Ch 10");
        CHK(stuck_count() == 0, "poly chord balanced Note-Offs");
    }

    /* 5. Mono SQF_SLIDE overlap (new Note-On arrives BEFORE old Note-Off) */
    reset_boot();
    {
        SeqPat *ep = seq_edit_pat(0);
        SeqStep *s0 = seq_step_get_mut(ep, 4, 0);
        SeqStep *s1 = seq_step_get_mut(ep, 4, 1);
        uint32_t i;
        int on67 = -1, off60 = -1;
        s0->flags = SQF_NOTE; s0->notes[0] = 61; s0->vel = 100; s0->len = 4;
        s1->flags = SQF_NOTE | SQF_SLIDE; s1->notes[0] = 68; s1->vel = 100; s1->len = 4;
        seq_commit_pat(0);
        seq_chain_work()->midi_cfg[4] = MIDI_CFG_PACK(5u, MIDI_TRK_EXT);
        seq_chain_commit();
        seq_play(1);
        render_ms(320);
        seq_play(0);
        render_ms(20);
        for (i = 0; i < mlog_n; i++) {
            if (on67 < 0 && mlog[i].st == 0x94u && mlog[i].d1 == 67u) on67 = (int)i;
            if (off60 < 0 && mlog[i].st == 0x84u && mlog[i].d1 == 60u) off60 = (int)i;
        }
        CHK(on67 >= 0 && off60 >= 0 && on67 < off60, "mono SQF_SLIDE overlaps Note-On before old Note-Off");
        CHK(stuck_count() == 0, "zero stuck notes after mono slide");
    }

    /* 6. Retrig articulation (1/32 count=4 emits 4 separated Note-On/Off pairs) */
    reset_boot();
    {
        SeqPat *ep = seq_edit_pat(0);
        SeqStep *s0 = seq_step_get_mut(ep, 1, 0);
        uint32_t i;
        int ons = 0, offs_between = 0, last_on = 0;
        s0->flags = SQF_NOTE; s0->notes[0] = 61; s0->vel = 120; s0->len = 4;
        seq_lock_set(ep, 1, 0, SQLP_RETRIG, (uint8_t)(4u | (3u << 3))); /* rate=4 (1/32), cnt=4 */
        seq_commit_pat(0);
        seq_chain_work()->midi_cfg[1] = MIDI_CFG_PACK(2u, MIDI_TRK_EXT);
        seq_chain_commit();
        seq_play(1);
        render_ms(320);
        seq_play(0);
        render_ms(20);
        for (i = 0; i < mlog_n; i++) {
            if (mlog[i].st == 0x91u && mlog[i].d1 == 60u) { ons++; last_on = 1; }
            else if (mlog[i].st == 0x81u && mlog[i].d1 == 60u && last_on) { offs_between++; last_on = 0; }
        }
        CHK(ons == 4 && offs_between == 4, "1/32 retrig count=4 emits 4 articulated Note-On/Off pairs");
        CHK(stuck_count() == 0, "zero stuck notes after retrig");
    }

    /* 7. Clock Out SEND (0xFA -> 24x 0xF8/qtr -> 0xFC) & CONT (0xFB after pause, 0xFA after reset) */
    reset_boot();
    {
        SeqPat *ep = seq_edit_pat(0);
        SeqStep *s0 = seq_step_get_mut(ep, 0, 0);
        int idx_fa = -1, idx_f8 = -1, idx_on = -1;
        uint32_t i;
        s0->flags = SQF_NOTE; s0->notes[0] = 37; s0->vel = 120; s0->len = 4;
        seq_commit_pat(0);
        seq_chain_work()->midi_cfg[0] = MIDI_CFG_PACK(1u, MIDI_TRK_EXT);
        seq_chain_work()->midi_g[0] = MIDI_CLK_SEND;
        seq_chain_commit();
        seq_play(1);
        render_ms(500); /* 1 beat at 120 BPM = 24 clocks */
        seq_play(0);
        render_ms(20);
        for (i = 0; i < mlog_n; i++) {
            if (idx_fa < 0 && mlog[i].st == 0xFAu) idx_fa = (int)i;
            if (idx_f8 < 0 && mlog[i].st == 0xF8u) idx_f8 = (int)i;
            if (idx_on < 0 && mlog[i].st == 0x90u) idx_on = (int)i;
        }
        CHK(idx_fa >= 0 && idx_f8 > idx_fa && idx_on > idx_f8, "strict order: 0xFA -> 0xF8 -> Beat-1 Note-On");
        CHK(count_ev(0xF8u, -1) >= 23 && count_ev(0xF8u, -1) <= 25, "exact 24 PPQN clock rate at 120 BPM");
        CHK(count_ev(0xFCu, -1) == 1, "STOP emits 0xFC");

        /* Switch to CONT -> resume emits 0xFB */
        log_reset();
        seq_chain_work()->midi_g[0] = MIDI_CLK_CONT;
        seq_chain_commit();
        seq_play(1);
        render_ms(40);
        seq_play(0);
        render_ms(20);
        CHK(count_ev(0xFBu, -1) == 1 && count_ev(0xFAu, -1) == 0, "CONT after stop emits 0xFB CONTINUE");

        /* After eng_midi_reset_paused(), next start emits 0xFA */
        log_reset();
        eng_midi_reset_paused();
        render_ms(5);
        seq_play(1);
        render_ms(40);
        seq_play(0);
        render_ms(20);
        CHK(count_ev(0xFAu, -1) == 1 && count_ev(0xFBu, -1) == 0, "CONT after reset emits 0xFA START");
    }

    /* 8. CC KNOB hand turn + CC PLK step locks & snap-back with deduplication */
    reset_boot();
    {
        SeqPat *ep = seq_edit_pat(0);
        SeqStep *s0 = seq_step_get_mut(ep, 4, 0);
        SeqStep *s1 = seq_step_get_mut(ep, 4, 1);
        SeqStep *s2 = seq_step_get_mut(ep, 4, 2);
        ep->trk[4].strip.flt[0] = 40u;
        s0->flags = SQF_NOTE; s0->notes[0] = 49; s0->vel = 100; s0->len = 2;
        s1->flags = SQF_NOTE; s1->notes[0] = 49; s1->vel = 100; s1->len = 2;
        s2->flags = SQF_NOTE; s2->notes[0] = 49; s2->vel = 100; s2->len = 2;
        seq_lock_set(ep, 4, 0, SQLP_CUTOFF, 90u);
        seq_commit_pat(0);

        seq_chain_work()->midi_cfg[4] = MIDI_CFG_PACK(5u, MIDI_TRK_EXT);
        seq_chain_work()->midi_g[0] = (uint8_t)(MIDI_CC_KNOB << 2);
        seq_chain_commit();
        st.active_trk = 4;
        h1_encoder(H1_ENC_K1, 1);
        render_ms(5);
        CHK(count_ev(0xB4u, 20) == 1, "MIDI_CC_KNOB emits CC 20 on active EXT track");

        log_reset();
        seq_chain_work()->midi_g[0] = (uint8_t)(MIDI_CC_PLK << 2);
        seq_chain_commit();
        seq_play(1);
        render_ms(420); /* steps 0, 1, 2 at 120 BPM (125 ms/step) */
        seq_play(0);
        render_ms(20);
        /* Step 0 locks cutoff 90 (->114), Step 1 snaps back to 40 (->51), Step 2 deduped -> exactly 2 CC 74 msgs! */
        CHK(count_ev(0xB4u, 74) == 2, "MIDI_CC_PLK emits lock CC 74 + single snap-back (deduped on step 2)");
        CHK(stuck_count() == 0, "zero stuck notes after CC PLK");
    }

    /* 9. PG_MIDI UI: GLO x3 -> OUT view, BK5 track select, K1..K4 edit, W1 test note, flush on CH change, ALGO -> IN */
    reset_boot();
    {
        const char *nm = 0, *tx = 0;
        tap_btn(H1_BTN_GLO); /* SYS */
        tap_btn(H1_BTN_GLO); /* PLAY */
        tap_btn(H1_BTN_GLO); /* MIDI */
        CHK(h1_page() == PG_MIDI, "GLO x3 opens PG_MIDI");
        h1_control(H1_ENC_ALGO, 0, 0, &nm, &tx);
        CHK(tx && strcmp(tx, "OUT") == 0, "PG_MIDI defaults to OUT sub-view");
        /* Select T5 via BK5 (key 10 = D#4) */
        h1_key(10, 1); ui_ms += 20; h1_frame(ui_ms);
        h1_key(10, 0); ui_ms += 20; h1_frame(ui_ms);
        CHK(st.active_trk == 4u, "BK5 selects T5 on PG_MIDI");
        /* Set K1 CH -> 9 (from 5: +4), K2 ROUTE -> EXT (+1) */
        h1_encoder(H1_ENC_K1, 4);
        h1_encoder(H1_ENC_K2, 1);
        ui_ms += 20; h1_frame(ui_ms);
        CHK(MIDI_CFG_CH(seq_chain_live()->midi_cfg[4]) == 9u &&
            MIDI_CFG_MODE(seq_chain_live()->midi_cfg[4]) == MIDI_TRK_EXT, "PG_MIDI K1/K2 set T5 Ch 9 EXT");
        /* Hold W1 (key 0) -> Note-On on Ch 9 (0x98), change CH -> 10 -> flushes Note-Off on Ch 9 immediately! */
        h1_key(0, 1); render_ms(10);
        CHK(count_ev(0x98u, -1) == 1 && eng_active_voices() == 0, "W1 on PG_MIDI plays live note on Ch 9 with 0 internal voices");
        h1_encoder(H1_ENC_K1, 1); render_ms(10);
        CHK(count_ev(0x88u, -1) == 1, "changing CH while key held flushes Note-Off on old channel");
        h1_key(0, 0); render_ms(10);
        CHK(stuck_count() == 0, "zero stuck notes after CH change mid-note");
        /* Toggle ALGO -> IN view */
        h1_encoder(H1_ENC_ALGO, 1);
        h1_control(H1_ENC_ALGO, 0, 0, &nm, &tx);
        CHK(tx && strcmp(tx, "IN") == 0, "ALGO CW switches PG_MIDI to IN view");
        h1_encoder(H1_ENC_ALGO, -1);
        h1_control(H1_ENC_ALGO, 0, 0, &nm, &tx);
        CHK(tx && strcmp(tx, "OUT") == 0, "ALGO CCW switches PG_MIDI back to OUT view");
    }

    /* 10. T1=EXT still triggers internal PUMP sidechain on T8 */
    reset_boot();
    {
        SeqPat *ep = seq_edit_pat(0);
        SeqStep *k0 = seq_step_get_mut(ep, 0, 0);
        SeqStep *p0 = seq_step_get_mut(ep, 7, 0);
        SeqChain *cw = seq_chain_work();
        f32 min_gr = 1.0f;
        int i;
        k0->flags = SQF_NOTE; k0->notes[0] = 37; k0->vel = 127; k0->len = 4;
        p0->flags = SQF_NOTE; p0->notes[0] = 61; p0->vel = 110; p0->len = 16;
        seq_commit_pat(0);
        cw->midi_cfg[0] = MIDI_CFG_PACK(10u, MIDI_TRK_EXT);
        cw->sc[0] = 100u; cw->sc[1] = PUMP_KICK; cw->sc[2] = 60u; cw->sc[3] = 1u;
        seq_chain_commit();
        seq_play(1);
        for (i = 0; i < 20; i++) {
            f32 gr;
            render_ms(10);
            gr = eng_sc_gr();
            if (gr < min_gr) min_gr = gr;
        }
        seq_play(0);
        render_ms(20);
        CHK(count_ev(0x99u, 36) >= 1, "T1 EXT emits kick MIDI on Ch 10");
        CHK(min_gr < 0.70f, "T1 EXT still pumps internal sidechain (sc_gr < 0.70)");
        CHK(stuck_count() == 0, "zero stuck notes after PUMP test");
    }

    /* 11. SEQ CHRM (EV_SQ_ON/OFF) & POOL audition (EV_POOL_AUD) respect EXT routing */
    reset_boot();
    {
        seq_chain_work()->midi_cfg[4] = MIDI_CFG_PACK(6u, MIDI_TRK_EXT);
        seq_chain_commit();
        eng_post_sq(1, PART(MACH_BASS, 0), 4, 48, 115);
        render_ms(15);
        CHK(count_ev(0x95u, 48) == 1 && eng_active_voices() == 0, "EV_SQ_ON EXT emits Ch 6, 0 internal voices");
        eng_post_sq(0, PART(MACH_BASS, 0), 4, 48, 0);
        render_ms(15);
        CHK(count_ev(0x85u, 48) == 1, "EV_SQ_OFF EXT emits Ch 6 Note-Off");

        log_reset();
        eng_audition_pool(4, 0);
        render_ms(20);
        CHK(count_ev(0x95u, 60) == 1 && eng_active_voices() == 0, "EV_POOL_AUD EXT emits Ch 6 Note-On, 0 internal voices");
        render_ms(330);
        CHK(count_ev(0x85u, 60) == 1 && stuck_count() == 0, "EV_POOL_AUD EXT auto-releases after 300 ms");
    }

    /* 12. Song v24 persistence + H1State reboot without Song + OV_MIDI_NEW override */
    reset_boot();
    {
        uint8_t saved_state[sizeof(H1State)];
        uint32_t sz = 0;
        const void *sp;
        memset(mock_lens, 0, sizeof mock_lens);
        h1_song_io(mock_rd, mock_wr, song_io_buf);

        /* Save Song v24 with T3=Ch 14 EXT, CLK=SEND, CC=PLK */
        seq_chain_work()->midi_cfg[2] = MIDI_CFG_PACK(14u, MIDI_TRK_EXT);
        seq_chain_work()->midi_g[0] = (uint8_t)(MIDI_CLK_SEND | (MIDI_CC_PLK << 2));
        seq_chain_commit();
        CHK(seq_song_save(0) == 0, "Song v24 saves cleanly");

        /* Reboot and load Song v24 */
        reset_boot();
        h1_song_io(mock_rd, mock_wr, song_io_buf);
        CHK(seq_song_load(0) == 0, "Song v24 loads cleanly");
        CHK(MIDI_CFG_CH(seq_chain_live()->midi_cfg[2]) == 14u &&
            MIDI_CFG_MODE(seq_chain_live()->midi_cfg[2]) == MIDI_TRK_EXT &&
            seq_chain_live()->midi_g[0] == (uint8_t)(MIDI_CLK_SEND | (MIDI_CC_PLK << 2)),
            "Song v24 preserves midi_cfg & midi_g");

        /* Edit PG_MIDI WITHOUT saving Song -> snapshot H1State -> reboot -> boot Song -> OV_MIDI_NEW wins! */
        tap_btn(H1_BTN_GLO); tap_btn(H1_BTN_GLO); tap_btn(H1_BTN_GLO);
        st.active_trk = 2u;
        h1_encoder(H1_ENC_K1, 1); /* Ch 14 -> 15 */
        sp = h1_state(&sz);
        CHK(sz == sizeof(H1State), "H1State size matches");
        memcpy(saved_state, sp, sz);

        reset_boot();
        h1_song_io(mock_rd, mock_wr, song_io_buf);
        CHK(h1_state_load(saved_state, sz) == 0, "H1State v23 loads cleanly");
        CHK(MIDI_CFG_CH(seq_chain_live()->midi_cfg[2]) == 15u, "standalone H1State reboot preserves PG_MIDI");
        h1_song_boot();
        CHK(MIDI_CFG_CH(seq_chain_live()->midi_cfg[2]) == 15u, "OV_MIDI_NEW preserves newer PG_MIDI over older Song");
    }

    /* 13. Phase 2A BLE MIDI UI (BT sub-view), live toggle callback, PORTS mask, and boot persistence */
    reset_boot();
    {
        uint8_t saved_state[sizeof(H1State)];
        uint32_t sz = 0;
        const void *sp;
        const char *nm = 0, *tx = 0;
        ble_cb_last = -1; ble_cb_cnt = 0;
        h1_ble_ctrl(mock_ble_ctrl);
        CHK(h1_midi_ble_boot() == 0, "BLE defaults OFF at first boot");
        CHK(h1_midi_out_ports() == (MIDI_PORT_USB | MIDI_PORT_BLE), "default MIDI OUT ports = USB+BT");

        /* Navigate GLO x3 -> PG_MIDI, ALGO x2 -> BT sub-view */
        tap_btn(H1_BTN_GLO); tap_btn(H1_BTN_GLO); tap_btn(H1_BTN_GLO);
        h1_encoder(H1_ENC_ALGO, 1); /* OUT -> IN */
        h1_encoder(H1_ENC_ALGO, 1); /* IN -> BT */
        h1_control(H1_ENC_ALGO, 0, 0, &nm, &tx);
        CHK(tx && strcmp(tx, "BT") == 0, "ALGO x2 enters PG_MIDI BT sub-view");

        /* K1 turns BLE ON -> invokes callback + sets h1_midi_ble_boot() */
        h1_encoder(H1_ENC_K1, 1);
        CHK(ble_cb_cnt == 1 && ble_cb_last == 1, "K1 BLE ON fires h1_ble_ctrl(1)");
        CHK(h1_midi_ble_boot() == 1, "BLE ON sets persistent MIDI_BLE_BOOT flag");

        /* K2 cycles PORTS: USB+BT (0) -> USB (1) -> BT (2) */
        h1_encoder(H1_ENC_K2, 1);
        CHK(h1_midi_out_ports() == MIDI_PORT_USB, "PORTS=USB masks out BLE");
        h1_encoder(H1_ENC_K2, 1);
        CHK(h1_midi_out_ports() == MIDI_PORT_BLE, "PORTS=BT masks out USB");

        /* Render BT view with status + passkey to exercise OLED draw paths cleanly */
        h1_ble_status(2u, 0u, -1);
        h1_frame(100u);
        h1_ble_status(2u, 1u, 482910);
        h1_frame(120u);

        /* Snapshot H1State -> reboot -> confirm BLE boot & PORTS persist! */
        sp = h1_state(&sz);
        memcpy(saved_state, sp, sz);
        reset_boot();
        CHK(h1_state_load(saved_state, sz) == 0, "H1State with BLE settings loads cleanly");
        CHK(h1_midi_ble_boot() == 1, "MIDI_BLE_BOOT persists across reboot");
        CHK(h1_midi_out_ports() == MIDI_PORT_BLE, "PORTS=BT persists across reboot");
    }

    printf("v08_midi8: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
