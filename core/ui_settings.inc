/* h1 - Unified 5-Tab Settings Hub Overlay (Mock C: Studio MIDI Routing Matrix + Voice Allocation Canvas).
 * Opened/closed from anywhere via EDIT + GLO (leaving NPAGE == 11 and tests/v031.c untouched).
 * Included by ui.c right after ui_welcome.inc. */

static int set_open;
static int set_tab;                               /* 0=I/O, 1=STUDIO, 2=DSP, 3=PLAY, 4=SYS */
static int set_col;                               /* last touched knob 0..3 */
static f32 set_rx_t = 9.0f;                       /* seconds since last incoming MIDI message */

SMALL int h1_settings_open(void) { return set_open; }

static SMALL void set_opt_write(int idx, int lo, int hi, int v)
{
    int nv = iclamp(v, lo, hi);
    if (nv == (int)opt[idx])
        return;
    opt[idx] = (uint8_t)nv;
    if (idx == OPT_PEDAL && !nv)
        eng_post(EV_SUSTAIN, 0);
    if (idx == OPT_CHAN)
        eng_post(EV_PANIC, 0);
    mark_dirty();
}

static SMALL int set_button(int btn, int down)
{
    /* EDIT + GLO from anywhere (except Welcome A1) toggles Settings Hub, even if EDIT > 350ms opened Track Mix */
    if (down && boot_stage != BOOT_WELCOME && btn == H1_BTN_GLO && (btn_held >> H1_BTN_EDIT & 1u)) {
        btn_held |= 1u << btn;
        btn_fired[H1_BTN_EDIT] = btn_fired[H1_BTN_GLO] = 3;
        seq_tap_ms = 0;
        if (boot_stage == BOOT_SLOTS)
            boot_stage = BOOT_NONE;
        set_open = !set_open;
        if (set_open) {
            mix_open = 0;
            page = PG_HOME;
            toast("SETTINGS", 0, 0, 0, -1);
        }
        return 1;
    }
    if (!set_open)
        return 0;
    if (down) {
        if (btn == H1_BTN_HOME) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            set_open = 0;
            return 1;
        }
        if (btn == H1_BTN_EDIT) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 1;
            return 1;
        }
        if (btn == H1_BTN_GLO) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;
            return 1;
        }
        if (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
            if (btn_held >> H1_BTN_EDIT & 1u)
                return 0;                         /* EDIT + OCT-/+ still triggers Undo/Redo */
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            set_tab = iclamp(set_tab + (btn == H1_BTN_OCTUP ? 1 : -1), 0, 4);
            return 1;
        }
        if (btn == H1_BTN_PLAY || btn == H1_BTN_REC || btn == H1_BTN_SAVE)
            return 0;                             /* transport & save keep working inside Settings */
        /* Any direct page button closes Settings Hub and jumps straight there */
        set_open = 0;
        return 0;
    }
    /* Key-up inside Settings Hub */
    if (btn == H1_BTN_GLO) {
        btn_held &= ~(1u << btn);
        if (!btn_fired[btn])
            set_tab = (set_tab + 1) % 5;
        return 1;
    }
    if (btn == H1_BTN_EDIT) {
        btn_held &= ~(1u << btn);
        return 1;
    }
    return 0;
}

