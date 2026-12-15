/* h1 - Unified 5-Tab Settings Hub Overlay (Mock C: Studio MIDI Routing Matrix + Voice Allocation Canvas).
 * Opened/closed from anywhere via EDIT + GLO (leaving NPAGE == 11 and tests/v031.c untouched).
 * Included by ui.c right after ui_welcome.inc. */

static int set_tab;                               /* 0=I/O, 1=STUDIO, 2=DSP, 3=PLAY, 4=SYS */
static int set_col;                               /* last touched knob 0..3 */
static uint32_t set_rst_ms;                       /* 2-step arm timestamp for SYS ALT RESET */

SMALL int h1_settings_open(void) { return set_open; }

static SMALL void set_opt_write(int idx, int lo, int hi, int v)
{
    int nv = iclamp(v, lo, hi);
    if (nv == (int)opt[idx])
        return;
    if (idx == OPT_CHAN)
        eng_mout3(0xB0u, 123u, 0u);
    opt[idx] = (uint8_t)nv;
    opt_pack();
    if (idx == OPT_PEDAL && !nv)
        eng_post(EV_SUSTAIN, 0);
    if (idx == OPT_BEND && !nv)
        eng_bend = 0.0f;
    if (idx == OPT_WHEEL && !nv)
        eng_wheel = 0.0f;
    if (idx == OPT_LAYOUT)
        eng_layout_changed();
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
            btn_ms[btn] = now;
            btn_fired[btn] = 0;                   /* release closes Settings; 700ms hold triggers HUSH panic */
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
    if (btn == H1_BTN_HOME) {
        btn_held &= ~(1u << btn);
        if (!btn_fired[btn])
            set_open = 0;
        return 1;
    }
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
        return 1;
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
                    if (set_rst_ms && now - set_rst_ms < 3000u) {
                        int alg = st.ip[st.inst].algo, k;
                        uint8_t keep_lofi = st.ip[0].mix[1] & 1u;
                        set_rst_ms = 0;
                        st.ip[st.inst] = insts[st.inst]->def;
                        if (st.inst == 0)
                            st.ip[0].mix[1] = keep_lofi;
                        knobs_default(st.inst, -1);
                        inst_mod_default(st.inst);
                        if (st.inst == 7)
                            urchin_load_preset(st.ip[7].algo);
                        else if (st.inst == 15)
                            bush_load_init();
                        sq_touch();
                        vis.algo_prev = alg;
                        vis.algo = st.ip[st.inst].algo;
                        vis.algo_t = 0.0f;
                        for (k = 0; k < 4; k++)
                            knob_touch[k] = 0.0f;
                        toast(insts[st.inst]->name, 0, 0, " RESET", -1);
                        mark_dirty();
                    } else {
                        set_rst_ms = now ? now : 1u;
                        toast("RESET INST? TURN AGAIN", 0, 0, 0, -1);
                    }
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
    if (blink) m |= (1u << H1_BTN_EDIT) | (1u << H1_BTN_GLO);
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
        else if (i == 2) { *lbl = "RESET"; put_s(val, (set_rst_ms && now - set_rst_ms < 3000u) ? "SURE?" : "INST>"); *frac = 1.0f; }
        else { *lbl = "HUSH"; put_s(val, "PANIC"); *frac = 1.0f; }
    } else {
        if (i == 0) { *lbl = "SCREEN"; put_s(val, O_SCR[opt[OPT_SCREEN] % 3]); *frac = (f32)(opt[OPT_SCREEN] % 3) * 0.5f; }
        else if (i == 1) { *lbl = "LEDS"; put_s(val, O_LED[opt[OPT_LEDS] & 7]); *frac = (f32)(opt[OPT_LEDS] & 7) / 7.0f; }
        else if (i == 2) { *lbl = "BRIGHT"; put_i(val, st.glo[3]); *frac = (f32)(st.glo[3] - 20) / 80.0f; }
        else { *lbl = "ANIM"; put_s(val, O_ONOFFR[opt[OPT_ANIM] & 1]); *frac = (f32)(1 - (opt[OPT_ANIM] & 1)); }
    }
}

enum {
    SC_UNI = 0,
    SC_BIP = 1,
    SC_ENUM = 2,
    SC_TRIG_BAY = 3,
    SC_TRIG_HUSH = 4
};

