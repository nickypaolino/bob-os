/* Phase 1 verification: MULTI Ch 1-8 + Auto-Ch 16, SHRUB 35..59 GM Drum IN/OUT LUT + Hat choke,
 * sustain(0) zero-echo fix, CC 16-19 Macros, Program Change, Aftertouch, and MIDI Clock RX/TX. */
#include <stdio.h>
#include <string.h>
#include "internal.h"
#include "seq.h"

static int fail;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL: %s\n", msg); fail++; } \
} while (0)

static void go(int n)
{
    int32_t buf[64];
    while (n > 0) {
        int k = n > 32 ? 32 : n;
        h1_render(buf, k);
        n -= k;
    }
}

static uint8_t tx_st[64], tx_d1[64], tx_d2[64];
static int tx_n;
static void tx_cap(uint8_t s, uint8_t d1, uint8_t d2)
{
    if (tx_n < 64) {
        tx_st[tx_n] = s;
        tx_d1[tx_n] = d1;
        tx_d2[tx_n] = d2;
        tx_n++;
    }
}
static void tx_clear(void) { tx_n = 0; }

static int has_voice(int trk1, int note)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && voices[i].note == (uint8_t)note &&
            (!trk1 || sq_voice[i].trk == (uint8_t)trk1))
            return i;
    return -1;
}