static SMALL int set_encoder(int enc, int d)
{
    int i, turn = d < 0 ? -1 : 1, edit = (btn_held >> H1_BTN_EDIT & 1u) != 0;
    if (!set_open)
        return 0;
    if (enc == H1_ENC_SELECT) {
        set_tab = ((set_tab + turn) % 5 + 5) % 5;
        return 1;
    }
    i = enc - H1_ENC_K1;
    if (i < 0 || i > 3)
        return 0;
    set_col = i;
    if (set_tab == 0) {                           /* TAB 0: MIDI I/O */
        if (i == 0) set_opt_write(OPT_CHAN, 0, 16, (int)opt[OPT_CHAN] + turn);
        else if (i == 1) set_opt_write(OPT_BEND, 0, 2, (int)opt[OPT_BEND] + turn);
        else if (i == 2) set_opt_write(OPT_WHEEL, 0, 1, (int)opt[OPT_WHEEL] + turn);
        else set_opt_write(OPT_PEDAL, 0, 1, (int)opt[OPT_PEDAL] + turn);
    } else if (set_tab == 1) {                    /* TAB 1: MIDI STUDIO */
        if (i == 0) set_opt_write(OPT_MIDI_MODE, 0, 1, (int)opt[OPT_MIDI_MODE] + turn);
        else if (i == 1) set_opt_write(OPT_AUTO_CH, 0, 16, ((int)opt[OPT_AUTO_CH] + turn + 17) % 17);
        else if (i == 2) set_opt_write(OPT_CLK, 0, 3, (int)opt[OPT_CLK] + turn);
        else set_opt_write(OPT_MAP, 0, 1, (int)opt[OPT_MAP] + turn);
    } else if (set_tab == 2) {                    /* TAB 2: VOICE & DSP */
        if (i == 0) set_opt_write(OPT_LAYOUT, 0, 1, (int)opt[OPT_LAYOUT] + turn);
        else if (i == 1) set_opt_write(OPT_MACRO, 0, 2, (int)opt[OPT_MACRO] + turn);
        else if (i == 2) {
            st.glo[2] = (uint8_t)iclamp((int)st.glo[2] + accel(enc, d), 0, 100);
            mark_dirty();
        } else
            set_opt_write(OPT_MAXVOL, 0, 8, (int)opt[OPT_MAXVOL] + turn);
    } else if (set_tab == 3) {                    /* TAB 3: PLAY & KEYS */
        if (i == 0) set_opt_write(OPT_FX, 0, 1, (int)opt[OPT_FX] + turn);
        else if (i == 1) set_opt_write(OPT_MAXVOL, 0, 8, (int)opt[OPT_MAXVOL] + turn);
        else if (i == 2) set_opt_write(OPT_KEYVEL, 0, 6, (int)opt[OPT_KEYVEL] + turn);
        else set_opt_write(OPT_TRANS, 0, 24, (int)opt[OPT_TRANS] + turn);
    } else {                                      /* TAB 4: SYSTEM (+ HOLD EDIT ALT) */
        if (edit) {
            if (i == 0) set_opt_write(OPT_EGGS, 0, 1, (int)opt[OPT_EGGS] + turn);
            else if (i == 1) {
                if (turn > 0) {
                    if (usb_fn) {
                        usb_host = !usb_host;
                        usb_fn(usb_host);
                        toast(usb_host ? "USB HOST" : "USB DEVICE", 0, 0, 0, -1);
                    } else
                        toast("NO USB HOST", 0, 0, 0, -1);
                }
            } else if (i == 2) {
                if (turn > 0) {
                    set_open = 0;
                    slots_open();
                }
            } else if (turn > 0) {
                eng_post(EV_PANIC, 0);
                toast("MIDI PANIC", 0, 0, 0, -1);
            }
        } else {
            if (i == 0) set_opt_write(OPT_SCREEN, 0, 2, (int)opt[OPT_SCREEN] + turn);
            else if (i == 1) set_opt_write(OPT_LEDS, 0, 7, (int)opt[OPT_LEDS] + turn);
            else if (i == 2) {
                st.glo[3] = (uint8_t)iclamp((int)st.glo[3] + accel(enc, d), 20, 100);
                mark_dirty();
            } else
                set_opt_write(OPT_ANIM, 0, 1, (int)opt[OPT_ANIM] + turn);
        }
    }
    return 1;
}

static SMALL int set_button_leds(uint32_t *out)
{
    uint32_t m = 0;
    int blink = fractf(tsec * 2.5f) < 0.5f;
    if (!set_open)
        return 0;
    if (blink) m |= 1u << H1_BTN_GLO;
    m |= 1u << H1_BTN_HOME;
    if (set_tab > 0) m |= 1u << H1_BTN_OCTDN;
    if (set_tab < 4) m |= 1u << H1_BTN_OCTUP;
    if (seq.playing) m |= 1u << H1_BTN_PLAY;
    if (sqi.live == 1) m |= 1u << H1_BTN_REC;
    else if (sqi.live == 2 && blink) m |= 1u << H1_BTN_REC;
    *out = m;
    return 1;
}