static SMALL void set_draw_col(int i, const char *name, const char *val, f32 frac, int mode, int n_enum,
                               f32 top, f32 bot, f32 val_y, f32 lbl_y, f32 und_y,
                               f32 val_sz, f32 lbl_sz, int active, f32 col_a)
{
    f32 cx = 30.0f + (f32)i * 60.0f;
    f32 h = bot - top;
    int j;

    g_dim(col_a);
    if (mode == SC_ENUM) {
        int n = imax(2, n_enum);
        f32 gap = h / (f32)(n - 1);
        f32 sel = bot - sat(frac) * h;
        for (j = 0; j < n; j++) {
            f32 y = bot - (f32)j * gap;
            g_line(cx - 5.0f, y, cx + 5.0f, y, 2.0f, 0.38f);
        }
        g_line(cx - 15.0f, sel, cx + 15.0f, sel, 5.0f, 1.0f);
    } else if (mode == SC_BIP) {
        f32 mid = (top + bot) * 0.5f, y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.28f);
        g_line(cx - 9.0f, mid, cx + 9.0f, mid, 2.0f, 0.50f);
        g_line(cx, mid, cx, y, 9.0f, 1.0f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    } else if (mode == SC_UNI) {
        f32 y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.28f);
        g_line(cx, bot, cx, y, 9.0f, 1.0f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    } else if (mode == SC_TRIG_BAY) {
        f32 y_trig = top + 11.0f;
        g_line(cx, top, cx, bot, 2.0f, 0.24f);
        g_line(cx - 5.0f, bot, cx + 5.0f, bot, 2.0f, 0.32f);
        g_line(cx - 8.0f, y_trig + 6.0f, cx, y_trig - 2.0f, 2.6f, 0.95f);
        g_line(cx, y_trig - 2.0f, cx + 8.0f, y_trig + 6.0f, 2.6f, 0.95f);
        g_line(cx - 12.0f, top, cx + 12.0f, top, 3.5f, 0.90f);
    } else if (mode == SC_TRIG_HUSH) {
        f32 mid = (top + bot) * 0.5f;
        g_line(cx, top, cx, bot, 2.0f, 0.24f);
        g_line(cx - 13.0f, top + 2.0f, cx + 13.0f, top + 2.0f, 4.0f, 1.0f);
        g_line(cx - 7.0f, mid, cx + 7.0f, mid, 2.0f, 0.45f);
        g_disc(cx, bot - 4.0f, 2.6f, 0.85f);
    }

    fit_text(cx, val_y, val, val_sz, 44.0f, 1.0f);
    fit_text(cx, lbl_y, name, lbl_sz, 44.0f, 0.68f);
    g_line(cx - 5.0f, und_y, cx + 5.0f, und_y, 2.0f, active ? 1.0f : 0.30f);
    g_dim(1.0f);
}

static SMALL void set_draw_tabs(int active_tab)
{
    static const char *const TABS[5] = {"I/O", "STUDIO", "DSP", "PLAY", "SYS"};
    static const f32 TX[5] = {24.0f, 70.0f, 120.0f, 166.0f, 212.0f};
    static const f32 TW[5] = {24.0f, 44.0f, 26.0f, 30.0f, 26.0f};
    int i;
    g_line(12.0f, 29.0f, 228.0f, 29.0f, 1.0f, 0.18f);
    for (i = 0; i < 5; i++) {
        int act = (i == active_tab);
        fit_text(TX[i], 12.0f, TABS[i], 9.0f, TW[i], act ? 1.0f : 0.42f);
        if (act)
            g_line(TX[i] - TW[i] * 0.5f, 28.5f, TX[i] + TW[i] * 0.5f, 28.5f, 2.4f, 1.0f);
    }
}