int main(void)
{
    int i;

    /* 1. MULTI mode: Ch 1..8 target independent tracks + Auto-Ch 16 plays active track */
    h1_init(44100);
    h1_midi_out(tx_cap);
    go(64);
    opt[OPT_MIDI_MODE] = 1;
    opt[OPT_AUTO_CH] = 16;
    opt_pack();
    tx_clear();
    h1_midi(0x90, 60, 100); /* Ch 1 -> Track 1 (active) */
    h1_midi(0x91, 64, 110); /* Ch 2 -> Track 2 */
    h1_midi(0x9F, 67, 120); /* Ch 16 (Auto-Ch) -> active Track 1 */
    go(128);
    CHECK(has_voice(1, 60) >= 0, "MULTI Ch 1 sounds on Track 1");
    CHECK(has_voice(2, 64) >= 0, "MULTI Ch 2 sounds independently on Track 2");
    CHECK(has_voice(1, 67) >= 0, "MULTI Auto-Ch 16 sounds on active Track 1");
    CHECK(tx_n == 0, "MULTI MIDI IN never echoes notes back out");
    h1_midi(0x81, 64, 0);
    go(128);
    CHECK(has_voice(2, 64) < 0 && has_voice(1, 60) >= 0, "MULTI Ch 2 Note-Off releases only Track 2");
    h1_midi(0x80, 60, 0);
    h1_midi(0x8F, 67, 0);
    go(256);

    /* 2. SHRUB 35..59 GM Drum IN/OUT LUT + oct==0 + Closed Hat (42/44) chokes Open Hat (46) */
    h1_init(44100);
    h1_midi_out(tx_cap);
    go(64);
    h1_control_set(H1_ENC_PRESET, 6); /* BONK on Track 1 */
    go(64);
    opt[OPT_MIDI_MODE] = 1;
    opt[OPT_MAP] = 1;
    opt_pack();
    h1_midi(0x90, 36, 120); /* GM Kick -> 60 */
    h1_midi(0x90, 38, 110); /* GM Snare -> 62 */
    h1_midi(0x90, 46, 100); /* GM Open Hat -> 70 */
    go(64);
    CHECK(has_voice(0, 60) >= 0, "GM Kick (36) translates to BONK note 60 (oct == 0)");
    CHECK(has_voice(0, 62) >= 0, "GM Snare (38) translates to BONK note 62");
    CHECK(has_voice(0, 70) >= 0, "GM Open Hat (46) translates to BONK note 70");
    h1_midi(0x90, 42, 110); /* GM Closed Hat -> 66, chokes Open Hat 70! */
    go(64);
    CHECK(has_voice(0, 66) >= 0 && has_voice(0, 70) < 0, "GM Closed Hat (42) chokes Open Hat (46 -> 70)");
    /* GM Drum TX symmetry: panel key 7 (C4 = 60 = BONK Kick) -> GM Kick (36) out */
    tx_clear();
    h1_key(7, 1); /* BONK Kick (note 60) */
    go(64);
    CHECK(tx_n > 0 && (tx_st[0] & 0xF0u) == 0x90u && tx_d1[0] == 36u, "GM Drum TX outputs standard MPC/GM Kick (36)");
    h1_key(7, 0);
    go(64);

    /* 3. sustain(0) zero-echo bug fix for MIDI-originated notes */
    h1_init(44100);
    h1_midi_out(tx_cap);
    go(64);
    opt[OPT_PEDAL] = 1;
    opt_pack();
    tx_clear();
    h1_midi(0xB0, 64, 127); /* Sustain DOWN */
    h1_midi(0x90, 60, 100); /* MIDI Note ON */
    go(64);
    h1_midi(0x80, 60, 0);   /* MIDI Note OFF while sustained */
    go(64);
    h1_midi(0xB0, 64, 0);   /* Sustain UP -> must NOT echo Note-Off! */
    go(128);
    CHECK(tx_n == 0, "sustain(0) never echoes Note-Off for MIDI-originated notes");

    /* 4. Program Change (0xCn) + CC 16-19 Macros + Aftertouch (0xDn) */
    h1_init(44100);
    go(64);
    opt[OPT_MIDI_MODE] = 1;
    opt[OPT_MACRO] = 1; /* MIX macros: CC16=drive, CC17=filt, CC18=glue, CC19=width */
    opt_pack();
    h1_midi(0xC1, 7, 0); /* Ch 2 PC 7 -> Track 2 = URCHIN (inst 7) */
    h1_midi(0xB1, 16, 127); /* Ch 2 CC 16 -> Track 2 Drive = 100 */
    h1_midi(0xB0, 18, 64);  /* CC 18 -> Master Glue ~50 */
    h1_midi(0xD0, 100, 0);  /* Channel Aftertouch */
    go(64);
    CHECK(PART_INST(sq_track_part(1)) == 7, "Program Change sets Track 2 instrument to URCHIN (7)");
    {
        uint8_t drv = 0, flt = 0, glue = 0, wid = 0;
        eng_trk_fx_get(1, &drv, &flt);
        eng_master_fx_get(&glue, &wid);
        CHECK(drv == 100, "CC 16 MIX macro sets Track 2 Drive to 100");
        CHECK(glue >= 49 && glue <= 51, "CC 18 MIX macro sets Master Glue to ~50");
    }

    /* 5. MIDI Clock RX (0xFA/0xF8/0xFC) & Master TX (OPT_CLK = 2 INT+TX) */
    h1_init(44100);
    h1_midi_out(tx_cap);
    go(64);
    opt[OPT_CLK] = 2; /* INT+TX */
    opt_pack();
    tx_clear();
    eng_post(EV_PLAY, 0);
    go(2048); /* ~46 ms > 22.3 ms per 24-PPQN pulse at 112 BPM */
    {
        int saw_fa = 0, saw_f8 = 0, saw_fc = 0;
        for (i = 0; i < tx_n; i++) {
            if (tx_st[i] == 0xFAu) saw_fa = 1;
            if (tx_st[i] == 0xF8u) saw_f8 = 1;
        }
        eng_post(EV_PLAY, 0);
        go(128);
        for (i = 0; i < tx_n; i++)
            if (tx_st[i] == 0xFCu) saw_fc = 1;
        CHECK(saw_fa && saw_f8 && saw_fc, "OPT_CLK=INT+TX emits Start (0xFA), Clock (0xF8), and Stop (0xFC)");
    }
    /* EXT Clock RX starts and stops sequencer */
    opt[OPT_CLK] = 1; /* EXT */
    opt_pack();
    h1_midi_clock(0xFAu, 1000u);
    go(64);
    CHECK(sq_playing() == 1, "EXT MIDI Start (0xFA) starts sequencer");
    h1_midi_clock(0xFCu, 2000u);
    go(64);
    CHECK(sq_playing() == 0, "EXT MIDI Stop (0xFC) stops sequencer");

    if (fail) {
        printf("midi2: %d FAIL\n", fail);
        return 1;
    }
    printf("midi2: OK\n");
    return 0;
}