/* ---- Mock C Renderer: 5-Pill Tab Strip + Live Routing/Voice Canvas + 4 Arc Gauges ---------- */
static SMALL void set_col_val(int tab, int edit, int i, const char **lbl, char *val, f32 *frac)
{
    static const char *const O_BEND[3] = {"OFF", "2", "12"};
    static const char *const O_ONOFF[2] = {"OFF", "ON"};
    static const char *const O_ONOFFR[2] = {"ON", "OFF"};
    static const char *const O_SCR[3] = {"AUTO", "FAST", "SAFE"};
    static const char *const O_LED[8] = {"PLAYED", "SEQ", "SCALE", "FULL", "MED", "LOW", "1-5M", "1-5L"};
    static const char *const O_KVEL[7] = {"127", "112", "96", "80", "64", "48", "32"};
    char *d;
    val[0] = 0;
    *frac = 0.0f;
    if (tab == 0) {
        if (i == 0) { *lbl = "CHAN"; if (!opt[OPT_CHAN]) put_s(val, "ALL"); else put_i(val, opt[OPT_CHAN]); *frac = (f32)opt[OPT_CHAN] / 16.0f; }
        else if (i == 1) { *lbl = "BEND"; put_s(val, O_BEND[opt[OPT_BEND] % 3]); *frac = (f32)(opt[OPT_BEND] % 3) * 0.5f; }
        else if (i == 2) { *lbl = "WHEEL"; put_s(val, O_ONOFF[opt[OPT_WHEEL] & 1]); *frac = (f32)(opt[OPT_WHEEL] & 1); }
        else { *lbl = "PEDAL"; put_s(val, O_ONOFF[opt[OPT_PEDAL] & 1]); *frac = (f32)(opt[OPT_PEDAL] & 1); }
    } else if (tab == 1) {
        if (i == 0) { *lbl = "MODE"; put_s(val, O_MMODE[opt[OPT_MIDI_MODE] & 1]); *frac = (f32)(opt[OPT_MIDI_MODE] & 1); }
        else if (i == 1) {
            *lbl = "AUTO";
            if (!opt[OPT_AUTO_CH]) put_s(val, "OFF");
            else { d = put_s(val, "CH"); put_i(d, opt[OPT_AUTO_CH]); }
            *frac = (f32)opt[OPT_AUTO_CH] / 16.0f;
        } else if (i == 2) { *lbl = "CLK"; put_s(val, O_MCLK[opt[OPT_CLK] & 3]); *frac = (f32)(opt[OPT_CLK] & 3) / 3.0f; }
        else { *lbl = "MAP"; put_s(val, O_MMAP[opt[OPT_MAP] & 1]); *frac = (f32)(opt[OPT_MAP] & 1); }
    } else if (tab == 2) {
        if (i == 0) { *lbl = "TRK/V"; put_s(val, O_LAYOUT[opt[OPT_LAYOUT] & 1]); *frac = (f32)(opt[OPT_LAYOUT] & 1); }
        else if (i == 1) { *lbl = "CC16"; put_s(val, O_MACRO[opt[OPT_MACRO] % 3]); *frac = (f32)(opt[OPT_MACRO] % 3) * 0.5f; }
        else if (i == 2) {
            int tn = (int)st.glo[2] - 50;
            *lbl = "TUNE";
            if (tn > 0) { val[0] = '+'; put_i(val + 1, tn); }
            else put_i(val, tn);
            *frac = (f32)st.glo[2] * 0.01f;
        } else {
            int mv = 100 - (int)opt[OPT_MAXVOL] * 10;
            *lbl = "MAXVOL";
            d = put_i(val, mv < 20 ? 20 : mv);
            put_s(d, "%");
            *frac = (f32)(8 - iclamp(opt[OPT_MAXVOL], 0, 8)) / 8.0f;
        }
    } else if (tab == 3) {
        if (i == 0) { *lbl = "FOLLOW"; put_s(val, O_ONOFFR[opt[OPT_FX] & 1]); *frac = (f32)(1 - (opt[OPT_FX] & 1)); }
        else if (i == 1) {
            int mv = 100 - (int)opt[OPT_MAXVOL] * 10;
            *lbl = "MAXVOL";
            d = put_i(val, mv < 20 ? 20 : mv);
            put_s(d, "%");
            *frac = (f32)(8 - iclamp(opt[OPT_MAXVOL], 0, 8)) / 8.0f;
        } else if (i == 2) {
            int kv = iclamp(opt[OPT_KEYVEL], 0, 6);
            *lbl = "KEYVEL";
            put_s(val, O_KVEL[kv]);
            *frac = (f32)(6 - kv) / 6.0f;
        } else {
            int tr = (int)opt[OPT_TRANS] - 12;
            *lbl = "TRANSP";
            if (tr > 0) { val[0] = '+'; put_i(val + 1, tr); }
            else put_i(val, tr);
            *frac = (f32)iclamp(opt[OPT_TRANS], 0, 24) / 24.0f;
        }
    } else if (edit) {
        if (i == 0) { *lbl = "EGGS"; put_s(val, O_ONOFFR[opt[OPT_EGGS] & 1]); *frac = (f32)(1 - (opt[OPT_EGGS] & 1)); }
        else if (i == 1) { *lbl = "USB"; put_s(val, usb_host ? "HOST" : "DEV"); *frac = (f32)(usb_host != 0); }
        else if (i == 2) { *lbl = "SLOTS"; put_s(val, "BAY>"); *frac = 1.0f; }
        else { *lbl = "HUSH"; put_s(val, "PANIC"); *frac = 1.0f; }
    } else {
        if (i == 0) { *lbl = "SCREEN"; put_s(val, O_SCR[opt[OPT_SCREEN] % 3]); *frac = (f32)(opt[OPT_SCREEN] % 3) * 0.5f; }
        else if (i == 1) { *lbl = "LEDS"; put_s(val, O_LED[opt[OPT_LEDS] & 7]); *frac = (f32)(opt[OPT_LEDS] & 7) / 7.0f; }
        else if (i == 2) { *lbl = "BRIGHT"; put_i(val, st.glo[3]); *frac = (f32)(st.glo[3] - 20) / 80.0f; }
        else { *lbl = "ANIM"; put_s(val, O_ONOFFR[opt[OPT_ANIM] & 1]); *frac = (f32)(1 - (opt[OPT_ANIM] & 1)); }
    }
}