static SMALL APART void draw_settings_hub(void)
{
    int edit = (btn_held >> H1_BTN_EDIT & 1u) != 0;
    int i, k;
    char buf[40], *d;
    f32 col_top = 74.0f, col_bot = 176.0f, val_y = 186.0f, lbl_y = 210.0f, val_sz = 15.5f;

    g_mode(G_MAX);
    g_dim(1.0f);
    set_draw_tabs(set_tab);

    if (set_tab == 0) {                           /* TAB 0: MIDI I/O */
        g_text(12.0f, 40.0f, "MIDI I/O", 13.0f, 1.85f, 0.98f, 0);
        d = put_s(buf, "IN + OUT  CH: ");
        if (!opt[OPT_CHAN]) put_s(d, "ALL");
        else put_i(d, opt[OPT_CHAN]);
        g_text(228.0f, 43.0f, buf, 8.0f, 1.1f, 0.72f, 2);
        g_line(12.0f, 64.0f, 228.0f, 64.0f, 1.0f, 0.16f);
        col_top = 74.0f; col_bot = 176.0f; val_y = 186.0f; lbl_y = 210.0f; val_sz = 15.5f;
    } else if (set_tab == 1) {                    /* TAB 1: STUDIO MIDI ROUTING MATRIX */
        int multi = opt[OPT_MIDI_MODE] != 0;
        int ntrk = sq_tracks_active();
        f32 rx_a = set_rx_t < 0.35f ? 1.0f : 0.45f;
        f32 p1 = fractf(tsec * 1.8f), p2 = fractf(tsec * 1.8f + 0.5f);

        wlc_box(12.0f, 41.0f, 58.0f, 38.0f, 1.0f, 0.28f);
        fit_text(41.0f, 49.0f, "USB+DIN", 8.5f, 48.0f, 0.92f);
        fit_text(41.0f, 64.0f, usb_host ? "HOST" : "DEVICE", 7.0f, 48.0f, 0.52f);

        wlc_box(88.0f, 41.0f, 64.0f, 38.0f, 1.1f, 0.78f);
        fit_text(120.0f, 49.0f, multi ? "MULTI" : "LEGACY", 9.0f, 54.0f, 1.0f);
        if (opt[OPT_AUTO_CH]) { d = put_s(buf, "AUTO "); put_i(d, opt[OPT_AUTO_CH]); }
        else put_s(buf, "AUTO OFF");
        fit_text(120.0f, 64.0f, buf, 7.0f, 54.0f, 0.60f);

        for (k = 0; k < 8; k++) {
            f32 tx = 176.0f + (f32)(k & 3) * 12.5f;
            f32 ty = 44.0f + (f32)(k >> 2) * 17.0f;
            int act = k < ntrk, sel = k == sqi.sel;
            if (sel) g_rect(tx, ty, 9.5f, 12.0f, 1.0f);
            else wlc_box(tx, ty, 9.5f, 12.0f, 1.0f, act ? (multi ? 0.55f : 0.26f) : 0.10f);
        }

        g_line(70.0f, 60.0f, 88.0f, 60.0f, 1.0f, 0.36f);
        g_line(152.0f, 60.0f, 172.0f, 60.0f, 1.0f, 0.36f);
        g_disc(70.0f + 18.0f * p1, 60.0f, 2.0f, rx_a);
        g_disc(152.0f + 20.0f * p2, 60.0f, 2.0f, 0.92f);

        g_line(120.0f, 94.0f, 120.0f, 123.0f, 1.0f, 0.16f);
        d = put_s(buf, "CLK "); put_s(d, O_MCLK[opt[OPT_CLK] & 3]);
        fit_text(63.0f, 96.0f, buf, 9.0f, 94.0f, 0.88f);
        {
            int bpm_v = ((opt[OPT_CLK] == 1 || opt[OPT_CLK] == 3) && eng_ext_bpm() > 1.0f)
                      ? (int)(eng_ext_bpm() + 0.5f) : (int)st.glo[0];
            d = put_i(buf, bpm_v); put_s(d, " BPM");
        }
        fit_text(63.0f, 111.0f, buf, 7.5f, 94.0f, 0.52f);
        fit_text(177.0f, 96.0f, opt[OPT_MAP] ? "GM DRUM 35-59" : "CHROM MAP", 9.0f, 100.0f, 0.88f);
        fit_text(177.0f, 111.0f, multi ? "CH 1-8 PER TRK" : "SINGLE CHANNEL", 7.5f, 106.0f, 0.52f);

        g_line(12.0f, 134.0f, 228.0f, 134.0f, 1.0f, 0.14f);
        col_top = 142.0f; col_bot = 180.0f; val_y = 188.0f; lbl_y = 211.0f; val_sz = 12.0f;
    } else if (set_tab == 2) {                    /* TAB 2: VOICE & DSP */
        int vcap = opt[OPT_LAYOUT] ? 16 : 12;
        int vact = (int)h1_voices_active();
        d = put_s(buf, opt[OPT_LAYOUT] ? "6 TRACKS  16 VOICES" : "8 TRACKS  12 VOICES");
        fit_text(120.0f, 38.0f, buf, 9.0f, 216.0f, 0.92f);
        for (k = 0; k < 16; k++) {
            f32 vx = 16.0f + (f32)k * 13.0f;
            int avail = k < vcap, lit = k < vact;
            g_rect(vx, 56.0f, 9.5f, 42.0f, lit ? 1.0f : (avail ? 0.24f : 0.06f));
        }
        d = put_s(buf, "ACTIVE "); d = put_i(d, vact); d = put_s(d, "/"); put_i(d, vcap);
        g_text(16.0f, 108.0f, buf, 8.5f, 1.15f, 0.78f, 0);
        d = put_s(buf, "CC16-19: "); put_s(d, O_MACRO[opt[OPT_MACRO] % 3]);
        g_text(224.0f, 108.0f, buf, 8.5f, 1.15f, 0.52f, 2);
        g_line(12.0f, 126.0f, 228.0f, 126.0f, 1.0f, 0.14f);
        col_top = 136.0f; col_bot = 178.0f; val_y = 188.0f; lbl_y = 211.0f; val_sz = 12.0f;
    } else if (set_tab == 3) {                    /* TAB 3: PLAY & KEYS */
        int tr = (int)opt[OPT_TRANS] - 12;
        g_text(12.0f, 40.0f, "PLAY + KEYS", 12.5f, 1.75f, 0.95f, 0);
        d = put_s(buf, "TRANS ");
        if (tr > 0) d = put_s(d, "+");
        d = put_i(d, tr); put_s(d, " ST");
        g_text(228.0f, 43.0f, buf, 8.5f, 1.15f, 0.70f, 2);
        g_line(12.0f, 64.0f, 228.0f, 64.0f, 1.0f, 0.16f);
        col_top = 74.0f; col_bot = 176.0f; val_y = 186.0f; lbl_y = 210.0f; val_sz = 13.0f;
    } else if (edit) {                            /* TAB 4: SYS + EDIT HELD (ALT) */
        wlc_box(12.0f, 38.0f, 30.0f, 15.0f, 1.0f, 0.85f);
        fit_text(27.0f, 41.5f, "ALT", 8.5f, 24.0f, 1.0f);
        g_text(49.0f, 41.5f, "EDIT HELD", 9.0f, 1.2f, 0.75f, 0);
        g_text(228.0f, 41.5f, usb_host ? "USB HOST" : "USB DEV", 9.0f, 1.2f, 0.58f, 2);
        col_top = 66.0f; col_bot = 176.0f; val_y = 186.0f; lbl_y = 210.0f; val_sz = 12.2f;
    } else {                                      /* TAB 4: SYS PRIMARY */
        g_text(12.0f, 40.0f, "SYSTEM", 13.0f, 1.85f, 0.95f, 0);
        g_text(228.0f, 43.0f, "HOLD EDIT: ALT", 8.5f, 1.15f, 0.58f, 2);
        g_line(12.0f, 64.0f, 228.0f, 64.0f, 1.0f, 0.16f);
        col_top = 74.0f; col_bot = 176.0f; val_y = 186.0f; lbl_y = 210.0f; val_sz = 12.0f;
    }

    /* 4-Column Vertical Controls landing cleanly at y=229 */
    for (i = 0; i < 4; i++) {
        const char *lbl = "";
        f32 frac = 0.0f;
        int mode = SC_UNI, n_enum = 2;
        f32 col_a = (i == set_col) ? 1.0f : 0.65f;
        set_col_val(set_tab, edit, i, &lbl, buf, &frac);

        if (set_tab == 0) {
            if (i == 0) mode = SC_UNI;
            else if (i == 1) { mode = SC_ENUM; n_enum = 3; }
            else { mode = SC_ENUM; n_enum = 2; }
        } else if (set_tab == 1) {
            if (i == 0 || i == 3) { mode = SC_ENUM; n_enum = 2; }
            else if (i == 2) { mode = SC_ENUM; n_enum = 4; }
            else mode = SC_UNI;
        } else if (set_tab == 2) {
            if (i == 0) { mode = SC_ENUM; n_enum = 2; }
            else if (i == 1) { mode = SC_ENUM; n_enum = 3; }
            else if (i == 2) mode = SC_BIP;
            else mode = SC_UNI;
        } else if (set_tab == 3) {
            if (i == 0) { mode = SC_ENUM; n_enum = 2; }
            else if (i == 3) mode = SC_BIP;
            else mode = SC_UNI;
        } else if (edit) {
            if (i == 0 || i == 1) { mode = SC_ENUM; n_enum = 2; col_a = (i == set_col) ? 1.0f : 0.68f; }
            else if (i == 2) { mode = SC_TRIG_BAY; col_a = 0.80f; }
            else { mode = SC_TRIG_HUSH; col_a = 0.80f; }
        } else {
            if (i == 0) { mode = SC_ENUM; n_enum = 3; }
            else if (i == 1) { mode = SC_ENUM; n_enum = 8; }
            else if (i == 2) mode = SC_UNI;
            else { mode = SC_ENUM; n_enum = 2; }
        }
        set_draw_col(i, lbl, buf, frac, mode, n_enum, col_top, col_bot, val_y, lbl_y, 229.0f,
                     val_sz, 9.5f, i == set_col, col_a);
    }
}