static SMALL APART void draw_settings_hub(void)
{
    static const char *const PILLS[5] = {"I/O", "STUDIO", "DSP", "PLAY", "SYS"};
    int edit = (btn_held >> H1_BTN_EDIT & 1u) != 0;
    int i, k;
    char buf[40], *d;

    g_mode(G_MAX);
    g_dim(1.0f);

    /* Top 5 Pill Tabs (y=10..28) */
    for (i = 0; i < 5; i++) {
        f32 x = 10.0f + (f32)i * 44.5f;
        if (i == set_tab) {
            g_rect(x, 10.0f, 41.0f, 18.0f, 1.0f);
            g_mode(G_PAINT);
            fit_text(x + 20.5f, 14.0f, PILLS[i], 8.5f, 38.0f, 0.0f);
            g_mode(G_MAX);
        } else {
            g_rect(x, 10.0f, 41.0f, 18.0f, 0.14f);
            fit_text(x + 20.5f, 14.0f, PILLS[i], 8.5f, 38.0f, 0.58f);
        }
    }
    g_line(10.0f, 33.0f, 230.0f, 33.0f, 1.0f, 0.22f);

    /* Upper Visual Canvas (y=38..134) */
    if (set_tab == 1) {                           /* STUDIO MIDI ROUTING MATRIX */
        int multi = opt[OPT_MIDI_MODE] != 0;
        int ntrk = sq_tracks_active();
        f32 rx_a = set_rx_t < 0.35f ? 1.0f : 0.45f;
        f32 p1 = fractf(tsec * 1.8f), p2 = fractf(tsec * 1.8f + 0.5f);
        wlc_box(12.0f, 46.0f, 54.0f, 32.0f, 1.4f, rx_a);
        fit_text(39.0f, 52.0f, "USB+DIN", 8.0f, 48.0f, 0.95f);
        fit_text(39.0f, 65.0f, usb_host ? "HOST" : "DEVICE", 7.0f, 48.0f, 0.58f);

        wlc_box(92.0f, 46.0f, 54.0f, 32.0f, 1.8f, 1.0f);
        fit_text(119.0f, 52.0f, multi ? "MULTI" : "LEGACY", 8.5f, 48.0f, 1.0f);
        if (opt[OPT_AUTO_CH]) {
            d = put_s(buf, "AUTO ");
            put_i(d, opt[OPT_AUTO_CH]);
        } else
            put_s(buf, "AUTO OFF");
        fit_text(119.0f, 65.0f, buf, 7.0f, 48.0f, 0.68f);

        wlc_box(172.0f, 42.0f, 56.0f, 42.0f, 1.4f, 0.85f);
        for (k = 0; k < 8; k++) {
            f32 tx = 178.0f + (f32)(k & 3) * 12.0f;
            f32 ty = 48.0f + (f32)(k >> 2) * 16.0f;
            int act = k < ntrk;
            int sel = k == sqi.sel;
            g_rect(tx, ty, 9.0f, 11.0f, sel ? 1.0f : (act ? (multi ? 0.55f : 0.28f) : 0.08f));
        }
        g_line(66.0f, 62.0f, 92.0f, 62.0f, 1.6f, 0.55f);
        g_line(146.0f, 62.0f, 172.0f, 62.0f, 1.6f, 0.55f);
        g_disc(66.0f + 26.0f * p1, 62.0f, 2.4f, rx_a);
        g_disc(146.0f + 26.0f * p2, 62.0f, 2.4f, 0.92f);

        wlc_box(12.0f, 94.0f, 102.0f, 30.0f, 1.2f, 0.55f);
        d = put_s(buf, "CLK ");
        put_s(d, O_MCLK[opt[OPT_CLK] & 3]);
        fit_text(63.0f, 100.0f, buf, 8.0f, 94.0f, 0.90f);
        d = put_i(buf, st.glo[0]);
        put_s(d, " BPM");
        fit_text(63.0f, 112.0f, buf, 7.0f, 94.0f, 0.55f);

        wlc_box(124.0f, 94.0f, 104.0f, 30.0f, 1.2f, 0.55f);
        fit_text(176.0f, 100.0f, opt[OPT_MAP] ? "GM DRUM 35-59" : "CHROM DRUM MAP", 8.0f, 96.0f, 0.90f);
        fit_text(176.0f, 112.0f, multi ? "CH 1-8 PER TRK" : "SINGLE CHANNEL", 7.0f, 96.0f, 0.55f);
    } else if (set_tab == 2) {                    /* VOICE & DSP ALLOCATION CANVAS */
        int vcap = opt[OPT_LAYOUT] ? 16 : 12;
        int vact = (int)h1_voices_active();
        d = put_s(buf, opt[OPT_LAYOUT] ? "6 TRACKS  16 VOICES" : "8 TRACKS  12 VOICES");
        fit_text(120.0f, 42.0f, buf, 9.0f, 216.0f, 0.92f);
        for (k = 0; k < 16; k++) {
            f32 vx = 16.0f + (f32)k * 13.0f;
            int avail = k < vcap;
            int lit = k < vact;
            g_rect(vx, 60.0f, 9.5f, 38.0f, lit ? 1.0f : (avail ? 0.24f : 0.06f));
        }
        d = put_s(buf, "ACTIVE ");
        d = put_i(d, vact);
        d = put_s(d, "/");
        put_i(d, vcap);
        fit_text(120.0f, 106.0f, buf, 8.0f, 216.0f, 0.70f);
        d = put_s(buf, "CC16-19: ");
        put_s(d, O_MACRO[opt[OPT_MACRO] % 3]);
        fit_text(120.0f, 119.0f, buf, 7.5f, 216.0f, 0.52f);
    } else if (set_tab == 0) {                    /* MIDI I/O OVERVIEW */
        wlc_box(16.0f, 46.0f, 208.0f, 76.0f, 1.2f, 0.45f);
        d = put_s(buf, "MIDI CHAN: ");
        if (!opt[OPT_CHAN]) put_s(d, "ALL");
        else put_i(d, opt[OPT_CHAN]);
        fit_text(120.0f, 58.0f, buf, 11.0f, 196.0f, 0.95f);
        d = put_s(buf, "BEND ");
        d = put_s(d, opt[OPT_BEND] == 2 ? "12ST" : opt[OPT_BEND] == 1 ? "2ST" : "OFF");
        d = put_s(d, "  WHL ");
        d = put_s(d, opt[OPT_WHEEL] ? "ON" : "OFF");
        d = put_s(d, "  PED ");
        put_s(d, opt[OPT_PEDAL] ? "ON" : "OFF");
        fit_text(120.0f, 84.0f, buf, 8.0f, 196.0f, 0.68f);
        fit_text(120.0f, 102.0f, "TAB 2 STUDIO FOR MULTI + CLK", 7.5f, 196.0f, 0.48f);
    } else if (set_tab == 3) {                    /* PLAY & KEYS OVERVIEW */
        int tr = (int)opt[OPT_TRANS] - 12;
        f32 kv = (f32)(6 - iclamp(opt[OPT_KEYVEL], 0, 6)) / 6.0f;
        wlc_box(16.0f, 46.0f, 208.0f, 76.0f, 1.2f, 0.45f);
        fit_text(120.0f, 56.0f, "KEY RESPONSE + GAIN CAP", 9.0f, 196.0f, 0.85f);
        g_rect(32.0f, 76.0f, 176.0f, 12.0f, 0.14f);
        g_rect(32.0f, 76.0f, 176.0f * (0.25f + 0.75f * kv), 12.0f, 0.92f);
        d = put_s(buf, "TRANSPOSE ");
        if (tr > 0) d = put_s(d, "+");
        d = put_i(d, tr);
        put_s(d, " ST   PLAY KEYS TO TEST");
        fit_text(120.0f, 100.0f, buf, 7.5f, 196.0f, 0.58f);
    } else {                                      /* SYSTEM OVERVIEW */
        wlc_box(16.0f, 46.0f, 208.0f, 76.0f, 1.2f, 0.45f);
        fit_text(120.0f, 58.0f, edit ? "ALT: EGGS / USB / BAY / PANIC" : "SYSTEM HARDWARE + DISPLAY", 9.0f, 196.0f, 0.92f);
        d = put_s(buf, "BRIGHT ");
        d = put_i(d, st.glo[3]);
        d = put_s(d, "%   USB ");
        put_s(d, usb_host ? "HOST" : "DEV");
        fit_text(120.0f, 82.0f, buf, 8.5f, 196.0f, 0.68f);
        fit_text(120.0f, 102.0f, edit ? "TURN K3 FOR CARTRIDGE BAY" : "HOLD EDIT FOR USB + BAY + PANIC", 7.5f, 196.0f, 0.50f);
    }

    /* Lower 4-Column Arc Gauges + Values + Labels */
    g_line(10.0f, 136.0f, 230.0f, 136.0f, 1.0f, 0.22f);
    for (i = 0; i < 4; i++) {
        const char *lbl = "";
        f32 frac = 0.0f, cx = 30.0f + (f32)i * 60.0f;
        set_col_val(set_tab, edit, i, &lbl, buf, &frac);
        g_arc(cx, 158.0f, 13.0f, 0.375f, 1.125f, 2.2f, 0.22f);
        if (frac > 0.01f)
            g_arc(cx, 158.0f, 13.0f, 0.375f, 0.375f + 0.75f * sat(frac), 3.0f, i == set_col ? 1.0f : 0.85f);
        fit_text(cx, 178.0f, buf, 11.5f, 54.0f, 1.0f);
        fit_text(cx, 195.0f, lbl, 8.5f, 50.0f, 0.68f);
    }
    g_text(120.0f, 212.0f, "SEL/OCT: TAB   HOME: EXIT", 8.0f, 1.1f, 0.42f, 1);
}
